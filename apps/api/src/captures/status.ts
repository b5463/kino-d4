import { CAPTURE_STATUSES } from '@kino/schemas';

/* --------------------------------------------------------- capture status -- */

export type CaptureStatus = (typeof CAPTURE_STATUSES)[number];

/**
 * The end of the 05 §8 ladder: a capture whose media has stopped moving, one way
 * or the other. Nothing recomputes out of one of these, which is what makes them
 * safe to trust from the stored column and to count as not-pending.
 *
 * One definition, read by three things that must agree: the dashboard's Pending
 * filter, `isSettledCaptureStatus`, and the read-time convergence that skips
 * these rows. A second list would let a capture be pending in the count and
 * settled to the recompute at the same time.
 */
export const SETTLED_CAPTURE_STATUSES = ['ready', 'partial', 'failed'] as const;

const SETTLED: ReadonlySet<string> = new Set<string>(SETTLED_CAPTURE_STATUSES);

/** True once the stored status can no longer change on its own. */
export function isSettledCaptureStatus(status: string): boolean {
  return SETTLED.has(status);
}

/** The two columns of an asset row this state machine reads, and no others. */
export interface AssetState {
  role: string;
  status: string;
}

/** The role that holds an untouched camera frame. */
export const ORIGINAL_ROLE = 'original-frame';

/**
 * The roles whose arrival makes a capture worth showing (03 §4's upload
 * priority: thumbnail, then a lightweight wiggle preview). A capture with one of
 * these is renderable in the guest feed long before its originals land, which is
 * the entire point of `preview-ready` as a distinct state.
 */
const PREVIEW_ROLES: ReadonlySet<string> = new Set(['thumb', 'wiggle-preview']);

/** Neither `ready` nor `failed` — the upload has not finished one way or another. */
function inFlight(asset: AssetState): boolean {
  return asset.status !== 'ready' && asset.status !== 'failed';
}

/**
 * The 05 §8 capture lifecycle, as a pure function of the asset rows.
 *
 * ```text
 * created → preview-ready → originals-uploading → complete → processing → ready
 *                                                     ↘ partial   ↘ failed
 * ```
 *
 * `jobsQueued` defaults to `jobsDone` because finished work was necessarily
 * started, which makes the two-argument form — the one the plan names, and the
 * one every caller that has queued nothing yet wants — mean exactly what it
 * reads as. Only a caller that has *just* queued jobs and is waiting for them
 * passes the third argument.
 *
 * Job state is checked before the upload ladder on purpose. Once workers are
 * running they create their own asset rows in `pending`, and a ladder consulted
 * first would read those as "uploading again" and walk a `processing` capture
 * backwards.
 *
 * `jobsLost` is the fourth argument because a *job* can be permanently lost
 * without any *asset* being lost. A derivative that never rendered has no failed
 * asset row — it has no row at all — so the asset ladder alone would call that
 * capture `ready`, which is the one thing it is not: the platform owes it a
 * thumbnail it is never going to produce. It defaults to false so every caller
 * that has queued nothing keeps reading as it did.
 */
export function nextCaptureStatus(
  assets: readonly AssetState[],
  jobsDone: boolean,
  jobsQueued: boolean = jobsDone,
  jobsLost: boolean = false,
): CaptureStatus {
  if (assets.length === 0) return 'created';

  const failed = assets.filter((asset) => asset.status === 'failed');
  // Total loss outranks everything, including a queue that will now find
  // nothing to work on.
  if (failed.length === assets.length) return 'failed';

  if (jobsQueued) {
    // While the queue is still working, the outcome is not decided yet — a
    // failed asset may still be retried, so `processing` is the honest answer.
    if (!jobsDone) return 'processing';
    /**
     * The jobs are finished, but an asset that is neither `ready` nor `failed`
     * is still in flight — a frame the camera is uploading now, or a derivative
     * row a worker created and has not filled. `ready` is a SETTLED status and
     * nothing revisits a settled capture, so answering it here would freeze the
     * capture at "complete" with an upload still running and no later read able
     * to correct it. `processing` keeps it unsettled, which is what lets the
     * next read settle it once the asset lands one way or the other.
     *
     * This branch is the one a recompute racing a worker's commit lands in: the
     * job rows say done, the asset rows still hold a pending one. It must not be
     * the branch that writes a terminal status.
     */
    if (assets.some(inFlight)) return 'processing';
    // Once it has finished, a capture that permanently lost an asset — or a
    // derivative a job was supposed to produce and never did — is `partial`, not
    // `ready` (05 §8). Reporting `ready` here would drop it out of the host's
    // Pending count while it is genuinely incomplete, which is the one thing
    // "partial" exists to prevent.
    return failed.length > 0 || jobsLost ? 'partial' : 'ready';
  }

  const pending = assets.filter(inFlight);
  if (pending.length === 0) {
    // Everything has settled. Some originals failed and were not retried is
    // exactly what `partial` means (05 §8).
    if (failed.length > 0) return 'partial';
    // Settled with no originals at all is not a finished capture — it is a
    // preview that arrived first (03 §4), with the frames still to come.
    if (assets.some((asset) => asset.role === ORIGINAL_ROLE)) return 'complete';
    return previewOrCreated(assets);
  }

  if (assets.some((asset) => asset.role === ORIGINAL_ROLE && inFlight(asset))) {
    return 'originals-uploading';
  }
  return previewOrCreated(assets);
}

function previewOrCreated(assets: readonly AssetState[]): CaptureStatus {
  const shown = assets.some(
    (asset) => asset.status === 'ready' && PREVIEW_ROLES.has(asset.role),
  );
  return shown ? 'preview-ready' : 'created';
}
