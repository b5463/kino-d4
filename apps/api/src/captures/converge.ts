import { and, desc, eq, inArray, isNull, notInArray, sql } from 'drizzle-orm';
import type { KinoDatabase, KinoTransaction } from '../plugins/db';
import { assets, captures, processingEvents } from '../db/schema';
import {
  type AssetState,
  type CaptureStatus,
  isSettledCaptureStatus,
  nextCaptureStatus,
  SETTLED_CAPTURE_STATUSES,
} from './status';

/**
 * Where each of a capture's jobs has got to — one row per job, the newest.
 *
 * `processing_events` is an **append-only log** (Task 22): a worker adds
 * `running`, then `done` or `failed`, and it never touches the `queued` row the
 * enqueue wrote. It cannot: the partial unique index over `status = 'queued'` is
 * what makes a second capture-complete a no-op, and clearing that row would
 * re-arm the enqueue.
 *
 * So the log has to be read as a log. "Have the jobs finished?" asked of *all*
 * the rows is `every(status === 'done')` over a set that still contains the
 * queued row — an answer that is `false` for every capture forever, which would
 * strand every capture in `processing`. Asked of each job's latest row, it is
 * the question that was meant.
 *
 * `DISTINCT ON` with the job first in the `ORDER BY` is PostgreSQL's one-pass
 * form of that: pick the first row per job, having ordered the rows so the
 * newest comes first. The tiebreaks after `at` matter because a worker can write
 * two rows inside one transaction, where `now()` is identical for both:
 * lifecycle order decides first (a `done` beats the `running` it followed), and
 * the id is a last resort so the read is total rather than arbitrary.
 *
 * The rank knows Task 23's two statuses as well. `abandoned` outranks
 * everything, because a job with no attempts left is over whatever else was
 * written in the same instant; `superseded` — the retired `queued` row, see
 * `markJobAbandoned` in the worker — ranks below `queued` so that it can never
 * be mistaken for a live enqueue.
 */
async function latestJobStatuses(
  db: KinoDatabase | KinoTransaction,
  captureId: string,
): Promise<{ job: string; status: string }[]> {
  const lifecycleRank = sql`case ${processingEvents.status}
      when 'superseded' then 0
      when 'queued' then 1
      when 'running' then 2
      when 'failed' then 3
      when 'done' then 4
      when 'abandoned' then 5
      else -1
    end`;

  return db
    .selectDistinctOn([processingEvents.job], {
      job: processingEvents.job,
      status: processingEvents.status,
    })
    .from(processingEvents)
    .where(eq(processingEvents.captureId, captureId))
    .orderBy(
      processingEvents.job,
      desc(processingEvents.at),
      desc(lifecycleRank),
      desc(processingEvents.id),
    );
}

/**
 * Re-derives a capture's status from what is actually in the tables and stores
 * it. A recompute, not a transition: the status column is a cache of the asset
 * rows, so rebuilding it can never disagree with them.
 *
 * Job state comes from `processing_events`, which is what makes `processing`
 * survive a later recompute triggered by a worker's own asset row.
 *
 * A job whose latest row is `failed` counts as neither queued-and-finished nor
 * done, so the capture stays `processing` — honest, because BullMQ still has
 * retries left and a `failed` row is one attempt, not a verdict.
 *
 * An `abandoned` row *is* the verdict: the worker writes it when the attempts run
 * out (see `markJobAbandoned`). Those jobs count as finished — otherwise the
 * capture sits in `processing` for the rest of time, which is board issue #8 —
 * and they count as lost, which is what turns the answer into `partial` rather
 * than `ready`. `partial` is right even when every asset row is intact: the
 * platform owes this capture a derivative it is never going to produce.
 *
 * ## One transaction, and a guarded write
 *
 * The two reads and the UPDATE run in a single transaction, on a single pooled
 * connection. They used to run under one `Promise.all`, which took **two**
 * connections and therefore two independent snapshots: a recompute could read
 * the job rows after a worker's commit and the asset rows before it, decide
 * "jobs finished, nothing pending", and store `ready` — a settled status no
 * later read revisits, so the pending asset was stranded for good. One
 * transaction removes the two-snapshot half of that; the `jobsQueued` branch of
 * `nextCaptureStatus` removes the outcome.
 *
 * The write then carries `WHERE status = <the status this call read>`. Two
 * recomputes of one capture race routinely — a device's asset-complete and a
 * guest's feed read land within milliseconds of each other — and the guard is
 * what makes the loser a **no-op** rather than an overwrite computed from an
 * older snapshot. No row back means somebody else already moved it, and the
 * value that won is what this returns, because that is what the next reader
 * sees.
 */
export async function recomputeCaptureStatus(
  db: KinoDatabase,
  captureId: string,
): Promise<CaptureStatus> {
  return db.transaction(async (tx) => {
    // The status the decision is made against, read first so the guard below
    // covers everything read after it.
    const [before] = await tx
      .select({ status: captures.status })
      .from(captures)
      .where(eq(captures.id, captureId))
      .limit(1);
    if (before === undefined) {
      throw new Error('recomputed the status of a capture that is not there');
    }

    const assetRows = await tx
      .select({ role: assets.role, status: assets.status })
      .from(assets)
      .where(eq(assets.captureId, captureId));
    const jobRows = await latestJobStatuses(tx, captureId);

    const jobsQueued = jobRows.length > 0;
    // Settled either way: `done` succeeded, `abandoned` will not be tried again.
    const jobsDone =
      jobsQueued && jobRows.every((job) => job.status === 'done' || job.status === 'abandoned');
    const jobsLost = jobRows.some((job) => job.status === 'abandoned');
    const status = nextCaptureStatus(assetRows, jobsDone, jobsQueued, jobsLost);

    const written = await tx
      .update(captures)
      .set({ status })
      .where(and(eq(captures.id, captureId), eq(captures.status, before.status)))
      .returning({ status: captures.status });
    if (written.length > 0) return status;

    // Lost the race. Report what the winner stored rather than what this call
    // computed from a snapshot that is now one commit behind.
    const [after] = await tx
      .select({ status: captures.status })
      .from(captures)
      .where(eq(captures.id, captureId))
      .limit(1);
    return (after?.status ?? before.status) as CaptureStatus;
  });
}

/* --------------------------------------------------- convergence on read -- */

/**
 * How a converge failure is reported. The route passes `app.log.warn`; the
 * default swallows, because the *reader* has already decided the request
 * survives either way and a module with no logger of its own should not invent
 * one.
 */
export type ConvergeFailureLog = (err: unknown, captureId: string) => void;

export const NO_LOG: ConvergeFailureLog = () => {};

/**
 * One capture's recompute, with the stored status as the answer if it fails.
 *
 * This is what lets a read write at all without becoming able to fail. Before
 * convergence existed the feed was a pure read that could not 500 on a lock
 * timeout, a transient pool error or a read-only connection; keeping that
 * property means a rejected recompute degrades to the value already stored, which
 * is stale rather than wrong. A stale tile beats a broken gallery, and the next
 * read tries again.
 */
async function convergeRow(
  db: KinoDatabase,
  row: CaptureStatusRow,
  log: ConvergeFailureLog,
): Promise<string> {
  try {
    return await recomputeCaptureStatus(db, row.id);
  } catch (err) {
    log(err, row.id);
    return row.status;
  }
}

/**
 * The status a reader should report for a capture, recomputing it first if it
 * has not settled yet.
 *
 * ### Why a read has to do this
 *
 * `recomputeCaptureStatus` is the API's only writer of `captures.status`, and it
 * is called from the three device endpoints: capture-complete, asset-init and
 * asset-complete. Capture-complete runs *before* the derivative jobs execute, so
 * the status it stores is `processing` — and nothing at all runs after a job
 * finishes. The worker cannot call this module (05 §11 keeps the API out of the
 * worker, and a second copy of the ladder in the worker would drift from this
 * one), so without convergence here a fully processed capture keeps a stored
 * `processing` forever, and 03 §10's Pending number never reaches zero.
 *
 * So the *read* closes the loop. The stored column stays a cache of the rows,
 * this stays the only place that derives it, and a reader that would otherwise
 * hand out a stale cache refreshes it instead.
 *
 * ### Why no event is published when a read changes the status
 *
 * There is nothing new to tell anyone. The worker already publishes
 * `processing.completed` per role as each job lands, and 05 §10 has the PWA
 * refetching the capture on that event — that refetch *is* the read that
 * converges the status, so the client learns the new value in the response it
 * asked for. An extra `capture.updated` here would be a second notification for
 * one change, and the read that answered it would arrive after the client
 * already had the answer. Do not add one.
 *
 * ### Why only non-terminal captures
 *
 * A settled status (`ready`, `partial`, `failed`) is the end of the ladder: no
 * later row can move it, so recomputing it can only cost two queries and a write
 * to reach the value already stored. Skipping them is what keeps a page of a
 * finished roll exactly as cheap as it was before this existed, and bounds the
 * extra work by the number of *unsettled* captures on the page.
 *
 * The corollary is a trap for a future caller: a job enqueued *lazily* against an
 * already-terminal capture will never be picked up by a read, because reads skip
 * terminal rows. Whoever adds such a site must call `recomputeCaptureStatus`
 * right after the enqueue: the `queued` row moves the capture back to
 * `processing`, which is non-terminal, and from there the ordinary read-time
 * convergence settles it again when the job lands or is abandoned. The two sites
 * that exist — the guest render request (`guest-captures.ts`) and the host's
 * playback PATCH (`host-captures.ts`) — both do this.
 */
export async function convergeCaptureStatus(
  db: KinoDatabase,
  captureId: string,
  storedStatus: string,
  log: ConvergeFailureLog = NO_LOG,
): Promise<string> {
  if (isSettledCaptureStatus(storedStatus)) return storedStatus;
  return convergeRow(db, { id: captureId, status: storedStatus }, log);
}

/** A row a page reader has already selected: enough to decide and to report. */
export interface CaptureStatusRow {
  id: string;
  status: string;
}

/** Ids per set-based recompute; keeps each statement far below the bind limit. */
const CONVERGE_CHUNK = 500;

/**
 * `convergeCaptureStatus` for a page, as a lookup of the ids that changed hands.
 *
 * Set-based: every unsettled row of the page is recomputed by the same three
 * statements (its assets, its jobs' latest states, one guarded UPDATE) whatever
 * their number. It used to be one four-statement transaction per unsettled
 * capture, three at a time against a pool of ten, on every feed page and for the
 * whole roll on every dashboard read.
 *
 * One transaction per chunk, on one connection. The UPDATE only lands on a row
 * that still holds the status the page read, the same compare-and-set
 * `recomputeCaptureStatus` makes, so a concurrent writer wins and its value is
 * what gets reported.
 *
 * Returns only the ids it visited. A caller keeps its own row's status for
 * everything absent from the map, which is how the settled rows stay untouched
 * rather than being re-derived into the same value. A row whose recompute failed
 * is present, mapped to the status it already had.
 */
export async function convergeCaptureStatuses(
  db: KinoDatabase,
  rows: readonly CaptureStatusRow[],
  log: ConvergeFailureLog = NO_LOG,
): Promise<Map<string, string>> {
  const unsettled = rows.filter((row) => !isSettledCaptureStatus(row.status));
  const converged = new Map<string, string>();

  for (let start = 0; start < unsettled.length; start += CONVERGE_CHUNK) {
    const chunk = unsettled.slice(start, start + CONVERGE_CHUNK);
    try {
      for (const [id, status] of await recomputeCaptureStatuses(db, chunk)) {
        converged.set(id, status);
      }
    } catch {
      // The set statement fails as a whole when one row cannot be written.
      // Fall back to one row at a time, so the failure stays with the row
      // that caused it and its neighbours still converge.
      for (const row of chunk) converged.set(row.id, await convergeRow(db, row, log));
    }
  }
  return converged;
}

/** The set form of `recomputeCaptureStatus`: same decision, three statements. */
async function recomputeCaptureStatuses(
  db: KinoDatabase,
  rows: readonly CaptureStatusRow[],
): Promise<Map<string, string>> {
  const ids = rows.map((row) => row.id);

  const lifecycleRank = sql`case ${processingEvents.status}
      when 'superseded' then 0
      when 'queued' then 1
      when 'running' then 2
      when 'failed' then 3
      when 'done' then 4
      when 'abandoned' then 5
      else -1
    end`;

  // One transaction for the page: one pooled connection, assets read before
  // jobs as `recomputeCaptureStatus` does. Two parallel reads took two
  // connections and two snapshots, the half-read its note describes.
  return db.transaction(async (tx) => {
    const assetRows = await tx
      .select({ captureId: assets.captureId, role: assets.role, status: assets.status })
      .from(assets)
      .where(inArray(assets.captureId, ids));
    // Same ordering as `latestJobStatuses`, per capture.
    const jobRows = await tx
      .selectDistinctOn([processingEvents.captureId, processingEvents.job], {
        captureId: processingEvents.captureId,
        status: processingEvents.status,
      })
      .from(processingEvents)
      .where(inArray(processingEvents.captureId, ids))
      .orderBy(
        processingEvents.captureId,
        processingEvents.job,
        desc(processingEvents.at),
        desc(lifecycleRank),
        desc(processingEvents.id),
      );

    const assetsOf = new Map<string, AssetState[]>();
    for (const row of assetRows) {
      const list = assetsOf.get(row.captureId) ?? [];
      list.push({ role: row.role, status: row.status });
      assetsOf.set(row.captureId, list);
    }
    const jobsOf = new Map<string, string[]>();
    for (const row of jobRows) {
      if (row.captureId === null) continue;
      const list = jobsOf.get(row.captureId) ?? [];
      list.push(row.status);
      jobsOf.set(row.captureId, list);
    }

    const result = new Map<string, string>();
    const changed: { id: string; from: string; to: string }[] = [];
    for (const row of rows) {
      const jobs = jobsOf.get(row.id) ?? [];
      const jobsQueued = jobs.length > 0;
      const jobsDone =
        jobsQueued && jobs.every((status) => status === 'done' || status === 'abandoned');
      const jobsLost = jobs.some((status) => status === 'abandoned');
      const next = nextCaptureStatus(assetsOf.get(row.id) ?? [], jobsDone, jobsQueued, jobsLost);
      result.set(row.id, next);
      if (next !== row.status) changed.push({ id: row.id, from: row.status, to: next });
    }
    if (changed.length === 0) return result;

    // Guarded like the single form: a row lands only if it still holds the
    // status the page read.
    const decisions = sql.join(
      changed.map((change) => sql`(${change.id}, ${change.from}, ${change.to})`),
      sql`, `,
    );
    const written = await tx.execute<{ id: string }>(sql`
      update ${captures} set "status" = decided.next
      from (values ${decisions}) as decided(id, prev, next)
      where ${captures.id} = decided.id and ${captures.status} = decided.prev
      returning ${captures.id} as id`);
    const landed = new Set(Array.from(written, (row) => row.id));

    // Somebody else moved these between the read and the write. Theirs is the
    // newer value, so report it.
    const lost = changed.filter((change) => !landed.has(change.id)).map((change) => change.id);
    if (lost.length > 0) {
      const current = await tx
        .select({ id: captures.id, status: captures.status })
        .from(captures)
        .where(inArray(captures.id, lost));
      for (const row of current) result.set(row.id, row.status);
    }
    return result;
  });
}

/**
 * Converges every unsettled capture of a roll, so a count taken straight
 * afterwards is counting current values.
 *
 * The roll's unsettled captures *are* its Pending set (03 §10), so this is not
 * extra work bolted onto the dashboard — it is the work the number requires. A
 * roll whose captures have all settled reads one cheap index scan and writes
 * nothing.
 *
 * Deleted captures are skipped because no count includes them.
 *
 * Set-based like the page form, in chunks of `CONVERGE_CHUNK`: a roll is not a
 * page, so this set has no `limit` above it.
 *
 * Failures are absorbed per capture. The dashboard's job is to render three
 * numbers, and numbers computed from rows one of which could not be refreshed are
 * worth more than a 500 - the Pending count is one capture behind until the next
 * render.
 */
export async function convergeRoll(
  db: KinoDatabase,
  rollId: string,
  log: ConvergeFailureLog,
): Promise<void> {
  const unsettled = await db
    .select({ id: captures.id, status: captures.status })
    .from(captures)
    .where(
      and(
        eq(captures.rollId, rollId),
        isNull(captures.deletedAt),
        notInArray(captures.status, [...SETTLED_CAPTURE_STATUSES]),
      ),
    );
  await convergeCaptureStatuses(db, unsettled, log);
}
