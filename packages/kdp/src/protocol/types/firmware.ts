// KDP wire types: firmware update. Import through ../types.

import type { TargetId } from './core';

// ---- Firmware ----

export type FwTargetState =
  | 'idle'
  | 'receiving'
  | 'verifying'
  | 'applying'
  | 'rebooting'
  | 'ready'
  | 'error';

/**
 * What each image on the body is running.
 *
 * An empty `version` means the device could not read one — a camera node that
 * has never answered, or a C6 the host has no transport to. It does NOT mean
 * version zero, and a consumer must not render it as one. `state` describes an
 * update in progress, so a target that is merely unreachable is `idle` with an
 * empty version rather than `error`: nothing has failed, nothing was tried.
 */
export interface FwQueryResponse {
  targets: Record<TargetId, { version: string; state: FwTargetState }>;
}

export interface FwBeginRequest {
  target: TargetId;
  size: number;
  sha256: string;
  version: string;
}

export interface FwBeginResponse {
  sessionId: number;
  chunkSize: number;
}

export interface FwEndResponse {
  ok: boolean;
  verified: boolean;
}

export interface FwStatusResponse {
  target: TargetId;
  state: FwTargetState;
  version: string;
  error?: string;
}
