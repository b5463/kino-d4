import type { FastifyPluginAsync } from 'fastify';
import { and, desc, eq, isNotNull, isNull, or } from 'drizzle-orm';
import { z } from 'zod';
import { incrWithTtl } from '../auth/counters';
import { deviceOf, rollOf } from '../auth/plugins';
import { createRoll, guestUrlFor } from '../rolls/rolls';
import { SLUG_PATTERN, normalizeSlug } from '../rolls/slug';
import { rollDevices, rolls } from '../db/schema';
import { fail, invalidBody } from './errors';
import {
  deviceCreateRateLimit,
  deviceJoinRateLimit,
  deviceReadRateLimit,
} from '../plugins/rateLimits';

/**
 * Rolls as the camera sees them (03 §8, 03 §17).
 *
 * Start a roll, join one somebody else started, list the rolls this device is
 * allowed to shoot into, and call in on one of them. Everything a *host*
 * does — rename, close, set a PIN — is deliberately absent, because a device
 * token must not host-moderate (07 §25). The boot-time check in `authPlugin`
 * enforces the URL half of that; the missing routes are the other half.
 */

/**
 * `.strict()`, here and on every body in this task: an unknown key is a 400,
 * not a silent drop. The field that makes this worth the strictness is
 * `privacy` — it is *derived* from `pin` rather than sent, so a client that
 * posts `privacy: 'pin'` and gets a 201 back would reasonably believe it had
 * locked the roll. Failing loudly is the only honest answer to that.
 */
const createBody = z
  .object({
    title: z.string().trim().min(1).max(120),
    /**
     * A PIN at creation is optional and, when present, is what makes the roll
     * `privacy: 'pin'`. Four characters minimum: see the note in `host-rolls.ts`.
     */
    pin: z.string().min(4).max(64).optional(),
    downloadsEnabled: z.boolean().optional(),
    reactionsEnabled: z.boolean().optional(),
  })
  .strict();

/**
 * Slugs are normalised, then validated before they reach the database. Not for
 * safety — drizzle parameterises — but so a typo answers 400 from a regex
 * instead of a table scan, and so the slug alphabet has exactly one definition.
 *
 * `normalizeSlug` is the same function the two guest-side resolution sites in
 * `auth/plugins.ts` use. A slug is hand-typed here more often than anywhere
 * else (it is read off another camera's screen), so the three sites agreeing on
 * case is the difference between "join failed" and "join worked".
 */
const joinBody = z
  .object({ slug: z.string().transform(normalizeSlug).pipe(z.string().regex(SLUG_PATTERN)) })
  .strict();

/**
 * What a camera says when it calls in (`POST /api/device/rolls/:rollId/heartbeat`).
 *
 * Every field optional: a camera that only wants to say "still here" sends `{}`,
 * and firmware that learns to report a new number later does not need a second
 * route. `.strict()` for the reason every body here is — a misspelled `pendng`
 * would otherwise be a silent zero on the host's dashboard, which is worse than
 * a 400 because it looks like an answer.
 *
 * The counters are bounded ints rather than plain numbers. The queue depth comes
 * off a device that has just come back from an outage, so "how many captures do
 * I still owe you" is exactly the field most likely to arrive as a negative or a
 * float from a bad cast; a bound also stops a compromised token writing a number
 * the dashboard renders. 100k is four orders of magnitude above a full SD card.
 */
const HEARTBEAT_QUEUE_MAX = 100_000;

const heartbeatBody = z
  .object({
    pending: z.number().int().min(0).max(HEARTBEAT_QUEUE_MAX).optional(),
    uploading: z.number().int().min(0).max(HEARTBEAT_QUEUE_MAX).optional(),
    failed: z.number().int().min(0).max(HEARTBEAT_QUEUE_MAX).optional(),
    /**
     * What the camera thinks of *this* server, which is not the same question as
     * whether the heartbeat arrived: a camera that has been failing uploads for
     * ten minutes and finally got one request through reports `unreachable`, and
     * the host needs to see that rather than a green light.
     */
    serverState: z.enum(['unknown', 'reachable', 'unreachable']).optional(),
    firmware: z.string().trim().min(1).max(64).optional(),
    /**
     * The camera's upload queue is halted: it stopped trying because this server
     * refused its credential (401/403). The camera's own ROLL screen has said
     * UPLOAD PAUSED since 0.4.x; the dashboard had the same words and nothing
     * feeding them.
     *
     * It is the state a host most needs, because it is the only one that does
     * not clear itself — a camera with a dead uplink catches up when the uplink
     * comes back, a camera whose token this server rejects uploads nothing ever
     * again until somebody re-provisions it.
     *
     * Optional like every field here, and the omission is *kept*: firmware that
     * predates this field sends no such key, and storing NULL rather than
     * `false` is what stops an old camera claiming a healthy queue it has no
     * opinion about. See the column comment in `db/schema.ts`.
     */
    uploadPaused: z.boolean().optional(),
    /**
     * The launch shade the camera wears: row `boot_count % 4` of its K_LAUNCH
     * tables (#335). 0 to 15 and not 0 to 3: a firmware with a fifth shade must
     * not have its whole heartbeat refused. A page with no colours for a row
     * draws row 0.
     */
    launch: z.number().int().min(0).max(15).optional(),
  })
  .strict();

/** Which statuses a device is offered as "current". Closed rolls take no uploads. */
const OPEN_STATUS = 'live';

/**
 * How many rolls `/current` will name.
 *
 * The query was unbounded, and its result goes to a camera touchscreen that can
 * show a handful — so the ceiling costs nothing anyone can see, and it stops a
 * device that has joined a thousand rolls turning its own roll picker into the
 * slowest request on the server. Newest first, so the ones that are cut are the
 * ones nobody was going to scroll to.
 */
const CURRENT_ROLLS_LIMIT = 50;

export const deviceRollRoutes: FastifyPluginAsync = async (app) => {
  /**
   * Ten a minute per device (`deviceCreateRateLimit`). Every other write on this
   * surface was metered and this one was not, which made it the cheapest way to
   * fill the `rolls` table: one device token, an unbounded loop, a row and a host
   * token per iteration. Keyed by token rather than by address for the same
   * reason `deviceUpload` is — four cameras on one venue uplink share an address.
   */
  app.post('/api/device/rolls', { config: deviceCreateRateLimit, preHandler: app.requireDevice }, async (request, reply) => {
    const parsed = createBody.safeParse(request.body);
    if (!parsed.success) return invalidBody(reply, parsed.error);

    const created = await createRoll(app, parsed.data, deviceOf(request).id);

    // 201: this call always creates. The host token is in this response and in
    // no log line, no other response, and no row — only its sha256 is stored.
    return reply.code(201).send(created);
  });

  /**
   * Joining is what puts a second camera on the same roll. It writes the
   * `roll_devices` row that `requireDeviceRoll` looks for, so it is the only
   * way a device reaches a roll it did not create.
   *
   * Any existing roll may be joined, including a closed one: joining grants
   * *scope*, and whether a capture may actually be uploaded is decided once, at
   * upload time, by `assertRollAcceptsUploads`. Duplicating that decision here
   * would give two places for it to disagree.
   *
   * ## Enumeration controls
   *
   * The reply distinguishes 404 from 200, so this route is a slug oracle. What
   * makes it *the* one to fix first is that a hit is not information, it is
   * access: the 200 has already written the `roll_devices` row. There is no
   * second step left to defend.
   *
   * Task 36 meters this route at 30 a minute per **device credential** — not per
   * source address (`deviceJoinRateLimit` keys on the token hash): four cameras
   * on one venue uplink share an address but not a token, and the route is behind
   * `requireDevice`, so there is always a credential to charge it to. A second,
   * per-device miss counter sits beside it: ten unknown codes lock that device
   * out for an hour, and a valid code clears the miss history. This leaves
   * ordinary hand-entry forgiving while making a sustained walk of the slug space
   * impractical.
   */
  app.post('/api/device/rolls/join', { config: deviceJoinRateLimit, preHandler: app.requireDevice }, async (request, reply) => {
    const parsed = joinBody.safeParse(request.body);
    if (!parsed.success) return invalidBody(reply, parsed.error);

    const missKey = `join-misses:${deviceOf(request).id}`;
    const priorMisses = Number(await app.redis.get(missKey));
    if (Number.isFinite(priorMisses) && priorMisses >= 10) {
      return fail(reply, 429, 'JOIN_LOCKED', 'too many unknown Roll codes; try again later');
    }

    const [roll] = await app.db
      .select({ id: rolls.id, title: rolls.title, status: rolls.status })
      .from(rolls)
      .where(eq(rolls.slug, parsed.data.slug))
      .limit(1);
    if (roll === undefined) {
      const misses = await incrWithTtl(app.redis, missKey, 60 * 60);
      if (misses >= 10) {
        return fail(reply, 429, 'JOIN_LOCKED', 'too many unknown Roll codes; try again later');
      }
      return fail(reply, 404, 'ROLL_NOT_FOUND', 'no roll with that slug');
    }
    await app.redis.del(missKey);

    // Idempotent: the composite primary key makes a second join a no-op rather
    // than a duplicate row or a 500.
    const [membership] = await app.db
      .insert(rollDevices)
      .values({ rollId: roll.id, deviceId: deviceOf(request).id })
      // A no-op write on conflict, so the existing row comes back and its
      // `removed_at` can be read in the same statement.
      .onConflictDoUpdate({
        target: [rollDevices.rollId, rollDevices.deviceId],
        set: { rollId: roll.id },
      })
      .returning({ removedAt: rollDevices.removedAt });

    // Removal is sticky. The code is printed on cards and shown on screens;
    // if it brought a removed camera back, removing one would mean nothing.
    // Only the host's "allow again" clears the mark. 403 DEVICE_NOT_IN_ROLL is
    // the answer the camera already treats as "stop, do not retry"
    // (rq_classify_response, firmware/p4/main/roll_queue.c).
    if (membership === undefined || membership.removedAt !== null) {
      return fail(
        reply,
        403,
        'DEVICE_NOT_IN_ROLL',
        'the host removed this camera from this roll; the host must allow it again',
      );
    }

    // guestUrl comes from the server — a joiner that invents one from its
    // own origin points guests at the wrong host (issue #86).
    return reply.send({
      rollId: roll.id,
      title: roll.title,
      status: roll.status,
      guestUrl: guestUrlFor(app.config, parsed.data.slug),
    });
  });

  /**
   * "Operate on assigned/open Rolls" (03 §17) — the list a camera shows on its
   * touchscreen. Assigned means created-by *or* joined, which is the same OR
   * that `requireDeviceRoll` enforces; open means `live`.
   */
  app.get('/api/device/rolls/current', { config: deviceReadRateLimit, preHandler: app.requireDevice }, async (request) => {
    const deviceId = deviceOf(request).id;

    const rows = await app.db
      .select({
        rollId: rolls.id,
        slug: rolls.slug,
        title: rolls.title,
        status: rolls.status,
        downloadsEnabled: rolls.downloadsEnabled,
        createdAt: rolls.createdAt,
      })
      .from(rolls)
      .leftJoin(
        rollDevices,
        and(eq(rollDevices.rollId, rolls.id), eq(rollDevices.deviceId, deviceId)),
      )
      .where(
        and(
          eq(rolls.status, OPEN_STATUS),
          or(eq(rolls.createdByDeviceId, deviceId), isNotNull(rollDevices.deviceId)),
          // Not a roll the host removed this camera from.
          isNull(rollDevices.removedAt),
        ),
      )
      .orderBy(desc(rolls.createdAt))
      .limit(CURRENT_ROLLS_LIMIT);

    // No slug-derived guest URL and no host token: a camera needs neither, and
    // the fewer places a host credential travels, the better.
    return { rolls: rows };
  });

  /**
   * The camera saying it is still there, every 30–60 s.
   *
   * It answers the one question the dashboard could not: a roll with no new
   * captures for ten minutes reads the same whether the camera is packed away or
   * sitting in a corner with a dead uplink, and the host had nothing to tell
   * those apart. The queue counters are the second half of it — a camera that is
   * reachable but 400 captures behind is a different problem from one that is
   * simply idle.
   *
   * `requireDeviceRoll` is the membership check, unchanged: a device token still
   * reaches only the rolls it created or joined, so a heartbeat cannot be used to
   * probe for rolls (07 §25). Any status, including a closed roll — a camera
   * still draining its queue into a roll that closed an hour ago is exactly the
   * state a host wants to see, and refusing the heartbeat would hide it.
   *
   * **Upsert, not update.** A camera that *created* the roll has no
   * `roll_devices` row — creation writes `rolls.created_by_device_id` and nothing
   * else — so an UPDATE would silently write nothing for the most common camera
   * on the roll. The insert is what puts it on the dashboard, and the composite
   * primary key makes every heartbeat after the first an update in place.
   *
   * Metered on `deviceRead`'s budget: 120 a minute is one heartbeat every half
   * second, two orders of magnitude above what firmware sends, and the counter is
   * per route so it does not ration a camera's status polls.
   *
   * `{ok: true}` and nothing else. The camera has nothing to do with the answer,
   * and a body it might start acting on is a contract this route has not earned.
   */
  app.post(
    '/api/device/rolls/:rollId/heartbeat',
    {
      config: deviceReadRateLimit,
      preHandler: [app.requireDevice, app.requireDeviceRoll('rollId')],
    },
    async (request, reply) => {
      const parsed = heartbeatBody.safeParse(request.body ?? {});
      if (!parsed.success) return invalidBody(reply, parsed.error);

      const { pending, uploading, failed, serverState, firmware, uploadPaused, launch } = parsed.data;
      const rollId = rollOf(request).id;
      const deviceId = deviceOf(request).id;

      // Written even when the body was empty: the timestamp *is* the heartbeat,
      // and the counters are what the camera chose to say about itself.
      const state = {
        lastSeenAt: new Date(),
        queuePending: pending ?? null,
        queueUploading: uploading ?? null,
        queueFailed: failed ?? null,
        serverState: serverState ?? null,
        firmwareVersion: firmware ?? null,
        // `?? null`, not `?? false`: an omitted key stores NULL and stays
        // readable as "this camera never said", which is what firmware older
        // than the field is. Only an explicit `false` stores false.
        uploadPaused: uploadPaused ?? null,
        launchShade: launch ?? null,
      };

      await app.db
        .insert(rollDevices)
        .values({ rollId, deviceId, ...state })
        .onConflictDoUpdate({ target: [rollDevices.rollId, rollDevices.deviceId], set: state })
        .execute();

      return reply.send({ ok: true });
    },
  );
};
