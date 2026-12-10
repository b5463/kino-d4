import { createHash, randomBytes, randomUUID } from 'node:crypto';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { and, eq, inArray, sql } from 'drizzle-orm';
import { ListMultipartUploadsCommand } from '@aws-sdk/client-s3';
import type { FastifyInstance, LightMyRequestResponse } from 'fastify';
import { buildServer } from '../src/server';
import { loadConfig } from '../src/config';
import { newId } from '../src/ids';
import { PART_SIZE } from '../src/uploads/uploads';
import { derivedKey, originalKey } from '../src/uploads/objectKeys';
import * as schema from '../src/db/schema';

/**
 * Audit findings on the device upload path and asset delivery (#283): capture
 * ownership (6), the frame index bound (12), the host's own hidden assets (7),
 * a guest render of an asset that already exists (3), and the upload session
 * races (15, 17, 18). Real database and real MinIO, like uploads.test.ts.
 */
const RUN = randomBytes(4).toString('hex');
const app: FastifyInstance = buildServer({ ...loadConfig(), LOG_LEVEL: 'silent' });
const SERIALS = [`KD4-OWN-${RUN}-A`, `KD4-OWN-${RUN}-B`];
const createdRollIds: string[] = [];

interface Device {
  deviceId: string;
  deviceToken: string;
}
interface Roll {
  rollId: string;
  slug: string;
  hostToken: string;
}

let owner: Device;
let other: Device;

const bearer = (token: string): Record<string, string> => ({ authorization: `Bearer ${token}` });
const sha256Hex = (body: Buffer): string => createHash('sha256').update(body).digest('hex');

async function register(serial: string): Promise<Device> {
  const res = await app.inject({
    method: 'POST',
    url: '/api/studio/devices/register',
    headers: bearer(app.config.PROVISIONING_TOKEN),
    payload: { serial, product: 'KINO D4', hardwareRevision: 'v1' },
  });
  expect(res.statusCode).toBe(200);
  return res.json<Device>();
}

async function createRoll(): Promise<Roll> {
  const res = await app.inject({
    method: 'POST',
    url: '/api/device/rolls',
    headers: bearer(owner.deviceToken),
    payload: { title: `Ownership ${RUN}` },
  });
  expect(res.statusCode).toBe(201);
  const roll = res.json<Roll>();
  createdRollIds.push(roll.rollId);
  return roll;
}

async function newCapture(rollId: string): Promise<string> {
  const res = await app.inject({
    method: 'POST',
    url: `/api/device/rolls/${rollId}/captures`,
    headers: bearer(owner.deviceToken),
    payload: {
      schema: 'kino.capture',
      version: 1,
      id: `cap_local_${randomUUID()}`,
      captureUuid: randomUUID(),
      deviceId: owner.deviceId,
      mode: 'wiggle',
      capturedAt: new Date().toISOString(),
      frameCount: 4,
      resolution: '1600x1200',
      status: 'created',
      visible: true,
    },
  });
  expect(res.statusCode).toBe(201);
  return res.json<{ captureId: string }>().captureId;
}

async function initAsset(
  captureId: string,
  body: Record<string, unknown>,
  token = owner.deviceToken,
): Promise<LightMyRequestResponse> {
  return app.inject({
    method: 'POST',
    url: `/api/device/captures/${captureId}/assets/init`,
    headers: bearer(token),
    payload: body,
  });
}

async function putPart(uploadId: string, partNo: number, body: Buffer): Promise<LightMyRequestResponse> {
  return app.inject({
    method: 'PUT',
    url: `/api/device/uploads/${uploadId}/parts/${partNo}`,
    headers: { ...bearer(owner.deviceToken), 'content-type': 'application/octet-stream' },
    payload: body,
  });
}

/** A capture row with one ready asset of `role`, written directly. */
async function seedCapture(
  rollId: string,
  role: string,
  overrides: Partial<typeof schema.captures.$inferInsert> = {},
): Promise<{ captureId: string; assetId: string }> {
  const captureId = newId('cap');
  await app.db.insert(schema.captures).values({
    id: captureId,
    captureUuid: randomUUID(),
    rollId,
    deviceId: owner.deviceId,
    mode: 'wiggle',
    capturedAt: new Date(),
    frameCount: 4,
    resolution: '1600x1200',
    status: 'ready',
    visible: true,
    ...overrides,
  });
  const assetId = newId('asset');
  await app.db.insert(schema.assets).values({
    id: assetId,
    captureId,
    role,
    frameIndex: role === 'original-frame' ? 1 : null,
    mime: role === 'wiggle-mp4' ? 'video/mp4' : 'image/jpeg',
    bytes: 1024,
    objectKey:
      role === 'original-frame'
        ? originalKey(rollId, captureId, 1)
        : derivedKey(rollId, captureId, `${role}.${role === 'wiggle-mp4' ? 'mp4' : 'jpg'}`),
    status: 'ready',
  });
  return { captureId, assetId };
}

beforeAll(async () => {
  await app.ready();
  owner = await register(SERIALS[0]!);
  other = await register(SERIALS[1]!);
}, 60_000);

afterAll(async () => {
  if (createdRollIds.length > 0) {
    const captureIds = (
      await app.db
        .select({ id: schema.captures.id })
        .from(schema.captures)
        .where(inArray(schema.captures.rollId, createdRollIds))
    ).map((row) => row.id);
    if (captureIds.length > 0) {
      await app.db.execute(sql`
        delete from upload_parts where upload_id in (
          select us.id from upload_sessions us join assets a on a.id = us.asset_id
           where a.capture_id in ${captureIds})`);
      await app.db.execute(sql`
        delete from upload_sessions where asset_id in (
          select id from assets where capture_id in ${captureIds})`);
      await app.db
        .delete(schema.processingEvents)
        .where(inArray(schema.processingEvents.captureId, captureIds));
      await app.db.delete(schema.assets).where(inArray(schema.assets.captureId, captureIds));
      await app.db.delete(schema.captures).where(inArray(schema.captures.id, captureIds));
    }
    await app.db.delete(schema.auditEvents).where(inArray(schema.auditEvents.rollId, createdRollIds));
    await app.db.delete(schema.rollDevices).where(inArray(schema.rollDevices.rollId, createdRollIds));
    await app.db.delete(schema.rolls).where(inArray(schema.rolls.id, createdRollIds));
  }
  await app.db.delete(schema.devices).where(inArray(schema.devices.serial, SERIALS));
  await app.close();
}, 60_000);

describe('capture ownership (finding 6)', () => {
  it('lets a camera that joined by slug read, but not write, another camera’s capture', async () => {
    const roll = await createRoll();
    const captureId = await newCapture(roll.rollId);

    const joined = await app.inject({
      method: 'POST',
      url: '/api/device/rolls/join',
      headers: bearer(other.deviceToken),
      payload: { slug: roll.slug },
    });
    expect(joined.statusCode).toBeLessThan(300);

    const body = Buffer.from('not the owner');
    const init = await initAsset(
      captureId,
      { role: 'thumb', mime: 'image/webp', bytes: body.length, sha256: sha256Hex(body) },
      other.deviceToken,
    );
    expect(init.statusCode).toBe(403);
    expect(init.json()).toMatchObject({ code: 'DEVICE_NOT_CAPTURE_OWNER' });

    // No asset row was created by the refused init.
    const rows = await app.db
      .select({ id: schema.assets.id })
      .from(schema.assets)
      .where(and(eq(schema.assets.captureId, captureId), eq(schema.assets.role, 'thumb')));
    expect(rows).toEqual([]);

    const status = await app.inject({
      method: 'GET',
      url: `/api/device/captures/${captureId}/status`,
      headers: bearer(other.deviceToken),
    });
    expect(status.statusCode).toBe(200);
  });
});

describe('frame index bound (finding 12)', () => {
  it('refuses a frame past the capture’s frame count, and one past int4', async () => {
    const roll = await createRoll();
    const captureId = await newCapture(roll.rollId);
    const body = Buffer.from('frame');
    const base = { role: 'original-frame', mime: 'image/jpeg', bytes: 5, sha256: sha256Hex(body) };

    for (const frameIndex of [5, 2 ** 31]) {
      const res = await initAsset(captureId, { ...base, frameIndex });
      expect(res.statusCode, String(frameIndex)).toBe(400);
      expect(res.json()).toMatchObject({ code: 'FRAME_INDEX_OUT_OF_RANGE' });
    }
    expect((await initAsset(captureId, { ...base, frameIndex: 4 })).statusCode).toBe(200);
  });
});

describe('host delivery of hidden and gated assets (finding 7)', () => {
  it('serves the host a hidden capture’s asset and an original with downloads off', async () => {
    const roll = await createRoll();
    await app.db
      .update(schema.rolls)
      .set({ downloadsEnabled: false })
      .where(eq(schema.rolls.id, roll.rollId));
    const hidden = await seedCapture(roll.rollId, 'thumb', { visible: false });
    const trashed = await seedCapture(roll.rollId, 'thumb', { deletedAt: new Date() });
    const original = await seedCapture(roll.rollId, 'original-frame');

    // A guest who opened the roll: the access stamp is on every asset read.
    const opened = await app.inject({ method: 'GET', url: `/api/rolls/${roll.slug}` });
    const stamp = opened.cookies.find((c) => c.name === 'kino_rolls');
    const guestHeaders = { cookie: `kino_rolls=${stamp?.value ?? ''}` };

    for (const { assetId } of [hidden, trashed]) {
      const guest = await app.inject({
        method: 'GET',
        url: `/api/assets/${assetId}/content`,
        headers: guestHeaders,
      });
      expect(guest.statusCode).toBe(404);
      const host = await app.inject({
        method: 'GET',
        url: `/api/assets/${assetId}/content`,
        headers: bearer(roll.hostToken),
      });
      expect(host.statusCode).toBe(302);
    }

    const guestDownload = await app.inject({
      method: 'GET',
      url: `/api/assets/${original.assetId}/content?download=1`,
      headers: guestHeaders,
    });
    expect(guestDownload.statusCode).toBe(403);
    expect(guestDownload.json()).toMatchObject({ code: 'DOWNLOADS_DISABLED' });
    const hostDownload = await app.inject({
      method: 'GET',
      url: `/api/assets/${original.assetId}/content?download=1`,
      headers: bearer(roll.hostToken),
    });
    expect(hostDownload.statusCode).toBe(302);
  });
});

describe('guest render of a ready asset (finding 3)', () => {
  it('answers 200 and queues nothing when the MP4 already exists', async () => {
    const roll = await createRoll();
    const { captureId } = await seedCapture(roll.rollId, 'wiggle-mp4');

    const res = await app.inject({
      method: 'POST',
      url: `/api/rolls/${roll.slug}/captures/${captureId}/renders`,
      payload: { role: 'wiggle-mp4' },
    });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toMatchObject({ role: 'wiggle-mp4', job: 'render-wiggle-mp4' });

    const queued = await app.db
      .select({ id: schema.processingEvents.id })
      .from(schema.processingEvents)
      .where(eq(schema.processingEvents.captureId, captureId));
    expect(queued).toEqual([]);
  });
});

describe('upload session races (findings 15, 17, 18)', () => {
  it('restarts the reaper clock on a re-open (15)', async () => {
    const roll = await createRoll();
    const captureId = await newCapture(roll.rollId);
    const first = Buffer.from('first body');
    const init = await initAsset(captureId, {
      role: 'thumb',
      mime: 'image/webp',
      bytes: first.length,
      sha256: sha256Hex(first),
    });
    expect(init.statusCode).toBe(200);
    const { uploadId } = init.json<{ uploadId: string }>();
    await app.db
      .update(schema.uploadSessions)
      .set({ createdAt: sql`now() - interval '2 days'` })
      .where(eq(schema.uploadSessions.id, uploadId));

    const second = Buffer.from('second, different body');
    const reopened = await initAsset(captureId, {
      role: 'thumb',
      mime: 'image/webp',
      bytes: second.length,
      sha256: sha256Hex(second),
    });
    expect(reopened.statusCode).toBe(200);
    expect(reopened.json<{ uploadId: string }>().uploadId).toBe(uploadId);

    const [row] = await app.db
      .select({ age: sql<string>`extract(epoch from now() - ${schema.uploadSessions.createdAt})` })
      .from(schema.uploadSessions)
      .where(eq(schema.uploadSessions.id, uploadId));
    expect(Number(row?.age)).toBeLessThan(60);
  });

  it('leaves one multipart in storage after two concurrent re-inits (17)', async () => {
    const roll = await createRoll();
    const captureId = await newCapture(roll.rollId);
    const bodies = ['a', 'bb', 'ccc'].map((text) => Buffer.from(`body ${text}`));
    const init = (body: Buffer): Promise<LightMyRequestResponse> =>
      initAsset(captureId, {
        role: 'thumb',
        mime: 'image/webp',
        bytes: body.length,
        sha256: sha256Hex(body),
      });

    expect((await init(bodies[0]!)).statusCode).toBe(200);
    const raced = await Promise.all([init(bodies[1]!), init(bodies[2]!)]);
    for (const res of raced) expect([200, 409]).toContain(res.statusCode);

    const [session] = await app.db
      .select({ key: schema.assets.objectKey, s3UploadId: schema.uploadSessions.s3UploadId })
      .from(schema.uploadSessions)
      .innerJoin(schema.assets, eq(schema.assets.id, schema.uploadSessions.assetId))
      .where(eq(schema.assets.captureId, captureId));
    if (session === undefined) throw new Error('no session row');

    const listed = await app.s3.send(
      new ListMultipartUploadsCommand({ Bucket: app.config.S3_BUCKET, Prefix: session.key }),
    );
    const live = (listed.Uploads ?? []).filter((upload) => upload.Key === session.key);
    expect(live.map((upload) => upload.UploadId)).toEqual([session.s3UploadId]);
  });

  it('refuses the concurrent part that would outgrow the declared size (18)', async () => {
    const roll = await createRoll();
    const captureId = await newCapture(roll.rollId);
    const declared = PART_SIZE + 16;
    const init = await initAsset(captureId, {
      role: 'original-frame',
      frameIndex: 1,
      mime: 'image/jpeg',
      bytes: declared,
      sha256: 'a'.repeat(64),
    });
    expect(init.statusCode).toBe(200);
    const { uploadId } = init.json<{ uploadId: string }>();

    const part = Buffer.alloc(PART_SIZE, 1);
    const results = await Promise.all([putPart(uploadId, 1, part), putPart(uploadId, 2, part)]);
    const codes = results.map((res) => res.statusCode).sort();
    // Each part alone fits; both together are 2 x PART_SIZE against PART_SIZE + 16.
    expect(codes[0]).toBe(200);
    expect(codes[1]).toBeGreaterThanOrEqual(400);
  }, 60_000);
});
