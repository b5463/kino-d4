/** The three host preHandlers. Each resolves the roll a host token opens. */
import { eq } from 'drizzle-orm';
import type { FastifyInstance, preHandlerHookHandler } from 'fastify';
import { captures, rolls } from '../db/schema';
import { publicRollColumns } from './context';
import { hostBearer, hostTokenOpens } from './hostCredential';
import { hashToken, timingSafeHexEqual } from './tokens';
import { fail, paramOf, scoped } from './shared';

/** Requires the host token of the roll named by a path parameter. */
export function requireHostGuard(app: FastifyInstance) {
  return (rollIdParam: string): preHandlerHookHandler =>
    scoped('host', async (request, reply) => {
      const token = hostBearer(request, reply);
      // The reply is already sent; returning it is how a Fastify preHandler
      // says "stop here" without a second send.
      if (token === null) return reply;

      const rollId = paramOf(request, rollIdParam);
      if (rollId === null) {
        return fail(reply, 400, 'ROLL_ID_REQUIRED', `missing :${rollIdParam} path parameter`);
      }

      const [row] = await app.db
        .select({ ...publicRollColumns, hostTokenHash: rolls.hostTokenHash })
        .from(rolls)
        .where(eq(rolls.id, rollId))
        .limit(1);
      // Distinguishing "no such roll" from "not your roll" is safe here: a
      // roll id is 128 random bits, so there is no id space to enumerate.
      if (row === undefined) {
        return fail(reply, 404, 'ROLL_NOT_FOUND', 'no such roll');
      }

      // Destructured out here and never re-attached: the hash is needed for
      // this comparison and for nothing downstream.
      const { hostTokenHash, ...roll } = row;
      if (!hostTokenOpens(token, hostTokenHash)) {
        return fail(reply, 403, 'INVALID_HOST_TOKEN', 'that host token does not open this roll');
      }

      request.roll = roll;
      return undefined;
    });
}

/** Resolves the roll from the host token alone, when no roll id is known yet. */
export function requireHostTokenGuard(app: FastifyInstance): preHandlerHookHandler {
  return scoped('host', async (request, reply) => {
    const token = hostBearer(request, reply);
    if (token === null) return reply;
    const presented = hashToken(token);

    const [row] = await app.db
      .select({ ...publicRollColumns, hostTokenHash: rolls.hostTokenHash })
      .from(rolls)
      .where(eq(rolls.hostTokenHash, presented))
      .limit(1);
    // Always true for a row selected by this hash; a cheap second check.
    if (row === undefined || !timingSafeHexEqual(row.hostTokenHash, presented)) {
      return fail(reply, 401, 'INVALID_HOST_TOKEN', 'unknown or revoked host token');
    }

    const { hostTokenHash: _credential, ...roll } = row;
    request.roll = roll;
    return undefined;
  });
}

/**
 * Host auth for the moderation routes of 03 §11, which are addressed by
 * **captureId** rather than by rollId.
 *
 * A host token for roll A must not moderate a capture in roll B, so the roll is
 * derived from the capture and the comparison is made against that roll's
 * hash, the same way `deliverAsset` derives the roll from the asset.
 *
 * An unknown capture is 404 before the token is compared. That is safe: a
 * capture id is 128 random bits, so there is no id space to enumerate. A
 * capture under a roll this token does not open is 403, which tells the caller
 * nothing it did not already know — it named the capture.
 */
export function requireHostCaptureGuard(app: FastifyInstance) {
  return (captureIdParam: string): preHandlerHookHandler =>
    scoped('host', async (request, reply) => {
      const token = hostBearer(request, reply);
      if (token === null) return reply;

      const captureId = paramOf(request, captureIdParam);
      if (captureId === null) {
        return fail(reply, 400, 'CAPTURE_ID_REQUIRED', `missing :${captureIdParam} path parameter`);
      }

      // One query for both rows. The capture's roll is the only roll that can
      // authorize this request, so the join is what makes "whose hash do I
      // compare against" unambiguous.
      const [row] = await app.db
        .select({
          // The roll spread goes FIRST and every capture column is prefixed:
          // a `rolls.visible` added to `publicRollColumns` later would
          // otherwise override the capture's own flag.
          ...publicRollColumns,
          hostTokenHash: rolls.hostTokenHash,
          captureId: captures.id,
          captureVisible: captures.visible,
          captureDeletedAt: captures.deletedAt,
        })
        .from(captures)
        .innerJoin(rolls, eq(rolls.id, captures.rollId))
        .where(eq(captures.id, captureId))
        .limit(1);
      if (row === undefined) {
        return fail(reply, 404, 'CAPTURE_NOT_FOUND', 'no such capture');
      }

      const {
        captureId: id,
        captureVisible: visible,
        captureDeletedAt: deletedAt,
        hostTokenHash,
        ...roll
      } = row;
      if (!hostTokenOpens(token, hostTokenHash)) {
        return fail(reply, 403, 'INVALID_HOST_TOKEN', 'that host token does not open this roll');
      }

      request.roll = roll;
      request.capture = { id, rollId: roll.id, visible, deletedAt };
      return undefined;
    });
}
