import type { FastifyPluginAsync } from 'fastify';
import { z } from 'zod';
import { rollOf } from '../auth/plugins';
import { hostRotateSlugRateLimit } from '../plugins/rateLimits';
import { dashboard } from '../rolls/dashboard';
import { revokeRollCamera } from '../rolls/rolls';
import { fail } from './errors';

/**
 * Remove a camera from the host dashboard.
 *
 * This revokes the camera's device token: the camera's next request answers
 * 401 and its ROLL screen shows the paused state it already has for a refused
 * credential. It uploads again only after it is registered again in Studio.
 * Photos it already uploaded stay in the roll.
 *
 * The host of any roll the camera is on may do this. A device token is per
 * camera, so the camera stops on its other rolls too. That is the intended
 * strength: this is the answer to a lost camera or a token that left over USB.
 */
const deviceIdParam = z.string().regex(/^dev_[A-Za-z0-9_-]{1,64}$/);

export const hostCameraRoutes: FastifyPluginAsync = async (app) => {
  app.post(
    '/api/host/rolls/:rollId/cameras/:deviceId/revoke',
    { preHandler: app.requireHost('rollId'), config: hostRotateSlugRateLimit },
    async (request, reply) => {
      const roll = rollOf(request);
      const parsed = deviceIdParam.safeParse((request.params as { deviceId?: unknown }).deviceId);
      // A malformed id and an id that is not on this roll get one answer.
      const outcome = parsed.success
        ? await revokeRollCamera(app.db, roll.id, parsed.data)
        : 'not-on-roll';
      if (outcome === 'not-on-roll') {
        return fail(reply, 404, 'CAMERA_NOT_ON_ROLL', 'no such camera on this roll');
      }
      // The dashboard payload, so the page redraws the camera list from one answer.
      return dashboard(app, roll);
    },
  );
};
