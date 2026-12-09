import type { FastifyPluginAsync } from 'fastify';
import { guestReadRateLimit } from '../plugins/rateLimits';
import { rollOf } from '../auth/plugins';
import { guestRollView } from '../rolls/rolls';
import { visibleCaptureCount } from '../uploads/uploads';

/**
 * The guest's view of a roll (03 §6, 03 §9).
 *
 * No authentication: the secret URL *is* the access control for an unlisted
 * roll, and `guestRollAccess` adds the PIN gate on top for a roll that has one.
 * A guest is anonymous (03 §18) and this route establishes no identity.
 *
 * A **closed** roll still answers 200 here. That is 03 §22 read literally —
 * closing stops uploads, it does not take the gallery away from the people who
 * were at the party. The upload side of that same rule is
 * `assertRollAcceptsUploads`, which Task 18 puts in front of the capture
 * routes.
 *
 * `X-Robots-Tag: noindex, nofollow` is not set here: it is set for the whole
 * `/api/rolls/` space by `robotsPlugin`, so a route added later cannot forget
 * it. See `rolls/robots.ts`.
 *
 * ## Enumeration controls
 *
 * The 404 for an unknown slug makes this route a slug oracle, and the 300/min
 * read bucket alone lets one address test 18 000 codes an hour. So it carries
 * two counters, because "somebody is guessing at one roll" and "somebody is
 * sweeping the slug space" are different attacks and one number could not
 * describe both. `request.ip` is the proxy-aware address, same as the rate
 * limiter's fallback key, so both follow `TRUST_PROXY`.
 *
 * ### 1. The miss count, keyed on address **and slug**
 *
 * It used to key on the address alone, and behind the relay every guest at a
 * venue is one address — so ten mistyped codes anywhere on the uplink took the
 * whole party's gallery away for an hour, including the roll they were standing
 * in. Adding the slug to the key makes the lock say what it actually means:
 * "this address has guessed at *this* code ten times". A venue's own slug is
 * never a miss, so a venue can no longer lock itself out of its own roll.
 *
 * ### 2. The sweep count, keyed on the address
 *
 * Splitting the first counter by slug would, on its own, hand an enumerator a
 * fresh budget for every code it tries, so it is not the whole control. The
 * sweep counter is: a hundred unknown slugs from one address in an hour and
 * that address loses the route entirely. The gap between the two numbers is the
 * point — a party where every phone fumbles a code twice produces a handful of
 * misses, while a walk of a six-character alphabet needs thousands.
 *
 * ### What a hit clears, and what it does not
 *
 * A hit clears **every** pair count this address is carrying, not just the one
 * for the slug that was found — which is the whole point of the split. A guest
 * who fumbles a code and then types it right is a guest who was never guessing,
 * and leaving the fumbled code's count standing would penalise exactly the
 * person the per-slug key exists to protect. Clearing only the found slug's own
 * key would be a no-op, since a slug that resolves has no miss count.
 *
 * That needs the missed slugs to be recoverable, so each miss also records its
 * slug in a per-address set (`guestMissIndexKey`). The set carries the same
 * hour as the counts and is dropped with them.
 *
 * The sweep count deliberately survives a hit: an enumerator that happens to
 * know one real slug would otherwise reset its own budget every ninety-nine
 * guesses.
 *
 * While locked, either way, the answer is the **same 404** a miss gets — a
 * distinct 429 would tell the walker exactly when its counter tripped, which is
 * a second oracle on top of the first.
 */

// The counters and their keys live in auth/slugGuard.ts. Every guest slug route
// honours the lock; this route (`guestRollPage`) and the PIN route count.
// The sub-routes do not: a regenerated slug would otherwise turn every open
// guest tab's reconnects into misses and lock a venue's address out.
export { guestMissIndexKey, guestMissKey, guestSweepKey } from '../auth/slugGuard';

export const guestRollRoutes: FastifyPluginAsync = async (app) => {
  app.get(
    '/api/rolls/:slug',
    {
      config: guestReadRateLimit,
      preHandler: app.guestRollPage,
    },
    async (request) => {
      const roll = rollOf(request);
      return guestRollView(roll, await visibleCaptureCount(app.db, roll.id));
    },
  );
};
