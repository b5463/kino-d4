import fp from 'fastify-plugin';
import { and, eq } from 'drizzle-orm';
import { z } from 'zod';
import type { FastifyReply, FastifyRequest, preHandlerHookHandler } from 'fastify';
// Pulls in the `reply.setCookie` / `request.unsignCookie` declarations. The
// plugin itself is registered in server.ts.
import '@fastify/cookie';
import { bearerToken, hashToken, timingSafeHexEqual, tokenScope } from './tokens';
import { PinVerifierBusyError, verifyPin } from './pins';
import {
  PIN_LOCKOUT_SECONDS,
  clearPinAttempts,
  pinLockoutOf,
  recordPinFailure,
  releasePinAttempt,
  reservePinAttempt,
} from './pinLockout';
import { forgiveSlugMisses, recordSlugMiss, recordSubRouteMiss, slugGuardState } from './slugGuard';
import { normalizeSlug } from '../rolls/slug';
import { captures, rollDevices, rolls } from '../db/schema';
import { deviceRowFor, pinAttemptRateLimit } from '../plugins/rateLimits';
import { publicRollColumns } from './context';
import {
  pinCookieName,
  pinFingerprint,
  PIN_COOKIE_MAX_AGE_SECONDS,
  guestMayReadRoll,
} from './pinCookie';
import { stampRollAccess } from './accessStamp';

/**
 * The three authentication scopes of 05 §12, as Fastify preHandlers.
 *
 *   device — `Authorization: Bearer kdt_...`   -> `request.device`
 *   host   — `Authorization: Bearer hrt_...`   -> `request.roll`
 *   guest  — anonymous, plus a signed PIN cookie for `privacy: 'pin'` rolls
 *
 * 07 §25 is the acceptance criterion these implement: a device token must not
 * host-moderate and must not enumerate unrelated rolls. Two mechanisms enforce
 * it, at two different times:
 *
 * 1. At runtime, a token of the wrong scope is 403, never 401 — the credential
 *    is real, the permission is not.
 * 2. At boot, the `onRoute` hook below refuses to start if a device-scoped
 *    route is mounted outside `/api/device/` (or a host one outside
 *    `/api/host/`). That turns the URL-space split from a convention every
 *    future task has to remember into an invariant the server enforces.
 *
 * The `POST /api/rolls/:slug/pin` route lives here rather than in `routes/`
 * because it and `guestRollAccess` are two halves of one mechanism: the cookie
 * name and value format need exactly one definition site.
 */

/** Error body shape, mirroring the device protocol's own errors (04 §18). */
function fail(reply: FastifyReply, status: number, code: string, message: string): FastifyReply {
  return reply.code(status).send({ code, message });
}

function paramOf(request: FastifyRequest, name: string): string | null {
  const params: unknown = request.params;
  if (typeof params !== 'object' || params === null) return null;
  const value = (params as Record<string, unknown>)[name];
  return typeof value === 'string' && value.length > 0 ? value : null;
}

/**
 * The `:slug` path parameter, canonicalised.
 *
 * Both slug-resolving preHandlers below go through this one function rather
 * than calling `paramOf(request, 'slug')` themselves, so the guest read and the
 * PIN exchange cannot drift apart on case. A roll that is readable at one
 * casing but not unlockable at it would be a dead end for the guest.
 */
function slugParam(request: FastifyRequest): string | null {
  const raw = paramOf(request, 'slug');
  return raw === null ? null : normalizeSlug(raw);
}

/** Reports only the offending field NAMES, never the submitted values. */
function issuePaths(error: z.ZodError): string {
  return error.issues.map((issue) => issue.path.join('.') || '(root)').join(', ');
}

/* ------------------------------------------------------------ host tokens -- */

/**
 * The credential half of host authentication: is there a host token at all, and
 * is it the right kind of token?
 *
 * Split out because `requireHost` and `requireHostCapture` differ only in how
 * they find the roll — one reads it from a path parameter, the other derives it
 * from a capture. Everything about the token is identical, and a second copy of
 * it would be a second place for the 401/403 distinction (07 §25) to be got
 * wrong. Returns null once it has already answered the request.
 */
function hostBearer(request: FastifyRequest, reply: FastifyReply): string | null {
  const token = bearerToken(request.headers.authorization);
  if (token === null) {
    fail(reply, 401, 'HOST_TOKEN_REQUIRED', 'expected Authorization: Bearer hrt_...');
    return null;
  }

  const scope = tokenScope(token);
  if (scope !== 'hrt') {
    // A real credential for the wrong scope is a permission failure; anything
    // else is simply not a credential.
    if (scope === 'kdt') {
      fail(reply, 403, 'WRONG_TOKEN_SCOPE', 'a device token cannot act as host');
    } else {
      fail(reply, 401, 'INVALID_HOST_TOKEN', 'not a host token');
    }
    return null;
  }
  return token;
}

/**
 * The one comparison that grants host access, in one place.
 *
 * Constant-time: the indexed lookup that found the row only selected a
 * candidate, and the equality that actually decides must not run through the
 * database's own byte comparison.
 */
function hostTokenOpens(token: string, hostTokenHash: string): boolean {
  return timingSafeHexEqual(hashToken(token), hostTokenHash);
}

/** The two scopes that own a slice of the URL space; guest routes own none. */
type AuthScope = 'device' | 'host';

const SCOPE_PREFIX: Record<AuthScope, string> = {
  device: '/api/device/',
  host: '/api/host/',
};

/**
 * Which scope a preHandler belongs to, for the boot-time URL check. A WeakMap
 * rather than a property on the function so the mark cannot be forged or
 * cleared by anything outside this module.
 */
const scopeOf = new WeakMap<object, AuthScope>();

function scoped(scope: AuthScope, handler: preHandlerHookHandler): preHandlerHookHandler {
  scopeOf.set(handler, scope);
  return handler;
}

const pinBody = z.object({ pin: z.string().min(1).max(64) });

/**
 * Whether this request carries the host token of the roll whose hash is passed.
 *
 * A *predicate*, unlike `requireHost` — it answers nothing and sends nothing, so
 * a route whose primary audience is a guest can ask "is this the host?" and
 * carry on. `deliverAsset` is the caller: an asset role that is not part of the
 * guest surface is the host's to fetch, and this is how it says so without
 * mounting a second copy of the delivery route under `/api/host/`.
 *
 * Reuses the same two primitives `requireHost` grants access with, so there is
 * still one definition of what a host credential is and one comparison.
 */
export function hostTokenPresented(request: FastifyRequest, hostTokenHash: string): boolean {
  const token = bearerToken(request.headers.authorization);
  if (token === null || tokenScope(token) !== 'hrt') return false;
  return hostTokenOpens(token, hostTokenHash);
}

export const authPlugin = fp(
  async (app) => {
    // Declared up front so every request object has the same shape; Fastify
    // deoptimises requests that grow new properties per-request.
    app.decorateRequest('device', null);
    app.decorateRequest('roll', null);
    app.decorateRequest('capture', null);

    /**
     * 07 §25, checked at boot rather than trusted to reviewers.
     *
     * `onRoute` only sees routes registered *after* this plugin, so `authPlugin`
     * must stay ahead of every route registration in `buildServer`.
     */
    app.addHook('onRoute', (route) => {
      const preHandlers: unknown[] = Array.isArray(route.preHandler)
        ? route.preHandler
        : route.preHandler === undefined
          ? []
          : [route.preHandler];

      for (const handler of preHandlers) {
        if (typeof handler !== 'function') continue;
        const scope = scopeOf.get(handler);
        if (scope === undefined || route.url.startsWith(SCOPE_PREFIX[scope])) continue;

        const methods = [route.method].flat().join('|');
        throw new Error(
          `Route ${methods} ${route.url} uses ${scope} authentication but is not mounted ` +
            `under ${SCOPE_PREFIX[scope]} — ${scope} routes must live there (07 §25).`,
        );
      }
    });

    app.decorate(
      'requireDevice',
      scoped('device', async (request, reply) => {
        const token = bearerToken(request.headers.authorization);
        if (token === null) {
          return fail(reply, 401, 'DEVICE_TOKEN_REQUIRED', 'expected Authorization: Bearer kdt_...');
        }

        const scope = tokenScope(token);
        if (scope !== 'kdt') {
          // A real credential for the wrong scope is a permission failure;
          // anything else is simply not a credential.
          return scope === 'hrt'
            ? fail(reply, 403, 'WRONG_TOKEN_SCOPE', 'this route accepts a device token only')
            : fail(reply, 401, 'INVALID_DEVICE_TOKEN', 'not a device token');
        }

        const presented = hashToken(token);
        // Through `deviceRowFor`, so the lookup the rate limiter already did on
        // the upload routes is not repeated here. It is the same index and the
        // same row; only the decision below is repeated, which it must be.
        const row = await deviceRowFor(request, presented);

        // The indexed lookup selects a candidate; the comparison that actually
        // decides is the constant-time one, so the equality that grants access
        // never runs through the database's own byte comparison.
        if (row === null || !timingSafeHexEqual(row.tokenHash, presented)) {
          return fail(reply, 401, 'INVALID_DEVICE_TOKEN', 'unknown or revoked device token');
        }

        request.device = {
          id: row.id,
          serial: row.serial,
          product: row.product,
          hardwareRevision: row.hardwareRevision,
        };
        return undefined;
      }),
    );

    app.decorate('requireDeviceRoll', (rollIdParam: string): preHandlerHookHandler =>
      scoped('device', async (request, reply) => {
        const device = request.device;
        if (device === null) {
          // Wiring bug, not a client error: 500 is the honest answer.
          throw new Error('requireDeviceRoll must run after requireDevice');
        }

        const rollId = paramOf(request, rollIdParam);
        if (rollId === null) {
          return fail(reply, 400, 'ROLL_ID_REQUIRED', `missing :${rollIdParam} path parameter`);
        }

        const [row] = await app.db
          .select({ ...publicRollColumns, joinedBy: rollDevices.deviceId })
          .from(rolls)
          .leftJoin(
            rollDevices,
            and(eq(rollDevices.rollId, rolls.id), eq(rollDevices.deviceId, device.id)),
          )
          .where(eq(rolls.id, rollId))
          .limit(1);

        if (row === undefined) {
          return fail(reply, 404, 'ROLL_NOT_FOUND', 'no such roll');
        }

        const { joinedBy, ...roll } = row;

        // "Operate on assigned/open Rolls" (03 §17): the device either created
        // the roll or has a `roll_devices` join row. Nothing else counts.
        if (roll.createdByDeviceId !== device.id && joinedBy === null) {
          return fail(reply, 403, 'DEVICE_NOT_IN_ROLL', 'this device is not part of that roll');
        }

        request.roll = roll;
        return undefined;
      }),
    );

    app.decorate('requireHost', (rollIdParam: string): preHandlerHookHandler =>
      scoped('host', async (request, reply) => {
        const token = hostBearer(request, reply);
        // The reply is already sent; returning it is how a Fastify preHandler
        // says "stop here" without a second send.
        if (token === null) return reply;

        const rollId = paramOf(request, rollIdParam);
        if (rollId === null) {
          return fail(reply, 400, 'ROLL_ID_REQUIRED', `missing :${rollIdParam} path parameter`);
        }

        const [row] = await app.db
          .select({ ...publicRollColumns, hostTokenHash: rolls.hostTokenHash })
          .from(rolls)
          .where(eq(rolls.id, rollId))
          .limit(1);
        // Distinguishing "no such roll" from "not your roll" is safe here: a
        // roll id is 128 random bits, so there is no id space to enumerate.
        if (row === undefined) {
          return fail(reply, 404, 'ROLL_NOT_FOUND', 'no such roll');
        }

        // Destructured out here and never re-attached: the hash is needed for
        // this comparison and for nothing downstream.
        const { hostTokenHash, ...roll } = row;
        if (!hostTokenOpens(token, hostTokenHash)) {
          return fail(reply, 403, 'INVALID_HOST_TOKEN', 'that host token does not open this roll');
        }

        request.roll = roll;
        return undefined;
      }),
    );

    app.decorate(
      'requireHostToken',
      scoped('host', async (request, reply) => {
        const token = hostBearer(request, reply);
        if (token === null) return reply;
        const presented = hashToken(token);

        const [row] = await app.db
          .select({ ...publicRollColumns, hostTokenHash: rolls.hostTokenHash })
          .from(rolls)
          .where(eq(rolls.hostTokenHash, presented))
          .limit(1);
        if (row === undefined || !timingSafeHexEqual(row.hostTokenHash, presented)) {
          return fail(reply, 401, 'INVALID_HOST_TOKEN', 'unknown or revoked host token');
        }

        const { hostTokenHash: _credential, ...roll } = row;
        request.roll = roll;
        return undefined;
      }),
    );

    /**
     * Host auth for the moderation routes of 03 §11, which are addressed by
     * **captureId** rather than by rollId.
     *
     * `requireHost` cannot express this: it keys the token comparison on a roll
     * id path parameter, and these routes have none. A host token for roll A must
     * not moderate a capture in roll B, so the roll is *derived* from the capture
     * and the comparison is made against **that** roll's hash — the same shape of
     * problem `deliverAsset` solves for guests by deriving the roll from the
     * asset.
     *
     * Nothing about the token is re-implemented: `hostBearer` and
     * `hostTokenOpens` above are the same two functions `requireHost` uses, so
     * there is one definition of what a host credential is and one comparison
     * that grants access.
     *
     * The order of answers is deliberate. An unknown capture is 404 **before**
     * the token is compared, which is safe for the same reason the roll lookup
     * above is: a capture id is 128 random bits, so there is no id space to
     * enumerate. A capture that exists under a roll this token does not open is
     * 403, which tells the caller nothing it did not already know — it named the
     * capture.
     */
    app.decorate('requireHostCapture', (captureIdParam: string): preHandlerHookHandler =>
      scoped('host', async (request, reply) => {
        const token = hostBearer(request, reply);
        // The reply is already sent; returning it is how a Fastify preHandler
        // says "stop here" without a second send.
        if (token === null) return reply;

        const captureId = paramOf(request, captureIdParam);
        if (captureId === null) {
          return fail(
            reply,
            400,
            'CAPTURE_ID_REQUIRED',
            `missing :${captureIdParam} path parameter`,
          );
        }

        // One query for both rows. The capture's roll is the only roll that can
        // authorize this request, so the join is not an optimisation — it is what
        // makes "whose hash do I compare against" unambiguous.
        const [row] = await app.db
          .select({
            // The roll spread goes FIRST and every capture column is prefixed.
            // Both, deliberately: a `rolls.visible` or `rolls.deleted_at` added
            // to `publicRollColumns` later would otherwise silently override the
            // capture's own flags and hand this route the wrong row's state.
            ...publicRollColumns,
            hostTokenHash: rolls.hostTokenHash,
            captureId: captures.id,
            captureVisible: captures.visible,
            captureDeletedAt: captures.deletedAt,
          })
          .from(captures)
          .innerJoin(rolls, eq(rolls.id, captures.rollId))
          .where(eq(captures.id, captureId))
          .limit(1);
        if (row === undefined) {
          return fail(reply, 404, 'CAPTURE_NOT_FOUND', 'no such capture');
        }

        const {
          captureId: id,
          captureVisible: visible,
          captureDeletedAt: deletedAt,
          hostTokenHash,
          ...roll
        } = row;
        if (!hostTokenOpens(token, hostTokenHash)) {
          return fail(reply, 403, 'INVALID_HOST_TOKEN', 'that host token does not open this roll');
        }

        request.roll = roll;
        request.capture = { id, rollId: roll.id, visible, deletedAt };
        return undefined;
      }),
    );

    /**
     * Every guest slug route honours the miss lock. The roll page
     * (`GET /api/rolls/:slug`) and the PIN route count misses per slug and per
     * address. The sub-routes count into their own per-address counter with a
     * limit of `SUB_SWEEP_LIMIT`, which locks only the sub-routes.
     *
     * One shared counter meant a regenerated slug turned every open guest tab
     * into a miss source: each one reconnects its event stream and refetches
     * with the old slug, thirty phones behind one NAT pass `SWEEP_LIMIT` in
     * under a minute, and the venue loses the new slug as well for an hour.
     * Not counting the sub-routes at all would leave them as a free way to
     * test slugs, so they keep a ceiling of their own.
     */
    const guestRollGate =
      (countMisses: boolean): preHandlerHookHandler =>
      async (request, reply) => {
        const slug = slugParam(request);
        if (slug === null) {
          return fail(reply, 400, 'SLUG_REQUIRED', 'missing :slug path parameter');
        }

        // A locked caller gets the miss answer before the roll table is touched.
        // See routes/guest-rolls.ts.
        const guard = await slugGuardState(app.redis, request.ip, slug);
        if (guard.locked || (!countMisses && guard.subLocked)) {
          return fail(reply, 404, 'ROLL_NOT_FOUND', 'no roll with that slug');
        }

        const [row] = await app.db
          .select({ ...publicRollColumns, pinHash: rolls.pinHash })
          .from(rolls)
          .where(eq(rolls.slug, slug))
          .limit(1);
        if (row === undefined) {
          if (countMisses) await recordSlugMiss(app.redis, request.ip, slug);
          else await recordSubRouteMiss(app.redis, request.ip);
          return fail(reply, 404, 'ROLL_NOT_FOUND', 'no roll with that slug');
        }
        // Found, whether or not the PIN gate then refuses: that is a hit.
        if (guard.hasMisses) await forgiveSlugMisses(app.redis, request.ip);

        // `pinHash` stays local. What lands on the request is the projection
        // without it, so a handler returning `rollOf(request)` cannot leak it.
        const { pinHash, ...roll } = row;
        if (!guestMayReadRoll(request, roll, pinHash)) {
          return fail(reply, 401, 'PIN_REQUIRED', 'this roll is PIN protected');
        }

        // Only after the gate has said yes, and only on the slug path: presenting
        // the current slug is the grant, and this is the receipt the asset route
        // reads. A refusal above stamps nothing.
        stampRollAccess(request, reply, roll);

        request.roll = roll;
        return undefined;
      };

    app.decorate('guestRollAccess', guestRollGate(false));
    app.decorate('guestRollPage', guestRollGate(true));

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
       * The per-roll counter, read before any scrypt runs. A roll that has
       * already taken `PIN_ATTEMPT_LIMIT` wrong answers refuses without
       * verifying, which closes the guessing and the CPU-burn at the same
       * point — they are one attack seen from two sides.
       *
       * 429 with `retry-after`, not 401: the caller is being rate limited, and
       * saying so is not a disclosure. The roll's existence was already
       * confirmed by the 404 two checks up, and this answer says nothing about
       * whether any PIN was right.
       */
      const lockout = await pinLockoutOf(app.redis, row.id);
      if (lockout.locked) {
        reply.header('retry-after', String(lockout.retryAfter));
        return fail(
          reply,
          429,
          'PIN_LOCKED',
          `too many wrong PINs for this roll; try again in ${lockout.retryAfter} seconds`,
        );
      }

      const lockedOut = (): FastifyReply => {
        reply.header('retry-after', String(PIN_LOCKOUT_SECONDS));
        return fail(
          reply,
          429,
          'PIN_LOCKED',
          `too many wrong PINs for this roll; try again in ${PIN_LOCKOUT_SECONDS} seconds`,
        );
      };

      // A slot is reserved before verifying: guesses queued on the verifier
      // would otherwise all pass the read above before the first failure is
      // written. Failures + in-flight never exceed the limit; a right PIN that
      // finds every slot taken waits for one instead of being refused.
      const reservation = await reservePinAttempt(app.redis, row.id);
      if (reservation === 'locked') return lockedOut();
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
        if (!(err instanceof PinVerifierBusyError)) throw err;
        await releasePinAttempt(app.redis, row.id);
        reply.header('retry-after', '2');
        return fail(reply, 503, 'PIN_VERIFIER_BUSY', 'too many PIN checks at once; retry shortly');
      }

      if (!opened) {
        // Failure written before the slot is released, so the pair never
        // undercounts.
        const failed = await recordPinFailure(app.redis, row.id);
        await releasePinAttempt(app.redis, row.id);
        // The attempt that reaches the limit says so itself.
        if (failed.locked) return lockedOut();
        return fail(reply, 401, 'INVALID_PIN', 'that PIN does not open this roll');
      }

      // A guest who got in resets the roll for everybody. See `pinLockout.ts`.
      await clearPinAttempts(app.redis, row.id);
      await releasePinAttempt(app.redis, row.id);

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
  },
  // `kino-redis` joined `kino-db` when the PIN route grew its per-roll
  // attempt counter: `app.redis` has to exist before this plugin loads.
  { name: 'kino-auth', dependencies: ['kino-db', 'kino-redis'] },
);

// Split by concern (audit SPLITS); re-exported so existing imports keep working.
export * from './context';
export * from './pinCookie';
export * from './accessStamp';
