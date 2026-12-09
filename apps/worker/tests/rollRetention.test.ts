import { randomBytes, randomUUID } from 'node:crypto';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { sql } from 'drizzle-orm';
import { loadWorkerConfig } from '../src/config';
import { createJobRuntime, type JobRuntime } from '../src/context';
import { purgeTrash, runPurge, TRASH_GRACE_DAYS } from '../src/jobs/purgeTrash';
import {
  expireClosedRolls,
  ROLL_RETENTION_AUDIT_ACTION,
  ROLL_RETENTION_MAX_PER_RUN,
} from '../src/jobs/retainRolls';
import type { MediaEraser } from '../src/storage/eraser';

/**
 * The opt-in roll retention pass, against the real dev database:
 *
 *   docker compose -f infra/docker-compose.dev.yml up -d
 *   npm run db:migrate -w @kino/api
 *
 * The rule is one SQL statement, so it is tested where the statement runs. The
 * decisions around it (off by default, config parsing, a failed pass) are in
 * `retention.test.ts`, which needs no database.
 *
 * The unscoped runs use a retention of FAR days and fixtures closed even longer
 * ago. No real roll closed 500 years ago, so a run that names no roll still
 * touches nothing but this file's rows.
 */
const RUN = randomBytes(4).toString('hex');
const FAR = 200_000;

let runtime: JobRuntime;

const deviceId = `dev_rret_${RUN}`;
const rollIds: string[] = [];

/** Fails the test if the pass ever reaches storage: retention only marks rows. */
const noEraser: MediaEraser = {
  eraseCapture: async (): Promise<number> => {
    throw new Error('the retention pass must not erase anything');
  },
  close: (): void => {},
};

async function newRoll(
  name: string,
  status: string,
  closedDaysAgo: number | null,
): Promise<string> {
  const rollId = `roll_rret_${RUN}_${name}`;
  await runtime.ctx.db.execute(sql`
    insert into rolls (id, slug, title, host_token_hash, created_by_device_id, status, closed_at)
    values (${rollId}, ${`RR${String(rollIds.length)}${RUN.toUpperCase()}`}, ${`Retention ${name}`},
            ${`hash_${RUN}_${name}`}, ${deviceId}, ${status},
            ${closedDaysAgo === null ? null : sql`now() - (${closedDaysAgo} * interval '1 day')`})
  `);
  rollIds.push(rollId);
  return rollId;
}

/** `trashedDaysAgo` puts the capture in the trash already. */
async function newCapture(rollId: string, name: string, trashedDaysAgo: number | null = null): Promise<string> {
  const captureId = `cap_rret_${RUN}_${name}`;
  await runtime.ctx.db.execute(sql`
    insert into captures
      (id, capture_uuid, roll_id, device_id, mode, captured_at, frame_count, resolution, status,
       deleted_at)
    values
      (${captureId}, ${randomUUID()}, ${rollId}, ${deviceId}, 'wiggle', now(), 4, '1600x1200', 'ready',
       ${trashedDaysAgo === null ? null : sql`now() - (${trashedDaysAgo} * interval '1 day')`})
  `);
  return captureId;
}

/** Capture id -> whether it is in the trash, and for how many whole days. */
async function trashState(rollId: string): Promise<Record<string, number | null>> {
  const rows = await runtime.ctx.db.execute<{ id: string; days: number | null }>(sql`
    select id, floor(extract(epoch from now() - deleted_at) / 86400)::int as days
      from captures where roll_id = ${rollId} order by id
  `);
  return Object.fromEntries(Array.from(rows).map((row) => [row.id, row.days]));
}

async function auditTargets(rollId: string): Promise<string[]> {
  const rows = await runtime.ctx.db.execute<{ actor: string; target: string | null }>(sql`
    select actor, target from audit_events
     where roll_id = ${rollId} and action = ${ROLL_RETENTION_AUDIT_ACTION}
     order by at, id
  `);
  return Array.from(rows).map((row) => `${row.actor}:${row.target ?? ''}`);
}

beforeAll(async () => {
  runtime = createJobRuntime(loadWorkerConfig());
  await runtime.ctx.db.execute(sql`
    insert into devices (id, serial, product, hardware_revision, token_hash)
    values (${deviceId}, ${`KD4-RRET-${RUN}`}, 'KINO D4', 'v1', ${`hash_${RUN}`})
  `);
});

afterAll(async () => {
  for (const rollId of rollIds) {
    await runtime.ctx.db.execute(sql`delete from audit_events where roll_id = ${rollId}`);
    await runtime.ctx.db.execute(sql`delete from captures where roll_id = ${rollId}`);
    await runtime.ctx.db.execute(sql`delete from rolls where id = ${rollId}`);
  }
  await runtime.ctx.db.execute(sql`delete from devices where id = ${deviceId}`);
  await runtime.close();
});

describe('roll retention through purge-trash', () => {
  it('is off by default: a long-closed roll keeps every capture', async () => {
    const rollId = await newRoll('off', 'closed', 400);
    const captureId = await newCapture(rollId, 'off_1');

    const result = await runPurge(noEraser, runtime.ctx, rollId);
    await purgeTrash(noEraser)({ rollId, jobKey: 'system:purge-trash' }, runtime.ctx);

    expect(result.retention).toEqual({ rolls: 0, captures: 0 });
    expect(await trashState(rollId)).toEqual({ [captureId]: null });
    expect(await auditTargets(rollId)).toEqual([]);
  });

  it('trashes a roll closed longer ago than the setting, and erases nothing that run', async () => {
    const rollId = await newRoll('on', 'closed', 31);
    const fresh = await newCapture(rollId, 'on_1');
    const other = await newCapture(rollId, 'on_2');
    // In the trash for three days already: its grace period must keep running
    // from then, not restart today.
    const already = await newCapture(rollId, 'on_trashed', 3);

    const result = await runPurge(noEraser, runtime.ctx, rollId, { rollRetentionDays: 30 });

    expect(result.retention).toEqual({ rolls: 1, captures: 2 });
    // `noEraser` throws, so a capture purged in the same run would be a failure.
    expect(result.captures).toBe(0);
    expect(result.failures).toBe(0);
    expect(await trashState(rollId)).toEqual({ [fresh]: 0, [other]: 0, [already]: 3 });
    expect(await auditTargets(rollId)).toEqual(['system:2']);
    expect(TRASH_GRACE_DAYS).toBe(7);

    // A second run finds nothing left to trash and writes no second audit row.
    const again = await runPurge(noEraser, runtime.ctx, rollId, { rollRetentionDays: 30 });
    expect(again.retention).toEqual({ rolls: 0, captures: 0 });
    expect(await auditTargets(rollId)).toEqual(['system:2']);
  });

  it('leaves a roll closed more recently than the setting', async () => {
    const rollId = await newRoll('recent', 'closed', 29);
    const captureId = await newCapture(rollId, 'recent_1');

    const result = await runPurge(noEraser, runtime.ctx, rollId, { rollRetentionDays: 30 });

    expect(result.retention).toEqual({ rolls: 0, captures: 0 });
    expect(await trashState(rollId)).toEqual({ [captureId]: null });
  });
});

describe('which rolls the retention pass selects', () => {
  it('takes closed and archived rolls past the cutoff, and no other', async () => {
    const closed = await newRoll('sel_closed', 'closed', FAR + 10);
    const archived = await newRoll('sel_archived', 'archived', FAR + 5);
    const recent = await newRoll('sel_recent', 'closed', FAR - 10);
    // Reopened: `closed_at` is still the old stamp, the status is what counts.
    const live = await newRoll('sel_live', 'live', FAR + 10);
    const draft = await newRoll('sel_draft', 'draft', FAR + 10);
    const trash = await newRoll('sel_trash', 'trash', FAR + 10);
    const undated = await newRoll('sel_undated', 'closed', null);

    const ids: Record<string, string> = {};
    for (const [name, rollId] of Object.entries({ closed, archived, recent, live, draft, trash, undated })) {
      ids[name] = await newCapture(rollId, `sel_${name}`);
    }

    // No roll named: the scheduled run's shape.
    const result = await expireClosedRolls(runtime.ctx.db, FAR);

    expect(result).toEqual({ rolls: 2, captures: 2 });
    expect(await trashState(closed)).toEqual({ [ids['closed'] ?? '']: 0 });
    expect(await trashState(archived)).toEqual({ [ids['archived'] ?? '']: 0 });
    for (const [name, rollId] of Object.entries({ recent, live, draft, trash, undated })) {
      expect(await trashState(rollId), name).toEqual({ [ids[name] ?? '']: null });
      expect(await auditTargets(rollId), name).toEqual([]);
    }
    expect(await auditTargets(closed)).toEqual(['system:1']);
    expect(await auditTargets(archived)).toEqual(['system:1']);
  });

  it('stops at the run bound, oldest closed roll first, and resumes on the next run', async () => {
    const older = await newRoll('cap_older', 'closed', FAR + 30);
    const newer = await newRoll('cap_newer', 'closed', FAR + 20);
    for (const n of [1, 2]) await newCapture(older, `cap_older_${String(n)}`);
    for (const n of [1, 2, 3]) await newCapture(newer, `cap_newer_${String(n)}`);
    const trashedIn = async (rollId: string): Promise<number> =>
      Object.values(await trashState(rollId)).filter((days) => days !== null).length;

    expect(await expireClosedRolls(runtime.ctx.db, FAR, 3)).toEqual({ rolls: 2, captures: 3 });
    expect(await trashedIn(older)).toBe(2);
    expect(await trashedIn(newer)).toBe(1);

    expect(await expireClosedRolls(runtime.ctx.db, FAR, 3)).toEqual({ rolls: 1, captures: 2 });
    expect(await trashedIn(newer)).toBe(3);
    expect(await expireClosedRolls(runtime.ctx.db, FAR, 3)).toEqual({ rolls: 0, captures: 0 });

    // One audit row per roll per run, each carrying that run's count.
    expect(await auditTargets(older)).toEqual(['system:2']);
    expect(await auditTargets(newer)).toEqual(['system:1', 'system:2']);
    expect(ROLL_RETENTION_MAX_PER_RUN).toBe(5_000);
  });

  it('skips a capture another transaction holds, without waiting', async () => {
    const rollId = await newRoll('locked', 'closed', FAR + 40);
    const held = await newCapture(rollId, 'locked_1');
    const free = await newCapture(rollId, 'locked_2');

    await runtime.ctx.db.transaction(async (tx) => {
      // A host restoring or moderating this capture right now.
      await tx.execute(sql`select id from captures where id = ${held} for update`);
      expect(await expireClosedRolls(runtime.ctx.db, FAR, 10, rollId)).toEqual({ rolls: 1, captures: 1 });
    });

    expect(await trashState(rollId)).toEqual({ [held]: null, [free]: 0 });
  });

  it('refuses a day count that is not a whole number', async () => {
    await expect(expireClosedRolls(runtime.ctx.db, 1.5)).rejects.toThrow(/whole number of days/);
    await expect(expireClosedRolls(runtime.ctx.db, -3)).rejects.toThrow(/whole number of days/);
    expect(await expireClosedRolls(runtime.ctx.db, 0)).toEqual({ rolls: 0, captures: 0 });
  });
});
