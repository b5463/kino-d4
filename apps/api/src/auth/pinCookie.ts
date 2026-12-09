import '@fastify/cookie';
import { createHash } from 'node:crypto';
import type { FastifyRequest } from 'fastify';
import { timingSafeHexEqual } from './tokens';

export const pinCookieName = (rollId: string): string => `kino_pin_${rollId}`;

/**
 * The cookie's payload. It is derived from the roll's *current* `pinHash`, so
 * changing a roll's PIN silently invalidates every session issued under the old
 * one — which is what a host who rotates a leaked PIN expects to happen.
 *
 * It carries no secret: the stored hash is already salted scrypt output, and
 * this is a truncated digest of it. The cookie's unforgeability comes from
 * @fastify/cookie's signature, not from this value.
 */
export function pinFingerprint(rollId: string, pinHash: string | null): string {
  return createHash('sha256').update(`${rollId}:${pinHash ?? ''}`).digest('hex').slice(0, 32);
}

/** Thirty days: a roll outlives its event, and re-typing the PIN each visit is hostile. */
export const PIN_COOKIE_MAX_AGE_SECONDS = 30 * 24 * 60 * 60;

function pinCookieAccepted(
  request: FastifyRequest,
  rollId: string,
  pinHash: string | null,
): boolean {
  const raw = request.cookies[pinCookieName(rollId)];
  if (raw === undefined) return false;

  const unsigned = request.unsignCookie(raw);
  if (!unsigned.valid || unsigned.value === null) return false;

  return timingSafeHexEqual(unsigned.value, pinFingerprint(rollId, pinHash));
}

/**
 * "May this anonymous request read this roll?" — the whole guest rule, as one
 * function, keyed on the roll **row** rather than on a slug.
 *
 * `guestRollAccess` below is the slug-shaped front door and calls this. Task
 * 20's `GET /api/assets/:assetId/content` has no slug to key on — it derives the
 * roll from the asset — and calls the same function rather than growing a second
 * copy of the cookie name, the fingerprint derivation or the `privacy === 'pin'`
 * test. Two copies of an access rule is how one of them ends up a version
 * behind.
 *
 * The caller passes `pinHash` explicitly, from a local it drops immediately, so
 * this can never be handed something that carries the hash onward.
 */
export function guestMayReadRoll(
  request: FastifyRequest,
  roll: { id: string; privacy: string },
  pinHash: string | null,
): boolean {
  return roll.privacy !== 'pin' || pinCookieAccepted(request, roll.id, pinHash);
}
