// KDP wire types: bench diagnostics and self-tests. Import through ../types.

import type { CamId } from './core';
import type { Resolution } from './config';

// ---- Milestone 1B bench diagnostics (issue #66) ----
// Gated by the `benchDiagnostics` capability. These measure the single-camera
// path; none of them are exposure/sync telemetry and none may be reported as
// skew.

export type StorageSelfTestPhase =
  | 'POWER_ENABLE_FAILED'
  | 'MOUNT_FAILED'
  | 'WRITE_FAILED'
  | 'READ_FAILED'
  | 'VERIFY_FAILED'
  | 'REMOVE_FAILED';

export interface StorageSelfTestResult {
  ok: boolean;
  /** The exact failing phase, null on success. */
  failedPhase: StorageSelfTestPhase | null;
  durationMs: number;
  bytesTested: number;
  message?: string;
}

/**
 * STORAGE_BENCH request. Sustained throughput, not a health check —
 * STORAGE_SELF_TEST already answers "does the card work".
 */
export interface StorageBenchRequest {
  /** Total payload written per pass. The device picks its default when both sizes are absent. */
  sizeMB?: number;
  /** The same size in KiB; wins over `sizeMB` when both are sent. */
  sizeKB?: number;
  /** Write unit. The burst path writes whole JPEGs; block size decides stalls. */
  blockKB?: number;
  passes?: number;
}

export interface StorageBenchResult {
  writeMBs: number;
  readMBs: number;
  /**
   * Slowest single block across every pass. This is the number that decides a
   * four-frame burst: the burst stalls on its worst block, and an average
   * hides exactly the event that drops a frame.
   */
  worstBlockMs: number;
  p95BlockMs: number;
  /** Bytes actually written, so the rates can be checked against the clock. */
  bytes: number;
  // Additive fields the firmware reports beyond the five above
  // (`handle_storage_bench`, firmware/p4/main/kdp_server.c). Optional because
  // the typed result predates them; a reader that needs one checks for it.
  ok?: boolean;
  /** Null on success; a failed run NACKs with the phase as the code instead. */
  failedPhase?: string | null;
  /** Passes actually run — the request is clamped, not refused, so read this
   * rather than assuming the request was honoured. */
  passes?: number;
  totalMs?: number;
  cleanupOk?: boolean;
  /** The sized run the top-level figures come from. */
  sustained?: StorageBenchPass;
  /** A 64 KiB run, directly comparable with STORAGE_SELF_TEST on the same card. */
  small?: StorageBenchPass;
}

/** One STORAGE_BENCH pass as `bench_pass_json` emits it. */
export interface StorageBenchPass {
  bytes: number;
  writeMs: number;
  readMs: number;
  writeBytesPerSec: number;
  readBytesPerSec: number;
  /** CRC-32 as 8 hex digits, the capture path's checksum convention. */
  crc32Written: string;
  crc32Read: string;
  crcMatch: boolean;
  chunkBytes: number;
  chunks: number;
  worstWriteChunkUs: number;
  bestWriteChunkUs: number;
  meanWriteChunkUs: number;
  p95WriteChunkUs: number;
}

/**
 * SYNC_BENCH request, as the firmware reads it
 * (`handle_sync_bench`, firmware/p4/main/kdp_server.c).
 *
 * `pulses` is 1..200 and `gapMs` 20..1000; anything outside NACKs
 * INVALID_ARGUMENT. `poll` off skips the per-pulse edge read, which is the
 * cheaper run when only the totals are wanted.
 */
export interface SyncBenchRequest {
  pulses?: number;
  gapMs?: number;
  poll?: boolean;
}

/** One camera's edge accounting for a SYNC_BENCH run. */
export interface SyncBenchCameraEdges {
  cam: CamId;
  /** False when the channel reported no sync block at the start of the run. */
  watched: boolean;
  // Everything below is present only for a watched camera.
  inputReady?: boolean;
  deadtimeUs?: number;
  seqBefore?: number;
  seqAfter?: number;
  /** Edges the node accepted across the run. */
  acceptedEdges?: number;
  /** Edges seen before the node's own filter. */
  rawEdges?: number;
  rejectedEdges?: number;
  /** Pulses actually fired — what `acceptedEdges` is measured against. */
  expected?: number;
  /** `expected - acceptedEdges`. Positive means edges went missing. */
  shortBy?: number;
  /** `rawEdges - expected`. Positive means the node saw bounce. */
  extraRaw?: number;
  // Polled runs only (`poll` defaulted on).
  polledMissed?: number;
  polledExtra?: number;
  /** 1-based pulse where the sequence first stepped by anything but 1. */
  firstBadPulse?: number | null;
  edgeMonotonic?: boolean;
  clean?: boolean;
}

/**
 * SYNC_BENCH reply.
 *
 * This is a plain RESPONSE, not a job: the firmware blocks in-line for
 * `pulses × gapMs` (up to ~200 s at the maxima) and answers once. It reports
 * per-camera **edge counts** — whether every trigger arrived and was accepted
 * — and no skew figures at all. Exposure and VSYNC-phase timing come from
 * CAMERA_PHASE and CAMERA_CAPTURE, not from here.
 */
export interface SyncBenchResponse {
  ok: boolean;
  /** Pulses actually fired. Short of the request when a capture took over. */
  pulses: number;
  gapMs: number;
  polled: boolean;
  /** Pulses refused because a capture claimed the cameras. */
  refusedByCapture: number;
  pulseWidthUs: number;
  cameras: SyncBenchCameraEdges[];
}

export interface CameraLinkStats {
  cam: CamId;
  baud: number;
  connected: boolean;
  rxFrames: number;
  txFrames: number;
  rxBytes: number;
  txBytes: number;
  crcErrors: number;
  decoderResyncs: number;
  timeouts: number;
  /**
   * Request retries performed by the P4. Non-zero on any build that carries
   * the chunk-retry policy (`CHUNK_RETRIES` in firmware/p4/main/capture.c) —
   * a tail-loss retry is the ordinary case on a loaded four-camera transfer,
   * not a fault, so a rising count is not on its own a link problem.
   */
  retries: number;
  /** Responses whose sequence id was already answered. */
  duplicateFrames: number;
  lastSequence: number;
  /**
   * Worst successful request RTT since the last counter reset, in ms. The
   * bench needs the tail and not the latest sample: a link that stalls once
   * in fifty requests reads as healthy every time you look at the last one.
   */
  latencyMaxMs: number;
  /** Node-reported reset reason from its last HELLO; null when never seen. */
  lastNodeBootReason: string | null;
  lastError: string | null;
  /**
   * Viewfinder frame rate on this channel, in tenths of a frame per second.
   *
   * Every preview frame is a capture, a chunked read and a release over this
   * UART, so the finder's rate is a link measurement and the firmware reports
   * it here (firmware/p4/main/kdp_server.c, `viewfinderFpsX10`). Optional
   * because builds before it simply omit the field.
   */
  viewfinderFpsX10?: number;
}

/** Per-stage bench timing for one diagnostic capture. Wall-clock buckets on
 * the P4 side — NOT exposure timing, never a skew figure. */
export interface CaptureTiming {
  requestToNodeMs: number;
  captureCommandToJpegReadyMs: number;
  jpegTransferMs: number;
  sdWriteMs: number;
  totalMs: number;
}

/** CRC-32 (IEEE, same polynomial as KDP framing) as 8 lowercase hex chars. */
export interface CaptureChecksums {
  nodeJpegCrc32: string;
  transferCrc32: string;
  storedFileCrc32: string;
  /** True only when all three agree. */
  match: boolean;
}

export interface MemoryStats {
  p4HeapKBBefore: number;
  p4HeapKBAfter: number;
  p4PsramKBBefore: number;
  p4PsramKBAfter: number;
  /** Node-reported figures; null when the node did not report them. */
  nodeHeapKB: number | null;
  nodePsramKB: number | null;
}

/** CAMERA_TEST response with benchDiagnostics. `jpegKB` and `durationMs`
 * remain for pre-1B consumers; `durationMs` equals `timing.totalMs`. */
export interface CameraTestResult {
  ok: boolean;
  cam: CamId;
  captureUuid: string;
  captureId: string;
  resolution: string;
  jpegBytes: number;
  jpegKB: number;
  durationMs: number;
  timing: CaptureTiming;
  checksums: CaptureChecksums;
  memory: MemoryStats;
}

export interface SoakTestRequest {
  cam: CamId;
  /** Clamped by the device; the reference clamps to 1–1000. */
  captures: number;
  /** Delay between captures; the reference clamps to 100–60000 ms. */
  delayMs: number;
  resolution?: Resolution;
  jpegQuality?: number;
  /** false (default): keep first and last capture, delete the rest as the
   * run progresses; failed captures are always kept for inspection. */
  keepAll?: boolean;
}

/** JOB_COMPLETE result of CAMERA_SOAK_TEST. Min/max/avg are null when no
 * capture succeeded. `p4Resets` is 0 by construction — a P4 reset ends the
 * job with a session change instead of completing it. */
export interface SoakTestSummary {
  cam: CamId;
  attempted: number;
  successful: number;
  failed: number;
  crcErrors: number;
  timeouts: number;
  nodeResets: number;
  p4Resets: number;
  sdErrors: number;
  minJpegBytes: number | null;
  maxJpegBytes: number | null;
  avgJpegBytes: number | null;
  minCaptureReadyMs: number | null;
  maxCaptureReadyMs: number | null;
  avgCaptureReadyMs: number | null;
  minTransferMs: number | null;
  maxTransferMs: number | null;
  avgTransferMs: number | null;
  minSdWriteMs: number | null;
  maxSdWriteMs: number | null;
  avgSdWriteMs: number | null;
  heapDeltaKB: number;
  psramDeltaKB: number;
  firstCaptureUuid: string | null;
  lastCaptureUuid: string | null;
  /** Failure codes with occurrence counts, e.g. {code:"TRANSFER_TIMEOUT",count:2}. */
  errors: { code: string; count: number }[];
}

export type HwValidationStatus = 'unvalidated' | 'validated' | 'failed' | 'not-applicable';

/** One entry of the runtime hardware-validation registry. An item becomes
 * `validated` only when the corresponding real event happened on this unit —
 * compile-time configuration is never validation. */
export interface HwValidationItem {
  id: string;
  status: HwValidationStatus;
  detail?: string;
}

export interface HwValidationReport {
  p4ResetReason: string;
  items: HwValidationItem[];
}

export interface SelfTestCheck {
  name: string;
  status: 'pass' | 'fail' | 'skip';
  detail: string;
}

export interface SelfTestEvent {
  index: number;
  total: number;
  name: string;
  status: 'running' | 'pass' | 'fail' | 'skip';
  detail?: string;
  done?: boolean;
  results?: SelfTestCheck[];
}

export interface PhaseMeasurement {
  cam: CamId;
  /** Offset of this sensor's VSYNC from the reference camera, µs. */
  phaseUs: number;
}

export interface PhaseResult {
  cams: PhaseMeasurement[];
  spreadUs: number;
  frameIntervalUs: number;
  reference: CamId;
  /** Set once re-phasing has brought the spread inside the target. */
  aligned: boolean;
}

export interface LinkChannelResult {
  cam: CamId;
  bytes: number;
  kbytesPerSec: number;
  crcErrors: number;
  framingErrors: number;
}

export interface LinkBenchResult {
  baud: number;
  durationMs: number;
  channels: LinkChannelResult[];
  /** True only when every channel finished with zero errors. */
  clean: boolean;
  /** Concurrent = all four UARTs streaming at once (the V1 design). */
  concurrent: boolean;
}
