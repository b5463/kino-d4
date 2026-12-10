/**
 * `POST /api/rolls/:slug/pin`: a PIN for the signed cookie the guest gate reads.
 *
 * In `auth/` rather than `routes/` because it and `guestRollGate` are two
 * halves of one mechanism: the cookie name and value format have one
 * definition site, `./pinCookie`.
 */
import { eq } from 'drizzle-orm';
import { z } from 'zod';
import type { FastifyInstance, FastifyReply } from 'fastify';
import '@fastify/cookie';
import { rolls } from '../db/schema';
import { pinAttemptRateLimit } from '../plugins/rateLimits';
import { PinVerifierBusyError, verifyPin } from './pins';
import {
  type PinLock,
  recordPinFailure,
  recordPinSuccess,
  releasePinAttempt,
  reservePinAttempt,
} from './pinLockout';
import { pinCookieName, pinFingerprint, PIN_COOKIE_MAX_AGE_SECONDS } from './pinCookie';
import { forgiveSlugMisses, recordSlugMiss, slugGuardState } from './slugGuard';
import { fail, issuePaths, slugParam } from './shared';

const pinBody = z.object({ pin: z.string().min(1).max(64) });

export function registerPinRoute(app: FastifyInstance): void {
  /**
   * Exchanges a PIN for the signed session cookie `guestRollAccess` looks for.
   * Guests are anonymous (03 §18) — this grants access to one roll and
   * establishes no identity.
   */
  app.post('/api/rolls/:slug/pin', { config: pinAttemptRateLimit }, async (request, reply) => {
    const parsed = pinBody.safeParse(request.body);
    if (!parsed.success) {
      return fail(reply, 400, 'INVALID_BODY', `invalid or missing: ${issuePaths(parsed.error)}`);
    }

    const slug = slugParam(request);
    if (slug === null) {
      return fail(reply, 400, 'SLUG_REQUIRED', 'missing :slug path parameter');
    }

    // 404 / 400 / 401 here tell an unknown slug from a real one, so this
    // route counts misses exactly as `guestRollPage` does.
    const guard = await slugGuardState(app.redis, request.ip, slug);
    if (guard.locked) {
      return fail(reply, 404, 'ROLL_NOT_FOUND', 'no roll with that slug');
    }

    const [row] = await app.db
      .select({ id: rolls.id, privacy: rolls.privacy, pinHash: rolls.pinHash })
      .from(rolls)
      .where(eq(rolls.slug, slug))
      .limit(1);
    if (row === undefined) {
      await recordSlugMiss(app.redis, request.ip, slug);
      return fail(reply, 404, 'ROLL_NOT_FOUND', 'no roll with that slug');
    }
    if (guard.hasMisses) await forgiveSlugMisses(app.redis, request.ip);
    if (row.privacy !== 'pin') {
      return fail(reply, 400, 'ROLL_HAS_NO_PIN', 'this roll is not PIN protected');
    }

    /**
     * 429 with `retry-after`, not 401: the caller is being rate limited, and
     * saying so is not a disclosure. The roll's existence was already
     * confirmed by the 404 two checks up, and this answer says nothing about
     * whether any PIN was right. One code for all three locks; the message
     * says whether it is this address, its network or the whole roll.
     */
    const lockedOut = (lock: PinLock): FastifyReply => {
      reply.header('retry-after', String(lock.retryAfter));
      const whose = {
        address: 'from this address',
        group: 'from this network',
        roll: 'for this roll',
      }[lock.scope];
      return fail(
        reply,
        429,
        'PIN_LOCKED',
        `too many wrong PINs ${whose}; try again in ${lock.retryAfter} seconds`,
      );
    };

    // The wrong-PIN counters are checked and a slot is reserved before any
    // scrypt runs: a locked address or roll costs no verification, and
    // guesses queued on the verifier cannot all pass before the first
    // failure is written. A right PIN that finds every slot taken waits for
    // one instead of being refused. See `pinLockout.ts`.
    const reservation = await reservePinAttempt(app.redis, row.id, request.ip);
    if (typeof reservation === 'object') return lockedOut(reservation);
    if (reservation === 'wait') {
      reply.header('retry-after', '2');
      return fail(reply, 503, 'PIN_VERIFIER_BUSY', 'too many PIN checks at once; retry shortly');
    }

    // The submitted PIN is never logged and never echoed: Task 14's request
    // serializer is an allow-list that excludes bodies, and this reply says
    // only whether it matched.
    let opened: boolean;
    try {
      opened = await verifyPin(parsed.data.pin, row.pinHash);
    } catch (err) {
      // Every verification slot and the whole waiting line are busy. A 503
      // with a retry hint is the honest answer; the alternative is a request
      // that sits in a queue until the client gives up.
      await releasePinAttempt(app.redis, row.id, request.ip);
      if (!(err instanceof PinVerifierBusyError)) throw err;
      reply.header('retry-after', '2');
      return fail(reply, 503, 'PIN_VERIFIER_BUSY', 'too many PIN checks at once; retry shortly');
    }

    if (!opened) {
      // Counted and released in one script. The attempt that reaches a
      // limit says so itself.
      const lock = await recordPinFailure(app.redis, row.id, request.ip);
      if (lock !== null) return lockedOut(lock);
      return fail(reply, 401, 'INVALID_PIN', 'that PIN does not open this roll');
    }

    // Clears this address's count on the roll; the group and roll counts stay.
    await recordPinSuccess(app.redis, row.id, request.ip);

    reply.setCookie(pinCookieName(row.id), pinFingerprint(row.id, row.pinHash), {
      signed: true,
      httpOnly: true,
      sameSite: 'lax',
      path: '/',
      // 05 §13 wants secure cookies. `'auto'` sets Secure from the actual
      // request protocol, so production https gets it and http://localhost
      // still works in dev and test — no environment string to get wrong.
      //
      // Caveat for deployment: behind a TLS-terminating proxy Fastify sees
      // http unless `trustProxy` is enabled, which would silently drop the
      // Secure flag. Enabling it is a server-level decision; see the README.
      secure: 'auto',
      maxAge: PIN_COOKIE_MAX_AGE_SECONDS,
    });

    return { ok: true };
  });
}
