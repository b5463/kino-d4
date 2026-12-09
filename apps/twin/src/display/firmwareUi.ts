// The device screen, drawn by the device's own firmware.
//
// firmware/p4/twin_ui builds the P4's ui.c to WebAssembly (kino-ui.wasm). This
// module loads it, steps its loop, feeds it the simulated camera's state, hands
// it the touch point, and plays the frames it presents onto one 800x480
// canvas that both the inspector panel and the 3D glass draw from. What the
// screens do comes back through host imports and lands on the mock device the
// same way a KDP command would - a shutter press runs the capture pipeline,
// a setting goes through the config store, a delete removes the capture.
//
// Nothing here draws a pixel of UI. When the module is not loaded (a build
// without the artifact, a browser without WebAssembly, the seconds before SIM
// READY) the consumers fall back to deviceUi.ts, which still knows how to draw
// POWER OFF and the boot ladder.
//
// This file keeps the lifecycle, the pass loop and touch; the parts are in
// firmware/: the export surface (kui), loading (moduleLoader), frame playback
// (framePlayer), the state push (stateSync), the gallery (galleryFeed) and the
// host side (hostImports).
import type { MockKinoDevice, MockMediaStore } from '@kino/test-fixtures';
import { getTwinRuntime, useSimStore } from '../state/simStore';
import { DISPLAY_H, DISPLAY_W } from './deviceUi';
import { moduleHash } from './moduleHash';
import { BUTTON } from './firmwareUiState';
import type { Kui } from './firmware/kui';
import { readCstr } from './firmware/kui';
import type { Compiled, FirmwareUiLoaded } from './firmware/moduleLoader';
import { compileFrom, compileModule, fetchModuleBytes } from './firmware/moduleLoader';
import { FramePlayer } from './firmware/framePlayer';
import { pushState, ViewfinderFeed } from './firmware/stateSync';
import { GalleryFeed } from './firmware/galleryFeed';
import type { ScreenHost } from './firmware/hostImports';
import { hostImports, subscribeTelemetry, wasiImports } from './firmware/hostImports';

export type { FirmwareUiLoaded };

/**
 * The longest the screens go without a full state push when nothing reported
 * a change. A push clones the config and re-encodes every string; at one per
 * pass the start animation ran it 60 times a second and starved the device
 * server answering Studio in the same tab.
 */
const STATE_RESYNC_MS = 250;

export class FirmwareUi {
  /** The latest presented frame, 800x480. Consumers drawImage() it. */
  readonly screen: HTMLCanvasElement;
  private readonly player: FramePlayer;
  private readonly host: ScreenHost;
  private readonly gallery: GalleryFeed;
  private readonly viewfinder = new ViewfinderFeed();
  private compiled: Compiled | null | undefined;
  private compiling: Promise<Compiled | null> | null = null;
  private x: Kui | null = null;
  private running = false;
  private passTimer: ReturnType<typeof setTimeout> | null = null;
  private passRaf: number | null = null;
  private inPass = false;
  private touch = { down: false, x: 0, y: 0 };
  private touchSeen = true;
  private statusListeners = new Set<() => void>();
  private unsubscribeTelemetry: (() => void) | null = null;
  private unsubscribeStore: (() => void) | null = null;
  private captureCount = 0;
  /** Something the screens read has changed since the last full push. */
  private stateDirty = true;
  private lastSyncMs = 0;
  private restartTimer: ReturnType<typeof setTimeout> | null = null;
  private reloading: Promise<'reloaded' | 'unchanged' | 'missing'> | null = null;

  version: string | null = null;

  constructor() {
    this.screen = document.createElement('canvas');
    this.screen.width = DISPLAY_W;
    this.screen.height = DISPLAY_H;
    this.player = new FramePlayer(this.screen.getContext('2d'));
    const wake = () => {
      if (!this.inPass) this.kick();
    };
    this.gallery = new GalleryFeed({ current: () => this.x, media: () => this.media(), wake });
    this.host = {
      current: () => this.x,
      device: () => this.device(),
      media: () => this.media(),
      gallery: this.gallery,
      markDirty: () => {
        this.stateDirty = true;
      },
      countCapture: () => {
        this.captureCount++;
      },
      restartScreen: () => this.restartScreen(),
      wake,
    };
    this.unsubscribeStore = useSimStore.subscribe((state, prev) => {
      if (state.snapshot !== prev.snapshot || state.studioConnected !== prev.studioConnected) this.stateDirty = true;
      if (state.bootStage === 'READY' && prev.bootStage !== 'READY') void this.start();
      if (!state.running && prev.running) this.stop();
    });
    if (useSimStore.getState().bootStage === 'READY') void this.start();
  }

  /** True while the firmware screen is what the display shows. */
  available(): boolean {
    return this.running && this.x !== null;
  }

  /** A new frame was presented; redraw whatever shows `screen`. */
  onFrame(cb: () => void): () => void {
    return this.player.onFrame(cb);
  }

  /** The module came up or went away. */
  onStatus(cb: () => void): () => void {
    this.statusListeners.add(cb);
    return () => this.statusListeners.delete(cb);
  }

  /** The touch panel, in logical landscape pixels. */
  setTouch(down: boolean, x: number, y: number): void {
    const changed = down !== this.touch.down || (down && (x !== this.touch.x || y !== this.touch.y));
    // ui.c paints a press on the pass that sees the finger and acts on the
    // pass that sees it lift. A finger is down for many passes; a click
    // dispatched by a test or a trackpad tap can land its down and its up
    // in one task, before any pass ran. Run the press pass now, so the lift
    // has something to release.
    if (!down && this.touch.down && !this.touchSeen && this.running && !this.inPass) this.runPass();
    if (down && !this.touch.down) this.touchSeen = false;
    this.touch = { down, x, y };
    // A press or a lift is acted on at the next pass; do not make a finger
    // wait out the 60 ms the SHOOT screen sleeps between frames.
    if (changed && this.running && !this.inPass) this.kick();
  }

  /** The renderer's own counters: scene us, worst us, nodes drawn, clips active, transformed pixels, missed frames. */
  perf(): { sceneUs: number; worstUs: number; nodes: number; clips: number; pixels: number; missed: number } | null {
    const x = this.x;
    if (!x || !this.running || typeof x.kui_perf !== 'function') return null;
    return { sceneUs: x.kui_perf(0), worstUs: x.kui_perf(1), nodes: x.kui_perf(2), clips: x.kui_perf(3), pixels: x.kui_perf(4), missed: x.kui_perf(5) };
  }

  /** A physical key: BUTTON.SHUTTER or BUTTON.FN, as the buttons task reports it. */
  button(id: number, longPress = false): void {
    if (!this.x || !this.running) return;
    this.x.kui_button(id, longPress ? 1 : 0);
    if (!this.inPass) this.kick();
  }

  private notifyStatus(): void {
    for (const cb of this.statusListeners) cb();
  }

  private async ensureCompiled(): Promise<Compiled | null> {
    if (this.compiled !== undefined) return this.compiled;
    if (!this.compiling) this.compiling = compileModule();
    this.compiled = await this.compiling;
    this.compiling = null;
    return this.compiled;
  }

  /** The module on screen: where from, which bytes, since when. Null before the first start. */
  loaded(): FirmwareUiLoaded | null {
    const c = this.compiled;
    return c ? { url: c.url.href, hash: c.hash, loadedAt: c.loadedAt } : null;
  }

  /**
   * Pick up a rebuilt module without reloading the page.
   *
   * `npm run twin:ui:bake` overwrites the file the running screen was loaded
   * from. This fetches it again, and when the bytes differ (or `force`), takes
   * the screen down and brings it up on the new build — the same restart the
   * body does after a body-restart, against the same device state, so Studio's
   * link, the card, the config and the Roll all survive. Returns what happened
   * so a caller can say it in one word.
   */
  async reload(force = false): Promise<'reloaded' | 'unchanged' | 'missing'> {
    if (this.reloading) return this.reloading;
    this.reloading = (async () => {
      const current = this.compiled ?? (await this.ensureCompiled());
      const next = current
        ? await compileFrom(current.url)
        : await compileModule();
      if (!next) return 'missing' as const;
      if (current && next.hash === current.hash && !force) return 'unchanged' as const;
      const wasRunning = this.running;
      if (wasRunning) this.stop();
      this.compiled = next;
      this.notifyStatus();
      if (wasRunning) await this.start();
      return 'reloaded' as const;
    })();
    try {
      return await this.reloading;
    } finally {
      this.reloading = null;
    }
  }

  /** True when the file the screen was loaded from now holds different bytes. */
  async updateAvailable(): Promise<boolean> {
    const current = this.compiled;
    if (!current) return false;
    const bytes = await fetchModuleBytes(current.url);
    return bytes !== null && moduleHash(bytes) !== current.hash;
  }

  /** Bring the screen up: instantiate, feed the state, run the boot. */
  async start(): Promise<void> {
    if (this.running) return;
    const compiled = await this.ensureCompiled();
    if (!compiled) return;
    if (useSimStore.getState().bootStage !== 'READY' || this.running) return;
    const instance = await WebAssembly.instantiate(compiled.module, {
      env: hostImports(this.host),
      wasi_snapshot_preview1: wasiImports(() => this.x),
    });
    const x = instance.exports as unknown as Kui;
    x._initialize?.();
    if (x.kui_init() !== 0) return;
    this.x = x;
    this.version = readCstr(x, x.kui_version());
    this.running = true;
    this.gallery.reset();
    this.touch = { down: false, x: 0, y: 0 };
    this.unsubscribeTelemetry?.();
    this.unsubscribeTelemetry = subscribeTelemetry(this.host);
    this.syncState();
    void this.gallery.refresh();
    const now = performance.now();
    x.kui_boot(now);
    const last = this.player.play(x, now);
    this.schedulePass(now + last);
    this.notifyStatus();
  }

  /** Take the screen down: the module goes with the boot it belonged to. */
  stop(): void {
    this.cancelPass();
    this.player.clear();
    this.touch = { down: false, x: 0, y: 0 };
    this.touchSeen = true;
    if (this.restartTimer) clearTimeout(this.restartTimer);
    this.restartTimer = null;
    this.unsubscribeTelemetry?.();
    this.unsubscribeTelemetry = null;
    const was = this.running;
    this.running = false;
    this.x = null;
    if (was) this.notifyStatus();
  }

  dispose(): void {
    this.stop();
    this.unsubscribeStore?.();
    this.unsubscribeStore = null;
  }

  /** A pass as soon as possible: the next animation frame. */
  private kick(): void {
    this.schedulePass(0);
  }

  private runPass(): void {
    const x = this.x;
    if (!x || !this.running) return;
    this.inPass = true;
    try {
      this.syncIfDue();
      const now = performance.now();
      const delay = x.kui_pass(now, this.touch.down ? 1 : 0, this.touch.x, this.touch.y);
      this.touchSeen = true;
      /*
       * The pass's frames are timed from the moment it RETURNS, not from the
       * moment it started.
       *
       * A pass that presents a transition composites every one of its frames
       * inside the one wasm call - ten or fifteen full screens - and that call
       * blocks the main thread for as long as it takes. Timed from the start,
       * every frame whose virtual time had already passed while the CPU was
       * busy arrived late, and the frame player drops a late frame (rightly: a
       * frame that should have been on screen 40 ms ago is not worth a paint).
       * So the first half of every transition was computed and thrown away,
       * and what reached the panel was the tail, in two or three jumps.
       *
       * That is what "choppy" was. Not the frame rate - the frames existed -
       * but a clock that started before the work instead of after it.
       */
      const ready = performance.now();
      const last = this.player.play(x, ready);
      const elapsed = x.kui_pass_elapsed_ms();
      const due = Math.max(last, elapsed) + delay;
      this.schedulePass(ready + due);
    } finally {
      this.inPass = false;
    }
  }

  /**
   * Run the next pass at `atMs` (performance.now() time), on the first
   * animation frame that is not before it.
   *
   * Animation frames rather than a timer, for two reasons that both matter
   * to a UI whose character is in its motion. A frame-aligned pass draws
   * once per refresh and never twice between two refreshes, so a 16 ms
   * cadence in ui.c is one canvas update per displayed frame. And a browser
   * throttles timers in a tab it considers hidden to one a second - which
   * the embedded pane this Twin often runs in counts as - while it keeps
   * painting animation frames; a timer-driven loop ran the firmware at 1 Hz
   * there and every gesture looked ten seconds long to it.
   */
  private schedulePass(atMs: number): void {
    this.cancelPass();
    const tick = () => {
      this.passRaf = null;
      if (!this.running) return;
      if (performance.now() + 1 >= atMs) void this.runPass();
      else this.passRaf = requestAnimationFrame(tick);
    };
    if (typeof requestAnimationFrame === 'function') this.passRaf = requestAnimationFrame(tick);
    else this.passTimer = setTimeout(() => void this.runPass(), Math.max(1, atMs - performance.now()));
  }

  private cancelPass(): void {
    if (this.passTimer) clearTimeout(this.passTimer);
    this.passTimer = null;
    if (this.passRaf !== null && typeof cancelAnimationFrame === 'function') cancelAnimationFrame(this.passRaf);
    this.passRaf = null;
  }

  private device(): MockKinoDevice {
    return getTwinRuntime().sim.device;
  }

  private media(): MockMediaStore {
    return this.device().mediaStore();
  }

  // ---- the state the screens read ----

  /**
   * A full push when something changed or the last one is stale; otherwise
   * only the viewfinder panes, which keep their own 120 ms clock.
   */
  private syncIfDue(): void {
    if (this.stateDirty || performance.now() - this.lastSyncMs >= STATE_RESYNC_MS) this.syncState();
    else if (this.x) this.viewfinder.push(this.x);
  }

  private syncState(): void {
    const x = this.x;
    if (!x) return;
    this.stateDirty = false;
    this.lastSyncMs = performance.now();
    pushState(x, this.device(), this.captureCount);
    this.viewfinder.push(x);
  }

  private restartScreen(): void {
    if (this.restartTimer) return;
    this.stop();
    this.restartTimer = setTimeout(() => {
      this.restartTimer = null;
      if (useSimStore.getState().bootStage === 'READY') void this.start();
    }, 400);
  }
}

let singleton: FirmwareUi | null = null;

/** The one screen. Created on first use; the display consumers ask for it on mount. */
export function firmwareUi(): FirmwareUi {
  if (!singleton) singleton = new FirmwareUi();
  return singleton;
}

export { BUTTON };
