import type { FastifyInstance, FastifyPluginAsync } from 'fastify';
import { and, eq } from 'drizzle-orm';
import { z } from 'zod';
import { publicRollColumns, rollOf, type PublicRollRow } from '../auth/plugins';
import { hashPin } from '../auth/pins';
import {
  HOST_ROLL_STATUSES,
  auditRows,
  canTransition,
  createRoll,
  guestUrlFor,
  hostRollView,
  readRollCameras,
  regenerateSlug,
  statusAuditAction,
  statusRollEvent,
  type AuditEntry,
  type HostRollStatus,
  type HostRollView,
} from '../rolls/rolls';
import { rollCaptureCounts } from '../uploads/uploads';
import { countRollViewers } from '../events/viewers';
import { auditEvents, devices, rolls } from '../db/schema';
import { convergeWarning, fail, invalidBody } from './errors';
import {
  hostClearRateLimit,
  hostCreateRateLimit,
  hostPatchRateLimit,
  hostReadRateLimit,
  hostRotateSlugRateLimit,
} from '../plugins/rateLimits';
import { trashRollCaptures } from '../captures/moderation';
import { publishRollEvent } from '../events/publish';

/**
 * The host dashboard's API (03 §10).
 *
 * Every route but creation is authenticated by `requireHost`, whose token is
 * per-roll: there are no accounts in V1 (05 §12), so a host token opens exactly
 * one roll and there is nothing to enumerate. `authPlugin`'s boot check refuses
 * to start if any of these drifts out of `/api/host/`.
 */

/** Same shape and same `.strict()` reasoning as the device create body. */
const createBody = z
  .object({
    title: z.string().trim().min(1).max(120),
    pin: z.string().min(4).max(64).optional(),
    downloadsEnabled: z.boolean().optional(),
    reactionsEnabled: z.boolean().optional(),
  })
  .strict();

/**
 * `pin` is three-valued and the difference matters:
 *
 *   absent  — leave the PIN alone
 *   string  — set or replace it
 *   null    — remove it, returning the roll to `unlisted`
 *
 * `.nullable().optional()` is what encodes that in zod; collapsing the last two
 * would make "clear the PIN" unexpressible.
 *
 * Four characters minimum. The spec asks only for a "short PIN" (03 §9), but
 * this is the one place in the system where a PIN is ever chosen, so it is the
 * only place a floor can be set — and a one-character PIN is 31 guesses, which
 * no amount of scrypt makes acceptable. Rate limiting (Task 36) is the other
 * half of that defence; neither substitutes for the other.
 */
const patchBody = z
  .object({
    title: z.string().trim().min(1).max(120).optional(),
    pin: z.string().min(4).max(64).nullable().optional(),
    downloadsEnabled: z.boolean().optional(),
    status: z.enum(HOST_ROLL_STATUSES).optional(),
  })
  .strict();

export const hostRollRoutes: FastifyPluginAsync = async (app) => {
  app.get(
    '/api/host/session',
    { preHandler: app.requireHostToken, config: hostReadRateLimit },
    async (request) => dashboard(app, rollOf(request)),
  );

  /**
   * Roll creation from the host web (03 §8). Unauthenticated by design: V1 has
   * no accounts, so there is no identity to check — the call *mints* the
   * credential, exactly as device registration does.
   *
   * That means anyone who can reach this endpoint can create rolls, which is a
   * spam/storage-exhaustion surface and not a data-exposure one: a roll created
   * this way is reachable only through the host token in the response, which
   * the caller already holds. Bounded at 6 creations per minute per address
   * (`RATE_LIMITS.hostCreate`): a call with a `pin` runs scrypt.
   */
  app.post('/api/host/rolls', { config: hostCreateRateLimit }, async (request, reply) => {
    const parsed = createBody.safeParse(request.body);
    if (!parsed.success) return invalidBody(reply, parsed.error);

    // No device behind a web-created roll, so `createdByDeviceId` stays null.
    const created = await createRoll(app, parsed.data, null);
    return reply.code(201).send(created);
  });

  app.get(
    '/api/host/rolls/:rollId',
    { preHandler: app.requireHost('rollId'), config: hostReadRateLimit },
    async (request) => dashboard(app, rollOf(request)),
  );

  app.patch(
    '/api/host/rolls/:rollId',
    // Metered because of `pin`: setting one runs scrypt, and the verifier pool
    // it runs in is shared with the guest PIN route. See `RATE_LIMITS.hostPatch`.
    { preHandler: app.requireHost('rollId'), config: hostPatchRateLimit },
    async (request, reply) => {
      const parsed = patchBody.safeParse(request.body);
      if (!parsed.success) return invalidBody(reply, parsed.error);

      const { title, pin, downloadsEnabled, status } = parsed.data;
      const roll = rollOf(request);

      // `{}` is a client bug, not a no-op worth a 200: a PATCH that changes
      // nothing is almost always a field name that was spelled wrong — and
      // `.strict()` above turns the misspelling itself into a 400 too.
      if (Object.keys(parsed.data).length === 0) {
        return fail(
          reply,
          400,
          'NO_UPDATE_FIELDS',
          'send at least one of: title, pin, downloadsEnabled, status',
        );
      }

      const patch: Partial<typeof rolls.$inferInsert> = {};
      const audit: AuditEntry[] = [];
      /** The status the roll actually moved to, or null if it did not move. */
      let movedTo: HostRollStatus | null = null;
      const entry = (action: AuditEntry['action'], target?: string | null): void => {
        audit.push({ rollId: roll.id, actor: 'host', action, target: target ?? null });
      };

      if (title !== undefined && title !== roll.title) {
        patch.title = title;
        // The old title, not the new one — the new one is in the row.
        entry('roll.renamed', roll.title);
      }

      if (pin !== undefined) {
        // Always re-hashes, even for the same PIN. That is load-bearing, not
        // wasteful: the guest cookie is a fingerprint of the stored hash, so a
        // fresh salt invalidates every session issued under the old one — which
        // is precisely what a host rotating a leaked PIN is asking for.
        patch.pinHash = pin === null ? null : await hashPin(pin);
        patch.privacy = pin === null ? 'unlisted' : 'pin';
        // The PIN itself never reaches the audit target, or any other string.
        entry(pin === null ? 'roll.pin-cleared' : 'roll.pin-changed');
      }

      if (downloadsEnabled !== undefined && downloadsEnabled !== roll.downloadsEnabled) {
        patch.downloadsEnabled = downloadsEnabled;
        entry(downloadsEnabled ? 'roll.downloads-enabled' : 'roll.downloads-disabled');
      }

      if (status !== undefined) {
        if (!canTransition(roll.status, status)) {
          return fail(
            reply,
            400,
            'INVALID_STATE',
            `a ${roll.status} roll cannot become ${status}`,
          );
        }
        if (status !== roll.status) {
          patch.status = status;
          // Kept typed, so the event lookup below does not have to widen
          // `patch.status` back out of `string` and guess what it holds.
          movedTo = status;
          // `closedAt` is the timestamp of the *current* closure, so reopening
          // clears it rather than leaving a stale one behind. Archiving keeps
          // whatever closing set, because an archived roll is still closed.
          if (status === 'closed') patch.closedAt = new Date();
          if (status === 'live') patch.closedAt = null;
          entry(statusAuditAction(status));
        }
      }

      const updated = await applyPatch(app, roll, patch, audit);
      if (updated === 'stale') {
        // The roll moved between the preHandler's read and this write — another
        // tab, a retried request, or the same host on a phone. 409, not a
        // silent overwrite: the transition above was decided against a status
        // this roll no longer has, so applying it would apply a decision nobody
        // made. The dashboard re-reads and the host sees where the roll is.
        return fail(
          reply,
          409,
          'ROLL_CHANGED',
          'this roll changed while the update was being applied; re-read it and try again',
        );
      }

      /**
       * Closing and reopening are the two roll changes a guest has to hear
       * about, and until now the PATCH announced neither — `RollEvent` defined
       * `roll.opened` and `roll.closed`, both clients listened, and nothing ever
       * published one. A guest watching a roll that closed kept a live gallery
       * until it reloaded the page.
       *
       * Keyed on `movedTo`, not on the request's `status` field: re-sending the
       * state a roll is already in is a legitimate idempotent PATCH, and it must
       * not tell every connected guest to re-fetch. Same rule as the audit row
       * beside it. Failure is logged and the request still succeeds, exactly as
       * `clear` does below — the row is committed, so the roll is already closed
       * for anyone who loads it, and refusing the host's own state change
       * because Redis blinked is the worse trade.
       */
      // A new or removed PIN changes who may read: open guest streams end and
      // reconnect through the gate.
      if (pin !== undefined) app.sseStreams.closeGuestStreams(roll.id);

      const type = movedTo === null ? null : statusRollEvent(movedTo);
      if (type !== null) {
        try {
          await publishRollEvent(app.redis, roll.id, { type });
        } catch (err) {
          app.log.warn({ err, rollId: roll.id, type }, `${type} event was not published`);
        }
      }

      return dashboard(app, updated);
    },
  );

  /**
   * Rotates the guest link (03 §10, "regenerate guest slug"). This is the
   * host's answer to a link that leaked: the old slug stops resolving the
   * instant the update lands, so every copy of it 404s.
   *
   * Metered at `hostClear`'s five a minute, for `hostClear`'s reason: each call
   * cuts every guest of the roll off and leaves the host a new link to
   * re-distribute. See `RATE_LIMITS.hostRotateSlug`.
   */
  app.post(
    '/api/host/rolls/:rollId/regenerate-slug',
    { preHandler: app.requireHost('rollId'), config: hostRotateSlugRateLimit },
    async (request) => {
      const roll = rollOf(request);
      const slug = await regenerateSlug(app.db, roll);
      // Streams opened under the old link end here; they reconnect and 404.
      app.sseStreams.closeGuestStreams(roll.id);
      return { slug, guestUrl: guestUrlFor(app.config, slug) };
    },
  );

  /**
   * Clears the roll: every capture not already in the trash goes there, the
   * same way `DELETE /api/host/captures/:captureId` sends one. Nothing is
   * destroyed here — the purge job removes the bytes after the grace period,
   * and until then the host list still shows every row as TRASHED.
   *
   * Addressed by rollId, so it sits with the roll routes under `requireHost`
   * rather than with the capture verbs. Answers `{ cleared: n }`; a second
   * call clears 0 and announces nothing, like a repeated hide. One
   * `roll.cleared` event for the whole roll (see `RollEvent`), published only
   * when something moved. A failed publish is logged, not returned: the rows
   * are committed and the feed is already empty for anyone who loads it.
   */
  app.post(
    '/api/host/rolls/:rollId/clear',
    { preHandler: app.requireHost('rollId'), config: hostClearRateLimit },
    async (request) => {
      const roll = rollOf(request);
      const cleared = await trashRollCaptures(app.db, roll.id);
      if (cleared.length > 0) {
        try {
          await publishRollEvent(app.redis, roll.id, { type: 'roll.cleared' });
        } catch (err) {
          app.log.warn({ err, rollId: roll.id }, 'roll.cleared event was not published');
        }
      }
      return { cleared: cleared.length };
    },
  );
};

/**
 * The dashboard payload: the roll, its capture counts, its live guest count and
 * the cameras on it.
 *
 * One function for both routes so the GET and the PATCH cannot answer with
 * different shapes — a host UI that re-renders from a PATCH response would
 * otherwise lose whichever number the PATCH forgot.
 *
 * The reads run concurrently: they hit different servers, or at worst different
 * tables, and none depends on another — serialising them would make every
 * dashboard render cost the sum of four round trips instead of the largest one.
 *
 * A Redis failure reports **0 guests** rather than failing the dashboard, and
 * that is an honest degradation rather than a convenient one: the viewer set is
 * maintained only by live SSE connections, which need the same Redis, so if it
 * is unreachable there are no guests connected to count. `/api/healthz` is where
 * the outage itself is visible.
 */
async function dashboard(app: FastifyInstance, roll: PublicRollRow): Promise<HostRollView> {
  const [counts, guests, deviceSerial, cameras] = await Promise.all([
    rollCaptureCounts(app.db, roll.id, convergeWarning(app)),
    countRollViewers(app.redis, roll.id).catch((err: unknown) => {
      app.log.warn({ err, rollId: roll.id }, 'guest count unavailable; reporting zero');
      return 0;
    }),
    roll.createdByDeviceId === null
      ? Promise.resolve(null)
      : app.db
          .select({ serial: devices.serial })
          .from(devices)
          .where(eq(devices.id, roll.createdByDeviceId))
          .limit(1)
          .then(([device]) => device?.serial ?? null),
    readRollCameras(app.db, roll.id),
  ]);
  return hostRollView(app.config, roll, counts, guests, deviceSerial, cameras);
}

/**
 * Writes the update and its audit rows together, or neither.
 *
 * A transaction because an audit trail that can lose entries when a later
 * statement fails is worse than none — it reads as authoritative while being
 * incomplete. Returns the fresh row through `publicRollColumns`, the same
 * projection `request.roll` uses, so no credential hash can ride back out.
 *
 * ## The write is guarded on the status the caller decided against
 *
 * `WHERE id = ... AND status = <the preHandler's status>`, always — not only
 * when `status` is one of the patched columns. The caller's whole decision rests
 * on that snapshot: `canTransition` was asked about it, `closedAt` was set or
 * cleared because of it, and the audit action was chosen from it. Two concurrent
 * PATCHes both read `live`, both pass `canTransition`, and with only an id in
 * the WHERE both write — leaving two audit rows and two `roll.closed` events for
 * one closure, and `closedAt` stamped by whichever landed second. It is not a
 * rare interleaving: a client timeout does not cancel the in-flight request, so
 * the retry races the original by construction. Same rule the moderation writes
 * follow (`captures/moderation.ts`): the predicate goes in the statement, and
 * "no row came back" is the honest definition of "somebody else got there
 * first".
 *
 * `'stale'` rather than a throw, because this is a 409 the host can act on and
 * not a server fault. It replaces a `roll ${id} disappeared during update` that
 * both mis-diagnosed the case — the roll had not disappeared, it had moved — and
 * put an internal id in a 500's message.
 */
async function applyPatch(
  app: FastifyInstance,
  roll: PublicRollRow,
  patch: Partial<typeof rolls.$inferInsert>,
  audit: readonly AuditEntry[],
): Promise<PublicRollRow | 'stale'> {
  if (Object.keys(patch).length === 0) {
    // Every field matched what was already stored. An audit entry without a
    // corresponding column change would mean the trail is recording something
    // that did not happen — a wiring bug, not a request to serve quietly.
    if (audit.length > 0) throw new Error('audit entries were produced with no row change');
    return roll;
  }

  return app.db.transaction(async (tx) => {
    const [updated] = await tx
      .update(rolls)
      .set(patch)
      .where(and(eq(rolls.id, roll.id), eq(rolls.status, roll.status)))
      .returning(publicRollColumns);

    // No row means the status is no longer the one every decision above was
    // made against. Rolling back is the point: the audit rows describe a
    // transition that did not happen.
    if (updated === undefined) return 'stale';
    if (audit.length > 0) await tx.insert(auditEvents).values(auditRows(audit));

    return updated;
  });
}
