// What every conformance case shares: the context earlier cases fill in for
// later ones, the case shape, and the shape checks.

import type { KinoDevice } from '../../device/KinoDevice';
import type { CamId } from '@kino/kdp';

export class ShapeError extends Error {}

export function expectKeys(obj: unknown, keys: string[], label: string) {
  if (typeof obj !== 'object' || obj === null) throw new ShapeError(`${label}: response is not an object`);
  const record = obj as Record<string, unknown>;
  const missing = keys.filter((k) => !(k in record));
  if (missing.length > 0) throw new ShapeError(`${label}: missing ${missing.join(', ')}`);
}

export interface Ctx {
  captureId?: string;
  fileName?: string;
  /** Set by GET_CAPABILITIES; gates the capture cases. */
  gallery?: boolean;
  /** Set by the GET_CAPABILITIES case; gates the bench-diagnostics cases. */
  bench?: boolean;
  /** Set by the GET_CAPABILITIES case; gates the Screen cases (#246). */
  screen?: boolean;
  /**
   * The camera channels that answered `GET_CAMERA_INFO`, set by that case.
   *
   * A bench unit is normally populated one camera at a time, and a case that
   * fires a per-camera command at an unfitted channel reported ERROR — "Camera
   * node not connected" — which is the hardware being honest, not the
   * firmware being wrong. Red that a person learns to ignore is worse than no
   * case at all, so those cases skip and name the channel.
   */
  onlineCams?: CamId[];
}

/**
 * Skip reason for a per-camera case, or null to run it.
 *
 * Undefined `onlineCams` means GET_CAMERA_INFO did not answer; the case runs
 * rather than skipping, because "we do not know" must not silence a test.
 */
export function camMissing(ctx: Ctx, cam: CamId): string | null {
  if (ctx.onlineCams === undefined) return null;
  return ctx.onlineCams.includes(cam) ? null : `skipped — ${cam.toUpperCase()} is not fitted on this unit`;
}

export interface Case {
  name: string;
  /** Active cases change device state (writes, captures, mode switches). */
  active: boolean;
  run: (dev: KinoDevice, ctx: Ctx) => Promise<string>;
}
