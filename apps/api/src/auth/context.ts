import type { FastifyRequest, preHandlerHookHandler } from 'fastify';
import { rolls } from '../db/schema';

/**
 * The camera behind a device-scoped request.
 *
 * `product` and `hardwareRevision` are here because `requireDevice` has the row
 * in its hand and capture-create needs them: they go into the capture's
 * provenance (audit #59), as they are *now*, and reading them again by primary
 * key was a second lookup of a row this preHandler had already read.
 */
export interface DeviceIdentity {
  id: string;
  serial: string;
  product: string | null;
  hardwareRevision: string | null;
}

/**
 * A roll as it may appear in request context: every column **except** the two
 * credential hashes.
 *
 * `request.roll` is read by route handlers, and the obvious thing for a handler
 * to do is `return rollOf(request)`. If that object carried `hostTokenHash` or
 * `pinHash`, one such line in any future task would serve a credential hash to
 * a guest. Rather than rely on every handler remembering to strip them, the
 * hashes never enter the request in the first place — they are read into a
 * local, compared, and dropped inside the preHandler that needs them.
 *
 * This applies to host and device context too, not just guest: neither has any
 * use for a hash once authentication has already happened.
 */
export type PublicRollRow = Omit<typeof rolls.$inferSelect, 'hostTokenHash' | 'pinHash'>;

/**
 * A capture as the host moderation routes see it: its identity and its two
 * moderation flags, and nothing else.
 *
 * Deliberately not the whole row. `requireHostCapture` has to read the capture
 * anyway to find out which roll it belongs to, so handing the route the columns
 * it moderates saves a second query — but widening this to the full capture would
 * make the preHandler a general-purpose loader and put the mode, timing and
 * status of every capture on a request that has no use for them.
 */
export interface HostCapture {
  id: string;
  rollId: string;
  visible: boolean;
  deletedAt: Date | null;
}

/**
 * The column list backing `PublicRollRow`.
 *
 * Adding a column to `rolls` without adding it here is a **compile error** at
 * every `request.roll = ...` assignment (the selected row stops satisfying
 * `PublicRollRow`), so the projection cannot silently drift out of date.
 *
 * Exported so route modules can `.returning(publicRollColumns)` from an UPDATE
 * instead of writing a second projection: two copies would mean two places for
 * a credential hash to creep back in, and only one of them has that compile
 * error watching it.
 */
export const publicRollColumns = {
  id: rolls.id,
  slug: rolls.slug,
  title: rolls.title,
  status: rolls.status,
  privacy: rolls.privacy,
  downloadsEnabled: rolls.downloadsEnabled,
  reactionsEnabled: rolls.reactionsEnabled,
  // Not a credential, and needed wherever a guest's access is decided: the
  // stamp `stampRollAccess` writes is derived from it.
  accessEpoch: rolls.accessEpoch,
  createdByDeviceId: rolls.createdByDeviceId,
  createdAt: rolls.createdAt,
  closedAt: rolls.closedAt,
};

declare module 'fastify' {
  interface FastifyInstance {
    /** Requires a device token. Only valid on routes under `/api/device/`. */
    requireDevice: preHandlerHookHandler;
    /** Requires the authenticated device to have created or joined the roll. */
    requireDeviceRoll(rollIdParam: string): preHandlerHookHandler;
    /** Requires the host token of the roll named by `rollIdParam`. */
    requireHost(rollIdParam: string): preHandlerHookHandler;
    /** Resolves the owning roll from a host token when no roll id is known yet. */
    requireHostToken: preHandlerHookHandler;
    /**
     * Requires the host token of the roll that **owns the capture** named by
     * `captureIdParam`. Sets `request.capture` as well as `request.roll`.
     */
    requireHostCapture(captureIdParam: string): preHandlerHookHandler;
    /**
     * Resolves `:slug` to a roll, enforcing the PIN gate when there is one.
     * Honours the slug-miss lock but does not count misses.
     */
    guestRollAccess: preHandlerHookHandler;
    /** `guestRollAccess` that also counts a miss. Only `GET /api/rolls/:slug`. */
    guestRollPage: preHandlerHookHandler;
  }

  interface FastifyRequest {
    device: DeviceIdentity | null;
    roll: PublicRollRow | null;
    capture: HostCapture | null;
  }
}

/** Narrows `request.device` after `requireDevice`, failing loudly if it is absent. */
export function deviceOf(request: FastifyRequest): DeviceIdentity {
  if (request.device === null) throw new Error('route is missing the requireDevice preHandler');
  return request.device;
}

/** Narrows `request.roll` after any preHandler that resolves one. */
export function rollOf(request: FastifyRequest): PublicRollRow {
  if (request.roll === null) throw new Error('route is missing a roll-resolving preHandler');
  return request.roll;
}

/** Narrows `request.capture` after `requireHostCapture`. */
export function captureOf(request: FastifyRequest): HostCapture {
  if (request.capture === null) {
    throw new Error('route is missing the requireHostCapture preHandler');
  }
  return request.capture;
}
