import type { FastifyPluginAsync } from 'fastify';
import { z } from 'zod';
import { rollOf } from '../auth/plugins';
import { hostRotateSlugRateLimit } from '../plugins/rateLimits';
import { dashboard } from '../rolls/dashboard';
import { setRollCameraRemoved } from '../rolls/rolls';
import { fail } from './errors';

/**
 * Remove a camera from the host's roll, and allow it again.
 *
 * Removal marks the camera on THIS roll (`roll_devices.removed_at`). Its
 * requests for this roll answer `403 DEVICE_NOT_IN_ROLL`, which is the answer
 * the camera's upload queue halts on (its screen says Paused) instead of
 * retrying. The join code does not bring it back. Photos it already uploaded
 * stay in the roll.
 *
 * The camera's device token is not touched here, ever: it is one credential
 * for every roll the camera is on, and a host of one roll has no say over the
 * others. Stopping a camera everywhere is the operator's
 * `POST /api/studio/devices/revoke`.
 */
const deviceIdParam = z.string().regex(/^dev_[A-Za-z0-9_-]{1,64}$/);

export const hostCameraRoutes: FastifyPluginAsync = async (app) => {
  for (const [action, removed] of [
    ['remove', true],
    ['allow', false],
  ] as const) {
    app.post(
      `/api/host/rolls/:rollId/cameras/:deviceId/${action}`,
      { preHandler: app.requireHost('rollId'), config: hostRotateSlugRateLimit },
      async (request, reply) => {
        const roll = rollOf(request);
        const parsed = deviceIdParam.safeParse((request.params as { deviceId?: unknown }).deviceId);
        // A malformed id and an id that is not on this roll get one answer.
        const outcome = parsed.success
          ? await setRollCameraRemoved(app.db, roll.id, parsed.data, removed)
          : 'not-on-roll';
        if (outcome === 'not-on-roll') {
          return fail(reply, 404, 'CAMERA_NOT_ON_ROLL', 'no such camera on this roll');
        }
        // The dashboard payload, so the page redraws the camera list from one answer.
        return dashboard(app, roll);
      },
    );
  }
};
