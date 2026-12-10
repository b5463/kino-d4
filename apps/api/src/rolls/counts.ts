import { and, eq, isNull, notInArray, sql } from 'drizzle-orm';
import type { KinoDatabase } from '../plugins/db';
import { captures } from '../db/schema';
import { type ConvergeFailureLog, convergeRoll, NO_LOG } from '../captures/converge';
import { SETTLED_CAPTURE_STATUSES } from '../captures/status';

/* ----------------------------------------------------------------- counts -- */

/** The three numbers the host dashboard shows above the feed (03 §10). */
export interface RollCaptureCounts {
  captures: number;
  pending: number;
  hidden: number;
}

/**
 * One query, three counts. `deleted_at` is respected everywhere: a deleted
 * capture is in its trash grace period (03 §11) and is not part of any count.
 *
 * Hidden captures still count as captures — hide is not delete, and a host who
 * hid a photo has not lost it.
 */
export async function rollCaptureCounts(
  db: KinoDatabase,
  rollId: string,
  log: ConvergeFailureLog = NO_LOG,
): Promise<RollCaptureCounts> {
  // The Pending number is a claim about the present, so the rows it counts have
  // to be brought up to date before they are counted. Without this the dashboard
  // reports every processed capture as still pending, forever.
  await convergeRoll(db, rollId, log);

  const [row] = await db
    .select({
      captures: sql<string>`count(*)`,
      pending: sql<string>`count(*) filter (where ${notInArray(captures.status, [...SETTLED_CAPTURE_STATUSES])})`,
      hidden: sql<string>`count(*) filter (where not ${captures.visible})`,
    })
    .from(captures)
    .where(and(eq(captures.rollId, rollId), isNull(captures.deletedAt)));

  return {
    captures: Number(row?.captures ?? 0),
    pending: Number(row?.pending ?? 0),
    hidden: Number(row?.hidden ?? 0),
  };
}

/** What a guest is told the roll holds: visible, undeleted captures. */
export async function visibleCaptureCount(db: KinoDatabase, rollId: string): Promise<number> {
  const [row] = await db
    .select({ total: sql<string>`count(*)` })
    .from(captures)
    .where(
      and(eq(captures.rollId, rollId), isNull(captures.deletedAt), eq(captures.visible, true)),
    );
  return Number(row?.total ?? 0);
}
