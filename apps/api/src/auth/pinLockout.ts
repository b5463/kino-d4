import type { Redis } from 'ioredis';
import { addressKey } from '../net/addressKey';

/**
 * Wrong-PIN counting for `POST /api/rolls/:slug/pin`. Two counters.
 *
 * 1. Per (roll, address). Five wrong PINs in fifteen minutes and that address
 *    is refused on that roll until the window ends. Nobody else is affected.
 *    A correct PIN from the address clears its count, so a crowd on one venue
 *    address that fumbles now and then does not lock itself out. The cost: the
 *    people on one address share the five, and five wrong in a row with no
 *    correct one between them closes the door for that address.
 *
 * 2. Per roll, the backstop against a guesser spread over many addresses. It
 *    counts verified wrong PINs only, so an address that is already refused
 *    adds nothing and it takes at least ten addresses to reach fifty. At fifty
 *    in fifteen minutes the roll refuses every PIN for two minutes, and until
 *    the window ends each further wrong PIN locks it for two more. A correct
 *    PIN does not clear this count.
 *
 * The roll counter used to be the only one, at ten: anyone with the link could
 * post ten wrong PINs every fifteen minutes and keep every new guest out.
 *
 * ## Guess rate
 *
 * The shortest PIN the API accepts is 4 characters (`createBody` and
 * `patchBody`, max 64), so the worst case is 10 000 four-digit PINs.
 *
 *   - One address: 5 per 15 min = 20 guesses an hour. 500 hours to try them all.
 *   - Twelve or more addresses: 50, then one per expired lock, so at most 57
 *     per 15 min = 228 an hour. 44 hours to try them all; about a 14 % chance
 *     of a hit across a six-hour evening.
 *
 * Accepted because the old 40 an hour was bought with a lock any single phone
 * could hold shut, and a guesser with a dozen addresses aimed at one party's
 * photos is the rarer case. A host who wants better odds sets a longer PIN.
 * Both locks are checked before scrypt runs.
 */

/** Wrong PINs one address gets on one roll per window. */
export const PIN_ADDRESS_ATTEMPT_LIMIT = 5;
/** The address window, fixed from the first wrong PIN. Also the address lock. */
export const PIN_ADDRESS_WINDOW_SECONDS = 15 * 60;
/** Wrong PINs a roll takes from all addresses per window before it locks. */
export const PIN_ROLL_ATTEMPT_LIMIT = 50;
/** The roll window, fixed from the first wrong PIN. */
export const PIN_ROLL_WINDOW_SECONDS = 15 * 60;
/** How long the roll refuses every PIN once the roll count is at its limit. */
export const PIN_ROLL_LOCK_SECONDS = 2 * 60;

/** A slot is given back when its check ends; this bounds a leak from a dead process. */
const PIN_IN_FLIGHT_SECONDS = 60;

/* Keyed by roll id, never by slug: regenerating a slug must not reset a count. */

export function pinAddressAttemptKey(rollId: string, ip: string): string {
  return `pin-attempts:${rollId}:${addressKey(ip)}`;
}

export function pinAddressInFlightKey(rollId: string, ip: string): string {
  return `pin-inflight:${rollId}:${addressKey(ip)}`;
}

export function pinRollAttemptKey(rollId: string): string {
  return `pin-roll-attempts:${rollId}`;
}

export function pinRollInFlightKey(rollId: string): string {
  return `pin-roll-inflight:${rollId}`;
}

export function pinRollLockKey(rollId: string): string {
  return `pin-roll-lock:${rollId}`;
}

/** KEYS order shared by every script below. */
function keysOf(rollId: string, ip: string): string[] {
  return [
    pinAddressAttemptKey(rollId, ip),
    pinAddressInFlightKey(rollId, ip),
    pinRollAttemptKey(rollId),
    pinRollInFlightKey(rollId),
    pinRollLockKey(rollId),
  ];
}

/** ARGV order shared by RESERVE and FAIL. */
const LIMIT_ARGS = [
  PIN_ADDRESS_ATTEMPT_LIMIT,
  PIN_ADDRESS_WINDOW_SECONDS,
  PIN_ROLL_ATTEMPT_LIMIT,
  PIN_ROLL_WINDOW_SECONDS,
  PIN_ROLL_LOCK_SECONDS,
  PIN_IN_FLIGHT_SECONDS,
].map(String);

/** Decrements only a positive count: DECR on a missing key would create -1 with no TTL. */
const LUA_RELEASE = `
local function release(key)
  local n = tonumber(redis.call('GET', key) or '0')
  if n > 0 then redis.call('DECR', key) end
end`;

/**
 * Takes one in-flight slot on the address and one on the roll, or says why not.
 * Returns {-1, ttl} address locked, {-2, ttl} roll locked, {0, 0} wait, {1, 0}
 * reserved.
 *
 * Failures + in-flight stay under the limit on both counters, so a burst of
 * guesses queued on the verifier cannot all pass before the first failure is
 * written. Once the roll count is at its limit and the lock has run out, one
 * check at a time may run: a wrong one locks the roll again.
 *
 * A lock whose key lost its TTL is re-armed here, so it cannot hold for good.
 */
const RESERVE = `
local function remaining(key, window)
  local ttl = redis.call('TTL', key)
  if ttl == -1 then
    redis.call('EXPIRE', key, window)
    return tonumber(window)
  end
  if ttl < 1 then return 1 end
  return ttl
end
local addrFail = tonumber(redis.call('GET', KEYS[1]) or '0')
if addrFail >= tonumber(ARGV[1]) then return {-1, remaining(KEYS[1], ARGV[2])} end
if redis.call('EXISTS', KEYS[5]) == 1 then return {-2, remaining(KEYS[5], ARGV[5])} end
local addrIn = math.max(tonumber(redis.call('GET', KEYS[2]) or '0'), 0)
if addrFail + addrIn >= tonumber(ARGV[1]) then return {0, 0} end
local rollFail = tonumber(redis.call('GET', KEYS[3]) or '0')
local rollIn = math.max(tonumber(redis.call('GET', KEYS[4]) or '0'), 0)
if rollIn >= math.max(tonumber(ARGV[3]) - rollFail, 1) then return {0, 0} end
redis.call('SET', KEYS[2], addrIn + 1, 'EX', ARGV[6])
redis.call('SET', KEYS[4], rollIn + 1, 'EX', ARGV[6])
return {1, 0}`;

/**
 * One wrong PIN: both counts go up, the roll lock is set when the roll count
 * is at its limit, and both slots are released. One script, so the count is
 * never behind the release. Both windows are fixed from the first failure, and
 * a count that lost its TTL gets it back. Returns like RESERVE, without wait.
 */
const FAIL = `${LUA_RELEASE}
local function bump(key, window)
  local n = redis.call('INCR', key)
  if n == 1 or redis.call('TTL', key) == -1 then redis.call('EXPIRE', key, window) end
  return n
end
local addrFail = bump(KEYS[1], ARGV[2])
local rollFail = bump(KEYS[3], ARGV[4])
local rollLocked = rollFail >= tonumber(ARGV[3])
if rollLocked then redis.call('SET', KEYS[5], '1', 'EX', ARGV[5]) end
release(KEYS[2])
release(KEYS[4])
if addrFail >= tonumber(ARGV[1]) then return {-1, math.max(redis.call('TTL', KEYS[1]), 1)} end
if rollLocked then return {-2, tonumber(ARGV[5])} end
return {1, 0}`;

/** A correct PIN: the address's count is cleared, the roll's is not. */
const SUCCEED = `${LUA_RELEASE}
redis.call('DEL', KEYS[1])
release(KEYS[2])
release(KEYS[4])
return 1`;

/** The check never ran or never answered: slots back, counts untouched. */
const RELEASE = `${LUA_RELEASE}
release(KEYS[2])
release(KEYS[4])
return 1`;

export interface PinLock {
  /** Which counter refused: this address on this roll, or the whole roll. */
  scope: 'address' | 'roll';
  /** Seconds until the lock ends. */
  retryAfter: number;
}

/** `wait`: every slot that remains is held by a check still running. */
export type PinReservation = 'reserved' | 'wait' | PinLock;

function lockOf(reply: unknown): PinLock | null {
  const [code, ttl] = reply as [number, number];
  if (code === -1) return { scope: 'address', retryAfter: Number(ttl) };
  if (code === -2) return { scope: 'roll', retryAfter: Number(ttl) };
  return null;
}

export async function tryReservePinAttempt(
  redis: Redis,
  rollId: string,
  ip: string,
): Promise<PinReservation> {
  const reply = await redis.eval(RESERVE, 5, ...keysOf(rollId, ip), ...LIMIT_ARGS);
  const lock = lockOf(reply);
  if (lock !== null) return lock;
  return Number((reply as [number, number])[0]) === 1 ? 'reserved' : 'wait';
}

/** Poll interval and deadline while every slot is held by a check still running. */
const RESERVE_POLL_MS = 25;
const RESERVE_WAIT_MS = 5_000;

/**
 * Reserves a slot before the PIN is verified, waiting while the slots are held
 * by other checks. A burst of right PINs from one address therefore queues
 * instead of being refused. `wait` is returned when the deadline passes; the
 * caller answers 503.
 */
export async function reservePinAttempt(
  redis: Redis,
  rollId: string,
  ip: string,
): Promise<PinReservation> {
  const deadline = Date.now() + RESERVE_WAIT_MS;
  for (;;) {
    const outcome = await tryReservePinAttempt(redis, rollId, ip);
    if (outcome !== 'wait' || Date.now() >= deadline) return outcome;
    await new Promise((resolve) => setTimeout(resolve, RESERVE_POLL_MS));
  }
}

/** Records one wrong PIN, releases its slots, and returns the lock it caused, if any. */
export async function recordPinFailure(
  redis: Redis,
  rollId: string,
  ip: string,
): Promise<PinLock | null> {
  return lockOf(await redis.eval(FAIL, 5, ...keysOf(rollId, ip), ...LIMIT_ARGS));
}

/** A correct PIN: clears this address's count on the roll and releases its slots. */
export async function recordPinSuccess(redis: Redis, rollId: string, ip: string): Promise<void> {
  await redis.eval(SUCCEED, 5, ...keysOf(rollId, ip));
}

/** Gives the slots back without counting: the verifier was busy. */
export async function releasePinAttempt(redis: Redis, rollId: string, ip: string): Promise<void> {
  await redis.eval(RELEASE, 5, ...keysOf(rollId, ip));
}
