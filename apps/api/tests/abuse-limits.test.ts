import { randomBytes, randomUUID } from 'node:crypto';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { eq, inArray } from 'drizzle-orm';
import type { FastifyInstance, LightMyRequestResponse } from 'fastify';
import { buildServer } from '../src/server';
import { loadConfig } from '../src/config';
import { newId } from '../src/ids';
import { newToken } from '../src/auth/tokens';
import { incrWithTtl } from '../src/auth/counters';
import {
  guestMissIndexKey,
  guestMissKey,
  guestSubSweepKey,
  guestSweepKey,
  SUB_SWEEP_LIMIT,
} from '../src/auth/slugGuard';
import {
  PIN_ADDRESS_ATTEMPT_LIMIT,
  PIN_ADDRESS_WINDOW_SECONDS,
  PIN_ROLL_ATTEMPT_LIMIT,
  PIN_ROLL_LOCK_SECONDS,
  PIN_ROLL_WINDOW_SECONDS,
  pinAddressAttemptKey,
  pinAddressInFlightKey,
  pinRollAttemptKey,
  pinRollInFlightKey,
  pinRollLockKey,
  releasePinAttempt,
  tryReservePinAttempt,
} from '../src/auth/pinLockout';
import { PinVerifierBusyError, hashPin } from '../src/auth/pins';
import { GUEST_MINT_LIMIT, guestMintKey } from '../src/captures/reactions';
import { GUEST_BUCKETS_PER_IP, RATE_LIMITS, guestBucketKey } from '../src/plugins/rateLimits';
import * as schema from '../src/db/schema';

/**
 * Abuse limits from the #283 audit: slug misses on the guest slug routes (2),
 * guest-id bucket and mint caps (4), unknown bearers charged to the address
 * (5), limits on the host routes and healthz (8), counters that cannot lose
 * their TTL (13), PIN attempts counted before they are verified (16) and the
 * PIN hash behind the verifier slots (24). Real Redis and Postgres.
 */
const RUN = randomBytes(4).toString('hex');
const app: FastifyInstance = buildServer({ ...loadConfig(), TRUST_PROXY: true, LOG_LEVEL: 'silent' });
const SERIAL = `KD4-ABUSE-${RUN}`;
const PIN = '4821';

const suffix = randomBytes(2).readUInt16BE(0);
const ip = (offset: number): string => `10.${(suffix >> 8) & 255}.${suffix & 255}.${offset}`;
const bearer = (token: string): Record<string, string> => ({ authorization: `Bearer ${token}` });

const createdRollIds: string[] = [];
const redisKeys: string[] = [];
let device: { deviceId: string; deviceToken: string };
let roll: { rollId: string; slug: string; hostToken: string };
let pinRoll: { rollId: string; slug: string };
let captureId = '';

async function createRoll(body: Record<string, unknown>): Promise<typeof roll> {
  const res = await app.inject({
    method: 'POST',
    url: '/api/device/rolls',
    headers: bearer(device.deviceToken),
    payload: { title: `Abuse ${RUN}`, ...body },
  });
  expect(res.statusCode).toBe(201);
  const created = res.json<typeof roll>();
  createdRollIds.push(created.rollId);
  return created;
}

const remaining = (res: LightMyRequestResponse): number =>
  Number(res.headers['x-ratelimit-remaining']);

/** Drops every PIN counter of the PIN roll: all addresses, and the roll's own. */
async function resetPinCounters(): Promise<void> {
  const keys = await app.redis.keys(`pin-*${pinRoll.rollId}*`);
  if (keys.length > 0) await app.redis.del(...keys);
}

beforeAll(async () => {
  await app.ready();
  const registered = await app.inject({
    method: 'POST',
    url: '/api/studio/devices/register',
    headers: bearer(app.config.PROVISIONING_TOKEN),
    payload: { serial: SERIAL, product: 'KINO D4', hardwareRevision: 'v1' },
  });
  expect(registered.statusCode).toBe(200);
  device = registered.json();
  roll = await createRoll({});
  pinRoll = await createRoll({ pin: PIN });

  captureId = newId('cap');
  await app.db.insert(schema.captures).values({
    id: captureId,
    captureUuid: randomUUID(),
    rollId: roll.rollId,
    deviceId: device.deviceId,
    mode: 'single',
    capturedAt: new Date(),
    frameCount: 1,
    resolution: '1600x1200',
    status: 'ready',
    visible: true,
  });
}, 60_000);

afterAll(async () => {
  const offsets = Array.from({ length: 30 }, (_unused, n) => n);
  await resetPinCounters();
  await app.redis.del(
    ...redisKeys,
    ...offsets.flatMap((n) => [
      guestSweepKey(ip(n)),
      guestMissIndexKey(ip(n)),
      guestMintKey(ip(n)),
      guestBucketKey(ip(n)),
    ]),
  );
  await app.db.delete(schema.reactions).where(eq(schema.reactions.captureId, captureId));
  await app.db.delete(schema.captures).where(eq(schema.captures.id, captureId));
  await app.db.delete(schema.auditEvents).where(inArray(schema.auditEvents.rollId, createdRollIds));
  await app.db.delete(schema.rollDevices).where(inArray(schema.rollDevices.rollId, createdRollIds));
  await app.db.delete(schema.rolls).where(inArray(schema.rolls.id, createdRollIds));
  await app.db.delete(schema.devices).where(eq(schema.devices.serial, SERIAL));
  await app.close();
}, 60_000);

describe('slug misses: the roll page and PIN route count, every route honours the lock (finding 2)', () => {
  it('counts an unknown slug on the PIN route, and locks the pair after ten', async () => {
    const slug = 'ZZZZZ3';
    redisKeys.push(guestMissKey(ip(1), slug));
    for (let n = 0; n < 10; n += 1) {
      const res = await app.inject({
        method: 'POST',
        url: `/api/rolls/${slug}/pin`,
        headers: { 'x-forwarded-for': ip(1) },
        payload: { pin: '0000' },
      });
      expect(res.statusCode).toBe(404);
    }
    expect(await app.redis.get(guestMissKey(ip(1), slug))).toBe('10');
    expect(Number(await app.redis.get(guestSweepKey(ip(1))))).toBe(10);
  });

  it('counts capture-list and event-stream misses apart from the page counters', async () => {
    const slug = 'ZZZZZ4';
    redisKeys.push(guestMissKey(ip(2), slug), guestSubSweepKey(ip(2)));
    for (const url of [`/api/rolls/${slug}/captures`, `/api/rolls/${slug}/events`]) {
      const res = await app.inject({ method: 'GET', url, headers: { 'x-forwarded-for': ip(2) } });
      expect(res.statusCode).toBe(404);
    }
    expect(await app.redis.get(guestMissKey(ip(2), slug))).toBeNull();
    expect(await app.redis.get(guestSweepKey(ip(2)))).toBeNull();
    expect(await app.redis.get(guestSubSweepKey(ip(2)))).toBe('2');
  });

  it('locks the sub-routes, not the roll page, once the sub-route budget is spent', async () => {
    redisKeys.push(guestSubSweepKey(ip(41)));
    await app.redis.set(guestSubSweepKey(ip(41)), String(SUB_SWEEP_LIMIT), 'EX', 60);
    const headers = { 'x-forwarded-for': ip(41) };
    // A real roll: locked on the sub-route, so it cannot be told from a wrong slug.
    const list = await app.inject({ method: 'GET', url: `/api/rolls/${roll.slug}/captures`, headers });
    expect(list.statusCode).toBe(404);
    const page = await app.inject({ method: 'GET', url: `/api/rolls/${roll.slug}`, headers });
    expect(page.statusCode).toBe(200);
  });

  it('honours the lock on the sub-routes once the roll page has set it', async () => {
    const slug = 'ZZZZZ6';
    redisKeys.push(guestMissKey(ip(5), slug));
    await app.redis.set(guestMissKey(ip(5), slug), '10', 'EX', 60);
    const res = await app.inject({
      method: 'GET',
      url: `/api/rolls/${slug}/captures`,
      headers: { 'x-forwarded-for': ip(5) },
    });
    expect(res.statusCode).toBe(404);
  });

  it('keeps the roll page open after 200 sub-route misses from one address', async () => {
    // A regenerated slug: every open guest tab reconnects with the old one.
    const stale = 'ZZZZZ7';
    redisKeys.push(guestMissKey(ip(6), stale), guestSubSweepKey(ip(6)));
    for (let n = 0; n < 200; n += 1) {
      const res = await app.inject({
        method: 'GET',
        url: n % 2 === 0 ? `/api/rolls/${stale}/events` : `/api/rolls/${stale}/captures`,
        headers: { 'x-forwarded-for': ip(6) },
      });
      expect(res.statusCode).toBe(404);
    }
    expect(await app.redis.get(guestSweepKey(ip(6)))).toBeNull();
    expect(await app.redis.get(guestSubSweepKey(ip(6)))).toBe('200');
    const page = await app.inject({
      method: 'GET',
      url: `/api/rolls/${roll.slug}`,
      headers: { 'x-forwarded-for': ip(6) },
    });
    expect(page.statusCode).toBe(200);
  }, 60_000);

  it('meters PIN attempts per address alone, so a new slug buys no new budget', async () => {
    const first = await app.inject({
      method: 'POST',
      url: `/api/rolls/${pinRoll.slug}/pin`,
      headers: { 'x-forwarded-for': ip(3) },
      payload: { pin: '9999' },
    });
    const second = await app.inject({
      method: 'POST',
      url: '/api/rolls/ZZZZZ5/pin',
      headers: { 'x-forwarded-for': ip(3) },
      payload: { pin: '9999' },
    });
    expect(remaining(second)).toBe(remaining(first) - 1);
    await resetPinCounters();
    await app.redis.del(guestMissKey(ip(3), 'ZZZZZ5'));
  });
});

describe('guest ids cannot multiply guest budgets (finding 4)', () => {
  it(`gives at most ${GUEST_BUCKETS_PER_IP} ids per address their own bucket`, async () => {
    const from = ip(4);
    const get = (cookie?: string): Promise<LightMyRequestResponse> =>
      app.inject({
        method: 'GET',
        url: `/api/rolls/${roll.slug}`,
        headers: { 'x-forwarded-for': from, ...(cookie === undefined ? {} : { cookie }) },
      });
    const cookieFor = (): string => `kino_guest=${app.signCookie(newId('guest'))}`;

    const byAddress = await get();
    expect(remaining(byAddress)).toBe(RATE_LIMITS.guestRead.max - 1);

    for (let n = 0; n < GUEST_BUCKETS_PER_IP; n += 1) {
      const own = await get(cookieFor());
      expect(remaining(own), `id ${n + 1}`).toBe(RATE_LIMITS.guestRead.max - 1);
    }
    // One id too many shares the address bucket, already one request down.
    const shared = await get(cookieFor());
    expect(remaining(shared)).toBe(RATE_LIMITS.guestRead.max - 2);
  }, 60_000);

  it('refuses a cookieless react once the address has minted its hourly ids', async () => {
    const from = ip(5);
    await app.redis.set(guestMintKey(from), String(GUEST_MINT_LIMIT), 'EX', 60);
    const url = `/api/rolls/${roll.slug}/captures/${captureId}/react`;

    const minted = await app.inject({ method: 'POST', url, headers: { 'x-forwarded-for': from } });
    expect(minted.statusCode).toBe(429);

    // A guest who already holds an id is not minting one.
    const cookie = `kino_guest=${app.signCookie(newId('guest'))}`;
    const holder = await app.inject({
      method: 'POST',
      url,
      headers: { 'x-forwarded-for': from, cookie },
    });
    expect(holder.statusCode).toBe(200);
  });
});

describe('an unknown bearer is charged to the address (finding 5)', () => {
  it('shares one bucket across random device tokens from one address', async () => {
    const get = (): Promise<LightMyRequestResponse> =>
      app.inject({
        method: 'GET',
        url: '/api/device/rolls/current',
        headers: { ...bearer(newToken('kdt').token), 'x-forwarded-for': ip(6) },
      });
    const first = await get();
    const second = await get();
    expect(first.statusCode).toBe(401);
    expect(remaining(second)).toBe(remaining(first) - 1);
  });

  it('keeps a real device token on its own bucket', async () => {
    const get = (headers: Record<string, string>): Promise<LightMyRequestResponse> =>
      app.inject({
        method: 'GET',
        url: '/api/device/rolls/current',
        headers: { ...headers, 'x-forwarded-for': ip(7) },
      });
    await get(bearer(newToken('kdt').token));
    const real = await get(bearer(device.deviceToken));
    expect(remaining(real)).toBe(RATE_LIMITS.deviceRead.max - 1);
  });
});

describe('host routes and healthz carry a limit (finding 8)', () => {
  it.each([
    ['GET', '/api/host/session', RATE_LIMITS.hostRead.max],
    ['GET', '/api/host/rolls/roll_missing', RATE_LIMITS.hostRead.max],
    ['GET', '/api/host/rolls/roll_missing/captures', RATE_LIMITS.hostRead.max],
    ['POST', '/api/host/captures/cap_missing/hide', RATE_LIMITS.hostModerate.max],
    ['PATCH', '/api/host/captures/cap_missing/playback', RATE_LIMITS.hostPlayback.max],
    ['POST', '/api/host/rolls/roll_missing/export', RATE_LIMITS.hostExport.max],
    ['GET', '/api/healthz', RATE_LIMITS.health.max],
  ] as const)('%s %s', async (method, url, max) => {
    const res = await app.inject({ method, url, headers: { 'x-forwarded-for': ip(8) } });
    expect(res.headers['x-ratelimit-limit']).toBe(String(max));
  });
});

describe('counters keep their TTL (finding 13)', () => {
  it('re-arms a counter that lost its TTL on the next increment', async () => {
    const key = `audit-counter:${RUN}`;
    redisKeys.push(key);
    await app.redis.set(key, '5');
    expect(await app.redis.ttl(key)).toBe(-1);
    expect(await incrWithTtl(app.redis, key, 60)).toBe(6);
    expect(await app.redis.ttl(key)).toBeGreaterThan(0);
  });

  it('does not leave an address PIN lock with no TTL locked for good', async () => {
    const key = pinAddressAttemptKey(pinRoll.rollId, ip(12));
    await app.redis.set(key, String(PIN_ADDRESS_ATTEMPT_LIMIT));
    expect(await tryReservePinAttempt(app.redis, pinRoll.rollId, ip(12))).toEqual({
      scope: 'address',
      retryAfter: PIN_ADDRESS_WINDOW_SECONDS,
    });
    const ttl = await app.redis.ttl(key);
    expect(ttl).toBeGreaterThan(0);
    expect(ttl).toBeLessThanOrEqual(PIN_ADDRESS_WINDOW_SECONDS);
    await app.redis.del(key);
  });

  it('does not leave a roll PIN lock with no TTL locked for good', async () => {
    const key = pinRollLockKey(pinRoll.rollId);
    await app.redis.set(key, '1');
    expect(await tryReservePinAttempt(app.redis, pinRoll.rollId, ip(12))).toEqual({
      scope: 'roll',
      retryAfter: PIN_ROLL_LOCK_SECONDS,
    });
    const ttl = await app.redis.ttl(key);
    expect(ttl).toBeGreaterThan(0);
    expect(ttl).toBeLessThanOrEqual(PIN_ROLL_LOCK_SECONDS);
    await app.redis.del(key);
  });
});

describe('the roll-wide PIN backstop (security review)', () => {
  const post = (pin: string, from: string) =>
    app.inject({
      method: 'POST',
      url: `/api/rolls/${pinRoll.slug}/pin`,
      headers: { 'x-forwarded-for': from },
      payload: { pin },
    });

  it('locks the roll for two minutes on the wrong PIN that reaches the roll limit', async () => {
    await resetPinCounters();
    const rollKey = pinRollAttemptKey(pinRoll.rollId);
    await app.redis.set(rollKey, String(PIN_ROLL_ATTEMPT_LIMIT - 1), 'EX', PIN_ROLL_WINDOW_SECONDS);

    // Under the limit: an address that never guessed still gets in.
    expect((await post(PIN, ip(13))).statusCode).toBe(200);
    // A correct PIN from an address with no wrong PINs takes nothing off the roll count.
    expect(Number(await app.redis.get(rollKey))).toBe(PIN_ROLL_ATTEMPT_LIMIT - 1);

    const tripping = await post('0000', ip(14));
    expect(tripping.statusCode).toBe(429);
    expect(tripping.json()).toMatchObject({ code: 'PIN_LOCKED' });
    expect(Number(tripping.headers['retry-after'])).toBe(PIN_ROLL_LOCK_SECONDS);

    const lockTtl = await app.redis.ttl(pinRollLockKey(pinRoll.rollId));
    expect(lockTtl).toBeGreaterThan(0);
    expect(lockTtl).toBeLessThanOrEqual(PIN_ROLL_LOCK_SECONDS);

    // Everyone is refused while it holds, the right PIN included.
    expect((await post(PIN, ip(13))).statusCode).toBe(429);
    await resetPinCounters();
  });

  it('lets one check at a time through once the lock has run out', async () => {
    await resetPinCounters();
    await app.redis.set(
      pinRollAttemptKey(pinRoll.rollId),
      String(PIN_ROLL_ATTEMPT_LIMIT),
      'EX',
      PIN_ROLL_WINDOW_SECONDS,
    );
    expect(await tryReservePinAttempt(app.redis, pinRoll.rollId, ip(15))).toBe('reserved');
    expect(await tryReservePinAttempt(app.redis, pinRoll.rollId, ip(16))).toBe('wait');
    await releasePinAttempt(app.redis, pinRoll.rollId, ip(15));
    expect(await tryReservePinAttempt(app.redis, pinRoll.rollId, ip(16))).toBe('reserved');
    await resetPinCounters();
  });
});

describe('PIN attempts are counted before they are verified (finding 16)', () => {
  it('verifies fewer wrong PINs than the limit, however many arrive at once', async () => {
    await resetPinCounters();
    const results = await Promise.all(
      Array.from({ length: 40 }, () =>
        app.inject({
          method: 'POST',
          url: `/api/rolls/${pinRoll.slug}/pin`,
          headers: { 'x-forwarded-for': ip(9) },
          payload: { pin: '0000' },
        }),
      ),
    );
    const wrong = results.filter((res) => res.statusCode === 401).length;
    const locked = results.filter((res) => res.statusCode === 429).length;
    expect(wrong).toBeLessThan(PIN_ADDRESS_ATTEMPT_LIMIT);
    expect(locked).toBeGreaterThan(0);
    // One address, so the roll saw exactly that address's five.
    expect(Number(await app.redis.get(pinRollAttemptKey(pinRoll.rollId)))).toBe(
      PIN_ADDRESS_ATTEMPT_LIMIT,
    );
    await resetPinCounters();
  }, 60_000);
});

describe('right PINs do not use up wrong-PIN budget (second pass)', () => {
  const burst = (pin: string, count: number, from: string) =>
    Promise.all(
      Array.from({ length: count }, () =>
        app.inject({
          method: 'POST',
          url: `/api/rolls/${pinRoll.slug}/pin`,
          headers: { 'x-forwarded-for': from },
          payload: { pin },
        }),
      ),
    );

  it('opens the roll for 12 concurrent correct PINs from one address', async () => {
    await resetPinCounters();
    // More than the address's five slots: the rest wait for one, none is refused.
    const results = await burst(PIN, 12, ip(10));
    expect(results.map((res) => res.statusCode)).toEqual(Array.from({ length: 12 }, () => 200));
    expect(await app.redis.get(pinAddressInFlightKey(pinRoll.rollId, ip(10)))).toBe('0');
    expect(await app.redis.get(pinRollInFlightKey(pinRoll.rollId))).toBe('0');
  }, 60_000);

  it('locks the address after 6 concurrent wrong PINs, and only that address', async () => {
    await resetPinCounters();
    const results = await burst('0000', PIN_ADDRESS_ATTEMPT_LIMIT + 1, ip(11));
    const codes = results.map((res) => res.statusCode);
    expect(codes.filter((code) => code === 401)).toHaveLength(PIN_ADDRESS_ATTEMPT_LIMIT - 1);
    expect(codes.filter((code) => code === 429)).toHaveLength(2);
    expect(Number(await app.redis.get(pinAddressAttemptKey(pinRoll.rollId, ip(11))))).toBe(
      PIN_ADDRESS_ATTEMPT_LIMIT,
    );
    const right = await burst(PIN, 1, ip(11));
    expect(right[0]?.statusCode).toBe(429);
    const elsewhere = await burst(PIN, 1, ip(17));
    expect(elsewhere[0]?.statusCode).toBe(200);
    await resetPinCounters();
  }, 60_000);

  it('never takes the in-flight counts below zero', async () => {
    await resetPinCounters();
    await releasePinAttempt(app.redis, pinRoll.rollId, ip(18));
    expect(await app.redis.get(pinAddressInFlightKey(pinRoll.rollId, ip(18)))).toBeNull();
    expect(await app.redis.get(pinRollInFlightKey(pinRoll.rollId))).toBeNull();
  });
});

describe('hashing a PIN takes a verifier slot (finding 24)', () => {
  it('refuses hashes past the slots and the waiting line', async () => {
    const outcomes = await Promise.allSettled(Array.from({ length: 40 }, () => hashPin('1234')));
    const busy = outcomes.filter(
      (outcome) => outcome.status === 'rejected' && outcome.reason instanceof PinVerifierBusyError,
    );
    expect(busy.length).toBeGreaterThan(0);
    expect(outcomes.filter((outcome) => outcome.status === 'fulfilled').length).toBeGreaterThan(0);
  }, 60_000);
});
