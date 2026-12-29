import { and, eq, isNotNull, isNull, ne } from 'drizzle-orm';
import { newToken } from '../auth/tokens';
import type { ApiConfig } from '../config';
import { auditEvents, devicePairings, devices, rollDevices, rolls } from '../db/schema';
import { newId } from '../ids';
import type { KinoDatabase, KinoTransaction } from '../plugins/db';
import { auditRows } from '../rolls/rolls';

/**
 * Device registration, shared by the two routes that perform it:
 * `POST /api/studio/devices/register` (the provisioning station registers a
 * serial directly) and `POST /api/device/pairing/claim` (the camera collects a
 * registration somebody approved by code). One function, so the two cannot
 * drift: the same modes, the same row, the same audit trail.
 */
export interface DeviceRegistration {
  serial: string;
  product: string;
  hardwareRevision: string;
  name?: string | undefined;
}

export type RegistrationResult =
  /** `token` is the plaintext. It goes into one response and nowhere else. */
  | { deviceId: string; token: string }
  /** `first-write-wins` only: the serial holds a live token. */
  | 'already-registered'
  /** The upsert returned no row. */
  | 'not-stored';

/**
 * Mints a `kdt_` token and stores its hash for the serial, under `mode`.
 *
 * `db` may be a transaction: the claim route passes its own so the pairing is
 * marked claimed and the device is registered together or not at all.
 *
 * Every registration that stores a token ends the serial's claimed pairings,
 * except `keepPairingId`, the one being claimed now. A claimed pairing may mint
 * again inside its window; without this, an older pairing's poll token could
 * replace a token minted after it, by Studio or by a later pairing.
 */
export async function registerDevice(
  db: KinoDatabase | KinoTransaction,
  mode: ApiConfig['DEVICE_REGISTRATION_MODE'],
  fields: DeviceRegistration,
  keepPairingId?: string,
): Promise<RegistrationResult> {
  const { serial, product, hardwareRevision, name } = fields;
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

  // One transaction (a savepoint inside the claim's), pairings first. The
  // delete takes the pairing row locks before the token is written, the order
  // the claim route takes them in. A repeat claim running now either finishes
  // before this and is overwritten, or waits and finds its row gone. It cannot
  // land between the token write and the delete.
  try {
    return await db.transaction(async (tx) => {
      await tx
        .delete(devicePairings)
        .where(
          and(
            eq(devicePairings.serial, serial),
            isNotNull(devicePairings.claimedAt),
            ...(keepPairingId === undefined ? [] : [ne(devicePairings.id, keepPairingId)]),
          ),
        );

      if (mode === 'first-write-wins') {
        const deviceId = await registerFirstWriteWins(tx, fresh, replacement);
        // Thrown, so the delete is undone: a refused registration changes nothing.
        if (deviceId === undefined) throw new RegistrationRefused();
        return { deviceId, token };
      }

      const [row] = await tx
        .insert(devices)
        .values(fresh)
        .onConflictDoUpdate({ target: devices.serial, set: replacement })
        .returning({ id: devices.id });
      if (row === undefined) return 'not-stored' as const;
      return { deviceId: row.id, token };
    });
  } catch (err) {
    if (err instanceof RegistrationRefused) return 'already-registered';
    throw err;
  }
}

/** Rolls the registration transaction back; never leaves `registerDevice`. */
class RegistrationRefused extends Error {}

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
  db: KinoDatabase | KinoTransaction,
  fresh: typeof devices.$inferInsert,
  replacement: Partial<typeof devices.$inferInsert>,
): Promise<string | undefined> {
  // Inside a caller's transaction this is a savepoint, not a second transaction.
  return db.transaction(async (tx) => {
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
