import type { FastifyInstance, FastifyPluginAsync } from 'fastify';
import { z } from 'zod';
import { and, eq, isNotNull, isNull } from 'drizzle-orm';
import type { FastifyReply, FastifyRequest } from 'fastify';
import { bearerToken, newToken, timingSafeSecretEqual } from '../auth/tokens';
import { newId } from '../ids';
import { auditEvents, devices, rollDevices, rolls } from '../db/schema';
import { fail, invalidBody } from './errors';
import { registrationRateLimit } from '../plugins/rateLimits';
import { auditRows } from '../rolls/rolls';

/**
 * Studio/account API — device registration (05 §4).
 *
 * There are no accounts to bind a device to (05 §12), so there is no user
 * identity to check here. What there is instead is a **provisioning secret**:
 * this call mints a device token, which is a credential for the upload API, and
 * an endpoint that mints credentials for anyone who can reach it is a way to
 * fill the platform with cameras nobody built. `PROVISIONING_TOKEN` is what a
 * factory bench presents, and it is compared constant-time.
 *
 * ## The assumption, stated
 *
 * One shared secret proves the caller is *a* provisioning station, never which
 * one. So a leaked bench secret registers devices exactly as the bench does, and
 * rotating it means re-flashing every station. The follow-up is a per-serial
 * HMAC — the station signs the serial with its own key and the API verifies
 * against a station registry — which is deliberately not here: V1 has no table
 * to hold stations, and inventing one to hold a single row would be worse than
 * naming the limitation.
 *
 * Development/test use `rotate`, which keeps factory-reset work on a bench
 * convenient. Production fails closed to `first-write-wins`: an existing
 * printed serial returns 409 and its token hash is untouched, so this endpoint
 * cannot take over or brick a deployed device. Recovery is the explicit,
 * operator-controlled maintenance procedure in `infra/README.md`.
 *
 * The rate limit stays, and it is not redundant: it bounds a caller who *has*
 * the secret, which is the only caller that gets past the gate at all.
 */
const registerBody = z.object({
  serial: z.string().min(1).max(64),
  product: z.string().min(1).max(64),
  hardwareRevision: z.string().min(1).max(64),
  name: z.string().min(1).max(64).optional(),
});

const revokeBody = z.object({ serial: z.string().min(1).max(64) }).strict();

export const studioDeviceRoutes: FastifyPluginAsync = async (app) => {
  /** Answers the 401 itself and returns false when the provisioning token is absent or wrong. */
  const provisioned = (request: FastifyRequest, reply: FastifyReply): boolean => {
    const presented = bearerToken(request.headers.authorization);
    if (presented !== null && timingSafeSecretEqual(presented, app.config.PROVISIONING_TOKEN)) {
      return true;
    }
    fail(
      reply,
      401,
      'PROVISIONING_TOKEN_REQUIRED',
      'expected Authorization: Bearer <provisioning token>',
    );
    return false;
  };

  /**
   * The owner's revoke: whoever holds the provisioning token stops a camera by
   * its serial. The camera's token answers 401 from the next request; register
   * the serial again to bring it back. Idempotent: a second call revokes
   * nothing and still answers 200.
   */
  app.post('/api/studio/devices/revoke', { config: registrationRateLimit }, async (request, reply) => {
    if (!provisioned(request, reply)) return reply;
    const parsed = revokeBody.safeParse(request.body);
    if (!parsed.success) return invalidBody(reply, parsed.error);

    const [device] = await app.db
      .select({ id: devices.id })
      .from(devices)
      .where(eq(devices.serial, parsed.data.serial))
      .limit(1);
    if (device === undefined) {
      return fail(reply, 404, 'DEVICE_NOT_FOUND', 'no device with that serial');
    }
    const changed = await app.db
      .update(devices)
      .set({ tokenRevokedAt: new Date() })
      .where(and(eq(devices.id, device.id), isNull(devices.tokenRevokedAt)))
      .returning({ id: devices.id });
    return { deviceId: device.id, revoked: changed.length > 0 };
  });

  app.post('/api/studio/devices/register', { config: registrationRateLimit }, async (request, reply) => {
    // Before the body is even parsed: an unauthorized caller learns nothing
    // about which fields this endpoint wants.
    if (!provisioned(request, reply)) return reply;

    const parsed = registerBody.safeParse(request.body);
    // Names the offending fields, never their values.
    if (!parsed.success) return invalidBody(reply, parsed.error);

    const { serial, product, hardwareRevision, name } = parsed.data;
    const { token, hash } = newToken('kdt');

    const fresh = {
      id: newId('dev'),
      serial,
      product,
      hardwareRevision,
      name: name ?? null,
      tokenHash: hash,
    };
    // `name` is only overwritten when the caller sent one, so re-registering
    // to rotate a token does not silently erase a name set earlier.
    const replacement = {
      tokenHash: hash,
      tokenRevokedAt: null,
      product,
      hardwareRevision,
      ...(name === undefined ? {} : { name }),
    };

    let deviceId: string | undefined;
    if (app.config.DEVICE_REGISTRATION_MODE === 'first-write-wins') {
      deviceId = await registerFirstWriteWins(app, fresh, replacement);
      if (deviceId === undefined) {
        return fail(
          reply,
          409,
          'DEVICE_ALREADY_REGISTERED',
          'this device is already registered; use the recovery procedure',
        );
      }
    } else {
      const [row] = await app.db
        .insert(devices)
        .values(fresh)
        .onConflictDoUpdate({ target: devices.serial, set: replacement })
        .returning({ id: devices.id });
      if (row === undefined) {
        return fail(reply, 500, 'REGISTRATION_FAILED', 'device was not stored');
      }
      deviceId = row.id;
    }

    // 200, not 201: the same call both creates and rotates, and a rotation
    // creates nothing. The token is in this response and nowhere else — the row
    // holds only its sha256 hash, so it can never be read back out.
    return reply.code(200).send({ deviceId, deviceToken: token });
  });
};

/**
 * Registration under `first-write-wins`. Answers the device id, or undefined
 * when the serial holds a live token and the call must be refused.
 *
 * A revoked serial may be registered again: nothing can use its token, and it
 * is the only way a revoked camera comes back. But the row it comes back on is
 * the old device id, and that id is what roll access hangs on. Revoke followed
 * by register would otherwise hand whoever holds the provisioning token the
 * camera's rolls: every roll it joined and every roll it created. That is the
 * takeover this mode exists to refuse.
 *
 * So the replacement starts with no access, in one transaction with the token
 * swap: its `roll_devices` rows are deleted (a row a host marked removed is
 * kept, so the mark still holds) and the rolls it created are
 * detached (`rolls.created_by_device_id` is nullable; a detached roll reads as
 * web-created and its host link is unaffected). The camera joins rolls again
 * with their codes. Its earlier captures stay in their rolls; without
 * membership the device routes refuse it on them.
 */
async function registerFirstWriteWins(
  app: FastifyInstance,
  fresh: typeof devices.$inferInsert,
  replacement: Partial<typeof devices.$inferInsert>,
): Promise<string | undefined> {
  return app.db.transaction(async (tx) => {
    const [created] = await tx
      .insert(devices)
      .values(fresh)
      .onConflictDoNothing({ target: devices.serial })
      .returning({ id: devices.id });
    if (created !== undefined) return created.id;

    // The serial exists. Only a revoked row may be replaced; the row lock
    // keeps two registrations of it from both succeeding.
    const [replaced] = await tx
      .update(devices)
      .set(replacement)
      .where(and(eq(devices.serial, fresh.serial), isNotNull(devices.tokenRevokedAt)))
      .returning({ id: devices.id });
    if (replaced === undefined) return undefined;

    // A row a host marked removed stays: deleting it would erase the mark, and
    // the join code would then bring the camera back onto that roll.
    const left = await tx
      .delete(rollDevices)
      .where(and(eq(rollDevices.deviceId, replaced.id), isNull(rollDevices.removedAt)))
      .returning({ rollId: rollDevices.rollId });
    const detached = await tx
      .update(rolls)
      .set({ createdByDeviceId: null })
      .where(eq(rolls.createdByDeviceId, replaced.id))
      .returning({ rollId: rolls.id });

    // One row for the device, and one per roll it lost, so a host reading
    // their roll's trail sees why the camera is gone.
    const rollIds = [...new Set([...left, ...detached].map((row) => row.rollId))];
    await tx.insert(auditEvents).values([
      {
        id: newId('aud'),
        rollId: null,
        actor: 'studio',
        action: 'device.reregistered-after-revoke',
        target: replaced.id,
      },
      ...auditRows(
        rollIds.map((rollId) => ({
          rollId,
          actor: 'studio',
          action: 'roll.camera-access-reset' as const,
          target: replaced.id,
        })),
      ),
    ]);
    return replaced.id;
  });
}
