import type { Redis } from 'ioredis';
import { incrWithTtl } from './counters';

/**
 * Per-**roll** PIN attempt counting, which is the control the PIN gate was
 * missing.
 *
 * The only defence used to be five attempts a minute per source address, and
 * that number is wrong in both directions once the deployment sits behind a
 * relay:
 *
 *   - every guest at a venue shares one public address, so a party where
 *     thirty phones type the PIN at the doors locks itself out of its own roll;
 *   - an attacker spread over a botnet keeps five guesses per address per
 *     minute against a 4-digit PIN, and the roll never notices, because nothing
 *     counted attempts *against the roll*.
 *
 * A counter on the roll fixes the second and is indifferent to the first: it
 * counts failures, and a venue whose guests type the right PIN produces none.
 * The two limits coexist by measuring different things — this one counts wrong
 * answers per roll, the rate limit counts requests per address across rolls — so
 * neither has to be loosened to make room for the other.
 *
 * ## The numbers, and what they buy
 *
 * Ten wrong PINs put a roll's PIN gate out of service for fifteen minutes. That
 * is 960 guesses a day against a space of 10 000 four-digit PINs, so walking
 * the whole space takes about ten days and the expected hit is around five —
 * against a roll that exists for one evening. It is not cryptographic and is
 * not claimed to be; it is the difference between "a laptop opens this in
 * twenty minutes" and "nobody bothers".
 *
 * A correct PIN clears the count, which is what keeps a fat-fingering crowd
 * from locking a real party out: any guest who gets in resets the roll for
 * everybody. That also means an attacker sharing a roll with legitimate guests
 * gets his ten back whenever one of them succeeds — accepted, because the
 * alternative punishes the party, and ten guesses per reset is still ten.
 */

/** Wrong PINs a roll tolerates before its gate closes. */
export const PIN_ATTEMPT_LIMIT = 10;

/** How long the count — and therefore the lockout — lives. */
export const PIN_LOCKOUT_SECONDS = 15 * 60;

/** Keyed by roll id, never by slug: regenerating a slug must not reset a count. */
export function pinAttemptKey(rollId: string): string {
  return `pin-attempts:${rollId}`;
}

export interface PinLockout {
  locked: boolean;
  /** Seconds until the count expires; `PIN_LOCKOUT_SECONDS` if Redis has no TTL yet. */
  retryAfter: number;
}

/**
 * Whether this roll's PIN gate is currently closed.
 *
 * Read **before** `verifyPin`, so a locked roll costs no scrypt: the CPU burn
 * and the guessing are the same attack seen from two sides, and refusing early
 * answers both.
 */
export async function pinLockoutOf(redis: Redis, rollId: string): Promise<PinLockout> {
  const key = pinAttemptKey(rollId);
  const attempts = Number(await redis.get(key));
  if (!Number.isFinite(attempts) || attempts < PIN_ATTEMPT_LIMIT) {
    return { locked: false, retryAfter: 0 };
  }
  const ttl = await redis.ttl(key);
  // A count with no TTL would lock the roll for good. Re-arm it.
  if (ttl === -1) await redis.expire(key, PIN_LOCKOUT_SECONDS);
  return { locked: true, retryAfter: ttl > 0 ? ttl : PIN_LOCKOUT_SECONDS };
}

/**
 * Records one wrong PIN and reports whether that was the one that closed the
 * gate.
 *
 * The TTL is set on the first failure only, so the window is fifteen minutes
 * from the first wrong answer rather than a sliding window a steady attacker
 * could hold open indefinitely.
 */
export async function recordPinFailure(redis: Redis, rollId: string): Promise<PinLockout> {
  const key = pinAttemptKey(rollId);
  const attempts = await incrWithTtl(redis, key, PIN_LOCKOUT_SECONDS);
  return attempts >= PIN_ATTEMPT_LIMIT
    ? { locked: true, retryAfter: PIN_LOCKOUT_SECONDS }
    : { locked: false, retryAfter: 0 };
}

/**
 * In-flight verifications per roll, kept apart from the failure count.
 *
 * One counter for both meant a correct PIN held a slot until it finished, so
 * ten guests typing the right PIN at once pushed the count to the limit and
 * the eleventh got 429. Now the lockout reads failures only, and the in-flight
 * count only decides whether an attempt may start verifying yet.
 *
 * Short TTL: a process that dies mid-verify leaks at most one slot for a minute.
 */
export function pinInFlightKey(rollId: string): string {
  return `pin-inflight:${rollId}`;
}

const PIN_IN_FLIGHT_SECONDS = 60;

/**
 * Takes an in-flight slot only if failures + in-flight stay under the limit.
 * Returns 'locked' (failures at the limit), 'wait' (the slots that remain are
 * held by attempts still verifying) or 'reserved'.
 */
const RESERVE = `
local failures = tonumber(redis.call('GET', KEYS[1]) or '0')
if failures >= tonumber(ARGV[1]) then return -1 end
local inflight = tonumber(redis.call('GET', KEYS[2]) or '0')
if inflight < 0 then inflight = 0 end
if failures + inflight >= tonumber(ARGV[1]) then return 0 end
redis.call('SET', KEYS[2], inflight + 1, 'EX', ARGV[2])
return 1`;

/** Decrements only a positive count: DECR on a missing key would create -1 with no TTL. */
const RELEASE = `
local n = tonumber(redis.call('GET', KEYS[1]) or '0')
if n > 0 then redis.call('DECR', KEYS[1]) end
return n`;

export type PinReservation = 'reserved' | 'wait' | 'locked';

export async function tryReservePinAttempt(redis: Redis, rollId: string): Promise<PinReservation> {
  const result = Number(
    await redis.eval(
      RESERVE,
      2,
      pinAttemptKey(rollId),
      pinInFlightKey(rollId),
      String(PIN_ATTEMPT_LIMIT),
      String(PIN_IN_FLIGHT_SECONDS),
    ),
  );
  if (result < 0) return 'locked';
  return result === 0 ? 'wait' : 'reserved';
}

/** Poll interval and deadline while every slot is held by an attempt still verifying. */
const RESERVE_POLL_MS = 25;
const RESERVE_WAIT_MS = 5_000;

/**
 * Reserves a slot **before** the PIN is verified, waiting while the remaining
 * slots are held by other attempts still verifying.
 *
 * Counting after `verifyPin` let every guess queued on the verifier pass the
 * lockout check before the first failure was written. Reserving first, with
 * failures + in-flight capped at the limit, means a burst of wrong guesses
 * verifies at most `PIN_ATTEMPT_LIMIT` of them, and a burst of right ones only
 * waits for a slot instead of being refused. 'wait' is returned when the
 * deadline passes; the caller answers 503.
 */
export async function reservePinAttempt(redis: Redis, rollId: string): Promise<PinReservation> {
  const deadline = Date.now() + RESERVE_WAIT_MS;
  for (;;) {
    const outcome = await tryReservePinAttempt(redis, rollId);
    if (outcome !== 'wait' || Date.now() >= deadline) return outcome;
    await new Promise((resolve) => setTimeout(resolve, RESERVE_POLL_MS));
  }
}

/** Gives a reserved slot back: the attempt finished or was never verified. */
export async function releasePinAttempt(redis: Redis, rollId: string): Promise<void> {
  await redis.eval(RELEASE, 1, pinInFlightKey(rollId));
}

/** A correct PIN clears the roll's failure count. See the note above on why. */
export async function clearPinAttempts(redis: Redis, rollId: string): Promise<void> {
  await redis.del(pinAttemptKey(rollId));
}
