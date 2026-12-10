/** Which bucket a request is charged to: a known token, a guest id, or the address. */
import type { FastifyRequest } from 'fastify';
import { eq } from 'drizzle-orm';
import { hostCookieOf } from '../auth/hostCredential';
import { bearerToken, hashToken, timingSafeHexEqual, tokenScope } from '../auth/tokens';
import { TokenMissCache } from '../auth/tokenMissCache';
import { guestIdOf } from '../captures/reactions';
import { rolls } from '../db/schema';
import { addressKey } from '../net/addressKey';
import { deviceRowFor } from './deviceRow';
import { RATE_LIMITS } from './rateLimitBudgets';

/**
 * Host token hashes this process has already found in `rolls`. Saves the lookup
 * on every later request of a host session; a revoked token keeps its own
 * bucket for a minute, which buys it nothing.
 */
const KNOWN_HOST_TTL_MS = 60_000;
const KNOWN_HOST_MAX = 2_000;
const knownHostTokens = new Map<string, number>();

/**
 * Host and device token hashes the lookups below did not find: 30 s, 10 000
 * entries. Read by the limiter only; `requireDevice` and `requireHostToken`
 * still do their own lookup, so this never decides authentication.
 */
const unknownTokens = new TokenMissCache();

async function hostTokenKnown(request: FastifyRequest, tokenHash: string): Promise<boolean> {
  const now = Date.now();
  const until = knownHostTokens.get(tokenHash);
  if (until !== undefined && until > now) return true;
  if (unknownTokens.has(tokenHash, now)) return false;

  const [row] = await request.server.db
    .select({ id: rolls.id })
    .from(rolls)
    .where(eq(rolls.hostTokenHash, tokenHash))
    .limit(1);
  if (row === undefined) {
    unknownTokens.add(tokenHash, now);
    return false;
  }

  if (knownHostTokens.size >= KNOWN_HOST_MAX) knownHostTokens.clear();
  knownHostTokens.set(tokenHash, now + KNOWN_HOST_TTL_MS);
  return true;
}

/** Whether `devices` holds this token hash. A miss is remembered in `unknownTokens`. */
async function deviceTokenKnown(request: FastifyRequest, tokenHash: string): Promise<boolean> {
  if (unknownTokens.has(tokenHash)) return false;
  const row = await deviceRowFor(request, tokenHash);
  // Always true for a row selected by this hash; a cheap second check.
  if (row !== null && timingSafeHexEqual(row.tokenHash, tokenHash)) return true;
  unknownTokens.add(tokenHash);
  return false;
}

/** The bucket key for a request charged to its address: IPv4, or the IPv6 /64. */
export function addressBucket(request: FastifyRequest): string {
  return `ip:${addressKey(request.ip)}`;
}

/**
 * Redis keys never contain a bearer credential, even though the limit is per
 * token.
 *
 * Per credential and not per address on purpose: behind a tunnel or a venue
 * uplink many clients share one egress address, and four cameras on one uplink
 * share an address but not a token.
 *
 * Only a token that exists gets its own bucket. This runs before
 * authentication, and it used to hash whatever bearer was presented: a caller
 * sending a random token per request never shared a bucket, so every limit
 * keyed here was a no-op for exactly the traffic it should stop. An unknown,
 * malformed or wrong-scope token is charged to the address instead.
 *
 * The device row is cached on the request (`deviceRowFor`), so `requireDevice`
 * does not look it up a second time.
 */
export async function deviceKey(request: FastifyRequest): Promise<string> {
  // The header, or the host dashboard's cookie: both carry a token to charge.
  const token =
    bearerToken(request.headers.authorization) ?? hostCookieOf(request)?.token ?? null;
  if (token === null) return addressBucket(request);

  const presented = hashToken(token);
  const scope = tokenScope(token);
  if (scope === 'kdt') {
    if (await deviceTokenKnown(request, presented)) return `token:${presented}`;
  } else if (scope === 'hrt' && (await hostTokenKnown(request, presented))) {
    return `token:${presented}`;
  }
  return addressBucket(request);
}

/**
 * How many distinct guest ids one address may hold a private bucket for inside
 * a minute. The id past this number shares the address bucket.
 *
 * Ids are minted on demand, so without a ceiling each one was a fresh
 * allowance: N ids from one address multiplied every guest budget by N. A venue
 * with more phones than this behind one address degrades to sharing, which is
 * where it was before guest buckets existed.
 */
export const GUEST_BUCKETS_PER_IP = 128;

/** Keyed on `addressKey(ip)`: IPv4 as it is, IPv6 as its /64. */
export function guestBucketKey(ip: string): string {
  return `guest-buckets:${addressKey(ip)}`;
}

/** 1 when the id may use its own bucket this minute, 0 when the address is full. */
const ADMIT_GUEST_BUCKET = `
if redis.call('SISMEMBER', KEYS[1], ARGV[1]) == 1 then return 1 end
if redis.call('SCARD', KEYS[1]) >= tonumber(ARGV[2]) then return 0 end
redis.call('SADD', KEYS[1], ARGV[1])
if redis.call('TTL', KEYS[1]) < 0 then redis.call('EXPIRE', KEYS[1], 60) end
return 1`;

/**
 * The guest's own budget where there is one, the source address otherwise.
 *
 * The cookie id is the better key when it exists: it survives a phone moving
 * from Wi-Fi to cellular mid-gallery, and it stops one visitor on a shared
 * address spending everyone else's allowance. It is signed, so it cannot be
 * invented to buy a fresh bucket — an unsigned or forged value fails
 * `guestIdOf` and falls back to the address, which is the honest fallback:
 * a guest with no cookie has offered nothing to meter but where it came from.
 *
 * Deliberately does NOT mint an id. `ensureGuestId` writes a cookie, and a rate
 * limiter is not a thing that should be handing out browser state — most guests
 * therefore key on their address until they react to something, which is the
 * same behaviour as before this existed.
 */
export async function guestKey(request: FastifyRequest): Promise<string> {
  // `@fastify/cookie` decorates `cookies` with null and fills it from its own
  // onRequest hook, so this reads null rather than a jar if the plugin order in
  // `buildServer` ever puts the limiter's hook first. Falling back to the
  // address is the right answer to that, and a great deal better than a
  // TypeError inside a rate limiter — which would 500 every metered route.
  const guestId = request.cookies === null ? null : guestIdOf(request);
  if (guestId === null) return addressBucket(request);

  const admitted = await request.server.redis.eval(
    ADMIT_GUEST_BUCKET,
    1,
    guestBucketKey(request.ip),
    guestId,
    String(GUEST_BUCKETS_PER_IP),
  );
  return Number(admitted) === 1 ? `guest:${guestId}` : addressBucket(request);
}

/**
 * What a bearer that is *not* a registered device gets on the upload routes:
 * the old 60 a minute, unchanged.
 *
 * The raised allowance belongs to a valid KINO camera, so it cannot be handed
 * out before the credential has been checked. `deviceKey` keys on the token
 * hash, which is the right key — but it hashes whatever bearer is presented,
 * including a made-up one, so on its own it would give every invented token a
 * fresh 120. Every request metered here is about to be refused by
 * `requireDevice` anyway; 60 is only what bounds the cost of refusing it.
 */
export const UNTRUSTED_DEVICE_UPLOAD_MAX = 60;

/**
 * The upload allowance for this request: 120 for a camera the `devices` table
 * knows, 60 for anything else.
 *
 * Decided here rather than after authentication because the limiter runs on
 * `onRequest`, before the body is parsed — which is the whole point of it on the
 * part route, where a body is 5 MiB. Moving the limiter to `preHandler` so it
 * could read `request.device` would mean buffering those 5 MiB for a request
 * that is about to be refused.
 *
 * The cost is one indexed single-row lookup on `devices.token_hash`, the same
 * one `requireDevice` is about to do; on a table with one row per camera that is
 * cheaper than the Redis round trip beside it. Tokens whose prefix is not `kdt`
 * are answered without touching the database at all, and so is a hash that
 * missed in the last 30 s (`unknownTokens`).
 */
export async function deviceUploadMax(request: FastifyRequest): Promise<number> {
  const token = bearerToken(request.headers.authorization);
  if (token === null || tokenScope(token) !== 'kdt') return UNTRUSTED_DEVICE_UPLOAD_MAX;

  return (await deviceTokenKnown(request, hashToken(token)))
    ? RATE_LIMITS.deviceUpload.max
    : UNTRUSTED_DEVICE_UPLOAD_MAX;
}
