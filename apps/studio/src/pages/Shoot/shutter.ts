// The SHOOT button: one CAMERA_CAPTURE from the host.
//
// The gallery needs no call from here. The camera raises EVT_CAPTURE for a
// host-triggered shot exactly as it does for its own shutter, and the
// gallery index, the tether and the customer result all listen to that.

import type { CameraCaptureResult } from '@kino/kdp';
import { blockedBy, claimDevice, releaseDevice } from '../../state/deviceBusy';

export const SHUTTER_OWNER = 'shutter';

export interface ShotOutcome {
  ok: boolean;
  /** What happened, and what to do when it did not work. */
  line: string;
  /** Frames stored when KINO reported the shot partial; absent for a full set. */
  partialFrames?: number | null;
}

/** Why SHOOT cannot be pressed now, or null. `holder` is the link claim's label. */
export function shootBlockedReason(holder: string | null, connected: boolean): string | null {
  if (!connected) return 'KINO is not ready for a photo. Wait for it to reconnect.';
  if (holder !== null) return `${holder} is using the link. Wait for it to finish.`;
  return null;
}

function savedLine(result: Partial<CameraCaptureResult>): string {
  const what = result.id ? `Saved ${result.id}` : 'Saved';
  if (result.status === 'partial') {
    return `${what}, but only ${result.frameCount ?? 'some'} of 4 lenses answered. Check the lenses in the inspector.`;
  }
  return `${what}.`;
}

/**
 * Take one photo. `owner` is the link claim to shoot under: the viewfinder
 * passes its own while its preview loop is paused, anything else gets the
 * shutter's claim for the length of the capture.
 */
export async function takePhoto(
  dev: { captureNow(): Promise<Partial<CameraCaptureResult>> },
  owner: string = SHUTTER_OWNER,
  /** What the link claim is called while the shutter holds it. */
  label = 'SHOOT',
): Promise<ShotOutcome> {
  const own = owner === SHUTTER_OWNER;
  const held = blockedBy(owner);
  if (held !== null || (own && !claimDevice(SHUTTER_OWNER, label))) {
    return { ok: false, line: shootBlockedReason(held ?? 'Another operation', true) ?? '' };
  }
  try {
    const result = await dev.captureNow();
    const outcome: ShotOutcome = { ok: true, line: savedLine(result) };
    if (result.status === 'partial') outcome.partialFrames = result.frameCount ?? null;
    return outcome;
  } catch (err) {
    return { ok: false, line: `KINO did not take the photo: ${err instanceof Error ? err.message : String(err)}` };
  } finally {
    if (own) releaseDevice(SHUTTER_OWNER);
  }
}
