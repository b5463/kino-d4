import type { CaptureSummary, MediaListRequest, MediaListResponse } from '@kino/kdp';

/** The one call a card index walk makes. */
export interface CardIndexReader {
  mediaList(req?: MediaListRequest): Promise<MediaListResponse>;
}

export interface CardIndex {
  items: CaptureSummary[];
  /** The card total the camera reported on the first page. Null when no page was read. */
  total: number | null;
}

/**
 * Read the card's index page by page. The wire contract never assumes the
 * whole card fits in one response, so this follows the cursor until the card
 * is covered, `cap` rows are held, or `alive` says the reader has gone.
 */
export async function readCardIndex(
  dev: CardIndexReader,
  opts: { limit: number; cap: number; alive?: () => boolean },
): Promise<CardIndex> {
  const items: CaptureSummary[] = [];
  let total: number | null = null;
  let cursor: number | null = 0;
  while (cursor !== null && (opts.alive?.() ?? true)) {
    const chunk: MediaListResponse = await dev.mediaList({ cursor, limit: opts.limit });
    if (total === null) total = chunk.total ?? null;
    items.push(...chunk.items);
    cursor = chunk.hasMore ? (chunk.nextCursor ?? null) : null;
    if (items.length >= opts.cap) break;
  }
  return { items, total };
}

/**
 * One run at a time. A call during a run does not start a second one: it is
 * folded into a single follow-up run with `combine`, and gets that run's
 * promise. A burst of capture events used to start one card walk each, all
 * on the same serial link, and the last to finish won.
 */
export function singleFlight<A>(run: (arg: A) => Promise<void>, combine: (queued: A, next: A) => A): (arg: A) => Promise<void> {
  let active: Promise<void> | null = null;
  let queued: { arg: A; done: Promise<void>; resolve: () => void } | null = null;

  const start = (arg: A): Promise<void> => {
    const current = run(arg)
      .catch(() => {
        // `run` reports its own failures; the queue must still drain.
      })
      .then(() => {
        active = null;
        const next = queued;
        queued = null;
        if (next) void start(next.arg).then(next.resolve);
      });
    active = current;
    return current;
  };

  return (arg) => {
    if (!active) return start(arg);
    if (queued) {
      queued.arg = combine(queued.arg, arg);
      return queued.done;
    }
    let resolve!: () => void;
    const done = new Promise<void>((r) => {
      resolve = r;
    });
    queued = { arg, done, resolve };
    return done;
  };
}
