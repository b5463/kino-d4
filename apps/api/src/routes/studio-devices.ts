import type { FastifyPluginAsync } from 'fastify';
import { z } from 'zod';
import { and, eq, isNull } from 'drizzle-orm';
import { provisioned } from '../auth/provisioning';
import { devices } from '../db/schema';
import { registerDevice } from '../devices/register';
import { fail, invalidBody } from './errors';
import { registrationRateLimit } from '../plugins/rateLimits';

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
  /**
   * The owner's revoke: whoever holds the provisioning token stops a camera by
   * its serial. The camera's token answers 401 from the next request; register
   * the serial again to bring it back. Idempotent: a second call revokes
   * nothing and still answers 200.
   */
  app.post('/api/studio/devices/revoke', { config: registrationRateLimit }, async (request, reply) => {
    if (!provisioned(app, request, reply)) return reply;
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
    if (!provisioned(app, request, reply)) return reply;

    const parsed = registerBody.safeParse(request.body);
    // Names the offending fields, never their values.
    if (!parsed.success) return invalidBody(reply, parsed.error);

    // Shared with the pairing claim (`devices/register.ts`), so a camera paired
    // by code gets exactly the registration this route performs.
    const registered = await registerDevice(
      app.db,
      app.config.DEVICE_REGISTRATION_MODE,
      parsed.data,
    );
    if (registered === 'already-registered') {
      return fail(
        reply,
        409,
        'DEVICE_ALREADY_REGISTERED',
        'this device is already registered; use the recovery procedure',
      );
    }
    if (registered === 'not-stored') {
      return fail(reply, 500, 'REGISTRATION_FAILED', 'device was not stored');
    }

    // 200, not 201: the same call both creates and rotates, and a rotation
    // creates nothing. The token is in this response and nowhere else — the row
    // holds only its sha256 hash, so it can never be read back out.
    return reply.code(200).send({ deviceId: registered.deviceId, deviceToken: registered.token });
  });
};
