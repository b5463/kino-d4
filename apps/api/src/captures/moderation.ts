import { and, eq, isNotNull, isNull, ne, sql } from 'drizzle-orm';
import { TRASH_GRACE_DAYS, TRASH_GRACE_MS } from '@kino/schemas';
import type { KinoDatabase } from '../plugins/db';
import type { HostCapture } from '../auth/plugins';
import { auditRows } from '../rolls/rolls';
import { convergeCaptureStatus, type ConvergeFailureLog } from '../uploads/uploads';
// Type-only, and it has to stay that way: `feed.ts` imports `purgeAfter` from
// here at runtime, so a value import in this direction would close the cycle.
import type { HostCaptureView } from './feed';
import { assets, auditEvents, captures } from '../db/schema';

/**
 * The two moderation verbs of 03 §11, and the difference between them.
 *
 *   hide   — `visible = false`. The capture leaves the guest feed immediately
 *            and the bytes are **retained**. Reversible, and the reverse costs
 *            nothing.
 *   delete — `deleted_at = now()`. Destructive, but not yet: the row and its
 *            objects survive `TRASH_GRACE_DAYS` so a host who deleted the wrong
 *            photo at a party can get it back the next morning. Task 25's purge
 *            job is what finally removes the bytes.
 *   restore — `deleted_at = NULL`. What makes the grace period mean anything:
 *            without it the trash is a countdown with no way out, and "get it
 *            back the next morning" was not actually a thing the API offered.
 *
 * `visible` and `deleted_at` are separate columns and every verb here touches
 * exactly one of them. That is what lets a restore return a capture as the host
 * had it rather than as the delete found it.
 *
 * Both live here rather than in the route file because "what a guest may see" has
 * exactly one definition (`guestVisible` in `feed.ts` reads the same two columns)
 * and the grace period has exactly one owner in `@kino/schemas`, shared with the
 * purge worker rather than re-declared on either side.
 */

/**
 * Seven days (03 §11).
 *
 * The unit is days, not hours, because the mistake this protects against is
 * noticed the *next day* — a host moderating at 1 a.m. finds out at breakfast
 * that the photo was fine. Anything short enough to expire overnight would make
 * the trash decorative.
 */
export { TRASH_GRACE_DAYS, TRASH_GRACE_MS };

/** When a trashed capture becomes the purge job's to destroy. */
export function purgeAfter(deletedAt: Date): Date {
  return new Date(deletedAt.getTime() + TRASH_GRACE_MS);
}

/** The host's view of a moderated capture — the moderation state and nothing else. */
export interface ModerationView {
  captureId: string;
  visible: boolean;
  deletedAt: Date | null;
  /** Null while the capture is not in the trash. */
  purgeAfter: Date | null;
}

export function moderationView(capture: HostCapture): ModerationView {
  return {
    captureId: capture.id,
    visible: capture.visible,
    deletedAt: capture.deletedAt,
    purgeAfter: capture.deletedAt === null ? null : purgeAfter(capture.deletedAt),
  };
}

/**
 * One capture, in the same shape `GET /api/host/rolls/:rollId/captures` gives
 * each row.
 *
 * It exists because the dashboard had no way to read one capture. Patching a
 * single photo's playback meant re-walking the host list until the id turned up
 * — 36 pages on a 1,800-capture roll to refresh one tile — and every one of
 * those pages cost a keyset query, a convergence pass and an asset join over
 * fifty captures the caller had already thrown away.
 *
 * The shape is `HostCaptureView` verbatim, so a client can drop the answer
 * straight back into the list it came from. What it does *not* share with the
 * list is the paging machinery: there is no cursor, no `limit + 1`, no ordering
 * — one id, one row — so the two readers agree on the item and have nothing else
 * to keep in step. The pieces that do carry rules are borrowed rather than
 * restated: `convergeCaptureStatus` settles the status the same way the feed's
 * pass does, and `purgeAfter` above is the one definition of the grace period.
 *
 * `rollId` is part of the WHERE rather than checked afterwards, for the same
 * reason `readCaptureDetail` puts it there: a capture id from another roll must
 * be indistinguishable from one that does not exist. The host preHandler already
 * derives the roll from the capture, so this cannot fail in practice — which is
 * exactly when a guard is worth keeping, because the day the auth layer is
 * refactored it is the only thing still holding.
 *
 * Nothing is filtered out. The host sees hidden and trashed captures and every
 * asset role including `metadata`; this is the host's own record of the roll,
 * and the audience filters in `feed.ts` are about guests.
 */
export async function readHostCapture(
  db: KinoDatabase,
  rollId: string,
  captureId: string,
  onConvergeFailure?: ConvergeFailureLog,
): Promise<HostCaptureView | null> {
  const [row] = await db
    .select({
      id: captures.id,
      mode: captures.mode,
      look: captures.look,
      capturedAt: captures.capturedAt,
      createdAt: captures.createdAt,
      frameCount: captures.frameCount,
      resolution: captures.resolution,
      status: captures.status,
      playback: captures.playback,
      visible: captures.visible,
      deletedAt: captures.deletedAt,
    })
    .from(captures)
    .where(and(eq(captures.id, captureId), eq(captures.rollId, rollId)))
    .limit(1);
  if (row === undefined) return null;

  const status = await convergeCaptureStatus(db, row.id, row.status, onConvergeFailure);

  // Only `ready` assets are named, the same rule the feed applies: a pending row
  // is a key with no bytes at it, so its id would only ever 409.
  const assetRows = await db
    .select({
      assetId: assets.id,
      role: assets.role,
      frameIndex: assets.frameIndex,
      width: assets.width,
      height: assets.height,
    })
    .from(assets)
    .where(and(eq(assets.captureId, row.id), eq(assets.status, 'ready')))
    // Deterministic order, so a client diffing two responses sees no churn.
    // NULLS FIRST is load-bearing now that a role can hold a capture-level row
    // AND one per camera: PostgreSQL sorts NULLs LAST by default, so the plain
    // `orderBy` handed a client CAM 1's `thumb` as the first one with that role
    // — and every feed tile picks its poster with `find(role === 'thumb')`.
    // The capture-level row comes first, which is what that reads as.
    .orderBy(assets.role, sql`${assets.frameIndex} ASC NULLS FIRST`);

  return {
    captureId: row.id,
    mode: row.mode,
    look: row.look,
    capturedAt: row.capturedAt,
    createdAt: row.createdAt,
    frameCount: row.frameCount,
    resolution: row.resolution,
    status,
    playback: row.playback ?? null,
    assets: assetRows,
    visible: row.visible,
    deletedAt: row.deletedAt,
    purgeAfter: row.deletedAt === null ? null : purgeAfter(row.deletedAt),
  };
}

/** The columns an UPDATE returns, matching `HostCapture` so the two cannot drift. */
const moderationColumns = {
  id: captures.id,
  rollId: captures.rollId,
  visible: captures.visible,
  deletedAt: captures.deletedAt,
};

/**
 * What a moderation write produced: the new state, and whether anything moved.
 *
 * `changed` is what the route keys the audit row and the SSE event on. Hiding an
 * already-hidden capture is a normal thing for a client to do — a retry, a second
 * tap, two host tabs open — and answering 200 while writing a second audit row
 * would make the trail record something that did not happen. The same reasoning
 * as `applyPatch` in `host-rolls.ts`.
 *
 * **The test that decides is the WHERE clause, not a comparison in JavaScript.**
 * The preHandler's read is a snapshot taken one round trip earlier, so two
 * concurrent requests both see the old state and both pass any guard based on it
 * — duplicate audit row, duplicate event, and for delete a `deleted_at`
 * overwritten with the later timestamp. That is not a rare interleaving: a client
 * timeout does not cancel the in-flight request, so the retry races the original
 * by construction. Making the predicate part of the UPDATE lets PostgreSQL's row
 * lock decide, and "no row came back" is then the honest definition of "somebody
 * else already did this".
 */
export interface ModerationResult {
  capture: HostCapture;
  changed: boolean;
}

/**
 * The capture's state as the database currently has it.
 *
 * Read only on the no-op path, where the snapshot the preHandler carries may be a
 * round trip out of date — the whole point of losing that race is that somebody
 * else's write is the one to report. Falls back to the snapshot if the row is
 * gone, which nothing in V1 can do (purge is Task 25's and hard-deletes captures
 * only after the grace period).
 */
async function currentState(db: KinoDatabase, capture: HostCapture): Promise<HostCapture> {
  const [row] = await db
    .select(moderationColumns)
    .from(captures)
    .where(eq(captures.id, capture.id))
    .limit(1);
  return row ?? capture;
}

/**
 * Sets `visible`, with the audit row in the same transaction.
 *
 * `ne(visible)` in the WHERE is the concurrency guard described above. `rollId` is
 * there too, even though the preHandler established the pair: it costs nothing and
 * means no future refactor of the auth layer can turn this into an update of a
 * capture in a roll the caller does not hold.
 */
export async function setCaptureVisible(
  db: KinoDatabase,
  capture: HostCapture,
  visible: boolean,
): Promise<ModerationResult> {
  const updated = await db.transaction(async (tx) => {
    const [row] = await tx
      .update(captures)
      .set({ visible })
      .where(
        and(
          eq(captures.id, capture.id),
          eq(captures.rollId, capture.rollId),
          ne(captures.visible, visible),
        ),
      )
      .returning(moderationColumns);
    // Already in the requested state, by this request or by one that beat it.
    // No audit row and no event, and the transaction commits having done nothing.
    if (row === undefined) return null;

    await tx.insert(auditEvents).values(
      auditRows([
        {
          rollId: capture.rollId,
          actor: 'host',
          action: visible ? 'capture.unhidden' : 'capture.hidden',
          // The capture id, not a destroyed value: a moderation entry that did
          // not name its capture would record that *something* was hidden.
          target: capture.id,
        },
      ]),
    );
    return row;
  });

  if (updated === null) return { capture: await currentState(db, capture), changed: false };
  return { capture: updated, changed: true };
}

/**
 * Moves a capture to the trash.
 *
 * `visible` is deliberately left alone. The two flags mean different things and
 * a restore (Task 25) has to be able to put the capture back exactly as the host
 * had it — collapsing delete into "hide and mark" would silently unhide anything
 * that was hidden before it was deleted.
 *
 * `isNull(deleted_at)` in the WHERE keeps the **original** timestamp: re-deleting
 * must not quietly extend the grace period, and the guard has to be in the
 * statement rather than in a pre-check because the client that retries on a
 * timeout is racing its own first attempt.
 */
export async function trashCapture(
  db: KinoDatabase,
  capture: HostCapture,
): Promise<ModerationResult> {
  const updated = await db.transaction(async (tx) => {
    const [row] = await tx
      .update(captures)
      .set({ deletedAt: new Date() })
      .where(
        and(
          eq(captures.id, capture.id),
          eq(captures.rollId, capture.rollId),
          isNull(captures.deletedAt),
        ),
      )
      .returning(moderationColumns);
    if (row === undefined) return null;

    await tx.insert(auditEvents).values(
      auditRows([
        {
          rollId: capture.rollId,
          actor: 'host',
          action: 'capture.deleted',
          target: capture.id,
        },
      ]),
    );
    return row;
  });

  if (updated === null) return { capture: await currentState(db, capture), changed: false };
  return { capture: updated, changed: true };
}

/**
 * Takes a capture back out of the trash — the other half of `trashCapture`.
 *
 * `visible` is deliberately left alone here too, and that is the whole reason
 * the two flags were kept separate in the first place: a capture that was hidden
 * before it was deleted comes back hidden, which is how the host left it. A
 * restore that also unhid would publish a photo the host had already taken down.
 *
 * `isNotNull(deleted_at)` in the WHERE is the same concurrency guard the delete
 * uses, in the same direction: two restores of one capture write one audit row
 * and announce once, because PostgreSQL's row lock decides which one found a row
 * to update rather than a comparison made a round trip earlier.
 *
 * Nothing here brings bytes back. It does not have to: the purge job destroys
 * objects only after `TRASH_GRACE_DAYS`, so every capture this can reach still
 * has its assets in storage exactly where they were.
 */
export async function restoreCapture(
  db: KinoDatabase,
  capture: HostCapture,
): Promise<ModerationResult> {
  const updated = await db.transaction(async (tx) => {
    const [row] = await tx
      .update(captures)
      .set({ deletedAt: null })
      .where(
        and(
          eq(captures.id, capture.id),
          eq(captures.rollId, capture.rollId),
          isNotNull(captures.deletedAt),
        ),
      )
      .returning(moderationColumns);
    if (row === undefined) return null;

    await tx.insert(auditEvents).values(
      auditRows([
        {
          rollId: capture.rollId,
          actor: 'host',
          action: 'capture.restored',
          target: capture.id,
        },
      ]),
    );
    return row;
  });

  if (updated === null) return { capture: await currentState(db, capture), changed: false };
  return { capture: updated, changed: true };
}

/** Audit rows per insert: 2,000 x 5 binds, well under the 65,535 limit. */
const AUDIT_INSERT_CHUNK = 2_000;

/**
 * Moves EVERY capture of a roll to the trash — `POST /api/host/rolls/:rollId/clear`.
 *
 * The same write as `trashCapture`, once per row, in one statement: `deleted_at
 * = now()` where it is still null, `visible` left alone, so the purge job finds
 * these rows exactly as it finds a single delete's and a restore could put each
 * one back as the host had it. `isNull(deleted_at)` in the WHERE is what makes a
 * second call clear 0 and leave every earlier timestamp — and grace period —
 * where it was.
 *
 * One audit row per capture (`capture.deleted`, target = the id), because the
 * purge trail is per capture and a clear must not leave 2,000 purges with no
 * delete before them; plus one `roll.cleared` row saying it was one action.
 * Returns the ids that moved, so the route can say how many and announce
 * nothing when the answer is none.
 */
export async function trashRollCaptures(db: KinoDatabase, rollId: string): Promise<string[]> {
  return db.transaction(async (tx) => {
    const rows = await tx
      .update(captures)
      .set({ deletedAt: new Date() })
      .where(and(eq(captures.rollId, rollId), isNull(captures.deletedAt)))
      .returning({ id: captures.id });
    if (rows.length === 0) return [];

    const audit = auditRows([
      ...rows.map((row) => ({
        rollId,
        actor: 'host',
        action: 'capture.deleted' as const,
        target: row.id,
      })),
      { rollId, actor: 'host', action: 'roll.cleared', target: null },
    ]);
    // In slices: one insert of every row is 5 binds per capture, and above
    // about 13,000 captures that passed PostgreSQL's 65,535-bind limit, so a
    // big roll could never be cleared.
    for (let start = 0; start < audit.length; start += AUDIT_INSERT_CHUNK) {
      await tx.insert(auditEvents).values(audit.slice(start, start + AUDIT_INSERT_CHUNK));
    }
    return rows.map((row) => row.id);
  });
}
