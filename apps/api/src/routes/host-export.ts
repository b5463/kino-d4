import { GetObjectCommand } from '@aws-sdk/client-s3';
import { eq } from 'drizzle-orm';
import type { FastifyInstance, FastifyPluginAsync, FastifyReply, FastifyRequest } from 'fastify';
import { z } from 'zod';
import { publicRollColumns, rollOf, type PublicRollRow } from '../auth/plugins';
import { rolls } from '../db/schema';
import {
  EXPORT_JOB_NAME,
  claimExportJob,
  estimateRollExport,
  exportDownloadName,
  exportLinkValid,
  exportJobKey,
  exportObjectExists,
  exportObjectKey,
  latestExportJob,
  readExportJob,
  reusableExportJob,
  signExportUrl,
  signedExportContentUrl,
  type ExportJobRow,
} from '../exports/exports';
import { submitJob } from '../queue/producer';
import { fail, invalidBody } from './errors';
import {
  hostExportDownloadRateLimit,
  hostExportEstimateRateLimit,
  hostExportRateLimit,
  hostReadRateLimit,
} from '../plugins/rateLimits';

/**
 * Host downloads of a whole roll (03 §25).
 *
 * "Large exports as background jobs with expiring links" is the whole design, and
 * the reason is arithmetic: a roll is every original frame of every capture, so a
 * 300-capture party is four gigabytes. There is no version of that which is a
 * request/response, so the POST records a job and returns its id and the GET
 * answers `{status, url?}` until the ZIP exists. Where that url points is the
 * deployment's business: a presigned storage link where storage is reachable,
 * and `/content` on this API where it is not.
 *
 * Neither route touches `downloadsEnabled`. That flag governs what **guests** may
 * download (03 §25); the host is the person who set it, and a host who turned
 * guest downloads off has not thereby locked themselves out of their own photos.
 */

function paramOf(request: FastifyRequest, name: string): string {
  const params: unknown = request.params;
  if (typeof params !== 'object' || params === null) return '';
  const value = (params as Record<string, unknown>)[name];
  return typeof value === 'string' ? value : '';
}

/**
 * The roll's current host-token hash, which a signed download link is bound
 * to. Read here rather than carried on `request.roll`, which by design never
 * holds it (`PublicRollRow`).
 */
async function hostGeneration(app: FastifyInstance, rollId: string): Promise<string> {
  const [row] = await app.db
    .select({ hostTokenHash: rolls.hostTokenHash })
    .from(rolls)
    .where(eq(rolls.id, rollId))
    .limit(1);
  // The roll was resolved by the preHandler a moment ago; a roll deleted in
  // between gets a link that verifies against nothing.
  return row?.hostTokenHash ?? '';
}

/** `fresh: true` builds a new ZIP even when a finished one still fits the roll. */
const startBody = z.object({ fresh: z.boolean().optional() }).strict();

interface ExportView {
  jobId: string;
  status: string;
  createdAt: Date;
  finishedAt: Date | null;
  /** Present only for a finished job whose ZIP is still stored. */
  url?: string;
}

/**
 * One job as the host is told about it. A `done` job gets a download link:
 * presigned storage where the browser can reach storage, a signed link to
 * `/content` on this API where it cannot (`OBJECT_DELIVERY=proxy`). Both can be
 * followed by the browser itself, so the ZIP streams to disk.
 */
async function exportView(
  app: FastifyInstance,
  roll: PublicRollRow,
  job: ExportJobRow,
): Promise<ExportView> {
  const view: ExportView = {
    jobId: job.id,
    status: job.status,
    createdAt: job.createdAt,
    finishedAt: job.finishedAt,
  };
  if (job.status !== 'done') return view;

  const key = exportObjectKey(roll.id, job.id);
  if (!(await exportObjectExists(app.s3, app.config.S3_BUCKET, key))) {
    // `done` with no object: the handler finished the row and lost the upload,
    // or the purge removed the ZIP. Signing anyway would hand the host a link
    // that 404s with nothing to explain it, so the link is withheld.
    app.log.error({ rollId: roll.id, jobId: job.id, key }, 'export job is done but its object is missing');
    return view;
  }

  view.url =
    app.config.OBJECT_DELIVERY === 'proxy'
      ? signedExportContentUrl(
          app.config.COOKIE_SECRET,
          app.config.PUBLIC_BASE_URL,
          roll.id,
          job.id,
          await hostGeneration(app, roll.id),
        )
      : await signExportUrl(
          app.s3,
          app.config.S3_BUCKET,
          key,
          exportDownloadName(roll.slug, job.finishedAt ?? job.createdAt),
        );
  return view;
}

export const hostExportRoutes: FastifyPluginAsync = async (app) => {
  const hostOnly = app.requireHost('rollId') as unknown as (
    this: FastifyInstance,
    request: FastifyRequest,
    reply: FastifyReply,
  ) => Promise<unknown>;

  /**
   * Who may fetch the ZIP: the host (bearer or cookie), or anyone holding a
   * signed link the poll route made in the last ten minutes. The link carries
   * its own authorisation because a browser download sends no header.
   *
   * Not marked as a host-scoped handler, because it also admits the signed
   * link; it still lives under `/api/host/` with the routes it belongs to.
   */
  const hostOrSignedLink = async (request: FastifyRequest, reply: FastifyReply): Promise<unknown> => {
    const query = (request.query ?? {}) as Record<string, unknown>;
    const { expires, signature } = query;
    if (typeof signature !== 'string' || typeof expires !== 'string') {
      return hostOnly.call(app, request, reply);
    }

    const rollId = paramOf(request, 'rollId');
    const jobId = paramOf(request, 'jobId');
    const [row] = await app.db
      .select({ ...publicRollColumns, hostTokenHash: rolls.hostTokenHash })
      .from(rolls)
      .where(eq(rolls.id, rollId))
      .limit(1);
    // The signature covers the roll's current host-token hash, so a link made
    // before the host link was replaced fails here like an expired one.
    if (
      row === undefined ||
      !exportLinkValid(app.config.COOKIE_SECRET, rollId, jobId, expires, signature, row.hostTokenHash)
    ) {
      return fail(
        reply,
        403,
        'EXPORT_LINK_EXPIRED',
        'this download link has expired; press Download ZIP again',
      );
    }
    const { hostTokenHash: _generation, ...roll } = row;
    request.roll = roll;
    return undefined;
  };

  app.post(
    '/api/host/rolls/:rollId/export',
    { preHandler: app.requireHost('rollId'), config: hostExportRateLimit },
    async (request, reply) => {
      const parsed = startBody.safeParse(request.body ?? {});
      if (!parsed.success) return invalidBody(reply, parsed.error);
      const roll = rollOf(request);

      // A finished ZIP that still matches the roll is handed back instead of
      // built again: "get all photos" pressed twice is one export, not two.
      if (parsed.data.fresh !== true) {
        const ready = await reusableExportJob(app.db, roll.id);
        if (
          ready !== undefined &&
          (await exportObjectExists(app.s3, app.config.S3_BUCKET, exportObjectKey(roll.id, ready.id)))
        ) {
          reply.header('location', `/api/host/rolls/${roll.id}/export/${ready.id}`);
          return reply.code(200).send({ jobId: ready.id, reused: true });
        }
      }

      const jobId = await claimExportJob(app.db, roll.id);

      // Submitted on **every** call, including one that joined an export already
      // in flight. BullMQ keeps one job per id and `exportJobKey` is derived from
      // the row's own id, so re-submitting a job that still exists is a no-op —
      // and re-submitting one that does *not* is the recovery path for the case
      // where the row was committed and the add failed.
      //
      // The failure propagates: the host gets a 500 to retry rather than a jobId
      // for a job nobody will pick up.
      await submitJob(app.processingQueue(), EXPORT_JOB_NAME, {
        rollId: roll.id,
        jobKey: exportJobKey(jobId),
      });

      // 202, not 201: nothing was created that the host can fetch yet. The Location
      // header is the polling route, so a client needs no URL template of its own.
      reply.header('location', `/api/host/rolls/${roll.id}/export/${jobId}`);
      return reply.code(202).send({ jobId, reused: false });
    },
  );

  /**
   * The roll's newest export, whatever state it is in. The dashboard reads it
   * on load, so a host who closed the tab mid-export comes back to the same
   * job and a finished ZIP is offered without building another.
   */
  app.get(
    '/api/host/rolls/:rollId/export',
    { preHandler: app.requireHost('rollId'), config: hostReadRateLimit },
    async (request, reply) => {
      const roll = rollOf(request);
      const job = await latestExportJob(app.db, roll.id);
      if (job === undefined) {
        return fail(reply, 404, 'EXPORT_JOB_NOT_FOUND', 'this roll has no export yet');
      }
      reply.header('cache-control', 'no-store');
      return exportView(app, roll, job);
    },
  );

  app.get(
    '/api/host/rolls/:rollId/export/:jobId',
    { preHandler: app.requireHost('rollId'), config: hostReadRateLimit },
    async (request, reply) => {
      const roll = rollOf(request);
      const job = await readExportJob(app.db, roll.id, paramOf(request, 'jobId'));
      // A job of another roll and a job that never existed get one answer. The
      // roll id is part of the query, so this route cannot be an oracle for
      // exports the caller has no business knowing about.
      if (job === undefined) {
        return fail(reply, 404, 'EXPORT_JOB_NOT_FOUND', 'no such export job for this roll');
      }
      // The body can carry a link that authorises a download.
      reply.header('cache-control', 'no-store');
      return exportView(app, roll, job);
    },
  );

  /**
   * The ZIP itself, streamed through the API.
   *
   * Authorised by the host's credential or by the signed link the poll route
   * hands out (`hostOrSignedLink` above).
   *
   * The bytes come from `app.s3` — the API's own credentials against the
   * internal endpoint — so the host's browser never has to reach storage. Same
   * shape as `GET /api/assets/:assetId/content` in proxy mode: read the object,
   * copy its length and type onto the reply, hand Fastify the body stream. The
   * stream is not buffered, so a 4 GB export costs this process a socket rather
   * than 4 GB of heap.
   *
   * Registered whatever `OBJECT_DELIVERY` says. A route that exists only in one
   * mode is a route nobody exercises in development, and it costs nothing to
   * leave reachable — the poll route decides which URL a host is *given*.
   *
   * No range support, matching every other object route here. A ZIP is fetched
   * whole by a browser's download manager, and half of a central directory is
   * not a smaller archive.
   */
  app.get(
    '/api/host/rolls/:rollId/export/:jobId/content',
    // The only route here that streams gigabytes; six a minute per host token,
    // or per address for a signed link. See `RATE_LIMITS.hostExportDownload`.
    { preHandler: hostOrSignedLink, config: hostExportDownloadRateLimit },
    async (request, reply) => {
      const roll = rollOf(request);
      const job = await readExportJob(app.db, roll.id, paramOf(request, 'jobId'));
      // A job of another roll and one that never existed get one answer, the
      // same way the poll route above answers.
      if (job === undefined) {
        return fail(reply, 404, 'EXPORT_JOB_NOT_FOUND', 'no such export job for this roll');
      }
      if (job.status !== 'done') {
        // 409, not 404: the job is real and the caller may poll. Same reasoning
        // as `ASSET_NOT_READY` — the request is fine, the state refuses.
        return fail(reply, 409, 'EXPORT_NOT_READY', `this export is ${job.status}`);
      }

      const key = exportObjectKey(roll.id, job.id);
      let object;
      try {
        object = await app.s3.send(
          new GetObjectCommand({ Bucket: app.config.S3_BUCKET, Key: key }),
        );
      } catch (err) {
        // `done` with no object: the handler finished the row and lost the
        // upload, or something removed the ZIP. The poll route logs the same
        // condition and withholds the link; a host who kept an old link lands
        // here instead, and 404 is the truth about the file.
        app.log.error({ err, rollId: roll.id, jobId: job.id, key }, 'export object is missing');
        return fail(reply, 404, 'EXPORT_OBJECT_MISSING', 'this export’s ZIP is no longer stored');
      }

      // The export is the host's own roll and nothing shared caches it.
      reply.header('cache-control', 'private, no-store');
      reply.header('content-type', object.ContentType ?? 'application/zip');
      reply.header(
        'content-disposition',
        `attachment; filename="${exportDownloadName(roll.slug, job.finishedAt ?? job.createdAt)}"`,
      );
      // Without a length the reply is chunked and the browser's download shows
      // no progress bar on a file that takes minutes.
      if (object.ContentLength !== undefined) reply.header('content-length', object.ContentLength);
      if (object.ETag !== undefined) reply.header('etag', object.ETag);
      return reply.send(object.Body);
    },
  );

  /**
   * What the ZIP would weigh (`{files, bytes}`), so the dashboard can say
   * "≈17 GB, 9,400 files" before the host presses the button.
   *
   * A static path segment under `/export/`, which find-my-way matches ahead of
   * the `:jobId` route above — `estimate` is not a job id and cannot become one
   * (`newId('exp')` prefixes every one of them).
   *
   * Deliberately not part of the dashboard payload: the dashboard is polled and
   * this is an aggregate over every asset of the roll, so folding it in would
   * put a growing scan on the request that must stay cheap. Metered for the same
   * reason — keeping the scan off the polled route and then leaving it unmetered
   * gives the cost straight back. See `RATE_LIMITS.hostExportEstimate`.
   */
  app.get(
    '/api/host/rolls/:rollId/export/estimate',
    { preHandler: app.requireHost('rollId'), config: hostExportEstimateRateLimit },
    async (request) => estimateRollExport(app.db, rollOf(request).id),
  );
};
