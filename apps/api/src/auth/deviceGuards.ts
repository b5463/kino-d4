/** The two device preHandlers: the token, and membership of a roll. */
import { and, eq } from 'drizzle-orm';
import type { FastifyInstance, preHandlerHookHandler } from 'fastify';
import { rollDevices, rolls } from '../db/schema';
import { deviceRowFor } from '../plugins/deviceRow';
import { publicRollColumns } from './context';
import { bearerToken, hashToken, timingSafeHexEqual, tokenScope } from './tokens';
import { fail, paramOf, scoped } from './shared';

export function requireDeviceGuard(): preHandlerHookHandler {
  return scoped('device', async (request, reply) => {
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
    // the upload routes is not repeated here.
    const row = await deviceRowFor(request, presented);

    // The hash check is always true for a row selected by this hash. A revoked
    // row gets the same 401 as an unknown token: the camera's "register again"
    // path is what follows either.
    if (
      row === null ||
      !timingSafeHexEqual(row.tokenHash, presented) ||
      row.tokenRevokedAt !== null
    ) {
      return fail(reply, 401, 'INVALID_DEVICE_TOKEN', 'unknown or revoked device token');
    }

    request.device = {
      id: row.id,
      serial: row.serial,
      product: row.product,
      hardwareRevision: row.hardwareRevision,
    };
    return undefined;
  });
}

/** Requires the authenticated device to have created or joined the roll. */
export function requireDeviceRollGuard(app: FastifyInstance) {
  return (rollIdParam: string): preHandlerHookHandler =>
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
        .select({
          ...publicRollColumns,
          joinedBy: rollDevices.deviceId,
          removedAt: rollDevices.removedAt,
        })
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

      const { joinedBy, removedAt, ...roll } = row;

      // "Operate on assigned/open Rolls" (03 §17): the device either created
      // the roll or has a `roll_devices` join row. Nothing else counts. A
      // camera the host removed from this roll gets the same answer: 403
      // DEVICE_NOT_IN_ROLL is what the camera's upload queue halts on
      // (`rq_classify_response`, firmware/p4/main/roll_queue.c) instead of
      // retrying, and the roll's creator is not exempt.
      if ((roll.createdByDeviceId !== device.id && joinedBy === null) || removedAt !== null) {
        return fail(reply, 403, 'DEVICE_NOT_IN_ROLL', 'this device is not part of that roll');
      }

      request.roll = roll;
      return undefined;
    });
}
