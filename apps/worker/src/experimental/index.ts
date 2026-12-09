import type { JobHandler, JobName } from '../jobs/types';
import { aiEnhanceHandler } from './aiEnhance';
import { renderContactSheet } from './contactSheet';
import { generateRecap } from './recap';

/**
 * Quarantined job handlers. Nothing in this folder runs in production.
 *
 * Each name below is in `JOB_NAMES` (the API mirrors that list) and has no
 * producer: no route in apps/api and no script in infra/scripts enqueues it.
 * `main.ts` does not register these, so a job enqueued under one of them fails
 * with "no handler registered" (queue.ts) instead of being reported done.
 *
 * To turn one on:
 * 1. Add the producer in the API: the route that inserts the job's row and
 *    enqueues the job. `render-contact-sheet` and `ai-enhance` are capture jobs
 *    (`enqueueProcessingJobs`, a `processing_events` row). `generate-recap` is a
 *    roll job: a `recap_jobs` row and the key `<rowId>:generate-recap`, the same
 *    shape as the export route.
 * 2. Move its entry from here to `IMAGE_HANDLERS` or `ROLL_HANDLERS` in
 *    `jobs/index.ts`, and the module back under `jobs/`.
 *
 * The suites still run this code (tests/recap.test.ts, aiPlan, aiDecision,
 * imageJobs), so it keeps compiling and passing while it waits.
 *
 * Left live on purpose: the `recap_jobs` table, its pass in
 * `jobs/purgeDerivatives.ts` (deletes recap MP4s a database may already hold)
 * and its entry in `jobs/outsideFailure.ts` (fails the row of a recap job that
 * finds no handler).
 */
export const EXPERIMENTAL_HANDLERS: Readonly<Partial<Record<JobName, JobHandler>>> = {
  'render-contact-sheet': renderContactSheet,
  'generate-recap': generateRecap,
  'ai-enhance': aiEnhanceHandler,
};
