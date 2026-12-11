// The demo KINO. Implements the device side of the framed protocol so the
// full stack above the transport (decoder, client, device facade, UI) runs
// unchanged against it. State survives simulated reboots, like real NVS.

import { CAM_IDS, Cmd, Evt, FrameDecoder, PROTOCOL_VERSION } from '@kino/kdp';
import type {
  CamId,
  Frame,
  FwTargetState,
  KinoConfig,
  LogEntry,
  LogSource,
  MockDeviceLike,
  TargetId,
} from '@kino/kdp';
import { MockMediaStore } from './MockMediaStore';
import { MockScreen } from './MockScreen';
import { FACTORY_RECIPES } from './factoryRecipes';
import { FIRMWARE_PROFILES } from './firmwareProfiles';
import type { FirmwareProfileId } from './firmwareProfiles';
import { startAmbient, stopAmbient } from './mock/ambient';
import { simulateCapture } from './mock/capture';
import { deepMerge } from './mock/deepMerge';
import { defaultConfig, demoSounds, neutralCalibration } from './mock/defaults';
import { dispatchCommand } from './mock/dispatch';
import { FRAME_SOURCE_TIMEOUT_MS, within } from './mock/frameSource';
import type { MockFrameRequest, MockFrameSource } from './mock/frameSource';
import { cameraInfo } from './mock/info';
import {
  COALESCE_WINDOW_MS,
  DEMO_GALLERY_SIZE,
  LARGE_GALLERY_SIZE,
  SLOW_RESPONSE_MS,
  freshLinkCounters,
  freshViewfinder,
} from './mock/model';
import type {
  CamModel,
  FwSession,
  JobState,
  LinkCounters,
  RollState,
  SavedNetwork,
  SoundSession,
  UploadQueue,
} from './mock/model';
import { dropLink, emit, emitBootSpew, respondError, sendEvent } from './mock/outbound';
import { seeded } from './mock/rng';
import { armUploadDrain, setUploadBacklog, stopUploadDrain } from './mock/uploads';
import { Coalescer } from './mock/wire';
import type { DeviceRecipe } from './recipes';
import { DEFAULT_SCENARIOS } from './scenarios';
import type { CamFault, ScenarioFlags } from './scenarios';
import type { TwinSnapshot, TwinTelemetry } from './telemetry';

export type { MockFrameRequest, MockFrameSource } from './mock/frameSource';

export class MockKinoDevice implements MockDeviceLike {
  readonly scenarios: ScenarioFlags = { ...DEFAULT_SCENARIOS };

  // Every random draw and every timestamp inside this class goes through
  // these two. Unseeded, they are Math.random/Date.now — same as before this
  // class took constructor options. Seeded, replay is byte-for-byte (§21).
  /** @internal */ readonly rng: () => number;
  /** @internal */ readonly now: () => number;

  /** @internal */ sink: ((data: Uint8Array) => void) | null = null;
  /** @internal */ forceCloseCb: (() => void) | null = null;
  /** @internal */ scenarioCb: (() => void) | null = null;
  // KINO Twin §5/§10 telemetry tap: additive, device-side observation surface
  // for the Twin's 3D view. Never a substitute for the raw KDP bytes above —
  // Studio reads only those; this Set exists for the simulator's own render.
  private readonly telemetryListeners = new Set<(e: TwinTelemetry) => void>();
  /** @internal */ readonly decoder = new FrameDecoder();
  // Sets, and each timer removes itself when it fires: one entry per received
  // frame otherwise piled up until the next detach, each holding its frame.
  /** @internal */ timers = new Set<ReturnType<typeof setTimeout>>();
  /** Timers for an in-flight capture's exposure → transfer → SD commit chain
   * (issue #75). Deliberately NOT connection-scoped: unplugging the host
   * cable right after CAMERA_CAPTURE acks must not lose the photograph —
   * the commit is device-internal. Reboot and dispose still cancel them. */
  private captureTimers = new Set<ReturnType<typeof setTimeout>>();
  /** @internal */ logTimer: ReturnType<typeof setTimeout> | null = null;
  /** @internal */ captureTimer: ReturnType<typeof setTimeout> | null = null;
  // On by default, so a bare fixture keeps a lively gallery and log for the
  // suites that page through them. A real idle D4 does not shoot on its own —
  // the Twin builds with this off, so every capture in the 3D view was
  // commanded by someone.
  /** @internal */ readonly ambientCaptures: boolean;
  /** The D1 body restarts with its USB port still open: no close reaches the host. */
  private readonly rebootKeepsPortOpen: boolean;

  // Set in the constructor, after this.now is available (see below).
  /** @internal */ bootedAt: number;
  private bootBlockedUntil = 0;
  /** @internal */ resetReason = 'power-on';
  /** @internal */ maintenance = false;
  /** When maintenance ends by itself; refreshed by ENTER and every FW_*. @internal */
  maintenanceUntil = 0;
  /**
   * The pack, as the Twin's own POWER tab models it. Twin-only: on D4-V1 no
   * sense divider or gauge bus reaches the P4 (contract D10), so this figure
   * goes on the wire only when the effective `powerTelemetry` capability is
   * true — never on a profile that pins a real build, and not on the demo
   * device either, because the firmware hardcodes the flag false.
   * @internal
   */
  batteryV = 4.02;
  /**
   * When a person last did something on the body — a press, a touch, a
   * capture. Feeds `displayStage`/`idleSeconds` in GET_POWER_STATUS the way
   * power.c's idle clock does: host traffic over KDP is deliberately not
   * activity, so a body left on the bench while Studio polls it dims and
   * sleeps exactly as the real one does.
   * @internal
   */
  lastActivityAt: number;
  /** End of the capture pipeline's hold on the cameras and the card — the
   * capture lock `SYNC_BENCH`, `STORAGE_BENCH` and `STORAGE_SELF_TEST` answer
   * BUSY against.
   * @internal
   */
  captureBusyUntil = 0;
  /** Set once the body's own shutter fired a capture; HWV_BTN_SHUTTER's evidence. @internal */
  shutterPressed = false;
  /** SELF_TEST runs one suite at a time (firmware: BUSY while it does). @internal */
  selfTestRunning = false;
  /** @internal */ sdFreeMB = 27431;
  /** @internal */ p4Fw = '0.4.56';
  // Set in the constructor: freshCams() draws from this.now()/this.randInt().
  /** @internal */ cams: Record<CamId, CamModel>;
  /** @internal */ config = defaultConfig();
  /** @internal */ calibration = neutralCalibration();
  /** @internal */ customRecipes = new Map<string, DeviceRecipe>();
  /** @internal */ customSounds = demoSounds();
  /** @internal */ soundSession: SoundSession | null = null;
  /** @internal */ soundSessionCounter = 500;
  /** @internal */ logBuffer: LogEntry[] = [];
  /** @internal */ fwSession: FwSession | null = null;
  /** @internal */ fwSessionCounter = 100;
  /** @internal */ fwStates: Record<TargetId, { state: FwTargetState; error?: string }> = {
    cam1: { state: 'idle' }, cam2: { state: 'idle' }, cam3: { state: 'idle' }, cam4: { state: 'idle' }, p4: { state: 'idle' },
    // `c6` exists because TargetId has six members now (the D4 carries a radio
    // coprocessor image). This device simulates no C6, so the state is idle
    // forever and FW_BEGIN refuses it — see handleFwBegin.
    c6: { state: 'idle' },
  };
  /** @internal */ camTimeouts = 0;
  /** @internal */ sdErrors = 0;
  /** @internal */ captureCounter = 137;
  /** @internal */ readonly media = new MockMediaStore({ now: () => this.now() });
  /** The body's own screen, for the Screen group (#246). Built in the
   * constructor: it reads the device clock.
   * @internal
   */
  readonly screenUi: MockScreen;
  /** @internal */ configRevision = 3;
  /** @internal */ uartBaud = 921600;
  /** KINO Twin §20 batterySag: end of the transient dip a capture just triggered. @internal */
  batterySagUntil = 0;
  /** KINO Twin §11: patch merged into GET_CAPABILITIES.capabilities; null = no override. @internal */
  capabilityOverrides: Record<string, boolean> | null = null;

  // ---- identity (04 §4 / §17) ----
  // deviceId is the unit. sessionId is this boot of it: a host that sees a
  // different one on reconnect knows every cached handle it holds is stale.
  /** @internal */ readonly deviceId = 'kino-000012';
  /** @internal */ bootCount = 1;
  /** @internal */ sessionId = 'boot-1';

  /* What this device's clock is worth. `unset` until a host sends its wall
   * clock on HELLO, which is the only way a body with no RTC ever learns the
   * date. A reboot puts it back to `persisted`, matching firmware: the stored
   * time survives, its accuracy does not. */
  /** `network` is reachable only through `setClockSource` — the mock has no
   * SNTP and will not claim one on its own.
   * @internal
   */
  clockSource: 'host' | 'network' | 'persisted' | 'unset' = 'unset';

  /**
   * Force the reported clock source, so a host can be tested against a radio
   * build's `network` (contract D16) without one on the bench. The precedence
   * rule `host > network > persisted > unset` is the firmware's; this setter
   * states an outcome rather than modelling it.
   */
  setClockSource(source: 'host' | 'network' | 'persisted' | 'unset') {
    this.clockSource = source;
  }
  // KINO Twin §11/§13 identity override, DEVICE_INFO only — HELLO always
  // answers product 'KINO' (apps/studio session.ts rejects anything else).
  /** @internal */ identity = { serial: 'KINO000012', hardwareRevision: 'V1', product: 'KINO' };

  // ---- network / roll (04 §7) ----
  // Set in the constructor: lastSeen draws from this.now().
  /** @internal */ networks: SavedNetwork[];
  /** @internal */ roll: RollState | null = null;
  /** The server credential is write-only configuration and never leaves GET_CONFIG. @internal */
  rollCredentials: { deviceId: string; deviceToken: string; serverUrl: string } | null = null;
  /** @internal */ rollCounter = 0;
  /** @internal */ uploads: UploadQueue = { pending: 0, uploading: 0, failed: 0, uploaded: 118 };
  /** @internal */ uploadTimer: ReturnType<typeof setTimeout> | null = null;

  // ---- async jobs (04 §15) ----
  /** @internal */ jobs = new Map<string, JobState>();
  /** @internal */ jobCounter = 0;

  // ---- firmware profile + virtual sensor (issue #72) ----
  /** @internal */ firmwareProfileId: FirmwareProfileId = 'd4-sim-full';
  /** @internal */ frameSource: MockFrameSource | null = null;

  // ---- Milestone 1B bench diagnostics (issue #66) ----
  /** @internal */ storageWriteTest: 'none' | 'pass' | 'fail' = 'none';
  /** @internal */ storageMountAttempts = 1;
  /** memoryLeak scenario: node heap drained per capture, never recovered. @internal */
  leakKB = 0;
  /** @internal */ soakRunning = false;
  /** @internal */ linkStats: Record<CamId, LinkCounters> = {
    cam1: freshLinkCounters(),
    cam2: freshLinkCounters(),
    cam3: freshLinkCounters(),
    cam4: freshLinkCounters(),
  };

  // ---- outbound shaping (04 §19 split / coalesced frames) ----
  /** @internal */ readonly coalescer = new Coalescer(COALESCE_WINDOW_MS, (bytes) => emit(this, bytes));

  // Each OV3660 free-runs on its own clock. Phase = where that sensor sits
  // in its frame cycle relative to CAM2. Untouched sensors start scattered
  // across the whole 33 ms frame interval, which is the real synchronization
  // problem — the GPIO edge is common, the frame timelines are not.
  /** @internal */ readonly frameIntervalUs = 33_333;
  /** @internal */ camPhaseUs: Record<CamId, number> = {
    cam1: 7_420,
    cam2: 0,
    cam3: 21_880,
    cam4: 2_910,
  };
  /** @internal */ phaseAligned = false;

  /**
   * Unseeded (no opts, the default): behavior is exactly what it was before
   * this constructor existed — Math.random()/Date.now() throughout.
   * Seeded: one mulberry32 stream (module `seeded()`) drives every random
   * draw, and every timestamp comes from `now` instead of the wall clock, so
   * the same seed + the same inbound bytes reproduce the same outbound bytes.
   */
  constructor(opts?: { seed?: number; now?: () => number; ambientCaptures?: boolean; rebootKeepsPortOpen?: boolean }) {
    this.rng = opts?.seed !== undefined ? seeded(opts.seed) : Math.random;
    this.now = opts?.now ?? Date.now;
    this.ambientCaptures = opts?.ambientCaptures ?? true;
    this.rebootKeepsPortOpen = opts?.rebootKeepsPortOpen ?? false;
    // These used to be field initializers, but they draw from this.now()/
    // this.randInt() and so must run after the two lines above.
    this.bootedAt = this.now();
    this.lastActivityAt = this.now();
    this.cams = this.freshCams('0.4.56');
    /* A condition the body's SETTINGS would list under STATUS: the card
     * missing or full, or a lens not answering (conditions.h). */
    this.screenUi = new MockScreen(
      this.now,
      (msg) => this.log('P4', msg),
      () =>
        this.scenarios.sdMissing || this.scenarios.sdFull || CAM_IDS.some((id) => !cameraInfo(this, id).online),
    );
    this.networks = [
      { ssid: 'kino-bench', password: 'benchwifi2026', security: 'wpa2', autoJoin: true, lastSeen: this.now() - 40_000 },
      { ssid: 'loft-guest', password: 'partytime', security: 'wpa2', autoJoin: false, lastSeen: null },
    ];
  }

  /** @internal */
  rand(lo: number, hi: number): number {
    return lo + this.rng() * (hi - lo);
  }

  /** @internal */
  randInt(lo: number, hi: number): number {
    return Math.round(this.rand(lo, hi));
  }

  /** @internal */
  pick<T>(arr: T[]): T {
    return arr[Math.floor(this.rng() * arr.length)];
  }

  /** ISO timestamp fields (calibration's *At markers) route through this.now() too. @internal */
  nowIso(): string {
    return new Date(this.now()).toISOString();
  }

  private freshCams(fw: string): Record<CamId, CamModel> {
    const cam = (): CamModel => ({
      fw,
      lastCaptureAt: this.now() - this.randInt(40_000, 300_000),
      jpegKB: this.randInt(320, 520),
      durationMs: this.randInt(140, 260),
      gpioSkewUs: this.randInt(80, 400),
      uartErrors: this.randInt(0, 2),
      updating: false,
      rebootUntil: 0,
      armedUntil: 0,
      fault: null,
      sensorProfile: 'OV3660',
      focus: null,
      exposureUs: 16_667 + this.randInt(-400, 400),
      viewfinder: freshViewfinder(),
    });
    return { cam1: cam(), cam2: cam(), cam3: cam(), cam4: cam() };
  }

  /**
   * Swap one camera node's sensor profile (audit #55). OV5640_AF grows a
   * focus surface; OV3660 has none. The device-level autofocus capability is
   * derived, never assumed — one AF module on the bench is enough to light
   * the surface for that camera only.
   */
  setSensorProfile(id: CamId, profile: 'OV3660' | 'OV5640_AF'): void {
    const cam = this.cams[id];
    cam.sensorProfile = profile;
    cam.focus =
      profile === 'OV5640_AF'
        ? { mode: this.config.wiggle.focusMode ?? 'party-auto', state: 'idle', vcmPosition: null, estimatedDistanceM: null, locked: false }
        : null;
    this.log('P4', `${id.toUpperCase()} sensor profile: ${profile}`);
    this.scenarioCb?.();
  }

  /** @internal */
  hasAutofocus(): boolean {
    return CAM_IDS.some((id) => this.cams[id].sensorProfile === 'OV5640_AF');
  }

  /** @internal */
  afCams(): CamId[] {
    return CAM_IDS.filter((id) => this.cams[id].sensorProfile === 'OV5640_AF' && !this.busUnreachable(id));
  }

  // ---- transport binding ----

  bootDelayMs(): number {
    return Math.max(0, this.bootBlockedUntil - this.now());
  }

  attach(sink: (data: Uint8Array) => void, onForceClose: () => void) {
    this.sink = sink;
    this.forceCloseCb = onForceClose;
    this.emitTelemetry({ t: 'link', connected: true });
    this.decoder.reset();
    // A real ESP32 prints its ROM banner into the same UART the protocol uses.
    // The first thing a host reads after opening the port is that noise, and
    // the decoder has to resync out of it before it sees a frame (04 §19).
    if (this.scenarios.bootSpew) emitBootSpew(this);
    startAmbient(this);
    // Resume a backlog that was left mid-drain by the previous connection.
    if (this.scenarios.uploadBacklog) armUploadDrain(this);
  }

  detach() {
    this.sink = null;
    this.forceCloseCb = null;
    this.emitTelemetry({ t: 'link', connected: false });
    stopAmbient(this);
    for (const t of this.timers) clearTimeout(t);
    this.timers.clear();
    // A soak run is scheduled on those timers, so it ends with them; left
    // set, the capture lock would read busy for the life of the mock.
    this.soakRunning = false;
    this.coalescer.cancel();
    // The queue keeps its counts, but nothing of this device may outlive the
    // connection that opened it — a stray timer keeps a whole process up.
    stopUploadDrain(this);
  }

  receive(data: Uint8Array) {
    for (const frame of this.decoder.push(data)) {
      this.handleFrame(frame);
    }
  }

  onScenarioChange(cb: () => void) {
    this.scenarioCb = cb;
  }

  setScenario<K extends keyof ScenarioFlags>(key: K, value: ScenarioFlags[K]) {
    this.scenarios[key] = value;
    this.emitTelemetry({ t: 'scenario', key, value: Boolean(value) });
    // CAM1 offline is now a per-camera fault (04 §20); this flag just
    // mirrors it so Studio's simulator panel keeps its one-button toggle.
    // setCamFault does its own logging and keeps scenarios.offlineCameraNode
    // in sync, including when a caller sets the fault directly.
    if (key === 'offlineCameraNode') {
      this.setCamFault('cam1', value ? 'offline' : null);
      return; // setCamFault already notifies observers after synchronizing the mirrored flag.
    }
    if (key === 'sdMissing') this.log('SD', value ? 'card removed' : 'card inserted, mounted');
    if (key === 'lowBattery' && value) { this.batteryV = 3.42; this.log('PWR', 'battery low 3.42 V'); }
    if (key === 'lowBattery' && !value) this.batteryV = 3.96;
    if (key === 'largeGallery2k') this.media.resize(value ? LARGE_GALLERY_SIZE : DEMO_GALLERY_SIZE);
    if (key === 'mediaInfoAsShipped') {
      this.media.setMediaInfoAsShipped(Boolean(value));
      this.log('SD', value ? 'MEDIA_INFO: no per-file sha256, no meta block' : 'MEDIA_INFO: digests and meta computed');
    }
    if (key === 'uploadBacklog') setUploadBacklog(this, Boolean(value));
    if (key === 'bootSpew' && value) emitBootSpew(this);
    this.scenarioCb?.();

    // These are actions, not states: arming them makes the device do
    // something once, so the panel never shows a stuck ON — dropFirstHello
    // disarms itself at the next HELLO instead, since the action is "skip
    // one reply", not "do something right now".
    if (key === 'disconnect' && value) {
      this.scenarios.disconnect = false;
      this.log('P4', 'usb host link dropped');
      dropLink(this);
      this.scenarioCb?.();
    }
    if (key === 'sessionRestart' && value) {
      this.scenarios.sessionRestart = false;
      this.reboot('session-restart');
      this.scenarioCb?.();
    }
    // A blown fuse force-closes the current link like a dead rail, but the
    // fault itself is a persisted hardware state, not a one-shot action —
    // GET_POWER_STATUS keeps reporting it blown on the next connection.
    if (key === 'fuseBlown' && value) {
      this.log('PWR', 'fuse blown — 5V rail dead');
      dropLink(this);
      this.scenarioCb?.();
    }
    // SW6106 light-load auto-shutdown: same dead-rail outcome as the fuse,
    // but a one-shot event rather than persisted damage — the converter
    // restarts on the next power cycle. Threshold and timing are
    // NEEDS_HARDWARE_VALIDATION; only the outcome is injectable.
    if (key === 'sw6106Shutdown' && value) {
      this.scenarios.sw6106Shutdown = false;
      this.log('PWR', 'SW6106 light-load shutdown — 5V rail off');
      dropLink(this);
      this.scenarioCb?.();
    }
  }

  /** Boot/session ID of the current run (04 §17). Changes on every reboot. */
  currentSessionId(): string {
    return this.sessionId;
  }

  /**
   * Model a watchdog/soft restart whose USB CDC endpoint remains open. Real
   * firmware can reboot behind the same browser SerialPort, so Studio must
   * notice the new session via HELLO rather than a transport-close event.
   */
  restartSessionInPlace(reason = 'soft-restart'): void {
    this.bootCount++;
    this.sessionId = `boot-${this.bootCount}`;
    if (this.clockSource === 'host') this.clockSource = 'persisted';
    this.jobs.clear();
    // The soak's completion callback finds its job gone and returns early,
    // so the flag is cleared here or never.
    this.soakRunning = false;
    this.resetReason = reason;
    this.emitTelemetry({ t: 'reboot', sessionId: this.sessionId, reason });
  }

  // ---- telemetry tap + public snapshot (KINO Twin §5 / §10) ----
  // A second, additive channel alongside the raw KDP wire: the Twin's 3D view
  // reads this, Studio never does (§10/§20 — no side-channel around protocol
  // behavior). Multiple subscribers; delivery is synchronous and best-effort,
  // so one listener throwing never blocks the others or the device itself.

  onTelemetry(cb: (e: TwinTelemetry) => void): () => void {
    this.telemetryListeners.add(cb);
    return () => this.telemetryListeners.delete(cb);
  }

  /** @internal */
  emitTelemetry(e: TwinTelemetry): void {
    for (const cb of this.telemetryListeners) {
      try {
        cb(e);
      } catch {
        // best-effort: a bad subscriber must not break delivery to the rest.
      }
    }
  }

  /** A read-only, point-in-time view of device state for the Twin's 3D render. */
  twinSnapshot(): TwinSnapshot {
    const activeProfile = FIRMWARE_PROFILES[this.firmwareProfileId];
    const camSnapshot = (id: CamId) => {
      const cam = this.cams[id];
      return {
        fw: this.camFirmware(id),
        phaseUs: Math.round(this.effectivePhaseUs(id)),
        uartErrors: cam.uartErrors,
        jpegKB: cam.jpegKB,
        durationMs: cam.durationMs,
        gpioSkewUs: cam.gpioSkewUs,
        fault: cam.fault,
        updating: cam.updating,
        exposureUs: cam.exposureUs,
        focus: cam.focus ? { ...cam.focus } : null,
      };
    };
    // Same predicate NETWORK_STATUS answers with (handleNetwork, below).
    const wifiActive = this.scenarios.wifiLost ? null : this.networks.find((n) => n.autoJoin) ?? null;
    return {
      sessionId: this.sessionId,
      maintenance: this.maintenance,
      batteryV: this.batteryV,
      sdPresent: !this.scenarios.sdMissing,
      sdFreeMB: this.scenarios.sdMissing || this.scenarios.sdFull ? 0 : this.sdFreeMB,
      uartBaud: this.uartBaud,
      frameIntervalUs: this.frameIntervalUs,
      phaseAligned: this.phaseAligned,
      p4Fw: this.p4Fw,
      firmwareProfile: this.firmwareProfileId,
      simulatedFuture: activeProfile.simulatedFuture,
      flashEnabled: this.config.wiggle.flash,
      cams: {
        cam1: camSnapshot('cam1'),
        cam2: camSnapshot('cam2'),
        cam3: camSnapshot('cam3'),
        cam4: camSnapshot('cam4'),
      },
      roll: { joined: this.roll !== null, name: this.roll?.name ?? null },
      uploads: { ...this.uploads },
      wifi: wifiActive ? 'connected' : 'offline',
      scenarios: { ...this.scenarios },
    };
  }

  // ---- per-camera faults (KINO Twin §20) ----
  // Separate from ScenarioFlags: these target one of four cameras, not the
  // whole device. offline/power-open take the camera off the bus entirely
  // (per-cam commands NACK CAM_OFFLINE, CAMERA_STATUS/SELF_TEST report it);
  // the rest degrade a still-answering camera in one specific way.

  // ---- the body's own screen ----
  //
  // KINO Twin runs the P4 firmware's ui.c in the browser against this device,
  // the way the camera runs it against its own modules, so the screens need
  // what those modules give them: the config store to read, the card to page,
  // the shutter to fire. These are in-process reads and the same state changes
  // SET_CONFIG, CAMERA_CAPTURE and REBOOT make - never a side channel that
  // leaves a host looking at a device that did something it was not told.

  /** The config document, as the body's config_store reads it. */
  readConfig(): KinoConfig {
    return structuredClone(this.config);
  }

  /** A setting written on the body's own screen: merged and revisioned
   * exactly as SET_CONFIG merges a host's patch. */
  applyConfigPatch(patch: Partial<KinoConfig>): number {
    this.lastActivityAt = this.now();
    this.config = deepMerge(this.config, patch);
    this.configRevision++;
    this.log('P4', `config updated from the body (revision ${this.configRevision})`);
    return this.configRevision;
  }

  /** The card's captures, for the body's gallery and photograph screens. */
  mediaStore(): MockMediaStore {
    return this.media;
  }

  /** The shutter on the body. Same pipeline and the same one refusal as a
   * host-triggered CAMERA_CAPTURE. */
  requestCapture(source: string): boolean {
    this.lastActivityAt = this.now();
    if (/shutter|button/i.test(source)) this.shutterPressed = true;
    if (this.scenarios.sdFull) {
      this.log('P4', `capture refused (${source}) — SD card full`);
      return false;
    }
    this.log('P4', `capture requested by ${source}`);
    simulateCapture(this);
    return true;
  }

  /** POWER → RESTART on the body: esp_restart(). */
  requestReboot(reason: string): void {
    this.reboot(reason);
  }

  /** The looks the LOOK screen pages through: factory, then the card's own,
   * in the order GET_RECIPES lists them. */
  recipesForBody(): { id: string; name: string }[] {
    return [...FACTORY_RECIPES, ...this.customRecipes.values()].map((r) => ({ id: r.id, name: r.name }));
  }

  /** The shutter clips on the card, for the SOUND screen's picker. */
  soundsForBody(): { id: string; name: string }[] {
    return [...this.customSounds.values()].map((s) => ({ id: s.info.id, name: s.info.name }));
  }

  setCamFault(cam: CamId, fault: CamFault | null): void {
    const model = this.cams[cam];
    if (model.fault === fault) return;
    const wasDown = model.fault === 'offline' || model.fault === 'power-open';
    model.fault = fault;
    this.emitTelemetry({ t: 'camFault', cam, fault });
    const label = cam.toUpperCase();
    const src = ('C' + cam.slice(-1)) as LogSource;
    if (fault === 'offline') this.log('P4', `${label} link lost — no response on camera bus`);
    else if (fault === 'power-open') this.log('PWR', `no 5V rail on ${label}`);
    else if (wasDown) this.log('P4', `${label} link re-established`);
    else if (fault) this.log(src, `fault injected: ${fault}`);
    else this.log(src, 'fault cleared');
    // offlineCameraNode predates per-camera faults and stays as CAM1's mirror
    // so Studio's existing single-button panel keeps working.
    if (cam === 'cam1') this.scenarios.offlineCameraNode = fault === 'offline' || fault === 'power-open';
    this.scenarioCb?.();
  }

  camFault(cam: CamId): CamFault | null {
    return this.cams[cam].fault;
  }

  /** Simulated XIAO power-cycle (04 §20): the node goes briefly unreachable, then returns. */
  rebootCam(cam: CamId): void {
    const model = this.cams[cam];
    const src = ('C' + cam.slice(-1)) as LogSource;
    model.rebootUntil = this.now() + 1800;
    this.log(src, 'XIAO reboot');
    this.after(1800, () => this.log(src, 'OV3660 ready'));
    this.scenarioCb?.();
  }

  // ---- twin identity + tuning knobs (KINO Twin §11 / §13) ----

  /**
   * Feeds DEVICE_INFO only. HELLO always answers product 'KINO' regardless of
   * this patch — Studio's handshake (apps/studio/src/app/session.ts) rejects
   * any other product string, so the identity a Twin presents cannot change
   * what makes the connection recognizable as a KINO in the first place.
   */
  setIdentity(patch: { serial?: string; hardwareRevision?: string; product?: string }): void {
    this.identity = { ...this.identity, ...patch };
  }

  /** Test-only proof that the write-only Roll credential reached device-owned storage. */
  hasRollCredential(): boolean {
    return this.rollCredentials !== null;
  }

  /** Patch merged into GET_CAPABILITIES.capabilities; null clears any override. */
  overrideCapabilities(patch: Record<string, boolean> | null): void {
    this.capabilityOverrides = patch;
  }

  /** Plug in (or clear) the virtual sensor. See MockFrameSource. */
  setFrameSource(source: MockFrameSource | null): void {
    this.frameSource = source;
  }

  /**
   * Device-side tap (like onTelemetry, issue #75): read a committed capture's
   * stored files for the Twin's Roll development bridge. The SD card stays
   * the source of truth — an upload retry re-reads from here rather than
   * holding bytes in a second queue. Studio never uses this; it reads media
   * over KDP like a real host.
   */
  async readCaptureAssets(id: string): Promise<{
    kind: 'wiggle' | 'quad';
    ts: number;
    frames: { cam: number; bytes: Uint8Array }[];
    thumb: Uint8Array | null;
  } | null> {
    const summary = this.media.list().find((c) => c.id === id);
    if (!summary) return null;
    const frames: { cam: number; bytes: Uint8Array }[] = [];
    for (let cam = 0; cam < 4; cam++) {
      const bytes = await this.media.fileBytesByIndex(id, cam);
      if (bytes) frames.push({ cam, bytes });
    }
    return { kind: summary.kind, ts: summary.ts, frames, thumb: await this.media.thumb(id) };
  }

  /**
   * Render one frame through the registered frame source (issue #75). The
   * Twin's development bridge uses this for the Milestone-1 single-frame
   * ingest, where no group capture exists to commit. Null when no virtual
   * sensor is plugged in or the render fails.
   */
  async renderSourceFrame(req: MockFrameRequest): Promise<Uint8Array | null> {
    if (!this.frameSource) return null;
    const source = this.frameSource;
    return within(() => source(req), FRAME_SOURCE_TIMEOUT_MS);
  }

  /**
   * Pin the device to one firmware generation (issue #72). The dispatcher,
   * the capability report, the reported versions, and which camera links
   * answer all derive from the profile, so what the device claims and what
   * it answers cannot drift apart. Switching profiles resets per-camera
   * link faults for cameras the profile marks online.
   *
   * Like a flashed image, the profile survives reboots and factory reset.
   */
  setFirmwareProfile(id: FirmwareProfileId): void {
    const profile = FIRMWARE_PROFILES[id];
    this.firmwareProfileId = id;
    this.p4Fw = profile.p4Fw;
    CAM_IDS.forEach((camId, index) => {
      this.cams[camId].fw = profile.camFw;
      this.cams[camId].fault = profile.camsOnline[index] ? null : 'offline';
    });
    this.overrideCapabilities(profile.capabilities);
    this.log('P4', `firmware profile: ${profile.label}`);
    this.emitTelemetry({ t: 'profile', id });
    this.scenarioCb?.();
  }

  getFirmwareProfile(): FirmwareProfileId {
    return this.firmwareProfileId;
  }

  /** Twin-side equivalent of SET_LINK_BAUD — drives simulated transfer durations. */
  setUartBaud(baud: 921600 | 1500000 | 2000000 | 3000000 | 4000000 | 5000000): void {
    this.uartBaud = baud;
    this.log('P4', `camera UART baud set to ${baud}`);
  }

  /**
   * Resize the simulated card to an arbitrary count. The `largeGallery2k`
   * scenario is the one-click version of this; 07 §16 asks for 0 / 60 /
   * 2,000 / 10,000 rows, which is more sizes than a boolean can carry.
   */
  setGallerySize(count: number) {
    this.media.resize(count);
  }

  /**
   * Move the queue along by one item. The backlog scenario calls this on a
   * timer; a test calls it directly so its assertions do not race wall clock.
   * Either way the next automatic step is rescheduled from here, so a burst of
   * manual ticks can never be interleaved with a timer that was already due.
   */
  tickUploads() {
    // KINO Twin §18: an expired Roll auth token stalls the queue — nothing
    // moves until a fresh token would be issued, which this mock does not
    // model, so the stall is unconditional while the flag is armed.
    if (this.scenarios.rollTokenExpired) return;
    const q = this.uploads;
    const draining = this.uploadTimer !== null || this.scenarios.uploadBacklog;
    if (q.uploading > 0) {
      q.uploading--;
      q.uploaded++;
    }
    if (q.pending > 0) {
      q.pending--;
      q.uploading++;
    }
    this.emitTelemetry({ t: 'uploads', pending: q.pending, uploading: q.uploading, failed: q.failed, uploaded: q.uploaded });
    if (q.pending === 0 && q.uploading === 0) {
      stopUploadDrain(this);
      if (draining) this.log('P4', `upload queue drained — ${q.failed} failed`);
      return;
    }
    if (draining) armUploadDrain(this);
  }

  uploadQueue(): UploadQueue {
    return { ...this.uploads };
  }

  private schedule(set: Set<ReturnType<typeof setTimeout>>, ms: number, fn: () => void) {
    const handle = setTimeout(() => {
      set.delete(handle);
      fn();
    }, ms);
    set.add(handle);
  }

  /** @internal */
  after(ms: number, fn: () => void) {
    this.schedule(this.timers, ms, fn);
  }

  /** Like after(), but survives detach/dropLink — see captureTimers. @internal */
  afterCapture(ms: number, fn: () => void) {
    this.schedule(this.captureTimers, ms, fn);
  }

  /**
   * A restart the host asked for, scheduled so that hanging up cannot cancel
   * it. REBOOT and FACTORY_RESET answer first and act a moment later, and
   * `detach()` clears every `after()` timer — so a client that closes the
   * link as soon as it has its ack used to un-schedule the very thing it
   * asked for. Studio never saw it because Studio keeps the link open and
   * waits for the device to drop it; KINO Twin's own REBOOT button closes
   * immediately, so the button did nothing at all.
   * @internal
   */
  afterLifecycle(ms: number, fn: () => void) {
    this.schedule(this.captureTimers, ms, fn);
  }

  private clearCaptureTimers() {
    for (const t of this.captureTimers) clearTimeout(t);
    this.captureTimers.clear();
  }

  /** Power removed: an in-flight capture chain dies with the rails. The Twin
   * simulator calls this on POWER OFF; a mere link drop must NOT — see
   * captureTimers. */
  cancelInFlightCaptures(): void {
    this.clearCaptureTimers();
  }

  /** @internal */
  log(src: LogSource, msg: string) {
    const entry: LogEntry = { t: this.now(), src, msg };
    this.logBuffer.push(entry);
    if (this.logBuffer.length > 400) this.logBuffer.splice(0, this.logBuffer.length - 400);
    sendEvent(this, Evt.LOG, entry);
    this.emitTelemetry({ t: 'log', entry });
  }

  private handleFrame(frame: Frame) {
    if (frame.version !== PROTOCOL_VERSION) {
      respondError(this, frame, 'BAD_VERSION', `Protocol ${frame.version} not supported`);
      return;
    }
    const latency = this.scenarios.delayedResponses
      ? this.randInt(SLOW_RESPONSE_MS[0], SLOW_RESPONSE_MS[1])
      : frame.type === Cmd.FW_CHUNK
        ? this.randInt(4, 10)
        : this.randInt(8, 26);
    this.after(latency, () => this.dispatch(frame));
  }

  /** offline/power-open: the node doesn't answer the camera bus at all. @internal */
  busUnreachable(id: CamId): boolean {
    const fault = this.cams[id].fault;
    return fault === 'offline' || fault === 'power-open';
  }

  /** Bus-unreachable, or reachable but unable to produce a frame at all. @internal */
  camDown(id: CamId): boolean {
    return this.busUnreachable(id) || this.cams[id].fault === 'sensor-missing';
  }

  /** @internal */
  anyCamDown(): boolean {
    return CAM_IDS.some((id) => this.camDown(id));
  }

  /** KINO Twin §20 nodeFwMismatch: CAM4 reports an out-of-date build. @internal */
  camFirmware(id: CamId): string {
    return id === 'cam4' && this.scenarios.nodeFwMismatch ? '0.0.9' : this.cams[id].fw;
  }

  /** KINO Twin §20 vsyncOffsetLarge: CAM3's phase jumps far outside frame-plausible range. @internal */
  effectivePhaseUs(id: CamId): number {
    return id === 'cam3' && this.scenarios.vsyncOffsetLarge ? 31_000 : this.camPhaseUs[id];
  }

  /** Single source of truth for both the capability report and the dispatcher. @internal */
  supportsNetworkRoll(): boolean {
    return !this.scenarios.legacyFirmware && !this.scenarios.unsupportedCommands;
  }

  /** Milestone 1B bench diagnostics — same rule: the flag and the gate agree. @internal */
  supportsBench(): boolean {
    return !this.scenarios.legacyFirmware && !this.scenarios.unsupportedCommands;
  }

  /** The Screen group (#246) — same rule: `screenControl` and the gate agree. @internal */
  supportsScreen(): boolean {
    return !this.scenarios.legacyFirmware && !this.scenarios.unsupportedCommands;
  }

  /** What the screen is showing, for tests and the Twin. */
  screenState(): { screen: string; plate: boolean } {
    return this.screenUi.current;
  }

  /** Set once a checksummed capture succeeded this session — feeds the
   * hardware-validation registry the same way real firmware marks items.
   * @internal
   */
  captureProven = false;
  /** Set once a STORAGE_BENCH read-back verified — what earns SD_LDO_CH4. @internal */
  benchProven = false;

  /**
   * Error boundary around the whole command surface.
   *
   * `dispatch` runs inside a `setTimeout`, so a throw here has nowhere to go:
   * it surfaces as an unhandled exception that takes the mock down mid-session
   * and leaves every host request after it waiting on a reply that will never
   * come. A payload that is not JSON was enough to do it — `decodeJson` throws
   * and nearly every handler calls it first. Real firmware answers
   * `BAD_REQUEST` to a payload it cannot parse; so does this, and a fuzzing
   * host now gets a NACK per bad frame instead of one dead device.
   *
   * Handlers that continue on a promise carry their own catch (`handleMedia`
   * is the pattern) — this boundary only covers the synchronous path.
   */
  private dispatch(frame: Frame) {
    try {
      dispatchCommand(this, frame);
    } catch (err) {
      respondError(this, frame, 'BAD_REQUEST', err instanceof Error ? err.message : String(err));
    }
  }

  /** The capture lock, as the diagnostics see it: a shot in flight or a soak run. @internal */
  captureBusy(): boolean {
    return this.soakRunning || this.now() < this.captureBusyUntil;
  }

  /** Per-camera viewfinder rate, tenths of a frame per second, from recent frames. @internal */
  viewfinderFpsX10(id: CamId): number {
    const stamps = this.cams[id].viewfinder.stamps;
    if (stamps.length < 2) return 0;
    const span = stamps[stamps.length - 1] - stamps[0];
    if (span <= 0) return 0;
    return Math.round(((stamps.length - 1) * 10_000) / span);
  }

  getCalibration() {
    return this.calibration;
  }

  /** @internal */
  reboot(reason: string) {
    stopAmbient(this);
    for (const t of this.timers) clearTimeout(t);
    this.timers.clear();
    this.clearCaptureTimers(); // a capture mid-commit dies with the boot
    // 04 §17: every boot gets a new session ID, so a host that reconnects can
    // tell a rebooted device from the one it was already talking to. Anything
    // scoped to the old boot — running jobs, upload progress — died with it.
    this.bootCount++;
    this.sessionId = `boot-${this.bootCount}`;
    this.emitTelemetry({ t: 'reboot', sessionId: this.sessionId, reason });
    this.jobs.clear();
    this.coalescer.cancel();
    stopUploadDrain(this);
    this.resetReason = reason;
    this.bootedAt = this.now() + 2500;
    this.lastActivityAt = this.bootedAt;
    this.captureBusyUntil = 0;
    this.selfTestRunning = false;
    this.soakRunning = false;
    this.bootBlockedUntil = this.now() + 2500;
    this.maintenance = false;
    this.fwStates.p4 = { state: 'idle' };
    for (const id of CAM_IDS) this.fwStates[id] = { state: 'idle' };
    if (this.rebootKeepsPortOpen) return;
    const closeCb = this.forceCloseCb;
    this.sink = null;
    this.forceCloseCb = null;
    closeCb?.();
  }
}

