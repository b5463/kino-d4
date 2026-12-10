import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import { and, asc, eq } from 'drizzle-orm';
import { deviceOf, publicRollColumns, type PublicRollRow } from '../auth/plugins';
import { publishRollEvent, type RollEvent } from '../events/publish';
import { assets, captures, rollDevices, rolls, uploadSessions } from '../db/schema';
import { fail } from '../routes/errors';

type CaptureRow = typeof captures.$inferSelect;

interface CaptureContext {
  capture: CaptureRow;
  roll: PublicRollRow;
}

interface UploadContext extends CaptureContext {
  session: typeof uploadSessions.$inferSelect;
  asset: typeof assets.$inferSelect;
}

export function pathParam(request: FastifyRequest, name: string): string | null {
  const params: unknown = request.params;
  if (typeof params !== 'object' || params === null) return null;
  const value = (params as Record<string, unknown>)[name];
  return typeof value === 'string' && value.length > 0 ? value : null;
}

/**
 * "Created or joined", the same `OR` `requireDeviceRoll` enforces (03 §17,
 * 07 §25) — repeated here rather than reused because these routes are addressed
 * by *capture* and *upload* id, so the roll is something they discover rather
 * than something the path names.
 */
function deviceMayOperate(
  roll: PublicRollRow,
  joinedBy: string | null,
  removedAt: Date | null,
  deviceId: string,
): boolean {
  // Removed by the host from this roll: refused, creator or not.
  if (removedAt !== null) return false;
  return roll.createdByDeviceId === deviceId || joinedBy !== null;
}

const notCaptureOwner = (reply: FastifyReply): FastifyReply =>
  fail(reply, 403, 'DEVICE_NOT_CAPTURE_OWNER', 'this capture belongs to another camera');

/**
 * Resolves `:captureId` for the authenticated device, or answers the request
 * and returns null. Handlers read as `const ctx = await requireCapture(...); if
 * (ctx === null) return reply;`.
 */
export async function requireCapture(
  app: FastifyInstance,
  request: FastifyRequest,
  reply: FastifyReply,
  access: 'member' | 'owner' = 'owner',
): Promise<CaptureContext | null> {
  const captureId = pathParam(request, 'captureId');
  if (captureId === null) {
    void fail(reply, 400, 'CAPTURE_ID_REQUIRED', 'missing :captureId path parameter');
    return null;
  }

  const deviceId = deviceOf(request).id;
  const [row] = await app.db
    .select({
      capture: captures,
      roll: publicRollColumns,
      joinedBy: rollDevices.deviceId,
      removedAt: rollDevices.removedAt,
    })
    .from(captures)
    .innerJoin(rolls, eq(rolls.id, captures.rollId))
    .leftJoin(
      rollDevices,
      and(eq(rollDevices.rollId, captures.rollId), eq(rollDevices.deviceId, deviceId)),
    )
    .where(eq(captures.id, captureId))
    .limit(1);

  if (row === undefined) {
    void fail(reply, 404, 'CAPTURE_NOT_FOUND', 'no such capture');
    return null;
  }
  if (!deviceMayOperate(row.roll, row.joinedBy, row.removedAt, deviceId)) {
    void fail(reply, 403, 'DEVICE_NOT_IN_ROLL', 'this device is not part of that roll');
    return null;
  }
  // Roll membership needs only the guest slug. Writing to a capture takes the
  // camera that made it, or any camera on the roll could replace another
  // camera's still or thumbnail.
  if (access === 'owner' && row.capture.deviceId !== deviceId) {
    void notCaptureOwner(reply);
    return null;
  }
  return { capture: row.capture, roll: row.roll };
}

/** The same, one link further down: `:uploadId` → session → asset → capture → roll. */
export async function requireUpload(
  app: FastifyInstance,
  request: FastifyRequest,
  reply: FastifyReply,
): Promise<UploadContext | null> {
  const uploadId = pathParam(request, 'uploadId');
  if (uploadId === null) {
    void fail(reply, 400, 'UPLOAD_ID_REQUIRED', 'missing :uploadId path parameter');
    return null;
  }

  const deviceId = deviceOf(request).id;
  const [row] = await app.db
    .select({
      session: uploadSessions,
      asset: assets,
      capture: captures,
      roll: publicRollColumns,
      joinedBy: rollDevices.deviceId,
      removedAt: rollDevices.removedAt,
    })
    .from(uploadSessions)
    .innerJoin(assets, eq(assets.id, uploadSessions.assetId))
    .innerJoin(captures, eq(captures.id, assets.captureId))
    .innerJoin(rolls, eq(rolls.id, captures.rollId))
    .leftJoin(
      rollDevices,
      and(eq(rollDevices.rollId, captures.rollId), eq(rollDevices.deviceId, deviceId)),
    )
    .where(eq(uploadSessions.id, uploadId))
    .limit(1);

  if (row === undefined) {
    void fail(reply, 404, 'UPLOAD_NOT_FOUND', 'no such upload session');
    return null;
  }
  if (!deviceMayOperate(row.roll, row.joinedBy, row.removedAt, deviceId)) {
    void fail(reply, 403, 'DEVICE_NOT_IN_ROLL', 'this device is not part of that roll');
    return null;
  }
  if (row.capture.deviceId !== deviceId) {
    void notCaptureOwner(reply);
    return null;
  }
  return { session: row.session, asset: row.asset, capture: row.capture, roll: row.roll };
}

/**
 * Publishes a roll event without letting the event bus decide whether the
 * request succeeded.
 *
 * The row is already committed by the time this runs, so a failed publish costs
 * a guest one push — and the 05 §10 flow has the PWA re-fetching the capture
 * anyway, so a missed notification is a delay, not data loss. Failing the whole
 * upload because Redis blinked would be the worse trade by a wide margin.
 */
export async function announce(app: FastifyInstance, rollId: string, event: RollEvent): Promise<void> {
  try {
    await publishRollEvent(app.redis, rollId, event);
  } catch (err) {
    app.log.warn({ err, rollId, event: event.type }, 'roll event was not published');
  }
}

/** A capture's asset rows, for the state machine and for the status route. */
export async function assetStates(
  app: FastifyInstance,
  captureId: string,
): Promise<{ role: string; frameIndex: number | null; status: string }[]> {
  return app.db
    .select({ role: assets.role, frameIndex: assets.frameIndex, status: assets.status })
    .from(assets)
    .where(eq(assets.captureId, captureId))
    .orderBy(asc(assets.role), asc(assets.frameIndex));
}
