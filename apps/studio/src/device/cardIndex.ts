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
 *
 * A full card is a minute of pages (993 rows measured 51 s on KD4-D121BC):
 * `onPage` is handed the rows so far after every page, so a list can fill as
 * it is read. `until` ends the walk on the page it answers true for; a reader
 * that only wants what is new stops at the first row it already has.
 */
export async function readCardIndex(
  dev: CardIndexReader,
  opts: {
    limit: number;
    cap: number;
    alive?: () => boolean;
    onPage?: (items: CaptureSummary[], total: number | null) => void;
    until?: (page: CaptureSummary[]) => boolean;
  },
): Promise<CardIndex> {
  const items: CaptureSummary[] = [];
  let total: number | null = null;
  let cursor: number | null = 0;
  while (cursor !== null && (opts.alive?.() ?? true)) {
    const chunk: MediaListResponse = await dev.mediaList({ cursor, limit: opts.limit });
    if (total === null) total = chunk.total ?? null;
    items.push(...chunk.items);
    cursor = chunk.hasMore ? (chunk.nextCursor ?? null) : null;
    opts.onPage?.(items, total);
    if (items.length >= opts.cap || opts.until?.(chunk.items)) break;
  }
  return { items, total };
}

/**
 * The head of the card index, read again until `want` is on it.
 *
 * KINO reports a shot (EVT_CAPTURE) before its gallery task has filed it in
 * the card index: a list read on the event is one shot behind (KD4-D121BC,
 * firmware 0.4.83). `want` is the shot's folder name, `captureUuid` on the
 * event. Without it this is one read. After `tries` reads the page is handed
 * over as it is.
 */
export async function readNewest(
  dev: CardIndexReader,
  opts: { limit: number; want?: string | null; alive?: () => boolean; tries?: number; waitMs?: number },
): Promise<CaptureSummary[]> {
  const tries = opts.tries ?? 6;
  for (let attempt = 1; ; attempt++) {
    const page = await dev.mediaList({ cursor: 0, limit: opts.limit });
    const here = !opts.want || page.items.some((item) => item.id === opts.want);
    if (here || attempt >= tries || !(opts.alive?.() ?? true)) return page.items;
    await new Promise((resolve) => setTimeout(resolve, opts.waitMs ?? 1200));
  }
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
