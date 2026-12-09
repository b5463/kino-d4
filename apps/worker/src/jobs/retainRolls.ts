import { sql } from 'drizzle-orm';
import { auditEvents } from '../db/schema';
import { newId } from '../ids';
import type { WorkerDatabase } from './types';

/**
 * Roll retention: the opt-in first pass of `purge-trash`.
 *
 * Off unless `ROLL_RETENTION_DAYS` is set (config.ts). With N days set, every
 * capture of a roll that is `closed` or `archived` and whose `closed_at` is more
 * than N days old is moved to the trash: `deleted_at = now()` where it was null.
 * Nothing is erased here. The trash purge erases a capture `TRASH_GRACE_DAYS`
 * after `deleted_at`, so the bytes go N + 7 days after the roll closed and a
 * host can restore inside those 7 days.
 *
 * Never touched: a roll in any other status however old, a closed roll with no
 * `closed_at`, and a capture already in the trash (its `deleted_at` is the
 * clock its grace period runs from).
 *
 * Raw SQL: `rolls.status` and `rolls.closed_at` are not in this workspace's
 * schema mirror, and the statement is one update keyed on a subquery.
 */

/** The audit action written once per roll per run; `target` is the capture count. */
export const ROLL_RETENTION_AUDIT_ACTION = 'roll.retention-expired';

/** Captures one run may trash. The rest go on the next daily run. */
export const ROLL_RETENTION_MAX_PER_RUN = 5_000;

export interface RollRetentionResult {
  /** Rolls that had at least one capture trashed this run. */
  rolls: number;
  captures: number;
}

interface TrashedRoll {
  roll_id: string;
  n: number;
  [column: string]: unknown;
}

/**
 * Trashes up to `limit` captures, oldest closed roll first, and audits each roll.
 *
 * One statement picks and updates, so the lock is held for one bounded update.
 * Both lock clauses skip: a capture or roll row another transaction holds
 * (a host restoring, reopening or clearing right now) is left for tomorrow, and
 * this pass never waits on the API. A roll reopened while the statement runs is
 * re-checked under its lock and drops out.
 *
 * PostgreSQL's clock decides the cutoff, the same as the trash purge.
 *
 * `rollId` narrows the pass to one roll, as it does for the other passes.
 */
export async function expireClosedRolls(
  db: WorkerDatabase,
  days: number,
  limit: number = ROLL_RETENTION_MAX_PER_RUN,
  rollId: string | null = null,
): Promise<RollRetentionResult> {
  // 0 is "keep forever". Anything else that is not a whole day count is a
  // caller bug, and trashing on a bad number is the wrong way to find it.
  if (days === 0 || limit < 1) return { rolls: 0, captures: 0 };
  if (!Number.isInteger(days) || days < 0) {
    throw new Error(`roll retention needs a whole number of days, got ${String(days)}`);
  }

  return db.transaction(async (tx) => {
    const rows = await tx.execute<TrashedRoll>(sql`
      with picked as (
        select c.id
          from captures c
          join rolls r on r.id = c.roll_id
         where r.status in ('closed', 'archived')
           and r.closed_at is not null
           and r.closed_at < now() - (${days} * interval '1 day')
           and c.deleted_at is null
           ${rollId === null ? sql`` : sql`and r.id = ${rollId}`}
         order by r.closed_at asc, r.id asc, c.id asc
         limit ${limit}
           for update of c skip locked
           for share of r skip locked
      ), trashed as (
        update captures c
           set deleted_at = now()
          from picked
         where c.id = picked.id
           and c.deleted_at is null
        returning c.roll_id
      )
      select roll_id, count(*)::int as n from trashed group by roll_id
    `);
    const trashed = Array.from(rows);
    if (trashed.length === 0) return { rolls: 0, captures: 0 };

    // Same transaction as the update: the trail cannot claim a pass that
    // rolled back, or miss one that committed.
    await tx.insert(auditEvents).values(
      trashed.map((row) => ({
        id: newId('aud'),
        rollId: row.roll_id,
        actor: 'system',
        action: ROLL_RETENTION_AUDIT_ACTION,
        target: String(row.n),
      })),
    );

    return {
      rolls: trashed.length,
      captures: trashed.reduce((sum, row) => sum + Number(row.n), 0),
    };
  });
}
