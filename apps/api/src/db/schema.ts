import { desc, sql } from 'drizzle-orm';
import {
  pgTable,
  text,
  integer,
  bigint,
  boolean,
  timestamp,
  jsonb,
  uniqueIndex,
  unique,
  index,
  primaryKey,
} from 'drizzle-orm/pg-core';
import type { Capture, FirmwareManifest } from '@kino/schemas';

/**
 * PostgreSQL holds metadata only — devices, rolls, captures, asset *records*,
 * upload bookkeeping, reactions, firmware releases and audit trail (05§5).
 * Every byte of media lives in object storage; `assets.objectKey` is the only
 * link, and an object key is never authorization (05§6).
 *
 * The jsonb columns carry `kino.*` document shapes from `@kino/schemas`, so the
 * rows mirror the documents the API serves (05§19) instead of re-deriving them.
 *
 * Guest identity is a cookie id (03§18) and host auth is a per-roll token hash
 * (05§12, "secure account/session **or equivalent host token**"). There is
 * deliberately no accounts table: nothing in V1 spans more than one roll.
 */

/**
 * `captures.playback` — the host's per-capture playback settings. Loop and
 * direction use the KDP vocabulary (`WiggleLoop`/`WiggleDirection`), the same
 * words the camera's own wiggle config speaks; the worker maps loop into
 * `@kino/media`'s vocabulary at render time.
 */
export interface CapturePlayback {
  fps?: number;
  loop?: 'bounce' | 'continuous' | 'sweep';
  direction?: 'ltr' | 'rtl';
}

export const devices = pgTable(
  'devices',
  {
    id: text('id').primaryKey(), // 'dev_' + nanoid
    serial: text('serial').notNull().unique(), // 'KD4-00001'
    product: text('product').notNull(), // 'KINO D4'
    hardwareRevision: text('hardware_revision').notNull(),
    name: text('name'),
    tokenHash: text('token_hash').notNull(), // sha256 hex of device token
    /**
     * Set when a host or the provisioning station revoked this camera's token.
     * `requireDevice` answers 401 while it is set. Registration clears it and
     * stores a new hash, in `first-write-wins` mode too: a revoked row is the
     * one case where a second registration of a serial is accepted.
     */
    tokenRevokedAt: timestamp('token_revoked_at', { withTimezone: true }),
    createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
  },
  (t) => [
    /**
     * `requireDevice` looks a token up by its hash on every device request, so
     * this index is what keeps that a single-row probe rather than a scan of
     * every device ever registered.
     *
     * **Unique**, and that is the load-bearing half. The lookup takes the first
     * row it finds and then compares constant-time; two rows sharing a hash
     * would make "which device is this token?" depend on the plan. Two rows can
     * only ever mean one thing — the same 256-bit secret was issued twice, i.e.
     * the CSPRNG failed — so refusing the write is the honest answer, and it is
     * better to hear it at registration than to authenticate the wrong camera.
     */
    uniqueIndex('devices_token_hash_unique').on(t.tokenHash),
  ],
);

/**
 * One row per code a camera is showing on its screen (issue #312).
 *
 * The camera starts a pairing with no credential, shows `code`, and polls with
 * `poll_token`. Whoever holds the provisioning token approves the code; the
 * next poll performs the registration and hands the camera its device token.
 * No row here is a credential for the upload API, and no device token is ever
 * stored in it.
 *
 * Rows are short-lived: a start deletes the same serial's unclaimed rows and
 * every expired row, so the table holds about ten minutes of pairings.
 */
export const devicePairings = pgTable(
  'device_pairings',
  {
    id: text('id').primaryKey(), // 'pair_' + nanoid
    serial: text('serial').notNull(),
    product: text('product').notNull(),
    hardwareRevision: text('hardware_revision').notNull(),
    name: text('name'),
    code: text('code').notNull(), // 'K7M2XQ', what the person types into Studio
    pollTokenHash: text('poll_token_hash').notNull(), // sha256 hex of the kpt_ token
    approvedAt: timestamp('approved_at', { withTimezone: true }),
    /** Set by the first claim, the one that performed the registration. */
    claimedAt: timestamp('claimed_at', { withTimezone: true }),
    /**
     * The device the first claim registered. A repeat claim inside the window
     * replaces exactly this device's token, so a camera that lost the first
     * answer is not left registered with a token nobody holds. Null on a
     * claimed row means the registration was refused; that pairing is dead.
     */
    deviceId: text('device_id'),
    expiresAt: timestamp('expires_at', { withTimezone: true }).notNull(),
    createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
  },
  (t) => [
    // Approval looks a pairing up by its code alone, so two rows may not share one.
    uniqueIndex('device_pairings_code_unique').on(t.code),
  ],
);

export const rolls = pgTable('rolls', {
  id: text('id').primaryKey(), // 'roll_' + nanoid
  slug: text('slug').notNull().unique(), // '7F3K9Q' — public, unguessable
  title: text('title').notNull(),
  status: text('status').notNull().default('live'), // draft|live|closed|archived|trash (03§22)
  privacy: text('privacy').notNull().default('unlisted'), // unlisted|pin (public deferred, 03§9)
  pinHash: text('pin_hash'),
  downloadsEnabled: boolean('downloads_enabled').notNull().default(true),
  reactionsEnabled: boolean('reactions_enabled').notNull().default(true),
  hostTokenHash: text('host_token_hash').notNull(),
  /**
   * How many times the host has revoked the guest link (03 §10's "regenerate
   * guest slug").
   *
   * Rotating the slug stops the *old link* resolving, but an asset is addressed
   * by `assetId` and delivery derives the roll from the asset — so without this
   * counter every id a leaked link already handed out stays readable forever,
   * and "regenerate" would revoke the door while leaving the windows open.
   *
   * A guest that resolves the roll through its slug is handed a signed cookie
   * stamped with this number (`stampRollAccess`); `deliverAsset` refuses an
   * asset whose roll has been revoked at least once unless the request carries
   * the current stamp. Monotonic and never reset: it is a revocation generation,
   * not a count anybody reads.
   */
  accessEpoch: integer('access_epoch').notNull().default(0),
  createdByDeviceId: text('created_by_device_id').references(() => devices.id),
  createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
  closedAt: timestamp('closed_at', { withTimezone: true }),
}, (table) => [
  uniqueIndex('rolls_host_token_hash_unique').on(table.hostTokenHash),
  /**
   * `GET /api/device/rolls/current` asks for the live rolls this device created.
   * Partial, because the column is null for every web-created roll — those rows
   * can never match the predicate, so keeping them out of the index keeps it the
   * size of the device-created set rather than of the table.
   */
  index('rolls_created_by_device')
    .on(table.createdByDeviceId)
    .where(sql`${table.createdByDeviceId} is not null`),
]);

/**
 * Which devices may operate which rolls (03 §17, 07 §25).
 *
 * A device reaches a roll it *created* through `rolls.created_by_device_id`;
 * this table is the other half — rolls it *joined*. Without it a device token
 * would be a key to every roll in the database, which is exactly what 07 §25
 * rules out ("Device token must not ... enumerate unrelated Rolls").
 *
 * The composite primary key makes joining twice a no-op rather than a duplicate.
 */
export const rollDevices = pgTable(
  'roll_devices',
  {
    rollId: text('roll_id')
      .notNull()
      .references(() => rolls.id),
    deviceId: text('device_id')
      .notNull()
      .references(() => devices.id),
    joinedAt: timestamp('joined_at', { withTimezone: true }).notNull().defaultNow(),
    /**
     * The host removed this camera from THIS roll. While set, the camera is
     * refused on the roll's device routes and the join code does not bring it
     * back; only the host's "allow again" clears it. A camera that created the
     * roll has no row until it is removed or sends a heartbeat, so removal
     * writes one.
     */
    removedAt: timestamp('removed_at', { withTimezone: true }),
    /**
     * The camera's last heartbeat (`POST /api/device/rolls/:rollId/heartbeat`),
     * and the queue depth it reported with it.
     *
     * The dashboard's question is "is the camera offline, or is nobody
     * shooting?", and before this there was nothing on the roll that could tell
     * the two apart — a roll with no new captures for ten minutes looks the same
     * either way. The heartbeat is the camera saying it is still there; the
     * three counters are what it still owes the server.
     *
     * All nullable, and they stay null for a device that has joined a roll and
     * never sent one. That is the honest reading: "never heard from" is not
     * "0 pending, last seen at the epoch", and a dashboard has to be able to say
     * so. Overwritten in place rather than appended to a log — the host needs
     * the current state of the camera, not its history, and one row per device
     * per roll cannot grow.
     */
    lastSeenAt: timestamp('last_seen_at', { withTimezone: true }),
    queuePending: integer('queue_pending'),
    queueUploading: integer('queue_uploading'),
    queueFailed: integer('queue_failed'),
    /** What the camera thinks of *this* server: unknown|reachable|unreachable. */
    serverState: text('server_state'),
    firmwareVersion: text('firmware_version'),
    /**
     * The camera's upload queue is halted — it stopped trying because this
     * server refused its credential (401/403). The ROLL screen calls it
     * UPLOAD PAUSED, and it is the one camera state that never clears itself:
     * nothing will upload until a person re-provisions the device.
     *
     * Three-valued on purpose, and the third value is the reason it is nullable
     * rather than `notNull().default(false)`. NULL means the camera did not say,
     * which is what any firmware predating this field does; `false` means it
     * said its queue is running. A default of `false` would have made every
     * older camera claim a healthy queue it has no opinion about.
     */
    uploadPaused: boolean('upload_paused'),
    /**
     * The launch shade this camera wears since its last start: a row of the
     * firmware's K_LAUNCH tables (acid, red, cream, black), sent as `launch` in
     * the heartbeat (#335). The roll's guest pages draw themselves in the row of
     * the camera heard from last. NULL: the camera did not say.
     */
    launchShade: integer('launch_shade'),
  },
  (t) => [
    primaryKey({ columns: [t.rollId, t.deviceId] }),
    /**
     * The composite primary key is ordered `(roll_id, device_id)`, which serves
     * "is this device in this roll?" but not "which rolls has this device
     * joined?" — the second is what `GET /api/device/rolls/current` asks, and a
     * leading-column mismatch makes it a scan of every join row in the table.
     */
    index('roll_devices_device').on(t.deviceId),
  ],
);

export const captures = pgTable(
  'captures',
  {
    id: text('id').primaryKey(), // 'cap_' + nanoid
    captureUuid: text('capture_uuid').notNull(), // device-generated (05§9)
    rollId: text('roll_id')
      .notNull()
      .references(() => rolls.id),
    deviceId: text('device_id')
      .notNull()
      .references(() => devices.id),
    mode: text('mode').notNull(), // wiggle|quad|single — extensible (03§12)
    look: text('look'),
    capturedAt: timestamp('captured_at', { withTimezone: true }).notNull(),
    frameCount: integer('frame_count').notNull(),
    resolution: text('resolution').notNull(),
    // The three skews are distinct measurements and are never conflated (04§14);
    // an unmeasured one is `null` plus `unavailableReason`, never a missing key.
    timing: jsonb('timing').$type<NonNullable<Capture['timing']>>(),
    /**
     * Capture-time provenance (audit #59): the device's serial/hardware as
     * they were at the shutter press, plus every field the firmware sent
     * beyond the typed kino.capture surface (exposure, flash, firmware
     * versions, calibration version — the contract's `meta`). The schema is
     * passthrough by design; this is where the passthrough remainder lands
     * instead of being silently dropped.
     */
    provenance: jsonb('provenance').$type<Record<string, unknown>>(),
    /**
     * The host's playback choice for this capture (audit #59): fps 5–15,
     * loop/direction in the KDP vocabulary. Deliberately NOT inside
     * provenance — provenance records what the device reported at the
     * shutter press and never changes; this is a host preference that can
     * be edited afterwards. Null means "the renderer's defaults".
     */
    playback: jsonb('playback').$type<CapturePlayback>(),
    status: text('status').notNull().default('created'),
    visible: boolean('visible').notNull().default(true),
    deletedAt: timestamp('deleted_at', { withTimezone: true }), // trash grace (03§11)
    createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
  },
  (t) => [
    uniqueIndex('captures_roll_uuid').on(t.rollId, t.captureUuid), // idempotency anchor
    index('captures_roll_created').on(t.rollId, t.createdAt), // counts, recap windows
    index('captures_roll_captured').on(t.rollId, t.capturedAt), // feed pagination (captured_at, id)
    // The daily trash purge selects expired rows oldest first; partial, so only
    // the trash is indexed.
    index('captures_trash_deleted_at')
      .on(t.deletedAt)
      .where(sql`${t.deletedAt} is not null`),
  ],
);

export const assets = pgTable(
  'assets',
  {
    id: text('id').primaryKey(), // 'asset_' + nanoid
    captureId: text('capture_id')
      .notNull()
      .references(() => captures.id),
    role: text('role').notNull(), // ASSET_ROLES from @kino/schemas
    frameIndex: integer('frame_index'), // for original-frame
    mime: text('mime').notNull(),
    width: integer('width'),
    height: integer('height'),
    bytes: bigint('bytes', { mode: 'number' }),
    sha256: text('sha256'),
    objectKey: text('object_key').notNull().unique(), // rolls/<rollId>/captures/<capId>/... (05§6)
    /**
     * `pending` on insert, `ready` once the upload is verified, `failed` when
     * something gave up on it.
     *
     * Only two of those have a writer today. `pending` is the insert default
     * (`upsertAsset`, and the worker's own derived rows) and `ready` is written
     * by `finishUpload` after the stored object's sha256 and length have both
     * been checked. `failed` has none — nothing in the API or the worker ever
     * writes it — but it is not dead vocabulary: `nextCaptureStatus` reads it as
     * the thing that makes a capture `partial` rather than `ready`, which is
     * what `partial` exists for, so the day an upload is written off it is the
     * value to write.
     *
     * The comment here used to say `uploading|failed`. `uploading` has never
     * existed in any writer or reader — a row is `pending` for exactly the
     * period that word describes — and a reader who trusted this comment would
     * have looked for a state the platform does not have.
     */
    status: text('status').notNull().default('pending'),
    /**
     * Producer identity for derived assets (audit #59): which job, which
     * renderer, which settings. Retuning a render constant is invisible in
     * the bytes; this is where it becomes visible in the data. Null on
     * device-uploaded originals — the capture row's provenance covers those.
     */
    producer: jsonb('producer').$type<Record<string, unknown>>(),
    producedAt: timestamp('produced_at', { withTimezone: true }),
    createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
  },
  (t) => [
    /**
     * NULLS NOT DISTINCT is the whole point, not a detail. PostgreSQL treats
     * NULLs as distinct in a unique index by default, and `frame_index` is NULL
     * for every derived role (thumb, wiggle-webp, metadata, ...) — i.e. for most
     * assets. Without this, re-running a render would happily insert a second
     * `thumb` row for the same capture and the 05§9 idempotency contract would
     * cover only `original-frame`.
     *
     * It has to be a table CONSTRAINT rather than `uniqueIndex(...)`: drizzle
     * exposes `nullsNotDistinct()` only on `unique()`. PostgreSQL still backs
     * the constraint with an index of this name, so `ON CONFLICT` inference and
     * the error's `constraint_name` are unchanged.
     */
    unique('assets_capture_role_frame')
      .on(t.captureId, t.role, t.frameIndex)
      .nullsNotDistinct(),
  ],
);

export const uploadSessions = pgTable(
  'upload_sessions',
  {
    id: text('id').primaryKey(), // 'up_' + nanoid
    assetId: text('asset_id')
      .notNull()
      .references(() => assets.id),
    s3UploadId: text('s3_upload_id'), // S3 multipart upload id
    bytesExpected: bigint('bytes_expected', { mode: 'number' }).notNull(),
    sha256Expected: text('sha256_expected').notNull(),
    partsReceived: integer('parts_received').notNull().default(0),
    status: text('status').notNull().default('open'), // open|complete|aborted|failed
    idempotencyKey: text('idempotency_key').notNull().unique(), // <captureUuid>:<role>:<frameIndex> (05§9)
    createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
  },
  (t) => [
    // The FK check on `delete from assets` and the purge's delete by asset
    // seq-scanned the table once per purged capture without it.
    index('upload_sessions_asset').on(t.assetId),
    // The stale-upload reaper: open sessions older than 24 h, oldest first.
    index('upload_sessions_status_created').on(t.status, t.createdAt),
  ],
);

export const uploadParts = pgTable(
  'upload_parts',
  {
    uploadId: text('upload_id')
      .notNull()
      .references(() => uploadSessions.id),
    partNo: integer('part_no').notNull(),
    bytes: integer('bytes').notNull(),
    etag: text('etag').notNull(),
  },
  (t) => [uniqueIndex('upload_parts_pk').on(t.uploadId, t.partNo)],
);

export const reactions = pgTable(
  'reactions',
  {
    id: text('id').primaryKey(),
    captureId: text('capture_id')
      .notNull()
      .references(() => captures.id),
    guestId: text('guest_id').notNull(), // ephemeral cookie id (03§18)
    kind: text('kind').notNull().default('heart'),
    createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
  },
  (t) => [uniqueIndex('reactions_unique').on(t.captureId, t.guestId, t.kind)],
);

export const firmwareReleases = pgTable(
  'firmware_releases',
  {
    id: text('id').primaryKey(),
    release: text('release').notNull(),
    channel: text('channel').notNull().default('stable'), // stable|beta|dev (05§15)
    compatibleHardware: jsonb('compatible_hardware')
      .$type<FirmwareManifest['compatibleHardware']>()
      .notNull(), // string[]
    protocolMin: integer('protocol_min').notNull(),
    protocolMax: integer('protocol_max').notNull(),
    manifest: jsonb('manifest').$type<FirmwareManifest>().notNull(), // kino.firmware-manifest document
    notes: text('notes'),
    publishedAt: timestamp('published_at', { withTimezone: true }).notNull().defaultNow(),
  },
  (t) => [uniqueIndex('firmware_release_channel').on(t.release, t.channel)],
);

export const auditEvents = pgTable('audit_events', {
  id: text('id').primaryKey(),
  rollId: text('roll_id').references(() => rolls.id),
  actor: text('actor').notNull(), // 'host' | 'device:<id>' | 'system'
  action: text('action').notNull(), // 'capture.hidden', 'roll.closed', ...
  target: text('target'),
  at: timestamp('at', { withTimezone: true }).notNull().defaultNow(),
});

export const processingEvents = pgTable(
  'processing_events',
  {
    id: text('id').primaryKey(),
    captureId: text('capture_id')
      .notNull()
      .references(() => captures.id),
    job: text('job').notNull(), // 'render-wiggle-webp', ...
    /**
     * `queued|running|done|failed|superseded|abandoned`.
     *
     * The first four are one attempt's lifecycle. The last two are Task 23's,
     * and both are written by the worker: `abandoned` when a job runs out of
     * attempts (`markJobAbandoned`) — the verdict that lets a capture settle as
     * `partial` instead of sitting in `processing` for the rest of time — and
     * `superseded` on the retired `queued` row it replaces, which is how the
     * partial unique index below is freed without a live enqueue ever being
     * mistaken for one.
     *
     * All six are ranked by `latestJobStatuses` in `src/uploads/uploads.ts`, so
     * a status missing from this comment is a status a reader of the schema
     * cannot account for in the log.
     */
    status: text('status').notNull(),
    error: text('error'),
    at: timestamp('at', { withTimezone: true }).notNull().defaultNow(),
  },
  (t) => [
    /**
     * A **partial** unique index, and the `where` is the whole point.
     *
     * This table is an event *log*: Task 22 records a job's progress as
     * `queued` → `running` → `done`/`failed`, so a plain unique on
     * `(capture_id, job)` would make the second row of any job's own lifecycle
     * impossible. Restricting it to `status = 'queued'` keeps the log open while
     * making the one thing that must not duplicate — the enqueue itself —
     * impossible to duplicate.
     *
     * It is what lets `enqueueProcessingJobs` insert and let the index decide
     * rather than SELECT-then-insert, which two concurrent capture-completes
     * would both walk straight through.
     */
    uniqueIndex('processing_events_capture_job_queued')
      .on(t.captureId, t.job)
      .where(sql`${t.status} = 'queued'`),
    /**
     * The read half of the same table. `latestJobStatuses` is a `DISTINCT ON
     * (job)` over one capture's rows ordered `job, at desc`, and it runs on
     * every unsettled capture of every feed page and every dashboard render —
     * so this is the index that keeps convergence proportional to one capture's
     * log instead of to the whole platform's.
     *
     * The column order is the query's `ORDER BY`, `at` descending included:
     * matching it is what lets PostgreSQL walk the index once and stop at the
     * first row per job rather than sorting the capture's whole history.
     */
    index('processing_events_capture_job_at').on(t.captureId, t.job, desc(t.at)),
    // The metrics scrape counts failures; a failed row is rare, so this stays small.
    index('processing_events_failures')
      .on(t.status)
      .where(sql`${t.status} in ('failed', 'abandoned')`),
  ],
);

/**
 * Roll-scoped export jobs (03 §25) — the state behind `{status, url?}`.
 *
 * ## Why this is not `processing_events`
 *
 * `processing_events.capture_id` is NOT NULL and its dedupe index is keyed on
 * `(capture_id, job)`. A roll export belongs to no capture, so it cannot have a
 * row there without either loosening that column — which would make every
 * capture-scoped consumer of the table handle a null it can never encounter —
 * or inventing a placeholder capture, which is worse. The two tables answer
 * different questions and the keys say so: one is "how is this capture's
 * pipeline doing", this one is "where is the host's ZIP".
 *
 * The row **is** the jobId the host polls. There is no separate handle: the
 * primary key names the row, names the BullMQ job (through
 * `exportJobKey`), and names the object (`exports/<id>.zip`), so a host holding
 * one id can be answered without a lookup table between the three.
 */
export const exportJobs = pgTable(
  'export_jobs',
  {
    id: text('id').primaryKey(), // 'exp_' + nanoid — the jobId the host polls
    rollId: text('roll_id')
      .notNull()
      .references(() => rolls.id),
    status: text('status').notNull().default('queued'), // queued|running|done|failed
    error: text('error'),
    createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
    finishedAt: timestamp('finished_at', { withTimezone: true }),
  },
  (t) => [
    /**
     * One live export per roll, enforced by the database rather than by the
     * route.
     *
     * A roll export is the heaviest job in the platform — every original frame
     * of every capture, zipped — and the host UI's natural failure mode is a
     * button pressed three times because nothing visibly happened. Without this
     * index that is three full exports. With it, the second press is refused by
     * the index and the route hands back the id of the export already running.
     *
     * Partial, on `queued` **and** `running`: a job that has started is still in
     * flight, and finishing one must leave the roll free to export again — a
     * host who adds photos after closing the roll needs a second ZIP.
     */
    uniqueIndex('export_jobs_roll_live')
      .on(t.rollId)
      .where(sql`${t.status} in ('queued', 'running')`),
  ],
);

/**
 * Roll-scoped recap renders (03 §21) — the state behind a host's "make me a
 * recap", and the row whose id names the MP4.
 *
 * ## Why this is not `export_jobs`
 *
 * The two look alike — a roll id, a status, one live job per roll — and reusing
 * `export_jobs` with a `kind` column was the first thing tried. It cannot be made
 * honest:
 *
 * 1. **`export_jobs_roll_live` is keyed on `roll_id` alone.** A recap sharing that
 *    table would mean a host who is exporting cannot also be rendering a recap,
 *    and the second request would be refused by an index whose stated rule is
 *    "one live *export* per roll". They are unrelated units of work over the same
 *    roll; nothing about either says the other must wait.
 * 2. **`readExportJob(rollId, jobId)` would find a recap row.** `GET
 *    /api/host/rolls/:rollId/export/:jobId` then presigns `exports/<jobId>.zip` —
 *    a key a recap never writes — so a recap id polled against the export route
 *    would answer `{status:'done'}` with no url, forever, with nothing to explain
 *    why. Filtering by kind inside that reader would fix the symptom by adding a
 *    discriminator every existing caller has to remember.
 *
 * A separate table needs neither: a recap id is not an export id, so the export
 * route cannot see one, and the live-job rule is per kind because the tables are.
 *
 * The row **is** the jobId, exactly as `export_jobs`' is: the primary key names
 * the row, the BullMQ job, and the object (`recap/<id>.mp4`).
 */
export const recapJobs = pgTable(
  'recap_jobs',
  {
    id: text('id').primaryKey(), // 'rcp_' + nanoid — names the row, the job and the MP4
    rollId: text('roll_id')
      .notNull()
      .references(() => rolls.id),
    status: text('status').notNull().default('queued'), // queued|running|done|failed
    error: text('error'),
    createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
    finishedAt: timestamp('finished_at', { withTimezone: true }),
  },
  (t) => [
    /**
     * One live recap per roll, for the same reason `export_jobs` has one: the
     * render is minutes of ffmpeg over every capture in the roll, and a host
     * pressing the button three times must not spend three of them.
     */
    uniqueIndex('recap_jobs_roll_live')
      .on(t.rollId)
      .where(sql`${t.status} in ('queued', 'running')`),
  ],
);
