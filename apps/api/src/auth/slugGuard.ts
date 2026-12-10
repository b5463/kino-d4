import type { Redis } from 'ioredis';
import { incrWithTtl } from './counters';
import { addressKey } from '../net/addressKey';

/**
 * Slug enumeration counters, shared by every route that answers 404 for an
 * unknown guest slug. The reasoning for the two counters and what a hit clears
 * is in routes/guest-rolls.ts; this file is the one implementation.
 */

/** Guesses at one slug from one address before that pair is locked. */
export const MISS_LIMIT = 10;
/** Unknown slugs from one address, across all slugs, before the address is locked. */
export const SWEEP_LIMIT = 100;
/**
 * Unknown slugs from one address on the guest sub-routes (captures, events,
 * renders) before those routes are locked for it. Ten times the page limit:
 * after a slug change every open tab misses a few times with the old slug,
 * and a venue is one address. It is still a ceiling, so the sub-routes are
 * not an uncounted way to test slugs.
 */
export const SUB_SWEEP_LIMIT = 1000;
/** How long a lock, and the count leading to it, lasts. */
export const MISS_TTL_SECONDS = 60 * 60;

/*
 * Every key below takes the request address and keys on `addressKey(ip)`:
 * IPv4 as it is, IPv6 as its /64.
 */

export function guestMissKey(ip: string, slug: string): string {
  return `roll-misses:${addressKey(ip)}:${slug}`;
}

export function guestSweepKey(ip: string): string {
  return `roll-sweep:${addressKey(ip)}`;
}

export function guestSubSweepKey(ip: string): string {
  return `roll-subsweep:${addressKey(ip)}`;
}

/**
 * The slugs this address has missed, so a later hit can forgive all of them.
 *
 * A set rather than a `SCAN` over `roll-misses:<ip>:*`: `SCAN` on a shared
 * Redis walks every key in the keyspace to answer one 200, which is not
 * something a guest read should ever do.
 */
export function guestMissIndexKey(ip: string): string {
  return `roll-miss-slugs:${addressKey(ip)}`;
}

export interface SlugGuardState {
  /** This address is locked for this slug, or for every slug. Answer the miss 404. */
  locked: boolean;
  /** The address has spent its sub-route budget. Only the sub-routes answer 404 for it. */
  subLocked: boolean;
  /** The address carries miss counts a hit should clear. */
  hasMisses: boolean;
}

/** One round trip, before the slug is looked up. */
export async function slugGuardState(redis: Redis, ip: string, slug: string): Promise<SlugGuardState> {
  const replies = await redis
    .pipeline()
    .mget(guestMissKey(ip, slug), guestSweepKey(ip), guestSubSweepKey(ip))
    .exists(guestMissIndexKey(ip))
    .exec();
  if (replies === null) throw new Error('redis pipeline was aborted');
  for (const [err] of replies) if (err !== null) throw err;

  const [misses, sweep, subSweep] = replies[0]?.[1] as [string | null, string | null, string | null];
  return {
    locked: Number(misses) >= MISS_LIMIT || Number(sweep) >= SWEEP_LIMIT,
    subLocked: Number(subSweep) >= SUB_SWEEP_LIMIT,
    hasMisses: Number(replies[1]?.[1]) > 0,
  };
}

/** The slug resolved to nothing: count it against the pair and the address. */
export async function recordSlugMiss(redis: Redis, ip: string, slug: string): Promise<void> {
  const indexKey = guestMissIndexKey(ip);
  await Promise.all([
    incrWithTtl(redis, guestMissKey(ip, slug), MISS_TTL_SECONDS),
    incrWithTtl(redis, guestSweepKey(ip), MISS_TTL_SECONDS),
    // Remembered so a later hit can clear this count too.
    redis.pipeline().sadd(indexKey, slug).expire(indexKey, MISS_TTL_SECONDS).exec(),
  ]);
}

/**
 * An unknown slug on a sub-route. Counted apart from the page counters, so a
 * crowd of stale tabs cannot spend the budget the roll page and PIN route use.
 */
export async function recordSubRouteMiss(redis: Redis, ip: string): Promise<void> {
  await incrWithTtl(redis, guestSubSweepKey(ip), MISS_TTL_SECONDS);
}

/**
 * The slug resolved: clear every pair count this address carries. The sweep
 * count is left alone on purpose (see routes/guest-rolls.ts).
 */
export async function forgiveSlugMisses(redis: Redis, ip: string): Promise<void> {
  const indexKey = guestMissIndexKey(ip);
  const missed = await redis.smembers(indexKey);
  await redis.del(indexKey, ...missed.map((code) => guestMissKey(ip, code)));
}
