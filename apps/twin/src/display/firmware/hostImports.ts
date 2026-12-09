// What the screens do, landing on the mock device: the module's host imports,
// its WASI stubs, and the device telemetry the screens react to.

import type { KinoConfig } from '@kino/kdp';
import { CAM_IDS } from '@kino/kdp';
import type { MockKinoDevice, MockMediaStore, TwinTelemetry } from '@kino/test-fixtures';
import { getTwinRuntime, useSimStore } from '../../state/simStore';
import { useRollBridge } from '../../roll/bridge';
import { CAPTURE_STAGE, dottedPatch, leafValue } from '../firmwareUiState';
import type { GalleryFeed } from './galleryFeed';
import type { Kui } from './kui';
import { decoder, readCstr, writeStr } from './kui';

/** The screen as the host side sees it. */
export interface ScreenHost {
  current(): Kui | null;
  device(): MockKinoDevice;
  media(): MockMediaStore;
  readonly gallery: GalleryFeed;
  /** Something the screens read has changed: push it on the next pass. */
  markDirty(): void;
  /** One more capture this boot, for the SHOOT counter. */
  countCapture(): void;
  /** Take the screen down and bring it up again, as the body does after a restart. */
  restartScreen(): void;
  /** Run a pass soon, unless one is running. */
  wake(): void;
}

export function hostImports(host: ScreenHost): WebAssembly.ModuleImports {
  const cstr = (ptr: number) => readCstr(host.current(), ptr);
  return {
    js_log(level: number, ptr: number, len: number) {
      const x = host.current();
      if (!x) return;
      const text = decoder.decode(new Uint8Array(x.memory.buffer, ptr, len));
      const tag = String.fromCharCode(level);
      if (tag === 'E') console.error(`[kino-ui] ${text}`);
      else if (tag === 'W') console.warn(`[kino-ui] ${text}`);
      else console.debug(`[kino-ui] ${tag} ${text}`);
    },
    js_capture_request(ptr: number): number {
      return host.device().requestCapture(cstr(ptr) || 'shutter') ? 1 : 0;
    },
    js_config_write(pathPtr: number, kind: number, num: number, strPtr: number) {
      const path = cstr(pathPtr);
      if (!path) return;
      host.device().applyConfigPatch(dottedPatch(path, leafValue(kind, num, cstr(strPtr))) as Partial<KinoConfig>);
      host.markDirty();
    },
    js_config_save() {
      /* the mock's SAVE_CONFIG is a log line; the merge above already persisted for this boot */
    },
    js_restart() {
      host.device().requestReboot('body-restart');
      host.restartScreen();
    },
    js_delete_all() {
      const media = host.media();
      for (const c of media.list()) media.delete(c.id);
      host.gallery.page = 1;
      void host.gallery.refresh();
    },
    js_capture_delete(ptr: number) {
      host.media().delete(cstr(ptr));
      void host.gallery.refresh();
    },
    js_favorite_set(ptr: number, fav: number) {
      host.media().setFavorite(cstr(ptr), fav !== 0);
      void host.gallery.refresh();
    },
    js_frames_request(ptr: number, w: number, h: number, gen: number) {
      void host.gallery.provideFrames(cstr(ptr), w, h, gen >>> 0);
    },
    js_gallery_turn(delta: number) {
      host.gallery.page += delta;
      void host.gallery.refresh();
    },
    js_gallery_refresh() {
      void host.gallery.refresh();
    },
    js_net(op: number, ptr: number): number {
      console.debug(`[kino-ui] radio op ${op} ${cstr(ptr)} - the Twin has no C6 route`);
      return 0;
    },
    js_queue_retry_all(): number {
      return 0;
    },
    js_audio(_kind: number) {
      /* the body's piezo; the Twin's soundscape is the SOUND panel's business */
    },
  };
}

/** wasi-libc asks for a clock and a place to write; it gets the host clock and /dev/null. */
export function wasiImports(current: () => Kui | null): WebAssembly.ModuleImports {
  return {
    clock_time_get(_id: number, _precision: bigint, out: number): number {
      const x = current();
      if (!x) return 0;
      new DataView(x.memory.buffer).setBigUint64(out, BigInt(Math.round(performance.now() * 1e6)), true);
      return 0;
    },
    fd_write(_fd: number, _iovs: number, _len: number, nwritten: number): number {
      const x = current();
      if (x) new DataView(x.memory.buffer).setUint32(nwritten, 0, true);
      return 0;
    },
    fd_close(): number {
      return 0;
    },
    fd_seek(): number {
      return 0;
    },
    proc_exit(code: number): void {
      throw new Error(`kino-ui exited (${code})`);
    },
  };
}

/** Feed the screen what the device does; returns the unsubscribe. */
export function subscribeTelemetry(host: ScreenHost): () => void {
  // The four-camera event on the screen is driven by which frames have
  // crossed the link, which on the device is capture_frames_in(). The
  // simulator's choreography emits the same fact per camera (STORED), so
  // the masks are built from it rather than invented from a timer.
  let asked = 0;
  let arrived = 0;
  const unSim = getTwinRuntime().sim.onEvent((ev) => {
    const x = host.current();
    if (!x || ev.t !== 'cam-stage') return;
    const bit = 1 << CAM_IDS.indexOf(ev.cam);
    if (ev.stage === 'ARMING') asked |= bit;
    else if (ev.stage === 'STORED') arrived |= bit;
    else return;
    x.kui_set_capture_frames(asked, arrived);
    host.wake();
  });
  const unBridge = useRollBridge.subscribe(() => host.markDirty());
  const unDev = host.device().onTelemetry((e: TwinTelemetry) => {
    const x = host.current();
    if (!x) return;
    // Any device event may have moved what the screens read (a config
    // write from Studio logs; a fault, a profile, an upload count).
    host.markDirty();
    if (e.t === 'capture') {
      if (e.phase === 'begin') {
        asked = 0;
        arrived = 0;
        x.kui_set_capture_frames(0, 0);
        x.kui_set_capture_stage(CAPTURE_STAGE.READING);
      } else {
        host.countCapture();
        const cams = Object.values(e.cams);
        const bytes = cams.reduce((sum, c) => sum + (c?.jpegKB ?? 0) * 1024, 0);
        const totalMs = cams.reduce((max, c) => Math.max(max, c?.durationMs ?? 0), 0);
        const online = CAM_IDS.filter((id) => (useSimStore.getState().snapshot?.cams[id].fault ?? null) !== 'offline').length;
        x.kui_set_capture_report(1, writeStr(x, 0, e.capId ?? ''), cams.length, online, bytes, totalMs, writeStr(x, 1, ''));
        x.kui_set_capture_stage(CAPTURE_STAGE.DONE);
        setTimeout(() => void host.gallery.refresh(), 50);
      }
      host.wake();
    } else if (e.t === 'reboot') {
      // The device rebooted underneath the screen: the screen boots too.
      host.restartScreen();
    }
  });
  return () => {
    unSim();
    unBridge();
    unDev();
  };
}
