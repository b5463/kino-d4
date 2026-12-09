/**
 * Authentication for the three scopes (device, host, guest) as Fastify
 * preHandlers, and the boot check that keeps each scope in its URL space.
 *
 *   device — `Authorization: Bearer kdt_...`            -> `request.device`
 *   host   — `Authorization: Bearer hrt_...` or the
 *            `kino_host` cookie (./hostCredential)      -> `request.roll`
 *   guest  — anonymous, plus a signed PIN cookie for `privacy: 'pin'` rolls
 *
 * 07 §25 is the acceptance criterion: a device token must not host-moderate
 * and must not enumerate unrelated rolls. Two mechanisms enforce it:
 *
 * 1. At runtime, a token of the wrong scope is 403, never 401 — the credential
 *    is real, the permission is not.
 * 2. At boot, the `onRoute` hook below refuses to start if a device-scoped
 *    route is mounted outside `/api/device/` (or a host one outside
 *    `/api/host/`).
 *
 * The guards live in ./deviceGuards, ./hostGuards and ./guestGuards; the PIN
 * exchange in ./pinRoute; request context, the PIN cookie and the access stamp
 * in ./context, ./pinCookie and ./accessStamp.
 */
import fp from 'fastify-plugin';
import { requireDeviceGuard, requireDeviceRollGuard } from './deviceGuards';
import { guestRollGate } from './guestGuards';
import { requireHostCaptureGuard, requireHostGuard, requireHostTokenGuard } from './hostGuards';
import { registerPinRoute } from './pinRoute';
import { SCOPE_PREFIX, scopeOfHandler } from './shared';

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
        const scope = scopeOfHandler(handler);
        if (scope === undefined || route.url.startsWith(SCOPE_PREFIX[scope])) continue;

        const methods = [route.method].flat().join('|');
        throw new Error(
          `Route ${methods} ${route.url} uses ${scope} authentication but is not mounted ` +
            `under ${SCOPE_PREFIX[scope]} — ${scope} routes must live there (07 §25).`,
        );
      }
    });

    app.decorate('requireDevice', requireDeviceGuard());
    app.decorate('requireDeviceRoll', requireDeviceRollGuard(app));
    app.decorate('requireHost', requireHostGuard(app));
    app.decorate('requireHostToken', requireHostTokenGuard(app));
    app.decorate('requireHostCapture', requireHostCaptureGuard(app));
    app.decorate('guestRollAccess', guestRollGate(app, false));
    app.decorate('guestRollPage', guestRollGate(app, true));

    registerPinRoute(app);
  },
  // `kino-redis`: the PIN route's counters need `app.redis` before this loads.
  { name: 'kino-auth', dependencies: ['kino-db', 'kino-redis'] },
);

// Barrel: callers import the request context and the access predicates from here.
export * from './context';
export * from './pinCookie';
export * from './accessStamp';
export { hostTokenPresented } from './hostCredential';
