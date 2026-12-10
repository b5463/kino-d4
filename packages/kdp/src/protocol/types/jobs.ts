// KDP wire types: async jobs. Import through ../types.

import type { ProtocolError } from './core';

// ---- Async jobs (04 §15) ----
// Calibration, firmware, stress tests, storage checks and large exports do not
// fit a request/response deadline. The command returns a job ID immediately and
// the device reports through events that carry no sequence ID (04 §16), so the
// jobId is the only routing key.

export interface JobStartResponse {
  jobId: string;
  accepted: boolean;
}

export interface JobProgress {
  jobId: string;
  /** 0..1. */
  progress: number;
  /** Machine-readable stage, e.g. "capture" / "verify". */
  step?: string;
  message?: string;
}

/** Device error object as delivered by JOB_FAILED (04 §18). */
export interface JobFailure extends ProtocolError {
  details?: Record<string, unknown>;
  recoverable?: boolean;
  suggestedActions?: string[];
}

/** Shape is per-command, so the wire type stays open. */
export type JobResult = unknown;

export interface JobCompleteEvent {
  jobId: string;
  result?: JobResult;
}

export interface JobFailedEvent {
  jobId: string;
  error?: JobFailure;
}
