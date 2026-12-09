import type { Redis } from 'ioredis';
import { addressGroupKey, addressKey } from '../net/addressKey';

/**
 * Wrong-PIN counting for `POST /api/rolls/:slug/pin`. Three counters, all per
 * roll, all in fifteen-minute windows fixed from the first wrong PIN.
 *
 * 1. Per address (IPv4 address or IPv6 /64): 5. That address is then refused
 *    on that roll until the window ends. Nobody else is affected. The cost:
 *    the people on one venue address share the five.
 *
 * 2. Per group, IPv6 only (the /48): 15. One IPv6 site holds 65 536 /64s, and
 *    without this a single host that moves between them gets a fresh five each
 *    time. At 15 the whole /48 is refused, and only it. IPv4 has no group
 *    counter: the group would be the address itself.
 *
 * 3. Per roll, the backstop against a guesser spread over many networks: 50.
 *    The roll then refuses every PIN for two minutes, and until the window
 *    ends each further wrong PIN locks it for two more.
 *
 * Only a verified wrong PIN counts. An address or group that is already
 * refused adds nothing to the roll count, so one /48 can put at most 15 into
 * it and one IPv4 address at most 5: reaching 50 takes four /48s or ten IPv4
 * addresses.
 *
 * A correct PIN forgives the wrong PINs its own address still has counted: the
 * address count is cleared and the same number comes off the group and roll
 * counts. So a crowd on one venue address that fumbles now and then does not
 * lock itself out, and a caller who knows the PIN cannot build up the roll
 * count by mixing wrong PINs with right ones. Nobody else's failures are
 * forgiven: guests arriving during an attack do not reset the backstop.
 *
 * The roll counter used to be the only one, at ten: anyone with the link could
 * post ten wrong PINs every fifteen minutes and keep every new guest out.
 *
 * ## Guess rate
 *
 * The shortest PIN the API accepts is 4 characters (`createBody` and
 * `patchBody`, max 64), so the worst case is 10 000 four-digit PINs.
 *
 *   - One IPv4 address or one IPv6 /64: 5 per 15 min = 20 guesses an hour.
 *     500 hours to try them all.
 *   - One IPv6 /48, however many /64s it uses: 15 per 15 min = 60 an hour.
 *     167 hours to try them all.
 *   - Four or more /48s, or twelve or more IPv4 addresses: 50, then one per
 *     expired lock, so at most 57 per 15 min = 228 an hour. 44 hours to try
 *     them all; about a 14 % chance of a hit across a six-hour evening.
 *
 * Accepted because the old 40 an hour was bought with a lock any single phone
 * could hold shut, and a guesser with several networks aimed at one party's
 * photos is the rarer case. A host who wants better odds sets a longer PIN.
 * Every lock is checked before scrypt runs.
 */

/** Wrong PINs one address gets on one roll per window. */
export const PIN_ADDRESS_ATTEMPT_LIMIT = 5;
/** The address window, fixed from the first wrong PIN. Also the address lock. */
export const PIN_ADDRESS_WINDOW_SECONDS = 15 * 60;
/** Wrong PINs one IPv6 /48 gets on one roll per window, over all its /64s. */
export const PIN_GROUP_ATTEMPT_LIMIT = 15;
/** The group window, fixed from the first wrong PIN. Also the group lock. */
export const PIN_GROUP_WINDOW_SECONDS = 15 * 60;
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

export function pinGroupAttemptKey(rollId: string, ip: string): string {
  return `pin-group-attempts:${rollId}:${addressGroupKey(ip)}`;
}

export function pinGroupInFlightKey(rollId: string, ip: string): string {
  return `pin-group-inflight:${rollId}:${addressGroupKey(ip)}`;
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
    pinGroupAttemptKey(rollId, ip),
    pinGroupInFlightKey(rollId, ip),
  ];
}

/**
 * ARGV order shared by every script below. The last one is 1 when the address
 * has a group wider than itself (IPv6), 0 when the group counter is skipped.
 */
function argsOf(ip: string): string[] {
  return [
    PIN_ADDRESS_ATTEMPT_LIMIT,
    PIN_ADDRESS_WINDOW_SECONDS,
    PIN_ROLL_ATTEMPT_LIMIT,
    PIN_ROLL_WINDOW_SECONDS,
    PIN_ROLL_LOCK_SECONDS,
    PIN_IN_FLIGHT_SECONDS,
    PIN_GROUP_ATTEMPT_LIMIT,
    PIN_GROUP_WINDOW_SECONDS,
    addressGroupKey(ip) === addressKey(ip) ? 0 : 1,
  ].map(String);
}

/** Decrements only a positive count: DECR on a missing key would create -1 with no TTL. */
const LUA_RELEASE = `
local grouped = ARGV[9] == '1'
local function release(key)
  local n = tonumber(redis.call('GET', key) or '0')
  if n > 0 then redis.call('DECR', key) end
end
local function releaseAll()
  release(KEYS[2])
  release(KEYS[4])
  if grouped then release(KEYS[7]) end
end`;

/**
 * Takes one in-flight slot on the address, the group and the roll, or says why
 * not. Returns {-1, ttl} address locked, {-3, ttl} group locked, {-2, ttl}
 * roll locked, {0, 0} wait, {1, 0} reserved.
 *
 * Failures + in-flight stay under the limit on every counter, so a burst of
 * guesses queued on the verifier cannot all pass before the first failure is
 * written. Once the roll count is at its limit and the lock has run out, one
 * check at a time may run: a wrong one locks the roll again.
 *
 * A lock whose key lost its TTL is re-armed here, so it cannot hold for good.
 */
const RESERVE = `
local grouped = ARGV[9] == '1'
local function remaining(key, window)
  local ttl = redis.call('TTL', key)
  if ttl == -1 then
    redis.call('EXPIRE', key, window)
    return tonumber(window)
  end
  if ttl < 1 then return 1 end
  return ttl
end
local function count(key)
  return math.max(tonumber(redis.call('GET', key) or '0'), 0)
end
local addrFail = count(KEYS[1])
if addrFail >= tonumber(ARGV[1]) then return {-1, remaining(KEYS[1], ARGV[2])} end
local groupFail = 0
if grouped then
  groupFail = count(KEYS[6])
  if groupFail >= tonumber(ARGV[7]) then return {-3, remaining(KEYS[6], ARGV[8])} end
end
if redis.call('EXISTS', KEYS[5]) == 1 then return {-2, remaining(KEYS[5], ARGV[5])} end
local addrIn = count(KEYS[2])
if addrFail + addrIn >= tonumber(ARGV[1]) then return {0, 0} end
local groupIn = 0
if grouped then
  groupIn = count(KEYS[7])
  if groupFail + groupIn >= tonumber(ARGV[7]) then return {0, 0} end
end
local rollIn = count(KEYS[4])
if rollIn >= math.max(tonumber(ARGV[3]) - count(KEYS[3]), 1) then return {0, 0} end
redis.call('SET', KEYS[2], addrIn + 1, 'EX', ARGV[6])
redis.call('SET', KEYS[4], rollIn + 1, 'EX', ARGV[6])
if grouped then redis.call('SET', KEYS[7], groupIn + 1, 'EX', ARGV[6]) end
return {1, 0}`;

/**
 * One wrong PIN: every count goes up, the roll lock is set when the roll count
 * is at its limit, and the slots are released. One script, so a count is never
 * behind its release. A count that lost its TTL gets it back. Returns like
 * RESERVE, without wait.
 */
const FAIL = `${LUA_RELEASE}
local function bump(key, window)
  local n = redis.call('INCR', key)
  if n == 1 or redis.call('TTL', key) == -1 then redis.call('EXPIRE', key, window) end
  return n
end
local addrFail = bump(KEYS[1], ARGV[2])
local groupFail = 0
if grouped then groupFail = bump(KEYS[6], ARGV[8]) end
local rollFail = bump(KEYS[3], ARGV[4])
local rollLocked = rollFail >= tonumber(ARGV[3])
if rollLocked then redis.call('SET', KEYS[5], '1', 'EX', ARGV[5]) end
releaseAll()
if addrFail >= tonumber(ARGV[1]) then return {-1, math.max(redis.call('TTL', KEYS[1]), 1)} end
if grouped and groupFail >= tonumber(ARGV[7]) then
  return {-3, math.max(redis.call('TTL', KEYS[6]), 1)}
end
if rollLocked then return {-2, tonumber(ARGV[5])} end
return {1, 0}`;

/**
 * A correct PIN: the address's count is cleared and the same number comes off
 * the group and roll counts. DECRBY keeps a key's TTL. A roll lock already set
 * runs its two minutes.
 */
const SUCCEED = `${LUA_RELEASE}
local function forgive(key, n)
  local have = tonumber(redis.call('GET', key) or '0')
  if have <= 0 then return end
  if n >= have then redis.call('DEL', key) else redis.call('DECRBY', key, n) end
end
local mine = tonumber(redis.call('GET', KEYS[1]) or '0')
if mine > 0 then
  redis.call('DEL', KEYS[1])
  forgive(KEYS[3], mine)
  if grouped then forgive(KEYS[6], mine) end
end
releaseAll()
return 1`;

/** The check never ran or never answered: slots back, counts untouched. */
const RELEASE = `${LUA_RELEASE}
releaseAll()
return 1`;

export interface PinLock {
  /**
   * Which counter refused: this address on this roll, its IPv6 /48 on this
   * roll, or the whole roll.
   */
  scope: 'address' | 'group' | 'roll';
  /** Seconds until the lock ends. */
  retryAfter: number;
}

/** `wait`: every slot that remains is held by a check still running. */
export type PinReservation = 'reserved' | 'wait' | PinLock;

const SCOPE_OF: Readonly<Record<number, PinLock['scope']>> = {
  [-1]: 'address',
  [-2]: 'roll',
  [-3]: 'group',
};

function lockOf(reply: unknown): PinLock | null {
  const [code, ttl] = reply as [number, number];
  const scope = SCOPE_OF[Number(code)];
  return scope === undefined ? null : { scope, retryAfter: Number(ttl) };
}

function run(redis: Redis, script: string, rollId: string, ip: string): Promise<unknown> {
  return redis.eval(script, 7, ...keysOf(rollId, ip), ...argsOf(ip));
}

export async function tryReservePinAttempt(
  redis: Redis,
  rollId: string,
  ip: string,
): Promise<PinReservation> {
  const reply = await run(redis, RESERVE, rollId, ip);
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
  return lockOf(await run(redis, FAIL, rollId, ip));
}

/** A correct PIN: forgives this address's wrong PINs on the roll and releases its slots. */
export async function recordPinSuccess(redis: Redis, rollId: string, ip: string): Promise<void> {
  await run(redis, SUCCEED, rollId, ip);
}

/** Gives the slots back without counting: the verifier was busy. */
export async function releasePinAttempt(redis: Redis, rollId: string, ip: string): Promise<void> {
  await run(redis, RELEASE, rollId, ip);
}
