import { randomBytes } from 'node:crypto';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { eq, inArray } from 'drizzle-orm';
import type { FastifyInstance } from 'fastify';
import { buildServer } from '../src/server';
import { loadConfig } from '../src/config';
import {
  PIN_ADDRESS_ATTEMPT_LIMIT,
  PIN_ADDRESS_WINDOW_SECONDS,
  PIN_GROUP_ATTEMPT_LIMIT,
  PIN_GROUP_WINDOW_SECONDS,
  PIN_ROLL_ATTEMPT_LIMIT,
  PIN_ROLL_LOCK_SECONDS,
  pinAddressAttemptKey,
  pinGroupAttemptKey,
  pinRollAttemptKey,
  pinRollLockKey,
} from '../src/auth/pinLockout';
import * as schema from '../src/db/schema';

/**
 * The wrong-PIN counters of `auth/pinLockout.ts`.
 *
 * Per (roll, address): the address that guesses wrong is refused, on that roll
 * only, and nobody else is. Per roll: the backstop that trips when the wrong
 * PINs come from many addresses.
 *
 * Runs against the real database and real Redis; the dev stack must be up and
 * migrated, same as every other route suite here.
 */
const RUN = randomBytes(4).toString('hex');
const app: FastifyInstance = buildServer({ ...loadConfig(), TRUST_PROXY: true, LOG_LEVEL: 'silent' });

const PIN_A = '4821';
const PIN_B = '9075';

const createdRollIds: string[] = [];
let deviceId = '';
let rollA: { rollId: string; slug: string };
let rollB: { rollId: string; slug: string };
let rollC: { rollId: string; slug: string };
let rollD: { rollId: string; slug: string };

const bearer = (token: string): Record<string, string> => ({ authorization: `Bearer ${token}` });

/**
 * A distinct source address per test, so the per-address REQUEST limit (120 a
 * minute per address, across rolls) is never what a test observes.
 */
const suffix = randomBytes(2).readUInt16BE(0);
const ip = (offset: number): string => `10.${(suffix >> 8) & 255}.${suffix & 255}.${offset}`;

async function attempt(slug: string, pin: string, from: string) {
  return app.inject({
    method: 'POST',
    url: `/api/rolls/${slug}/pin`,
    headers: { 'x-forwarded-for': from },
    payload: { pin },
  });
}

beforeAll(async () => {
  await app.ready();
  const registered = await app.inject({
    method: 'POST',
    url: '/api/studio/devices/register',
    headers: bearer(app.config.PROVISIONING_TOKEN),
    payload: { serial: `KD4-PIN-${RUN}`, product: 'KINO D4', hardwareRevision: 'v1' },
  });
  expect(registered.statusCode).toBe(200);
  const device = registered.json<{ deviceId: string; deviceToken: string }>();
  deviceId = device.deviceId;

  const create = async (pin: string): Promise<{ rollId: string; slug: string }> => {
    const res = await app.inject({
      method: 'POST',
      url: '/api/device/rolls',
      headers: bearer(device.deviceToken),
      payload: { title: `PIN lockout ${RUN}`, pin },
    });
    expect(res.statusCode).toBe(201);
    const created = res.json<{ rollId: string; slug: string }>();
    createdRollIds.push(created.rollId);
    return created;
  };
  rollA = await create(PIN_A);
  rollB = await create(PIN_B);
  rollC = await create(PIN_A);
  rollD = await create(PIN_A);
}, 60_000);

afterAll(async () => {
  for (const id of createdRollIds) {
    const keys = await app.redis.keys(`pin-*${id}*`);
    if (keys.length > 0) await app.redis.del(...keys);
  }
  if (createdRollIds.length > 0) {
    await app.db.delete(schema.rolls).where(inArray(schema.rolls.id, createdRollIds));
  }
  if (deviceId !== '') {
    await app.db.delete(schema.devices).where(eq(schema.devices.id, deviceId));
  }
  await app.close();
}, 60_000);

describe('per-address PIN lockout', () => {
  it('locks the address that guessed wrong, on that roll, and nobody else', async () => {
    const attacker = ip(1);

    for (let guess = 1; guess < PIN_ADDRESS_ATTEMPT_LIMIT; guess += 1) {
      const wrong = await attempt(rollA.slug, '0000', attacker);
      expect(wrong.statusCode, `attempt ${guess} was not a plain 401`).toBe(401);
      expect(wrong.json()).toMatchObject({ code: 'INVALID_PIN' });
    }

    // The attempt that trips it says so, rather than answering 401 and leaving
    // the caller to discover the lock on the next request.
    const tripping = await attempt(rollA.slug, '0000', attacker);
    expect(tripping.statusCode).toBe(429);
    expect(tripping.json()).toMatchObject({ code: 'PIN_LOCKED' });
    expect(Number(tripping.headers['retry-after'])).toBeGreaterThan(0);
    expect(Number(tripping.headers['retry-after'])).toBeLessThanOrEqual(PIN_ADDRESS_WINDOW_SECONDS);

    // Locked means locked to the correct PIN too: the attacker's last guess is
    // by definition the right one.
    const correct = await attempt(rollA.slug, PIN_A, attacker);
    expect(correct.statusCode).toBe(429);
    expect(correct.json()).toMatchObject({ code: 'PIN_LOCKED' });

    // The finding this fixes: a second address with the right PIN gets in.
    const guest = await attempt(rollA.slug, PIN_A, ip(2));
    expect(guest.statusCode).toBe(200);
    expect(guest.json()).toMatchObject({ ok: true });

    // And the locked address is locked on roll A only.
    const other = await attempt(rollB.slug, PIN_B, attacker);
    expect(other.statusCode).toBe(200);
  });

  it('does not count a refused attempt against the roll', async () => {
    const attacker = ip(1);
    for (let extra = 0; extra < 10; extra += 1) {
      expect((await attempt(rollA.slug, '0000', attacker)).statusCode).toBe(429);
    }
    // Five verified failures from the test above, and nothing since.
    expect(Number(await app.redis.get(pinRollAttemptKey(rollA.rollId)))).toBe(
      PIN_ADDRESS_ATTEMPT_LIMIT,
    );
    expect(await app.redis.exists(pinRollLockKey(rollA.rollId))).toBe(0);
  });

  it('clears the address count when a guest gets in, and keeps the roll and group counts', async () => {
    const from = ip(3);
    const key = pinAddressAttemptKey(rollB.rollId, from);

    for (let guess = 1; guess < PIN_ADDRESS_ATTEMPT_LIMIT; guess += 1) {
      expect((await attempt(rollB.slug, '1111', from)).statusCode).toBe(401);
    }
    expect(Number(await app.redis.get(key))).toBe(PIN_ADDRESS_ATTEMPT_LIMIT - 1);

    const opened = await attempt(rollB.slug, PIN_B, from);
    expect(opened.statusCode).toBe(200);
    expect(await app.redis.get(key)).toBeNull();
    expect(Number(await app.redis.get(pinRollAttemptKey(rollB.rollId)))).toBe(
      PIN_ADDRESS_ATTEMPT_LIMIT - 1,
    );

    // The same on IPv6, where there is a group count to keep.
    const v6 = `2001:db8:${suffix.toString(16)}:b::1`;
    expect((await attempt(rollB.slug, '1111', v6)).statusCode).toBe(401);
    expect((await attempt(rollB.slug, PIN_B, v6)).statusCode).toBe(200);
    expect(await app.redis.get(pinAddressAttemptKey(rollB.rollId, v6))).toBeNull();
    expect(Number(await app.redis.get(pinGroupAttemptKey(rollB.rollId, v6)))).toBe(1);
    expect(Number(await app.redis.get(pinRollAttemptKey(rollB.rollId)))).toBe(
      PIN_ADDRESS_ATTEMPT_LIMIT,
    );

    // So the next wrong answer starts a new count rather than tripping the lock.
    const after = await attempt(rollB.slug, '1111', from);
    expect(after.statusCode).toBe(401);
  });

  it('sets both counts with an expiry, so no lock is permanent', async () => {
    const from = ip(4);
    expect((await attempt(rollB.slug, '2222', from)).statusCode).toBe(401);
    // The windows open on the FIRST failure, not on each one.
    const addressTtl = await app.redis.ttl(pinAddressAttemptKey(rollB.rollId, from));
    expect(addressTtl).toBeGreaterThan(0);
    expect(addressTtl).toBeLessThanOrEqual(PIN_ADDRESS_WINDOW_SECONDS);
    expect(await app.redis.ttl(pinRollAttemptKey(rollB.rollId))).toBeGreaterThan(0);
  });
});

describe('per-group PIN lockout (IPv6 /48)', () => {
  const site = randomBytes(2).readUInt16BE(0).toString(16);
  /** One /64 of the attacker's /48 per `n`. */
  const attacker = (n: number): string => `2001:db8:${site}:${n.toString(16)}::1`;
  const elsewhere = `2001:db9:${site}:1::1`;

  it('locks a /48 that guesses from 20 different /64s, and only that /48', async () => {
    const codes: number[] = [];
    for (let n = 1; n <= 20; n += 1) {
      const res = await attempt(rollD.slug, '0000', attacker(n));
      codes.push(res.statusCode);
      if (res.statusCode === 429) {
        expect(res.json()).toMatchObject({ code: 'PIN_LOCKED' });
        const retryAfter = Number(res.headers['retry-after']);
        expect(retryAfter).toBeGreaterThan(0);
        expect(retryAfter).toBeLessThanOrEqual(PIN_GROUP_WINDOW_SECONDS);
      }
    }
    // One wrong PIN per /64, so no address count ever passes 1: the group stops it.
    expect(codes).toEqual([
      ...Array.from({ length: PIN_GROUP_ATTEMPT_LIMIT - 1 }, () => 401),
      ...Array.from({ length: 20 - PIN_GROUP_ATTEMPT_LIMIT + 1 }, () => 429),
    ]);
    expect(Number(await app.redis.get(pinGroupAttemptKey(rollD.rollId, attacker(1))))).toBe(
      PIN_GROUP_ATTEMPT_LIMIT,
    );

    // Refused attempts added nothing: the roll saw 15 of its 50 and is not locked.
    expect(Number(await app.redis.get(pinRollAttemptKey(rollD.rollId)))).toBe(
      PIN_GROUP_ATTEMPT_LIMIT,
    );
    expect(await app.redis.exists(pinRollLockKey(rollD.rollId))).toBe(0);

    // A /64 of that /48 that never guessed is refused, right PIN or not.
    const fresh = await attempt(rollD.slug, PIN_A, attacker(999));
    expect(fresh.statusCode).toBe(429);
    expect(fresh.json()).toMatchObject({ code: 'PIN_LOCKED' });

    // A second /48 and an IPv4 address with the right PIN get in.
    expect((await attempt(rollD.slug, PIN_A, elsewhere)).statusCode).toBe(200);
    expect((await attempt(rollD.slug, PIN_A, ip(70))).statusCode).toBe(200);
  }, 60_000);

  it('keeps no group count for IPv4', async () => {
    expect((await attempt(rollD.slug, '0000', ip(71))).statusCode).toBe(401);
    expect(await app.redis.get(pinGroupAttemptKey(rollD.rollId, ip(71)))).toBeNull();
  });
});

describe('per-roll PIN backstop', () => {
  it('locks the roll for everyone once wrong PINs from many addresses reach the limit', async () => {
    const addresses = PIN_ROLL_ATTEMPT_LIMIT / PIN_ADDRESS_ATTEMPT_LIMIT;
    for (let n = 0; n < addresses; n += 1) {
      const from = ip(20 + n);
      for (let guess = 1; guess < PIN_ADDRESS_ATTEMPT_LIMIT; guess += 1) {
        expect((await attempt(rollC.slug, '0000', from)).statusCode).toBe(401);
      }
      expect((await attempt(rollC.slug, '0000', from)).statusCode).toBe(429);
    }
    expect(Number(await app.redis.get(pinRollAttemptKey(rollC.rollId)))).toBe(PIN_ROLL_ATTEMPT_LIMIT);

    // An address that never guessed, with the right PIN, is refused too.
    const guest = await attempt(rollC.slug, PIN_A, ip(60));
    expect(guest.statusCode).toBe(429);
    expect(guest.json()).toMatchObject({ code: 'PIN_LOCKED' });
    const retryAfter = Number(guest.headers['retry-after']);
    expect(retryAfter).toBeGreaterThan(0);
    expect(retryAfter).toBeLessThanOrEqual(PIN_ROLL_LOCK_SECONDS);

    // The lock runs out (two minutes; deleted here). The right PIN opens the roll.
    await app.redis.del(pinRollLockKey(rollC.rollId));
    expect((await attempt(rollC.slug, PIN_A, ip(60))).statusCode).toBe(200);

    // The count is still at the limit, so one more wrong PIN locks it again.
    const again = await attempt(rollC.slug, '0000', ip(61));
    expect(again.statusCode).toBe(429);
    expect(again.json()).toMatchObject({ code: 'PIN_LOCKED' });
    expect(Number(again.headers['retry-after'])).toBe(PIN_ROLL_LOCK_SECONDS);
    expect((await attempt(rollC.slug, PIN_A, ip(62))).statusCode).toBe(429);
  }, 120_000);
});
