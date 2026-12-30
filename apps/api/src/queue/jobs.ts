import type { KinoDatabase } from '../plugins/db';
import { newId } from '../ids';
import { processingEvents } from '../db/schema';

/* ------------------------------------------------------- processing jobs -- */

/**
 * The job names, verbatim from `apps/worker/src/jobs/types.ts`.
 *
 * An array rather than a bare union so the set can be *iterated* — a producer
 * that wants to address every job of a capture (removing them, counting them)
 * needs the names at runtime, not only at compile time.
 */
export const JOB_NAMES = [
  'generate-thumbnail',
  'generate-gallery-still',
  'render-wiggle-webp',
  'render-wiggle-mp4',
  'render-gif',
  'render-contact-sheet',
  'render-social-formats',
  'extract-metadata',
  'generate-recap',
  'ai-enhance',
  'export-roll',
  'purge-trash',
] as const;

export type JobName = (typeof JOB_NAMES)[number];

export interface JobPayload {
  captureId?: string;
  rollId?: string;
  /** BullMQ's `jobId` in Task 22, which is what makes re-enqueueing a no-op. */
  jobKey: string;
}

export function jobKeyFor(captureId: string, job: JobName): string {
  return `${captureId}:${job}`;
}

/**
 * Which jobs a finished capture needs (03 §4, Task 22's fan-out).
 *
 * `generate-thumbnail` is ALWAYS queued, even when the device sent a `thumb`.
 * The camera's THUMB.JPG is its own 288 px gallery tile, made for a 208 px
 * well on an 800x480 panel; on a phone the feed tile is the full width at
 * 2-3x DPR, and the same file blown up to 1170 device pixels was the "horrid
 * quality" the roll was judged by. The device thumb still has a job: it is on
 * the wire seconds before the worker's, so the tile is a picture at once. The
 * worker's 720 px WebP then lands on the same `(capture, thumb, NULL)` row
 * (`publishDerived` upserts on the unique constraint) and every later read
 * gets the good one. The 7 kB device object stays in the bucket under its
 * upload key; nothing references it after the upsert. A role that is
 * genuinely better from the device (`kino-still`, `wiggle-webp`) is still
 * skipped, and `render-wiggle-mp4` / `render-contact-sheet` are absent on
 * purpose — Task 22 enqueues those lazily, on first request, to keep the
 * party-time queue short.
 */
export function plannedJobs(mode: string, uploadedRoles: ReadonlySet<string>): JobName[] {
  const jobs: JobName[] = ['extract-metadata', 'generate-thumbnail'];
  if (!uploadedRoles.has('kino-still')) jobs.push('generate-gallery-still');
  if (mode === 'wiggle' && !uploadedRoles.has('wiggle-webp')) jobs.push('render-wiggle-webp');
  return jobs;
}

/** A job this call newly queued, ready to be handed to BullMQ. */
export interface QueuedJob {
  name: JobName;
  payload: JobPayload;
}

/**
 * Writes the `queued` rows and says which of them are *this* call's to submit.
 *
 * Two layers, deliberately, and in this order:
 *
 * 1. **The row is the dedupe.** The partial unique index
 *    `processing_events_capture_job_queued` allows one `queued` row per
 *    `(capture, job)`, so calling capture-complete twice — or twice at once —
 *    cannot double the work. Insert-and-let-the-index-decide, **not**
 *    SELECT-then-insert: a pre-check is exactly what the rest of this pipeline
 *    refuses to do, because two concurrent completes would both find nothing and
 *    both insert. `RETURNING` is then the honest answer to "what did this call
 *    actually queue?" — the rows the index let through, and no others.
 * 2. **The jobKey is the second dedupe.** BullMQ keeps one job per `jobId`, so
 *    even a caller that submitted the same key twice would add one job. The two
 *    layers agree rather than overlap: the row is durable and survives Redis,
 *    the jobId is what stops a duplicate reaching a handler.
 *
 * Submitting is the caller's job (`src/routes/device-captures.ts`), not this
 * function's: what happens when the queue is unreachable — fail the device's
 * request, or log and carry on — is a decision for the route that knows the row
 * is already committed.
 */
export async function enqueueProcessingJobs(
  db: KinoDatabase,
  captureId: string,
  jobs: readonly JobName[],
): Promise<QueuedJob[]> {
  if (jobs.length === 0) return [];

  const inserted = await db
    .insert(processingEvents)
    .values(
      jobs.map((job) => ({
        id: newId('pev'),
        captureId,
        job,
        status: 'queued',
      })),
    )
    // Bare, with no inference target: the index is partial, so inferring it
    // would mean repeating its predicate here — a second copy of the rule that
    // could drift from the schema's.
    .onConflictDoNothing()
    .returning({ job: processingEvents.job });

  const queued = new Set(inserted.map((row) => row.job));
  return jobs
    .filter((job) => queued.has(job))
    .map((job) => ({
      name: job,
      payload: { captureId, jobKey: jobKeyFor(captureId, job) },
    }));
}
