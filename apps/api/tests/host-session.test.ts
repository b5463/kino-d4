import { createHmac, hkdfSync, randomBytes } from 'node:crypto';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { eq, inArray } from 'drizzle-orm';
import { DeleteObjectCommand, PutObjectCommand } from '@aws-sdk/client-s3';
import type { FastifyInstance, LightMyRequestResponse } from 'fastify';
import { buildServer } from '../src/server';
import { loadConfig } from '../src/config';
import { newId } from '../src/ids';
import {
  EXPORT_LINK_TTL_SECONDS,
  exportLinkValid,
  exportObjectKey,
  signedExportContentUrl,
} from '../src/exports/exports';
import { redactSlug } from '../src/logging';
import { reissueHostToken } from '../src/rolls/rolls';
import * as schema from '../src/db/schema';

/**
 * The host's cookie session, replacing the host link, removing a camera, and
 * the export routes that let a browser stream the ZIP (#283). Real database,
 * Redis and MinIO, like the suites beside it.
 */
const RUN = randomBytes(4).toString('hex');
const config = { ...loadConfig(), LOG_LEVEL: 'silent' as const };
const app: FastifyInstance = buildServer(config);
const proxyApp: FastifyInstance = buildServer({ ...config, OBJECT_DELIVERY: 'proxy' });
/** Production's registration rule: a serial that holds a live token is refused. */
const strictApp: FastifyInstance = buildServer({
  ...config,
  DEVICE_REGISTRATION_MODE: 'first-write-wins',
});

const createdRollIds: string[] = [];
const createdSerials: string[] = [];
const storedKeys: string[] = [];

interface Roll {
  rollId: string;
  slug: string;
  hostToken: string;
  hostUrl: string;
}
interface Device {
  deviceId: string;
  deviceToken: string;
}

const bearer = (token: string): Record<string, string> => ({ authorization: `Bearer ${token}` });
const CSRF = { 'x-kino-host': '1' };

async function createRoll(title = `Session ${RUN}`): Promise<Roll> {
  const res = await app.inject({ method: 'POST', url: '/api/host/rolls', payload: { title } });
  expect(res.statusCode).toBe(201);
  const roll = res.json<Roll>();
  createdRollIds.push(roll.rollId);
  return roll;
}

async function register(
  serial: string,
  server: FastifyInstance = app,
): Promise<LightMyRequestResponse> {
  if (!createdSerials.includes(serial)) createdSerials.push(serial);
  return server.inject({
    method: 'POST',
    url: '/api/studio/devices/register',
    headers: bearer(config.PROVISIONING_TOKEN),
    payload: { serial, product: 'KINO D4', hardwareRevision: 'v1' },
  });
}

async function join(device: Device, slug: string): Promise<void> {
  const res = await app.inject({
    method: 'POST',
    url: '/api/device/rolls/join',
    headers: bearer(device.deviceToken),
    payload: { slug },
  });
  expect(res.statusCode).toBe(200);
}

/** The `kino_host` cookie a response set, as a request header. */
function hostCookie(res: LightMyRequestResponse): Record<string, string> {
  const cookie = res.cookies.find((c) => c.name === 'kino_host');
  expect(cookie).toBeDefined();
  return { cookie: `kino_host=${cookie?.value ?? ''}` };
}

async function signIn(roll: Roll, body?: Record<string, unknown>): Promise<LightMyRequestResponse> {
  return app.inject({
    method: 'POST',
    url: '/api/host/session',
    headers: bearer(roll.hostToken),
    ...(body === undefined ? {} : { payload: body }),
  });
}

async function insertCapture(
  rollId: string,
  deviceId: string,
  extra: Partial<typeof schema.captures.$inferInsert> = {},
): Promise<string> {
  const id = newId('cap');
  await app.db.insert(schema.captures).values({
    id,
    captureUuid: `${RUN}-${id}`,
    rollId,
    deviceId,
    mode: 'wiggle',
    capturedAt: new Date(),
    frameCount: 4,
    resolution: '2048x1536',
    status: 'ready',
    ...extra,
  });
  return id;
}

beforeAll(async () => {
  await Promise.all([app.ready(), proxyApp.ready(), strictApp.ready()]);
});

afterAll(async () => {
  for (const key of storedKeys) {
    await app.s3
      .send(new DeleteObjectCommand({ Bucket: config.S3_BUCKET, Key: key }))
      .catch(() => undefined);
  }
  if (createdRollIds.length > 0) {
    await app.db
      .delete(schema.auditEvents)
      .where(inArray(schema.auditEvents.rollId, createdRollIds));
    await app.db.delete(schema.exportJobs).where(inArray(schema.exportJobs.rollId, createdRollIds));
    const captureIds = (
      await app.db
        .select({ id: schema.captures.id })
        .from(schema.captures)
        .where(inArray(schema.captures.rollId, createdRollIds))
    ).map((row) => row.id);
    if (captureIds.length > 0) {
      await app.db.delete(schema.assets).where(inArray(schema.assets.captureId, captureIds));
      await app.db.delete(schema.captures).where(inArray(schema.captures.id, captureIds));
    }
    await app.db
      .delete(schema.rollDevices)
      .where(inArray(schema.rollDevices.rollId, createdRollIds));
    await app.db.delete(schema.rolls).where(inArray(schema.rolls.id, createdRollIds));
  }
  if (createdSerials.length > 0) {
    // Device-level audit rows (re-registration after a revoke) carry no roll.
    const deviceIds = (
      await app.db
        .select({ id: schema.devices.id })
        .from(schema.devices)
        .where(inArray(schema.devices.serial, createdSerials))
    ).map((row) => row.id);
    if (deviceIds.length > 0) {
      await app.db.delete(schema.auditEvents).where(inArray(schema.auditEvents.target, deviceIds));
    }
    await app.db.delete(schema.devices).where(inArray(schema.devices.serial, createdSerials));
  }
  await Promise.all([app.close(), proxyApp.close(), strictApp.close()]);
});

describe('POST /api/host/session: the cookie session', () => {
  it('trades the host link token for an httpOnly, SameSite=Strict cookie kept 30 days', async () => {
    const roll = await createRoll();
    const res = await signIn(roll);
    expect(res.statusCode).toBe(200);
    expect(res.json()).toMatchObject({
      rollId: roll.rollId,
      session: { cookie: true, keepSignedIn: true },
    });

    const cookie = res.cookies.find((c) => c.name === 'kino_host');
    expect(cookie).toMatchObject({
      httpOnly: true,
      sameSite: 'Strict',
      path: '/api',
      maxAge: 30 * 24 * 60 * 60,
    });
    // The body never repeats the credential.
    expect(res.payload).not.toContain(roll.hostToken);
  });

  it('opens the dashboard and the roll routes with the cookie alone', async () => {
    const roll = await createRoll();
    const headers = hostCookie(await signIn(roll));

    const session = await app.inject({ method: 'GET', url: '/api/host/session', headers });
    expect(session.statusCode).toBe(200);
    expect(session.json()).toMatchObject({
      rollId: roll.rollId,
      session: { cookie: true, keepSignedIn: true },
    });

    const byId = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}`,
      headers,
    });
    expect(byId.statusCode).toBe(200);
  });

  it('sets a session cookie, with no lifetime, when keepSignedIn is false', async () => {
    const roll = await createRoll();
    const res = await signIn(roll, { keepSignedIn: false });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toMatchObject({ session: { keepSignedIn: false } });
    const cookie = res.cookies.find((c) => c.name === 'kino_host');
    expect(cookie?.maxAge).toBeUndefined();
    expect(cookie?.expires).toBeUndefined();

    // And the cookie itself carries the choice to the next page load.
    const again = await app.inject({
      method: 'GET',
      url: '/api/host/session',
      headers: hostCookie(res),
    });
    expect(again.json()).toMatchObject({ session: { keepSignedIn: false } });
  });

  it('refuses a cookie-authenticated write that lacks the x-kino-host header', async () => {
    const roll = await createRoll();
    const headers = hostCookie(await signIn(roll));
    const url = `/api/host/rolls/${roll.rollId}`;

    const bare = await app.inject({ method: 'PATCH', url, headers, payload: { title: 'Forged' } });
    expect(bare.statusCode).toBe(403);
    expect(bare.json()).toMatchObject({ code: 'HOST_HEADER_REQUIRED' });

    const withHeader = await app.inject({
      method: 'PATCH',
      url,
      headers: { ...headers, ...CSRF },
      payload: { title: 'Renamed by the host' },
    });
    expect(withHeader.statusCode).toBe(200);
    expect(withHeader.json()).toMatchObject({ title: 'Renamed by the host' });

    // A bearer needs no such header: another site cannot make a browser send one.
    const viaBearer = await app.inject({
      method: 'PATCH',
      url,
      headers: bearer(roll.hostToken),
      payload: { title: 'Renamed again' },
    });
    expect(viaBearer.statusCode).toBe(200);
  });

  it('rejects an unsigned cookie and a cookie for another roll', async () => {
    const roll = await createRoll();
    const other = await createRoll();
    const forged = await app.inject({
      method: 'GET',
      url: '/api/host/session',
      headers: { cookie: `kino_host=p.${roll.hostToken}` },
    });
    expect(forged.statusCode).toBe(401);

    const headers = hostCookie(await signIn(other));
    const wrongRoll = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}`,
      headers,
    });
    expect(wrongRoll.statusCode).toBe(403);
  });

  it('rejects an unknown body key and an unknown token', async () => {
    const roll = await createRoll();
    expect((await signIn(roll, { remember: true })).statusCode).toBe(400);
    const bad = await app.inject({
      method: 'POST',
      url: '/api/host/session',
      headers: bearer(`hrt_${randomBytes(32).toString('base64url')}`),
    });
    expect(bad.statusCode).toBe(401);
    expect(bad.cookies.find((c) => c.name === 'kino_host')).toBeUndefined();
  });

  it('DELETE clears the cookie and needs no credential', async () => {
    const res = await app.inject({ method: 'DELETE', url: '/api/host/session' });
    expect(res.statusCode).toBe(204);
    const cleared = res.cookies.find((c) => c.name === 'kino_host');
    expect(cleared).toMatchObject({ value: '', path: '/api' });
  });

  it('serves the host a hidden capture’s asset on the cookie, and no guest', async () => {
    const roll = await createRoll();
    const headers = hostCookie(await signIn(roll));
    const device = (await register(`KD4-HS-${RUN}-IMG`)).json<Device>();
    const captureId = await insertCapture(roll.rollId, device.deviceId, { visible: false });
    const assetId = newId('asset');
    await app.db.insert(schema.assets).values({
      id: assetId,
      captureId,
      role: 'thumb',
      mime: 'image/webp',
      objectKey: `rolls/${roll.rollId}/captures/${captureId}/derived/thumb-${RUN}.webp`,
      status: 'ready',
    });

    const url = `/api/assets/${assetId}/content`;
    expect((await app.inject({ method: 'GET', url })).statusCode).toBe(403);
    expect((await app.inject({ method: 'GET', url, headers })).statusCode).toBe(302);
  });
});

describe('POST /api/host/rolls/:rollId/host-link: replace the host link', () => {
  it('issues a new link, kills the old token at once, and audits it', async () => {
    const roll = await createRoll();
    const res = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/host-link`,
      headers: bearer(roll.hostToken),
    });
    expect(res.statusCode).toBe(200);
    expect(res.headers['cache-control']).toBe('no-store');
    const issued = res.json<{ hostToken: string; hostUrl: string }>();
    expect(issued.hostToken).toMatch(/^hrt_/);
    expect(issued.hostToken).not.toBe(roll.hostToken);
    expect(issued.hostUrl.endsWith(`/host#token=${issued.hostToken}`)).toBe(true);
    // A bearer caller holds no cookie, so none is set for it.
    expect(res.cookies.find((c) => c.name === 'kino_host')).toBeUndefined();

    const old = await app.inject({
      method: 'GET',
      url: '/api/host/session',
      headers: bearer(roll.hostToken),
    });
    expect(old.statusCode).toBe(401);
    const oldById = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}`,
      headers: bearer(roll.hostToken),
    });
    expect(oldById.statusCode).toBe(403);

    const fresh = await app.inject({
      method: 'GET',
      url: '/api/host/session',
      headers: bearer(issued.hostToken),
    });
    expect(fresh.statusCode).toBe(200);
    expect(fresh.json()).toMatchObject({ rollId: roll.rollId });

    const audit = await app.db
      .select({ action: schema.auditEvents.action, target: schema.auditEvents.target })
      .from(schema.auditEvents)
      .where(eq(schema.auditEvents.rollId, roll.rollId));
    // No token and no hash in the trail.
    expect(audit).toEqual([{ action: 'roll.host-link-reissued', target: null }]);
  });

  it('lets one of two concurrent replaces win; the other gets 409 and no token', async () => {
    const roll = await createRoll();
    const call = (): Promise<LightMyRequestResponse> =>
      app.inject({
        method: 'POST',
        url: `/api/host/rolls/${roll.rollId}/host-link`,
        headers: bearer(roll.hostToken),
      });
    const results = await Promise.all([call(), call()]);
    const codes = results.map((res) => res.statusCode).sort();
    // Either the loser's guard already saw the new hash (403), or it passed the
    // guard and lost at the conditional update (409). Never two 200s.
    expect(codes[0]).toBe(200);
    expect([403, 409]).toContain(codes[1]);
    const winner = results.find((res) => res.statusCode === 200);
    const loser = results.find((res) => res.statusCode !== 200);
    expect(loser?.json<Record<string, unknown>>().hostToken).toBeUndefined();
    const live = winner?.json<{ hostToken: string }>().hostToken ?? '';
    const session = await app.inject({ method: 'GET', url: '/api/host/session', headers: bearer(live) });
    expect(session.statusCode).toBe(200);
    const audit = await app.db
      .select({ action: schema.auditEvents.action })
      .from(schema.auditEvents)
      .where(eq(schema.auditEvents.rollId, roll.rollId));
    expect(audit).toHaveLength(1);
  });

  it('answers 409 when the presented token is no longer the stored one', async () => {
    const roll = await createRoll();
    // Swap the hash under a caller that already passed the guard.
    const issued = await reissueHostToken(app, roll.rollId, roll.hostToken);
    expect(issued).not.toBe('stale');
    expect(await reissueHostToken(app, roll.rollId, roll.hostToken)).toBe('stale');
    expect(await reissueHostToken(app, 'roll_missing', roll.hostToken)).toBeNull();
  });

  it('moves a cookie session to the new token and keeps its lifetime choice', async () => {
    const roll = await createRoll();
    const headers = hostCookie(await signIn(roll, { keepSignedIn: false }));

    const res = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/host-link`,
      headers: { ...headers, ...CSRF },
    });
    expect(res.statusCode).toBe(200);
    const moved = res.cookies.find((c) => c.name === 'kino_host');
    expect(moved?.maxAge).toBeUndefined();

    // The old cookie is dead; the one this answer set is live.
    expect(
      (await app.inject({ method: 'GET', url: '/api/host/session', headers })).statusCode,
    ).toBe(401);
    const next = await app.inject({
      method: 'GET',
      url: '/api/host/session',
      headers: hostCookie(res),
    });
    expect(next.statusCode).toBe(200);
    expect(next.json()).toMatchObject({ session: { keepSignedIn: false } });
  });

  it('is refused for another roll’s host, for a device token and for nobody', async () => {
    const roll = await createRoll();
    const other = await createRoll();
    const device = (await register(`KD4-HS-${RUN}-DEV`)).json<Device>();
    const url = `/api/host/rolls/${roll.rollId}/host-link`;
    const as = async (headers: Record<string, string>): Promise<number> =>
      (await app.inject({ method: 'POST', url, headers })).statusCode;

    expect(await as(bearer(other.hostToken))).toBe(403);
    expect(await as(bearer(device.deviceToken))).toBe(403);
    expect(await as({})).toBe(401);
    // The roll's own token still works: nothing was replaced.
    const still = await app.inject({
      method: 'GET',
      url: '/api/host/session',
      headers: bearer(roll.hostToken),
    });
    expect(still.statusCode).toBe(200);
  });
});

describe('removing a camera from a roll', () => {
  const current = (device: Device): Promise<LightMyRequestResponse> =>
    app.inject({
      method: 'GET',
      url: '/api/device/rolls/current',
      headers: bearer(device.deviceToken),
    });
  const heartbeat = (device: Device, roll: Roll): Promise<LightMyRequestResponse> =>
    app.inject({
      method: 'POST',
      url: `/api/device/rolls/${roll.rollId}/heartbeat`,
      headers: bearer(device.deviceToken),
      payload: {},
    });
  const joinRes = (device: Device, slug: string): Promise<LightMyRequestResponse> =>
    app.inject({
      method: 'POST',
      url: '/api/device/rolls/join',
      headers: bearer(device.deviceToken),
      payload: { slug },
    });
  const hostCall = (
    action: 'remove' | 'allow' | 'revoke',
    roll: Roll,
    deviceId: string,
    headers: Record<string, string> = bearer(roll.hostToken),
  ): Promise<LightMyRequestResponse> =>
    app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/cameras/${encodeURIComponent(deviceId)}/${action}`,
      headers,
    });
  const remove = (roll: Roll, deviceId: string, headers?: Record<string, string>) =>
    hostCall('remove', roll, deviceId, headers);
  const allow = (roll: Roll, deviceId: string, headers?: Record<string, string>) =>
    hostCall('allow', roll, deviceId, headers);
  const studioRevoke = (serial: string): Promise<LightMyRequestResponse> =>
    app.inject({
      method: 'POST',
      url: '/api/studio/devices/revoke',
      headers: bearer(config.PROVISIONING_TOKEN),
      payload: { serial },
    });
  const rollAudit = (roll: Roll) =>
    app.db
      .select({ action: schema.auditEvents.action, target: schema.auditEvents.target })
      .from(schema.auditEvents)
      .where(eq(schema.auditEvents.rollId, roll.rollId))
      .orderBy(schema.auditEvents.at);

  it('removes the camera from this roll only; the host of roll A cannot stop it on roll B', async () => {
    const rollA = await createRoll();
    const rollB = await createRoll();
    const serial = `KD4-HS-${RUN}-CAM`;
    const device = (await register(serial)).json<Device>();
    await join(device, rollA.slug);
    await join(device, rollB.slug);

    const before = await app.inject({
      method: 'GET',
      url: `/api/host/rolls/${rollA.rollId}`,
      headers: bearer(rollA.hostToken),
    });
    expect(before.json<{ cameras: unknown[] }>().cameras).toEqual([
      expect.objectContaining({ deviceId: device.deviceId, serial, removed: false, tokenRevoked: false }),
    ]);

    const res = await remove(rollA, device.deviceId);
    expect(res.statusCode).toBe(200);
    expect(res.json<{ cameras: unknown[] }>().cameras).toEqual([
      expect.objectContaining({ deviceId: device.deviceId, removed: true, tokenRevoked: false }),
    ]);

    // Roll A refuses it with the answer the camera's queue halts on.
    const refused = await heartbeat(device, rollA);
    expect(refused.statusCode).toBe(403);
    expect(refused.json()).toMatchObject({ code: 'DEVICE_NOT_IN_ROLL' });
    // Roll B, and the token, are untouched.
    expect((await heartbeat(device, rollB)).statusCode).toBe(200);
    const listed = await current(device);
    expect(listed.statusCode).toBe(200);
    expect(listed.json<{ rolls: { rollId: string }[] }>().rolls.map((r) => r.rollId)).toEqual([
      rollB.rollId,
    ]);
    const [row] = await app.db
      .select({ tokenRevokedAt: schema.devices.tokenRevokedAt })
      .from(schema.devices)
      .where(eq(schema.devices.id, device.deviceId));
    expect(row?.tokenRevokedAt).toBeNull();

    // Twice is once: the second call changes nothing and writes no second row.
    expect((await remove(rollA, device.deviceId)).statusCode).toBe(200);
    expect(await rollAudit(rollA)).toEqual([
      { action: 'roll.camera-removed', target: device.deviceId },
    ]);
    expect(await rollAudit(rollB)).toEqual([]);

    // Removal is sticky: typing the code again does not bring it back.
    const roll = rollA;
    const rejoin = await joinRes(device, roll.slug);
    expect(rejoin.statusCode).toBe(403);
    expect(rejoin.json()).toMatchObject({ code: 'DEVICE_NOT_IN_ROLL' });
    expect((await heartbeat(device, roll)).statusCode).toBe(403);

    const back = await allow(roll, device.deviceId);
    expect(back.statusCode).toBe(200);
    expect(back.json<{ cameras: unknown[] }>().cameras).toEqual([
      expect.objectContaining({ deviceId: device.deviceId, removed: false }),
    ]);
    expect((await heartbeat(device, roll)).statusCode).toBe(200);
    expect((await joinRes(device, roll.slug)).statusCode).toBe(200);

    // Allowing a camera that is not removed changes nothing and is not audited.
    expect((await allow(roll, device.deviceId)).statusCode).toBe(200);
    expect(await rollAudit(roll)).toEqual([
      { action: 'roll.camera-removed', target: device.deviceId },
      { action: 'roll.camera-allowed', target: device.deviceId },
    ]);
  });

  it('removes the camera that created the roll, which has no join row', async () => {
    const device = (await register(`KD4-HS-${RUN}-OWN`)).json<Device>();
    const made = await app.inject({
      method: 'POST',
      url: '/api/device/rolls',
      headers: bearer(device.deviceToken),
      payload: { title: `Camera made ${RUN}` },
    });
    const roll = made.json<Roll>();
    createdRollIds.push(roll.rollId);

    expect((await remove(roll, device.deviceId)).statusCode).toBe(200);
    expect((await heartbeat(device, roll)).statusCode).toBe(403);
    expect((await joinRes(device, roll.slug)).statusCode).toBe(403);
    // The token still works; this roll is just no longer its.
    const listed = await current(device);
    expect(listed.statusCode).toBe(200);
    expect(listed.json<{ rolls: unknown[] }>().rolls).toEqual([]);

    expect((await allow(roll, device.deviceId)).statusCode).toBe(200);
    expect((await heartbeat(device, roll)).statusCode).toBe(200);
  });

  it('answers 404 for a camera that is not on the roll, and leaves it working', async () => {
    const roll = await createRoll();
    const stranger = (await register(`KD4-HS-${RUN}-OUT`)).json<Device>();

    for (const id of [stranger.deviceId, 'dev_nope', 'not-an-id', "dev_x' or 1=1"]) {
      for (const call of [remove, allow]) {
        const res = await call(roll, id);
        expect(res.statusCode, id).toBe(404);
        expect(res.json()).toMatchObject({ code: 'CAMERA_NOT_ON_ROLL' });
      }
    }
    expect((await current(stranger)).statusCode).toBe(200);
    // A stranger the host tried to remove can still join with the code.
    expect((await joinRes(stranger, roll.slug)).statusCode).toBe(200);
    // And no host route touches the device token: the old revoke is gone.
    expect((await hostCall('revoke', roll, stranger.deviceId)).statusCode).toBe(404);
    expect((await current(stranger)).statusCode).toBe(200);
  });

  it('is refused without the host token, for another host, and for a device token', async () => {
    const roll = await createRoll();
    const other = await createRoll();
    const device = (await register(`KD4-HS-${RUN}-AUTH`)).json<Device>();
    await join(device, roll.slug);

    for (const call of [remove, allow]) {
      expect((await call(roll, device.deviceId, {})).statusCode).toBe(401);
      expect((await call(roll, device.deviceId, bearer(other.hostToken))).statusCode).toBe(403);
      expect((await call(roll, device.deviceId, bearer(device.deviceToken))).statusCode).toBe(403);
    }
    expect((await heartbeat(device, roll)).statusCode).toBe(200);
  });

  it('re-registers a revoked serial with no rolls (first-write-wins)', async () => {
    const joined = await createRoll();
    const kept = await createRoll();
    const serial = `KD4-HS-${RUN}-FWW`;
    const first = await register(serial, strictApp);
    expect(first.statusCode).toBe(200);
    const device = first.json<Device>();
    await join(device, joined.slug);
    await join(device, kept.slug);
    expect((await remove(kept, device.deviceId)).statusCode).toBe(200);
    const made = await app.inject({
      method: 'POST',
      url: '/api/device/rolls',
      headers: bearer(device.deviceToken),
      payload: { title: `Made before revoke ${RUN}` },
    });
    const created = made.json<Roll>();
    createdRollIds.push(created.rollId);

    // Live token: production refuses a second registration of the serial.
    expect((await register(serial, strictApp)).statusCode).toBe(409);
    expect((await current(device)).statusCode).toBe(200);

    expect((await studioRevoke(serial)).statusCode).toBe(200);
    expect((await current(device)).statusCode).toBe(401);

    // Revoked: the same call now succeeds, same device id, new token...
    const back = await register(serial, strictApp);
    expect(back.statusCode).toBe(200);
    const again = back.json<Device>();
    expect(again.deviceId).toBe(device.deviceId);
    expect(again.deviceToken).not.toBe(device.deviceToken);
    expect((await current(device)).statusCode).toBe(401);

    // ...and none of the old access comes with it.
    const listed = await current(again);
    expect(listed.statusCode).toBe(200);
    expect(listed.json<{ rolls: unknown[] }>().rolls).toEqual([]);
    for (const roll of [joined, kept, created]) {
      expect((await heartbeat(again, roll)).statusCode, roll.rollId).toBe(403);
    }
    const [createdRow] = await app.db
      .select({ createdBy: schema.rolls.createdByDeviceId })
      .from(schema.rolls)
      .where(eq(schema.rolls.id, created.rollId));
    expect(createdRow?.createdBy).toBeNull();
    expect(await rollAudit(joined)).toEqual([
      { action: 'roll.camera-access-reset', target: device.deviceId },
    ]);
    expect(await rollAudit(created)).toEqual([
      { action: 'roll.camera-access-reset', target: device.deviceId },
    ]);
    const deviceAudit = await app.db
      .select({ action: schema.auditEvents.action })
      .from(schema.auditEvents)
      .where(eq(schema.auditEvents.target, device.deviceId));
    expect(deviceAudit.map((row) => row.action)).toContain('device.reregistered-after-revoke');

    // The host's removal on `kept` survives the reset: the code does not undo it.
    expect((await joinRes(again, kept.slug)).statusCode).toBe(403);
    // A roll it was simply on takes it back with the code, like any camera.
    expect((await joinRes(again, joined.slug)).statusCode).toBe(200);

    // And it is live again, so the next registration is refused again.
    expect((await register(serial, strictApp)).statusCode).toBe(409);
  });

  it('POST /api/studio/devices/revoke stops a camera by serial for the provisioning token', async () => {
    const serial = `KD4-HS-${RUN}-STU`;
    const device = (await register(serial)).json<Device>();
    const call = (
      payload: Record<string, unknown>,
      headers: Record<string, string> = bearer(config.PROVISIONING_TOKEN),
    ): Promise<LightMyRequestResponse> =>
      app.inject({ method: 'POST', url: '/api/studio/devices/revoke', headers, payload });

    expect((await call({ serial }, {})).statusCode).toBe(401);
    expect((await call({ serial }, bearer('not-the-provisioning-token'))).statusCode).toBe(401);
    expect((await current(device)).statusCode).toBe(200);

    expect((await call({})).statusCode).toBe(400);
    expect((await call({ serial, extra: 1 })).statusCode).toBe(400);
    expect((await call({ serial: `KD4-HS-${RUN}-NOPE` })).statusCode).toBe(404);

    const res = await call({ serial });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toEqual({ deviceId: device.deviceId, revoked: true });
    expect((await current(device)).statusCode).toBe(401);
    expect((await call({ serial })).json()).toEqual({ deviceId: device.deviceId, revoked: false });

    // Registering (rotate mode on this server) brings it back with a new token.
    const back = (await register(serial)).json<Device>();
    expect((await current(back)).statusCode).toBe(200);
  });
});

describe('roll export: resume, reuse, and a link the browser can follow', () => {
  const post = (roll: Roll, body?: Record<string, unknown>): Promise<LightMyRequestResponse> =>
    app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/export`,
      headers: bearer(roll.hostToken),
      ...(body === undefined ? {} : { payload: body }),
    });
  const started = async (roll: Roll): Promise<string> =>
    (await post(roll)).json<{ jobId: string }>().jobId;

  /** Marks a job done and puts bytes where its ZIP belongs. */
  async function finish(roll: Roll, jobId: string, body = Buffer.from('PK zip')): Promise<void> {
    await app.db
      .update(schema.exportJobs)
      .set({ status: 'done', finishedAt: new Date() })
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
  }

  it('GET /export answers 404 before any export and the newest job after', async () => {
    const roll = await createRoll();
    const read = (token = roll.hostToken): Promise<LightMyRequestResponse> =>
      app.inject({
        method: 'GET',
        url: `/api/host/rolls/${roll.rollId}/export`,
        headers: bearer(token),
      });
    const none = await read();
    expect(none.statusCode).toBe(404);
    expect(none.json()).toMatchObject({ code: 'EXPORT_JOB_NOT_FOUND' });

    const jobId = await started(roll);
    const queued = await read();
    expect(queued.statusCode).toBe(200);
    expect(queued.json()).toMatchObject({ jobId, status: 'queued' });
    expect(queued.json()).not.toHaveProperty('url');

    await finish(roll, jobId);
    const done = await read();
    expect(done.json()).toMatchObject({ jobId, status: 'done' });
    expect(done.json<{ url?: string }>().url).toBeDefined();
    expect(done.headers['cache-control']).toBe('no-store');

    // Another roll's host cannot read it.
    const other = await createRoll();
    expect((await read(other.hostToken)).statusCode).toBe(403);
  });

  it('hands back the finished ZIP instead of building a second one', async () => {
    const roll = await createRoll();
    const first = await post(roll);
    expect(first.statusCode).toBe(202);
    expect(first.json()).toMatchObject({ reused: false });
    const { jobId } = first.json<{ jobId: string }>();
    await finish(roll, jobId);

    const again = await post(roll);
    expect(again.statusCode).toBe(200);
    expect(again.json()).toEqual({ jobId, reused: true });
    const rows = await app.db
      .select({ id: schema.exportJobs.id })
      .from(schema.exportJobs)
      .where(eq(schema.exportJobs.rollId, roll.rollId));
    expect(rows).toHaveLength(1);

    // `fresh: true` is the host asking for a new one anyway.
    const fresh = await post(roll, { fresh: true });
    expect(fresh.statusCode).toBe(202);
    expect(fresh.json<{ jobId: string }>().jobId).not.toBe(jobId);
    expect((await post(roll, { fresh: 'yes' })).statusCode).toBe(400);
    expect((await post(roll, { force: true })).statusCode).toBe(400);
  });

  it('builds a new ZIP when the stored one is gone, or the roll changed since', async () => {
    // Done, but the object was purged.
    const purged = await createRoll();
    const purgedJob = await started(purged);
    await app.db
      .update(schema.exportJobs)
      .set({ status: 'done', finishedAt: new Date() })
      .where(eq(schema.exportJobs.id, purgedJob));
    const rebuilt = await post(purged);
    expect(rebuilt.statusCode).toBe(202);
    expect(rebuilt.json<{ jobId: string }>().jobId).not.toBe(purgedJob);

    // Done and stored, then a photograph arrived.
    const grown = await createRoll();
    const grownJob = await started(grown);
    await finish(grown, grownJob);
    const device = (await register(`KD4-HS-${RUN}-EXP`)).json<Device>();
    await insertCapture(grown.rollId, device.deviceId, {
      createdAt: new Date(Date.now() + 5_000),
    });
    const afterPhoto = await post(grown);
    expect(afterPhoto.statusCode).toBe(202);
    expect(afterPhoto.json<{ jobId: string }>().jobId).not.toBe(grownJob);

    // Done and stored, then the host cleared the roll.
    const cleared = await createRoll();
    const clearedJob = await started(cleared);
    await finish(cleared, clearedJob);
    await app.db.insert(schema.auditEvents).values({
      id: newId('aud'),
      rollId: cleared.rollId,
      actor: 'host',
      action: 'roll.cleared',
      at: new Date(Date.now() + 5_000),
    });
    expect(await started(cleared)).not.toBe(clearedJob);
  });

  it('streams the ZIP to a signed link with no credential, and only that job', async () => {
    const roll = await createRoll();
    const zip = randomBytes(4_096);
    const jobId = await started(roll);
    await finish(roll, jobId, zip);

    const poll = await proxyApp.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/${jobId}`,
      headers: bearer(roll.hostToken),
    });
    const link = new URL(poll.json<{ url: string }>().url);

    // What a browser's download manager sends: the URL and nothing else.
    const res = await proxyApp.inject({ method: 'GET', url: `${link.pathname}${link.search}` });
    expect(res.statusCode).toBe(200);
    expect(res.headers['content-type']).toContain('application/zip');
    expect(res.headers['content-disposition']).toContain(`kino-roll-${roll.slug}-`);
    expect(res.headers['content-length']).toBe(String(zip.length));
    expect(res.rawPayload.equals(zip)).toBe(true);

    // No signature, no credential: still the host-only route it was.
    expect((await proxyApp.inject({ method: 'GET', url: link.pathname })).statusCode).toBe(401);

    const expires = link.searchParams.get('expires') ?? '';
    const signature = link.searchParams.get('signature') ?? '';
    // The route allows six downloads a minute per address, so each refusal
    // below comes from its own address and meets the signature check.
    let caller = 0;
    const refused = async (url: string): Promise<void> => {
      caller += 1;
      const bad = await proxyApp.inject({
        method: 'GET',
        url,
        remoteAddress: `203.0.113.${String(caller)}`,
      });
      expect(bad.statusCode, url).toBe(403);
      expect(bad.json()).toMatchObject({ code: 'EXPORT_LINK_EXPIRED' });
    };
    // A later expiry with the old signature.
    await refused(
      `${link.pathname}?expires=${String(Number(expires) + 600)}&signature=${signature}`,
    );
    // One changed digit.
    const changed = (signature.startsWith('0') ? '1' : '0') + signature.slice(1);
    await refused(`${link.pathname}?expires=${expires}&signature=${changed}`);
    // Junk in either field.
    await refused(`${link.pathname}?expires=soon&signature=${signature}`);
    await refused(`${link.pathname}?expires=${expires}&signature=zz`);

    // The signature names this job of this roll: it opens no other.
    const other = await createRoll();
    const otherJob = await started(other);
    await finish(other, otherJob);
    await refused(`/api/host/rolls/${other.rollId}/export/${otherJob}/content${link.search}`);
    await refused(`/api/host/rolls/${roll.rollId}/export/${otherJob}/content${link.search}`);

    // Replacing the host link kills every download link signed before it.
    const replaced = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/host-link`,
      headers: bearer(roll.hostToken),
    });
    expect(replaced.statusCode).toBe(200);
    await refused(`${link.pathname}${link.search}`);
    // A link the new host token asks for works.
    const repoll = await proxyApp.inject({
      method: 'GET',
      url: `/api/host/rolls/${roll.rollId}/export/${jobId}`,
      headers: bearer(replaced.json<{ hostToken: string }>().hostToken),
    });
    const relink = new URL(repoll.json<{ url: string }>().url);
    caller += 1;
    const again = await proxyApp.inject({
      method: 'GET',
      url: `${relink.pathname}${relink.search}`,
      remoteAddress: `203.0.113.${String(caller)}`,
    });
    expect(again.statusCode).toBe(200);
  });

  it('refuses a signed link once its ten minutes are up', () => {
    const secret = config.COOKIE_SECRET;
    const made = new Date('2026-12-09T12:00:00Z');
    const link = new URL(
      signedExportContentUrl(secret, 'https://roll.example', 'roll_a', 'exp_b', 'gen_1', made),
    );
    const expires = link.searchParams.get('expires') ?? '';
    const signature = link.searchParams.get('signature') ?? '';
    expect(Number(expires)).toBe(made.getTime() / 1000 + EXPORT_LINK_TTL_SECONDS);

    const at = (seconds: number): Date => new Date(made.getTime() + seconds * 1000);
    const valid = (when: Date, key = secret, generation = 'gen_1'): boolean =>
      exportLinkValid(key, 'roll_a', 'exp_b', expires, signature, generation, when);
    expect(valid(at(0))).toBe(true);
    expect(valid(at(EXPORT_LINK_TTL_SECONDS))).toBe(true);
    expect(valid(at(EXPORT_LINK_TTL_SECONDS + 1))).toBe(false);
    // Another deployment's secret signs nothing here.
    expect(valid(at(0), `${secret}-other`)).toBe(false);
    // A host link replaced since the link was made: another generation.
    expect(valid(at(0), secret, 'gen_2')).toBe(false);
  });

  it('signs with an HKDF key, not the cookie signature of a fixed string', () => {
    const secret = config.COOKIE_SECRET;
    const made = new Date('2026-12-09T12:00:00Z');
    const expires = String(made.getTime() / 1000 + EXPORT_LINK_TTL_SECONDS);
    // The old key: HMAC(COOKIE_SECRET, "kino-export-link-v1"), which is what
    // @fastify/cookie would produce when signing that string as a cookie value.
    const cookieKey = createHmac('sha256', secret).update('kino-export-link-v1').digest();
    const old = createHmac('sha256', cookieKey)
      .update(`roll_a\nexp_b\n${expires}\ngen_1`)
      .digest('hex');
    expect(exportLinkValid(secret, 'roll_a', 'exp_b', expires, old, 'gen_1', made)).toBe(false);
    const key = Buffer.from(
      hkdfSync('sha256', secret, 'kino-roll-api/export-link/salt/v1', 'kino-export-link-v1', 32),
    );
    const derived = createHmac('sha256', key)
      .update(`roll_a\nexp_b\n${expires}\ngen_1`)
      .digest('hex');
    expect(exportLinkValid(secret, 'roll_a', 'exp_b', expires, derived, 'gen_1', made)).toBe(true);
  });

  it('keeps the signature out of the request log', () => {
    const logged = redactSlug(
      '/api/host/rolls/roll_a/export/exp_b/content?expires=1796850000&signature=deadbeef',
    );
    expect(logged).not.toContain('deadbeef');
    expect(logged).toContain('/api/host/rolls/roll_a/export/exp_b/content?expires=1796850000');
  });
});
