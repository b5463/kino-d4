import { randomBytes, randomUUID } from 'node:crypto';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { eq, inArray, sql } from 'drizzle-orm';
import { DeleteObjectCommand, PutObjectCommand } from '@aws-sdk/client-s3';
import type { FastifyInstance } from 'fastify';
import { ASSET_ROLES } from '@kino/schemas';
import { buildServer } from '../src/server';
import { loadConfig, type ApiConfig } from '../src/config';
import { newId } from '../src/ids';
import { derivedKey, originalKey } from '../src/uploads/objectKeys';
import { FEED_LIMIT_DEFAULT, FEED_LIMIT_MAX } from '../src/captures/feed';
import {
  ASSET_CACHE_CONTROL,
  ASSET_CACHE_MAX_AGE_SECONDS,
  ASSET_URL_TTL_SECONDS,
  guestMaySeeRole,
} from '../src/captures/delivery';
import * as schema from '../src/db/schema';

/**
 * The guest feed and authorized asset delivery (Task 20), against the real
 * database and real MinIO — same house rules as every other suite here:
 *
 *   docker compose -f infra/docker-compose.dev.yml up -d
 *   npm run db:migrate -w @kino/api
 *
 * Captures and assets are inserted **directly**, not driven through the upload
 * pipeline. 120 captures through init/part/complete would be a few thousand S3
 * round trips to test something that has nothing to do with uploading; what the
 * feed actually reads is rows, so rows are what the fixtures build.
 */
const RUN = randomBytes(4).toString('hex');

const config: ApiConfig = loadConfig();
const app: FastifyInstance = buildServer(config);
const proxyApp: FastifyInstance = buildServer({ ...config, OBJECT_DELIVERY: 'proxy' });

const REQUIRED_TABLES = ['captures', 'assets', 'rolls'];

const SERIAL = `KD4-T20-${RUN}`;

const createdRollIds: string[] = [];
/** Object keys this suite actually put bytes at, for teardown. */
const storedKeys: string[] = [];

let device: { deviceId: string; deviceToken: string };

const bearer = (token: string): Record<string, string> => ({ authorization: `Bearer ${token}` });

interface CreatedRollResponse {
  rollId: string;
  slug: string;
  guestUrl: string;
  hostUrl: string;
  hostToken: string;
}

/**
 * The cookie header of a guest who opened the roll this asset belongs to.
 *
 * An asset id opens nothing on its own: delivery wants the access stamp the
 * roll read hands out. The slug is looked up from the asset so a call site
 * needs only the id it already has. Empty for an unknown asset, and for a PIN
 * roll, whose read is refused before any stamp is issued.
 */
async function stampFor(assetId: string): Promise<Record<string, string>> {
  const [row] = await app.db
    .select({ slug: schema.rolls.slug })
    .from(schema.assets)
    .innerJoin(schema.captures, eq(schema.captures.id, schema.assets.captureId))
    .innerJoin(schema.rolls, eq(schema.rolls.id, schema.captures.rollId))
    .where(eq(schema.assets.id, assetId))
    .limit(1);
  if (row === undefined) return {};
  const opened = await app.inject({ method: 'GET', url: `/api/rolls/${row.slug}` });
  const stamp = opened.cookies.find((c) => c.name === 'kino_rolls');
  return stamp === undefined ? {} : { cookie: `kino_rolls=${stamp.value}` };
}

async function createRoll(body: Record<string, unknown> = {}): Promise<CreatedRollResponse> {
  const res = await app.inject({
    method: 'POST',
    url: '/api/host/rolls',
    payload: { title: `Feed roll ${RUN}`, ...body },
  });
  expect(res.statusCode).toBe(201);
  const created = res.json<CreatedRollResponse>();
  createdRollIds.push(created.rollId);
  return created;
}

interface CaptureFixture {
  id: string;
  /** Sets BOTH `capturedAt` and `createdAt` unless `capturedAt` says otherwise. */
  createdAt?: Date;
  /** The shutter time on its own — the feed's sort key. */
  capturedAt?: Date;
  visible?: boolean;
  deletedAt?: Date | null;
}

/** Inserts capture rows straight into the table, in one statement. */
async function insertCaptures(rollId: string, fixtures: readonly CaptureFixture[]): Promise<void> {
  if (fixtures.length === 0) return;
  await app.db.insert(schema.captures).values(
    fixtures.map((fixture) => ({
      id: fixture.id,
      captureUuid: randomUUID(),
      rollId,
      deviceId: device.deviceId,
      mode: 'wiggle',
      capturedAt: fixture.capturedAt ?? fixture.createdAt ?? new Date(),
      frameCount: 4,
      resolution: '1600x1200',
      status: 'ready',
      visible: fixture.visible ?? true,
      deletedAt: fixture.deletedAt ?? null,
      ...(fixture.createdAt === undefined ? {} : { createdAt: fixture.createdAt }),
    })),
  );
}

interface AssetFixture {
  role: string;
  frameIndex?: number;
  /**
   * A DERIVED name, for a role that holds more than one row.
   *
   * Without it a fixture carrying a `frameIndex` is filed under `original/`,
   * which is right for `original-frame` and wrong for the per-camera `thumb`
   * the worker now writes — a derivative of a frame is still a derivative. It
   * doubles as the key this fixture's id is returned under, since `role` alone
   * no longer names one row.
   */
  name?: string;
  status?: string;
  mime?: string;
  width?: number | null;
  height?: number | null;
}

/** Inserts asset rows for a capture and returns `{role or name: assetId}`. */
async function insertAssets(
  rollId: string,
  captureId: string,
  fixtures: readonly AssetFixture[],
): Promise<Record<string, string>> {
  const rows = fixtures.map((fixture) => {
    const mime = fixture.mime ?? 'image/webp';
    const frameIndex = fixture.frameIndex ?? null;
    const derivedName = fixture.name ?? `${fixture.role}.${mime.split('/')[1] ?? 'bin'}`;
    const objectKey =
      fixture.name !== undefined || frameIndex === null
        ? derivedKey(rollId, captureId, derivedName)
        : originalKey(rollId, captureId, frameIndex);
    return {
      id: newId('asset'),
      captureId,
      role: fixture.role,
      frameIndex,
      mime,
      width: fixture.width === undefined ? 480 : fixture.width,
      height: fixture.height === undefined ? 360 : fixture.height,
      bytes: 1024,
      sha256: null,
      objectKey,
      status: fixture.status ?? 'ready',
    };
  });

  await app.db.insert(schema.assets).values(rows);

  const byRole: Record<string, string> = {};
  for (const [index, row] of rows.entries()) byRole[fixtures[index]?.name ?? row.role] = row.id;
  return byRole;
}

/** Puts real bytes at an asset's key so a presigned GET can be followed. */
async function storeBytes(assetId: string, body: Buffer): Promise<void> {
  const [row] = await app.db
    .select({ objectKey: schema.assets.objectKey, mime: schema.assets.mime })
    .from(schema.assets)
    .where(eq(schema.assets.id, assetId));
  if (row === undefined) throw new Error(`asset ${assetId} vanished`);

  await app.s3.send(
    new PutObjectCommand({
      Bucket: config.S3_BUCKET,
      Key: row.objectKey,
      Body: body,
      ContentType: row.mime,
    }),
  );
  storedKeys.push(row.objectKey);
}

interface AssetSummary {
  role: string;
  assetId: string;
  frameIndex: number | null;
  width: number | null;
  height: number | null;
}

interface CaptureView {
  captureId: string;
  mode: string;
  capturedAt: string;
  createdAt: string;
  assets: AssetSummary[];
}

interface FeedPage {
  items: CaptureView[];
  nextCursor: string | null;
  hasMore: boolean;
}

async function feed(
  slug: string,
  query: string = '',
  headers: Record<string, string> = {},
): Promise<FeedPage> {
  const res = await app.inject({
    method: 'GET',
    url: `/api/rolls/${slug}/captures${query}`,
    headers,
  });
  expect(res.statusCode).toBe(200);
  return res.json<FeedPage>();
}

/** Walks every page of a roll's feed and returns the capture ids in order. */
async function walk(slug: string, limit: number): Promise<{ ids: string[]; pages: number }> {
  const ids: string[] = [];
  let cursor: string | null = null;
  let pages = 0;

  for (;;) {
    const query = `?limit=${limit}${cursor === null ? '' : `&cursor=${encodeURIComponent(cursor)}`}`;
    const page: FeedPage = await feed(slug, query);
    pages += 1;
    ids.push(...page.items.map((item) => item.captureId));

    if (!page.hasMore) {
      expect(page.nextCursor).toBeNull();
      break;
    }
    expect(page.nextCursor).not.toBeNull();
    cursor = page.nextCursor;
    // A cursor that never advances would loop here forever.
    expect(pages).toBeLessThan(50);
  }

  return { ids, pages };
}

let migrated = false;

async function assertMigrated(): Promise<void> {
  const rows = await app.db.execute<{ table_name: string }>(sql`
    select table_name
      from information_schema.tables
     where table_schema = 'public'
       and table_name in ('captures', 'assets', 'rolls')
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
      await app.db.delete(schema.reactions).where(inArray(schema.reactions.captureId, captureIds));
      await app.db.delete(schema.assets).where(inArray(schema.assets.captureId, captureIds));
      await app.db.delete(schema.captures).where(inArray(schema.captures.id, captureIds));
    }
    await app.db.delete(schema.auditEvents).where(inArray(schema.auditEvents.rollId, createdRollIds));
    await app.db.delete(schema.rollDevices).where(inArray(schema.rollDevices.rollId, createdRollIds));
    await app.db.delete(schema.rolls).where(inArray(schema.rolls.id, createdRollIds));
  }
  if (migrated) {
    await app.db.delete(schema.devices).where(eq(schema.devices.serial, SERIAL));
  }
  await proxyApp.close();
  await app.close();
}, 60_000);

/* ------------------------------------------------------------ pagination -- */

describe('GET /api/rolls/:slug/captures — keyset pagination (06 §11)', () => {
  /**
   * 120 captures in 12 groups of 10 that share a `createdAt` to the millisecond.
   * A page boundary at 50 lands *inside* group 5, so a paginator that keys on
   * the timestamp alone either repeats or skips the rest of that group — which
   * is exactly the bug the id tiebreaker exists to prevent.
   */
  const TOTAL = 120;
  const GROUP = 10;

  let roll: CreatedRollResponse;
  let expected: string[];

  beforeAll(async () => {
    roll = await createRoll({ title: `Paginated ${RUN}` });

    const base = Date.UTC(2026, 7, 14, 20, 0, 0);
    const fixtures: CaptureFixture[] = Array.from({ length: TOTAL }, (_unused, i) => ({
      id: newId('cap'),
      createdAt: new Date(base + Math.floor(i / GROUP) * 1_000),
    }));
    await insertCaptures(roll.rollId, fixtures);

    // Newest first, id descending inside a tie — the order the route promises.
    expected = [...fixtures]
      .sort((a, b) => {
        const byTime = (b.createdAt?.getTime() ?? 0) - (a.createdAt?.getTime() ?? 0);
        return byTime !== 0 ? byTime : (a.id < b.id ? 1 : a.id > b.id ? -1 : 0);
      })
      .map((fixture) => fixture.id);
  }, 60_000);

  it('walks 120 captures in 3 pages with no overlap and no gaps', async () => {
    const { ids, pages } = await walk(roll.slug, 50);

    expect(pages).toBe(3);
    expect(ids).toHaveLength(TOTAL);
    expect(new Set(ids).size).toBe(TOTAL);
    expect(ids).toEqual(expected);
  });

  it('walks the same set at a page size that never aligns with the ties', async () => {
    // 7 divides neither 120 nor the 10-row tie groups, so every page boundary
    // lands mid-group.
    const { ids } = await walk(roll.slug, 7);

    expect(new Set(ids).size).toBe(TOTAL);
    expect(ids).toEqual(expected);
  });

  it('returns newest shutter time first', async () => {
    const page = await feed(roll.slug, '?limit=3');
    const times = page.items.map((item) => Date.parse(item.capturedAt));

    expect(times).toEqual([...times].sort((a, b) => b - a));
    expect(page.items[0]?.captureId).toBe(expected[0]);
  });

  /**
   * The phone report: a camera that was offline for the evening uploads its
   * backlog afterwards, and ordered by upload time two hundred old shots sat
   * on top of what guests had just taken. The keyset is `(captured_at, id)`,
   * so a late upload of an older shot files under its shutter time — on both
   * feeds, and across a page boundary.
   */
  it('files a late upload of an older shot by its shutter time, not its upload time', async () => {
    const backlog = await createRoll({ title: `Backlog ${RUN}` });
    const shot = Date.UTC(2026, 7, 15, 21, 0, 0);
    const uploaded = Date.UTC(2026, 7, 15, 23, 30, 0);
    // Six live shots, uploaded as they were taken.
    const live: CaptureFixture[] = Array.from({ length: 6 }, (_unused, i) => ({
      id: newId('cap'),
      createdAt: new Date(shot + (i + 10) * 60_000),
    }));
    // Three older shots that reached the API two and a half hours later.
    const late: CaptureFixture[] = Array.from({ length: 3 }, (_unused, i) => ({
      id: newId('cap'),
      capturedAt: new Date(shot + i * 60_000),
      createdAt: new Date(uploaded + i * 1_000),
    }));
    await insertCaptures(backlog.rollId, [...live, ...late]);

    const byShutter = [...live, ...late]
      .sort((a, b) => (b.capturedAt ?? b.createdAt)!.getTime() - (a.capturedAt ?? a.createdAt)!.getTime())
      .map((fixture) => fixture.id);

    // A page size that splits the late three from the live six mid-list.
    const { ids } = await walk(backlog.slug, 4);
    expect(ids).toEqual(byShutter);
    // The late three are the oldest shots, so they close the feed — newest of them first.
    expect(ids.slice(-3)).toEqual([...late].reverse().map((fixture) => fixture.id));

    // The host list walks the same keyset.
    const host = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${backlog.rollId}/captures?limit=100`,
      headers: bearer(backlog.hostToken),
    });
    expect(host.statusCode).toBe(200);
    expect(host.json<FeedPage>().items.map((item) => item.captureId)).toEqual(byShutter);
  });

  it('defaults to 50 and clamps the limit to 1..100', async () => {
    expect((await feed(roll.slug)).items).toHaveLength(FEED_LIMIT_DEFAULT);
    expect((await feed(roll.slug, '?limit=0')).items).toHaveLength(1);
    expect((await feed(roll.slug, '?limit=100000')).items).toHaveLength(FEED_LIMIT_MAX);
  });

  /**
   * The error message says "a whole number of rows", so the parser has to mean
   * it. `Number()` did not: `0x10` was 16, `5e1` was 50, and `-9` was an
   * integer that then got *clamped up* to 1 — a client that asked for minus
   * nine pages got one row and no indication anything was wrong with what it
   * sent. Clamping is for a number that is out of range, not for one that is
   * not a page size at all.
   */
  it.each(['fifty', '0x10', '5e1', '-9', '1.5', ' '])(
    'rejects limit=%j rather than guessing a page size',
    async (limit) => {
      const res = await app.inject({
        method: 'GET',
        url: `/api/rolls/${roll.slug}/captures?limit=${encodeURIComponent(limit)}`,
      });

      expect(res.statusCode).toBe(400);
      expect(res.json()).toMatchObject({ code: 'INVALID_LIMIT' });
    },
  );

  it('answers 400, not 500, for a tampered cursor', async () => {
    const good = (await feed(roll.slug, '?limit=5')).nextCursor;
    expect(good).not.toBeNull();

    const tampered = [
      'not-base64-at-all!!',
      Buffer.from('garbage').toString('base64url'),
      Buffer.from("2026-08-14T20:00:00Z|cap_x'; drop table captures; --").toString('base64url'),
      Buffer.from('|').toString('base64url'),
      // A real cursor with one character changed inside its payload.
      Buffer.from(
        Buffer.from(good ?? '', 'base64url').toString('utf8').replace(/\d\|/, 'X|'),
      ).toString('base64url'),
      '',
    ];

    for (const cursor of tampered) {
      const res = await app.inject({
        method: 'GET',
        url: `/api/rolls/${roll.slug}/captures?cursor=${encodeURIComponent(cursor)}`,
      });
      expect(res.statusCode).toBe(400);
      expect(res.json()).toMatchObject({ code: 'INVALID_CURSOR' });
    }
  });

  /**
   * PostgreSQL keeps microseconds; a JavaScript `Date` keeps milliseconds. A
   * cursor built from the truncated value skips every row that shares the
   * millisecond but not the microsecond — invisible at ms-spaced fixtures and
   * silently lossy on rows the server timestamps itself.
   */
  it('does not lose rows that share a capturedAt to the millisecond', async () => {
    const dense = await createRoll({ title: `Dense ${RUN}` });
    const ids: string[] = [];
    for (let i = 0; i < 8; i += 1) {
      const id = newId('cap');
      ids.push(id);
      // One statement each, so each row gets its own clock reading.
      await insertCaptures(dense.rollId, [{ id }]);
    }

    const walked = await walk(dense.slug, 2);
    expect(new Set(walked.ids).size).toBe(ids.length);
    expect([...walked.ids].sort()).toEqual([...ids].sort());
  });
});

/* ------------------------------------------------------- what a guest sees -- */

describe('GET /api/rolls/:slug/captures — visibility (03 §11)', () => {
  it('omits hidden and deleted captures while the host still counts the hidden ones', async () => {
    const roll = await createRoll({ title: `Moderated ${RUN}` });
    const shown = newId('cap');
    const hidden = newId('cap');
    const deleted = newId('cap');

    await insertCaptures(roll.rollId, [
      { id: shown },
      { id: hidden, visible: false },
      { id: deleted, deletedAt: new Date() },
    ]);

    const page = await feed(roll.slug);
    const ids = page.items.map((item) => item.captureId);
    expect(ids).toEqual([shown]);

    // Hide is not delete: the host's dashboard still knows the photo exists.
    const host = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}`,
      headers: bearer(roll.hostToken),
    });
    expect(host.statusCode).toBe(200);
    expect(host.json()).toMatchObject({ counts: { captures: 2, hidden: 1 } });
  });

  it('summarises only READY assets, and never the object key', async () => {
    const roll = await createRoll({ title: `Assets ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    const ids = await insertAssets(roll.rollId, captureId, [
      { role: 'thumb', width: 480, height: 360 },
      { role: 'wiggle-webp', status: 'pending' },
      { role: 'metadata', mime: 'application/json', width: null, height: null },
    ]);

    const res = await app.inject({ method: 'GET', url: `/api/rolls/${roll.slug}/captures` });
    expect(res.statusCode).toBe(200);

    const [item] = res.json<FeedPage>().items;
    const roles = (item?.assets ?? []).map((asset) => asset.role);
    expect(roles).toContain('thumb');
    expect(roles).not.toContain('wiggle-webp');

    const thumb = item?.assets.find((asset) => asset.role === 'thumb');
    expect(thumb).toEqual({
      role: 'thumb',
      assetId: ids['thumb'],
      frameIndex: null,
      width: 480,
      height: 360,
    });

    // 05 §6: an object key is a location, never a handle a guest is given.
    expect(res.body).not.toContain('rolls/');
    expect(res.body).not.toContain('objectKey');
    expect(res.body).not.toContain('.webp');
  });

  it('is empty, not an error, for a roll with nothing in it', async () => {
    const roll = await createRoll({ title: `Empty ${RUN}` });
    const page = await feed(roll.slug);

    expect(page).toEqual({ items: [], nextCursor: null, hasMore: false });
  });

  it('reports no further page when the roll holds exactly `limit` captures', async () => {
    const roll = await createRoll({ title: `Exact page ${RUN}` });
    const limit = 5;
    const base = Date.parse('2026-08-01T12:00:00.000Z');
    await insertCaptures(
      roll.rollId,
      Array.from({ length: limit }, (_unused, n) => ({
        id: newId('cap'),
        createdAt: new Date(base + n * 1_000),
      })),
    );

    // The query reads limit + 1 rows to know; five rows is not six.
    const exact = await feed(roll.slug, `?limit=${limit}`);
    expect(exact.items).toHaveLength(limit);
    expect(exact.hasMore).toBe(false);
    expect(exact.nextCursor).toBeNull();

    // One fewer per page and the same roll does have more.
    const short = await feed(roll.slug, `?limit=${limit - 1}`);
    expect(short.items).toHaveLength(limit - 1);
    expect(short.hasMore).toBe(true);
    expect(short.nextCursor).not.toBeNull();
  });

  it('carries X-Robots-Tag like the rest of the guest URL space', async () => {
    const roll = await createRoll({ title: `Robots ${RUN}` });
    const res = await app.inject({ method: 'GET', url: `/api/rolls/${roll.slug}/captures` });

    expect(res.headers['x-robots-tag']).toBe('noindex, nofollow');
  });
});

describe('GET /api/rolls/:slug/captures/:captureId', () => {
  it('returns the capture with all of its ready assets', async () => {
    const roll = await createRoll({ title: `Detail ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    await insertAssets(roll.rollId, captureId, [
      { role: 'thumb' },
      { role: 'kino-still', mime: 'image/jpeg' },
      { role: 'original-frame', frameIndex: 1, mime: 'image/jpeg' },
      { role: 'wiggle-mp4', mime: 'video/mp4', status: 'pending' },
    ]);

    const res = await app.inject({
      method: 'GET',
      url: `/api/rolls/${roll.slug}/captures/${captureId}`,
    });
    expect(res.statusCode).toBe(200);

    const body = res.json<{
      captureId: string;
      reactionCount: number;
      reacted: boolean;
      assets: { role: string; frameIndex: number | null }[];
    }>();
    expect(body.captureId).toBe(captureId);
    expect(body.reactionCount).toBe(0);
    expect(body.reacted).toBe(false);
    expect(body.assets.map((asset) => asset.role).sort()).toEqual([
      'kino-still',
      'original-frame',
      'thumb',
    ]);
    expect(res.body).not.toContain('rolls/');
    expect(body.assets.find((asset) => asset.role === 'original-frame')?.frameIndex).toBe(1);
  });

  it('gives a guest the per-camera thumbs, the capture-level one first', async () => {
    /**
     * The worker writes one `thumb` per camera plus the capture's own
     * (`worker/src/jobs/thumbnail.ts`). Nothing on the way to a guest may drop
     * the per-camera rows — the strip and the 2x2 have nothing small to draw
     * without them — and nothing may reorder the capture-level one out of
     * first place, because every feed tile picks its poster by role.
     */
    const roll = await createRoll({ title: `Frame thumbs ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    await insertAssets(roll.rollId, captureId, [
      { role: 'thumb', width: 720, height: 540 },
      ...[1, 2, 3, 4].map((camera) => ({
        role: 'thumb',
        frameIndex: camera,
        name: `frames/thumb-cam-0${String(camera)}.webp`,
        width: 720,
        height: 540,
      })),
      ...[1, 2, 3, 4].map((camera) => ({
        role: 'original-frame',
        frameIndex: camera,
        mime: 'image/jpeg',
        width: 1600,
        height: 1200,
      })),
    ]);

    const res = await app.inject({
      method: 'GET',
      url: `/api/rolls/${roll.slug}/captures/${captureId}`,
    });
    expect(res.statusCode).toBe(200);

    const thumbs = res
      .json<{ assets: { role: string; frameIndex: number | null; assetId: string }[] }>()
      .assets.filter((asset) => asset.role === 'thumb');

    // NULLS FIRST: the capture's own tile leads, then the cameras in order.
    expect(thumbs.map((asset) => asset.frameIndex)).toEqual([null, 1, 2, 3, 4]);
    // Five distinct rows, not one row named five times.
    expect(new Set(thumbs.map((asset) => asset.assetId)).size).toBe(5);
    expect(res.body).not.toContain('rolls/');

    // And each of them is actually fetchable by a guest — an id in the feed
    // that only ever 404s is worse than no id at all.
    for (const thumb of thumbs) {
      await storeBytes(thumb.assetId, Buffer.from(`cam ${String(thumb.frameIndex)}`));
      const asset = await app.inject({
        method: 'GET',
        url: `/api/assets/${thumb.assetId}/content`,
        headers: await stampFor(thumb.assetId),
      });
      expect([200, 302]).toContain(asset.statusCode);
    }
  });

  it('404s a hidden, a deleted and a foreign roll’s capture alike', async () => {
    const roll = await createRoll({ title: `Detail gates ${RUN}` });
    const other = await createRoll({ title: `Somebody else ${RUN}` });

    const hidden = newId('cap');
    const deleted = newId('cap');
    const foreign = newId('cap');
    await insertCaptures(roll.rollId, [
      { id: hidden, visible: false },
      { id: deleted, deletedAt: new Date() },
    ]);
    await insertCaptures(other.rollId, [{ id: foreign }]);

    for (const captureId of [hidden, deleted, foreign, 'cap_does_not_exist']) {
      const res = await app.inject({
        method: 'GET',
        url: `/api/rolls/${roll.slug}/captures/${captureId}`,
      });
      // Identical answers: a different status for the foreign id would turn this
      // route into an oracle for captures in rolls the caller cannot read.
      expect(res.statusCode).toBe(404);
      expect(res.json()).toMatchObject({ code: 'CAPTURE_NOT_FOUND' });
    }
  });
});

/** The `kino_guest` cookies on a response — the anonymous identity, nothing else. */
const guestCookies = (response: { cookies: { name: string }[] }): { name: string }[] =>
  response.cookies.filter((cookie) => cookie.name === 'kino_guest');

describe('GET /api/rolls/:slug/picks', () => {
  /** One heart from a guest nobody has seen before: no cookie, so a new session. */
  async function heart(slug: string, captureId: string): Promise<void> {
    const response = await app.inject({ method: 'POST', url: `/api/rolls/${slug}/captures/${captureId}/react` });
    expect(response.statusCode).toBe(200);
  }

  it('lists the hearted photographs of the whole roll, most hearts first', async () => {
    const roll = await createRoll({ title: `Picks ${RUN}`, reactionsEnabled: true });
    const [one, three, none, hidden, older] = [1, 2, 3, 4, 5].map(() => newId('cap'));
    await insertCaptures(roll.rollId, [
      { id: one!, capturedAt: new Date('2026-12-30T20:00:00Z') },
      { id: three! },
      { id: none! },
      { id: hidden!, visible: false },
      { id: older!, capturedAt: new Date('2026-12-30T19:00:00Z') },
    ]);
    await heart(roll.slug, one!);
    await heart(roll.slug, older!);
    for (let n = 0; n < 3; n += 1) await heart(roll.slug, three!);
    // A hidden photograph keeps its heart in the table and stays off the list.
    await app.db.insert(schema.reactions).values(
      (await app.db.select().from(schema.reactions).where(eq(schema.reactions.captureId, one!))).map((row) => ({
        ...row,
        id: newId('reaction'),
        captureId: hidden!,
      })),
    );

    const response = await app.inject({ method: 'GET', url: `/api/rolls/${roll.slug}/picks` });
    expect(response.statusCode).toBe(200);
    const items = (response.json() as { items: Array<{ captureId: string; reactionCount: number }> }).items;
    // Three hearts first; the tie at one heart goes to the newer photograph.
    expect(items.map((item) => [item.captureId, item.reactionCount])).toEqual([
      [three, 3],
      [one, 1],
      [older, 1],
    ]);
  });

  it('is empty on a roll with hearts off', async () => {
    const roll = await createRoll({ title: `Picks off ${RUN}`, reactionsEnabled: false });
    await insertCaptures(roll.rollId, [{ id: newId('cap') }]);
    const response = await app.inject({ method: 'GET', url: `/api/rolls/${roll.slug}/picks` });
    expect(response.json()).toEqual({ items: [] });
  });
});

describe('POST /api/rolls/:slug/captures/:captureId/react', () => {
  it('creates an anonymous session, exposes its state, and toggles the heart off again', async () => {
    const roll = await createRoll({ title: `Reactions ${RUN}`, reactionsEnabled: true });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);

    const first = await app.inject({
      method: 'POST',
      url: `/api/rolls/${roll.slug}/captures/${captureId}/react`,
    });
    expect(first.statusCode).toBe(200);
    expect(first.json()).toEqual({ reactionCount: 1, reacted: true });
    const cookie = first.cookies.find((candidate) => candidate.name === 'kino_guest');
    expect(cookie).toMatchObject({ httpOnly: true, sameSite: 'Lax', path: '/api/rolls/' });
    const headers = { cookie: `${cookie?.name ?? ''}=${cookie?.value ?? ''}` };

    const detail = await app.inject({
      method: 'GET',
      url: `/api/rolls/${roll.slug}/captures/${captureId}`,
      headers,
    });
    expect(detail.json()).toMatchObject({ reactionCount: 1, reacted: true });

    const second = await app.inject({
      method: 'POST',
      url: `/api/rolls/${roll.slug}/captures/${captureId}/react`,
      headers,
    });
    expect(second.json()).toEqual({ reactionCount: 0, reacted: false });
  });

  it('enforces the Roll switch and capture visibility without creating a reaction', async () => {
    const disabled = await createRoll({ title: `No reactions ${RUN}`, reactionsEnabled: false });
    const captureId = newId('cap');
    await insertCaptures(disabled.rollId, [{ id: captureId }]);

    const disabledResponse = await app.inject({
      method: 'POST',
      url: `/api/rolls/${disabled.slug}/captures/${captureId}/react`,
    });
    expect(disabledResponse.statusCode).toBe(409);
    expect(disabledResponse.json()).toMatchObject({ code: 'REACTIONS_DISABLED' });
    // No anonymous identity was minted. Named specifically rather than asserting
    // "no cookies at all": every guest roll read also carries the roll access
    // stamp, which is issued by the slug gate and says nothing about a guest.
    expect(guestCookies(disabledResponse)).toHaveLength(0);

    const enabled = await createRoll({ title: `Hidden reaction ${RUN}`, reactionsEnabled: true });
    const hidden = newId('cap');
    await insertCaptures(enabled.rollId, [{ id: hidden, visible: false }]);
    const hiddenResponse = await app.inject({
      method: 'POST',
      url: `/api/rolls/${enabled.slug}/captures/${hidden}/react`,
    });
    expect(hiddenResponse.statusCode).toBe(404);
    expect(hiddenResponse.json()).toMatchObject({ code: 'CAPTURE_NOT_FOUND' });
    expect(guestCookies(hiddenResponse)).toHaveLength(0);
  });
});

/* ------------------------------------------------------------ the PIN gate -- */

describe('the PIN gate covers the feed, the detail and the asset (03 §9)', () => {
  it('401s all three routes without the cookie, and opens all three with it', async () => {
    const roll = await createRoll({ title: `Locked ${RUN}`, pin: '4821' });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    const ids = await insertAssets(roll.rollId, captureId, [{ role: 'thumb' }]);

    const urls = [
      `/api/rolls/${roll.slug}/captures`,
      `/api/rolls/${roll.slug}/captures/${captureId}`,
      `/api/assets/${ids['thumb'] ?? ''}/content`,
    ];

    for (const url of urls) {
      const res = await app.inject({ method: 'GET', url });
      expect(res.statusCode).toBe(401);
      expect(res.json()).toMatchObject({ code: 'PIN_REQUIRED' });
    }

    const unlock = await app.inject({
      method: 'POST',
      url: `/api/rolls/${roll.slug}/pin`,
      payload: { pin: '4821' },
    });
    expect(unlock.statusCode).toBe(200);
    const cookie = unlock.cookies.find((c) => c.name === `kino_pin_${roll.rollId}`);
    const headers = { cookie: `${cookie?.name ?? ''}=${cookie?.value ?? ''}` };

    // In the order a browser makes them: the roll read hands out the access
    // stamp, and the asset read needs it beside the PIN cookie.
    let jar = headers.cookie;
    for (const url of urls) {
      const res = await app.inject({ method: 'GET', url, headers: { cookie: jar } });
      // The asset route redirects; the two JSON routes answer 200.
      expect([200, 302]).toContain(res.statusCode);
      const stamp = res.cookies.find((c) => c.name === 'kino_rolls');
      if (stamp !== undefined) jar = `${headers.cookie}; kino_rolls=${stamp.value}`;
    }
  });

  /**
   * The asset route lives outside `/api/rolls/:slug`, so it cannot reuse
   * `guestRollAccess` — it has to reach the same verdict from the asset id. A
   * cookie minted for one roll must not open another's asset.
   */
  it('does not accept another roll’s PIN cookie', async () => {
    const locked = await createRoll({ title: `Locked A ${RUN}`, pin: '4821' });
    const decoy = await createRoll({ title: `Locked B ${RUN}`, pin: '4821' });

    const captureId = newId('cap');
    await insertCaptures(locked.rollId, [{ id: captureId }]);
    const ids = await insertAssets(locked.rollId, captureId, [{ role: 'thumb' }]);

    const unlock = await app.inject({
      method: 'POST',
      url: `/api/rolls/${decoy.slug}/pin`,
      payload: { pin: '4821' },
    });
    const cookie = unlock.cookies.find((c) => c.name === `kino_pin_${decoy.rollId}`);

    const res = await app.inject({
      method: 'GET',
      url: `/api/assets/${ids['thumb'] ?? ''}/content`,
      headers: { cookie: `${cookie?.name ?? ''}=${cookie?.value ?? ''}` },
    });

    expect(res.statusCode).toBe(401);
    expect(res.json()).toMatchObject({ code: 'PIN_REQUIRED' });
  });
});

/* ------------------------------------------------------- asset delivery -- */

describe('GET /api/assets/:assetId/content', () => {
  it('redirects to a presigned URL on the storage endpoint, valid for 60 s', async () => {
    const roll = await createRoll({ title: `Delivery ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    const ids = await insertAssets(roll.rollId, captureId, [{ role: 'thumb' }]);

    const res = await app.inject({
      method: 'GET',
      url: `/api/assets/${ids['thumb'] ?? ''}/content`,
      headers: await stampFor(ids['thumb'] ?? ''),
    });

    expect(res.statusCode).toBe(302);
    const location = new URL(res.headers['location'] as string);
    const endpoint = new URL(config.S3_ENDPOINT);
    expect(location.host).toBe(endpoint.host);
    expect(location.protocol).toBe(endpoint.protocol);

    expect(location.searchParams.get('X-Amz-Expires')).toBe(String(ASSET_URL_TTL_SECONDS));
    expect(ASSET_URL_TTL_SECONDS).toBe(60);
    expect(location.searchParams.get('X-Amz-Signature')).toBeTruthy();
    // A signature is what authorizes the fetch — the key alone must not (05 §6).
    expect(location.searchParams.get('response-content-disposition')).toBe('inline');

    expect(res.headers['cache-control']).toBe('private, max-age=55');
    expect(res.headers['x-robots-tag']).toBe('noindex, nofollow');
  });

  /**
   * Browsers and service workers DO cache a 302 that carries an explicit
   * `Cache-Control`, so a cache lifetime at or above the signature's lifetime
   * means a re-requested `<img>` replays the stored Location, follows an expired
   * signature and renders a broken tile until the cache entry ages out. Task
   * 28's PWA caches this exact route.
   *
   * Asserted on the constants, not just the header, so editing *either* number
   * the wrong way fails here rather than in production.
   */
  it('never caches a redirect for longer than its signature is valid', () => {
    expect(ASSET_CACHE_MAX_AGE_SECONDS).toBeLessThan(ASSET_URL_TTL_SECONDS);
    expect(ASSET_CACHE_CONTROL).toBe(`private, max-age=${ASSET_CACHE_MAX_AGE_SECONDS}`);
    // `private` matters as much as the age: the URL is signed for one requester.
    expect(ASSET_CACHE_CONTROL.startsWith('private,')).toBe(true);
  });

  it('signs a URL that storage actually honours', async () => {
    const roll = await createRoll({ title: `Round trip ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    const ids = await insertAssets(roll.rollId, captureId, [{ role: 'thumb' }]);
    const body = randomBytes(64);
    await storeBytes(ids['thumb'] ?? '', body);

    const res = await app.inject({
      method: 'GET',
      url: `/api/assets/${ids['thumb'] ?? ''}/content`,
      headers: await stampFor(ids['thumb'] ?? ''),
    });
    expect(res.statusCode).toBe(302);

    const fetched = await fetch(res.headers['location'] as string);
    expect(fetched.status).toBe(200);
    expect(Buffer.from(await fetched.arrayBuffer()).equals(body)).toBe(true);
  }, 30_000);

  it('streams authorized bytes through the API when production storage is private', async () => {
    const roll = await createRoll({ title: `Proxy round trip ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    const ids = await insertAssets(roll.rollId, captureId, [{ role: 'thumb' }]);
    const body = randomBytes(64);
    await storeBytes(ids['thumb'] ?? '', body);

    const response = await proxyApp.inject({
      method: 'GET',
      url: `/api/assets/${ids['thumb'] ?? ''}/content`,
      headers: await stampFor(ids['thumb'] ?? ''),
    });
    expect(response.statusCode).toBe(200);
    expect(response.headers['location']).toBeUndefined();
    expect(response.headers['content-type']).toContain('image/webp');
    expect(response.headers['content-disposition']).toBe('inline');
    expect(response.rawPayload.equals(body)).toBe(true);
  }, 30_000);

  it('404s an unknown asset, an unready asset, and a deleted capture’s assets', async () => {
    const roll = await createRoll({ title: `Gone ${RUN}` });
    const deletedCapture = newId('cap');
    const liveCapture = newId('cap');
    await insertCaptures(roll.rollId, [
      { id: deletedCapture, deletedAt: new Date() },
      { id: liveCapture },
    ]);
    const gone = await insertAssets(roll.rollId, deletedCapture, [{ role: 'thumb' }]);
    const pending = await insertAssets(roll.rollId, liveCapture, [
      { role: 'thumb', status: 'pending' },
    ]);

    const missing = await app.inject({ method: 'GET', url: '/api/assets/asset_nope/content' });
    expect(missing.statusCode).toBe(404);
    expect(missing.json()).toMatchObject({ code: 'ASSET_NOT_FOUND' });

    const trashed = await app.inject({
      method: 'GET',
      url: `/api/assets/${gone['thumb'] ?? ''}/content`,
      headers: await stampFor(gone['thumb'] ?? ''),
    });
    expect(trashed.statusCode).toBe(404);
    expect(trashed.json()).toMatchObject({ code: 'ASSET_NOT_FOUND' });

    const unready = await app.inject({
      method: 'GET',
      url: `/api/assets/${pending['thumb'] ?? ''}/content`,
      headers: await stampFor(pending['thumb'] ?? ''),
    });
    expect(unready.statusCode).toBe(409);
    expect(unready.json()).toMatchObject({ code: 'ASSET_NOT_READY' });
  });

  it('404s a hidden capture’s assets', async () => {
    const roll = await createRoll({ title: `Hidden asset ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId, visible: false }]);
    const ids = await insertAssets(roll.rollId, captureId, [{ role: 'thumb' }]);

    const res = await app.inject({
      method: 'GET',
      url: `/api/assets/${ids['thumb'] ?? ''}/content`,
      headers: await stampFor(ids['thumb'] ?? ''),
    });
    expect(res.statusCode).toBe(404);
  });
});

/* --------------------------------------------- the guest asset surface -- */

/**
 * Every declared asset role, enumerated against the guest audience.
 *
 * A list of roles rather than a test per role, and asserted **exhaustively**
 * against `ASSET_ROLES`: the bug this covers is a role nobody thought about.
 * `metadata` was published to guests for exactly that reason, and five more
 * roles are declared that no worker produces yet — so a role added to the schema
 * with no decision made about it fails the first expectation here.
 */
describe('which asset roles a guest may see (05 \u00a76)', () => {
  /** The engineering record. Not pixels, and not the guest's to read. */
  const HOST_ONLY: readonly string[] = ['metadata'];
  const GUEST_ROLES = ASSET_ROLES.filter((role) => !HOST_ONLY.includes(role));

  const mimeFor = (role: string): string => {
    if (role === 'metadata') return 'application/json';
    if (role === 'wiggle-mp4') return 'video/mp4';
    if (role === 'gif') return 'image/gif';
    if (role === 'original-frame' || role === 'contact-sheet') return 'image/jpeg';
    return 'image/webp';
  };

  it('accounts for every role in ASSET_ROLES, so a new one cannot slip through unjudged', () => {
    for (const role of ASSET_ROLES) {
      expect(guestMaySeeRole(role), `role ${role} has no decision`).toBe(!HOST_ONLY.includes(role));
    }
  });

  it('names the pixel roles in the feed and omits the host-only ones', async () => {
    const roll = await createRoll({ title: `Roles ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    const ids = await insertAssets(
      roll.rollId,
      captureId,
      ASSET_ROLES.map((role) => ({
        role,
        mime: mimeFor(role),
        ...(role === 'original-frame' ? { frameIndex: 1 } : {}),
      })),
    );

    const detail = await app.inject({
      method: 'GET',
      url: `/api/rolls/${roll.slug}/captures/${captureId}`,
    });
    expect(detail.statusCode).toBe(200);
    const named = detail.json<{ assets: { role: string }[] }>().assets.map((a) => a.role);

    expect([...named].sort()).toEqual([...GUEST_ROLES].sort());

    // The page feed answers the same, from the same predicate.
    const page = await feed(roll.slug);
    const inFeed = (page.items[0]?.assets ?? []).map((asset) => asset.role);
    for (const role of HOST_ONLY) expect(inFeed).not.toContain(role);

    // And knowing the id of a host-only asset does not make it fetchable: 404,
    // the same answer as an id that was never real, so the refusal itself tells
    // a guest nothing.
    for (const role of HOST_ONLY) {
      const res = await app.inject({
        method: 'GET',
        url: `/api/assets/${ids[role] ?? ''}/content`,
        headers: await stampFor(ids[role] ?? ''),
      });
      expect(res.statusCode).toBe(404);
      expect(res.json()).toMatchObject({ code: 'ASSET_NOT_FOUND' });
    }

    // Every guest role is deliverable, which is the other half of the contract:
    // an id the feed names is an id that can be fetched.
    for (const role of GUEST_ROLES) {
      const res = await app.inject({
        method: 'GET',
        url: `/api/assets/${ids[role] ?? ''}/content`,
        headers: await stampFor(ids[role] ?? ''),
      });
      expect(res.statusCode, `role ${role} was not deliverable`).toBe(302);
    }
  });

  /**
   * `metadata.json` is the host's own record — GPS EXIF, the device serial, the
   * object key of every original — so the host token has to open it. Refusing
   * the guest is only correct if somebody can still read it.
   */
  it('serves a host-only role to the roll host and to nobody else', async () => {
    const roll = await createRoll({ title: `Host metadata ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    const ids = await insertAssets(roll.rollId, captureId, [
      { role: 'metadata', mime: 'application/json', width: null, height: null },
    ]);
    const url = `/api/assets/${ids['metadata'] ?? ''}/content`;

    const asHost = await app.inject({ method: 'GET', url, headers: bearer(roll.hostToken) });
    expect(asHost.statusCode).toBe(302);

    // Another roll's host token is not this roll's host.
    const other = await createRoll({ title: `Other host ${RUN}` });
    const asOtherHost = await app.inject({
      method: 'GET',
      url,
      headers: bearer(other.hostToken),
    });
    expect(asOtherHost.statusCode).toBe(404);
  });
});

/* ------------------------------------------------ regenerating the link -- */

/**
 * Rotating the slug has to revoke the *assets* too, or "regenerate guest link"
 * revokes the door and leaves the windows open: the asset route is addressed by
 * asset id and derives the roll from the asset, so every id the leaked link
 * already handed out would keep serving bytes.
 */
describe('POST /api/host/rolls/:rollId/regenerate-slug revokes asset access', () => {
  it('403s an assetId that was readable before the slug was regenerated', async () => {
    const roll = await createRoll({ title: `Revoked ${RUN}` });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    const ids = await insertAssets(roll.rollId, captureId, [{ role: 'thumb' }]);
    const assetUrl = `/api/assets/${ids['thumb'] ?? ''}/content`;

    // A guest opens the roll through the link it was given, and the tile loads.
    const opened = await app.inject({ method: 'GET', url: `/api/rolls/${roll.slug}` });
    expect(opened.statusCode).toBe(200);
    const stamp = opened.cookies.find((c) => c.name === 'kino_rolls');
    expect(stamp).toMatchObject({ httpOnly: true, path: '/' });
    const stale = { cookie: `${stamp?.name ?? ''}=${stamp?.value ?? ''}` };
    expect((await app.inject({ method: 'GET', url: assetUrl, headers: stale })).statusCode).toBe(
      302,
    );

    // The id alone opens nothing, on a roll whose link was never regenerated:
    // a photo link pasted into a chat is not a way in.
    const bare = await app.inject({ method: 'GET', url: assetUrl });
    expect(bare.statusCode).toBe(403);
    expect(bare.json()).toMatchObject({ code: 'ACCESS_REVOKED' });
    // Nor does a stamp for a different roll.
    const elsewhere = await createRoll({ title: `Elsewhere ${RUN}` });
    const other = (await app.inject({ method: 'GET', url: `/api/rolls/${elsewhere.slug}` })).cookies.find(
      (c) => c.name === 'kino_rolls',
    );
    expect(
      (
        await app.inject({
          method: 'GET',
          url: assetUrl,
          headers: { cookie: `kino_rolls=${other?.value ?? ''}` },
        })
      ).statusCode,
    ).toBe(403);

    // The host regenerates the link.
    const regenerated = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/regenerate-slug`,
      headers: bearer(roll.hostToken),
    });
    expect(regenerated.statusCode).toBe(200);
    const fresh = regenerated.json<{ slug: string }>().slug;
    expect(fresh).not.toBe(roll.slug);

    // The old slug is gone, and — the point of this test — so is the asset the
    // guest already held the id of, with the stamp it was issued under.
    expect((await app.inject({ method: 'GET', url: `/api/rolls/${roll.slug}` })).statusCode).toBe(
      404,
    );
    for (const headers of [stale, {}]) {
      const res = await app.inject({ method: 'GET', url: assetUrl, headers });
      expect(res.statusCode).toBe(403);
      expect(res.json()).toMatchObject({ code: 'ACCESS_REVOKED' });
    }

    // A guest that opens the roll through the NEW link gets a fresh stamp and
    // the same asset back: this revokes a link, it does not delete photographs.
    const reopened = await app.inject({ method: 'GET', url: `/api/rolls/${fresh}` });
    expect(reopened.statusCode).toBe(200);
    const current = reopened.cookies.find((c) => c.name === 'kino_rolls');
    const renewed = { cookie: `${current?.name ?? ''}=${current?.value ?? ''}` };
    expect((await app.inject({ method: 'GET', url: assetUrl, headers: renewed })).statusCode).toBe(
      302,
    );

    // The host never needed a stamp: it is the host who revoked the link.
    expect(
      (await app.inject({ method: 'GET', url: assetUrl, headers: bearer(roll.hostToken) }))
        .statusCode,
    ).toBe(302);
  });
});

describe('downloads by host permission (03 \u00a725)', () => {
  async function rollWithAssets(
    downloadsEnabled: boolean,
  ): Promise<{ roll: CreatedRollResponse; ids: Record<string, string> }> {
    const roll = await createRoll({ title: `Downloads ${downloadsEnabled} ${RUN}`, downloadsEnabled });
    const captureId = newId('cap');
    await insertCaptures(roll.rollId, [{ id: captureId }]);
    const ids = await insertAssets(roll.rollId, captureId, [
      { role: 'thumb' },
      { role: 'wiggle-preview' },
      { role: 'wiggle-webp' },
      { role: 'kino-still', mime: 'image/jpeg' },
      { role: 'original-frame', frameIndex: 1, mime: 'image/jpeg' },
      // A role no worker produces yet. It is exactly the case an allow-list of
      // gated roles would have served for free.
      { role: 'wiggle-mp4', mime: 'video/mp4' },
    ]);
    return { roll, ids };
  }

  const content = async (assetId: string, query = ''): Promise<ReturnType<typeof app.inject>> =>
    app.inject({
      method: 'GET',
      url: `/api/assets/${assetId}/content${query}`,
      headers: await stampFor(assetId),
    });

  it('refuses an original frame while the thumb still serves', async () => {
    const { ids } = await rollWithAssets(false);

    const original = await content(ids['original-frame'] ?? '');
    expect(original.statusCode).toBe(403);
    expect(original.json()).toMatchObject({ code: 'DOWNLOADS_DISABLED' });

    // The gallery still renders: viewing is not downloading.
    for (const role of ['thumb', 'wiggle-webp', 'kino-still']) {
      const res = await content(ids[role] ?? '');
      expect(res.statusCode).toBe(302);
    }
  });

  it('refuses a KINO still asked for as an attachment but serves it inline', async () => {
    const { ids } = await rollWithAssets(false);

    const inline = await content(ids['kino-still'] ?? '');
    expect(inline.statusCode).toBe(302);
    expect(new URL(inline.headers['location'] as string).searchParams.get(
      'response-content-disposition',
    )).toBe('inline');

    const download = await content(ids['kino-still'] ?? '', '?download=1');
    expect(download.statusCode).toBe(403);
    expect(download.json()).toMatchObject({ code: 'DOWNLOADS_DISABLED' });
  });

  it('never gates a thumb or a wiggle preview, even asked for as an attachment', async () => {
    const { ids } = await rollWithAssets(false);

    for (const role of ['thumb', 'wiggle-preview']) {
      const res = await content(ids[role] ?? '', '?download=1');
      expect(res.statusCode).toBe(302);
      expect(
        new URL(res.headers['location'] as string).searchParams.get('response-content-disposition'),
      ).toMatch(/^attachment; filename=/);
    }
  });

  /**
   * The gate is an exception list, not an allow-list, and this is the test that
   * says so. `wiggle-mp4`, `gif`, `contact-sheet`, `enhanced-still` and
   * `enhanced-wiggle` are all declared in `ASSET_ROLES` with no worker producing
   * them yet; under a list of *gated* roles every one of them would have been
   * downloadable from a roll with downloads switched off, the moment it first
   * appeared, with nothing failing to say so.
   */
  it('gates a role that no worker produces yet, rather than serving it', async () => {
    const off = await rollWithAssets(false);

    const refused = await content(off.ids['wiggle-mp4'] ?? '', '?download=1');
    expect(refused.statusCode).toBe(403);
    expect(refused.json()).toMatchObject({ code: 'DOWNLOADS_DISABLED' });

    // Still viewable inline: gating a download is not hiding the capture.
    expect((await content(off.ids['wiggle-mp4'] ?? '')).statusCode).toBe(302);
    // And gated only by the switch, not by the role — the host can turn it on.
    const on = await rollWithAssets(true);
    expect((await content(on.ids['wiggle-mp4'] ?? '', '?download=1')).statusCode).toBe(302);
  });

  it('serves originals as attachments once the host allows downloads', async () => {
    const { ids } = await rollWithAssets(true);

    const res = await content(ids['original-frame'] ?? '');
    expect(res.statusCode).toBe(302);
    const disposition = new URL(res.headers['location'] as string).searchParams.get(
      'response-content-disposition',
    );
    // An original is never a display asset: asking for it *is* asking to keep it.
    expect(disposition).toMatch(/^attachment; filename=/);
    expect(disposition).toContain('cam-01');

    const still = await content(ids['kino-still'] ?? '', '?download=1');
    expect(still.statusCode).toBe(302);
  });

  /** Task 19's PWA needs this to decide whether to draw the download control. */
  it('tells the guest whether downloads are on', async () => {
    const off = await createRoll({ title: `Flag off ${RUN}`, downloadsEnabled: false });
    const on = await createRoll({ title: `Flag on ${RUN}` });

    const readFlag = async (slug: string): Promise<unknown> => {
      const res = await app.inject({ method: 'GET', url: `/api/rolls/${slug}` });
      expect(res.statusCode).toBe(200);
      return res.json<{ downloadsEnabled: unknown }>().downloadsEnabled;
    };

    expect(await readFlag(off.slug)).toBe(false);
    expect(await readFlag(on.slug)).toBe(true);
  });
});
