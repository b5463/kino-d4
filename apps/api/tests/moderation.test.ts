import { randomBytes, randomUUID } from 'node:crypto';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { and, eq, inArray, sql } from 'drizzle-orm';
import { DeleteObjectCommand, PutObjectCommand } from '@aws-sdk/client-s3';
import type { FastifyInstance } from 'fastify';
import { buildServer } from '../src/server';
import { loadConfig, type ApiConfig } from '../src/config';
import { newId } from '../src/ids';
import { derivedKey } from '../src/uploads/objectKeys';
import { readRollHistory } from '../src/events/publish';
import { touchRollViewer, VIEWER_STALE_MS } from '../src/events/viewers';
import {
  TRASH_GRACE_DAYS,
  setCaptureVisible,
  trashCapture,
} from '../src/captures/moderation';
import {
  EXPORT_JOB_NAME,
  EXPORT_URL_TTL_SECONDS,
  exportJobKey,
  exportObjectKey,
} from '../src/exports/exports';
import { createProcessingQueue, jobKeyToJobId } from '../src/queue/producer';
import * as schema from '../src/db/schema';

/**
 * Host moderation and roll export (Task 21), against the real database, real
 * Redis and real MinIO — same house rules as every other suite here:
 *
 *   docker compose -f infra/docker-compose.dev.yml up -d
 *   npm run db:migrate -w @kino/api
 *
 * Captures are inserted directly. What moderation changes is rows and what it
 * announces is Redis entries; driving four cameras through the upload pipeline
 * to produce a row this suite could write in one statement would test Task 18
 * again and this task not at all.
 */
const RUN = randomBytes(4).toString('hex');

const config: ApiConfig = loadConfig();
const app: FastifyInstance = buildServer(config);

/**
 * The same server with production's delivery mode.
 *
 * `OBJECT_DELIVERY=proxy` is what a deployment sets when storage is private —
 * `object-storage:9000` inside the Compose network, with no published port — so
 * a presigned export link resolves nowhere in the host's browser. Both servers
 * share one database and one bucket, so a roll created through `app` is the same
 * roll `proxyApp` serves.
 */
const proxyApp: FastifyInstance = buildServer({ ...config, OBJECT_DELIVERY: 'proxy' });

const REQUIRED_TABLES = ['captures', 'assets', 'rolls', 'export_jobs'];

const SERIAL = `KD4-T21-${RUN}`;

const createdRollIds: string[] = [];
const storedKeys: string[] = [];
/** Every export jobId this suite minted, for BullMQ teardown. */
const exportJobIds: string[] = [];

let device: { deviceId: string; deviceToken: string };

const bearer = (token: string): Record<string, string> => ({ authorization: `Bearer ${token}` });

interface CreatedRollResponse {
  rollId: string;
  slug: string;
  hostToken: string;
}

async function createRoll(title = `Moderation roll ${RUN}`): Promise<CreatedRollResponse> {
  const res = await app.inject({
    method: 'POST',
    url: '/api/host/rolls',
    payload: { title },
  });
  expect(res.statusCode).toBe(201);
  const created = res.json<CreatedRollResponse>();
  createdRollIds.push(created.rollId);
  return created;
}

async function insertCapture(
  rollId: string,
  fixture: { visible?: boolean; deletedAt?: Date | null; status?: string } = {},
): Promise<string> {
  const id = newId('cap');
  await app.db.insert(schema.captures).values({
    id,
    captureUuid: randomUUID(),
    rollId,
    deviceId: device.deviceId,
    mode: 'wiggle',
    capturedAt: new Date(),
    frameCount: 4,
    resolution: '1600x1200',
    status: fixture.status ?? 'ready',
    visible: fixture.visible ?? true,
    deletedAt: fixture.deletedAt ?? null,
  });
  return id;
}

/** One ready `thumb` asset, so a capture has something a guest could fetch. */
async function insertAsset(rollId: string, captureId: string): Promise<string> {
  const id = newId('asset');
  await app.db.insert(schema.assets).values({
    id,
    captureId,
    role: 'thumb',
    frameIndex: null,
    mime: 'image/webp',
    width: 480,
    height: 360,
    bytes: 1024,
    sha256: null,
    objectKey: derivedKey(rollId, captureId, 'thumb.webp'),
    status: 'ready',
  });
  return id;
}

/**
 * An asset row with a size on it, for the export estimate.
 *
 * The role is a parameter because `assets_capture_role_frame` is unique with
 * NULLS NOT DISTINCT: two `thumb` rows on one capture are a constraint
 * violation, not a second file.
 */
async function insertSizedAsset(
  rollId: string,
  captureId: string,
  fixture: { role: string; bytes: number; status?: string },
): Promise<string> {
  const id = newId('asset');
  await app.db.insert(schema.assets).values({
    id,
    captureId,
    role: fixture.role,
    frameIndex: null,
    mime: 'image/webp',
    width: 480,
    height: 360,
    bytes: fixture.bytes,
    sha256: null,
    objectKey: derivedKey(rollId, captureId, `${fixture.role}.webp`),
    status: fixture.status ?? 'ready',
  });
  return id;
}

interface FeedPage {
  items: { captureId: string }[];
}

async function feedIds(slug: string): Promise<string[]> {
  const res = await app.inject({ method: 'GET', url: `/api/rolls/${slug}/captures` });
  expect(res.statusCode).toBe(200);
  return res.json<FeedPage>().items.map((item) => item.captureId);
}

interface HostCaptureItem {
  captureId: string;
  visible: boolean;
  deletedAt: string | null;
  purgeAfter: string | null;
}

interface HostFeedPage {
  items: HostCaptureItem[];
  nextCursor: string | null;
  hasMore: boolean;
}

async function hostList(
  rollId: string,
  hostToken: string,
  query = '',
): Promise<HostFeedPage> {
  const res = await app.inject({
    method: 'GET',
    url: `/api/host/rolls/${rollId}/captures${query}`,
    headers: bearer(hostToken),
  });
  expect(res.statusCode).toBe(200);
  return res.json<HostFeedPage>();
}

async function auditActions(rollId: string): Promise<string[]> {
  const rows = await app.db
    .select({ action: schema.auditEvents.action, target: schema.auditEvents.target })
    .from(schema.auditEvents)
    .where(eq(schema.auditEvents.rollId, rollId))
    .orderBy(schema.auditEvents.at);
  return rows.map((row) => row.action);
}

async function auditRowsFor(rollId: string, action: string): Promise<{ target: string | null }[]> {
  return app.db
    .select({ target: schema.auditEvents.target })
    .from(schema.auditEvents)
    .where(and(eq(schema.auditEvents.rollId, rollId), eq(schema.auditEvents.action, action)));
}

/** Every event a roll has published, oldest first. */
async function publishedEvents(rollId: string): Promise<string[]> {
  const history = await readRollHistory(app.redis, rollId, '0-0');
  return history.map((entry) => entry.event.type);
}

async function captureRow(
  captureId: string,
): Promise<{ visible: boolean; deletedAt: Date | null } | undefined> {
  const [row] = await app.db
    .select({ visible: schema.captures.visible, deletedAt: schema.captures.deletedAt })
    .from(schema.captures)
    .where(eq(schema.captures.id, captureId));
  return row;
}

let migrated = false;

async function assertMigrated(): Promise<void> {
  const rows = await app.db.execute<{ table_name: string }>(sql`
    select table_name
      from information_schema.tables
     where table_schema = 'public'
       and table_name in ('captures', 'assets', 'rolls', 'export_jobs')
  `);

  const present = new Set(Array.from(rows).map((row) => row.table_name));
  const missing = REQUIRED_TABLES.filter((table) => !present.has(table));
  if (missing.length > 0) {
    throw new Error(
      `Database is not migrated: missing table(s) ${missing.join(', ')}. ` +
        'Run `npm run db:migrate -w @kino/api` against DATABASE_URL and re-run the tests.',
    );
  }
  migrated = true;
}

beforeAll(async () => {
  await app.ready();
  await proxyApp.ready();
  await assertMigrated();

  const res = await app.inject({
    method: 'POST',
    url: '/api/studio/devices/register',
    headers: { authorization: `Bearer ${app.config.PROVISIONING_TOKEN}` },
    payload: { serial: SERIAL, product: 'KINO D4', hardwareRevision: 'v1' },
  });
  expect(res.statusCode).toBe(200);
  device = res.json<{ deviceId: string; deviceToken: string }>();
}, 60_000);

afterAll(async () => {
  if (migrated && createdRollIds.length > 0) {
    const captureRows = await app.db
      .select({ id: schema.captures.id })
      .from(schema.captures)
      .where(inArray(schema.captures.rollId, createdRollIds));
    const captureIds = captureRows.map((row) => row.id);

    await Promise.all(
      storedKeys.map(async (Key) => {
        try {
          await app.s3.send(new DeleteObjectCommand({ Bucket: config.S3_BUCKET, Key }));
        } catch {
          /* a leftover test object costs a few KB; a failed teardown costs the suite */
        }
      }),
    );

    if (captureIds.length > 0) {
      await app.db.delete(schema.assets).where(inArray(schema.assets.captureId, captureIds));
      await app.db.delete(schema.captures).where(inArray(schema.captures.id, captureIds));
    }
    await app.db.delete(schema.exportJobs).where(inArray(schema.exportJobs.rollId, createdRollIds));
    await app.db
      .delete(schema.auditEvents)
      .where(inArray(schema.auditEvents.rollId, createdRollIds));
    await app.db.delete(schema.rollDevices).where(inArray(schema.rollDevices.rollId, createdRollIds));
    await app.db.delete(schema.rolls).where(inArray(schema.rolls.id, createdRollIds));

    await app.redis.del(
      ...createdRollIds.flatMap((id) => [
        `roll:${id}:stream`,
        `roll:${id}:events`,
        `roll:${id}:viewers`,
      ]),
    );
  }
  if (migrated) {
    await app.db.delete(schema.devices).where(eq(schema.devices.serial, SERIAL));
  }

  if (exportJobIds.length > 0) {
    const queue = createProcessingQueue(config);
    try {
      await Promise.all(
        exportJobIds.map(async (jobId) => {
          try {
            await queue.remove(jobKeyToJobId(exportJobKey(jobId)));
          } catch {
            /* the job may already be gone; teardown must not fail on it */
          }
        }),
      );
    } finally {
      await queue.close();
    }
  }

  await proxyApp.close();
  await app.close();
}, 60_000);

/* ------------------------------------------------------------------ hide -- */

describe('POST /api/host/captures/:captureId/hide (03 §11)', () => {
  it('removes the capture from the guest feed in the same request cycle', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);
    await insertAsset(roll.rollId, captureId);

    expect(await feedIds(roll.slug)).toEqual([captureId]);

    const res = await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/hide`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toMatchObject({ captureId, visible: false, deletedAt: null });

    // No sleep, no retry: the row is committed before the reply is written, so
    // a guest reading immediately after must already miss it.
    expect(await feedIds(roll.slug)).toEqual([]);

    // Retained, not destroyed (03 §11).
    expect(await captureRow(captureId)).toMatchObject({ visible: false, deletedAt: null });
  });

  it('announces capture.hidden and writes one audit row naming the capture', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    const res = await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/hide`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);

    expect(await publishedEvents(roll.rollId)).toEqual(['capture.hidden']);
    expect(await auditRowsFor(roll.rollId, 'capture.hidden')).toEqual([{ target: captureId }]);
  });

  it('is a no-op the second time: no duplicate audit row and no duplicate event', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    for (const _ of [1, 2]) {
      void _;
      const res = await app.inject({
        method: 'POST',
        url: `/api/host/captures/${captureId}/hide`,
        headers: bearer(roll.hostToken),
      });
      expect(res.statusCode).toBe(200);
      expect(res.json()).toMatchObject({ visible: false });
    }

    expect(await auditActions(roll.rollId)).toEqual(['capture.hidden']);
    expect(await publishedEvents(roll.rollId)).toEqual(['capture.hidden']);
  });

  it('writes one audit row and one event when two hides race', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    const results = await Promise.all(
      [1, 2].map(async () =>
        app.inject({
          method: 'POST',
          url: `/api/host/captures/${captureId}/hide`,
          headers: bearer(roll.hostToken),
        }),
      ),
    );
    for (const res of results) {
      expect(res.statusCode).toBe(200);
      // Both report the state that actually holds, whichever of them wrote it.
      expect(res.json()).toMatchObject({ visible: false });
    }

    expect(await auditActions(roll.rollId)).toEqual(['capture.hidden']);
    expect(await publishedEvents(roll.rollId)).toEqual(['capture.hidden']);
  });

  it('unhide restores the capture to the feed and announces capture.updated', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId, { visible: false });

    expect(await feedIds(roll.slug)).toEqual([]);

    const res = await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/unhide`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toMatchObject({ captureId, visible: true });

    expect(await feedIds(roll.slug)).toEqual([captureId]);
    expect(await publishedEvents(roll.rollId)).toEqual(['capture.updated']);
    expect(await auditRowsFor(roll.rollId, 'capture.unhidden')).toEqual([{ target: captureId }]);
  });
});

/* ---------------------------------------------------------------- delete -- */

describe('DELETE /api/host/captures/:captureId (03 §11)', () => {
  it('gives the guest a 404 while the row and its assets stay for the grace period', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);
    const assetId = await insertAsset(roll.rollId, captureId);

    const before = Date.now();
    const res = await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);

    const body = res.json<{ captureId: string; deletedAt: string; purgeAfter: string }>();
    expect(body.captureId).toBe(captureId);
    const deletedAt = Date.parse(body.deletedAt);
    expect(deletedAt).toBeGreaterThanOrEqual(before - 1_000);

    // The 7-day grace, read off the reply rather than recomputed by hand.
    const graceMs = TRASH_GRACE_DAYS * 24 * 60 * 60 * 1000;
    expect(Date.parse(body.purgeAfter) - deletedAt).toBe(graceMs);

    // Gone for the guest, both ways in.
    expect(await feedIds(roll.slug)).toEqual([]);
    const detail = await app.inject({
      method: 'GET',
      url: `/api/rolls/${roll.slug}/captures/${captureId}`,
    });
    expect(detail.statusCode).toBe(404);

    // Still there for the host until Task 25's purge job runs: the row survives
    // and so does its asset record, which is what the purge will need to find
    // the bytes.
    expect(await captureRow(captureId)).toMatchObject({ deletedAt: expect.anything() });
    const [asset] = await app.db
      .select({ id: schema.assets.id })
      .from(schema.assets)
      .where(eq(schema.assets.id, assetId));
    expect(asset?.id).toBe(assetId);

    expect(await publishedEvents(roll.rollId)).toEqual(['capture.deleted']);
    expect(await auditRowsFor(roll.rollId, 'capture.deleted')).toEqual([{ target: captureId }]);
  });

  it('leaves the original deletedAt alone when called twice', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    const first = await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });
    expect(first.statusCode).toBe(200);
    const second = await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });
    expect(second.statusCode).toBe(200);

    expect(second.json<{ deletedAt: string }>().deletedAt).toBe(
      first.json<{ deletedAt: string }>().deletedAt,
    );
    expect(await auditActions(roll.rollId)).toEqual(['capture.deleted']);
  });

  it('keeps one deletedAt when two deletes race, with one audit row and one event', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    // Both requests read the same pre-delete snapshot in their preHandler, which
    // is what a client retrying on a timeout produces. A guard that compared the
    // snapshot in JavaScript would let both through.
    const [a, b] = await Promise.all([
      app.inject({
        method: 'DELETE',
        url: `/api/host/captures/${captureId}`,
        headers: bearer(roll.hostToken),
      }),
      app.inject({
        method: 'DELETE',
        url: `/api/host/captures/${captureId}`,
        headers: bearer(roll.hostToken),
      }),
    ]);
    expect(a.statusCode).toBe(200);
    expect(b.statusCode).toBe(200);

    // Same timestamp on both replies: the second write never happened.
    expect(a.json<{ deletedAt: string }>().deletedAt).toBe(
      b.json<{ deletedAt: string }>().deletedAt,
    );
    expect(await auditActions(roll.rollId)).toEqual(['capture.deleted']);
    expect(await publishedEvents(roll.rollId)).toEqual(['capture.deleted']);
  });

  it('404s an unknown capture id rather than revealing whether it exists elsewhere', async () => {
    const roll = await createRoll();
    const res = await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${newId('cap')}`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(404);
    expect(res.json<{ code: string }>().code).toBe('CAPTURE_NOT_FOUND');
  });
});

/* ------------------------------------------------- stale-snapshot guards -- */

describe('POST /api/host/rolls/:rollId/clear', () => {
  it('trashes every capture of that roll, and only that roll, and empties the guest feed live', async () => {
    const target = await createRoll(`Clear me ${RUN}`);
    const other = await createRoll(`Leave me ${RUN}`);
    const earlier = new Date(Date.now() - 60 * 60 * 1000);
    const [a, b, alreadyTrashed] = await Promise.all([
      insertCapture(target.rollId),
      insertCapture(target.rollId, { visible: false }),
      insertCapture(target.rollId, { deletedAt: earlier }),
    ]);
    const [c, d] = await Promise.all([insertCapture(other.rollId), insertCapture(other.rollId)]);
    expect((await feedIds(target.slug)).sort()).toEqual([a].sort());

    const before = Date.now();
    const res = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${target.rollId}/clear`,
      headers: bearer(target.hostToken),
    });
    expect(res.statusCode).toBe(200);
    // Two: the visible one and the hidden one. The one already in the trash
    // is not cleared again.
    expect(res.json()).toEqual({ cleared: 2 });

    // Guest: nothing, both ways in.
    expect(await feedIds(target.slug)).toEqual([]);
    const detail = await app.inject({ method: 'GET', url: `/api/rolls/${target.slug}/captures/${a}` });
    expect(detail.statusCode).toBe(404);

    // Host: every row still listed, every one in the trash, the hidden one
    // still hidden — the same write a single delete makes.
    const listed = (await hostList(target.rollId, target.hostToken)).items;
    expect(listed.map((item) => item.captureId).sort()).toEqual([a, b, alreadyTrashed].sort());
    for (const item of listed) {
      expect(item.deletedAt).not.toBeNull();
      expect(item.purgeAfter).not.toBeNull();
    }
    expect(listed.find((item) => item.captureId === b)?.visible).toBe(false);
    for (const id of [a, b]) {
      const row = await captureRow(id);
      expect(row?.deletedAt?.getTime()).toBeGreaterThanOrEqual(before - 1_000);
    }
    // The earlier trash keeps its earlier timestamp and its earlier purge date.
    expect((await captureRow(alreadyTrashed))?.deletedAt?.getTime()).toBe(earlier.getTime());

    // The other roll did not move.
    expect((await feedIds(other.slug)).sort()).toEqual([c, d].sort());
    expect(await publishedEvents(other.rollId)).toEqual([]);

    // One roll-level event, not one per capture; one audit row per capture
    // plus one for the action.
    expect(await publishedEvents(target.rollId)).toEqual(['roll.cleared']);
    expect((await auditRowsFor(target.rollId, 'capture.deleted')).map((row) => row.target).sort()).toEqual(
      [a, b].sort(),
    );
    expect(await auditRowsFor(target.rollId, 'roll.cleared')).toEqual([{ target: null }]);

    // Idempotent: the second call clears nothing and says nothing.
    const again = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${target.rollId}/clear`,
      headers: bearer(target.hostToken),
    });
    expect(again.statusCode).toBe(200);
    expect(again.json()).toEqual({ cleared: 0 });
    expect(await publishedEvents(target.rollId)).toEqual(['roll.cleared']);
    expect(await auditRowsFor(target.rollId, 'roll.cleared')).toHaveLength(1);
  });

  it('is host-only, per roll, and rate limited per token', async () => {
    const roll = await createRoll(`Clear auth ${RUN}`);
    const stranger = await createRoll(`Stranger ${RUN}`);
    await insertCapture(roll.rollId);

    const anonymous = await app.inject({ method: 'POST', url: `/api/host/rolls/${roll.rollId}/clear` });
    expect(anonymous.statusCode).toBe(401);
    const foreign = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/clear`,
      headers: bearer(stranger.hostToken),
    });
    expect(foreign.statusCode).toBe(403);
    expect(await feedIds(roll.slug)).toHaveLength(1);

    // Five in a minute on one token go through; the sixth is refused.
    const answers: number[] = [];
    for (let i = 0; i < 6; i += 1) {
      const res = await app.inject({
        method: 'POST',
        url: `/api/host/rolls/${roll.rollId}/clear`,
        headers: bearer(roll.hostToken),
      });
      answers.push(res.statusCode);
    }
    expect(answers).toEqual([200, 200, 200, 200, 200, 429]);
    expect(await feedIds(roll.slug)).toEqual([]);
  });
});

describe('moderation guards are in the WHERE, not in the read snapshot', () => {
  /**
   * The two route-level race tests above interleave whatever the event loop
   * happens to interleave, so they can pass by luck. These call the writers
   * directly with a snapshot that is *deliberately* out of date — which is exactly
   * what the second of two concurrent requests holds — and are therefore
   * deterministic.
   */
  it('does not re-hide a capture from a snapshot that says it is visible', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    const first = await setCaptureVisible(
      app.db,
      { id: captureId, rollId: roll.rollId, visible: true, deletedAt: null },
      false,
    );
    expect(first.changed).toBe(true);

    // Same snapshot again: `visible: true` is now a lie, and only the UPDATE's own
    // predicate can notice.
    const second = await setCaptureVisible(
      app.db,
      { id: captureId, rollId: roll.rollId, visible: true, deletedAt: null },
      false,
    );
    expect(second.changed).toBe(false);
    // And it reports the state that actually holds, read back rather than echoed.
    expect(second.capture.visible).toBe(false);

    expect(await auditActions(roll.rollId)).toEqual(['capture.hidden']);
  });

  it('does not overwrite deletedAt from a snapshot that says it is not deleted', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);
    const stale = { id: captureId, rollId: roll.rollId, visible: true, deletedAt: null };

    const first = await trashCapture(app.db, stale);
    expect(first.changed).toBe(true);
    const original = first.capture.deletedAt;
    expect(original).not.toBeNull();

    const second = await trashCapture(app.db, stale);
    expect(second.changed).toBe(false);
    // The original timestamp survives: a retry cannot postpone the purge.
    expect(second.capture.deletedAt?.getTime()).toBe(original?.getTime());

    expect(await auditActions(roll.rollId)).toEqual(['capture.deleted']);
  });
});

/* ------------------------------------------------------------ cross-roll -- */

describe("a host token only opens its own roll's captures (07 §25)", () => {
  it('403s every moderation and export route when the token belongs to another roll', async () => {
    const mine = await createRoll('Mine');
    const other = await createRoll('Other');
    const captureId = await insertCapture(mine.rollId);

    const exportRes = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${mine.rollId}/export`,
      headers: bearer(mine.hostToken),
    });
    expect(exportRes.statusCode).toBe(202);
    const { jobId } = exportRes.json<{ jobId: string }>();
    exportJobIds.push(jobId);

    const attempts: ['POST' | 'DELETE' | 'GET', string][] = [
      ['POST', `/api/host/captures/${captureId}/hide`],
      ['POST', `/api/host/captures/${captureId}/unhide`],
      ['DELETE', `/api/host/captures/${captureId}`],
      ['POST', `/api/host/rolls/${mine.rollId}/export`],
      ['GET', `/api/host/rolls/${mine.rollId}/export/${jobId}`],
    ];

    for (const [method, url] of attempts) {
      const res = await app.inject({ method, url, headers: bearer(other.hostToken) });
      expect(res.statusCode, `${method} ${url}`).toBe(403);
      expect(res.json<{ code: string }>().code).toBe('INVALID_HOST_TOKEN');
    }

    // And nothing was moderated behind those refusals.
    expect(await captureRow(captureId)).toMatchObject({ visible: true, deletedAt: null });
  });

  it('403s a device token on a capture route rather than 401', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    const res = await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/hide`,
      headers: bearer(device.deviceToken),
    });
    expect(res.statusCode).toBe(403);
    expect(res.json<{ code: string }>().code).toBe('WRONG_TOKEN_SCOPE');
  });
});

/* ------------------------------------------------------------- host list -- */

describe('GET /api/host/rolls/:rollId/captures (03 §10, §11)', () => {
  it('shows hidden and trashed captures the guest feed has dropped', async () => {
    const roll = await createRoll();
    const plain = await insertCapture(roll.rollId);
    const hidden = await insertCapture(roll.rollId, { visible: false });
    const trashed = await insertCapture(roll.rollId, { deletedAt: new Date() });

    // The guest sees one of the three.
    expect(await feedIds(roll.slug)).toEqual([plain]);

    const page = await hostList(roll.rollId, roll.hostToken);
    const byId = new Map(page.items.map((item) => [item.captureId, item]));
    expect([...byId.keys()].sort()).toEqual([plain, hidden, trashed].sort());
    expect(page.hasMore).toBe(false);
    expect(page.nextCursor).toBeNull();

    // Each state is distinguishable from the others, which is the whole point.
    expect(byId.get(plain)).toMatchObject({ visible: true, deletedAt: null, purgeAfter: null });
    expect(byId.get(hidden)).toMatchObject({ visible: false, deletedAt: null, purgeAfter: null });

    const bin = byId.get(trashed);
    expect(bin?.deletedAt).not.toBeNull();
    const graceMs = TRASH_GRACE_DAYS * 24 * 60 * 60 * 1000;
    expect(Date.parse(bin?.purgeAfter ?? '') - Date.parse(bin?.deletedAt ?? '')).toBe(graceMs);
  });

  it('round-trips hide → list → unhide using only ids the API returned', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    // Step 1: the host hides a capture it found in its own list.
    const before = await hostList(roll.rollId, roll.hostToken);
    const target = before.items[0]?.captureId;
    expect(target).toBe(captureId);

    const hide = await app.inject({
      method: 'POST',
      url: `/api/host/captures/${target ?? ''}/hide`,
      headers: bearer(roll.hostToken),
    });
    expect(hide.statusCode).toBe(200);
    expect(await feedIds(roll.slug)).toEqual([]);

    // Step 2: the hidden capture is still findable, flagged as hidden. This is
    // the step that was impossible before the listing existed.
    const during = await hostList(roll.rollId, roll.hostToken);
    const stillThere = during.items.find((item) => item.visible === false);
    expect(stillThere?.captureId).toBe(captureId);

    // Step 3: unhide it by the id the list handed back.
    const unhide = await app.inject({
      method: 'POST',
      url: `/api/host/captures/${stillThere?.captureId ?? ''}/unhide`,
      headers: bearer(roll.hostToken),
    });
    expect(unhide.statusCode).toBe(200);

    expect(await feedIds(roll.slug)).toEqual([captureId]);
    expect((await hostList(roll.rollId, roll.hostToken)).items[0]).toMatchObject({
      captureId,
      visible: true,
    });
  });

  it('pages on the same keyset as the guest feed and rejects the same bad input', async () => {
    const roll = await createRoll();
    const ids: string[] = [];
    for (let i = 0; i < 5; i += 1) {
      // Distinct createdAt so the expected order is unambiguous.
      ids.push(await insertCapture(roll.rollId, { visible: i % 2 === 0 }));
    }

    const first = await hostList(roll.rollId, roll.hostToken, '?limit=2');
    expect(first.items).toHaveLength(2);
    expect(first.hasMore).toBe(true);

    const walked = [...first.items.map((item) => item.captureId)];
    let cursor = first.nextCursor;
    while (cursor !== null) {
      const page = await hostList(
        roll.rollId,
        roll.hostToken,
        `?limit=2&cursor=${encodeURIComponent(cursor)}`,
      );
      walked.push(...page.items.map((item) => item.captureId));
      cursor = page.nextCursor;
      expect(walked.length).toBeLessThanOrEqual(5);
    }
    // Newest first, every capture once, hidden ones included.
    expect(walked).toEqual([...ids].reverse());

    const bad = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/captures?cursor=not-a-cursor`,
      headers: bearer(roll.hostToken),
    });
    expect(bad.statusCode).toBe(400);
    expect(bad.json<{ code: string }>().code).toBe('INVALID_CURSOR');
  });

  it("403s a host token from another roll", async () => {
    const mine = await createRoll('List mine');
    const other = await createRoll('List other');
    await insertCapture(mine.rollId);

    const res = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${mine.rollId}/captures`,
      headers: bearer(other.hostToken),
    });
    expect(res.statusCode).toBe(403);
  });
});

/* ---------------------------------------------------------------- export -- */

describe('POST /api/host/rolls/:rollId/export (03 §25)', () => {
  it('records a queued job, hands it to BullMQ and audits the request', async () => {
    const roll = await createRoll();

    const res = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/export`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(202);
    const { jobId } = res.json<{ jobId: string }>();
    expect(jobId).toMatch(/^exp_/);
    exportJobIds.push(jobId);

    const [row] = await app.db
      .select({ status: schema.exportJobs.status, rollId: schema.exportJobs.rollId })
      .from(schema.exportJobs)
      .where(eq(schema.exportJobs.id, jobId));
    expect(row).toEqual({ status: 'queued', rollId: roll.rollId });

    const queue = createProcessingQueue(config);
    try {
      const submitted = await queue.getJob(jobKeyToJobId(exportJobKey(jobId)));
      expect(submitted?.name).toBe(EXPORT_JOB_NAME);
      expect(submitted?.data).toMatchObject({ rollId: roll.rollId, jobKey: exportJobKey(jobId) });
    } finally {
      await queue.close();
    }

    expect(await auditRowsFor(roll.rollId, 'roll.exported')).toEqual([{ target: jobId }]);
  });

  it('returns the job already in flight instead of queueing a second one', async () => {
    const roll = await createRoll();

    const first = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/export`,
      headers: bearer(roll.hostToken),
    });
    const second = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/export`,
      headers: bearer(roll.hostToken),
    });
    expect(first.statusCode).toBe(202);
    expect(second.statusCode).toBe(202);

    const jobId = first.json<{ jobId: string }>().jobId;
    exportJobIds.push(jobId);
    expect(second.json<{ jobId: string }>().jobId).toBe(jobId);

    const rows = await app.db
      .select({ id: schema.exportJobs.id })
      .from(schema.exportJobs)
      .where(eq(schema.exportJobs.rollId, roll.rollId));
    expect(rows).toHaveLength(1);

    // The second call re-submits under the same id, which BullMQ collapses — one
    // job, not two, and it still carries this roll's payload.
    const queue = createProcessingQueue(config);
    try {
      const submitted = await queue.getJob(jobKeyToJobId(exportJobKey(jobId)));
      expect(submitted?.data).toMatchObject({ rollId: roll.rollId });
    } finally {
      await queue.close();
    }
  });
});

describe('GET /api/host/rolls/:rollId/export/:jobId (03 §25)', () => {
  it('reports the status without a link while the job is still queued', async () => {
    const roll = await createRoll();
    const created = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/export`,
      headers: bearer(roll.hostToken),
    });
    const { jobId } = created.json<{ jobId: string }>();
    exportJobIds.push(jobId);

    const res = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/${jobId}`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toMatchObject({ jobId, status: 'queued', finishedAt: null });
    expect(res.json()).not.toHaveProperty('url');
  });

  it('signs a 24 h link once the ZIP is actually there, and not before', async () => {
    const roll = await createRoll();
    const created = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/export`,
      headers: bearer(roll.hostToken),
    });
    const { jobId } = created.json<{ jobId: string }>();
    exportJobIds.push(jobId);

    // Stand in for Task 25's handler finishing the row but not the object: a
    // 'done' row alone must not produce a link to nothing.
    await app.db
      .update(schema.exportJobs)
      .set({ status: 'done', finishedAt: new Date() })
      .where(eq(schema.exportJobs.id, jobId));

    const missing = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/${jobId}`,
      headers: bearer(roll.hostToken),
    });
    expect(missing.statusCode).toBe(200);
    expect(missing.json()).toMatchObject({ jobId, status: 'done' });
    expect(missing.json()).not.toHaveProperty('url');

    const key = exportObjectKey(roll.rollId, jobId);
    expect(key).toBe(`rolls/${roll.rollId}/derived/exports/${jobId}.zip`);
    await app.s3.send(
      new PutObjectCommand({
        Bucket: config.S3_BUCKET,
        Key: key,
        Body: Buffer.from('PK not really a zip'),
        ContentType: 'application/zip',
      }),
    );
    storedKeys.push(key);

    const res = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/${jobId}`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    const body = res.json<{ status: string; url?: string }>();
    expect(body.status).toBe('done');
    expect(body.url).toBeDefined();

    const signed = new URL(body.url ?? '');
    expect(signed.pathname).toContain(key);
    expect(signed.searchParams.get('X-Amz-Expires')).toBe(String(EXPORT_URL_TTL_SECONDS));
    expect(EXPORT_URL_TTL_SECONDS).toBe(24 * 60 * 60);

    // The link works, which is the only proof that matters.
    const fetched = await fetch(signed);
    expect(fetched.status).toBe(200);
  });

  it("404s a job id that belongs to a different roll", async () => {
    const mine = await createRoll('Export mine');
    const other = await createRoll('Export other');

    const created = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${other.rollId}/export`,
      headers: bearer(other.hostToken),
    });
    const { jobId } = created.json<{ jobId: string }>();
    exportJobIds.push(jobId);

    const res = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${mine.rollId}/export/${jobId}`,
      headers: bearer(mine.hostToken),
    });
    expect(res.statusCode).toBe(404);
    expect(res.json<{ code: string }>().code).toBe('EXPORT_JOB_NOT_FOUND');
  });
});

/* ------------------------------------------------------------- dashboard -- */

describe('GET /api/host/rolls/:rollId — the dashboard numbers (03 §10)', () => {
  it('counts the guests watching right now and prunes the ones that stopped', async () => {
    const roll = await createRoll();

    await touchRollViewer(app.redis, roll.rollId, 'guest-a');
    await touchRollViewer(app.redis, roll.rollId, 'guest-b');

    const res = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    expect(res.json<{ guests: number }>().guests).toBe(2);

    // Age one of them past the staleness window; the count must drop.
    await app.redis.zadd(
      `roll:${roll.rollId}:viewers`,
      Date.now() - VIEWER_STALE_MS - 1_000,
      'guest-a',
    );
    const after = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}`,
      headers: bearer(roll.hostToken),
    });
    expect(after.json<{ guests: number }>().guests).toBe(1);
  });

  it('keeps captures/pending/hidden honest across a hide and a delete', async () => {
    const roll = await createRoll();
    const visible = await insertCapture(roll.rollId);
    const pending = await insertCapture(roll.rollId, { status: 'uploading' });
    const doomed = await insertCapture(roll.rollId);

    const counts = async (): Promise<Record<string, number>> => {
      const res = await app.inject({
        method: 'GET',
        url: `/api/host/rolls/${roll.rollId}`,
        headers: bearer(roll.hostToken),
      });
      expect(res.statusCode).toBe(200);
      return res.json<{ counts: Record<string, number> }>().counts;
    };

    expect(await counts()).toEqual({ captures: 3, pending: 1, hidden: 0 });

    await app.inject({
      method: 'POST',
      url: `/api/host/captures/${visible}/hide`,
      headers: bearer(roll.hostToken),
    });
    expect(await counts()).toEqual({ captures: 3, pending: 1, hidden: 1 });

    await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${doomed}`,
      headers: bearer(roll.hostToken),
    });
    // A trashed capture leaves every dashboard number: the host's own view of
    // the roll is "what is not in the bin".
    expect(await counts()).toEqual({ captures: 2, pending: 1, hidden: 1 });

    void pending;
  });
});

/* --------------------------------------------------------------- restore -- */

describe('POST /api/host/captures/:captureId/restore (03 §11)', () => {
  it('brings a trashed capture back and leaves its visible flag exactly as it was', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);
    await insertAsset(roll.rollId, captureId);

    // Hidden first, then deleted. The two flags are separate precisely so this
    // capture comes back hidden rather than published to the guest feed.
    await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/hide`,
      headers: bearer(roll.hostToken),
    });
    await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });

    const res = await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/restore`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toMatchObject({
      captureId,
      visible: false,
      deletedAt: null,
      purgeAfter: null,
    });

    expect(await captureRow(captureId)).toMatchObject({ visible: false, deletedAt: null });
    // Out of the trash but still hidden, so the guest feed must not have it.
    expect(await feedIds(roll.slug)).toEqual([]);

    // Unhiding is what actually publishes it, and the capture is intact.
    await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/unhide`,
      headers: bearer(roll.hostToken),
    });
    expect(await feedIds(roll.slug)).toEqual([captureId]);
  });

  it('announces capture.updated and writes one audit row naming the capture', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });
    const res = await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/restore`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);

    expect(await publishedEvents(roll.rollId)).toEqual(['capture.deleted', 'capture.updated']);
    expect(await auditRowsFor(roll.rollId, 'capture.restored')).toEqual([{ target: captureId }]);
  });

  it('is a no-op on a capture that is not in the trash, twice over', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);

    // Never deleted: there is nothing to restore, so nothing may be recorded.
    const never = await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/restore`,
      headers: bearer(roll.hostToken),
    });
    expect(never.statusCode).toBe(200);
    expect(never.json()).toMatchObject({ captureId, deletedAt: null });
    expect(await auditActions(roll.rollId)).toEqual([]);
    expect(await publishedEvents(roll.rollId)).toEqual([]);

    await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });
    for (const _ of [1, 2]) {
      void _;
      const res = await app.inject({
        method: 'POST',
        url: `/api/host/captures/${captureId}/restore`,
        headers: bearer(roll.hostToken),
      });
      expect(res.statusCode).toBe(200);
    }

    // One restore happened; the second found nothing to update.
    expect(await auditActions(roll.rollId)).toEqual(['capture.deleted', 'capture.restored']);
    expect(await publishedEvents(roll.rollId)).toEqual(['capture.deleted', 'capture.updated']);
  });

  it('keeps one restore when two race', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);
    await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });

    // Both preHandlers read the same trashed snapshot, which is what a client
    // retrying on a timeout produces. The WHERE clause is what decides.
    const [a, b] = await Promise.all([
      app.inject({
        method: 'POST',
        url: `/api/host/captures/${captureId}/restore`,
        headers: bearer(roll.hostToken),
      }),
      app.inject({
        method: 'POST',
        url: `/api/host/captures/${captureId}/restore`,
        headers: bearer(roll.hostToken),
      }),
    ]);
    expect(a.statusCode).toBe(200);
    expect(b.statusCode).toBe(200);
    expect(await auditRowsFor(roll.rollId, 'capture.restored')).toEqual([{ target: captureId }]);
    expect(await publishedEvents(roll.rollId)).toEqual(['capture.deleted', 'capture.updated']);
  });
});

/* ---------------------------------------------------- one capture, by id -- */

describe('GET /api/host/captures/:captureId', () => {
  it('answers with the same row the host list gives, without paging to find it', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);
    await insertAsset(roll.rollId, captureId);
    await app.inject({
      method: 'POST',
      url: `/api/host/captures/${captureId}/hide`,
      headers: bearer(roll.hostToken),
    });

    const res = await app.inject({
      method: 'GET',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);

    const listed = (await hostList(roll.rollId, roll.hostToken)).items.find(
      (item) => item.captureId === captureId,
    );
    // Field for field the list's own item: a dashboard has to be able to drop
    // this answer straight back into the list it came from.
    expect(res.json()).toEqual(listed);
    expect(res.json<{ visible: boolean }>().visible).toBe(false);
  });

  it('shows a trashed capture with its purgeAfter, like the host list does', async () => {
    const roll = await createRoll();
    const captureId = await insertCapture(roll.rollId);
    await app.inject({
      method: 'DELETE',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });

    const res = await app.inject({
      method: 'GET',
      url: `/api/host/captures/${captureId}`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    const body = res.json<{ deletedAt: string; purgeAfter: string }>();
    expect(Date.parse(body.purgeAfter) - Date.parse(body.deletedAt)).toBe(
      TRASH_GRACE_DAYS * 24 * 60 * 60 * 1000,
    );
  });

  it('refuses a capture in another roll, and 404s one that never existed', async () => {
    const mine = await createRoll('Read mine');
    const other = await createRoll('Read other');
    const theirs = await insertCapture(other.rollId);

    const across = await app.inject({
      method: 'GET',
      url: `/api/host/captures/${theirs}`,
      headers: bearer(mine.hostToken),
    });
    expect(across.statusCode).toBe(403);

    const unknown = await app.inject({
      method: 'GET',
      url: `/api/host/captures/${newId('cap')}`,
      headers: bearer(mine.hostToken),
    });
    expect(unknown.statusCode).toBe(404);
    expect(unknown.json<{ code: string }>().code).toBe('CAPTURE_NOT_FOUND');
  });
});

/* ---------------------------------------------------------- export size -- */

describe('GET /api/host/rolls/:rollId/export/estimate (03 §25)', () => {
  it('sums the ready assets the ZIP would actually contain', async () => {
    const roll = await createRoll(`Estimate ${RUN}`);

    const live = await insertCapture(roll.rollId);
    await insertSizedAsset(roll.rollId, live, { role: 'thumb', bytes: 1_000 });
    await insertSizedAsset(roll.rollId, live, { role: 'kino-still', bytes: 2_000 });
    // Not stored yet, so it is neither zipped nor counted.
    await insertSizedAsset(roll.rollId, live, {
      role: 'wiggle-webp',
      bytes: 500,
      status: 'pending',
    });

    // Hidden captures ARE exported — the ZIP is the host's own copy of the roll,
    // and `loadRollCaptures(..., {includeHidden: true})` is what the worker asks
    // for. Trashed ones are not.
    const hidden = await insertCapture(roll.rollId, { visible: false });
    await insertSizedAsset(roll.rollId, hidden, { role: 'thumb', bytes: 4_000 });
    const trashed = await insertCapture(roll.rollId, { deletedAt: new Date() });
    await insertSizedAsset(roll.rollId, trashed, { role: 'thumb', bytes: 8_000 });

    const res = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/estimate`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toEqual({ files: 3, bytes: 7_000 });
  });

  it('answers honest zeros for a roll with nothing in it', async () => {
    const roll = await createRoll(`Empty estimate ${RUN}`);
    const res = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/estimate`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toEqual({ files: 0, bytes: 0 });
  });

  it('does not read as a job id: the poll route never sees "estimate"', async () => {
    const roll = await createRoll(`Estimate routing ${RUN}`);
    const res = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/estimate`,
      headers: bearer(roll.hostToken),
    });
    // The poll route would have answered EXPORT_JOB_NOT_FOUND.
    expect(res.statusCode).toBe(200);
    expect(res.json<{ status?: string }>().status).toBeUndefined();
  });

  it('is host-scoped like every other roll route', async () => {
    const mine = await createRoll('Estimate mine');
    const other = await createRoll('Estimate other');
    const res = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${other.rollId}/export/estimate`,
      headers: bearer(mine.hostToken),
    });
    expect(res.statusCode).toBe(403);
  });
});

/* --------------------------------------------------- the ZIP, through us -- */

describe('GET /api/host/rolls/:rollId/export/:jobId/content (03 §25)', () => {
  /** A done export row with its ZIP actually stored, ready to be fetched. */
  async function storedExport(
    roll: CreatedRollResponse,
    finishedAt: Date,
    body: Buffer,
  ): Promise<string> {
    const created = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/export`,
      headers: bearer(roll.hostToken),
    });
    const { jobId } = created.json<{ jobId: string }>();
    exportJobIds.push(jobId);

    await app.db
      .update(schema.exportJobs)
      .set({ status: 'done', finishedAt })
      .where(eq(schema.exportJobs.id, jobId));

    const key = exportObjectKey(roll.rollId, jobId);
    await app.s3.send(
      new PutObjectCommand({
        Bucket: config.S3_BUCKET,
        Key: key,
        Body: body,
        ContentType: 'application/zip',
      }),
    );
    storedKeys.push(key);
    return jobId;
  }

  it('streams the bytes with the roll slug and the export date on the file', async () => {
    const roll = await createRoll(`Proxy export ${RUN}`);
    const zip = randomBytes(2_048);
    const jobId = await storedExport(roll, new Date('2026-03-04T12:00:00Z'), zip);

    const res = await proxyApp.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/${jobId}/content`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    expect(res.headers['content-type']).toContain('application/zip');
    expect(res.headers['content-disposition']).toBe(
      `attachment; filename="kino-roll-${roll.slug}-2026-03-04.zip"`,
    );
    expect(res.headers['content-length']).toBe(String(zip.length));
    expect(res.rawPayload.equals(zip)).toBe(true);
  }, 30_000);

  it('hands the host the proxied link instead of a presigned one when storage is private', async () => {
    const roll = await createRoll(`Proxy link ${RUN}`);
    const jobId = await storedExport(roll, new Date('2026-03-04T12:00:00Z'), randomBytes(64));

    const res = await proxyApp.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/${jobId}`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    const body = res.json<{ status: string; url?: string }>();
    expect(body.status).toBe('done');
    // Absolute and on this API, not on S3_ENDPOINT — which in production is an
    // internal Compose hostname the host's browser cannot resolve.
    const link = new URL(body.url ?? '');
    expect(`${link.origin}${link.pathname}`).toBe(
      `${config.PUBLIC_BASE_URL.replace(/\/+$/, '')}` +
        `/api/host/rolls/${roll.rollId}/export/${jobId}/content`,
    );
    expect(body.url).not.toContain('X-Amz-Signature');
    // The link carries its own ten-minute authorisation, so a browser download
    // (which sends no Authorization header) can follow it. host-session.test.ts
    // covers what the signature accepts and refuses.
    expect(link.searchParams.get('signature')).toMatch(/^[0-9a-f]{64}$/);
    const expires = Number(link.searchParams.get('expires'));
    expect(expires * 1000 - Date.now()).toBeGreaterThan(9 * 60_000);
    expect(expires * 1000 - Date.now()).toBeLessThanOrEqual(10 * 60_000 + 1_000);
  }, 30_000);

  it('refuses a job that has not finished, and one whose ZIP is gone', async () => {
    const roll = await createRoll(`Proxy not ready ${RUN}`);
    const created = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/export`,
      headers: bearer(roll.hostToken),
    });
    const { jobId } = created.json<{ jobId: string }>();
    exportJobIds.push(jobId);

    const queued = await proxyApp.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/${jobId}/content`,
      headers: bearer(roll.hostToken),
    });
    expect(queued.statusCode).toBe(409);
    expect(queued.json<{ code: string }>().code).toBe('EXPORT_NOT_READY');

    // Stand in for the handler finishing the row and losing the upload.
    await app.db
      .update(schema.exportJobs)
      .set({ status: 'done', finishedAt: new Date() })
      .where(eq(schema.exportJobs.id, jobId));

    const missing = await proxyApp.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/${jobId}/content`,
      headers: bearer(roll.hostToken),
    });
    expect(missing.statusCode).toBe(404);
    expect(missing.json<{ code: string }>().code).toBe('EXPORT_OBJECT_MISSING');
  }, 30_000);

  it('404s a job id belonging to another roll rather than serving its ZIP', async () => {
    const mine = await createRoll('Content mine');
    const other = await createRoll('Content other');
    const jobId = await storedExport(other, new Date('2026-03-04T12:00:00Z'), randomBytes(64));

    const res = await proxyApp.inject({
      method: 'GET',
      url: `/api/host/rolls/${mine.rollId}/export/${jobId}/content`,
      headers: bearer(mine.hostToken),
    });
    expect(res.statusCode).toBe(404);
    expect(res.json<{ code: string }>().code).toBe('EXPORT_JOB_NOT_FOUND');
  }, 30_000);
});
