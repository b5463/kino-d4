import { and, eq, isNotNull, isNull, sql } from 'drizzle-orm';
import type { FastifyInstance } from 'fastify';
import type { ApiConfig } from '../config';
import type { KinoDatabase } from '../plugins/db';
import type { PublicRollRow } from '../auth/plugins';
import { hashToken, newToken } from '../auth/tokens';
import { hashPin } from '../auth/pins';
import { newId } from '../ids';
import { auditEvents, devices, rollDevices, rolls } from '../db/schema';
import { isUniqueViolation } from '../db/errors';
import type { RollCaptureCounts } from '../uploads/uploads';
import { newSlug } from './slug';

/**
 * Roll lifecycle rules, in one place, so the three route files (device, host,
 * guest) share a single definition of what a roll *is* rather than three
 * drifting ones.
 */

/* ------------------------------------------------------------------ URLs -- */

/** `PUBLIC_BASE_URL` with any trailing slash removed, so joining never doubles it. */
function base(config: ApiConfig): string {
  return config.PUBLIC_BASE_URL.replace(/\/+$/, '');
}

/** The link a host hands to guests — a QR code's payload (03 §26). */
export function guestUrlFor(config: ApiConfig, slug: string): string {
  return `${base(config)}/r/${slug}`;
}

/**
 * Where a person approves a camera's pairing code (issue #312). The camera
 * draws it as a QR code. The code in it is not a credential: approving still
 * takes the provisioning token.
 */
export function pairUrlFor(config: ApiConfig, code: string): string {
  return `${base(config)}/pair?code=${code}`;
}

/**
 * The host's own deep link. The token rides in the **fragment**, not the query
 * string: a fragment is never sent to the server, so it stays out of access
 * logs, out of `Referer` headers, and out of any proxy in between. The host web
 * app reads it once and keeps it locally.
 *
 * This is the only place the plaintext host token is ever assembled into a URL,
 * and it happens exactly once per roll — in the creation response.
 */
export function hostUrlFor(config: ApiConfig, hostToken: string): string {
  return `${base(config)}/host#token=${hostToken}`;
}

/* -------------------------------------------------------- the upload gate -- */

/**
 * A closed roll accepts no new uploads; its gallery stays readable (03 §22).
 *
 * Thrown by `assertRollAcceptsUploads`. `statusCode` and `code` are the two
 * properties Fastify's default error handler serialises, so a route that simply
 * lets this propagate answers `409 {code: 'ROLL_CLOSED', ...}` with no extra
 * wiring — which is how Task 18 is meant to consume it.
 *
 * 409 rather than 403: the caller's credential is fine, the roll's *state* is
 * what refuses. 403 would send a device off chasing an authentication problem
 * that does not exist.
 */
export class RollClosedError extends Error {
  readonly statusCode = 409;
  readonly code = 'ROLL_CLOSED';

  constructor(status: string) {
    super(`this roll is ${status} and is not accepting uploads`);
    this.name = 'RollClosedError';
  }
}

/**
 * The statuses that accept uploads. An allow-list, not a `status === 'closed'`
 * test: a status added later (`trash`, `draft` — both named in 03 §22 but not
 * reachable in V1) must default to *refusing* uploads, not to accepting them
 * because nobody remembered to extend a deny-list.
 */
const UPLOADABLE_STATUSES: ReadonlySet<string> = new Set(['live']);

/**
 * The single definition of "may this roll take a capture right now". Task 18's
 * upload routes call it; it lives here so the rule cannot be re-implemented
 * slightly differently in each of them.
 */
export function assertRollAcceptsUploads(roll: Pick<PublicRollRow, 'status'>): void {
  if (!UPLOADABLE_STATUSES.has(roll.status)) throw new RollClosedError(roll.status);
}

/* ------------------------------------------------------------- transitions -- */

/** The statuses a host can set in V1. `draft` and `trash` (03 §22) are not reachable yet. */
export const HOST_ROLL_STATUSES = ['live', 'closed', 'archived'] as const;
export type HostRollStatus = (typeof HOST_ROLL_STATUSES)[number];

/**
 * live ↔ closed → archived, and archived is terminal.
 *
 * Archiving requires closing first: "archived" means the event is over and
 * filed, so passing through "closed" is the step where the host actually
 * decides no more photos are coming. Every list includes the current status, so
 * re-sending the state a roll is already in is a no-op rather than an error —
 * PATCH is meant to be idempotent.
 */
const TRANSITIONS: Record<string, readonly string[]> = {
  live: ['live', 'closed'],
  closed: ['closed', 'live', 'archived'],
  archived: ['archived'],
};

export function canTransition(from: string, to: HostRollStatus): boolean {
  return (TRANSITIONS[from] ?? []).includes(to);
}

/* ------------------------------------------------------------------ audit -- */

export type AuditAction =
  | 'roll.renamed'
  | 'roll.closed'
  | 'roll.reopened'
  | 'roll.archived'
  | 'roll.pin-changed'
  | 'roll.pin-cleared'
  | 'roll.downloads-enabled'
  | 'roll.downloads-disabled'
  | 'roll.slug-regenerated'
  | 'roll.exported'
  | 'roll.cleared'
  | 'roll.host-link-reissued'
  | 'roll.camera-removed'
  | 'roll.camera-allowed'
  | 'roll.camera-access-reset'
  | 'capture.hidden'
  | 'capture.unhidden'
  | 'capture.deleted'
  | 'capture.restored';

export interface AuditEntry {
  rollId: string;
  actor: string;
  action: AuditAction;
  /**
   * For a change to a roll **field**, deliberately the value the change
   * **destroyed** — the old title, the old slug — never the new one. The new
   * value is already in the roll row; the old one exists nowhere else once the
   * update lands, so recording it is the only thing the audit trail adds. Never
   * a PIN, in either direction.
   *
   * For an action **on a subordinate row** — the `capture.*` moderation actions,
   * `roll.exported` — it is instead the id of the row the action applied to.
   * There is no destroyed value to record there, and an entry that did not name
   * its capture would say only that *something* was hidden.
   */
  target?: string | null;
}

/** Which audit action a status change is. Only used when the status actually moves. */
const STATUS_AUDIT: Record<HostRollStatus, AuditAction> = {
  live: 'roll.reopened',
  closed: 'roll.closed',
  archived: 'roll.archived',
};

export function statusAuditAction(to: HostRollStatus): AuditAction {
  return STATUS_AUDIT[to];
}

/**
 * Which roll event a status change owes the guests, or null for none.
 *
 * `RollEvent` has exactly two — `roll.opened` and `roll.closed` — because those
 * are the only two things a guest gallery has to react to: whether more photos
 * are coming. Archiving is deliberately null: an archived roll is still closed,
 * the guests were told when it closed, and a second event would make every open
 * PWA re-fetch a roll whose guest-visible state did not move.
 */
const STATUS_EVENT: Record<HostRollStatus, 'roll.opened' | 'roll.closed' | null> = {
  live: 'roll.opened',
  closed: 'roll.closed',
  archived: null,
};

export function statusRollEvent(to: HostRollStatus): 'roll.opened' | 'roll.closed' | null {
  return STATUS_EVENT[to];
}

export function auditRows(entries: readonly AuditEntry[]): (typeof auditEvents.$inferInsert)[] {
  return entries.map((entry) => ({
    id: newId('aud'),
    rollId: entry.rollId,
    actor: entry.actor,
    action: entry.action,
    target: entry.target ?? null,
  }));
}

/* ------------------------------------------------------------------ slugs -- */

/** The constraint that backs `rolls.slug`. */
const SLUG_CONSTRAINT = 'rolls_slug_unique';

/**
 * Whether a failed write was a slug collision **specifically**.
 *
 * Naming the constraint is the load-bearing half: a device-serial clash is a
 * caller error to report, not something to retry with a new slug. The
 * cause-chain walk lives in `db/errors.ts` now that the upload pipeline needs
 * the same test.
 */
export function isSlugCollision(err: unknown): boolean {
  return isUniqueViolation(err, SLUG_CONSTRAINT);
}

/**
 * Five attempts. With ~887M slugs, a collision needs the table to already hold
 * a meaningful fraction of the keyspace, so five independent draws failing is
 * a signal that the slug space is exhausted — a capacity problem to be told
 * about, not one to paper over with an unbounded loop.
 */
const SLUG_ATTEMPTS = 5;

/**
 * Runs `write` with a fresh slug, retrying only on a slug collision.
 *
 * Pre-checking with a SELECT would still race two concurrent creates into the
 * same slug, so the unique constraint is the actual guarantee and this is just
 * how the loser of that race recovers. Each attempt must be its own
 * transaction: PostgreSQL aborts a transaction on any error, so retrying inside
 * one would only ever hit `current transaction is aborted`.
 */
async function withFreshSlug(write: (slug: string) => Promise<void>): Promise<string> {
  let lastError: unknown;
  for (let attempt = 0; attempt < SLUG_ATTEMPTS; attempt += 1) {
    const slug = newSlug();
    try {
      await write(slug);
      return slug;
    } catch (err) {
      if (!isSlugCollision(err)) throw err;
      lastError = err;
    }
  }
  throw new Error(`could not find a free roll slug in ${SLUG_ATTEMPTS} attempts`, {
    cause: lastError,
  });
}

/* --------------------------------------------------------------- creation -- */

/** The creation fields of 03 §8. `privacy` is derived from `pin` rather than sent. */
export interface RollCreationFields {
  title: string;
  pin?: string | undefined;
  downloadsEnabled?: boolean | undefined;
  reactionsEnabled?: boolean | undefined;
}

/** What 03 §8 says the server returns. The host token appears here and nowhere else. */
export interface CreatedRoll {
  rollId: string;
  slug: string;
  guestUrl: string;
  hostUrl: string;
  hostToken: string;
}

/**
 * Creates a roll and mints its host token.
 *
 * `createdByDeviceId` is null for a roll created from the host web: V1 has no
 * accounts (05 §12), so the host token *is* the ownership record and a
 * web-created roll simply has no device behind it.
 */
export async function createRoll(
  app: FastifyInstance,
  fields: RollCreationFields,
  createdByDeviceId: string | null,
): Promise<CreatedRoll> {
  const rollId = newId('roll');
  const { token, hash } = newToken('hrt');
  const pinHash = fields.pin === undefined ? null : await hashPin(fields.pin);

  const slug = await withFreshSlug(async (candidate) => {
    await app.db
      .insert(rolls)
      .values({
        id: rollId,
        slug: candidate,
        title: fields.title,
        status: 'live',
        privacy: pinHash === null ? 'unlisted' : 'pin',
        pinHash,
        downloadsEnabled: fields.downloadsEnabled ?? true,
        reactionsEnabled: fields.reactionsEnabled ?? true,
        hostTokenHash: hash,
        createdByDeviceId,
      })
      .execute();
  });

  // `token` is returned once and never stored: the row holds only its sha256.
  return {
    rollId,
    slug,
    guestUrl: guestUrlFor(app.config, slug),
    hostUrl: hostUrlFor(app.config, token),
    hostToken: token,
  };
}

/**
 * Rotates a roll's public slug, writing the audit row in the same transaction.
 *
 * **And bumps `access_epoch` in that same statement.** A new slug alone revokes
 * only the front door: `GET /api/assets/:assetId/content` is addressed by asset
 * id and derives the roll from the asset, so every id the leaked link handed out
 * would keep serving bytes from a roll the host had just taken back. The epoch is
 * what the guest access stamp is derived from (`stampRollAccess`), so
 * incrementing it invalidates every stamp issued under the old link at the same
 * instant the old slug stops resolving.
 *
 * `access_epoch + 1` is computed **in SQL**, not read-modify-written here: two
 * concurrent regenerations then produce two increments rather than one, and
 * neither can be built from a value it read before the other committed.
 */
export async function regenerateSlug(
  db: KinoDatabase,
  roll: Pick<PublicRollRow, 'id' | 'slug'>,
): Promise<string> {
  return withFreshSlug(async (candidate) => {
    await db.transaction(async (tx) => {
      await tx
        .update(rolls)
        .set({ slug: candidate, accessEpoch: sql`${rolls.accessEpoch} + 1` })
        .where(eq(rolls.id, roll.id));
      // The old slug is gone from the row the moment that update lands.
      await tx
        .insert(auditEvents)
        .values(
          auditRows([
            { rollId: roll.id, actor: 'host', action: 'roll.slug-regenerated', target: roll.slug },
          ]),
        );
    });
  });
}

/**
 * Replaces a roll's host token. The old token stops opening the roll in the
 * same statement that stores the new hash; nothing keeps the old one.
 *
 * The swap is one conditional UPDATE: it lands only while the stored hash is
 * still the hash of the token the caller presented. Two reissues from one old
 * link race on that row; Postgres re-checks the WHERE for the second after the
 * first commits, finds a different hash, and writes nothing. The loser gets
 * `'stale'` (the route answers 409) and never holds a token that is not live.
 * `null` means the roll is gone.
 */
export async function reissueHostToken(
  app: FastifyInstance,
  rollId: string,
  presentedToken: string,
): Promise<{ hostToken: string; hostUrl: string } | 'stale' | null> {
  const { token, hash } = newToken('hrt');
  const outcome = await app.db.transaction(async (tx) => {
    const swapped = await tx
      .update(rolls)
      .set({ hostTokenHash: hash })
      .where(and(eq(rolls.id, rollId), eq(rolls.hostTokenHash, hashToken(presentedToken))))
      .returning({ id: rolls.id });
    if (swapped.length === 0) {
      const [exists] = await tx
        .select({ id: rolls.id })
        .from(rolls)
        .where(eq(rolls.id, rollId))
        .limit(1);
      return exists === undefined ? 'gone' : 'stale';
    }
    // No target: the old hash is a dead credential, and it still has no
    // business in a table people read.
    await tx
      .insert(auditEvents)
      .values(auditRows([{ rollId, actor: 'host', action: 'roll.host-link-reissued' }]));
    return 'replaced';
  });
  if (outcome === 'gone') return null;
  if (outcome === 'stale') return 'stale';
  return { hostToken: token, hostUrl: hostUrlFor(app.config, token) };
}

/* ------------------------------------------------------------------ views -- */

/**
 * The host dashboard's view of a roll (03 §10).
 *
 * Built from `PublicRollRow`, which structurally cannot carry `hostTokenHash`
 * or `pinHash` — so `hasPin` is derived from `privacy`, which is the flag the
 * PIN gate itself keys on.
 */
/**
 * One camera on the roll, as the dashboard sees it.
 *
 * The fields after `serial` are all nullable and all come from the camera's own
 * heartbeat (`POST /api/device/rolls/:rollId/heartbeat`). A device that joined
 * and never sent one reports nulls throughout — "never heard from" is a
 * different fact from "last seen at the epoch with an empty queue", and the
 * dashboard has to be able to draw the difference.
 *
 * `lastSeenAt` is what separates "camera offline" from "nobody is shooting", the
 * question the host could not answer at all before: a roll with no new captures
 * looks identical either way.
 */
export interface RollCamera {
  deviceId: string;
  serial: string;
  lastSeenAt: Date | null;
  pending: number | null;
  uploading: number | null;
  failed: number | null;
  serverState: string | null;
  firmware: string | null;
  /**
   * The camera's upload queue is halted on a credential the server refused, the
   * state its own ROLL screen calls UPLOAD PAUSED.
   *
   * Three-valued, and the dashboard needs all three: `true` is "nothing will
   * upload until someone re-provisions this camera", `false` is "the queue is
   * running", and `null` is "this camera does not report it" — firmware that
   * predates the field. Rendering `null` as "not paused" would put a green
   * light on a camera nobody has asked.
   */
  uploadPaused: boolean | null;
  /**
   * The server's operator revoked the camera's token and it has not registered
   * again. Nothing from it uploads, to any roll, until it is registered in
   * Studio. A host cannot set or clear this.
   */
  tokenRevoked: boolean;
  /** The host removed the camera from this roll. Other rolls are unaffected. */
  removed: boolean;
}

export interface HostRollView {
  rollId: string;
  slug: string;
  title: string;
  status: string;
  privacy: string;
  hasPin: boolean;
  downloadsEnabled: boolean;
  reactionsEnabled: boolean;
  deviceSerial: string | null;
  guestUrl: string;
  createdAt: Date;
  closedAt: Date | null;
  counts: RollCaptureCounts;
  /**
   * Guests watching right now — the fourth number on the dashboard (03 §10).
   *
   * It lives beside `counts` rather than inside it because it comes from
   * somewhere else entirely: `counts` are rows in PostgreSQL, this is a Redis
   * sorted set of live SSE connections, and it is the only figure here that can
   * go *down* on its own.
   */
  guests: number;
  /**
   * The cameras assigned to this roll, newest heartbeat first, so the one that
   * spoke most recently is the one the dashboard draws at the top.
   *
   * Beside `deviceSerial` rather than replacing it: that field names the camera
   * that *created* the roll and is part of the view's contract already, while a
   * roll can have four cameras on it and any of them may be the one that has
   * gone quiet.
   */
  cameras: RollCamera[];
}

/**
 * The cameras on a roll and the last thing each one said.
 *
 * `roll_devices` is the whole source. A device gets a row there when it joins,
 * and the heartbeat upserts one for a camera that *created* the roll and
 * therefore never joined — so a camera appears here from the moment it either
 * joins or first calls in, and a roll whose camera has never called in reports
 * an empty list rather than a device with invented numbers.
 *
 * `nulls last` on the ordering is what puts the never-heard-from devices at the
 * bottom: PostgreSQL sorts nulls first under `desc` by default, which would put
 * the silent cameras above the one that spoke a second ago.
 */
export async function readRollCameras(db: KinoDatabase, rollId: string): Promise<RollCamera[]> {
  const rows = await db
    .select({
      tokenRevokedAt: devices.tokenRevokedAt,
      removedAt: rollDevices.removedAt,
      deviceId: devices.id,
      serial: devices.serial,
      lastSeenAt: rollDevices.lastSeenAt,
      pending: rollDevices.queuePending,
      uploading: rollDevices.queueUploading,
      failed: rollDevices.queueFailed,
      serverState: rollDevices.serverState,
      firmware: rollDevices.firmwareVersion,
      uploadPaused: rollDevices.uploadPaused,
    })
    .from(rollDevices)
    .innerJoin(devices, eq(devices.id, rollDevices.deviceId))
    .where(eq(rollDevices.rollId, rollId))
    .orderBy(sql`${rollDevices.lastSeenAt} desc nulls last`, devices.serial);
  return rows.map(({ tokenRevokedAt, removedAt, ...camera }) => ({
    ...camera,
    tokenRevoked: tokenRevokedAt !== null,
    removed: removedAt !== null,
  }));
}

/**
 * `counts` and `guests` are passed in rather than queried here so this stays a
 * pure projection: the two call sites in `host-rolls.ts` both already have a
 * database handle and a Redis client, and a view function that silently issues a
 * query is the kind of thing that turns one dashboard render into N of them
 * later.
 */
export function hostRollView(
  config: ApiConfig,
  roll: PublicRollRow,
  counts: RollCaptureCounts,
  guests: number,
  deviceSerial: string | null,
  cameras: RollCamera[],
): HostRollView {
  return {
    rollId: roll.id,
    slug: roll.slug,
    title: roll.title,
    status: roll.status,
    privacy: roll.privacy,
    hasPin: roll.privacy === 'pin',
    downloadsEnabled: roll.downloadsEnabled,
    reactionsEnabled: roll.reactionsEnabled,
    deviceSerial,
    guestUrl: guestUrlFor(config, roll.slug),
    createdAt: roll.createdAt,
    closedAt: roll.closedAt,
    // Real since Task 18: `rollCaptureCounts` reads the `captures` table.
    counts,
    // Real since Task 21: `countRollViewers` reads the roll's viewer set.
    guests,
    // The `roll_devices` rows and their last heartbeat.
    cameras,
  };
}

/** Everything a guest is told about a roll before it opens the feed (03 §6). */
export interface GuestRollView {
  title: string;
  status: string;
  photoCount: number;
  downloadsEnabled: boolean;
  reactionsEnabled: boolean;
  createdAt: Date;
  closedAt: Date | null;
  /** The launch shade of the camera heard from last, or null (`rollLaunchShade`). */
  launch: number | null;
}

/**
 * The launch shade the roll's pages wear (#335): the row reported by the camera
 * on this roll whose heartbeat is the most recent, cameras the host removed
 * left out. Null when no camera on the roll has reported one.
 */
export async function rollLaunchShade(db: KinoDatabase, rollId: string): Promise<number | null> {
  const [row] = await db
    .select({ launchShade: rollDevices.launchShade })
    .from(rollDevices)
    .where(
      and(
        eq(rollDevices.rollId, rollId),
        isNull(rollDevices.removedAt),
        isNotNull(rollDevices.lastSeenAt),
        isNotNull(rollDevices.launchShade),
      ),
    )
    .orderBy(sql`${rollDevices.lastSeenAt} desc`)
    .limit(1);
  return row?.launchShade ?? null;
}

/**
 * `photoCount` counts the captures a guest can actually see — visible and not in
 * the trash grace period — so it can be lower than the host's `captures`, which
 * includes hidden ones. Deliberately not the roll's id, slug or privacy: a guest
 * needs none of them to render the header.
 *
 * `downloadsEnabled` is here because the PWA has to decide whether to draw the
 * download control at all (03 §25). Without it the app would have to render the
 * button and discover the answer from a 403 — which is a worse experience and a
 * needless round trip. It tells a guest nothing it could not learn by pressing
 * the button; the enforcement is on the asset route either way.
 */
export function guestRollView(roll: PublicRollRow, photoCount: number, launch: number | null): GuestRollView {
  return {
    title: roll.title,
    status: roll.status,
    photoCount,
    downloadsEnabled: roll.downloadsEnabled,
    reactionsEnabled: roll.reactionsEnabled,
    createdAt: roll.createdAt,
    closedAt: roll.closedAt,
    launch,
  };
}


/* ---------------------------------------------------------------- cameras -- */

/**
 * Removes a camera from this roll, or allows it again.
 *
 * Per roll, and only per roll. The mark is `roll_devices.removed_at`; the
 * device's token is not touched, so the camera keeps working on every other
 * roll it is on. One host must not be able to stop a camera for another host.
 *
 * "On this roll" is the same OR `requireDeviceRoll` enforces: the camera made
 * the roll, or it has a `roll_devices` row. A device id that is on neither is
 * `'not-on-roll'`, whether or not it exists, so the route cannot be used to
 * test device ids. A camera that created the roll may have no row yet, so
 * removal writes one.
 *
 * `changed` is false when the camera was already in the state asked for; no
 * audit row is written then.
 */
export async function setRollCameraRemoved(
  db: KinoDatabase,
  rollId: string,
  deviceId: string,
  removed: boolean,
): Promise<'not-on-roll' | { changed: boolean }> {
  return db.transaction(async (tx) => {
    const [member] = await tx
      .select({ id: devices.id })
      .from(devices)
      .innerJoin(rolls, eq(rolls.id, rollId))
      .leftJoin(
        rollDevices,
        and(eq(rollDevices.rollId, rollId), eq(rollDevices.deviceId, devices.id)),
      )
      .where(
        and(
          eq(devices.id, deviceId),
          sql`(${rolls.createdByDeviceId} = ${devices.id} or ${rollDevices.deviceId} is not null)`,
        ),
      )
      .limit(1);
    if (member === undefined) return 'not-on-roll';

    const changed = removed
      ? await tx
          .insert(rollDevices)
          .values({ rollId, deviceId, removedAt: new Date() })
          .onConflictDoUpdate({
            target: [rollDevices.rollId, rollDevices.deviceId],
            set: { removedAt: new Date() },
            setWhere: isNull(rollDevices.removedAt),
          })
          .returning({ deviceId: rollDevices.deviceId })
      : await tx
          .update(rollDevices)
          .set({ removedAt: null })
          .where(
            and(
              eq(rollDevices.rollId, rollId),
              eq(rollDevices.deviceId, deviceId),
              isNotNull(rollDevices.removedAt),
            ),
          )
          .returning({ deviceId: rollDevices.deviceId });

    if (changed.length > 0) {
      await tx.insert(auditEvents).values(
        auditRows([
          {
            rollId,
            actor: 'host',
            action: removed ? 'roll.camera-removed' : 'roll.camera-allowed',
            target: deviceId,
          },
        ]),
      );
    }
    return { changed: changed.length > 0 };
  });
}
