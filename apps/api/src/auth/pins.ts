import { randomBytes, scrypt, timingSafeEqual, type ScryptOptions } from 'node:crypto';

/**
 * Roll PINs (03 §9 `privacy: 'pin'`).
 *
 * A PIN is human-chosen and short, which is the opposite of a device/host token
 * — so unlike `tokens.ts` this uses a deliberately slow, salted KDF (scrypt,
 * from node:crypto; no argon2 dependency) rather than a bare digest.
 *
 * Be honest about what that buys: a 4-digit PIN is 10 000 candidates, so even
 * at ~50 ms per guess an offline attacker with the hash is through in minutes.
 * scrypt raises the cost of a stolen-database attack; the defence against
 * *online* guessing is rate limiting, which Task 36 adds. Neither is a
 * substitute for the other.
 */

/**
 * Stored as `scrypt$<N>$<r>$<p>$<salt>$<key>` (salt and key base64url).
 *
 * Self-describing on purpose: the parameters live in the row, so raising the
 * cost later re-hashes on next use instead of invalidating every existing PIN.
 */
const FORMAT = 'scrypt';
const SALT_BYTES = 16;
const KEY_BYTES = 32;

/** ~16 MiB and ~30 ms per hash. `maxmem` must clear 128 * N * r or scrypt throws. */
const PARAMS: Required<Pick<ScryptOptions, 'N' | 'r' | 'p'>> = { N: 16_384, r: 8, p: 1 };
const MAX_MEM = 64 * 1024 * 1024;

function derive(pin: string, salt: Buffer, keyBytes: number): Promise<Buffer> {
  return new Promise((resolve, reject) => {
    scrypt(pin, salt, keyBytes, { ...PARAMS, maxmem: MAX_MEM }, (err, derived) => {
      if (err) reject(err);
      else resolve(derived);
    });
  });
}

export async function hashPin(pin: string): Promise<string> {
  const salt = randomBytes(SALT_BYTES);
  // Same slots as `verifyPin`: roll creation is unauthenticated, and a hash is
  // the same 16 MiB on the same libuv pool as a verification.
  await acquireVerifier();
  let key: Buffer;
  try {
    key = await derive(pin, salt, KEY_BYTES);
  } finally {
    releaseVerifier();
  }
  return [
    FORMAT,
    PARAMS.N,
    PARAMS.r,
    PARAMS.p,
    salt.toString('base64url'),
    key.toString('base64url'),
  ].join('$');
}

/* ---------------------------------------------------- the CPU is a limit -- */

/**
 * A PIN verification is ~30 ms of ~16 MiB scrypt, and that cost cuts both ways:
 * it is what makes a stolen `pin_hash` expensive to attack, and it is what
 * makes `POST /api/rolls/:slug/pin` the most expensive unauthenticated route on
 * the server. Node runs scrypt on the libuv threadpool — four threads by
 * default — so unbounded concurrent verifications do not merely queue, they
 * starve every other threadpool user in the process (file reads, zlib, DNS)
 * while the event loop stays idle and looks healthy.
 *
 * So the gate is explicit rather than accidental. Four in flight, matching the
 * default threadpool; a bounded waiting line behind it; and past that the
 * caller is told to come back, which is a truthful 503 rather than a request
 * that sits until it times out. The per-roll lockout and the per-address limit
 * bound the arrival rate above this; this bounds what a burst that gets through
 * both can do to the rest of the process.
 */
const MAX_CONCURRENT_VERIFICATIONS = 4;
const MAX_QUEUED_VERIFICATIONS = 32;

/** Thrown when the waiting line is full. The route turns it into a 503. */
export class PinVerifierBusyError extends Error {
  constructor() {
    super('PIN verification is saturated');
    this.name = 'PinVerifierBusyError';
  }
}

let inFlight = 0;
const waiting: (() => void)[] = [];

async function acquireVerifier(): Promise<void> {
  if (inFlight < MAX_CONCURRENT_VERIFICATIONS) {
    inFlight += 1;
    return;
  }
  if (waiting.length >= MAX_QUEUED_VERIFICATIONS) throw new PinVerifierBusyError();
  await new Promise<void>((resolve) => waiting.push(resolve));
  inFlight += 1;
}

function releaseVerifier(): void {
  inFlight -= 1;
  const next = waiting.shift();
  if (next !== undefined) next();
}

/**
 * Verifies a candidate PIN against a stored hash.
 *
 * `null`/unparseable stored value returns false rather than throwing: a roll
 * marked `privacy: 'pin'` with no `pin_hash` is a misconfiguration, and the
 * safe reading of a missing lock is "locked", not "open".
 *
 * The two cheap refusals above the semaphore are deliberate: a stored value
 * that is absent or unparseable costs no scrypt at all, so a misconfigured roll
 * cannot consume a verification slot.
 */
export async function verifyPin(pin: string, stored: string | null): Promise<boolean> {
  if (stored === null) return false;

  const parts = stored.split('$');
  if (parts.length !== 6 || parts[0] !== FORMAT) return false;

  const [, rawN, rawR, rawP, rawSalt, rawKey] = parts as [
    string,
    string,
    string,
    string,
    string,
    string,
  ];
  const N = Number(rawN);
  const r = Number(rawR);
  const p = Number(rawP);
  if (!Number.isSafeInteger(N) || !Number.isSafeInteger(r) || !Number.isSafeInteger(p)) {
    return false;
  }

  const salt = Buffer.from(rawSalt, 'base64url');
  const expected = Buffer.from(rawKey, 'base64url');
  if (salt.length === 0 || expected.length === 0) return false;

  await acquireVerifier();
  let actual: Buffer | null;
  try {
    actual = await new Promise<Buffer | null>((resolve) => {
      scrypt(pin, salt, expected.length, { N, r, p, maxmem: MAX_MEM }, (err, derived) => {
        resolve(err ? null : derived);
      });
    });
  } finally {
    releaseVerifier();
  }
  if (actual === null || actual.length !== expected.length) return false;

  // Unchanged, and deliberately so: the comparison that decides stays
  // constant-time, and the scrypt parameters above stay where they were.
  return timingSafeEqual(actual, expected);
}
