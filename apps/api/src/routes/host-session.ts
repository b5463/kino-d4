import type { FastifyPluginAsync, FastifyRequest } from 'fastify';
import { z } from 'zod';
import { rollOf } from '../auth/plugins';
import {
  clearHostCookie,
  hostCookieOf,
  presentedHostToken,
  setHostCookie,
} from '../auth/hostCredential';
import { hostReadRateLimit, hostRotateSlugRateLimit } from '../plugins/rateLimits';
import { dashboard } from '../rolls/dashboard';
import { reissueHostToken, type HostRollView } from '../rolls/rolls';
import { fail, invalidBody } from './errors';

/**
 * The host's session on one browser, and the host link behind it.
 *
 * A host link carries the token in its fragment. The dashboard sends it once,
 * as a bearer, to `POST /api/host/session`; the answer sets the `kino_host`
 * cookie and the page keeps no copy. Every later request rides the cookie
 * (see `auth/hostCredential.ts` for its flags and the header it needs).
 */

/** What the dashboard is told about the session it is running on. */
interface SessionView extends HostRollView {
  session: {
    /** This request was authenticated by the cookie, not by a bearer header. */
    cookie: boolean;
    /** The cookie outlives the browser session (thirty days). */
    keepSignedIn: boolean;
  };
}

const sessionBody = z.object({ keepSignedIn: z.boolean().optional() }).strict();

function sessionOf(request: FastifyRequest, keepSignedIn?: boolean): SessionView['session'] {
  const cookie = hostCookieOf(request);
  return {
    cookie: presentedHostToken(request)?.via === 'cookie',
    keepSignedIn: keepSignedIn ?? cookie?.keepSignedIn ?? false,
  };
}

export const hostSessionRoutes: FastifyPluginAsync = async (app) => {
  app.get(
    '/api/host/session',
    { preHandler: app.requireHostToken, config: hostReadRateLimit },
    async (request): Promise<SessionView> => ({
      ...(await dashboard(app, rollOf(request))),
      session: sessionOf(request),
    }),
  );

  /**
   * Sign in, or change how long the session lasts.
   *
   * Authenticated like every host route: by the bearer a fresh host link
   * supplies, or by the cookie already held. Either way the answer sets the
   * cookie again with the lifetime asked for. `keepSignedIn` defaults to true:
   * the dashboard is opened on the host's own phone far more often than on a
   * borrowed machine, and a host who loses the session mid-party has to find
   * the link again.
   */
  app.post(
    '/api/host/session',
    { preHandler: app.requireHostToken, config: hostReadRateLimit },
    async (request, reply): Promise<SessionView | typeof reply> => {
      const parsed = sessionBody.safeParse(request.body ?? {});
      if (!parsed.success) return invalidBody(reply, parsed.error);

      const presented = presentedHostToken(request);
      // `requireHostToken` has already accepted it; this is for the type.
      if (presented === null) return fail(reply, 401, 'HOST_TOKEN_REQUIRED', 'no host token');

      const keepSignedIn = parsed.data.keepSignedIn ?? true;
      setHostCookie(reply, presented.token, keepSignedIn);
      return {
        ...(await dashboard(app, rollOf(request))),
        session: { cookie: true, keepSignedIn },
      };
    },
  );

  /**
   * Sign out on this browser. No authentication: clearing a cookie the caller
   * does not hold changes nothing, and a host whose link was replaced must
   * still be able to drop the dead session.
   */
  app.delete('/api/host/session', { config: hostReadRateLimit }, async (_request, reply) => {
    clearHostCookie(reply);
    return reply.code(204).send();
  });

  /**
   * Replaces the host link. The old link stops working when this answers: the
   * stored hash is swapped, host event streams opened under the old token are
   * ended, and the new token is in this response and nowhere else.
   *
   * The caller's own session moves to the new token when it is a cookie
   * session, so the host who pressed the button stays signed in.
   *
   * Five a minute (`hostRotateSlug`'s budget): each call cuts every other
   * holder of the link off, which a person does once.
   */
  app.post(
    '/api/host/rolls/:rollId/host-link',
    { preHandler: app.requireHost('rollId'), config: hostRotateSlugRateLimit },
    async (request, reply) => {
      const roll = rollOf(request);
      const cookie = hostCookieOf(request);
      const presented = presentedHostToken(request);
      // `requireHost` has already accepted it; this is for the type.
      if (presented === null) return fail(reply, 401, 'HOST_TOKEN_REQUIRED', 'no host token');
      const viaCookie = presented.via === 'cookie';

      const issued = await reissueHostToken(app, roll.id, presented.token);
      if (issued === null) return fail(reply, 404, 'ROLL_NOT_FOUND', 'no such roll');
      // Another replace from the same link won the race: the token this call
      // presented is already dead, and this call issues nothing.
      if (issued === 'stale') {
        return fail(
          reply,
          409,
          'HOST_LINK_CHANGED',
          'the host link was replaced by another request; open the new link',
        );
      }

      app.sseStreams.closeHostStreams(roll.id);
      if (viaCookie) setHostCookie(reply, issued.hostToken, cookie?.keepSignedIn ?? true);
      // Never cached: the body is a credential.
      reply.header('cache-control', 'no-store');
      return issued;
    },
  );
};
