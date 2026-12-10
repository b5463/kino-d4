// The mock device's state shapes, limits and timing constants.

import type { CamId, CameraFocus, SoundInfo, TargetId } from '@kino/kdp';
import type { CamFault } from '../scenarios';

// Per-camera UART link counters (Milestone 1B, CAMERA_LINK_STATS).
export interface LinkCounters {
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

export function freshLinkCounters(): LinkCounters {
  return {
    rxFrames: 0, txFrames: 0, rxBytes: 0, txBytes: 0, crcErrors: 0,
    decoderResyncs: 0, timeouts: 0, retries: 0, duplicateFrames: 0,
    lastSequence: 0, latencyMaxMs: 0, lastError: null,
  };
}

export interface FwSession {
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

export interface SoundSession {
  id: number;
  info: SoundInfo;
  data: Uint8Array;
  received: number;
}

export const MAX_CUSTOM_SOUNDS = 8;
export const MAX_SOUND_KB = 128;
/**
 * The id pattern firmware checks (contract D18). Mirrored here rather than
 * loosened: the id becomes a path under /sdcard/KINO/SOUNDS, and a mock that
 * accepted `../../x` or a 60-character slug let a host build an upload the
 * bench rejects at the first byte.
 */
export const SOUND_ID_RE = /^snd-[a-z0-9-]{1,19}$/;

/**
 * The viewfinder's drop reasons, keyed exactly as `vf_drop_str()` names them
 * (firmware/p4/main/viewfinder.c) so a field on the wire and a line in the
 * log cannot drift apart. Every key is always present, zero or not — a host
 * reads a rate off two readings and a missing key is not a zero.
 */
export const VIEWFINDER_DROP_REASONS = ['noLink', 'empty', 'oversize', 'shortRead', 'decode'] as const;

/** How many recent preview frames the per-camera fps estimate is taken over. */
export const VIEWFINDER_FPS_WINDOW = 8;

/**
 * `network.apiBase` as `pure_api_base_ok()` accepts it (firmware/p4/main/pure.c,
 * contract README D3): a scheme, a host, an optional numeric port, and nothing
 * after — no path, no trailing slash, no credentials, no query, and at most
 * 96 characters of printable ASCII.
 */
export const API_BASE_MAX = 96;
export const API_BASE_RE = /^https?:\/\/[^\s@?#/:]+(?::\d+)?$/;

/**
 * The SYNC_BENCH bounds `handle_sync_bench` enforces
 * (firmware/p4/main/kdp_server.c). `gapMs` floors at twice the node's 10 ms
 * sync-input dead time; anything outside either range is INVALID_ARGUMENT.
 */
export const SYNC_BENCH_MAX_PULSES = 200;
export const SYNC_BENCH_MIN_GAP_MS = 20;
export const SYNC_BENCH_MAX_GAP_MS = 1000;
/** `CAPTURE_TRIGGER_PULSE_US` — the width of one shared-SYNC pulse. */
export const SYNC_PULSE_WIDTH_US = 100;
/** The node's sync-input dead time, in microseconds (0.4.31). */
export const SYNC_NODE_DEADTIME_US = 10_000;

/**
 * STORAGE_BENCH clamps rather than refuses (contract commands.md,
 * "STORAGE_BENCH — 0x4c"): these are `storage_bench()`'s bounds and defaults.
 */
export const STORAGE_BENCH_SIZE_KB = { min: 64, max: 8192, default: 1024 } as const;
export const STORAGE_BENCH_BLOCK_KB = { min: 4, max: 128, default: 32 } as const;
export const STORAGE_BENCH_PASSES = { min: 1, max: 8, default: 1 } as const;
/** The 64 KiB run every STORAGE_BENCH reply carries as `small`. */
export const STORAGE_BENCH_SMALL_KB = 64;

/** Captures on the card in the demo party, and under the 04 §19 2k scenario. */
export const DEMO_GALLERY_SIZE = 22;
export const LARGE_GALLERY_SIZE = 2048;

/** How often the backed-up upload queue moves one item along. */
export const UPLOAD_TICK_MS = 1200;

/** Maintenance ends by itself this long after the last ENTER_MAINTENANCE or
 * FW_* command, as on the D4-V1 (firmware 0.4.62, PURE_MAINT_HOLD_MS). */
export const MAINT_HOLD_MS = 600_000;

/**
 * A command's normal turnaround, and what `delayedResponses` stretches it to.
 * The slow figure sits under the client's 3 s default so commands crawl rather
 * than fail — the point of 04 §19's "delayed responses" is a device that is
 * technically alive, which is harder on a UI than one that is plainly gone.
 */
export const SLOW_RESPONSE_MS: [number, number] = [1400, 2400];

/**
 * How long the coalescing scenario holds outbound frames before flushing them
 * as one write. Comfortably wider than the 8–26 ms dispatch latency, so two
 * commands issued together reliably come back in a single read — the point of
 * the scenario is that grouping, not the delay.
 */
export const COALESCE_WINDOW_MS = 40;

/**
 * How long CAMERA_ARM keeps the sensors primed before they fall back to
 * `ready`. There is no CAMERA_DISARM in the protocol — the capture and this
 * deadline are the only two exits, so the deadline has to exist.
 */
export const ARM_WINDOW_MS = 3000;

export interface CamModel {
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

export function freshViewfinder(): CamModel['viewfinder'] {
  return {
    frames: 0,
    stamps: [],
    drops: { noLink: 0, empty: 0, oversize: 0, shortRead: 0, decode: 0 },
  };
}

/** Saved Wi-Fi network as the device keeps it (05 §13). */
export interface SavedNetwork {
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
export const MASKED_PASSWORD = '••••';

export interface RollState {
  rollId: string;
  slug: string;
  guestUrl: string;
  name: string;
  role: 'host' | 'guest';
  joinedAt: number;
}

export interface UploadQueue {
  pending: number;
  uploading: number;
  failed: number;
  uploaded: number;
}

/** A running async job (04 §15). */
export interface JobState {
  id: string;
  cmd: number;
  step: number;
  steps: number;
}

export const ROLL_WORDS = ['amber', 'harbor', 'meridian', 'saltbox', 'lantern', 'cobalt'];

/**
 * True when a firmware target is one of the camera nodes.
 *
 * Replaces the `target !== 'p4'` test that used to mean the same thing. It
 * stopped meaning it when TargetId gained `c6`: the radio coprocessor is not
 * the P4 and is not a camera either, and `this.cams[target]` for it is a
 * lookup into an object that has no such key.
 */
export function isCamTarget(target: TargetId): target is CamId {
  return target !== 'p4' && target !== 'c6';
}
