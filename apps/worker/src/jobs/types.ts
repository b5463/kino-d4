import type { Readable } from 'node:stream';
import type { S3Client } from '@aws-sdk/client-s3';
import type { Redis } from 'ioredis';
import type { PostgresJsDatabase } from 'drizzle-orm/postgres-js';
import type * as schema from '../db/schema';

/**
 * The job vocabulary (03 §19), and the context a handler is allowed to touch.
 *
 * Every name here is one the *platform* understands; Task 22 ships no handler
 * for any of them. Tasks 23–25 register the real ones against these names, and
 * the queue is what guarantees a name with no handler fails loudly rather than
 * disappearing.
 */
export const JOB_NAMES = [
  'generate-thumbnail',
  'generate-gallery-still',
  'render-wiggle-webp',
  'render-wiggle-mp4',
  'render-gif',
  'render-contact-sheet',
  'render-social-formats',
  'extract-metadata',
  'generate-recap',
  'ai-enhance',
  'export-roll',
  'purge-trash',
] as const;

export type JobName = (typeof JOB_NAMES)[number];

const NAMES: ReadonlySet<string> = new Set(JOB_NAMES);

/**
 * Whether a string off the wire is a job this build knows.
 *
 * A queue outlives a deploy: a job added by a newer API can be read by an older
 * worker, so the name has to be *checked* rather than cast.
 */
export function isJobName(value: string): value is JobName {
  return NAMES.has(value);
}

/**
 * What a job carries. Ids only — never a copy of the capture document, which
 * would be a second, staler version of a row the handler can read itself.
 *
 * `jobKey` is the BullMQ `jobId`, which is what makes re-enqueueing a no-op
 * (03 §19). It is on the payload as well as on the job so a handler can log the
 * identity it is running under without reaching for BullMQ's own types.
 */
export interface JobPayload {
  captureId?: string;
  rollId?: string;
  jobKey: string;
}

/** `<captureId>:<jobName>` — one unit of work per capture per job. */
export function jobKeyFor(captureId: string, job: JobName): string {
  return `${captureId}:${job}`;
}

/*
 * There is deliberately no `rollJobKeyFor` here.
 *
 * The three-part `<rollId>:<jobName>:<exportId>` key one used to build had no
 * callers and was wrong in a way that would have failed at run time, not at
 * compile time: a roll-scoped job reads its **row** id out of the first segment
 * (`jobRowIdOf` in `roll.ts`), and `claimExportRow` matches on
 * `(id = <that>, roll_id = <payload.rollId>)`. A key that led with the ROLL id
 * would match zero rows and throw `MissingExportJobError` on every export.
 *
 * The shape the API actually builds is `<rowId>:<jobName>` — `exportJobKey` —
 * which is the same two-part shape as `jobKeyFor` and already separates two
 * exports of one roll, because the row id is per export. See the note on
 * `jobRowIdOf` for why the row id is in the key rather than in a second
 * payload field.
 */

/**
 * Bytes a handler may hand to `putDerived`.
 *
 * A stream is deliberately not accepted: S3 needs a known `ContentLength` for
 * one, and every derivative Tasks 23–25 produce (a thumbnail, a still, a webp,
 * an MP4 read back off disk) is already a buffer or a file. Accepting a stream
 * would mean either buffering it here — the thing the caller was trying to
 * avoid — or a second, differently-failing code path.
 */
export type DerivedBody = Buffer | Uint8Array;

export type WorkerDatabase = PostgresJsDatabase<typeof schema>;

/**
 * The handle inside `db.transaction(async (tx) => …)`.
 *
 * Derived from `WorkerDatabase` rather than imported from drizzle's internals,
 * because the concrete type is `PgTransaction` over four generic parameters
 * this workspace has no other reason to name — and a hand-written version would
 * drift from the database's the first time drizzle changes one of them.
 */
export type WorkerTransaction = Parameters<Parameters<WorkerDatabase['transaction']>[0]>[0];

/**
 * Everything a handler is given, and the boundary of what it can do.
 *
 * The intended way bytes leave a handler is `putDerived`, which cannot address
 * anything under `original/` (01 §7). `s3` is here because reading is
 * unrestricted — a handler must be able to fetch the frames it works on — and
 * because it is a whole client, the immutability rule is enforced in its
 * middleware (`guardOriginalWrites`) rather than by asking handler authors to
 * remember it: every write command through `ctx.s3`, `putDerived` included, is
 * refused if its key lands under `original/`.
 *
 * ## `ctx.db` is the same class of hole, and is not closed
 *
 * A handler can write any row it likes — including an `assets` row whose
 * `object_key` points at an original, or an update that retells an existing
 * asset's story. No middleware can distinguish a legitimate derivative row from
 * a lie, so this one is a documented rule rather than a mechanism: **a handler
 * inserts asset rows for what it actually produced through `putDerived`, and
 * touches no row belonging to an `original-frame`.** If that ever needs
 * enforcing, it belongs in the database — a trigger or a narrower grant — not
 * in a wrapper a handler can decline to use.
 */
export interface JobCtx {
  db: WorkerDatabase;
  s3: S3Client;
  redis: Redis;
  /**
   * The media bucket every key here addresses.
   *
   * On the context because three jobs now send a command `ctx` has no method
   * for — the retention purge deletes a roll's expired ZIPs and MP4s, the
   * upload reaper aborts a multipart, and `publishDerived` removes the object a
   * derivative just superseded — and every one of them needs the bucket name
   * that `putDerived` closes over. Not a capability: `ctx.s3` could already send
   * those commands, and `guardOriginalWrites` is still the thing that decides
   * which keys they may name.
   */
  bucket: string;
  /**
   * The stored object's body as a stream.
   *
   * `Promise<Readable>` rather than the plan's bare `Readable`: fetching an
   * object is a round trip, and a synchronous signature could only be honoured
   * by buffering it first.
   */
  getObject(key: string): Promise<Readable>;
  /** Writes a derivative and returns the key it landed on. */
  putDerived(
    rollId: string,
    captureId: string,
    name: string,
    body: DerivedBody,
    mime: string,
  ): Promise<string>;
  /**
   * Writes a roll-scoped derivative — `rolls/<rollId>/derived/<name>` — **from a
   * file on disk**, and returns the key it landed on.
   *
   * Separate from `putDerived` rather than an optional `captureId`, because the two
   * produce different keys and a caller that passed the wrong one would get a file
   * nothing looks for. Task 25's recap and roll export are the only outputs that
   * belong to a roll instead of a capture; both go through here, and both ride the
   * same `guardOriginalWrites` middleware, which is what stops a `name` of
   * `../captures/x/original/cam-01.jpg` from being anything but a refusal.
   *
   * A path rather than a `DerivedBody`, and this is the one place that difference
   * matters. `putDerived` takes bytes because every capture derivative is at most a
   * few megabytes; a roll export is *every original frame of every capture*, so a
   * 300-capture party is gigabytes and Node's Buffer ceiling (~2 GiB) is a real
   * one. Both callers already have their artifact on disk — ffmpeg needs a seekable
   * output for `+faststart`, and the ZIP is written incrementally — so streaming it
   * up from there costs nothing and removes the ceiling. The size is `stat`ed
   * rather than counted, which is also what gives S3 the `ContentLength` the
   * comment on `DerivedBody` says a stream cannot provide.
   */
  putRollDerivedFile(rollId: string, name: string, path: string, mime: string): Promise<string>;
  /**
   * The stored object's size, or `null` when there is no object at the key.
   *
   * A HEAD, exposed because "is the file actually there" is a question two jobs
   * have to answer before they claim to be finished — the export before it moves
   * its row to `done`, and the recap before it does the same. A read, so the guard
   * has nothing to say about it.
   */
  statObject(key: string): Promise<number | null>;
}

export type JobHandler = (payload: JobPayload, ctx: JobCtx) => Promise<void>;
