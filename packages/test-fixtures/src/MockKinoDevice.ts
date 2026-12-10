// The demo KINO. Implements the device side of the framed protocol so the
// full stack above the transport (decoder, client, device facade, UI) runs
// unchanged against it. State survives simulated reboots, like real NVS.

import { Cmd, Evt, FrameFlags, PROTOCOL_VERSION } from '@kino/kdp';
import { FrameDecoder, encodeFrame, encodeJson, decodeJson } from '@kino/kdp';
import type { Frame } from '@kino/kdp';
import type {
  CamId,
  CameraFocus,
  CameraInfo,
  CameraLinkStats,
  CamCalibration,
  FocusMode,
  HwValidationItem,
  KinoConfig,
  LogEntry,
  LogSource,
  MediaPivotResponse,
  Pivot,
  SelfTestCheck,
  StorageBenchPass,
  StorageBenchRequest,
  StorageBenchResult,
  StorageSelfTestPhase,
  StorageSelfTestResult,
  TargetId,
} from '@kino/kdp';
import { CAM_IDS, NEUTRAL_CAL } from '@kino/kdp';
import type { MockDeviceLike } from '@kino/kdp';
import type { DeviceRecipe } from './recipes';

/**
 * True when a firmware target is one of the camera nodes.
 *
 * Replaces the `target !== 'p4'` test that used to mean the same thing. It
 * stopped meaning it when TargetId gained `c6`: the radio coprocessor is not
 * the P4 and is not a camera either, and `this.cams[target]` for it is a
 * lookup into an object that has no such key.
 */
function isCamTarget(target: TargetId): target is CamId {
  return target !== 'p4' && target !== 'c6';
}
import { validateDeviceRecipe } from './recipes';
import { FACTORY_RECIPES } from './factoryRecipes';
import { BUILTIN_SHUTTER_SOUNDS, CONFIG_SCHEMA_VERSION, SOUND_NAME_MAX } from '@kino/kdp';
import type {
  SoundInfo,
  GetModesResponse,
  CameraArmResponse,
  PowerStatus,
  RuntimeStats,
  SyncBenchCameraEdges,
  SyncBenchRequest,
  SyncBenchResponse,
} from '@kino/kdp';
import { encodeWav, SOUND_SAMPLE_RATE } from './deviceAudio';
import { sha256Hex } from './sha256';
import type { ScenarioFlags, CamFault } from './scenarios';
import { DEFAULT_SCENARIOS } from './scenarios';
import { MockMediaStore, renderPreviewFrame } from './MockMediaStore';
import { MockScreen } from './MockScreen';
import type { ScreenReply } from './MockScreen';
import type { TwinTelemetry, TwinSnapshot } from './telemetry';
import { FIRMWARE_PROFILES, PROFILE_FOR_VERSION } from './firmwareProfiles';
import type { FirmwareProfileId } from './firmwareProfiles';
import { fitLogEntries } from './logBudget';

/**
 * A virtual sensor (issue #72): supplies real JPEG bytes for previews,
 * capture frames, and thumbnails — the Twin renders its 3D scene from each
 * camera's optical center and feeds the result here. Null (or a thrown
 * error) falls back to the synthesized placeholder art, so protocol tests
 * and the Node environment stay deterministic.
 */
export interface MockFrameRequest {
  cam: CamId;
  kind: 'preview' | 'capture' | 'thumb';
  width: number;
  height: number;
  phaseMs: number;
  /** The flash fires during this exposure (issue #75): config.wiggle.flash
   * held at capture time, minus the flashUnavailable fault. The frame source
   * lights the photograph accordingly; previews never flash. */
  flash?: boolean;
}
export type MockFrameSource = (req: MockFrameRequest) => Promise<Uint8Array | null> | Uint8Array | null;

// Per-camera UART link counters (Milestone 1B, CAMERA_LINK_STATS).
interface LinkCounters {
  rxFrames: number;
  txFrames: number;
  rxBytes: number;
  txBytes: number;
  crcErrors: number;
  decoderResyncs: number;
  timeouts: number;
  retries: number;
  duplicateFrames: number;
  lastSequence: number;
  latencyMaxMs: number;
  lastError: string | null;
}

function freshLinkCounters(): LinkCounters {
  return {
    rxFrames: 0, txFrames: 0, rxBytes: 0, txBytes: 0, crcErrors: 0,
    decoderResyncs: 0, timeouts: 0, retries: 0, duplicateFrames: 0,
    lastSequence: 0, latencyMaxMs: 0, lastError: null,
  };
}

/** mulberry32 — a job that reports numbers has to report the same ones twice. */
function seeded(seed: number): () => number {
  let a = seed >>> 0;
  return () => {
    a |= 0;
    a = (a + 0x6d2b79f5) | 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

function defaultConfig(): KinoConfig {
  return {
    mode: 'wiggle',
    wiggle: {
      resolution: '1600x1200',
      flash: true,
      fps: 10,
      /** Firmware 0.4.23 default, matched here so the mock and a fresh camera
       * agree: continuous 1-2-3-4-snap, as the reference reel plays. */
      loop: 'continuous',
      direction: 'ltr',
      recipeId: 'party-neg',
      previewCam: 'cam2',
      jpegQuality: 86,
      denoise: 1,
      sharpness: 1,
      saveOriginals: true,
    },
    quad: {
      flash: true,
      slots: {
        cam1: { recipeId: 'party-neg', exposureBias: 0, gain: 'auto', flash: 'fire', colorMode: 'recipe', note: '' },
        cam2: { recipeId: 'motion', exposureBias: 0.3, gain: 'low', flash: 'skip', colorMode: 'recipe', note: 'blur' },
        cam3: { recipeId: 'raw-digi', exposureBias: 0, gain: 'auto', flash: 'fire', colorMode: 'recipe', note: 'raw' },
        cam4: { recipeId: 'mono', exposureBias: -0.3, gain: 'high', flash: 'fire', colorMode: 'mono', note: 'b/w' },
      },
    },
    shoot: {
      flashMode: 'auto',
      viewfinder: 'cam2',
      previewQuality: 'normal',
      shutterSound: 'cheap-digi',
      volume: 6,
      displayAfterShotS: 2,
      // Firmware 0.4.73: the finder view on the body's screen. Studio shows
      // no control; it rides a config round trip untouched.
      finder: 'one',
    },
    body: {
      // Default is the empty string, not a demo name: an unnamed camera is
      // what a body ships as, and the About screen shows the serial until
      // someone types one. SET_CONFIG merges body fields, so it round-trips
      // like every other one.
      name: '',
      brightness: 7,
      autoDimS: 20,
      sleepS: 120,
      camIdleTimeoutS: 180,
      sounds: { startup: true, ui: false, save: true, warning: true },
      buttons: { fn: 'flash', slide: 'mode' },
    },
  };
}

/** A MEDIA_PIVOT pin off the wire: `{x, y}`, both numbers in 0..1. Undefined when it is not one. */
function parsePivot(raw: unknown): Pivot | undefined {
  if (!raw || typeof raw !== 'object') return undefined;
  const { x, y } = raw as { x?: unknown; y?: unknown };
  const ok = (v: unknown): v is number => typeof v === 'number' && Number.isFinite(v) && v >= 0 && v <= 1;
  return ok(x) && ok(y) ? { x, y } : undefined;
}

function neutralCalibration() {
  return {
    reference: 'cam2' as CamId,
    cams: {
      cam1: { ...NEUTRAL_CAL },
      cam2: { ...NEUTRAL_CAL },
      cam3: { ...NEUTRAL_CAL },
      cam4: { ...NEUTRAL_CAL },
    },
    capturedAt: null as string | null,
    saved: true,
    order: ['cam1', 'cam2', 'cam3', 'cam4'] as [CamId, CamId, CamId, CamId],
    orderVerifiedAt: null as string | null,
    spacingMm: [0, 19, 38, 57] as [number, number, number, number],
    spacingSource: 'nominal' as 'nominal' | 'measured',
    flash: {
      level: 'medium' as 'low' | 'medium' | 'high',
      distance: '1-2' as '0.5-1' | '1-2' | '2-3',
      calibratedAt: null as string | null,
    },
  };
}

interface FwSession {
  id: number;
  target: TargetId;
  size: number;
  sha256: string;
  version: string;
  received: number;
  failAt: number | null; // byte offset at which to inject a failure
  // The received image, assembled by offset so duplicated or re-sent chunks
  // land idempotently. Held so FW_END can actually verify sha256 — a
  // reference device that answers `verified: true` without hashing teaches
  // Studio to trust theatre.
  image: Uint8Array;
}

interface SoundSession {
  id: number;
  info: SoundInfo;
  data: Uint8Array;
  received: number;
}

const MAX_CUSTOM_SOUNDS = 8;
const MAX_SOUND_KB = 128;
/**
 * The id pattern firmware checks (contract D18). Mirrored here rather than
 * loosened: the id becomes a path under /sdcard/KINO/SOUNDS, and a mock that
 * accepted `../../x` or a 60-character slug let a host build an upload the
 * bench rejects at the first byte.
 */
const SOUND_ID_RE = /^snd-[a-z0-9-]{1,19}$/;

/**
 * The viewfinder's drop reasons, keyed exactly as `vf_drop_str()` names them
 * (firmware/p4/main/viewfinder.c) so a field on the wire and a line in the
 * log cannot drift apart. Every key is always present, zero or not — a host
 * reads a rate off two readings and a missing key is not a zero.
 */
const VIEWFINDER_DROP_REASONS = ['noLink', 'empty', 'oversize', 'shortRead', 'decode'] as const;

/** How many recent preview frames the per-camera fps estimate is taken over. */
const VIEWFINDER_FPS_WINDOW = 8;

/**
 * `network.apiBase` as `pure_api_base_ok()` accepts it (firmware/p4/main/pure.c,
 * contract README D3): a scheme, a host, an optional numeric port, and nothing
 * after — no path, no trailing slash, no credentials, no query, and at most
 * 96 characters of printable ASCII.
 */
const API_BASE_MAX = 96;
const API_BASE_RE = /^https?:\/\/[^\s@?#\/:]+(?::\d+)?$/;

/**
 * The SYNC_BENCH bounds `handle_sync_bench` enforces
 * (firmware/p4/main/kdp_server.c). `gapMs` floors at twice the node's 10 ms
 * sync-input dead time; anything outside either range is INVALID_ARGUMENT.
 */
const SYNC_BENCH_MAX_PULSES = 200;
const SYNC_BENCH_MIN_GAP_MS = 20;
const SYNC_BENCH_MAX_GAP_MS = 1000;
/** `CAPTURE_TRIGGER_PULSE_US` — the width of one shared-SYNC pulse. */
const SYNC_PULSE_WIDTH_US = 100;
/** The node's sync-input dead time, in microseconds (0.4.31). */
const SYNC_NODE_DEADTIME_US = 10_000;

/**
 * STORAGE_BENCH clamps rather than refuses (contract commands.md,
 * "STORAGE_BENCH — 0x4c"): these are `storage_bench()`'s bounds and defaults.
 */
const STORAGE_BENCH_SIZE_KB = { min: 64, max: 8192, default: 1024 } as const;
const STORAGE_BENCH_BLOCK_KB = { min: 4, max: 128, default: 32 } as const;
const STORAGE_BENCH_PASSES = { min: 1, max: 8, default: 1 } as const;
/** The 64 KiB run every STORAGE_BENCH reply carries as `small`. */
const STORAGE_BENCH_SMALL_KB = 64;

/** Captures on the card in the demo party, and under the 04 §19 2k scenario. */
const DEMO_GALLERY_SIZE = 22;
const LARGE_GALLERY_SIZE = 2048;

/** How often the backed-up upload queue moves one item along. */
const UPLOAD_TICK_MS = 1200;

/**
 * A virtual sensor gets this long to hand back a frame before the device
 * gives up on it and answers from synthesis instead.
 *
 * The frame source is a callback into a renderer the device does not own —
 * in KINO Twin it is a WebGL readback on the browser's main thread. A
 * rejection was already handled, but a render that simply never settles was
 * not: CAMERA_PREVIEW awaited it before responding, so one stuck render left
 * the request unanswered, the client's slot occupied, and every command
 * behind it timing out. Adding subjects to the Twin stage makes renders slow
 * enough to overlap, which is when that showed up.
 */
const FRAME_SOURCE_TIMEOUT_MS = 1500;
/** Maintenance ends by itself this long after the last ENTER_MAINTENANCE or
 * FW_* command, as on the D4-V1 (firmware 0.4.62, PURE_MAINT_HOLD_MS). */
const MAINT_HOLD_MS = 600_000;

/**
 * Resolves to null when `produce` throws, rejects, or takes longer than
 * `ms`, so awaiting a frame source can never hang a request. It takes a
 * thunk rather than a promise because a source is free to throw
 * synchronously, and that has to fall back to synthesis too.
 */
function within<T>(produce: () => Promise<T> | T, ms: number): Promise<T | null> {
  let timer: ReturnType<typeof setTimeout> | undefined;
  const guard = new Promise<null>((resolve) => {
    timer = setTimeout(() => resolve(null), ms);
  });
  const attempt = (async () => produce())().catch(() => null);
  return Promise.race([attempt, guard]).finally(() => {
    if (timer !== undefined) clearTimeout(timer);
  });
}

/**
 * A command's normal turnaround, and what `delayedResponses` stretches it to.
 * The slow figure sits under the client's 3 s default so commands crawl rather
 * than fail — the point of 04 §19's "delayed responses" is a device that is
 * technically alive, which is harder on a UI than one that is plainly gone.
 */
const SLOW_RESPONSE_MS: [number, number] = [1400, 2400];

/**
 * How long the coalescing scenario holds outbound frames before flushing them
 * as one write. Comfortably wider than the 8–26 ms dispatch latency, so two
 * commands issued together reliably come back in a single read — the point of
 * the scenario is that grouping, not the delay.
 */
const COALESCE_WINDOW_MS = 40;

/**
 * How long CAMERA_ARM keeps the sensors primed before they fall back to
 * `ready`. There is no CAMERA_DISARM in the protocol — the capture and this
 * deadline are the only two exits, so the deadline has to exist.
 */
const ARM_WINDOW_MS = 3000;

/** One demo clip so the simulator shows the custom-sound flow populated. */
function demoSounds(): Map<string, { info: SoundInfo; data: Uint8Array }> {
  const durationMs = 320;
  const frames = Math.round((SOUND_SAMPLE_RATE * durationMs) / 1000);
  const samples = new Float32Array(frames);
  for (let i = 0; i < frames; i++) {
    const t = i / SOUND_SAMPLE_RATE;
    samples[i] = Math.sin(2 * Math.PI * 1318.5 * t) * Math.exp(-t * 9) * 0.6;
  }
  const data = encodeWav(samples, SOUND_SAMPLE_RATE);
  const info: SoundInfo = { id: 'snd-ding', name: 'ding', sizeBytes: data.length, durationMs };
  return new Map([[info.id, { info, data }]]);
}

interface CamModel {
  fw: string;
  lastCaptureAt: number;
  jpegKB: number;
  durationMs: number;
  gpioSkewUs: number;
  uartErrors: number;
  updating: boolean;
  rebootUntil: number;
  /**
   * CAMERA_ARM window. Zero means not armed. The capture clears it; so does
   * the deadline passing, which is the whole point of having one — a camera
   * that armed and never saw the trigger must not sit `armed` forever
   * pretending it is about to shoot.
   */
  armedUntil: number;
  /** KINO Twin §20 per-camera fault, independent of the device-wide ScenarioFlags. */
  fault: CamFault | null;
  /** Capability-driven sensor identity (audit #55): behavior keys off this,
   * never off a global assumption. OV3660 has no focus surface at all. */
  sensorProfile: 'OV3660' | 'OV5640_AF';
  /** Null on OV3660 — no lens to drive, nothing to report. */
  focus: CameraFocus | null;
  /** SIMULATED exposure window (audit #56) until real sensor timing exists. */
  exposureUs: number;
  /**
   * What the preview pump did on this channel (firmware 0.4.18+): frames
   * served, the timestamps of the last few for the fps estimate, and drops by
   * reason. Cumulative for the session, like the firmware's — two readings
   * give a rate.
   */
  viewfinder: {
    frames: number;
    stamps: number[];
    drops: Record<(typeof VIEWFINDER_DROP_REASONS)[number], number>;
  };
}

function freshViewfinder(): CamModel['viewfinder'] {
  return {
    frames: 0,
    stamps: [],
    drops: { noLink: 0, empty: 0, oversize: 0, shortRead: 0, decode: 0 },
  };
}

/** Saved Wi-Fi network as the device keeps it (05 §13). */
interface SavedNetwork {
  ssid: string;
  /** Never leaves the device. NETWORK_LIST reports MASKED_PASSWORD instead. */
  password: string;
  security: 'wpa2' | 'wpa3' | 'open';
  autoJoin: boolean;
  lastSeen: number | null;
}

/**
 * What NETWORK_LIST reports in place of a stored password (05 §13). The
 * device knows the secret; nothing that leaves the camera ever contains it.
 */
const MASKED_PASSWORD = '••••';

interface RollState {
  rollId: string;
  slug: string;
  guestUrl: string;
  name: string;
  role: 'host' | 'guest';
  joinedAt: number;
}

interface UploadQueue {
  pending: number;
  uploading: number;
  failed: number;
  uploaded: number;
}

/** A running async job (04 §15). */
interface JobState {
  id: string;
  cmd: number;
  step: number;
  steps: number;
}

const ROLL_WORDS = ['amber', 'harbor', 'meridian', 'saltbox', 'lantern', 'cobalt'];

export class MockKinoDevice implements MockDeviceLike {
  readonly scenarios: ScenarioFlags = { ...DEFAULT_SCENARIOS };

  // Every random draw and every timestamp inside this class goes through
  // these two. Unseeded, they are Math.random/Date.now — same as before this
  // class took constructor options. Seeded, replay is byte-for-byte (§21).
  private readonly rng: () => number;
  private readonly now: () => number;

  private sink: ((data: Uint8Array) => void) | null = null;
  private forceCloseCb: (() => void) | null = null;
  private scenarioCb: (() => void) | null = null;
  // KINO Twin §5/§10 telemetry tap: additive, device-side observation surface
  // for the Twin's 3D view. Never a substitute for the raw KDP bytes above —
  // Studio reads only those; this Set exists for the simulator's own render.
  private readonly telemetryListeners = new Set<(e: TwinTelemetry) => void>();
  private readonly decoder = new FrameDecoder();
  private timers: ReturnType<typeof setTimeout>[] = [];
  /** Timers for an in-flight capture's exposure → transfer → SD commit chain
   * (issue #75). Deliberately NOT connection-scoped: unplugging the host
   * cable right after CAMERA_CAPTURE acks must not lose the photograph —
   * the commit is device-internal. Reboot and dispose still cancel them. */
  private captureTimers: ReturnType<typeof setTimeout>[] = [];
  private logTimer: ReturnType<typeof setTimeout> | null = null;
  private captureTimer: ReturnType<typeof setTimeout> | null = null;
  // On by default, so a bare fixture keeps a lively gallery and log for the
  // suites that page through them. A real idle D4 does not shoot on its own —
  // the Twin builds with this off, so every capture in the 3D view was
  // commanded by someone.
  private readonly ambientCaptures: boolean;

  // Set in the constructor, after this.now is available (see below).
  private bootedAt: number;
  private bootBlockedUntil = 0;
  private resetReason = 'power-on';
  private maintenance = false;
  /** When maintenance ends by itself; refreshed by ENTER and every FW_*. */
  private maintenanceUntil = 0;
  /**
   * The pack, as the Twin's own POWER tab models it. Twin-only: on D4-V1 no
   * sense divider or gauge bus reaches the P4 (contract D10), so this figure
   * goes on the wire only when the effective `powerTelemetry` capability is
   * true — never on a profile that pins a real build, and not on the demo
   * device either, because the firmware hardcodes the flag false.
   */
  private batteryV = 4.02;
  /**
   * When a person last did something on the body — a press, a touch, a
   * capture. Feeds `displayStage`/`idleSeconds` in GET_POWER_STATUS the way
   * power.c's idle clock does: host traffic over KDP is deliberately not
   * activity, so a body left on the bench while Studio polls it dims and
   * sleeps exactly as the real one does.
   */
  private lastActivityAt: number;
  /** End of the capture pipeline's hold on the cameras and the card — the
   * capture lock `SYNC_BENCH`, `STORAGE_BENCH` and `STORAGE_SELF_TEST` answer
   * BUSY against. */
  private captureBusyUntil = 0;
  /** Set once the body's own shutter fired a capture; HWV_BTN_SHUTTER's evidence. */
  private shutterPressed = false;
  /** SELF_TEST runs one suite at a time (firmware: BUSY while it does). */
  private selfTestRunning = false;
  private sdFreeMB = 27431;
  private p4Fw = '0.4.56';
  // Set in the constructor: freshCams() draws from this.now()/this.randInt().
  private cams: Record<CamId, CamModel>;
  private config = defaultConfig();
  private calibration = neutralCalibration();
  private customRecipes = new Map<string, DeviceRecipe>();
  private customSounds = demoSounds();
  private soundSession: SoundSession | null = null;
  private soundSessionCounter = 500;
  private logBuffer: LogEntry[] = [];
  private fwSession: FwSession | null = null;
  private fwSessionCounter = 100;
  private fwStates: Record<TargetId, { state: string; error?: string }> = {
    cam1: { state: 'idle' }, cam2: { state: 'idle' }, cam3: { state: 'idle' }, cam4: { state: 'idle' }, p4: { state: 'idle' },
    // `c6` exists because TargetId has six members now (the D4 carries a radio
    // coprocessor image). This device simulates no C6, so the state is idle
    // forever and FW_BEGIN refuses it — see handleFwBegin.
    c6: { state: 'idle' },
  };
  private camTimeouts = 0;
  private sdErrors = 0;
  private captureCounter = 137;
  private readonly media = new MockMediaStore();
  /** The body's own screen, for the Screen group (#246). Built in the
   * constructor: it reads the device clock. */
  private readonly screenUi: MockScreen;
  private configRevision = 3;
  private uartBaud = 921600;
  /** KINO Twin §20 batterySag: end of the transient dip a capture just triggered. */
  private batterySagUntil = 0;
  /** KINO Twin §11: patch merged into GET_CAPABILITIES.capabilities; null = no override. */
  private capabilityOverrides: Record<string, boolean> | null = null;

  // ---- identity (04 §4 / §17) ----
  // deviceId is the unit. sessionId is this boot of it: a host that sees a
  // different one on reconnect knows every cached handle it holds is stale.
  private readonly deviceId = 'kino-000012';
  private bootCount = 1;
  private sessionId = 'boot-1';

  /* What this device's clock is worth. `unset` until a host sends its wall
   * clock on HELLO, which is the only way a body with no RTC ever learns the
   * date. A reboot puts it back to `persisted`, matching firmware: the stored
   * time survives, its accuracy does not. */
  /** `network` is reachable only through `setClockSource` — the mock has no
   * SNTP and will not claim one on its own. */
  private clockSource: 'host' | 'network' | 'persisted' | 'unset' = 'unset';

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
  private identity = { serial: 'KINO000012', hardwareRevision: 'V1', product: 'KINO' };

  // ---- network / roll (04 §7) ----
  // Set in the constructor: lastSeen draws from this.now().
  private networks: SavedNetwork[];
  private roll: RollState | null = null;
  /** The server credential is write-only configuration and never leaves GET_CONFIG. */
  private rollCredentials: { deviceId: string; deviceToken: string; serverUrl: string } | null = null;
  private rollCounter = 0;
  private uploads: UploadQueue = { pending: 0, uploading: 0, failed: 0, uploaded: 118 };
  private uploadTimer: ReturnType<typeof setTimeout> | null = null;

  // ---- async jobs (04 §15) ----
  private jobs = new Map<string, JobState>();
  private jobCounter = 0;

  // ---- firmware profile + virtual sensor (issue #72) ----
  private firmwareProfileId: FirmwareProfileId = 'd4-sim-full';
  private frameSource: MockFrameSource | null = null;

  // ---- Milestone 1B bench diagnostics (issue #66) ----
  private storageWriteTest: 'none' | 'pass' | 'fail' = 'none';
  private storageMountAttempts = 1;
  /** memoryLeak scenario: node heap drained per capture, never recovered. */
  private leakKB = 0;
  private soakRunning = false;
  private linkStats: Record<CamId, LinkCounters> = {
    cam1: freshLinkCounters(),
    cam2: freshLinkCounters(),
    cam3: freshLinkCounters(),
    cam4: freshLinkCounters(),
  };

  // ---- outbound shaping (04 §19 split / coalesced frames) ----
  private coalesceBuffer: Uint8Array[] = [];
  private coalesceTimer: ReturnType<typeof setTimeout> | null = null;

  // Each OV3660 free-runs on its own clock. Phase = where that sensor sits
  // in its frame cycle relative to CAM2. Untouched sensors start scattered
  // across the whole 33 ms frame interval, which is the real synchronization
  // problem — the GPIO edge is common, the frame timelines are not.
  private readonly frameIntervalUs = 33_333;
  private camPhaseUs: Record<CamId, number> = {
    cam1: 7_420,
    cam2: 0,
    cam3: 21_880,
    cam4: 2_910,
  };
  private phaseAligned = false;

  /**
   * Unseeded (no opts, the default): behavior is exactly what it was before
   * this constructor existed — Math.random()/Date.now() throughout.
   * Seeded: one mulberry32 stream (module `seeded()`) drives every random
   * draw, and every timestamp comes from `now` instead of the wall clock, so
   * the same seed + the same inbound bytes reproduce the same outbound bytes.
   */
  constructor(opts?: { seed?: number; now?: () => number; ambientCaptures?: boolean }) {
    this.rng = opts?.seed !== undefined ? seeded(opts.seed) : Math.random;
    this.now = opts?.now ?? Date.now;
    this.ambientCaptures = opts?.ambientCaptures ?? true;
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
        this.scenarios.sdMissing || this.scenarios.sdFull || CAM_IDS.some((id) => !this.cameraInfo(id).online),
    );
    this.networks = [
      { ssid: 'kino-bench', password: 'benchwifi2026', security: 'wpa2', autoJoin: true, lastSeen: this.now() - 40_000 },
      { ssid: 'loft-guest', password: 'partytime', security: 'wpa2', autoJoin: false, lastSeen: null },
    ];
  }

  private rand(lo: number, hi: number): number {
    return lo + this.rng() * (hi - lo);
  }

  private randInt(lo: number, hi: number): number {
    return Math.round(this.rand(lo, hi));
  }

  private pick<T>(arr: T[]): T {
    return arr[Math.floor(this.rng() * arr.length)];
  }

  /** ISO timestamp fields (calibration's *At markers) route through this.now() too. */
  private nowIso(): string {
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

  private hasAutofocus(): boolean {
    return CAM_IDS.some((id) => this.cams[id].sensorProfile === 'OV5640_AF');
  }

  private afCams(): CamId[] {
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
    if (this.scenarios.bootSpew) this.emitBootSpew();
    this.startAmbient();
    // Resume a backlog that was left mid-drain by the previous connection.
    if (this.scenarios.uploadBacklog) this.armUploadDrain();
  }

  detach() {
    this.sink = null;
    this.forceCloseCb = null;
    this.emitTelemetry({ t: 'link', connected: false });
    this.stopAmbient();
    for (const t of this.timers) clearTimeout(t);
    this.timers = [];
    // A soak run is scheduled on those timers, so it ends with them; left
    // set, the capture lock would read busy for the life of the mock.
    this.soakRunning = false;
    if (this.coalesceTimer) clearTimeout(this.coalesceTimer);
    this.coalesceTimer = null;
    this.coalesceBuffer = [];
    // The queue keeps its counts, but nothing of this device may outlive the
    // connection that opened it — a stray timer keeps a whole process up.
    this.stopUploadDrain();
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
    if (key === 'uploadBacklog') this.setUploadBacklog(Boolean(value));
    if (key === 'bootSpew' && value) this.emitBootSpew();
    this.scenarioCb?.();

    // These are actions, not states: arming them makes the device do
    // something once, so the panel never shows a stuck ON — dropFirstHello
    // disarms itself at the next HELLO instead, since the action is "skip
    // one reply", not "do something right now".
    if (key === 'disconnect' && value) {
      this.scenarios.disconnect = false;
      this.log('P4', 'usb host link dropped');
      this.dropLink();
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
      this.dropLink();
      this.scenarioCb?.();
    }
    // SW6106 light-load auto-shutdown: same dead-rail outcome as the fuse,
    // but a one-shot event rather than persisted damage — the converter
    // restarts on the next power cycle. Threshold and timing are
    // NEEDS_HARDWARE_VALIDATION; only the outcome is injectable.
    if (key === 'sw6106Shutdown' && value) {
      this.scenarios.sw6106Shutdown = false;
      this.log('PWR', 'SW6106 light-load shutdown — 5V rail off');
      this.dropLink();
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

  private emitTelemetry(e: TwinTelemetry): void {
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
    this.simulateCapture();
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

  // ---- upload queue (04 §7 Network/Roll) ----

  private setUploadBacklog(on: boolean) {
    this.stopUploadDrain();
    if (!on) {
      this.uploads = { ...this.uploads, pending: 0, uploading: 0, failed: 0 };
      return;
    }
    this.uploads = { pending: 12, uploading: 1, failed: 2, uploaded: this.uploads.uploaded };
    this.log('P4', 'upload queue backed up — 12 pending, 2 failed');
    this.armUploadDrain();
  }

  /** Schedule the next automatic drain step, replacing any pending one. */
  private armUploadDrain() {
    this.stopUploadDrain();
    if (this.uploads.pending + this.uploads.uploading === 0) return;
    this.uploadTimer = setTimeout(() => {
      this.uploadTimer = null;
      this.tickUploads();
    }, UPLOAD_TICK_MS);
  }

  private stopUploadDrain() {
    if (this.uploadTimer) clearTimeout(this.uploadTimer);
    this.uploadTimer = null;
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
      this.stopUploadDrain();
      if (draining) this.log('P4', `upload queue drained — ${q.failed} failed`);
      return;
    }
    if (draining) this.armUploadDrain();
  }

  uploadQueue(): UploadQueue {
    return { ...this.uploads };
  }

  // ---- ambient simulation ----

  private startAmbient() {
    const tickLog = () => {
      this.emitAmbientLog();
      this.logTimer = setTimeout(tickLog, this.randInt(900, 2600));
    };
    this.logTimer = setTimeout(tickLog, 600);

    if (!this.ambientCaptures) return;
    const tickCapture = () => {
      this.simulateCapture();
      this.captureTimer = setTimeout(tickCapture, this.randInt(9000, 22000));
    };
    this.captureTimer = setTimeout(tickCapture, 5000);
  }

  private stopAmbient() {
    if (this.logTimer) clearTimeout(this.logTimer);
    if (this.captureTimer) clearTimeout(this.captureTimer);
    this.logTimer = null;
    this.captureTimer = null;
  }

  private emitAmbientLog() {
    this.batteryV = Math.max(3.3, this.batteryV - this.rand(0.0001, 0.0005));
    const camSrc = this.pick(['C1', 'C2', 'C3', 'C4'] as LogSource[]);
    const options: [LogSource, string][] = [
      ['P4', this.pick(['touch: mode dial', 'ui idle', 'preview stream 12 fps', 'wiggle armed', 'heap ok'])],
      [camSrc, this.pick(['AE converged in 3 frames', `exposure locked 1/60 gain ${this.randInt(4, 16)}`, 'awb warm bias applied', `frame sync ok, skew ${this.randInt(60, 420)} us`])],
      [
        'PWR',
        this.effectiveCapabilities().powerTelemetry
          ? `battery ${this.batteryV.toFixed(2)} V`
          : `display ${this.powerStage().stage}, idle ${this.powerStage().idleSeconds} s`,
      ],
      ['SD', this.pick([`free ${(this.sdFreeMB / 1024).toFixed(1)} GB`, `write burst ${this.rand(3.2, 4.4).toFixed(1)} MB/s`])],
      ['PROTO', this.pick(['usb host poll ok', 'trigger bus idle'])],
    ];
    const weights = [4, 5, 1, 1, 1];
    let total = weights.reduce((a, b) => a + b, 0);
    let roll = this.rng() * total;
    let idx = 0;
    for (let i = 0; i < weights.length; i++) {
      roll -= weights[i];
      if (roll <= 0) { idx = i; break; }
    }
    const [src, msg] = options[idx];
    const camId = /^C[1-4]$/.test(src) ? (`cam${src[1]}` as CamId) : null;
    if (camId && (this.busUnreachable(camId) || (camId === 'cam2' && this.scenarios.cam2Timeout))) return;
    if (src === 'SD' && this.scenarios.sdMissing) return;
    this.log(src, msg);
  }

  /**
   * CAMERA_FOCUS (audit #55). Requires the autofocus capability — firmware
   * without an AF sensor NACKs UNSUPPORTED_COMMAND, exactly like any other
   * capability-gated group. Per-cam AF faults shape every outcome.
   */
  private handleCameraFocus(frame: Frame) {
    if (!this.hasAutofocus()) {
      this.respondError(frame, 'UNSUPPORTED_COMMAND', 'No autofocus camera is fitted');
      return;
    }
    const req = decodeJson<{ action: string; cam?: CamId; position?: number; locked?: boolean; mode?: FocusMode }>(
      frame.payload,
    );

    if (req.action === 'trigger') {
      const cams = this.afCams();
      if (cams.length === 0) {
        this.respondError(frame, 'CAM_UNREACHABLE', 'No reachable autofocus camera');
        return;
      }
      let pending = cams.length;
      for (const id of cams) {
        const cam = this.cams[id];
        const focus = cam.focus!;
        focus.state = 'searching';
        focus.locked = false;
        this.emitTelemetry({ t: 'af', cam: id, state: 'searching' });
        const settle = () => {
          if (--pending === 0) {
            this.respond(frame, {
              cams: Object.fromEntries(cams.map((c) => [c, { ...this.cams[c].focus! }])),
            });
          }
        };
        const fault = cam.fault;
        if (fault === 'af-timeout') {
          this.after(900, () => {
            focus.state = 'failed';
            this.log(('C' + id.slice(-1)) as LogSource, 'AF timeout — no lock');
            this.emitTelemetry({ t: 'af', cam: id, state: 'failed' });
            settle();
          });
        } else if (fault === 'af-fail' || fault === 'vcm-stuck') {
          this.after(this.randInt(250, 400), () => {
            focus.state = 'failed';
            this.log(('C' + id.slice(-1)) as LogSource, fault === 'vcm-stuck' ? 'VCM stuck — lens did not move' : 'AF failed to converge');
            this.emitTelemetry({ t: 'af', cam: id, state: 'failed' });
            settle();
          });
        } else if (fault === 'af-hunt') {
          // Oscillate twice, then lock — the party-light hunting pattern.
          this.after(250, () => this.emitTelemetry({ t: 'af', cam: id, state: 'locked' }));
          this.after(450, () => this.emitTelemetry({ t: 'af', cam: id, state: 'searching' }));
          this.after(800, () => {
            focus.state = 'locked';
            focus.locked = true;
            focus.vcmPosition = this.randInt(120, 240);
            focus.estimatedDistanceM = Math.round(this.rand(0.8, 3.0) * 10) / 10;
            this.log(('C' + id.slice(-1)) as LogSource, 'AF locked after hunting');
            this.emitTelemetry({ t: 'af', cam: id, state: 'locked' });
            settle();
          });
        } else {
          this.after(this.randInt(250, 450), () => {
            focus.state = 'locked';
            focus.locked = true;
            focus.vcmPosition = this.randInt(120, 240);
            focus.estimatedDistanceM = Math.round(this.rand(0.8, 3.0) * 10) / 10;
            this.emitTelemetry({ t: 'af', cam: id, state: 'locked' });
            settle();
          });
        }
      }
      return;
    }

    if (req.action === 'lock') {
      for (const id of this.afCams()) {
        const focus = this.cams[id].focus!;
        focus.locked = req.locked !== false;
        if (!focus.locked && focus.state === 'locked') focus.state = 'idle';
      }
      this.respond(frame, { ok: true, locked: req.locked !== false });
      return;
    }

    if (req.action === 'set') {
      const id = req.cam;
      if (!id || !CAM_IDS.includes(id)) {
        this.respondError(frame, 'INVALID_ARGUMENT', 'set requires a cam');
        return;
      }
      const cam = this.cams[id];
      if (cam.sensorProfile !== 'OV5640_AF' || !cam.focus) {
        this.respondError(frame, 'UNSUPPORTED_COMMAND', `${id.toUpperCase()} has no focus drive`);
        return;
      }
      if (cam.fault === 'vcm-stuck') {
        this.respondError(frame, 'VCM_STUCK', `${id.toUpperCase()} lens does not move`);
        return;
      }
      const position = Math.max(0, Math.min(255, Math.round(Number(req.position) || 0)));
      cam.focus.mode = 'manual';
      cam.focus.state = 'locked';
      cam.focus.locked = true;
      cam.focus.vcmPosition = position;
      cam.focus.estimatedDistanceM = null; // a set position is a position, not a measured distance
      this.emitTelemetry({ t: 'af', cam: id, state: 'locked' });
      this.respond(frame, { ok: true, cam: id, position });
      return;
    }

    if (req.action === 'mode') {
      const mode = req.mode;
      if (mode !== 'party-auto' && mode !== 'party-fixed' && mode !== 'manual') {
        this.respondError(frame, 'INVALID_ARGUMENT', 'mode must be party-auto | party-fixed | manual');
        return;
      }
      this.config.wiggle.focusMode = mode;
      for (const id of this.afCams()) {
        const cam = this.cams[id];
        cam.focus!.mode = mode;
        if (mode === 'party-fixed') {
          const stored = this.calibration.cams[id]?.focusPosition;
          if (typeof stored === 'number') {
            cam.focus!.state = 'locked';
            cam.focus!.locked = true;
            cam.focus!.vcmPosition = stored;
          } else {
            cam.focus!.state = 'idle'; // nothing stored yet — store-fixed first
            cam.focus!.locked = false;
          }
        }
      }
      this.configRevision++;
      this.respond(frame, { ok: true, mode });
      return;
    }

    if (req.action === 'store-fixed') {
      const stored: CamId[] = [];
      for (const id of this.afCams()) {
        const focus = this.cams[id].focus!;
        if (focus.state === 'locked' && focus.vcmPosition !== null) {
          this.calibration.cams[id].focusPosition = focus.vcmPosition;
          stored.push(id);
        }
      }
      if (stored.length === 0) {
        this.respondError(frame, 'NOT_LOCKED', 'No camera holds a locked focus to store');
        return;
      }
      this.log('P4', `PARTY FIXED positions stored for ${stored.map((c) => c.toUpperCase()).join(' ')}`);
      this.respond(frame, { ok: true, stored });
      return;
    }

    this.respondError(frame, 'INVALID_ARGUMENT', `Unknown focus action "${String(req.action)}"`);
  }

  private simulateCapture() {
    // The trigger consumes the arm, whether or not anyone armed first: an
    // unarmed capture still leaves nothing waiting behind it.
    for (const id of CAM_IDS) this.cams[id].armedUntil = 0;
    // audit #57 cameraPowerTransient: one channel browns out as the group
    // draws capture current — the camera power-cycles mid-shot and the set
    // comes back incomplete, exactly the §18 partial-group behavior.
    if (this.scenarios.cameraPowerTransient) {
      this.scenarios.cameraPowerTransient = false;
      const victim = this.pick([...CAM_IDS]);
      this.cams[victim].rebootUntil = this.now() + 1500;
      this.log('PWR', `${victim.toUpperCase()} channel brownout during capture — power-cycling`);
      this.scenarioCb?.();
    }
    const captureId = this.captureCounter;
    const n = String(this.captureCounter++).padStart(4, '0');
    const mode = this.config.mode;
    // A shutter press is the body's activity clock; the pipeline holds the
    // capture lock until the frames are on the card (set below, once the
    // transfer time is known).
    this.lastActivityAt = this.now();
    // KINO Twin §20 flashUnavailable: the capture proceeds — nothing about
    // §18's "no Roll/server condition may block a capture" scopes to flash,
    // but a missing flash still isn't a reason to fail the shot — only the
    // flash itself is skipped, and it says so in the log.
    const flashFires = this.config.wiggle.flash && !this.scenarios.flashUnavailable;
    // KINO Twin §5 telemetry tap: nothing per-cam is known yet at trigger time.
    this.emitTelemetry({ t: 'capture', phase: 'begin', id: captureId, cams: {} });
    this.log('P4', `${mode} capture ${n} triggered${flashFires ? ' — flash' : ''}`);
    if (this.config.wiggle.flash && !flashFires) this.log('P4', 'flash unavailable — capture without flash');
    // KINO Twin §20 batterySag: the transient dip GET_POWER_STATUS reports
    // right after a capture draws current.
    if (this.scenarios.batterySag) this.batterySagUntil = this.now() + 700;
    let delay = 60;
    // PARTY AUTO (audit #55): focus → lock → arm → capture. The group waits
    // for one AF pass; a camera whose AF fails still shoots (soft frame beats
    // no frame at a party), it just reports failed. PARTY FIXED and MANUAL
    // add no delay — the lens is already where it was told to be.
    if (this.hasAutofocus() && (this.config.wiggle.focusMode ?? 'party-auto') === 'party-auto') {
      for (const id of this.afCams()) {
        const focus = this.cams[id].focus!;
        focus.state = 'searching';
        focus.locked = false;
        this.emitTelemetry({ t: 'af', cam: id, state: 'searching' });
        const failing = focus && ['af-fail', 'vcm-stuck', 'af-timeout'].includes(this.cams[id].fault ?? '');
        this.afterCapture(300, () => {
          if (failing) {
            focus.state = 'failed';
          } else {
            focus.state = 'locked';
            focus.locked = true;
            focus.vcmPosition = this.randInt(120, 240);
            focus.estimatedDistanceM = Math.round(this.rand(0.8, 3.0) * 10) / 10;
          }
          this.emitTelemetry({ t: 'af', cam: id, state: focus.state });
        });
      }
      delay += 350;
    }
    let skipped = 0;
    for (const id of CAM_IDS) {
      const cam = this.cams[id];
      const src = ('C' + id.slice(-1)) as LogSource;
      if (this.camDown(id)) {
        skipped++;
        this.afterCapture(delay, () => { this.log('P4', `${id.toUpperCase()} no frame — group incomplete`); this.camTimeouts++; });
        continue;
      }
      if (id === 'cam2' && this.scenarios.cam2Timeout) {
        skipped++;
        this.afterCapture(delay + 900, () => { this.log('P4', 'C2 frame timeout after 900 ms'); this.camTimeouts++; cam.uartErrors++; });
        continue;
      }
      cam.jpegKB = this.randInt(300, 560);
      // KINO Twin §20 slow-uart: this camera's transfer takes 8x as long.
      cam.durationMs = this.randInt(130, 280) * (cam.fault === 'slow-uart' ? 8 : 1);
      cam.gpioSkewUs = this.randInt(60, 450);
      cam.lastCaptureAt = this.now();
      if (cam.fault === 'crc-noise') {
        // KINO Twin §20 crc-noise: errors climb each transfer, and the
        // capture log line reports the retries that absorbed them.
        const retries = this.randInt(1, 3);
        cam.uartErrors += retries;
        this.afterCapture(delay, () => this.log(src, `jpeg ${cam.jpegKB} KB in ${cam.durationMs} ms — ${retries} retries (crc noise)`));
      } else {
        this.afterCapture(delay, () => this.log(src, `jpeg ${cam.jpegKB} KB in ${cam.durationMs} ms`));
      }
      delay += this.randInt(15, 45);
    }
    if (this.scenarios.sdMissing || this.scenarios.sdFull) {
      const reason = this.scenarios.sdMissing ? 'no card' : 'card full';
      this.afterCapture(delay + 120, () => { this.sdErrors++; this.log('SD', `capture ${n} lost — ${reason}`); });
      return;
    }
    // Sequential CAM1→4 UART transfer happens before the SD commit; at
    // 921600 baud a four-frame set takes a few seconds.
    // Concurrent transfer on four UARTs: wall clock is the slowest
    // channel, not the sum of four sequential transfers.
    const transferMs = Math.round((380 * 1024) / ((this.uartBaud / 10) * 0.9) * 1000);
    this.captureBusyUntil = Math.max(this.captureBusyUntil, this.now() + delay + transferMs);
    this.afterCapture(delay + transferMs, () => {
      this.sdFreeMB = Math.max(0, this.sdFreeMB - 2);
      if (skipped > 0) {
        this.log('SD', `capture ${n} committed incomplete — ${4 - skipped}/4 frames`);
        return; // incomplete sets are marked, not published as wigglegrams
      }
      const number = this.captureCounter - 1;
      const kind = mode;
      const recipeIds =
        kind === 'quad'
          ? CAM_IDS.map((id) => this.config.quad.slots[id].recipeId)
          : [this.config.wiggle.recipeId];
      const finalize = (assets?: { frames?: (Uint8Array | null)[]; thumb?: Uint8Array | null }) => {
        const capId = this.media.addLiveCapture(number, kind, recipeIds, flashFires, assets);
        this.log('SD', `${capId} committed`);
        this.sendEvent(Evt.CAPTURE, { id: capId, kind });
        this.emitTelemetry({ t: 'sd', activity: 'write' });
        const camsReport: Partial<Record<CamId, { jpegKB: number; durationMs: number }>> = {};
        for (const camId of CAM_IDS) {
          if (this.camDown(camId) || (camId === 'cam2' && this.scenarios.cam2Timeout)) continue;
          camsReport[camId] = { jpegKB: this.cams[camId].jpegKB, durationMs: this.cams[camId].durationMs };
        }
        this.emitTelemetry({ t: 'capture', phase: 'committed', id: captureId, capId, kind, cams: camsReport });
      };
      const source = this.frameSource;
      if (source) {
        // Virtual sensors (issue #72): render the actual scene from each
        // optical center — the capture's files ARE those renders. A failed
        // render for one camera falls back to synthesis for that camera.
        const phaseMs = this.now() - this.bootedAt;
        void (async () => {
          try {
            // Bounded for the same reason as the preview: one camera whose
            // render never returns must not stop the capture committing.
            const frames = await Promise.all(
              CAM_IDS.map((camId) =>
                within(
                  () => source({ cam: camId, kind: 'capture', width: 800, height: 600, phaseMs, flash: flashFires }),
                  FRAME_SOURCE_TIMEOUT_MS,
                ),
              ),
            );
            const thumb = await within(
              () => source({ cam: 'cam2', kind: 'thumb', width: 200, height: 150, phaseMs, flash: flashFires }),
              FRAME_SOURCE_TIMEOUT_MS,
            );
            finalize({ frames, thumb });
          } catch {
            finalize();
          }
        })();
      } else {
        finalize();
      }
    });
  }

  private after(ms: number, fn: () => void) {
    this.timers.push(setTimeout(fn, ms));
  }

  /** Like after(), but survives detach/dropLink — see captureTimers. */
  private afterCapture(ms: number, fn: () => void) {
    this.captureTimers.push(setTimeout(fn, ms));
  }

  /**
   * A restart the host asked for, scheduled so that hanging up cannot cancel
   * it. REBOOT and FACTORY_RESET answer first and act a moment later, and
   * `detach()` clears every `after()` timer — so a client that closes the
   * link as soon as it has its ack used to un-schedule the very thing it
   * asked for. Studio never saw it because Studio keeps the link open and
   * waits for the device to drop it; KINO Twin's own REBOOT button closes
   * immediately, so the button did nothing at all.
   */
  private afterLifecycle(ms: number, fn: () => void) {
    this.captureTimers.push(setTimeout(fn, ms));
  }

  private clearCaptureTimers() {
    for (const t of this.captureTimers) clearTimeout(t);
    this.captureTimers = [];
  }

  /** Power removed: an in-flight capture chain dies with the rails. The Twin
   * simulator calls this on POWER OFF; a mere link drop must NOT — see
   * captureTimers. */
  cancelInFlightCaptures(): void {
    this.clearCaptureTimers();
  }

  private log(src: LogSource, msg: string) {
    const entry: LogEntry = { t: this.now(), src, msg };
    this.logBuffer.push(entry);
    if (this.logBuffer.length > 400) this.logBuffer.splice(0, this.logBuffer.length - 400);
    this.sendEvent(Evt.LOG, entry);
    this.emitTelemetry({ t: 'log', entry });
  }

  // ---- frame plumbing ----

  private sendEvent(type: Evt, payload: unknown) {
    this.sendFrame({ version: PROTOCOL_VERSION, type, flags: FrameFlags.EVENT, seq: 0, payload: encodeJson(payload) });
  }

  private respond(frame: Frame, payload: unknown) {
    this.sendFrame({
      version: PROTOCOL_VERSION,
      type: frame.type,
      flags: FrameFlags.RESPONSE,
      seq: frame.seq,
      payload: encodeJson(payload),
    });
  }

  private respondBytes(frame: Frame, bytes: Uint8Array) {
    this.sendFrame({
      version: PROTOCOL_VERSION,
      type: frame.type,
      flags: FrameFlags.RESPONSE | FrameFlags.BINARY,
      seq: frame.seq,
      payload: bytes,
    });
  }

  private respondError(frame: Frame, code: string, message: string) {
    this.sendFrame({
      version: PROTOCOL_VERSION,
      type: frame.type,
      flags: FrameFlags.RESPONSE | FrameFlags.ERROR,
      seq: frame.seq,
      payload: encodeJson({ code, message }),
    });
  }

  private sendFrame(frame: Frame) {
    if (!this.sink) return;
    let bytes: Uint8Array;
    try {
      bytes = encodeFrame(frame);
    } catch {
      // encodeFrame throws on an unencodable frame — a request that arrived
      // with seq 0 makes every response to it unencodable too, so the
      // dispatch error boundary would throw INSIDE its own catch and take
      // the mock down. An unsendable frame is a dropped frame, not a dead
      // device; the host sees the same thing real firmware would show it
      // for garbage input: silence and a resync.
      return;
    }
    if (this.scenarios.badCrc && frame.flags & FrameFlags.RESPONSE) {
      bytes = bytes.slice();
      bytes[bytes.length - 3] ^= 0xff; // corrupt CRC in transit
      this.scenarios.badCrc = false;
      this.scenarioCb?.();
    }
    if (this.scenarios.droppedByte && frame.flags & FrameFlags.RESPONSE) {
      // One byte vanishes mid-frame: CRC fails, the decoder resyncs, the
      // request times out — the shape of a marginal cable, not a NACK.
      const cut = 6 + Math.floor(this.rng() * Math.max(1, bytes.length - 7));
      const shorter = new Uint8Array(bytes.length - 1);
      shorter.set(bytes.subarray(0, cut));
      shorter.set(bytes.subarray(cut + 1), cut);
      bytes = shorter;
      this.scenarios.droppedByte = false;
      this.scenarioCb?.();
    }
    if (this.scenarios.midFrameDisconnect && frame.flags & FrameFlags.RESPONSE) {
      this.scenarios.midFrameDisconnect = false;
      this.scenarioCb?.();
      this.emit(bytes.subarray(0, Math.max(1, Math.floor(bytes.length / 2))));
      this.dropLink();
      return;
    }
    if (this.scenarios.duplicateFrame && frame.flags & FrameFlags.RESPONSE) {
      // A retransmitted duplicate: same bytes twice. The client must settle
      // the request once and drop the second copy by sequence number.
      this.scenarios.duplicateFrame = false;
      this.scenarioCb?.();
      this.writeOut(bytes);
    }
    this.writeOut(bytes);
  }

  /**
   * The one place bytes leave the device. 04 §19 wants both failure modes of a
   * byte stream visible here: one frame arriving as several reads, and several
   * frames arriving as one. Neither changes the bytes, only their grouping —
   * a decoder that assumes read boundaries are frame boundaries breaks on both.
   */
  private writeOut(bytes: Uint8Array) {
    if (this.scenarios.coalescedFrames) {
      this.coalesceBuffer.push(bytes);
      if (!this.coalesceTimer) {
        this.coalesceTimer = setTimeout(() => this.flushCoalesced(), COALESCE_WINDOW_MS);
      }
      return;
    }
    this.emit(bytes);
  }

  private flushCoalesced() {
    this.coalesceTimer = null;
    const chunks = this.coalesceBuffer;
    this.coalesceBuffer = [];
    if (chunks.length === 0) return;
    const total = chunks.reduce((a, c) => a + c.length, 0);
    const joined = new Uint8Array(total);
    let offset = 0;
    for (const c of chunks) {
      joined.set(c, offset);
      offset += c.length;
    }
    this.emit(joined);
  }

  private emit(bytes: Uint8Array) {
    const sink = this.sink;
    if (!sink) return;
    if (this.scenarios.baudMismatch) {
      // A mis-set serial port doesn't drop bytes, it mangles all of them —
      // nothing frames, HELLO can't complete, until the rate is corrected.
      bytes = bytes.map((b) => b ^ 0xa5);
    }
    if (!this.scenarios.splitFrames || bytes.length < 4) {
      sink(bytes);
      return;
    }
    // Two or three writes per frame, always cutting inside the payload so a
    // header lands split across reads at least some of the time.
    let offset = 0;
    while (offset < bytes.length) {
      const remaining = bytes.length - offset;
      const n = remaining <= 3 ? remaining : this.randInt(1, Math.max(1, remaining - 1));
      sink(bytes.subarray(offset, offset + n));
      offset += n;
    }
  }

  /** ESP32 ROM/bootloader chatter on the same UART — unframed, must resync. */
  private emitBootSpew() {
    const sink = this.sink;
    if (!sink) return;
    const banner =
      'rst:0x1 (POWERON_RESET),boot:0x13 (SPI_FAST_FLASH_BOOT)\r\n' +
      'configsip: 0, SPIWP:0xee\r\n' +
      'mode:DIO, clock div:2\r\n' +
      'load:0x3fff0030,len:4832\r\n' +
      'entry 0x400805e4\r\n' +
      'I (312) cpu_start: Pro cpu up.\r\n' +
      'I (418) kino: protocol v1 ready\r\n';
    sink(new TextEncoder().encode(banner));
  }

  /** Yank the link without a reboot — no reply, no close frame, just gone. */
  private dropLink() {
    const closeCb = this.forceCloseCb;
    this.stopAmbient();
    for (const t of this.timers) clearTimeout(t);
    this.timers = [];
    this.soakRunning = false; // its timers are gone, see detach()
    // Same teardown as detach(): the device state survives, but nothing
    // scheduled by this connection may outlive it.
    if (this.coalesceTimer) clearTimeout(this.coalesceTimer);
    this.coalesceTimer = null;
    this.coalesceBuffer = [];
    this.stopUploadDrain();
    this.sink = null;
    this.forceCloseCb = null;
    this.emitTelemetry({ t: 'link', connected: false });
    closeCb?.();
  }

  private handleFrame(frame: Frame) {
    if (frame.version !== PROTOCOL_VERSION) {
      this.respondError(frame, 'BAD_VERSION', `Protocol ${frame.version} not supported`);
      return;
    }
    const latency = this.scenarios.delayedResponses
      ? this.randInt(SLOW_RESPONSE_MS[0], SLOW_RESPONSE_MS[1])
      : frame.type === Cmd.FW_CHUNK
        ? this.randInt(4, 10)
        : this.randInt(8, 26);
    this.after(latency, () => this.dispatch(frame));
  }

  private cameraInfo(id: CamId): CameraInfo {
    const cam = this.cams[id];
    const offline = this.busUnreachable(id);
    const sensorMissing = cam.fault === 'sensor-missing';
    const timeout = id === 'cam2' && this.scenarios.cam2Timeout;
    const rebooting = cam.rebootUntil > this.now();
    return {
      id,
      online: !offline && !rebooting,
      sensor: sensorMissing ? null : cam.sensorProfile === 'OV5640_AF' ? 'OV5640' : 'OV3660',
      sensorDetected: !offline && !rebooting && !sensorMissing,
      ...(cam.focus ? { focus: { ...cam.focus } } : {}),
      firmware: this.camFirmware(id),
      state: offline
        ? 'offline'
        : rebooting
          ? 'rebooting'
          : cam.updating
            ? 'updating'
            : timeout
              ? 'timeout'
              : sensorMissing
                ? 'error'
                : cam.armedUntil > this.now()
                  ? 'armed'
                  : 'ready',
      latencyMs: offline ? 0 : timeout ? 900 : Math.round(this.rand(2, 9) * 10) / 10,
      uartErrors: cam.uartErrors,
      // What the preview pump did on this channel (0.4.18+): counted for all
      // four whatever the link says, like build_camera_info() does.
      viewfinder: {
        frames: cam.viewfinder.frames,
        fpsX10: this.viewfinderFpsX10(id),
        drops: { ...cam.viewfinder.drops },
      },
      lastCapture: offline
        ? null
        : {
            ageS: Math.round((this.now() - cam.lastCaptureAt) / 1000),
            jpegKB: cam.jpegKB,
            durationMs: cam.durationMs,
            gpioSkewUs: cam.gpioSkewUs,
          },
    };
  }

  /** offline/power-open: the node doesn't answer the camera bus at all. */
  private busUnreachable(id: CamId): boolean {
    const fault = this.cams[id].fault;
    return fault === 'offline' || fault === 'power-open';
  }

  /** Bus-unreachable, or reachable but unable to produce a frame at all. */
  private camDown(id: CamId): boolean {
    return this.busUnreachable(id) || this.cams[id].fault === 'sensor-missing';
  }

  private anyCamDown(): boolean {
    return CAM_IDS.some((id) => this.camDown(id));
  }

  /** KINO Twin §20 nodeFwMismatch: CAM4 reports an out-of-date build. */
  private camFirmware(id: CamId): string {
    return id === 'cam4' && this.scenarios.nodeFwMismatch ? '0.0.9' : this.cams[id].fw;
  }

  /** KINO Twin §20 vsyncOffsetLarge: CAM3's phase jumps far outside frame-plausible range. */
  private effectivePhaseUs(id: CamId): number {
    return id === 'cam3' && this.scenarios.vsyncOffsetLarge ? 31_000 : this.camPhaseUs[id];
  }

  /**
   * Commands a firmware build may not have. 04 §6: never silence, always a
   * NACK with a reason, so Studio says "not supported" instead of waiting out
   * a timeout. `unsupportedCommands` turns the whole optional surface off at
   * once; `legacyFirmware` is the narrower pre-timing build.
   */
  private static readonly OPTIONAL_COMMANDS: number[] = [
    Cmd.CAMERA_PHASE,
    Cmd.LINK_BENCH,
    Cmd.SET_LINK_BAUD,
    Cmd.GET_SOUNDS,
    Cmd.SOUND_BEGIN,
    Cmd.SOUND_CHUNK,
    Cmd.SOUND_END,
    Cmd.SOUND_READ,
    Cmd.SOUND_DELETE,
  ];

  /**
   * The Network/Roll group. Unlike the commands above, these have no legacy
   * check further down, so the gate here is the only thing enforcing them —
   * and it has to use exactly the condition GET_CAPABILITIES reports for
   * `network`/`roll`/`rollUpload`. A device that advertises no network support
   * and then answers NETWORK_LIST is a worse mock than one that has no
   * network support at all.
   *
   * SYNC_BENCH is not in this list any more. It was never a network command:
   * firmware dispatches it unconditionally since 0.4.31 and it needs no
   * radio. It is gated below with the diagnostics, on the same predicate as
   * the mock-only `syncBench` flag, so the claim and the answer still agree.
   */
  private static readonly NETWORK_ROLL_COMMANDS: number[] = [
    Cmd.NETWORK_LIST,
    Cmd.NETWORK_SET,
    Cmd.NETWORK_DELETE,
    Cmd.NETWORK_STATUS,
    Cmd.ROLL_STATUS,
    Cmd.ROLL_CREATE,
    Cmd.ROLL_JOIN,
    Cmd.ROLL_LEAVE,
    Cmd.UPLOAD_QUEUE_STATUS,
    Cmd.UPLOAD_QUEUE_RETRY,
    Cmd.UPLOAD_ENQUEUE,
  ];

  /** Single source of truth for both the capability report and the dispatcher. */
  private supportsNetworkRoll(): boolean {
    return !this.scenarios.legacyFirmware && !this.scenarios.unsupportedCommands;
  }

  /** Milestone 1B bench diagnostics — same rule: the flag and the gate agree. */
  private supportsBench(): boolean {
    return !this.scenarios.legacyFirmware && !this.scenarios.unsupportedCommands;
  }

  /** The Screen group (#246) — same rule: `screenControl` and the gate agree. */
  private supportsScreen(): boolean {
    return !this.scenarios.legacyFirmware && !this.scenarios.unsupportedCommands;
  }

  private static readonly SCREEN_COMMANDS: number[] = [Cmd.GET_SCREEN, Cmd.SCREEN_PLATE, Cmd.UI_TAP, Cmd.UI_KEY];

  /** What the screen is showing, for tests and the Twin. */
  screenState(): { screen: string; plate: boolean } {
    return this.screenUi.current;
  }

  private respondScreen(frame: Frame, reply: ScreenReply) {
    if (reply.kind === 'json') this.respond(frame, reply.body);
    else if (reply.kind === 'bytes') this.respondBytes(frame, reply.bytes);
    else this.respondError(frame, reply.code, reply.message);
  }

  private static readonly BENCH_COMMANDS: number[] = [
    Cmd.STORAGE_SELF_TEST,
    Cmd.STORAGE_BENCH,
    Cmd.CAMERA_LINK_STATS,
    Cmd.CAMERA_LINK_STATS_RESET,
    Cmd.CAMERA_SOAK_TEST,
    Cmd.GET_HW_VALIDATION,
  ];

  // ---- Milestone 1B bench diagnostics ----

  private hex8(): string {
    // `>>> 0` after the OR, not before: `a | b` is a signed int32 and a high
    // bit set produced "-16497241" where a CRC's 8 hex digits were promised.
    return (((this.randInt(0, 0xffff) << 16) | this.randInt(0, 0xffff)) >>> 0).toString(16).padStart(8, '0');
  }

  private mockUuid(): string {
    const h = (n: number) => Array.from({ length: n }, () => this.randInt(0, 15).toString(16)).join('');
    return `${h(8)}-${h(4)}-4${h(3)}-${(8 + this.randInt(0, 3)).toString(16)}${h(3)}-${h(12)}`;
  }

  /** Set once a checksummed capture succeeded this session — feeds the
   * hardware-validation registry the same way real firmware marks items. */
  private captureProven = false;
  /** Set once a STORAGE_BENCH read-back verified — what earns SD_LDO_CH4. */
  private benchProven = false;

  /**
   * One simulated diagnostic capture over the node link. Shared by
   * CAMERA_TEST and CAMERA_SOAK_TEST so faults behave identically in both.
   * Legacy fault codes (CAM_OFFLINE / CAM_UNREACHABLE / SENSOR_MISSING) are
   * checked by the callers; this covers the 1B failure kinds.
   */
  private benchCapture(cam: CamId): {
    ok: boolean;
    code?: string;
    message?: string;
    jpegBytes?: number;
    requestToNodeMs?: number;
    readyMs?: number;
    transferMs?: number;
    sdMs?: number;
    crc?: string;
    nodeHeapKB?: number;
    nodePsramKB?: number;
  } {
    const link = this.linkStats[cam];
    link.lastSequence += 4;
    link.txFrames += 3;
    link.txBytes += 180;
    // A capture is the most expensive round trip the link makes, so it is
    // the one that sets the high-water mark. Seeded, like every other
    // number this device reports.
    link.latencyMaxMs = Math.max(link.latencyMaxMs, this.randInt(4, 14));

    if (this.busUnreachable(cam)) {
      link.timeouts++;
      link.lastError = 'TIMEOUT';
      return { ok: false, code: 'CAMERA_OFFLINE', message: `${cam.toUpperCase()} did not answer` };
    }
    if (this.cams[cam].fault === 'sensor-missing') {
      return { ok: false, code: 'SENSOR_NOT_DETECTED', message: `${cam.toUpperCase()} sensor not detected` };
    }
    if (this.scenarios.sdMissing) {
      this.sdErrors++;
      return { ok: false, code: 'SD_NOT_MOUNTED', message: 'No durable storage path' };
    }
    if (this.scenarios.sdFull) {
      this.sdErrors++;
      return { ok: false, code: 'SD_WRITE_FAILED', message: 'Card full' };
    }

    const jpegBytes = this.randInt(300, 560) * 1024;
    const chunks = Math.ceil(jpegBytes / 8192);
    if (this.cams[cam].fault === 'crc-noise') {
      link.crcErrors += this.randInt(1, 3);
      link.decoderResyncs += 1;
      link.rxFrames += chunks;
      link.rxBytes += jpegBytes;
      link.lastError = 'TRANSFER_CRC_MISMATCH';
      return { ok: false, code: 'TRANSFER_CRC_MISMATCH', message: 'Node and transfer checksums disagree' };
    }

    link.txFrames += chunks;
    link.txBytes += chunks * 90;
    link.rxFrames += chunks + 3;
    link.rxBytes += jpegBytes + chunks * 18 + 400;
    const slow = this.cams[cam].fault === 'slow-uart' ? 8 : 1;
    if (this.scenarios.memoryLeak) this.leakKB += this.randInt(2, 5);
    this.captureProven = true;
    return {
      ok: true,
      jpegBytes,
      requestToNodeMs: this.randInt(2, 6),
      readyMs: this.randInt(140, 260),
      transferMs: Math.round(((jpegBytes * 10 * slow) / this.uartBaud) * 1000),
      sdMs: this.randInt(60, 180),
      crc: this.hex8(),
      nodeHeapKB: 96 - this.leakKB,
      nodePsramKB: 7900 - 4 * this.leakKB,
    };
  }

  /** Full CameraTestResult payload from one successful benchCapture. */
  private captureResult(cam: CamId, r: ReturnType<MockKinoDevice['benchCapture']>) {
    const totalMs = r.requestToNodeMs! + r.readyMs! + r.transferMs! + r.sdMs!;
    const heapBase = 162 - this.leakKB;
    return {
      ok: true,
      cam,
      captureUuid: this.mockUuid(),
      captureId: `TC_${String(++this.captureCounter).padStart(6, '0')}`,
      resolution: '1600x1200',
      jpegBytes: r.jpegBytes!,
      jpegKB: Math.round(r.jpegBytes! / 1024),
      durationMs: totalMs,
      timing: {
        requestToNodeMs: r.requestToNodeMs!,
        captureCommandToJpegReadyMs: r.readyMs!,
        jpegTransferMs: r.transferMs!,
        sdWriteMs: r.sdMs!,
        totalMs,
      },
      // The three checksums agree on a clean path — a mismatch is a NACK,
      // never a "successful" capture with disagreeing sums.
      checksums: { nodeJpegCrc32: r.crc!, transferCrc32: r.crc!, storedFileCrc32: r.crc!, match: true },
      memory: {
        p4HeapKBBefore: heapBase + this.randInt(0, 4),
        p4HeapKBAfter: heapBase - this.randInt(0, 2),
        p4PsramKBBefore: 12900,
        p4PsramKBAfter: 12900 - this.randInt(0, 8),
        nodeHeapKB: r.nodeHeapKB!,
        nodePsramKB: r.nodePsramKB!,
      },
    };
  }

  private handleStorageSelfTest(frame: Frame) {
    if (this.captureBusy()) {
      this.respondError(frame, 'BUSY', 'A capture or soak run is active');
      return;
    }
    const missing = this.scenarios.sdMissing;
    const full = this.scenarios.sdFull;
    this.after(missing ? 50 : 420, () => {
      const failedPhase: StorageSelfTestPhase | null = missing ? 'MOUNT_FAILED' : full ? 'WRITE_FAILED' : null;
      const ok = failedPhase === null;
      this.storageWriteTest = ok ? 'pass' : 'fail';
      if (!ok) this.sdErrors++;
      this.log('SD', ok ? 'self-test pass — 64 KB written, read back, verified' : `self-test FAIL — ${failedPhase}`);
      const result: StorageSelfTestResult = {
        ok,
        failedPhase,
        durationMs: ok ? 412 : 45,
        bytesTested: ok ? 65536 : 0,
      };
      this.respond(frame, result);
    });
  }

  /**
   * STORAGE_BENCH, as `handle_storage_bench` answers it (contract commands.md,
   * "STORAGE_BENCH — 0x4c"): a blocking request under the capture lock
   * (BUSY), arguments **clamped** to the firmware's bounds rather than
   * refused, `sizeKB` accepted beside `sizeMB`, a NACK whose code is the
   * failing phase, and the typed five figures plus the additive block —
   * `ok`, `failedPhase`, `passes`, `totalMs`, `cleanupOk`, and two per-pass
   * records, `sustained` (the sized run) and `small` (64 KiB, comparable with
   * STORAGE_SELF_TEST). Numbers come off the seeded rng, never Math.random,
   * so a seeded Twin replays the same card. The worst block is deliberately
   * far above the mean: real cards stall on an internal erase, and a bench
   * that only ever reports a tidy average never exercises the readout that
   * matters.
   */
  private handleStorageBench(frame: Frame) {
    if (this.captureBusy()) {
      this.respondError(frame, 'BUSY', 'A capture or soak run is active');
      return;
    }
    const req = decodeJson<Partial<StorageBenchRequest> & { sizeKB?: number }>(frame.payload);
    const clamp = (v: number, b: { min: number; max: number }) => Math.min(b.max, Math.max(b.min, v));
    const askedKB =
      typeof req.sizeKB === 'number' && req.sizeKB > 0
        ? req.sizeKB
        : typeof req.sizeMB === 'number' && req.sizeMB > 0
          ? req.sizeMB * 1024
          : STORAGE_BENCH_SIZE_KB.default;
    const sizeKB = clamp(Math.round(askedKB), STORAGE_BENCH_SIZE_KB);
    const blockKB = clamp(Math.round(typeof req.blockKB === 'number' && req.blockKB > 0 ? req.blockKB : STORAGE_BENCH_BLOCK_KB.default), STORAGE_BENCH_BLOCK_KB);
    const passes = clamp(Math.round(typeof req.passes === 'number' && req.passes > 0 ? req.passes : STORAGE_BENCH_PASSES.default), STORAGE_BENCH_PASSES);
    if (this.scenarios.sdMissing) {
      this.respondError(frame, 'SD_NOT_MOUNTED', 'Benchmark stopped at SD_NOT_MOUNTED after 0 ms — no card mounted');
      return;
    }
    if (this.scenarios.sdFull) {
      this.respondError(frame, 'WRITE_FAILED', 'Benchmark stopped at WRITE_FAILED after 12 ms — no free space on the card');
      return;
    }
    const writeMBs = Math.round(this.rand(7.5, 11.5) * 100) / 100;
    const readMBs = Math.round(this.rand(15, 21) * 100) / 100;
    const pass = (kb: number, chunkKB: number): StorageBenchPass => {
      const bytes = kb * 1024;
      const chunkBytes = Math.min(chunkKB, kb) * 1024;
      const chunks = Math.ceil(bytes / chunkBytes);
      const writeMs = Math.max(1, Math.round((bytes / 1048576 / writeMBs) * 1000));
      const readMs = Math.max(1, Math.round((bytes / 1048576 / readMBs) * 1000));
      const meanUs = Math.round((writeMs * 1000) / chunks);
      const p95Us = Math.round(meanUs * this.rand(1.6, 2.2));
      const worstUs = Math.round(p95Us * this.rand(3, 9));
      const crc = this.hex8();
      return {
        bytes,
        writeMs,
        readMs,
        writeBytesPerSec: Math.round((bytes * 1000) / writeMs),
        readBytesPerSec: Math.round((bytes * 1000) / readMs),
        crc32Written: crc,
        crc32Read: crc,
        crcMatch: true,
        chunkBytes,
        chunks,
        worstWriteChunkUs: worstUs,
        bestWriteChunkUs: Math.max(1, Math.round(meanUs * this.rand(0.4, 0.7))),
        meanWriteChunkUs: meanUs,
        p95WriteChunkUs: p95Us,
      };
    };
    const sustained = pass(sizeKB, blockKB);
    const small = pass(STORAGE_BENCH_SMALL_KB, blockKB);
    const totalMs = (sustained.writeMs + sustained.readMs) * passes + small.writeMs + small.readMs + this.randInt(20, 60);
    const result: StorageBenchResult = {
      writeMBs,
      readMBs,
      worstBlockMs: sustained.worstWriteChunkUs / 1000,
      p95BlockMs: sustained.p95WriteChunkUs / 1000,
      bytes: sustained.bytes,
      ok: true,
      failedPhase: null,
      passes,
      totalMs,
      cleanupOk: true,
      sustained,
      small,
    };
    // Hold the lock for a scaled-down run, capped so a large request does
    // not stall the fixture's clock for a real minute.
    const holdMs = Math.min(2000, Math.round(totalMs / 20));
    this.captureBusyUntil = Math.max(this.captureBusyUntil, this.now() + holdMs);
    this.after(holdMs, () => {
      // A verified round trip at a megabyte rather than 64 KB — the same
      // evidence the firmware records for HWV SD_LDO_CH4.
      this.benchProven = true;
      this.log('SD', `bench ${sizeKB} KB × ${passes} @ ${blockKB} KB — write ${writeMBs} MB/s, worst block ${result.worstBlockMs.toFixed(1)} ms`);
      this.respond(frame, result);
    });
  }

  private handleLinkStats(frame: Frame) {
    const { cam } = decodeJson<{ cam: CamId }>(frame.payload);
    if (!CAM_IDS.includes(cam)) {
      this.respondError(frame, 'INVALID_ARGUMENT', 'cam must be cam1..cam4');
      return;
    }
    const link = this.linkStats[cam];
    const stats: CameraLinkStats = {
      cam,
      baud: this.uartBaud,
      connected: !this.busUnreachable(cam),
      rxFrames: link.rxFrames,
      txFrames: link.txFrames,
      rxBytes: link.rxBytes,
      txBytes: link.txBytes,
      crcErrors: link.crcErrors,
      decoderResyncs: link.decoderResyncs,
      timeouts: link.timeouts,
      retries: link.retries,
      duplicateFrames: link.duplicateFrames,
      lastSequence: link.lastSequence,
      latencyMaxMs: link.latencyMaxMs,
      lastNodeBootReason: this.busUnreachable(cam) ? null : 'power-on',
      lastError: link.lastError,
      // Every preview frame is a capture, a chunked read and a release over
      // this UART, so the finder's rate is a link measurement.
      viewfinderFpsX10: this.viewfinderFpsX10(cam),
    };
    this.respond(frame, stats);
  }

  private handleLinkStatsReset(frame: Frame) {
    const { cam } = decodeJson<{ cam: CamId }>(frame.payload);
    if (!CAM_IDS.includes(cam)) {
      this.respondError(frame, 'INVALID_ARGUMENT', 'cam must be cam1..cam4');
      return;
    }
    const keepSeq = this.linkStats[cam].lastSequence;
    this.linkStats[cam] = freshLinkCounters();
    this.linkStats[cam].lastSequence = keepSeq;
    this.respond(frame, { ok: true });
  }

  private handleSoakTest(frame: Frame) {
    const req = decodeJson<{ cam?: CamId; captures?: number; delayMs?: number; keepAll?: boolean }>(frame.payload);
    const cam = (req.cam ?? 'cam1') as CamId;
    if (!CAM_IDS.includes(cam)) {
      this.respondError(frame, 'INVALID_ARGUMENT', 'cam must be cam1..cam4');
      return;
    }
    if (this.busUnreachable(cam)) {
      this.respondError(frame, 'CAMERA_OFFLINE', `${cam.toUpperCase()} did not answer`);
      return;
    }
    if (this.scenarios.sdMissing) {
      this.respondError(frame, 'SD_NOT_MOUNTED', 'No durable storage path');
      return;
    }
    if (this.soakRunning) {
      this.respondError(frame, 'BUSY', 'A soak run is already active');
      return;
    }

    const captures = Math.min(Math.max(1, Math.floor(req.captures ?? 100)), 1000);
    const jobId = `job_${++this.jobCounter}`;
    this.jobs.set(jobId, { id: jobId, cmd: Cmd.CAMERA_SOAK_TEST, step: 0, steps: captures });
    this.soakRunning = true;
    this.respond(frame, { jobId, accepted: true });

    // The simulated bench compresses the requested delay the same way the
    // SYNC_BENCH mock compresses triggers — the summary math is what matters.
    const tick = Math.min(Math.max(100, Math.floor(req.delayMs ?? 1000)), 200);
    const batch = Math.max(1, Math.round(captures / 10));
    let successful = 0;
    let failed = 0;
    let crcErrors = 0;
    let timeouts = 0;
    let sdErrorCount = 0;
    const jpeg: number[] = [];
    const ready: number[] = [];
    const transfer: number[] = [];
    const sdWrite: number[] = [];
    const errorCounts = new Map<string, number>();
    let firstUuid: string | null = null;
    let lastUuid: string | null = null;
    const leakStart = this.leakKB;

    for (let i = 0; i < captures; i++) {
      this.after(40 + i * tick, () => {
        const job = this.jobs.get(jobId);
        if (!job) return; // cancelled by a reboot or a dropped link
        const r = this.benchCapture(cam);
        if (r.ok) {
          successful++;
          jpeg.push(r.jpegBytes!);
          ready.push(r.readyMs!);
          transfer.push(r.transferMs!);
          sdWrite.push(r.sdMs!);
          const uuid = this.mockUuid();
          if (firstUuid === null) firstUuid = uuid;
          lastUuid = uuid;
        } else {
          failed++;
          if (r.code === 'TRANSFER_CRC_MISMATCH') crcErrors++;
          if (r.code === 'CAMERA_OFFLINE') timeouts++;
          if (r.code!.startsWith('SD_')) sdErrorCount++;
          errorCounts.set(r.code!, (errorCounts.get(r.code!) ?? 0) + 1);
        }
        job.step = i + 1;
        if ((i + 1) % batch === 0 || i + 1 === captures) {
          this.sendEvent(Evt.JOB_PROGRESS, {
            jobId,
            progress: (i + 1) / captures,
            step: 'capture',
            message: `${i + 1}/${captures} captures, ${failed} failed`,
          });
        }
      });
    }

    const stat = (xs: number[]) => ({
      min: xs.length > 0 ? Math.min(...xs) : null,
      max: xs.length > 0 ? Math.max(...xs) : null,
      avg: xs.length > 0 ? Math.round(xs.reduce((a, b) => a + b, 0) / xs.length) : null,
    });

    this.after(40 + captures * tick + 60, () => {
      if (!this.jobs.delete(jobId)) return;
      this.soakRunning = false;
      const j = stat(jpeg);
      const rd = stat(ready);
      const tr = stat(transfer);
      const sw = stat(sdWrite);
      const leaked = this.leakKB - leakStart;
      this.sendEvent(Evt.JOB_COMPLETE, {
        jobId,
        result: {
          cam,
          attempted: captures,
          successful,
          failed,
          crcErrors,
          timeouts,
          nodeResets: 0,
          p4Resets: 0,
          sdErrors: sdErrorCount,
          minJpegBytes: j.min, maxJpegBytes: j.max, avgJpegBytes: j.avg,
          minCaptureReadyMs: rd.min, maxCaptureReadyMs: rd.max, avgCaptureReadyMs: rd.avg,
          minTransferMs: tr.min, maxTransferMs: tr.max, avgTransferMs: tr.avg,
          minSdWriteMs: sw.min, maxSdWriteMs: sw.max, avgSdWriteMs: sw.avg,
          heapDeltaKB: leaked > 0 ? -leaked : this.randInt(-1, 1),
          psramDeltaKB: leaked > 0 ? -4 * leaked : this.randInt(-2, 2),
          firstCaptureUuid: firstUuid,
          lastCaptureUuid: lastUuid,
          errors: Array.from(errorCounts, ([code, count]) => ({ code, count })),
        },
      });
      this.log('P4', `soak ${jobId} done — ${successful}/${captures} ok, ${failed} failed`);
    });
  }

  /**
   * GET_HW_VALIDATION: the runtime registry, mirrored row for row from
   * `hwv_item_t` (firmware/p4/main/hardware_validation.h) with the wire ids
   * `ITEM_IDS` carries in the matching `.c` — no `HWV_` prefix on the wire,
   * that is the C enum's spelling. 56 rows, in enum order, because the
   * registry is append-only (statuses persist in NVS by index) and a host
   * that counts them must see the number the firmware reports.
   *
   * An item is `validated` only on the terms the firmware uses: the real
   * event, on this unit. The rows nothing in firmware marks — CAM_PWR_EN,
   * SYNC_TRIGGER, the dead FLASH_EN_GPIO28 — stay `unvalidated` here too,
   * and the C6 rows flip only on the simulated-future profile with the radio
   * up, since no default build drives a pin toward the coprocessor.
   */
  private handleHwValidation(frame: Frame) {
    const sd = !this.scenarios.sdMissing;
    const future = FIRMWARE_PROFILES[this.firmwareProfileId].simulatedFuture;
    const radioUp = future && !this.scenarios.wifiLost && this.networks.some((n) => n.autoJoin);
    const serverUp = radioUp && !this.scenarios.rollServerUnreachable;
    const item = (id: string, ok: boolean, detail?: string): HwValidationItem =>
      ok ? { id, status: 'validated', ...(detail ? { detail } : {}) } : { id, status: 'unvalidated' };
    const camUp = (id: CamId) => !this.busUnreachable(id) && this.cams[id].rebootUntil <= this.now();
    const sensorUp = (id: CamId) => camUp(id) && this.cams[id].fault !== 'sensor-missing';
    const sensorName = (id: CamId) => (this.cams[id].sensorProfile === 'OV5640_AF' ? 'OV5640' : 'OV3660');
    const camRows = (id: CamId): HwValidationItem[] => {
      const label = id.toUpperCase();
      return [
        item(`${label}_UART`, camUp(id), 'node HELLO answered'),
        item(`${label}_NODE_LINK`, camUp(id), 'node HELLO answered'),
        item(`${label}_SENSOR_DETECT`, sensorUp(id), sensorName(id)),
        item(`${label}_JPEG_TRANSFER`, this.captureProven && camUp(id), 'transfer CRC matched node CRC'),
        item(`${label}_SD_WRITE`, this.captureProven && camUp(id) && sd, 'frame written and closed clean'),
      ];
    };
    const items: HwValidationItem[] = [
      // The host is literally talking to this device, so its Studio
      // transport is proven by construction.
      item('USB_SERIAL_JTAG', true, 'host frame decoded over USB-Serial-JTAG'),
      item('SD_CLK_GPIO43', sd, 'mounted'),
      item('SD_CMD_GPIO44', sd, 'mounted'),
      item('SD_D0_GPIO39', sd, 'mounted'),
      item('SD_D1_GPIO40', sd, 'mounted'),
      item('SD_D2_GPIO41', sd, 'mounted'),
      item('SD_D3_GPIO42', sd, 'mounted'),
      item('SD_LDO_CH4', sd, this.benchProven ? 'bench read-back CRC verified' : 'mounted'),
      // JP1 pins 7 and 9; board_d4v1.h BOARD_CAM1_TX / BOARD_CAM1_RX.
      item('CAM1_TX_GPIO52', camUp('cam1'), 'node HELLO answered'),
      item('CAM1_RX_GPIO51', camUp('cam1'), 'node HELLO answered'),
      item('CAM1_BAUD_921600', camUp('cam1'), 'node HELLO at 921600'),
      item('CAM1_NODE_LINK', camUp('cam1'), 'node HELLO answered'),
      item('CAM1_SENSOR_DETECT', sensorUp('cam1'), sensorName('cam1')),
      item('CAM1_CAPTURE', this.captureProven, 'checksummed capture'),
      item('CAM1_JPEG_TRANSFER', this.captureProven, 'transfer CRC matched node CRC'),
      item('CAM1_SD_WRITE', this.captureProven && sd, 'stored file checksum verified'),
      // The body. Each flips on the real event: the panel lit, the codec
      // answered, samples were clocked out. All of that happened at boot.
      item('DSI_PANEL_ST7701', true, 'init table accepted, DPI running'),
      item('BACKLIGHT_GPIO23', true, 'driven high at panel init'),
      item('I2C_SHARED_BUS', true, 'GT911 and ES8311 both answered'),
      item('TOUCH_GT911', true, 'first touch reported'),
      item('AUDIO_ES8311', true, 'answered at 0x18 on the shared bus'),
      item('AUDIO_AMP_GPIO11', this.config.body.sounds.startup, 'samples clocked out with the amp enabled'),
      // Driving the pin proves the P4 end and nothing past it: unmarked,
      // like the firmware, until a meter on the bank's rail says otherwise.
      item('CAM_PWR_EN_GPIO31', false),
      ...camRows('cam2'),
      ...camRows('cam3'),
      ...camRows('cam4'),
      // The shared trigger: capture.c drives it; the row waits on a node that
      // says it saw the edge, or a scope on JP1 19.
      item('SYNC_TRIGGER_GPIO32', false),
      // Dead row since ECN-0003 — GPIO28 went to the shutter and the flash has
      // no P4 pin. Can never flip on a D4-V1 body; kept for its NVS index.
      item('FLASH_EN_GPIO28', false),
      item('BTN_SHUTTER', this.shutterPressed, 'GPIO28 pressed on JP1 21'),
      // ESP32-C6 radio, in bring-up order. None can flip in the default build.
      item('SD_SLOT0', sd, 'mounted on slot 0'),
      item('C6_EN_GPIO54', radioUp, 'enable line behaviour measured'),
      item('C6_SDIO_PINS', radioUp, 'hosted transport enumerated on slot 1'),
      item('C6_LINK_HANDSHAKE', radioUp, 'transport usable both directions'),
      item('C6_SLAVE_VERSION', radioUp, 'hosted slave version matched'),
      item('C6_WIFI_SCAN', radioUp, 'scan returned networks'),
      item('C6_WIFI_ASSOCIATE', radioUp, 'associated to a named network'),
      item('C6_DHCP', radioUp, '192.168.1.74'),
      item('C6_DNS', serverUp, 'API host name resolved'),
      item('C6_SNTP', radioUp && this.clockSource === 'network', 'wall clock adopted from the network'),
      item('C6_TLS', serverUp, 'certificate-verified HTTPS response'),
      item('SD_C6_COEXIST', radioUp && sd, 'scan succeeded before and after card I/O'),
      item('C6_ROLL_UPLOAD', serverUp && this.uploads.uploaded > 0, 'one capture reached a Roll'),
      item('ROLL_DEVICE_REGISTER', serverUp && this.rollCredentials !== null, 'server issued a device credential'),
      item('ROLL_RECONNECT', false),
    ];
    this.respond(frame, { p4ResetReason: this.resetReason, items });
  }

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
      this.dispatchCommand(frame);
    } catch (err) {
      this.respondError(frame, 'BAD_REQUEST', err instanceof Error ? err.message : String(err));
    }
  }

  /**
   * The capability report, base flags merged with any Twin override (§11).
   *
   * One function rather than an object literal inside GET_CAPABILITIES, so a
   * handler that has to behave according to a flag — GET_POWER_STATUS on
   * `powerTelemetry` — reads the same object the host was shown. A device
   * that reports a flag one way and acts another is the drift the report
   * exists to prevent.
   */
  private effectiveCapabilities(): Record<string, boolean | number> {
    const legacy = this.scenarios.legacyFirmware;
    return {
      cameraCount: 4,
      wiggle: true,
      quad: true,
      gallery: true,
      flashControl: true,
      // A firmware that predates the timing work reports these false;
      // Studio must degrade gracefully rather than time out.
      vsyncTelemetry: !legacy,
      phaseCalibration: !legacy,
      xiaoProxyUpdate: !legacy,
      linkBench: !legacy,
      customSounds: !legacy,
      // True, not `!legacy`, because the four recipe handlers below are
      // unconditional: neither the legacy nor the unsupportedCommands
      // scenario removes them, and a device that claimed otherwise while
      // still answering would be the drift this report exists to prevent.
      // A firmware profile that predates 0.4.8 turns the flag off through
      // its own capability map instead.
      recipes: true,
      // OV5640_AF capability group (audit #55): derived from the actual
      // per-camera sensor profiles, never assumed from a model name.
      autofocus: !legacy && this.hasAutofocus(),
      focusLock: !legacy && this.hasAutofocus(),
      manualFocus: !legacy && this.hasAutofocus(),
      // 04 §7 Network/Roll. Same predicate the dispatcher gates on, so
      // what the device claims and what it answers cannot drift apart.
      rollUpload: this.supportsNetworkRoll(),
      network: this.supportsNetworkRoll(),
      roll: this.supportsNetworkRoll(),
      // The reference device's own flag (commands.md: "syncBench is the only
      // flag the reference device reports that the interface does not
      // declare"). Firmware never emits it and dispatches SYNC_BENCH without a
      // gate; here it rides the same predicate as the gate on the command so
      // the legacy scenario's claim and answer agree.
      syncBench: this.supportsBench(),
      // Milestone 1B bench diagnostics — same predicate as the gate on
      // STORAGE_SELF_TEST / CAMERA_LINK_STATS(_RESET) / CAMERA_SOAK_TEST /
      // GET_HW_VALIDATION below.
      benchDiagnostics: this.supportsBench(),
      // The Screen group (#246): same predicate as the gate on GET_SCREEN,
      // SCREEN_PLATE, UI_TAP and UI_KEY below.
      screenControl: this.supportsScreen(),
      // True for the demo device, which is a body whose backlight is on a
      // PWM channel — `body.brightness` is stored and echoed and there is
      // no panel here to darken, so nothing dims either way. It reports
      // true so the enabled path of Studio's slider has a device to run
      // against; D4-V1 hardware cannot dim (contract D11) and the 0.4.9
      // firmware profile turns the flag off through its capability map.
      brightnessControl: true,
      // The seven flags D17 records the firmware advertising, stated here so
      // the demo device stops under-advertising what every real profile
      // already says. Each is a hardware or build fact, not a demo choice:
      /** GET/SET/SAVE/RESET_CONFIG answer (0.2.0+). */
      configStore: true,
      /** MEDIA_LIST/INFO/DELETE/FAVORITE answer; `gallery` above is the pixels. */
      mediaIndex: true,
      /** autoDimS / sleepS / camIdleTimeoutS act — the half of power that works. */
      powerManagement: true,
      /**
       * False, and the firmware hardcodes it false: nothing on D4-V1 routes a
       * sense divider or a gauge bus to the P4 (contract D10). GET_POWER_STATUS
       * reads this same object, so batteryV/batteryPct are null on the wire
       * unless a Twin override flips it — the internal pack model is for the
       * Twin's POWER tab, not for the protocol.
       */
      powerTelemetry: false,
      /**
       * False since ECN-0003: GPIO28 / JP1 21 went to the shutter and the
       * flash became an external module with no P4 pin. `flashControl` above
       * stays true — the firmware holds the window open with nothing on the
       * other end, which is exactly the distinction the two flags exist for.
       */
      flashHardware: false,
      /** The ESP32-C6 is on the Guition carrier whatever the build links. */
      radioFitted: true,
      /**
       * A route to that radio is what the network group needs, so this rides
       * the same predicate as `network`: the default D4-V1 build has none and
       * every real profile overrides it to false; the demo device, which
       * answers NETWORK_STATUS "connected", cannot honestly say otherwise.
       */
      radioRouted: this.supportsNetworkRoll(),
      // KINO Twin §11: editable to test future firmware/hardware.
      ...(this.capabilityOverrides ?? {}),
    };
  }

  /**
   * Where the panel's idle timeouts have got to (contract D11), from the
   * body's own activity clock: `awake` → `dim` at `autoDimS` → `asleep` at
   * `sleepS`, 0 meaning never. The camera bank has its own timeout and is not
   * a stage. Tracked on hardware that cannot dim, exactly as the firmware
   * tracks it — the stage is real, the brightness change is not.
   */
  private powerStage(): {
    stage: 'awake' | 'dim' | 'asleep';
    idleSeconds: number;
    displayOn: boolean;
    cameraBankPowered: boolean;
  } {
    const idleSeconds = Math.max(0, Math.floor((this.now() - this.lastActivityAt) / 1000));
    const { autoDimS, sleepS, camIdleTimeoutS } = this.config.body;
    const stage = sleepS > 0 && idleSeconds >= sleepS ? 'asleep' : autoDimS > 0 && idleSeconds >= autoDimS ? 'dim' : 'awake';
    return {
      stage,
      idleSeconds,
      displayOn: stage !== 'asleep',
      cameraBankPowered: !(camIdleTimeoutS > 0 && idleSeconds >= camIdleTimeoutS),
    };
  }

  /** The capture lock, as the diagnostics see it: a shot in flight or a soak run. */
  private captureBusy(): boolean {
    return this.soakRunning || this.now() < this.captureBusyUntil;
  }

  /** Per-camera viewfinder rate, tenths of a frame per second, from recent frames. */
  private viewfinderFpsX10(id: CamId): number {
    const stamps = this.cams[id].viewfinder.stamps;
    if (stamps.length < 2) return 0;
    const span = stamps[stamps.length - 1] - stamps[0];
    if (span <= 0) return 0;
    return Math.round(((stamps.length - 1) * 10_000) / span);
  }

  private dispatchCommand(frame: Frame) {
    const cmd = frame.type as Cmd;

    // Firmware profile gate (issue #72): a profile pinned to a real firmware
    // generation answers exactly that firmware's command surface — HELLO is
    // always alive, everything unimplemented NACKs with the firmware version
    // in the message, exactly like the C dispatcher's default arm.
    const profileCommands = FIRMWARE_PROFILES[this.firmwareProfileId].implementedCommands;
    if (profileCommands !== null && frame.type !== Cmd.HELLO && !profileCommands.includes(frame.type)) {
      this.respondError(
        frame,
        'UNSUPPORTED_COMMAND',
        `Command ${Cmd[cmd] ?? '0x' + frame.type.toString(16)} not implemented in firmware ${this.p4Fw}`,
      );
      return;
    }

    const gated =
      (this.scenarios.unsupportedCommands &&
        MockKinoDevice.OPTIONAL_COMMANDS.includes(frame.type)) ||
      (!this.supportsNetworkRoll() &&
        MockKinoDevice.NETWORK_ROLL_COMMANDS.includes(frame.type)) ||
      (!this.supportsBench() && MockKinoDevice.BENCH_COMMANDS.includes(frame.type)) ||
      (!this.supportsBench() && frame.type === Cmd.SYNC_BENCH) ||
      (!this.supportsScreen() && MockKinoDevice.SCREEN_COMMANDS.includes(frame.type));
    if (gated) {
      this.respondError(
        frame,
        'UNSUPPORTED_COMMAND',
        `Command ${Cmd[cmd] ?? '0x' + frame.type.toString(16)} not implemented in firmware ${this.p4Fw}`,
      );
      return;
    }

    // Maintenance's own deadline, checked on the next command as the body
    // checks it on its read loop; every FW_* command pushes it out.
    if (this.maintenance && this.now() >= this.maintenanceUntil) {
      this.maintenance = false;
      this.startAmbient();
      this.log('P4', 'maintenance ended: no command for 600 s');
    }
    if (this.maintenance && frame.type >= Cmd.FW_QUERY && frame.type <= Cmd.FW_STATUS) {
      this.maintenanceUntil = this.now() + MAINT_HOLD_MS;
    }

    switch (cmd) {
      case Cmd.HELLO: {
        // KINO Twin §12: a boot glitch that swallows the first handshake —
        // one-shot, exercising the same reconnect/retry path a real dropped
        // frame would.
        if (this.scenarios.dropFirstHello) {
          this.scenarios.dropFirstHello = false;
          this.scenarioCb?.();
          return;
        }
        const req = decodeJson<{ nonce?: number; hostEpochMs?: number; hostUtcOffsetMin?: number }>(
          frame.payload,
        );
        /* Take the host's clock the same way firmware does, including the
         * same sanity bound. A device with no RTC has no other source, and a
         * host sending seconds where milliseconds were meant would otherwise
         * date every capture to 1970 and persist it. */
        if (
          typeof req.hostEpochMs === 'number' &&
          req.hostEpochMs >= 1577836800000 &&
          req.hostEpochMs <= 4102444800000
        ) {
          this.clockSource = 'host';
        }
        // 04 §4: selected protocol, nonce echo, device ID, boot/session ID.
        //
        // A device that selects a protocol outside the offered range is the
        // one handshake failure a retry cannot fix, and the host has to say so
        // rather than time out. The framing version is untouched — this is
        // firmware from the future, not a corrupt stream.
        this.respond(frame, {
          product: 'KINO',
          protocol: this.scenarios.protocolMismatch ? 99 : PROTOCOL_VERSION,
          nonce: req.nonce,
          deviceId: this.deviceId,
          sessionId: this.sessionId,
          clockSource: this.clockSource,
        });
        return;
      }
      case Cmd.NETWORK_LIST:
      case Cmd.NETWORK_SET:
      case Cmd.NETWORK_DELETE:
      case Cmd.NETWORK_STATUS:
        this.handleNetwork(frame, cmd);
        return;
      case Cmd.ROLL_STATUS:
      case Cmd.ROLL_CREATE:
      case Cmd.ROLL_JOIN:
      case Cmd.ROLL_LEAVE:
        this.handleRoll(frame, cmd);
        return;
      case Cmd.UPLOAD_QUEUE_STATUS:
        this.respond(frame, this.uploadQueueReport());
        return;
      case Cmd.UPLOAD_QUEUE_RETRY: {
        const retried = this.uploads.failed;
        this.uploads.pending += retried;
        this.uploads.failed = 0;
        if (retried > 0) {
          this.log('P4', `upload retry — ${retried} item(s) requeued`);
          // A queue that had already drained is asleep; requeued work wakes it.
          if (this.scenarios.uploadBacklog) this.armUploadDrain();
        }
        this.respond(frame, { ok: true, retried, queue: this.uploadQueueReport() });
        return;
      }
      case Cmd.GET_SCREEN:
        this.respondScreen(frame, this.screenUi.getScreen(decodeJson(frame.payload)));
        return;
      case Cmd.SCREEN_PLATE:
        this.lastActivityAt = this.now();
        this.respondScreen(frame, this.screenUi.screenPlate(decodeJson(frame.payload)));
        return;
      case Cmd.UI_TAP:
        this.lastActivityAt = this.now();
        this.respondScreen(frame, this.screenUi.uiTap(decodeJson(frame.payload)));
        return;
      case Cmd.UI_KEY:
        this.lastActivityAt = this.now();
        this.respondScreen(frame, this.screenUi.uiKey(decodeJson(frame.payload)));
        return;
      case Cmd.UPLOAD_ENQUEUE: {
        const { captureId } = decodeJson<{ captureId?: string }>(frame.payload);
        if (typeof captureId !== 'string' || captureId.length === 0) {
          this.respondError(frame, 'INVALID_ARGUMENT', 'captureId is required');
          return;
        }
        // Queueing into no Roll would silently drop the capture. The camera
        // has to be on one before it accepts work for it.
        if (!this.roll) {
          this.respondError(frame, 'INVALID_STATE', 'Not on a roll');
          return;
        }
        if (!this.media.list().some((c) => c.id === captureId)) {
          this.respondError(frame, 'NOT_FOUND', `No capture ${captureId}`);
          return;
        }
        this.uploads.pending++;
        this.log('P4', `queued ${captureId} for roll ${this.roll.slug}`);
        // A queue that had already drained is asleep; new work wakes it.
        if (this.scenarios.uploadBacklog) this.armUploadDrain();
        this.respond(frame, { ok: true, captureId, queue: this.uploadQueueReport() });
        return;
      }
      case Cmd.GET_CAPABILITIES: {
        this.respond(frame, {
          protocol: PROTOCOL_VERSION,
          hardware: 'kino-v1',
          firmware: this.p4Fw,
          capabilities: this.effectiveCapabilities(),
          limits: {
            // M1B firmware honestly caps at its one validated baud (issue #72).
            maxUartBaud: FIRMWARE_PROFILES[this.firmwareProfileId].maxUartBaud,
            currentUartBaud: this.uartBaud,
            maxResolution: '2048x1536',
            maxGalleryPageSize: 100,
          },
          configSchemaVersion: 1,
          // No `firmwareMismatch` here any more: the firmware never sends one
          // and nothing in Studio or the Twin read it. The nodeFwMismatch
          // scenario still shows in GET_DEVICE_INFO / FW_QUERY, where CAM4
          // reports 0.0.9 — which is how a host detects it on hardware.
        });
        return;
      }
      case Cmd.GET_DEVICE_INFO:
        this.respond(frame, {
          product: this.identity.product,
          hardware: this.identity.hardwareRevision,
          serial: this.identity.serial,
          protocol: PROTOCOL_VERSION,
          p4Firmware: this.p4Fw,
          // Offline nodes report empty strings, and the sensor string follows
          // each camera's actual profile — matching the M1B firmware's
          // handle_device_info rather than a hardcoded happy path.
          cameraFirmware: CAM_IDS.map((id) => (this.busUnreachable(id) ? '' : this.camFirmware(id))),
          sensors: CAM_IDS.map((id) =>
            this.busUnreachable(id) ? '' : this.cams[id].sensorProfile === 'OV5640_AF' ? 'OV5640' : 'OV3660',
          ),
          sdPresent: !this.scenarios.sdMissing,
          sdFreeMB: this.scenarios.sdMissing || this.scenarios.sdFull ? 0 : this.sdFreeMB,
          activeMode: this.config.mode,
          activeRecipe: this.config.wiggle.recipeId,
        });
        return;
      case Cmd.GET_CAMERA_INFO:
        this.respond(frame, { cameras: CAM_IDS.map((id) => this.cameraInfo(id)) });
        return;
      case Cmd.GET_POWER_STATUS: {
        const stage = this.powerStage();
        const measured = this.effectiveCapabilities().powerTelemetry === true;
        if (!measured) {
          /* What `handle_power_status()` sends on D4-V1 (contract D10): no
           * gauge, no divider, so the two figures are null and say so. The
           * state is the only distinction the board supports — a host is
           * talking to it, which is `usb` — and nothing can sense a charger,
           * so `charging` is never true. The Twin's pack model stays inside
           * the Twin (TwinSnapshot.batteryV); the wire carries what the body
           * knows, not what the simulator does. */
          const status: PowerStatus = {
            batteryV: null,
            batteryPct: null,
            batteryMeasured: false,
            state: 'usb',
            charging: false,
            displayStage: stage.stage,
            idleSeconds: stage.idleSeconds,
            displayOn: stage.displayOn,
            cameraBankPowered: stage.cameraBankPowered,
          };
          this.respond(frame, status);
          return;
        }
        /* A body with telemetry (a Twin override, a future carrier): the pack
         * model goes on the wire, with the same scenarios shaping it. */
        let v = this.batteryV;
        if (this.scenarios.lowBattery) v = 3.42;
        // KINO Twin §20 batterySag: a steady 3.55 V baseline that dips a
        // further 0.25 V for a moment right after a capture draws current.
        else if (this.scenarios.batterySag) v = this.now() < this.batterySagUntil ? 3.3 : 3.55;
        const pct = Math.max(0, Math.min(100, Math.round(((v - 3.3) / (4.2 - 3.3)) * 100)));
        const charging = this.scenarios.chargerConnected;
        const status: PowerStatus = {
          batteryV: Math.round(v * 100) / 100,
          batteryPct: pct,
          batteryMeasured: true,
          state: charging ? 'usb' : 'battery',
          charging,
          chargingA: charging ? 0.6 : 0,
          // The 5 V rail as this firmware "measures" it: nominal, dipping
          // with the battery-sag transient, dead when the fuse is blown.
          busV: this.scenarios.fuseBlown ? 0 : this.scenarios.batterySag && this.now() < this.batterySagUntil ? 4.82 : 5.0,
          fuse: this.scenarios.fuseBlown ? 'blown' : 'ok',
          displayStage: stage.stage,
          idleSeconds: stage.idleSeconds,
          displayOn: stage.displayOn,
          cameraBankPowered: stage.cameraBankPowered,
        };
        this.respond(frame, status);
        return;
      }
      case Cmd.GET_STORAGE_STATUS: {
        const present = !this.scenarios.sdMissing;
        const freeMB = this.scenarios.sdMissing || this.scenarios.sdFull ? 0 : this.sdFreeMB;
        this.respond(frame, {
          present,
          totalMB: 30432,
          freeMB,
          // Milestone 1B optional fields ride only on a bench-capable build,
          // like real pre-1B firmware would omit them.
          ...(this.supportsBench()
            ? {
                mounted: present,
                filesystem: present ? 'FAT' : null,
                capacityBytes: 30432 * 1024 * 1024,
                freeBytes: freeMB * 1024 * 1024,
                lastError: present ? null : 'MOUNT_FAILED',
                mountAttempts: this.storageMountAttempts,
                writeTestStatus: this.storageWriteTest,
              }
            : {}),
        });
        return;
      }
      case Cmd.GET_CONFIG:
        this.respond(frame, {
          schemaVersion: CONFIG_SCHEMA_VERSION,
          device: 'kino-v1',
          configRevision: this.configRevision,
          config: this.config,
        });
        return;
      case Cmd.SET_CONFIG: {
        const env = decodeJson<{ schemaVersion?: number; config?: Partial<KinoConfig> }>(frame.payload);
        /* Equality, not migration — the envelope enforces nothing else and
         * ConfigEnvelope says so. Comparing against the exported constant
         * means a schema bump moves one number instead of three. */
        if (env.schemaVersion !== undefined && env.schemaVersion !== CONFIG_SCHEMA_VERSION) {
          this.respondError(
            frame,
            'SCHEMA_MISMATCH',
            `Config schema ${env.schemaVersion} not supported by this firmware (expects ${CONFIG_SCHEMA_VERSION})`,
          );
          return;
        }
        const patch = env.config ?? {};
        /* network.apiBase, as pure_api_base_ok() reads it (README D3): a
         * scheme, a host, an optional numeric port, nothing after, printable
         * ASCII, at most 96 characters. Refused rather than stored-and-ignored
         * so a host learns at the write, not at the first upload that goes to
         * the production default instead. */
        const apiBase = patch.network?.apiBase;
        if (apiBase !== undefined) {
          const ok =
            typeof apiBase === 'string' &&
            apiBase.length <= API_BASE_MAX &&
            API_BASE_RE.test(apiBase) &&
            // eslint-disable-next-line no-control-regex
            !/[^\x21-\x7e]/.test(apiBase);
          if (!ok) {
            this.respondError(
              frame,
              'INVALID_ARGUMENT',
              `network.apiBase must be http(s)://host[:port] with no path, at most ${API_BASE_MAX} characters`,
            );
            return;
          }
        }
        const credentials = patch.roll?.credentials;
        if (
          credentials?.deviceToken !== undefined &&
          credentials.deviceId !== undefined &&
          credentials.serverUrl !== undefined
        ) {
          this.rollCredentials = {
            deviceId: credentials.deviceId,
            deviceToken: credentials.deviceToken,
            serverUrl: credentials.serverUrl,
          };
          patch.roll = {
            ...patch.roll,
            credentials: {
              deviceId: credentials.deviceId,
              serverUrl: credentials.serverUrl,
              hasDeviceToken: true,
            },
          };
        }
        this.config = deepMerge(this.config, patch);
        this.configRevision++;
        this.log('P4', `config updated from host (revision ${this.configRevision})`);
        this.respond(frame, { ok: true, configRevision: this.configRevision });
        return;
      }
      case Cmd.SAVE_CONFIG:
        this.log('P4', 'config written to NVS');
        this.respond(frame, { ok: true });
        return;
      case Cmd.RESET_CONFIG:
        this.config = defaultConfig();
        this.rollCredentials = null;
        this.log('P4', 'config reset to defaults');
        this.respond(frame, { ok: true });
        return;
      case Cmd.GET_MODES: {
        /* The shape the P4 actually sends (D21), not the bare string array
         * this mock answered while the type was stale. Availability is
         * derived here too, from the card and the camera the scenario has,
         * so a host tested against the reference device meets the same
         * coherence it meets on hardware. */
        const cardIn = !this.scenarios.sdMissing;
        const camUp = CAM_IDS.some((id) => this.cameraInfo(id).online);
        const why = !cardIn ? 'No card' : !camUp ? 'No camera node answered' : null;
        const modes: GetModesResponse = {
          active: this.config.mode as GetModesResponse['active'],
          modes: (['wiggle', 'quad'] as const).map((id) => ({
            id,
            name: id === 'wiggle' ? 'Wiggle' : 'Quad',
            available: why === null,
            unavailableReason: why,
          })),
        };
        this.respond(frame, modes);
        return;
      }
      case Cmd.SET_MODE: {
        const { mode } = decodeJson<{ mode: 'wiggle' | 'quad' }>(frame.payload);
        this.config.mode = mode;
        this.log('P4', `mode set: ${mode.toUpperCase()}`);
        this.respond(frame, { ok: true });
        return;
      }
      case Cmd.GET_RECIPES:
        this.respond(frame, { factory: FACTORY_RECIPES, custom: [...this.customRecipes.values()] });
        return;
      case Cmd.SET_RECIPE: {
        // `cam` is optional and absence is the original behaviour rather than
        // a default: no cam writes wiggle. A look that is not on the device
        // is refused instead of stored — a config naming a look nobody has is
        // how a slot ends up rendering as the wrong picture at import.
        const { id, cam } = decodeJson<{ id: string; cam?: string }>(frame.payload);
        if (cam !== undefined && cam !== 'all' && !(CAM_IDS as readonly string[]).includes(cam)) {
          this.respondError(frame, 'INVALID_ARGUMENT', `cam must be cam1..cam4 or all, got ${String(cam)}`);
          return;
        }
        const known = FACTORY_RECIPES.some((r) => r.id === id) || this.customRecipes.has(id);
        if (!known) {
          this.respondError(frame, 'NOT_FOUND', `No look ${id}`);
          return;
        }
        if (cam === undefined || cam === 'all') this.config.wiggle.recipeId = id;
        if (cam === 'all') for (const c of CAM_IDS) this.config.quad.slots[c].recipeId = id;
        else if (cam !== undefined) this.config.quad.slots[cam as CamId].recipeId = id;
        this.configRevision++;
        this.log('P4', `look ${id} → ${cam ?? 'wiggle'}`);
        this.respond(frame, { ok: true, id, cam });
        return;
      }
      case Cmd.UPLOAD_RECIPE: {
        const { recipe } = decodeJson<{ recipe: unknown }>(frame.payload);
        const check = validateDeviceRecipe(recipe);
        if (!check.ok) {
          this.respondError(frame, 'INVALID_ARGUMENT', check.error);
          return;
        }
        if (FACTORY_RECIPES.some((r) => r.id === check.recipe.id)) {
          this.respondError(frame, 'FACTORY_LOCKED', 'Factory recipe ids cannot be overwritten');
          return;
        }
        this.customRecipes.set(check.recipe.id, { ...check.recipe, factory: false });
        this.log('P4', `recipe stored: ${check.recipe.name}`);
        this.respond(frame, { ok: true });
        return;
      }
      case Cmd.DELETE_RECIPE: {
        const { id } = decodeJson<{ id: string }>(frame.payload);
        if (FACTORY_RECIPES.some((r) => r.id === id)) {
          this.respondError(frame, 'FACTORY_LOCKED', 'Factory recipes cannot be deleted');
          return;
        }
        // kdp_recipes.c: a look that is not on the card is NOT_FOUND, not a
        // silent `ok` — a host that deletes a look it misspelled learns so.
        if (!this.customRecipes.delete(id)) {
          this.respondError(frame, 'NOT_FOUND', 'No look with that id');
          return;
        }
        this.log('P4', `look deleted: ${id}`);
        this.respond(frame, { ok: true });
        return;
      }
      case Cmd.GET_SOUNDS:
      case Cmd.SOUND_BEGIN:
      case Cmd.SOUND_CHUNK:
      case Cmd.SOUND_END:
      case Cmd.SOUND_READ:
      case Cmd.SOUND_DELETE:
        this.handleSound(frame, cmd);
        return;
      case Cmd.CAMERA_STATUS: {
        const { cam } = decodeJson<{ cam: CamId }>(frame.payload);
        if (cam === 'cam2' && this.scenarios.cam2Timeout) {
          this.camTimeouts++;
          return; // deliberately no response — host times out
        }
        this.respond(frame, this.cameraInfo(cam));
        return;
      }
      case Cmd.CAMERA_TEST: {
        const { cam } = decodeJson<{ cam: CamId }>(frame.payload);
        // KINO Twin §20: offline/power-open NACK CAMERA_OFFLINE — the code
        // `handle_camera_test` uses ("Camera node not connected") — a distinct
        // code from cam2Timeout's CAM_UNREACHABLE, since one is "not there"
        // and the other is "there but not answering in time". These were
        // CAM_OFFLINE / SENSOR_MISSING, the mock's own spellings, until the
        // firmware's names became the ones to keep.
        if (this.busUnreachable(cam)) {
          this.after(400, () => this.respondError(frame, 'CAMERA_OFFLINE', `${cam.toUpperCase()} did not answer test capture`));
          return;
        }
        if (cam === 'cam2' && this.scenarios.cam2Timeout) {
          this.after(400, () => this.respondError(frame, 'CAM_UNREACHABLE', `${cam.toUpperCase()} did not answer test capture`));
          return;
        }
        if (this.cams[cam].fault === 'sensor-missing') {
          this.after(400, () => this.respondError(frame, 'SENSOR_NOT_DETECTED', `${cam.toUpperCase()} node answers but reports no sensor`));
          return;
        }
        const r = this.benchCapture(cam);
        const delay = 350 + (this.cams[cam].fault === 'slow-uart' ? 1200 : 0);
        this.after(delay, () => {
          if (!r.ok) {
            this.log(('C' + cam.slice(-1)) as LogSource, `test capture FAILED — ${r.code}`);
            this.respondError(frame, r.code!, r.message!);
            return;
          }
          const kb = Math.round(r.jpegBytes! / 1024);
          this.log(('C' + cam.slice(-1)) as LogSource, `test capture ok — jpeg ${kb} KB`);
          if (!this.supportsBench()) {
            // Pre-1B firmware shape.
            this.respond(frame, { ok: true, jpegKB: kb, durationMs: r.readyMs });
            return;
          }
          this.respond(frame, this.captureResult(cam, r));
        });
        return;
      }
      case Cmd.CAMERA_CALIBRATE:
        this.handleCalibrate(frame);
        return;
      case Cmd.GET_LOGS:
        // Newest-that-fit, like the firmware: 200 full-length entries
        // serialize past MAX_PAYLOAD, and an unsendable reply is a timeout.
        this.respond(frame, { entries: fitLogEntries(this.logBuffer, 16384 - 64) });
        return;
      case Cmd.CLEAR_LOGS:
        this.logBuffer = [];
        this.respond(frame, { ok: true });
        return;
      case Cmd.SELF_TEST:
        this.handleSelfTest(frame);
        return;
      case Cmd.SYNC_BENCH:
        this.handleSyncBench(frame);
        return;
      case Cmd.STORAGE_SELF_TEST:
        this.handleStorageSelfTest(frame);
        return;
      case Cmd.STORAGE_BENCH:
        this.handleStorageBench(frame);
        return;
      case Cmd.CAMERA_LINK_STATS:
        this.handleLinkStats(frame);
        return;
      case Cmd.CAMERA_LINK_STATS_RESET:
        this.handleLinkStatsReset(frame);
        return;
      case Cmd.CAMERA_SOAK_TEST:
        this.handleSoakTest(frame);
        return;
      case Cmd.GET_HW_VALIDATION:
        this.handleHwValidation(frame);
        return;
      case Cmd.GET_RUNTIME_STATS: {
        const uptimeMs = Math.max(0, this.now() - this.bootedAt);
        const stats: RuntimeStats & { uartBaud: number } = {
          uptimeS: Math.round(uptimeMs / 1000),
          resetReason: this.resetReason,
          freeHeapKB: this.randInt(148, 176),
          freePsramKB: this.randInt(11800, 14200),
          // A node that is not answering has no die temperature to report:
          // null, never a plausible number (the type says so).
          tempC: {
            p4: Math.round(this.rand(38, 46)),
            cams: CAM_IDS.map((id) => (this.cameraInfo(id).online ? Math.round(this.rand(34, 44)) : null)) as [
              number | null,
              number | null,
              number | null,
              number | null,
            ],
          },
          uartBaud: this.uartBaud,
          protocol: {
            droppedPackets: this.decoder.stats.resyncs,
            crcFailures: this.decoder.stats.crcFailures,
            cameraTimeouts: this.camTimeouts,
            sdErrors: this.sdErrors,
            // This device writes to a sink that never blocks, so nothing is
            // ever dropped for want of a draining host — the counters exist
            // so a host reads a zero rather than an absence (0.4.10+).
            droppedLogEvents: 0,
            droppedTxFrames: 0,
          },
          // The display loop's liveness (0.4.18+). The mock's UI loop is the
          // Twin's, which turns over as long as the body is up: a pass every
          // ~50 ms since boot, the last one a moment ago, never stalled.
          ui: {
            passes: Math.floor(uptimeMs / 50),
            lastPassAgeMs: this.randInt(20, 90),
            stalled: false,
          },
        };
        this.respond(frame, stats);
        return;
      }
      case Cmd.ENTER_MAINTENANCE: {
        // The D4-V1 takes the capture lock to enter and waits up to 2 s for
        // it: a capture that ends inside that is waited out, one that does
        // not (or a soak run) is INVALID_STATE. Entering again refreshes the
        // deadline.
        const enter = () => {
          this.maintenanceUntil = this.now() + MAINT_HOLD_MS;
          if (!this.maintenance) {
            this.maintenance = true;
            this.stopAmbient();
            this.log('P4', 'maintenance mode — capture disabled');
          }
          this.respond(frame, { ok: true });
        };
        if (this.maintenance || !this.captureBusy()) {
          enter();
          return;
        }
        const waitMs = this.captureBusyUntil - this.now();
        if (this.soakRunning || waitMs > 2000) {
          this.respondError(frame, 'INVALID_STATE', 'A capture is running');
          return;
        }
        this.after(waitMs, enter);
        return;
      }
      case Cmd.EXIT_MAINTENANCE:
        // Ok while out, too: the updater exits after a halted run without
        // knowing whether the deadline already ended it.
        if (this.maintenance) {
          this.maintenance = false;
          this.startAmbient();
          this.log('P4', 'maintenance mode exited');
        }
        this.respond(frame, { ok: true });
        return;
      case Cmd.REBOOT:
        this.respond(frame, { ok: true });
        this.afterLifecycle(300, () => this.reboot('host-reboot'));
        return;
      case Cmd.FACTORY_RESET:
        this.config = defaultConfig();
        this.customRecipes.clear();
        this.customSounds.clear();
        this.soundSession = null;
        this.calibration = neutralCalibration();
        this.log('P4', 'factory reset — config, recipes, sounds, calibration cleared');
        this.respond(frame, { ok: true });
        this.afterLifecycle(400, () => this.reboot('factory-reset'));
        return;
      case Cmd.FW_QUERY: {
        const targets: Record<string, { version: string; state: string }> = {
          p4: { version: this.p4Fw, state: this.fwStates.p4.state },
        };
        for (const id of CAM_IDS) targets[id] = { version: this.camFirmware(id), state: this.fwStates[id].state };
        // Six targets, because TargetId has six. An EMPTY version means "could
        // not read one" and never version zero — this device simulates no C6,
        // so there is nothing to read. `idle` rather than `error`: nothing
        // failed and nothing was attempted.
        targets.c6 = { version: '', state: this.fwStates.c6.state };
        this.respond(frame, { targets });
        return;
      }
      case Cmd.FW_BEGIN:
        this.handleFwBegin(frame);
        return;
      case Cmd.FW_CHUNK:
        this.handleFwChunk(frame);
        return;
      case Cmd.FW_END:
        this.handleFwEnd(frame);
        return;
      case Cmd.FW_ABORT:
        if (this.fwSession) {
          const target = this.fwSession.target;
          this.fwStates[target] = { state: 'idle' };
          if (isCamTarget(target)) this.cams[target].updating = false;
          this.fwSession = null;
          this.emitTelemetry({ t: 'fw', target, state: 'idle' });
        }
        this.respond(frame, { ok: true });
        return;
      case Cmd.FW_STATUS: {
        const { target } = decodeJson<{ target: TargetId }>(frame.payload);
        const st = this.fwStates[target];
        this.respond(frame, {
          target,
          state: st.state,
          version: target === 'p4' ? this.p4Fw : isCamTarget(target) ? this.camFirmware(target) : '',
          ...(st.error ? { error: st.error } : {}),
        });
        return;
      }
      case Cmd.MEDIA_LIST:
      case Cmd.MEDIA_INFO:
      case Cmd.MEDIA_THUMB:
      case Cmd.MEDIA_READ:
      case Cmd.MEDIA_DELETE:
      case Cmd.MEDIA_FAVORITE:
      case Cmd.MEDIA_PIVOT:
        void this.handleMedia(frame, cmd);
        return;
      case Cmd.CAMERA_PREVIEW: {
        const { cam } = decodeJson<{ cam?: CamId }>(frame.payload);
        const camId = cam ?? this.config.shoot.viewfinder;
        if (this.busUnreachable(camId)) {
          // `noLink`: the capture request never came back. Counted, never
          // logged — on a V1 body three channels are unwired.
          this.cams[camId].viewfinder.drops.noLink++;
          this.respondError(frame, 'CAM_OFFLINE', `${camId.toUpperCase()} is offline`);
          return;
        }
        {
          const vf = this.cams[camId].viewfinder;
          vf.frames++;
          vf.stamps.push(this.now());
          if (vf.stamps.length > VIEWFINDER_FPS_WINDOW) vf.stamps.shift();
        }
        const phaseMs = this.now() - this.bootedAt;
        const source = this.frameSource;
        void (async () => {
          let bytes: Uint8Array | null = null;
          if (source) {
            // Virtual sensor first (issue #72); a rejection *or a render that
            // never returns* falls back to the synthesized preview, so the
            // wire never goes silent and nothing queues behind this request.
            bytes = await within(
              () => source({ cam: camId, kind: 'preview', width: 320, height: 240, phaseMs }),
              FRAME_SOURCE_TIMEOUT_MS,
            );
          }
          if (bytes === null || bytes.length === 0 || bytes.length > 16_000) {
            bytes = await renderPreviewFrame(Number(camId.slice(-1)) - 1, phaseMs);
          }
          this.respondBytes(frame, bytes);
        })().catch((err) =>
          this.respondError(frame, 'PREVIEW_FAILED', err instanceof Error ? err.message : String(err)),
        );
        return;
      }
      case Cmd.CAMERA_FOCUS: {
        this.handleCameraFocus(frame);
        return;
      }
      case Cmd.CAMERA_CAPTURE: {
        const req = decodeJson<{ action?: string }>(frame.payload);
        if (req.action === 'timing-test') {
          if (this.anyCamDown() || this.scenarios.cam2Timeout) {
            this.respondError(frame, 'CAM_UNREACHABLE', 'All four cameras are required for a timing test');
            return;
          }
          this.after(650, () => {
            this.batteryV = Math.max(3.3, this.batteryV - this.rand(0.002, 0.006)); // flash pulse
            this.respond(frame, this.measureTiming());
          });
          return;
        }
        // KINO Twin §20 sdFull: a 0 MB free card NACKs a capture instead of
        // silently losing it — the core §18 rule (capture → SD first) means
        // this is the one condition allowed to actually refuse a shot.
        if (this.scenarios.sdFull) {
          this.respondError(frame, 'SD_FULL', 'SD card full — 0 MB free');
          return;
        }
        // Maintenance holds the capture lock on the D4-V1: CAMERA_CAPTURE is
        // BUSY until it ends.
        if (this.maintenance) {
          this.respondError(frame, 'BUSY', 'In maintenance: the camera is set aside for an update');
          return;
        }
        // KINO Twin §5: a host-triggered capture runs the same pipeline as
        // the ambient loop (batterySag included), so capture telemetry and
        // the eventual media commit fire whether the shot came from
        // Studio's shutter or the demo's own idle loop. The wire response
        // stays the documented mock `{ ok: true }` either way.
        this.respond(frame, { ok: true });
        this.simulateCapture();
        return;
      }
      case Cmd.CAMERA_PHASE:
        this.handlePhase(frame);
        return;
      case Cmd.LINK_BENCH:
        this.handleLinkBench(frame);
        return;
      case Cmd.SET_LINK_BAUD: {
        if (this.scenarios.legacyFirmware) {
          this.respondError(frame, 'UNSUPPORTED_COMMAND', 'Link baud switching not implemented in this firmware');
          return;
        }
        const { baud } = decodeJson<{ baud: number }>(frame.payload);
        if (![921600, 1500000, 2000000, 3000000, 4000000, 5000000].includes(baud)) {
          this.respondError(frame, 'BAD_BAUD', `Unsupported baud ${baud}`);
          return;
        }
        this.uartBaud = baud;
        this.log('P4', `camera UART baud set to ${baud}`);
        this.respond(frame, { ok: true, baud });
        return;
      }
      case Cmd.CAMERA_ARM: {
        // Arms every camera in the group: the trigger edge is shared, so
        // arming one and not the others is not a state the hardware has.
        const armedUntil = this.now() + ARM_WINDOW_MS;
        for (const id of CAM_IDS) this.cams[id].armedUntil = armedUntil;
        this.log('P4', `cameras armed — ${ARM_WINDOW_MS} ms window`);
        const armed: CameraArmResponse = { ok: true, armWindowMs: ARM_WINDOW_MS };
        this.respond(frame, armed);
        return;
      }
      default:
        // Explicit NACK, never silence — Studio can then say "not supported"
        // instead of waiting for a timeout.
        this.respondError(
          frame,
          'UNSUPPORTED_COMMAND',
          `Command ${Cmd[cmd] ?? '0x' + (cmd as number).toString(16)} not implemented in firmware ${this.p4Fw}`,
        );
    }
  }

  // ---- network / roll (04 §7) ----

  /**
   * 05 §13: a saved password is write-only. The camera needs it to join, and
   * nothing that leaves the camera — list reply, log line, backup — ever
   * contains it. The device reports whether one is stored, never what it is.
   */
  private networkView(n: SavedNetwork) {
    return {
      ssid: n.ssid,
      password: MASKED_PASSWORD,
      hasPassword: n.password.length > 0,
      security: n.security,
      autoJoin: n.autoJoin,
      lastSeen: n.lastSeen,
    };
  }

  private handleNetwork(frame: Frame, cmd: Cmd) {
    switch (cmd) {
      case Cmd.NETWORK_LIST: {
        const req = decodeJson<{ scan?: boolean }>(frame.payload);
        const networks = this.networks.map((n) => this.networkView(n));
        if (req.scan !== true) {
          this.respond(frame, { networks });
          return;
        }
        /* `{ scan: true }` (README D3): one bounded scan, run inline, and the
         * reply says what it found. The radio is the wifiLost scenario's:
         * with it armed the scan comes back empty but complete, which is what
         * a radio that hears nothing reports. */
        const scanMs = this.randInt(900, 1600);
        const heard = this.scenarios.wifiLost
          ? []
          : [
              ...this.networks.map((n, i) => ({
                ssid: n.ssid,
                bssid: `a4:cf:12:${(0x30 + i).toString(16)}:5e:${(0x10 + i).toString(16)}`,
                rssi: this.randInt(-70, -44),
                channel: [1, 6, 11][i % 3],
                security: n.security,
                hidden: false,
              })),
              { ssid: 'neighbour-2g', bssid: 'c8:3a:35:7f:00:1c', rssi: this.randInt(-88, -76), channel: 11, security: 'wpa2', hidden: false },
              { ssid: '', bssid: '3c:84:6a:12:9b:40', rssi: this.randInt(-84, -70), channel: 6, security: 'wpa3', hidden: true },
            ];
        this.after(Math.min(scanMs, 200), () => {
          this.log('P4', `wifi scan: ${heard.length} network(s) in ${scanMs} ms`);
          this.respond(frame, { networks, scanMs, scanComplete: true, available: heard });
        });
        return;
      }
      case Cmd.NETWORK_SET: {
        const req = decodeJson<{
          ssid?: string;
          password?: string;
          security?: SavedNetwork['security'];
          autoJoin?: boolean;
        }>(frame.payload);
        const ssid = typeof req.ssid === 'string' ? req.ssid.trim() : '';
        if (!ssid || ssid.length > 32) {
          this.respondError(frame, 'INVALID_ARGUMENT', 'SSID must be 1-32 characters');
          return;
        }
        const security = req.security ?? 'wpa2';
        const password = typeof req.password === 'string' ? req.password : '';
        const existing = this.networks.find((n) => n.ssid === ssid);
        // Editing a known network without sending a passphrase is the normal
        // case, not a malformed request: NETWORK_LIST only ever handed the host
        // a mask, so it has nothing to send back. The length rule therefore
        // applies to a passphrase actually being set — checking it first made
        // the keep-what-is-stored path below unreachable.
        const keepsStored = existing !== undefined && password.length === 0 && existing.password.length > 0;
        if (security !== 'open' && !keepsStored && password.length < 8) {
          this.respondError(frame, 'INVALID_ARGUMENT', 'WPA passphrase must be at least 8 characters');
          return;
        }
        if (existing) {
          if (password.length > 0) existing.password = password;
          existing.security = security;
          existing.autoJoin = req.autoJoin ?? existing.autoJoin;
        } else {
          this.networks.push({
            ssid,
            password,
            security,
            autoJoin: req.autoJoin ?? true,
            lastSeen: null,
          });
        }
        // Deliberately no password in the log line.
        this.log('P4', `wifi network saved: ${ssid}`);
        this.respond(frame, { ok: true, networks: this.networks.map((n) => this.networkView(n)) });
        return;
      }
      case Cmd.NETWORK_DELETE: {
        const { ssid } = decodeJson<{ ssid: string }>(frame.payload);
        const before = this.networks.length;
        this.networks = this.networks.filter((n) => n.ssid !== ssid);
        if (this.networks.length === before) {
          this.respondError(frame, 'INVALID_ARGUMENT', `No saved network ${ssid}`);
          return;
        }
        this.log('P4', `wifi network removed: ${ssid}`);
        this.respond(frame, { ok: true, networks: this.networks.map((n) => this.networkView(n)) });
        return;
      }
      case Cmd.NETWORK_STATUS: {
        const req = decodeJson<{ probe?: boolean }>(frame.payload);
        // KINO Twin §20: wifiLost overrides any saved auto-join network.
        const active = this.scenarios.wifiLost ? null : this.networks.find((n) => n.autoJoin) ?? null;
        const status: Record<string, unknown> = active
          ? {
              state: 'connected',
              ssid: active.ssid,
              ip: '192.168.1.74',
              rssi: this.randInt(-68, -42),
              since: this.bootedAt,
              internet: true,
            }
          : { state: 'disconnected', ssid: null, ip: null, rssi: null, since: null, internet: false };
        if (req.probe !== true) {
          this.respond(frame, status);
          return;
        }
        /* `{ probe: true }` (README D3): a timed DNS lookup of the API host
         * and one unauthenticated GET /api/healthz through the Roll client,
         * reported step by step so a failure names the step. The base is the
         * stored override, else the credential's server, else production. */
        const base = this.config.network?.apiBase ?? this.rollCredentials?.serverUrl ?? 'https://kino.acronym.sk';
        const host = base.replace(/^https?:\/\//, '').replace(/:\d+$/, '');
        const probe: Record<string, unknown> = { base, host };
        if (!active) {
          probe.detail = 'no address: the radio is not associated';
          this.respond(frame, { ...status, probe });
          return;
        }
        const dnsMs = this.randInt(18, 60);
        probe.dnsMs = dnsMs;
        if (this.scenarios.rollServerUnreachable) {
          probe.dnsOk = false;
          probe.dnsRc = 202;
          probe.detail = 'DNS lookup failed';
          this.respond(frame, { ...status, probe });
          return;
        }
        const httpMs = this.randInt(120, 420);
        Object.assign(probe, {
          dnsOk: true,
          family: 'inet',
          httpMs,
          httpStatus: 200,
          totalMs: dnsMs + httpMs,
          tls: base.startsWith('https://'),
          body: '{"ok":true}',
        });
        this.after(Math.min(dnsMs + httpMs, 200), () => this.respond(frame, { ...status, probe }));
        return;
      }
      default:
        this.respondError(frame, 'UNSUPPORTED_COMMAND', 'Unhandled network command');
    }
  }

  private rollView() {
    // KINO Twin §18 camera-side network state, orthogonal to whether a roll
    // is currently joined. `serverState` is the firmware's four-way answer:
    // `offline` when the radio has no address (nothing could be asked),
    // `unknown` when nothing has been asked since boot, and otherwise what
    // the last HTTP exchange found. `serverReachable` is the same fact as a
    // boolean, false the moment the server stopped answering (0.4.43).
    const online = !this.scenarios.wifiLost && this.networks.some((n) => n.autoJoin);
    const asked = this.roll !== null || this.uploads.uploaded > 0 || this.uploads.failed > 0;
    const serverState: 'offline' | 'reachable' | 'unreachable' | 'unknown' = !online
      ? 'offline'
      : this.scenarios.rollServerUnreachable
        ? 'unreachable'
        : asked
          ? 'reachable'
          : 'unknown';
    const network = {
      serverReachable: online && !this.scenarios.rollServerUnreachable,
      serverState,
      tokenStatus: this.scenarios.rollTokenExpired ? ('token-expired' as const) : ('ok' as const),
    };
    if (!this.roll) return { active: false, roll: null, queue: this.uploadQueueReport(), ...network };
    return {
      active: true,
      roll: {
        rollId: this.roll.rollId,
        slug: this.roll.slug,
        guestUrl: this.roll.guestUrl,
        name: this.roll.name,
        role: this.roll.role,
        joinedAt: this.roll.joinedAt,
      },
      queue: this.uploadQueueReport(),
      ...network,
    };
  }

  private handleRoll(frame: Frame, cmd: Cmd) {
    switch (cmd) {
      case Cmd.ROLL_STATUS:
        this.respond(frame, this.rollView());
        return;
      case Cmd.ROLL_CREATE: {
        if (this.roll) {
          this.respondError(frame, 'INVALID_STATE', `Already on roll ${this.roll.slug}`);
          return;
        }
        const req = decodeJson<{ name?: string }>(frame.payload);
        this.rollCounter++;
        const word = ROLL_WORDS[(this.rollCounter - 1) % ROLL_WORDS.length];
        const slug = `${word}-${String(this.rollCounter).padStart(3, '0')}`;
        this.roll = {
          rollId: `roll_${String(this.rollCounter).padStart(4, '0')}`,
          slug,
          guestUrl: `https://kino.roll/${slug}`,
          name: (req.name ?? 'Untitled roll').slice(0, 60),
          role: 'host',
          joinedAt: this.now(),
        };
        this.log('P4', `roll created: ${slug}`);
        // Firmware answers the full RollView (kdp_net.c `roll_view()`); Studio's
        // `startRoll` (apps/studio/src/roll/rollOps.ts) still reads the five
        // roll fields flat off the reply (`RollCreateResponse`). Both, so a
        // host written against either shape parses this — the flat five are
        // the same values `roll` carries.
        this.respond(frame, {
          rollId: this.roll.rollId,
          slug: this.roll.slug,
          guestUrl: this.roll.guestUrl,
          name: this.roll.name,
          role: this.roll.role,
          ...this.rollView(),
        });
        return;
      }
      case Cmd.ROLL_JOIN: {
        const req = decodeJson<{
          slug?: string;
          code?: string;
          rollId?: string;
          guestUrl?: string;
          name?: string;
          role?: 'host' | 'guest';
          uploadScope?: 'upload';
        }>(frame.payload);
        const slug = (req.slug ?? req.code ?? '').trim().toLowerCase();
        if (!/^[a-z0-9][a-z0-9-]{2,47}$/.test(slug)) {
          this.respondError(frame, 'INVALID_ARGUMENT', 'Roll code must be a slug like amber-001');
          return;
        }
        if (this.roll) {
          this.respondError(frame, 'INVALID_STATE', `Already on roll ${this.roll.slug}`);
          return;
        }
        this.rollCounter++;
        this.roll = {
          rollId: req.rollId ?? `roll_${slug}`,
          slug,
          guestUrl: req.guestUrl ?? `https://kino.roll/${slug}`,
          name: req.name ?? slug,
          role: req.role ?? 'guest',
          joinedAt: this.now(),
        };
        this.log('P4', `joined roll: ${slug}`);
        this.respond(frame, this.rollView());
        return;
      }
      case Cmd.ROLL_LEAVE: {
        if (!this.roll) {
          this.respondError(frame, 'INVALID_STATE', 'Not on a roll');
          return;
        }
        this.log('P4', `left roll: ${this.roll.slug}`);
        this.roll = null;
        this.respond(frame, { ok: true, ...this.rollView() });
        return;
      }
      default:
        this.respondError(frame, 'UNSUPPORTED_COMMAND', 'Unhandled roll command');
    }
  }

  private uploadQueueReport() {
    const q = this.uploads;
    // The nine fields `queue_object()` emits (kdp_net.c). `pending` is the
    // active window and this device's card holds nothing beyond it, so
    // `cardPending` is 0 with the scan complete; `halted` is the credential,
    // not the jobs — an expired token stops the queue without failing any of
    // them; `lastError` is the last thing the server said, or null.
    return {
      pending: q.pending,
      uploading: q.uploading,
      failed: q.failed,
      uploaded: q.uploaded,
      cardPending: 0,
      scanComplete: true,
      draining: this.uploadTimer !== null,
      halted: this.scenarios.rollTokenExpired,
      lastError: this.scenarios.rollTokenExpired
        ? 'HTTP 401: device token expired'
        : this.scenarios.rollServerUnreachable
          ? 'connect: no route to host'
          : q.failed > 0
            ? 'HTTP 503: upload refused'
            : null,
    };
  }

  // ---- async jobs (04 §15) ----

  /**
   * SYNC_BENCH — two shapes, one per kind of profile.
   *
   * On every profile that pins a real build (`simulatedFuture: false`) this is
   * what `handle_sync_bench` does since 0.4.31: one blocking RESPONSE of
   * `SyncBenchResponse` — per-camera **edge counts**, no skew figures, no job.
   * `pulses` 1..200 (default 100) and `gapMs` 20..1000 (default 100) are
   * INVALID_ARGUMENT outside their ranges; a capture in flight is BUSY; a
   * camera that is not on the bus is simply `watched: false`, because the
   * bench counts edges on whatever channels have a sync block and there is
   * no all-four-cameras rule. The run is answered promptly rather than after
   * the real `pulses × gapMs` (up to ~200 s), scaled down so a suite is not
   * held for a wall-clock minute; the figures are what a clean run reports.
   *
   * Only `d4-sim-full` keeps the older async-job form (per-trigger phase
   * samples through JOB_PROGRESS / JOB_COMPLETE), which Studio's skew bench
   * was written against and which no firmware ever spoke. It stays labelled
   * SIMULATED FUTURE with the rest of that profile.
   */
  private handleSyncBench(frame: Frame) {
    if (FIRMWARE_PROFILES[this.firmwareProfileId].simulatedFuture) {
      this.handleSyncBenchJob(frame);
      return;
    }
    const req = decodeJson<SyncBenchRequest & { triggers?: number }>(frame.payload);
    // `triggers` is the async design's field; firmware never read it, and a
    // request carrying only that runs the defaults.
    const pulses = typeof req.pulses === 'number' ? Math.trunc(req.pulses) : 100;
    const gapMs = typeof req.gapMs === 'number' ? Math.trunc(req.gapMs) : 100;
    const poll = typeof req.poll === 'boolean' ? req.poll : true;
    if (pulses < 1 || pulses > SYNC_BENCH_MAX_PULSES) {
      this.respondError(frame, 'INVALID_ARGUMENT', 'pulses must be 1..200; a longer run is several calls');
      return;
    }
    if (gapMs < SYNC_BENCH_MIN_GAP_MS || gapMs > SYNC_BENCH_MAX_GAP_MS) {
      this.respondError(frame, 'INVALID_ARGUMENT', 'gapMs must be 20..1000, at least twice the node dead time');
      return;
    }
    if (this.captureBusy()) {
      this.respondError(frame, 'BUSY', 'A capture is running');
      return;
    }
    // Deterministic per run so a seeded Twin replays the same bench.
    const rnd = seeded(0x5e1f ^ pulses ^ (gapMs << 8) ^ this.bootCount);
    const cameras: SyncBenchCameraEdges[] = CAM_IDS.map((cam) => {
      // A node with no sync block at the start of the run is not watched:
      // off the bus, or a build too old to timestamp the edge.
      if (this.busUnreachable(cam) || this.cams[cam].rebootUntil > this.now()) return { cam, watched: false };
      const seqBefore = Math.floor(rnd() * 4000);
      // A noisy link (crc-noise) is the one fault that shows up as bounce on
      // the sync input: extra raw edges the 10 ms dead time rejects.
      const bounce = this.cams[cam].fault === 'crc-noise' ? Math.floor(rnd() * 3) + 1 : 0;
      const accepted = pulses;
      const raw = pulses + bounce;
      const edges: SyncBenchCameraEdges = {
        cam,
        watched: true,
        inputReady: true,
        deadtimeUs: SYNC_NODE_DEADTIME_US,
        seqBefore,
        seqAfter: seqBefore + accepted,
        acceptedEdges: accepted,
        rawEdges: raw,
        rejectedEdges: raw - accepted,
        expected: pulses,
        shortBy: pulses - accepted,
        extraRaw: raw - pulses,
      };
      if (poll) {
        edges.polledMissed = 0;
        edges.polledExtra = 0;
        edges.firstBadPulse = null;
        edges.edgeMonotonic = true;
      }
      edges.clean = accepted === pulses;
      return edges;
    });
    const result: SyncBenchResponse = {
      ok: true,
      pulses,
      gapMs,
      polled: poll,
      refusedByCapture: 0,
      pulseWidthUs: SYNC_PULSE_WIDTH_US,
      cameras,
    };
    // The real run blocks for pulses × gapMs; this one is scaled to a
    // hundredth of that, capped, so the reply is late enough to be visibly
    // a run and early enough for a suite.
    this.after(Math.min(1500, Math.round((pulses * gapMs) / 100)), () => {
      const watched = cameras.filter((c) => c.watched).length;
      this.log('P4', `sync bench: ${pulses} pulses at ${gapMs} ms, ${watched} camera(s) watched`);
      this.respond(frame, result);
    });
  }

  /** The `d4-sim-full` job form of SYNC_BENCH — see handleSyncBench. */
  private handleSyncBenchJob(frame: Frame) {
    const req = decodeJson<{ triggers?: number }>(frame.payload);
    const triggers = Math.min(Math.max(1, Math.floor(req.triggers ?? 20)), 200);
    if (this.anyCamDown() || this.scenarios.cam2Timeout) {
      this.respondError(frame, 'CAMERA_OFFLINE', 'All four cameras are required for a sync bench');
      return;
    }
    const jobId = `job_${++this.jobCounter}`;
    this.jobs.set(jobId, { id: jobId, cmd: Cmd.SYNC_BENCH, step: 0, steps: triggers });
    this.respond(frame, { jobId, accepted: true });
    this.log('P4', `sync bench started — ${triggers} triggers`);

    const samples: { trigger: number; cams: { cam: CamId; gpioUs: number; vsyncPhaseUs: number; exposureUs: number }[] }[] = [];
    // Seeded from the job number so a rerun in the same session differs, but a
    // single run is reproducible from its first sample onward.
    const rnd = seeded(0x5e1f ^ this.jobCounter);
    const batch = Math.max(1, Math.round(triggers / 10));
    let t = 120;

    for (let i = 0; i < triggers; i++) {
      const index = i;
      this.after(t, () => {
        const job = this.jobs.get(jobId);
        if (!job) return; // cancelled by a reboot or a dropped link
        const jitter = this.phaseAligned ? 90 : 400;
        const cams = CAM_IDS.map((cam, c) => {
          const phase = Math.max(0, this.camPhaseUs[cam] + (rnd() * 2 - 1) * jitter);
          return {
            cam,
            gpioUs: Math.round(30 + c * 8 + rnd() * 60),
            vsyncPhaseUs: Math.round(phase),
            exposureUs: Math.round(phase - this.camPhaseUs.cam2 + rnd() * 900),
          };
        });
        samples.push({ trigger: index, cams });
        job.step = index + 1;
        if ((index + 1) % batch === 0 || index + 1 === triggers) {
          this.sendEvent(Evt.JOB_PROGRESS, {
            jobId,
            progress: (index + 1) / triggers,
            step: 'trigger',
            message: `${index + 1}/${triggers} triggers`,
          });
        }
      });
      t += 18;
    }

    this.after(t + 60, () => {
      if (!this.jobs.delete(jobId)) return;
      const spread = (values: number[]) => Math.round(Math.max(...values) - Math.min(...values));
      const perTrigger = samples.map((s) => ({
        trigger: s.trigger,
        gpioSpreadUs: spread(s.cams.map((c) => c.gpioUs)),
        vsyncSpreadUs: spread(s.cams.map((c) => c.vsyncPhaseUs)),
        exposureSpreadUs: spread(s.cams.map((c) => c.exposureUs)),
      }));
      this.log('P4', `sync bench done — ${samples.length} samples`);
      this.sendEvent(Evt.JOB_COMPLETE, {
        jobId,
        result: {
          triggers: samples.length,
          frameIntervalUs: this.frameIntervalUs,
          aligned: this.phaseAligned,
          samples,
          perTrigger,
        },
      });
    });
  }

  // ---- media (P4 file server) ----

  private async handleMedia(frame: Frame, cmd: Cmd) {
    if (this.scenarios.sdMissing) {
      this.sdErrors++;
      this.respondError(frame, 'SD_MISSING', 'No SD card mounted');
      return;
    }
    try {
      switch (cmd) {
        case Cmd.MEDIA_LIST: {
          const req = decodeJson<{ cursor?: number; limit?: number }>(frame.payload);
          const all = this.media.list();
          const cursor = Math.max(0, req.cursor ?? 0);
          const limit = Math.min(Math.max(1, req.limit ?? 100), 100);
          const items = all.slice(cursor, cursor + limit);
          const next = cursor + items.length;
          this.respond(frame, {
            total: all.length,
            items,
            nextCursor: next < all.length ? next : null,
            hasMore: next < all.length,
          });
          this.emitTelemetry({ t: 'sd', activity: 'read' });
          return;
        }
        case Cmd.MEDIA_INFO: {
          const { id } = decodeJson<{ id: string }>(frame.payload);
          const info = await this.media.info(id);
          if (!info) this.respondError(frame, 'NOT_FOUND', `No capture ${id}`);
          else {
            this.respond(frame, info);
            this.emitTelemetry({ t: 'sd', activity: 'read' });
          }
          return;
        }
        case Cmd.MEDIA_THUMB: {
          /* Paged exactly like MEDIA_READ. A thumbnail is small but not
           * bounded: a noisy 320x240 frame can encode past MAX_PAYLOAD, and a
           * reply that silently did not fit would reach the client as a
           * truncated JPEG rather than as an error. Omitting offset and
           * length still asks for the first page, so a caller that knows its
           * thumbnails are small needs no extra round trip. */
          const req = decodeJson<{ id: string; offset?: number; length?: number }>(frame.payload);
          const bytes = await this.media.thumb(req.id);
          if (!bytes) this.respondError(frame, 'NOT_FOUND', `No capture ${req.id}`);
          else {
            const offset = Math.max(0, req.offset ?? 0);
            const length = Math.min(Math.max(1, req.length ?? 8192), 8192);
            this.respondBytes(frame, bytes.subarray(offset, Math.min(offset + length, bytes.length)));
            this.emitTelemetry({ t: 'sd', activity: 'read' });
          }
          return;
        }
        case Cmd.MEDIA_READ: {
          const req = decodeJson<{ id: string; file?: string; offset?: number; length?: number }>(frame.payload);
          /* `file` is an allow-list on the device (MediaReadRequest), and the
           * two refusals are different answers: a name that can never exist is
           * BAD_REQUEST, a name that could but does not is NOT_FOUND. Omitting
           * it asks for C1.JPG. */
          const result = await this.media.fileBytes(req.id, req.file);
          if (!result.ok) {
            this.respondError(frame, result.code, result.message);
            return;
          }
          const bytes = result.bytes;
          const offset = Math.max(0, (req.offset ?? 0) | 0);
          const length = Math.min(Math.max(1, (req.length ?? 8192) | 0), 8192);
          this.respondBytes(frame, bytes.subarray(offset, Math.min(offset + length, bytes.length)));
          this.emitTelemetry({ t: 'sd', activity: 'read' });
          return;
        }
        case Cmd.MEDIA_DELETE: {
          const { id } = decodeJson<{ id: string }>(frame.payload);
          if (!this.media.delete(id)) this.respondError(frame, 'NOT_FOUND', `No capture ${id}`);
          else {
            this.log('SD', `${id} deleted`);
            this.respond(frame, { ok: true });
            this.emitTelemetry({ t: 'sd', activity: 'write' });
          }
          return;
        }
        case Cmd.MEDIA_FAVORITE: {
          const { id, favorite } = decodeJson<{ id: string; favorite: boolean }>(frame.payload);
          if (!this.media.setFavorite(id, favorite)) this.respondError(frame, 'NOT_FOUND', `No capture ${id}`);
          else {
            this.respond(frame, { ok: true });
            this.emitTelemetry({ t: 'sd', activity: 'write' });
          }
          return;
        }
        case Cmd.MEDIA_PIVOT: {
          // Firmware 0.4.73: the pin goes into META.JSON as a top-level
          // block, fractions of the aiming lens's frame. Null removes it.
          const req = decodeJson<{ id?: unknown; pivot?: unknown }>(frame.payload);
          const id = typeof req.id === 'string' ? req.id : '';
          const pivot = req.pivot === null ? null : parsePivot(req.pivot);
          if (!id || pivot === undefined) {
            this.respondError(frame, 'BAD_REQUEST', 'MEDIA_PIVOT needs an id and a pivot {x, y} in 0..1, or null');
            return;
          }
          if (!this.media.setPivot(id, pivot)) this.respondError(frame, 'NOT_FOUND', `No META.JSON for ${id}`);
          else {
            this.log('SD', pivot ? `${id} pinned at ${pivot.x.toFixed(2)},${pivot.y.toFixed(2)}` : `${id} pin removed`);
            this.respond(frame, { id, pivot: this.media.pivot(id) } satisfies MediaPivotResponse);
            this.emitTelemetry({ t: 'sd', activity: 'write' });
          }
          return;
        }
        default:
          this.respondError(frame, 'UNKNOWN_CMD', 'Unhandled media command');
      }
    } catch (err) {
      this.respondError(frame, 'MEDIA_ERROR', err instanceof Error ? err.message : String(err));
    }
  }

  // ---- timing: GPIO edge vs sensor frame phase ----

  private measureTiming() {
    // GPIO distribution: wire + ISR entry. Small and mostly irrelevant.
    const gpio = CAM_IDS.map((_id, i) => Math.round(this.rand(30, 90) + i * this.rand(3, 12)));
    const gpioMin = Math.min(...gpio);

    // VSYNC phase: how long each sensor waits for its next frame start.
    // This is what decides which frame the sensor actually hands over.
    const jitter = this.phaseAligned ? 90 : 400;
    const phases = CAM_IDS.map((id) =>
      Math.max(0, this.effectivePhaseUs(id) + this.rand(-jitter, jitter)),
    );
    const phaseRef = phases[1]; // CAM2 reference

    const cams = CAM_IDS.map((camId, i) => {
      const vsyncPhaseUs = Math.round(phases[i]);
      // Effective exposure = trigger arrival + wait for frame start +
      // rolling-shutter row offset for the subject band.
      const rolling = this.rand(0, 900);
      return {
        cam: camId,
        gpioUs: Math.round(gpio[i] - gpioMin),
        vsyncPhaseUs,
        exposureUs: Math.round(phases[i] - phaseRef + rolling),
        // KINO Twin §20 no-vsync: this camera can't be trusted for phase.
        vsyncMeasured: !this.scenarios.legacyFirmware && this.cams[camId].fault !== 'no-vsync',
      };
    });

    const spread = (values: number[]) => Math.round(Math.max(...values) - Math.min(...values));
    const result = {
      cams,
      gpioSpreadUs: spread(cams.map((c) => c.gpioUs)),
      vsyncSpreadUs: spread(cams.map((c) => c.vsyncPhaseUs)),
      exposureSpreadUs: spread(cams.map((c) => c.exposureUs)),
      vsyncMeasured: !this.scenarios.legacyFirmware,
      frameIntervalUs: this.frameIntervalUs,
    };
    this.log(
      'P4',
      `timing: gpio ${result.gpioSpreadUs} us · vsync ${(result.vsyncSpreadUs / 1000).toFixed(2)} ms`,
    );
    return result;
  }

  private phaseSnapshot(aligned: boolean) {
    const cams = CAM_IDS.map((cam) => ({ cam, phaseUs: Math.round(this.effectivePhaseUs(cam)) }));
    const values = cams.map((c) => c.phaseUs);
    return {
      cams,
      spreadUs: Math.round(Math.max(...values) - Math.min(...values)),
      frameIntervalUs: this.frameIntervalUs,
      reference: 'cam2' as CamId,
      aligned,
    };
  }

  private handlePhase(frame: Frame) {
    if (this.scenarios.legacyFirmware) {
      this.respondError(frame, 'UNSUPPORTED_COMMAND', 'Phase calibration not implemented in this firmware');
      return;
    }
    const req = decodeJson<{ action: 'measure' | 'rephase' | 'reset' }>(frame.payload);
    if (req.action === 'measure') {
      this.after(400, () => this.respond(frame, this.phaseSnapshot(this.phaseAligned)));
      return;
    }
    if (req.action === 'reset') {
      this.camPhaseUs = { cam1: 7_420, cam2: 0, cam3: 21_880, cam4: 2_910 };
      this.phaseAligned = false;
      this.log('P4', 'sensor phase reset — sensors free-running');
      this.respond(frame, this.phaseSnapshot(false));
      return;
    }
    // Re-phase: restart each sensor with a compensating delay. Convergence
    // is partial per iteration, exactly like the real bench procedure.
    this.respond(frame, { started: true });
    let t = 500;
    for (const cam of CAM_IDS) {
      this.after(t, () => {
        this.log(('C' + cam.slice(-1)) as LogSource, 'sensor restart with phase offset');
        this.sendEvent(Evt.PHASE, { step: 'rephase', cam });
      });
      t += this.randInt(300, 500);
    }
    this.after(t + 300, () => {
      for (const cam of CAM_IDS) {
        if (cam === 'cam2') continue;
        // Each pass removes most of the remaining error but never all of it.
        this.camPhaseUs[cam] = this.camPhaseUs[cam] * this.rand(0.06, 0.16) + this.rand(-120, 120);
      }
      const snapshot = this.phaseSnapshot(false);
      this.phaseAligned = snapshot.spreadUs < 1200;
      const final = this.phaseSnapshot(this.phaseAligned);
      this.log('P4', `sensor phase spread now ${(final.spreadUs / 1000).toFixed(2)} ms`);
      this.sendEvent(Evt.PHASE, { step: 'result', ...final });
    });
  }

  // ---- UART link benchmark ----

  private handleLinkBench(frame: Frame) {
    if (this.scenarios.legacyFirmware) {
      this.respondError(frame, 'UNSUPPORTED_COMMAND', 'Link benchmark not implemented in this firmware');
      return;
    }
    const req = decodeJson<{ baud?: number; bytes?: number }>(frame.payload);
    const baud = req.baud ?? this.uartBaud;
    const bytes = Math.min(req.bytes ?? 262_144, 1_048_576);

    // Error behavior rises with baud: clean to 1.5M, marginal at 2M on the
    // longest harness, unusable at 3M until wiring is improved.
    const errorRate =
      baud <= 921_600 ? 0 : baud <= 1_500_000 ? 0 : baud <= 2_000_000 ? 0.0000012 : 0.000045;

    this.after(900, () => {
      const channels = CAM_IDS.map((cam, i) => {
        // CAM4 sits at the end of the longest run in the V1 harness.
        const penalty = i === 3 ? 2.2 : i === 0 ? 1.3 : 1;
        const crcErrors = Math.round(bytes * errorRate * penalty * this.rand(0.6, 1.4));
        const framingErrors = crcErrors > 0 ? Math.round(crcErrors * this.rand(0.1, 0.5)) : 0;
        // Payload throughput after 8N1 framing and protocol overhead.
        let kbytesPerSec = Math.round(((baud / 10) * this.rand(0.86, 0.93)) / 1024);
        // KINO Twin §20 slow-uart: this channel degrades, dragging the
        // overall bench duration up since it becomes the slowest channel.
        if (this.cams[cam].fault === 'slow-uart') kbytesPerSec = Math.round(kbytesPerSec / 8);
        return { cam, bytes, kbytesPerSec, crcErrors, framingErrors };
      });
      const clean = channels.every((c) => c.crcErrors === 0 && c.framingErrors === 0);
      // Concurrent transfer: wall clock is the slowest channel, not the sum.
      const slowest = Math.min(...channels.map((c) => c.kbytesPerSec));
      const durationMs = Math.round((bytes / 1024 / slowest) * 1000);
      this.log(
        'P4',
        `link bench @ ${baud}: ${clean ? 'clean' : 'errors'} · ${slowest} KB/s per channel`,
      );
      this.respond(frame, { baud, durationMs, channels, clean, concurrent: true });
    });
  }

  // ---- calibration ----

  private handleCalibrate(frame: Frame) {
    const req = decodeJson<{
      action:
        | 'get'
        | 'start'
        | 'apply'
        | 'reset'
        | 'order-blink'
        | 'order-save'
        | 'spacing-save'
        | 'flash-test'
        | 'flash-save';
      offsets?: Record<CamId, CamCalibration>;
      cam?: CamId;
      order?: [CamId, CamId, CamId, CamId];
      spacingMm?: [number, number, number, number];
      spacingSource?: 'nominal' | 'measured';
      flash?: { level: 'low' | 'medium' | 'high'; distance: '0.5-1' | '1-2' | '2-3' };
    }>(frame.payload);
    if (req.action === 'get') {
      this.respond(frame, this.calibration);
      return;
    }
    if (req.action === 'order-blink' && req.cam) {
      // Real hardware strobes that module's status LED; the demo just logs it.
      this.log(('C' + req.cam.slice(-1)) as LogSource, 'identify: status LED strobing');
      this.respond(frame, { ok: true });
      return;
    }
    if (req.action === 'order-save' && req.order) {
      const unique = new Set(req.order);
      if (unique.size !== 4) {
        this.respondError(frame, 'BAD_ORDER', 'Each physical position needs a different camera');
        return;
      }
      this.calibration.order = req.order;
      this.calibration.orderVerifiedAt = this.nowIso();
      this.log('P4', `camera order saved: ${req.order.map((c) => c.slice(-1)).join('-')}`);
      this.respond(frame, { ok: true });
      return;
    }
    if (req.action === 'spacing-save' && req.spacingMm) {
      this.calibration.spacingMm = req.spacingMm;
      this.calibration.spacingSource = req.spacingSource ?? 'measured';
      this.log('P4', 'lens spacing saved');
      this.respond(frame, { ok: true });
      return;
    }
    if (req.action === 'flash-test') {
      if (this.anyCamDown() || this.scenarios.cam2Timeout) {
        this.respondError(frame, 'CAM_UNREACHABLE', 'All four cameras are required for a flash test');
        return;
      }
      // KINO Twin §20 flashOverload: the driver reports a fault and a
      // thermal flag instead of a clip-percentage result.
      if (this.scenarios.flashOverload) {
        this.log('PWR', 'flash driver fault — thermal cutout');
        this.after(300, () =>
          this.respond(frame, { results: [], suggested: this.calibration.flash.level, fault: true, thermal: 'hot' }),
        );
        return;
      }
      this.log('P4', 'flash test capture — full pulse');
      this.after(900, () => {
        const level = req.flash?.level ?? this.calibration.flash.level;
        const base = level === 'low' ? 1.4 : level === 'medium' ? 3.1 : 6.2;
        const clip = () => Math.round((base + this.rand(-0.8, 1.2)) * 10) / 10;
        const results = CAM_IDS.map((cam) => ({ cam, clippedPct: Math.max(0.2, clip()) }));
        const avg = results.reduce((a, r) => a + r.clippedPct, 0) / 4;
        const suggested = avg > 5 ? 'low' : avg > 2.5 ? 'medium' : 'high';
        this.respond(frame, { results, suggested });
      });
      return;
    }
    if (req.action === 'flash-save' && req.flash) {
      this.calibration.flash = { ...req.flash, calibratedAt: this.nowIso() };
      this.log('P4', `flash calibration saved: ${req.flash.level.toUpperCase()}`);
      this.respond(frame, { ok: true });
      return;
    }
    if (req.action === 'apply' && req.offsets) {
      this.calibration.cams = req.offsets;
      this.calibration.capturedAt = this.nowIso();
      this.calibration.saved = true;
      this.log('P4', 'calibration written to NVS');
      this.respond(frame, { ok: true });
      return;
    }
    if (req.action === 'reset') {
      this.calibration = neutralCalibration();
      this.log('P4', 'calibration reset to neutral');
      this.respond(frame, { ok: true });
      return;
    }
    // start
    for (const id of CAM_IDS) {
      if (this.busUnreachable(id)) {
        this.respondError(frame, 'CAM_UNREACHABLE', `${id.toUpperCase()} is offline — all four cameras are required`);
        return;
      }
      if (this.cams[id].fault === 'sensor-missing') {
        this.respondError(frame, 'SENSOR_MISSING', `${id.toUpperCase()} sensor not detected — all four cameras are required`);
        return;
      }
    }
    if (this.scenarios.cam2Timeout) {
      this.respondError(frame, 'CAM_UNREACHABLE', 'CAM2 is not answering — all four cameras are required');
      return;
    }
    this.respond(frame, { started: true });
    let t = 400;
    for (const id of CAM_IDS) {
      this.after(t, () => {
        this.log(('C' + id.slice(-1)) as LogSource, 'calibration frame captured');
        this.sendEvent(Evt.CALIBRATION, { step: 'capture', cam: id });
      });
      t += this.randInt(500, 800);
    }
    this.after(t + 200, () => this.sendEvent(Evt.CALIBRATION, { step: 'analyze', message: 'comparing against CAM2' }));
    this.after(t + 1600, () => {
      const jitter = (scale: number) => Math.round(this.rand(-scale, scale) * 1000) / 1000;
      const offsets: Record<CamId, CamCalibration> = {
        cam1: { ev: jitter(0.25), r: 1 + jitter(0.04), g: 1 + jitter(0.02), b: 1 + jitter(0.05), x: this.randInt(-6, 6), y: this.randInt(-4, 4), rot: jitter(0.4) },
        cam2: { ...NEUTRAL_CAL },
        cam3: { ev: jitter(0.25), r: 1 + jitter(0.04), g: 1 + jitter(0.02), b: 1 + jitter(0.05), x: this.randInt(-6, 6), y: this.randInt(-4, 4), rot: jitter(0.4) },
        cam4: { ev: jitter(0.3), r: 1 + jitter(0.05), g: 1 + jitter(0.02), b: 1 + jitter(0.06), x: this.randInt(-8, 8), y: this.randInt(-5, 5), rot: jitter(0.5) },
      };
      this.log('P4', 'calibration analysis complete');
      this.sendEvent(Evt.CALIBRATION, { step: 'result', offsets });
    });
  }

  getCalibration() {
    return this.calibration;
  }

  // ---- self test ----

  /**
   * SELF_TEST: the six checks `selftest_task` runs, by name and in order
   * (firmware/p4/main/kdp_server.c) — "P4 heap", "PSRAM", "SD card",
   * "SD write", "CAM1 link", "CAM1 sensor" — each announced `running` and
   * then reported with the firmware's own detail strings, the last carrying
   * `done: true` and the results array. Only what this hardware implements:
   * no gauge row on a body with no gauge, no flash row on a body with no
   * emitter, no speaker row because nothing measures one. The count grows
   * with the milestones, never with the demo.
   */
  private handleSelfTest(frame: Frame) {
    if (this.selfTestRunning) {
      this.respondError(frame, 'BUSY', 'Self test already running');
      return;
    }
    this.selfTestRunning = true;
    this.respond(frame, { started: true });
    const cam1 = this.cameraInfo('cam1');
    const checks: { name: string; run: () => SelfTestCheck }[] = [
      {
        name: 'P4 heap',
        run: () => {
          const kb = this.randInt(148, 176);
          return { name: 'P4 heap', status: kb > 32 ? 'pass' : 'fail', detail: `${kb} KB free` };
        },
      },
      { name: 'PSRAM', run: () => ({ name: 'PSRAM', status: 'pass', detail: '32 MB' }) },
      {
        name: 'SD card',
        run: () =>
          this.scenarios.sdMissing
            ? { name: 'SD card', status: 'fail', detail: 'no card' }
            : { name: 'SD card', status: 'pass', detail: `${this.scenarios.sdFull ? 0 : this.sdFreeMB} MB free` },
      },
      {
        name: 'SD write',
        run: () => {
          if (this.scenarios.sdMissing) return { name: 'SD write', status: 'skip', detail: 'no card' };
          if (this.captureBusy()) return { name: 'SD write', status: 'skip', detail: 'capture busy' };
          if (this.scenarios.sdFull) return { name: 'SD write', status: 'fail', detail: 'WRITE_FAILED' };
          this.storageWriteTest = 'pass';
          return { name: 'SD write', status: 'pass', detail: '64 KB verified' };
        },
      },
      {
        name: 'CAM1 link',
        run: () =>
          cam1.online
            ? { name: 'CAM1 link', status: 'pass', detail: `answered in ${Math.max(1, Math.round(cam1.latencyMs))} ms` }
            : { name: 'CAM1 link', status: 'fail', detail: 'no answer at 921600 baud' },
      },
      {
        name: 'CAM1 sensor',
        run: () =>
          !cam1.online
            ? { name: 'CAM1 sensor', status: 'skip', detail: 'link down' }
            : cam1.sensorDetected
              ? { name: 'CAM1 sensor', status: 'pass', detail: `${cam1.sensor} (${cam1.sensor === 'OV5640' ? '0x5640' : '0x3660'})` }
              : { name: 'CAM1 sensor', status: 'fail', detail: 'node answers, no sensor' },
      },
    ];
    const results: SelfTestCheck[] = [];
    let t = 250;
    checks.forEach((check, i) => {
      this.after(t, () => this.sendEvent(Evt.SELF_TEST, { index: i, total: checks.length, name: check.name, status: 'running' }));
      this.after(t + 220, () => {
        const result = check.run();
        results.push(result);
        const last = i === checks.length - 1;
        this.sendEvent(Evt.SELF_TEST, {
          index: i,
          total: checks.length,
          name: result.name,
          status: result.status,
          detail: result.detail,
          ...(last ? { done: true, results } : {}),
        });
        if (last) {
          const passed = results.filter((r) => r.status === 'pass').length;
          this.log('P4', `self-test done — ${passed}/${checks.length} pass`);
          this.selfTestRunning = false;
        }
      });
      t += this.randInt(280, 420);
    });
  }

  // ---- firmware ----

  // ---- sounds ----

  private handleSound(frame: Frame, cmd: Cmd) {
    if (this.scenarios.legacyFirmware) {
      this.respondError(frame, 'UNSUPPORTED_COMMAND', 'Custom sounds not implemented in this firmware');
      return;
    }
    switch (cmd) {
      case Cmd.GET_SOUNDS:
        this.respond(frame, {
          custom: [...this.customSounds.values()].map((s) => s.info),
          maxCustom: MAX_CUSTOM_SOUNDS,
          maxSoundKB: MAX_SOUND_KB,
        });
        return;
      case Cmd.SOUND_BEGIN: {
        const req = decodeJson<{ id: string; name: string; sizeBytes: number; durationMs: number }>(frame.payload);
        if (this.soundSession) {
          this.respondError(frame, 'BUSY', 'A sound upload is already in progress');
          return;
        }
        if ((BUILTIN_SHUTTER_SOUNDS as readonly string[]).includes(req.id)) {
          this.respondError(frame, 'BAD_ID', 'Builtin sound ids cannot be overwritten');
          return;
        }
        /* The id becomes a filename under /sdcard/KINO/SOUNDS, so the pattern
         * is checked before anything else is done with it — firmware validates
         * it (D18) and a mock that did not let a host ship an id the bench
         * refuses. */
        if (typeof req.id !== 'string' || !SOUND_ID_RE.test(req.id)) {
          this.respondError(frame, 'BAD_ID', `Sound id must match ${SOUND_ID_RE.source}`);
          return;
        }
        /* Cap the name, do not trim it. A silently shortened name comes back
         * on the next GET_SOUNDS as a clip the host did not upload, and the
         * host cannot tell that from a name it got wrong itself. */
        const soundName = String(req.name ?? req.id);
        if (soundName.length === 0 || soundName.length > SOUND_NAME_MAX) {
          this.respondError(frame, 'BAD_NAME', `Sound name must be 1 to ${SOUND_NAME_MAX} characters`);
          return;
        }
        if (!req.sizeBytes || req.sizeBytes < 44 || req.sizeBytes > MAX_SOUND_KB * 1024) {
          this.respondError(frame, 'BAD_SIZE', `Sound must be 44 bytes to ${MAX_SOUND_KB} KB`);
          return;
        }
        if (!this.customSounds.has(req.id) && this.customSounds.size >= MAX_CUSTOM_SOUNDS) {
          this.respondError(frame, 'SOUND_SLOTS_FULL', `All ${MAX_CUSTOM_SOUNDS} sound slots are used. Delete one first.`);
          return;
        }
        this.soundSession = {
          id: ++this.soundSessionCounter,
          info: {
            id: req.id,
            name: soundName,
            sizeBytes: req.sizeBytes,
            durationMs: Math.max(0, Math.round(req.durationMs ?? 0)),
          },
          data: new Uint8Array(req.sizeBytes),
          received: 0,
        };
        this.respond(frame, { sessionId: this.soundSession.id, chunkSize: 8192 });
        return;
      }
      case Cmd.SOUND_CHUNK: {
        /* Host→device chunks carry an 8-byte header (kdp-framing.md
         * "Binary payloads"). Checked first, before the session lookup: a
         * frame too short to hold its own header is malformed whatever the
         * session state, and reading it makes getUint32 throw a RangeError
         * inside a setTimeout, where the throw took the whole mock down
         * instead of NACKing one frame. */
        if (frame.payload.length < 8) {
          this.respondError(
            frame,
            'BAD_REQUEST',
            `SOUND_CHUNK needs an 8-byte sessionId/offset header, got ${frame.payload.length}`,
          );
          return;
        }
        const s = this.soundSession;
        if (!s) {
          this.respondError(frame, 'NO_SESSION', 'No sound upload active');
          return;
        }
        const view = new DataView(frame.payload.buffer, frame.payload.byteOffset);
        const sessionId = view.getUint32(0, true);
        const offset = view.getUint32(4, true);
        const data = frame.payload.subarray(8);
        if (sessionId !== s.id) {
          this.respondError(frame, 'BAD_SESSION', 'Stale sound upload session');
          return;
        }
        if (offset + data.length > s.info.sizeBytes) {
          this.soundSession = null;
          this.respondError(frame, 'BAD_OFFSET', 'Chunk past the announced sound size');
          return;
        }
        s.data.set(data, offset);
        s.received = Math.max(s.received, offset + data.length);
        this.respond(frame, { ok: true, received: s.received });
        return;
      }
      case Cmd.SOUND_END: {
        const s = this.soundSession;
        if (!s) {
          this.respondError(frame, 'NO_SESSION', 'No sound upload active');
          return;
        }
        if (s.received < s.info.sizeBytes) {
          this.respondError(frame, 'SHORT_SOUND', `Received ${s.received} of ${s.info.sizeBytes} bytes`);
          return;
        }
        /* The format check is here and not at SOUND_BEGIN because BEGIN sees
         * only a size and a name (kdp_sounds.c `handle_end`, `wav_probe`).
         * 16 kHz mono 16-bit PCM or BAD_FORMAT with the reason, and the
         * session is gone — the clip never becomes a .WAV the shutter would
         * later try to play as samples. */
        const why = wavProbeWhy(s.data);
        if (why !== null) {
          this.soundSession = null;
          this.respondError(frame, 'BAD_FORMAT', why);
          return;
        }
        this.soundSession = null;
        this.customSounds.set(s.info.id, { info: s.info, data: s.data });
        this.log('P4', `sound stored: ${s.info.name} (${Math.round(s.info.sizeBytes / 1024)} KB)`);
        this.respond(frame, { ok: true, sound: s.info });
        return;
      }
      case Cmd.SOUND_READ: {
        const req = decodeJson<{ id: string; offset: number; length: number }>(frame.payload);
        const entry = this.customSounds.get(req.id);
        if (!entry) {
          this.respondError(frame, 'NOT_FOUND', `No sound ${req.id}`);
          return;
        }
        const offset = Math.max(0, req.offset | 0);
        const length = Math.min(Math.max(1, req.length | 0), 8192);
        this.respondBytes(frame, entry.data.subarray(offset, Math.min(offset + length, entry.data.length)));
        return;
      }
      case Cmd.SOUND_DELETE: {
        const { id } = decodeJson<{ id: string }>(frame.payload);
        if (!this.customSounds.delete(id)) {
          this.respondError(frame, 'NOT_FOUND', `No sound ${id}`);
          return;
        }
        // A deleted clip cannot stay selected — fall back like firmware would.
        if (this.config.shoot.shutterSound === id) {
          this.config.shoot.shutterSound = 'click';
          this.configRevision++;
          this.log('P4', `shutter sound reset to CLICK — ${id} deleted`);
        } else {
          this.log('P4', `sound deleted: ${id}`);
        }
        this.respond(frame, { ok: true });
        return;
      }
    }
  }

  private handleFwBegin(frame: Frame) {
    const req = decodeJson<{ target: TargetId; size: number; sha256: string; version: string }>(frame.payload);
    if (!this.maintenance) {
      this.respondError(frame, 'MAINT_REQUIRED', 'Enter maintenance mode before updating firmware');
      return;
    }
    if (this.fwSession) {
      this.respondError(frame, 'BUSY', `Update already in progress for ${this.fwSession.target}`);
      return;
    }
    if (req.size <= 0 || req.size > 4 * 1024 * 1024) {
      this.respondError(frame, 'BAD_SIZE', 'Image size out of range');
      return;
    }
    if (req.target === 'c6') {
      // Honest refusal rather than a simulated flash. This device has no radio
      // coprocessor, so there is no image to replace and no version to report
      // afterwards; pretending otherwise would let a host believe it had
      // updated a chip that does not exist.
      this.respondError(frame, 'CAM_UNREACHABLE', 'This device has no C6 radio coprocessor');
      return;
    }
    if (isCamTarget(req.target) && this.busUnreachable(req.target)) {
      this.respondError(frame, 'CAM_UNREACHABLE', `${req.target.toUpperCase()} is offline`);
      return;
    }
    const failAt = req.target === 'cam3' && this.scenarios.failedUpdate ? Math.floor(req.size * 0.6) : null;
    this.fwSession = {
      id: ++this.fwSessionCounter,
      target: req.target,
      size: req.size,
      sha256: req.sha256,
      version: req.version,
      received: 0,
      failAt,
      image: new Uint8Array(req.size),
    };
    this.fwStates[req.target] = { state: 'receiving' };
    if (isCamTarget(req.target)) this.cams[req.target].updating = true;
    this.log('P4', `fw begin ${req.target} — ${req.version}, ${Math.round(req.size / 1024)} KB`);
    this.emitTelemetry({ t: 'fw', target: req.target, state: 'receiving', pct: 0 });
    this.respond(frame, { sessionId: this.fwSession.id, chunkSize: 8192 });
  }

  private handleFwChunk(frame: Frame) {
    const s = this.fwSession;
    if (!s) {
      this.respondError(frame, 'NO_SESSION', 'No firmware session active');
      return;
    }
    const view = new DataView(frame.payload.buffer, frame.payload.byteOffset);
    const sessionId = view.getUint32(0, true);
    const offset = view.getUint32(4, true);
    const dataLen = frame.payload.length - 8;
    if (sessionId !== s.id) {
      this.respondError(frame, 'BAD_SESSION', 'Stale firmware session');
      return;
    }
    if (s.failAt !== null && offset + dataLen >= s.failAt) {
      const pct = Math.round((offset / s.size) * 100);
      this.log('P4', `${s.target} flash write failed at 0x${offset.toString(16)}`);
      this.fwStates[s.target] = { state: 'error', error: 'flash write failed' };
      if (isCamTarget(s.target)) this.cams[s.target].updating = false;
      this.fwSession = null;
      this.scenarios.failedUpdate = false; // one-shot — a retry will succeed
      this.scenarioCb?.();
      this.emitTelemetry({ t: 'fw', target: s.target, state: 'error', pct });
      this.respondError(frame, 'FLASH_WRITE', `${s.target.toUpperCase()} flash write failed at ${pct}%`);
      return;
    }
    if (offset + dataLen > s.size) {
      this.respondError(frame, 'BAD_OFFSET', `Chunk ends at ${offset + dataLen}, image is ${s.size} bytes`);
      return;
    }
    s.image.set(frame.payload.subarray(8), offset);
    s.received = offset + dataLen;
    this.emitTelemetry({ t: 'fw', target: s.target, state: 'receiving', pct: Math.round((s.received / s.size) * 100) });
    this.respond(frame, { ok: true, received: s.received });
  }

  private handleFwEnd(frame: Frame) {
    const s = this.fwSession;
    if (!s) {
      this.respondError(frame, 'NO_SESSION', 'No firmware session active');
      return;
    }
    if (s.received < s.size) {
      this.respondError(frame, 'SHORT_IMAGE', `Received ${s.received} of ${s.size} bytes`);
      return;
    }
    this.fwSession = null;
    const target = s.target;
    this.fwStates[target] = { state: 'verifying' };
    this.emitTelemetry({ t: 'fw', target, state: 'verifying' });
    // Real verification: hash what actually arrived against the declared
    // digest. Answering `verified: true` without hashing would let a corrupt
    // image pass end-to-end in the reference device.
    const actualSha = sha256Hex(s.image);
    if (actualSha !== s.sha256.toLowerCase()) {
      this.log('P4', `${target} sha256 mismatch — image rejected, nothing flashed`);
      this.fwStates[target] = { state: 'error', error: 'sha256 mismatch' };
      if (isCamTarget(target)) this.cams[target].updating = false;
      this.emitTelemetry({ t: 'fw', target, state: 'error' });
      this.respondError(frame, 'SHA256_MISMATCH', `${target.toUpperCase()} image hash does not match FW_BEGIN declaration`);
      return;
    }
    this.respond(frame, { ok: true, verified: true });
    this.log('P4', `${target} image received — sha256 verified`);

    if (target === 'p4') {
      this.after(900, () => {
        this.fwStates.p4 = { state: 'applying' };
        this.emitTelemetry({ t: 'fw', target, state: 'applying' });
        this.log('P4', 'writing p4 ota partition');
      });
      this.after(2200, () => {
        this.p4Fw = s.version;
        // Issue #72: installing an artifact whose version maps to a known
        // firmware profile makes the device BECOME that firmware — flashing
        // the real 0.1.0 build produces an honest Milestone 1B device.
        const mapped = PROFILE_FOR_VERSION[s.version];
        if (mapped && mapped !== this.firmwareProfileId) this.setFirmwareProfile(mapped);
        this.fwStates.p4 = { state: 'rebooting' };
        this.emitTelemetry({ t: 'fw', target, state: 'rebooting' });
        this.log('P4', 'update applied — rebooting');
      });
      this.after(2800, () => this.reboot('ota-update'));
    } else if (isCamTarget(target)) {
      this.after(900, () => {
        this.fwStates[target] = { state: 'applying' };
        this.emitTelemetry({ t: 'fw', target, state: 'applying' });
        this.log('P4', `${target} flashing app partition`);
      });
      this.after(2400, () => {
        this.fwStates[target] = { state: 'rebooting' };
        this.cams[target].updating = false;
        this.cams[target].rebootUntil = this.now() + 1800;
        this.emitTelemetry({ t: 'fw', target, state: 'rebooting' });
        this.log(('C' + target.slice(-1)) as LogSource, 'rebooting into new firmware');
      });
      this.after(4300, () => {
        this.cams[target].fw = s.version;
        this.fwStates[target] = { state: 'ready' };
        this.emitTelemetry({ t: 'fw', target, state: 'ready' });
        this.log(('C' + target.slice(-1)) as LogSource, `OV3660 ready — fw ${s.version}`);
      });
    }
  }

  private reboot(reason: string) {
    this.stopAmbient();
    for (const t of this.timers) clearTimeout(t);
    this.timers = [];
    this.clearCaptureTimers(); // a capture mid-commit dies with the boot
    // 04 §17: every boot gets a new session ID, so a host that reconnects can
    // tell a rebooted device from the one it was already talking to. Anything
    // scoped to the old boot — running jobs, upload progress — died with it.
    this.bootCount++;
    this.sessionId = `boot-${this.bootCount}`;
    this.emitTelemetry({ t: 'reboot', sessionId: this.sessionId, reason });
    this.jobs.clear();
    if (this.coalesceTimer) clearTimeout(this.coalesceTimer);
    this.coalesceTimer = null;
    this.coalesceBuffer = [];
    this.stopUploadDrain();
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
    const closeCb = this.forceCloseCb;
    this.sink = null;
    this.forceCloseCb = null;
    closeCb?.();
  }
}

/**
 * The header check `wav_probe()` makes (firmware/p4/main/wav_probe.c), with
 * its refusal strings: RIFF/WAVE, a `fmt ` chunk saying PCM, 16-bit, mono, at
 * SOUND_SAMPLE_RATE, and a `data` chunk. Null when the clip is playable.
 * Chunks are walked word-aligned and every read is bounded by the buffer,
 * never by the sizes the file declares.
 */
function wavProbeWhy(head: Uint8Array): string | null {
  const tag = (at: number, four: string) =>
    head.length >= at + 4 && String.fromCharCode(head[at], head[at + 1], head[at + 2], head[at + 3]) === four;
  const rd16 = (at: number) => head[at] | (head[at + 1] << 8);
  const rd32 = (at: number) => (head[at] | (head[at + 1] << 8) | (head[at + 2] << 16) | (head[at + 3] << 24)) >>> 0;
  if (head.length < 12 || !tag(0, 'RIFF') || !tag(8, 'WAVE')) return 'not a RIFF/WAVE file';
  let haveFmt = false;
  let haveData = false;
  let format = 0;
  let channels = 0;
  let rate = 0;
  let bits = 0;
  let pos = 12;
  while (pos + 8 <= head.length) {
    const size = rd32(pos + 4);
    const body = pos + 8;
    const avail = head.length - body;
    if (tag(pos, 'fmt ')) {
      if (size < 16 || avail < 16) return 'header ends inside the fmt chunk';
      format = rd16(body);
      channels = rd16(body + 2);
      rate = rd32(body + 4);
      bits = rd16(body + 14);
      haveFmt = true;
    } else if (tag(pos, 'data')) {
      haveData = true;
      break;
    }
    const step = size + (size & 1);
    if (step > avail) break;
    pos = body + step;
  }
  if (!haveFmt) return 'no fmt chunk';
  if (format !== 1) return `not PCM (format ${format})`;
  if (bits !== 16) return 'not 16-bit PCM';
  if (channels !== 1) return 'not mono';
  if (rate !== SOUND_SAMPLE_RATE) return `sample rate is ${rate} Hz, need ${SOUND_SAMPLE_RATE}`;
  if (!haveData) return 'no data chunk';
  return null;
}

function deepMerge<T>(base: T, patch: Partial<T>): T {
  if (typeof base !== 'object' || base === null || Array.isArray(base)) {
    return (patch as T) ?? base;
  }
  const out: Record<string, unknown> = { ...(base as Record<string, unknown>) };
  for (const [key, value] of Object.entries(patch as Record<string, unknown>)) {
    if (value !== null && typeof value === 'object' && !Array.isArray(value) && key in out && typeof out[key] === 'object') {
      out[key] = deepMerge(out[key], value as Partial<unknown>);
    } else if (value !== undefined) {
      out[key] = value;
    }
  }
  return out as T;
}
