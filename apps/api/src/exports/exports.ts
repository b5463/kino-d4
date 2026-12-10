import { createHmac, hkdfSync } from 'node:crypto';
import { and, desc, eq, gt, inArray, isNull, sql } from 'drizzle-orm';
import { GetObjectCommand, HeadObjectCommand, type S3Client } from '@aws-sdk/client-s3';
import { getSignedUrl } from '@aws-sdk/s3-request-presigner';
import type { KinoDatabase } from '../plugins/db';
import { newId } from '../ids';
import { auditRows } from '../rolls/rolls';
import { rollDerivedKey } from '../uploads/objectKeys';
import { assets, auditEvents, captures, exportJobs } from '../db/schema';
import { InternalError } from '../routes/errors';
import { timingSafeHexEqual } from '../auth/tokens';

/**
 * The host's "download everything" (03 §25), as state rather than as a request.
 *
 * A full roll export is minutes of work on gigabytes of originals, so the route
 * cannot answer it inline: it records a row, hands BullMQ a job, and returns the
 * row's id. Everything the polling route later needs — is it done, where would
 * the ZIP be — is derived from that one id, which is why this module exists
 * instead of the three facts living in three files.
 *
 * The handler that actually builds the ZIP is Task 25's. This side of the
 * contract is: `export_jobs.status` moves `queued` → `running` → `done`/`failed`,
 * and a `done` job has written `exportObjectKey(rollId, jobId)`.
 */

/** The BullMQ job name. Verbatim from `JOB_NAMES` in `uploads/uploads.ts`. */
export const EXPORT_JOB_NAME = 'export-roll';

/** The statuses that mean "this export has not finished one way or the other". */
export const EXPORT_LIVE_STATUSES = ['queued', 'running'] as const;

/**
 * The asset status the ZIP actually contains, mirrored from `writeZip`'s own
 * WHERE. A `pending` row is a key with no bytes at it, so it is neither zipped
 * nor estimated.
 */
const EXPORTED_ASSET_STATUS = 'ready';

/**
 * 24 hours (03 §25, "expiring links").
 *
 * Long enough that a host who starts a 4 GB download on hotel wifi, gives up,
 * and retries after breakfast is still holding a valid link — the whole point of
 * doing this asynchronously is that the host is not sitting and waiting. Short
 * enough that a link pasted into a group chat stops working the next day.
 *
 * This is deliberately far longer than `ASSET_URL_TTL_SECONDS` (60 s), and the
 * reason the two differ is what each link *is*: an asset URL is fetched
 * immediately by an `<img>` the server just authorized, while an export URL is
 * handed to a human to click when convenient.
 */
export const EXPORT_URL_TTL_SECONDS = 24 * 60 * 60;

/**
 * `rolls/<rollId>/derived/exports/<jobId>.zip`.
 *
 * Derived from the ids rather than stored in the row on purpose: a stored key
 * and a computed key are two answers to one question, and the day they disagree
 * the ZIP is unreachable with nothing to say why.
 */
export function exportObjectKey(rollId: string, jobId: string): string {
  return rollDerivedKey(rollId, `exports/${jobId}.zip`);
}

/**
 * The queue's name for this unit of work.
 *
 * Same `<id>:<jobName>` shape as `jobKeyFor(captureId, job)`, with the export
 * job's own id in the id position — a roll export has no capture to key on, and
 * keying on the *roll* would make two consecutive exports of one roll collide in
 * BullMQ, which is not what the one-live-export rule means. The row is what
 * bounds concurrency; the jobKey only has to be unique.
 *
 * Task 25's handler recovers the row id from `jobKey.split(':')[0]`; `rollId`
 * travels in the payload beside it.
 */
export function exportJobKey(jobId: string): string {
  return `${jobId}:${EXPORT_JOB_NAME}`;
}

export interface ExportJobRow {
  id: string;
  rollId: string;
  status: string;
  createdAt: Date;
  /** Null until the job settles; the download name prefers it when it is set. */
  finishedAt: Date | null;
}

const exportJobColumns = {
  id: exportJobs.id,
  rollId: exportJobs.rollId,
  status: exportJobs.status,
  createdAt: exportJobs.createdAt,
  finishedAt: exportJobs.finishedAt,
};

/**
 * `kino-roll-7F3K9Q-2026-09-06.zip` — what the host's browser saves the file as.
 *
 * The slug and a date rather than the jobId: a host who exports the same roll
 * twice in a week ends up with two files in one Downloads folder, and
 * `exp_9c1f...zip` next to `exp_2b70...zip` says nothing about which party
 * either one is. The date is the export's own, not today's, so re-downloading a
 * link from yesterday still names yesterday.
 *
 * ISO date, not a locale format: it sorts, and it has no separator that any
 * filesystem objects to.
 */
export function exportDownloadName(slug: string, at: Date): string {
  return `kino-roll-${slug}-${at.toISOString().slice(0, 10)}.zip`;
}

/**
 * The proxied download URL, for deployments where storage is not reachable from
 * the host's browser.
 *
 * `signExportUrl` presigns against `S3_ENDPOINT`, which in production is the
 * internal Compose hostname `object-storage:9000` with no published port — so
 * the link it produces resolves nowhere outside the Docker network and Download
 * ZIP fails on a DNS error. Every other asset path already honours
 * `OBJECT_DELIVERY` (see `assets.ts` and `firmware.ts`); this is the export's
 * half of the same switch.
 *
 * Absolute, built from `PUBLIC_BASE_URL`, for the same reason the firmware
 * manifest's download links are: the host may be reading this response from a
 * different origin than the API's, and a relative path would send it to the
 * wrong one.
 */
export function exportContentUrl(publicBaseUrl: string, rollId: string, jobId: string): string {
  const base = publicBaseUrl.replace(/\/+$/, '');
  return `${base}/api/host/rolls/${rollId}/export/${jobId}/content`;
}

/**
 * How long a signed download link may be used to START a download: ten minutes.
 *
 * The link is made when the host presses Download, and the browser follows it
 * at once, so ten minutes is slack for a slow phone and not a sharing window.
 * A download already running is not cut: the check is at the first byte.
 */
export const EXPORT_LINK_TTL_SECONDS = 10 * 60;

/**
 * The export link's own HMAC key, derived from the cookie secret with
 * HKDF-SHA256 (fixed salt, info `kino-export-link-v1`).
 *
 * Not `HMAC(COOKIE_SECRET, "kino-export-link-v1")`: @fastify/cookie signs a
 * cookie value as `HMAC-SHA256(COOKIE_SECRET, value)`, so that key was exactly
 * the cookie signature of the string `kino-export-link-v1`, and anyone shown
 * such a signed cookie would hold the link key. HKDF output is not a value the
 * cookie signer ever produces. Computed once per secret.
 */
const EXPORT_LINK_SALT = Buffer.from('kino-roll-api/export-link/salt/v1');
let derivedFor: string | undefined;
let derivedKey: Buffer | undefined;
function exportLinkKey(secret: string): Buffer {
  if (derivedFor !== secret || derivedKey === undefined) {
    derivedKey = Buffer.from(hkdfSync('sha256', secret, EXPORT_LINK_SALT, 'kino-export-link-v1', 32));
    derivedFor = secret;
  }
  return derivedKey;
}

/**
 * `hostGeneration` is the roll's current host-token hash. Replacing the host
 * link changes it, so every download link signed before the replacement stops
 * verifying: a link copied out of a dead session does not outlive it.
 */
function exportLinkSignature(
  secret: string,
  rollId: string,
  jobId: string,
  expires: number,
  hostGeneration: string,
): string {
  return createHmac('sha256', exportLinkKey(secret))
    .update(`${rollId}\n${jobId}\n${String(expires)}\n${hostGeneration}`)
    .digest('hex');
}

/**
 * The proxied download URL with its own authorisation in the query.
 *
 * A browser's download manager sends no `Authorization` header, so the old
 * link could only be fetched by page script, which then held the whole ZIP in
 * memory before saving it: a 4 GB roll failed on a phone. This link names one
 * job of one roll, expires in `EXPORT_LINK_TTL_SECONDS`, and lets the browser
 * stream the file straight to disk.
 */
export function signedExportContentUrl(
  secret: string,
  publicBaseUrl: string,
  rollId: string,
  jobId: string,
  hostGeneration: string,
  now: Date = new Date(),
): string {
  const expires = Math.floor(now.getTime() / 1000) + EXPORT_LINK_TTL_SECONDS;
  const signature = exportLinkSignature(secret, rollId, jobId, expires, hostGeneration);
  return `${exportContentUrl(publicBaseUrl, rollId, jobId)}?expires=${String(expires)}&signature=${signature}`;
}

/** Whether `expires`/`signature` authorise this job's download right now. */
export function exportLinkValid(
  secret: string,
  rollId: string,
  jobId: string,
  expires: string,
  signature: string,
  hostGeneration: string,
  now: Date = new Date(),
): boolean {
  if (!/^\d{1,12}$/.test(expires) || !/^[0-9a-f]{64}$/.test(signature)) return false;
  const until = Number(expires);
  if (until * 1000 < now.getTime()) return false;
  return timingSafeHexEqual(signature, exportLinkSignature(secret, rollId, jobId, until, hostGeneration));
}

/** A finished ZIP is offered again for this long before a press builds a new one. */
export const EXPORT_REUSE_HOURS = 24;

/** The audit actions that change which photographs a ZIP would hold. */
const EXPORT_STALE_ACTIONS = [
  'capture.deleted',
  'capture.restored',
  'roll.cleared',
  'roll.retention-expired',
] as const;

/**
 * The newest finished export of a roll that still describes the roll, or
 * undefined.
 *
 * "Still describes" is: made in the last `EXPORT_REUSE_HOURS`, no capture
 * added to the roll since it was requested, and nothing trashed or restored
 * since. Hiding does not count, because the ZIP holds hidden photographs too.
 * The caller checks that the object is still stored.
 */
export async function reusableExportJob(
  db: KinoDatabase,
  rollId: string,
): Promise<ExportJobRow | undefined> {
  const [job] = await db
    .select(exportJobColumns)
    .from(exportJobs)
    .where(
      and(
        eq(exportJobs.rollId, rollId),
        eq(exportJobs.status, 'done'),
        gt(exportJobs.createdAt, sql`now() - (${EXPORT_REUSE_HOURS} * interval '1 hour')`),
      ),
    )
    .orderBy(desc(exportJobs.createdAt))
    .limit(1);
  if (job === undefined) return undefined;

  const [newer] = await db
    .select({ id: captures.id })
    .from(captures)
    .where(and(eq(captures.rollId, rollId), gt(captures.createdAt, job.createdAt)))
    .limit(1);
  if (newer !== undefined) return undefined;

  const [moved] = await db
    .select({ id: auditEvents.id })
    .from(auditEvents)
    .where(
      and(
        eq(auditEvents.rollId, rollId),
        inArray(auditEvents.action, [...EXPORT_STALE_ACTIONS]),
        gt(auditEvents.at, job.createdAt),
      ),
    )
    .limit(1);
  return moved === undefined ? job : undefined;
}

/** The newest export job of a roll in any state, or undefined when there is none. */
export async function latestExportJob(
  db: KinoDatabase,
  rollId: string,
): Promise<ExportJobRow | undefined> {
  const [job] = await db
    .select(exportJobColumns)
    .from(exportJobs)
    .where(eq(exportJobs.rollId, rollId))
    .orderBy(desc(exportJobs.createdAt))
    .limit(1);
  return job;
}

/**
 * Two attempts, because the retry covers exactly one race: the insert loses to
 * `export_jobs_roll_live`, and the job that won it finishes before this call can
 * read it, leaving nothing to join. That window is one round trip wide and
 * cannot repeat indefinitely — a third attempt would only be superstition.
 */
const CLAIM_ATTEMPTS = 2;

/**
 * Records a queued export for a roll, or reports the one already in flight.
 *
 * Insert-and-let-the-index-decide, the same shape as `enqueueProcessingJobs`:
 * a SELECT-then-insert would let two hosts (or two taps of one button) both find
 * nothing and both insert, and the index is the only thing that can actually
 * refuse the second one.
 *
 * The audit row is written in the same transaction as the job row. A trail that
 * can lose entries when a later statement fails reads as authoritative while
 * being incomplete, which is worse than having none.
 *
 * The caller cannot tell a fresh claim from a joined one, and does not need to:
 * submitting is idempotent under the job's own id, so "did I create this row" is
 * not a question the queue side has to answer. Deliberately so — a caller that
 * only submitted its *own* claims would leave a `queued` row unqueued forever
 * once one submit had failed.
 */
export async function claimExportJob(db: KinoDatabase, rollId: string): Promise<string> {
  for (let attempt = 0; attempt < CLAIM_ATTEMPTS; attempt += 1) {
    const jobId = newId('exp');

    const claimed = await db.transaction(async (tx) => {
      const [row] = await tx
        .insert(exportJobs)
        .values({ id: jobId, rollId, status: 'queued' })
        // Bare, with no inference target: the index is partial, so naming it
        // would mean repeating its predicate here — a second copy of the rule
        // that could drift from the schema's.
        .onConflictDoNothing()
        .returning({ id: exportJobs.id });
      if (row === undefined) return null;

      await tx
        .insert(auditEvents)
        .values(
          auditRows([
            { rollId, actor: 'host', action: 'roll.exported', target: row.id },
          ]),
        );
      return row.id;
    });

    if (claimed !== null) return claimed;

    const [live] = await db
      .select({ id: exportJobs.id })
      .from(exportJobs)
      .where(
        and(eq(exportJobs.rollId, rollId), inArray(exportJobs.status, [...EXPORT_LIVE_STATUSES])),
      )
      .limit(1);
    if (live !== undefined) return live.id;
  }

  // The roll id goes to the log, not to the host: this is a 500, and its
  // message is a string the caller reads.
  throw new InternalError(`could not claim an export job in ${CLAIM_ATTEMPTS} attempts`, {
    rollId,
  });
}

/**
 * One export job of one roll.
 *
 * `rollId` is part of the WHERE, not checked afterwards: a job id from another
 * roll must be indistinguishable from one that never existed, and the only way
 * to guarantee that is for the query to be unable to return it.
 */
export async function readExportJob(
  db: KinoDatabase,
  rollId: string,
  jobId: string,
): Promise<ExportJobRow | undefined> {
  const [row] = await db
    .select(exportJobColumns)
    .from(exportJobs)
    .where(and(eq(exportJobs.id, jobId), eq(exportJobs.rollId, rollId)))
    .limit(1);
  return row;
}

/**
 * Whether the ZIP is actually at the key.
 *
 * A HEAD before every signature, because a signed URL to a missing object is a
 * link that 404s from storage — the host cannot tell that from a broken service,
 * and the status field would be claiming the file exists. Signing is cheap and
 * local; one HEAD to make the claim true is the right trade.
 */
export async function exportObjectExists(
  s3: S3Client,
  bucket: string,
  key: string,
): Promise<boolean> {
  try {
    await s3.send(new HeadObjectCommand({ Bucket: bucket, Key: key }));
    return true;
  } catch {
    // 404 and 403-on-missing both mean "nothing to sign". Distinguishing them
    // would change nothing about the answer this function gives.
    return false;
  }
}

/** What the ZIP would weigh, before anybody presses the button. */
export interface ExportEstimate {
  files: number;
  bytes: number;
}

/**
 * How big this roll's export would be.
 *
 * The host was asked to start a job whose size was invisible until it finished:
 * a 300-capture party is four gigabytes, and nothing on the dashboard said so
 * before the download began. This is the number that lets the UI say "≈17 GB,
 * 9,400 files" first.
 *
 * The predicate is the export worker's, restated in one aggregate rather than
 * re-derived: `loadRollCaptures(rollId, {includeHidden: true})` takes every
 * capture whose `deleted_at` is null — hidden included, because the ZIP is the
 * host's own copy of the roll — and `writeZip` adds every `ready` asset of each.
 * Anything else here would produce a figure that does not describe the file the
 * host actually gets.
 *
 * One aggregate, no rows loaded. The whole point of an estimate is that it is
 * cheaper than the thing it estimates, and a roll with 9,400 assets would
 * otherwise cost 9,400 rows across the wire to add up numbers PostgreSQL is
 * holding already. `bytes` is nullable on the row — the column is filled at
 * upload completion — so a null sums to nothing rather than to NaN, and the
 * count still names the file.
 */
export async function estimateRollExport(
  db: KinoDatabase,
  rollId: string,
): Promise<ExportEstimate> {
  const [row] = await db
    .select({
      files: sql<string>`count(*)`,
      bytes: sql<string>`coalesce(sum(${assets.bytes}), 0)`,
    })
    .from(assets)
    .innerJoin(captures, eq(captures.id, assets.captureId))
    .where(
      and(
        eq(captures.rollId, rollId),
        isNull(captures.deletedAt),
        eq(assets.status, EXPORTED_ASSET_STATUS),
      ),
    );

  // `count` and `sum` come back as strings from node-postgres: bigint does not
  // fit a JS number in general, and the driver refuses to guess. A roll's byte
  // total does fit (Number.MAX_SAFE_INTEGER is 9 PB), so the conversion is safe
  // here and would not be for an arbitrary bigint column.
  return { files: Number(row?.files ?? 0), bytes: Number(row?.bytes ?? 0) };
}

/** A 24 h GET link to a ZIP that has already been confirmed present. */
export async function signExportUrl(
  s3: S3Client,
  bucket: string,
  key: string,
  /** The name the browser saves it under; the object key's own name otherwise. */
  filename?: string,
): Promise<string> {
  const command = new GetObjectCommand({
    Bucket: bucket,
    Key: key,
    // Storage answers with this header, so following the link is a download
    // with a readable name, the same as the proxied route.
    ...(filename === undefined
      ? {}
      : { ResponseContentDisposition: `attachment; filename="${filename}"` }),
  });
  return getSignedUrl(s3, command, { expiresIn: EXPORT_URL_TTL_SECONDS });
}
