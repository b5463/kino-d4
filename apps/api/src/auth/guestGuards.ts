/** The guest gate: slug to roll, the miss lock, the PIN cookie, the access stamp. */
import { eq } from 'drizzle-orm';
import type { FastifyInstance, preHandlerHookHandler } from 'fastify';
import { rolls } from '../db/schema';
import { stampRollAccess } from './accessStamp';
import { publicRollColumns } from './context';
import { guestMayReadRoll } from './pinCookie';
import { forgiveSlugMisses, recordSlugMiss, recordSubRouteMiss, slugGuardState } from './slugGuard';
import { fail, slugParam } from './shared';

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
export function guestRollGate(app: FastifyInstance, countMisses: boolean): preHandlerHookHandler {
  return async (request, reply) => {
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
}
