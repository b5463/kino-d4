import type { FastifyPluginAsync } from 'fastify';
import { guestReadRateLimit } from '../plugins/rateLimits';
import { rollOf } from '../auth/plugins';
import { guestRollView, rollLaunchShade } from '../rolls/rolls';
import { visibleCaptureCount } from '../uploads/uploads';

/**
 * The guest's view of a roll (03 §6, 03 §9).
 *
 * No authentication: the secret URL is the access control for an unlisted
 * roll, and the PIN gate sits on top for a roll that has one. A guest is
 * anonymous (03 §18). A closed roll still answers 200: closing stops uploads
 * (`assertRollAcceptsUploads`), it does not take the gallery away (03 §22).
 * `X-Robots-Tag` is set for all of `/api/rolls/` by `robotsPlugin`.
 *
 * ## Slug misses
 *
 * The 404 for an unknown slug is a slug oracle, and the 300/min read bucket
 * alone allows 18 000 codes an hour from one address. The counters are in
 * auth/slugGuard.ts. All are per hour and keyed on `addressKey(request.ip)`,
 * which follows `TRUST_PROXY`.
 *
 * - `MISS_LIMIT` 10, per address and slug. Counted by this route and the PIN
 *   route. The slug is in the key because a venue is one address: ten mistyped
 *   codes on the uplink must not take away the roll the party is standing in.
 * - `SWEEP_LIMIT` 100, per address across all slugs. Counted by the same two
 *   routes. Without it the per-slug key gives a walker a fresh budget for
 *   every code. At 100 the address is locked for every slug.
 * - `SUB_SWEEP_LIMIT` 1000, per address, counted by the sub-routes (captures,
 *   events, renders) and locking only them. Kept apart from the two above
 *   because after a slug change every open tab misses with the old slug.
 *
 * Every guest slug route honours the first two locks. A hit clears every
 * per-slug count the address carries (the missed slugs are kept in a set,
 * `guestMissIndexKey`, with the same hour): a guest who fumbles a code and
 * then types it right was not guessing. A hit does not clear the sweep count,
 * or a walker who knows one real slug would reset its budget every 99 guesses.
 *
 * A locked caller gets the same 404 as a miss. A 429 would tell a walker when
 * its counter tripped.
 */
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
      const [photoCount, launch] = await Promise.all([
        visibleCaptureCount(app.db, roll.id),
        rollLaunchShade(app.db, roll.id),
      ]);
      return guestRollView(roll, photoCount, launch);
    },
  );
};
