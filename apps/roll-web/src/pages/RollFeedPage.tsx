import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { useLaunchShade } from '../state/launch';
import { useWindowVirtualizer } from '@tanstack/react-virtual';
import {
  apiFailureMessage,
  isNoRollError,
  PinRequiredError,
  rollApi,
  type RollView,
} from '../api/client';
import { CaptureTile } from '../components/CaptureTile';
import { LoadFailure } from '../components/LoadFailure';
import { OfflineBanner } from '../components/OfflineBanner';
import { RollInfo } from '../components/RollInfo';
import { GuestBar, rollLabel, SiteFooter } from '../components/SiteHeader';
import { TimeIndexDialog } from '../components/TimeIndexDialog';
import {
  CLOCK_ROW_PX,
  DAY_ROW_PX,
  indexSize,
  markGranularity,
  rowEstimate,
  streamItems,
  TILE_GAP_PX,
  timeIndex,
} from '../feed/stream';
import { tileSources } from '../feed/tileSources';
import { useColumnCount } from '../hooks/useColumnCount';
import { useHideOnScroll } from '../hooks/useHideOnScroll';
import { useLiveFeed } from '../hooks/useLiveFeed';
import { useLoadMoreAtEnd } from '../hooks/useLoadMoreAtEnd';
import { useOnline } from '../hooks/useOnline';
import { useRollFeed } from '../hooks/useRollFeed';
import { absoluteUrl, setRouteMeta } from '../meta';
import { rememberRoll } from '../state/lastRoll';
import { toggleReaction, usePicks } from '../state/picks';
import { useTopPicks } from '../hooks/useTopPicks';
import { rankedItems } from '../feed/stream';
import { NoRollPage } from './NotFoundPage';
import { PinGate } from './PinGate';
import { RollClosed, RollStateBanner, rollAcceptsUploads } from './RollClosed';

// The pieces this page was split into, still importable from here.
export { clockMark } from '../clock';
export { camerasPresent, CaptureTile, FrameMark } from '../components/CaptureTile';
export {
  indexSize,
  markGranularity,
  rowEstimate,
  streamItems,
  timeIndex,
  type DayMark,
  type HourMark,
  type StreamItem,
} from '../feed/stream';
export { TILE_SIZES, tileSources } from '../feed/tileSources';
export { COLUMN_BREAKPOINTS } from '../hooks/useColumnCount';

export interface RollFeedPageProps {
  slug: string;
}

/**
 * A mark in the stream — a day or a clock — and, when there is more than one
 * hour loaded, the handle that opens the time index.
 *
 * It is a button only when there is somewhere to go. A control that opens an
 * empty list is worse than no control, and on a roll with one hour in it there
 * is nothing to jump between.
 */
function Mark({
  className,
  label,
  canJump,
  onJump,
}: {
  className: string;
  label: string;
  canJump: boolean;
  onJump: () => void;
}) {
  const inner = (
    <>
      <i aria-hidden="true" />
      <span>{label}</span>
    </>
  );
  if (!canJump) return <div className={className}>{inner}</div>;
  return (
    <button type="button" className={className} aria-label={`${label} — jump to another time`} onClick={onJump}>
      {inner}
      <span className="k-jump-mark" aria-hidden="true" />
    </button>
  );
}

/** Virtualized, keyset-paginated and live-updating guest Roll gallery. */
export function RollFeedPage({ slug }: RollFeedPageProps) {
  const feed = useRollFeed(slug);
  const online = useOnline();
  const [roll, setRoll] = useState<RollView | null>(null);
  // The page wears the shade of the camera on this roll (#335).
  useLaunchShade(roll === null ? undefined : (roll.launch ?? null));
  const [rollError, setRollError] = useState<Error | null>(null);
  const [tab, setTab] = useState<'photos' | 'picks' | 'info'>('photos');
  const listRef = useRef<HTMLDivElement>(null);
  const columns = useColumnCount();
  const picks = usePicks(slug);
  // PICKS is the roll's most hearted photographs, read while the tab is open
  // and again when this guest's own hearts change (#339).
  const top = useTopPicks(slug, tab === 'picks', picks);
  /**
   * A capture's number is its place in the roll, counted from the oldest, so
   * `003` means the same thing to two guests looking at the same photograph.
   * The feed arrives newest first, hence the subtraction.
   *
   * A Map, built once per feed change, not a `findIndex` per tile. The
   * `findIndex` was O(n) inside a callback the whole grid depends on, so every
   * tile re-rendered whenever the feed changed and each one then walked the
   * list: about sixty tiles times 1,900 captures, ~114,000 comparisons per
   * render on a party roll.
   *
   * Null rather than `000` for a capture that is not in the feed at all. The
   * Picks tab shows `picked`, which can hold captures fetched by id and absent
   * from every loaded page, and those tiles used to number themselves `000`.
   */
  const feedIndex = useMemo(() => {
    const positions = new Map<string, number>();
    feed.captures.forEach((capture, at) => positions.set(capture.captureId, at));
    return positions;
  }, [feed.captures]);

  const indexOf = useCallback(
    (captureId: string): string | null => {
      const at = feedIndex.get(captureId);
      if (at === undefined) return null;
      const total = Math.max(feedIndex.size, roll?.photoCount ?? 0);
      return String(total - at).padStart(3, '0');
    },
    [feedIndex, roll?.photoCount],
  );

  const barHidden = useHideOnScroll();

  const shown = tab === 'picks' ? top.captures : feed.captures;
  const items = useMemo(
    () => (tab === 'picks' ? rankedItems(shown, columns) : streamItems(shown, columns)),
    [columns, shown, tab],
  );
  const days = useMemo(() => timeIndex(items), [items]);
  const hourly = markGranularity(columns) === 'hour';

  // The time index is opened FROM a mark in the stream rather than living in a
  // strip above it. The strip it replaces was a row of pale plate keys that ate
  // the top of the feed, repeated the clock marks immediately below it and ran
  // off the right edge with nothing to say so. A mark is already sticky at the
  // top of the screen and already says where the guest is; making it the
  // control adds no chrome at all and puts the affordance on the thing it
  // describes.
  const [indexOpen, setIndexOpen] = useState(false);
  const canJump = indexSize(days) > 1;

  const refreshRoll = useCallback(async (): Promise<void> => {
    try {
      const next = await rollApi.getRoll(slug);
      setRoll(next);
      setRollError(null);
      // The landing page offers a way back to the roll last opened here.
      rememberRoll(slug, next.title);
    } catch (caught) {
      setRollError(caught instanceof Error ? caught : new Error(String(caught)));
    }
  }, [slug]);

  useEffect(() => {
    void refreshRoll();
  }, [refreshRoll]);

  // What a pasted roll link previews as. The cover is the newest capture's
  // tile — the same picture the guest is looking at when they copy the link.
  const cover = feed.captures[0];
  useEffect(() => {
    const title = roll === null ? rollLabel(undefined, slug) : rollLabel(roll.title, slug);
    const count = roll?.photoCount ?? feed.captures.length;
    const still = cover === undefined ? undefined : tileSources(cover, (id) => rollApi.assetUrl(id));
    setRouteMeta({
      title: `${title} — KINO Roll`,
      description: `${String(count)} ${count === 1 ? 'photo' : 'photos'} from a KINO D4.`,
      image: still === undefined ? undefined : absoluteUrl(still.src),
    });
  }, [cover, feed.captures.length, roll, slug]);

  const failure = rollError ?? feed.error;

  const { freshIds, flushPending, linkLost } = useLiveFeed({
    slug,
    feed,
    enabled: roll !== null && !(failure instanceof PinRequiredError) && !isNoRollError(failure),
    onRollChanged: refreshRoll,
  });

  /**
   * The heart on a tile: the same thing the capture page's heart does.
   *
   * It used to be `togglePick` — a localStorage write, no request, and no
   * `reactionsEnabled` gate — while the capture page posted a reaction and
   * read the server's answer back. Both wrote the same storage key, so
   * hearting a tile and then opening that photograph showed an empty heart
   * with a count of zero, and `state/picks.ts` claimed the server stayed the
   * truth while the feed was quietly making that false.
   */
  const [pickStatus, setPickStatus] = useState('');
  const onPickToggle = useCallback((captureId: string): void => {
    setPickStatus('');
    void toggleReaction(slug, captureId).then((result) => {
      if ('failed' in result) setPickStatus(result.failed);
    });
  }, [slug]);

  /**
   * The stream's own geometry: how wide it is, and how far down the document
   * it starts.
   *
   * Both read off the element, and both re-read whenever anything above it can
   * have moved. The width is what a row's height is derived from — the stream
   * is full-bleed, so on a desktop a column is a quarter of the window and an
   * estimate built from anything else is out by a third.
   *
   * The offset is the one that was broken. `scrollMargin` was
   * `listRef.current?.offsetTop ?? 0` read during render: on the first render
   * the ref is null, so the virtualiser was born believing the stream starts
   * at the top of the document, and nothing ever told it otherwise — not the
   * offline banner appearing, not the closed-roll banner, not the header
   * retracting, not the "N new" pill. Every row was then positioned from a
   * stale origin. It is state now, measured after layout and on every resize.
   */
  const [stream, setStream] = useState<{ width: number; top: number }>(() => ({
    width: typeof window === 'undefined' ? 390 : window.innerWidth,
    top: 0,
  }));
  useEffect(() => {
    const element = listRef.current;
    if (element === null) return;
    const measure = (): void => {
      const width = element.clientWidth;
      const top = element.getBoundingClientRect().top + window.scrollY;
      setStream((current) =>
        // Only on a real change: this runs from a ResizeObserver and from
        // every scroll-driven layout the banners cause, and a fresh object
        // per call would re-render the whole grid for nothing.
        (width > 0 && current.width !== width) || current.top !== top
          ? { width: width > 0 ? width : current.width, top }
          : current,
      );
    };
    measure();
    if (typeof ResizeObserver !== 'function') return;
    // The stream itself for its width; the app shell for everything that can
    // push it down the page without changing its size.
    const observer = new ResizeObserver(measure);
    observer.observe(element);
    const shell = element.closest('.k-app');
    if (shell !== null) observer.observe(shell);
    window.addEventListener('resize', measure);
    return () => {
      observer.disconnect();
      window.removeEventListener('resize', measure);
    };
  }, [tab, indexOpen, roll?.status, online, failure]);

  const virtualizer = useWindowVirtualizer({
    count: items.length,
    estimateSize: (index) => {
      const kind = items[index]?.kind;
      if (kind === 'clock') return CLOCK_ROW_PX;
      if (kind === 'day') return DAY_ROW_PX;
      return rowEstimate(stream.width, columns);
    },
    overscan: 3,
    scrollMargin: stream.top,
  });

  /**
   * Throw the measurement cache away when the tab changes.
   *
   * Photos and Picks are two different lists behind one virtualiser, and the
   * rows are keyed by position, so the heights measured for Photos row 0..n
   * were reused for whatever Picks put in those positions — a clock mark's
   * 28 px standing in for a row of tiles, and back again.
   */
  useEffect(() => virtualizer.measure(), [tab, columns, stream.width, virtualizer]);
  const virtualRows = virtualizer.getVirtualItems();
  const lastVirtualRow = virtualRows[virtualRows.length - 1];
  // Where the guest is, in the index's own terms: the last hour that starts at
  // or above the topmost rendered row. Without it the panel is a list of
  // places with no "you are here", which is half a map.
  const topIndex = virtualRows[0]?.index ?? 0;
  // Memoised: this flattened every hour of the roll on every scroll render.
  const currentHourKey = useMemo(
    () =>
      days
        .flatMap((day) => day.hours)
        .filter((hour) => hour.index <= topIndex)
        .at(-1)?.key,
    [days, topIndex],
  );

  /**
   * The load-more trigger. The `!feed.loading` guard that used to be part of
   * this condition read state against a dependency (`feed`) that is a fresh
   * object every render, so two runs in one commit could both see
   * `loading: false` and both fetch the same page. The guard is inside
   * `useRollFeed.loadMore` now, where it is a ref and is read synchronously.
   */
  useLoadMoreAtEnd({
    active: tab === 'photos',
    atEnd: lastVirtualRow !== undefined && lastVirtualRow.index >= items.length - 2,
    hasMore: feed.hasMore,
    loadMoreError: feed.loadMoreError,
    loadMore: feed.loadMore,
  });

  if (failure instanceof PinRequiredError) {
    return (
      <PinGate
        slug={slug}
        onUnlocked={async () => {
          await Promise.all([refreshRoll(), feed.refetchHead()]);
        }}
      />
    );
  }

  if (isNoRollError(failure)) return <NoRollPage />;

  const photoCount = roll?.photoCount ?? feed.captures.length;
  const acceptsUploads = rollAcceptsUploads(roll?.status);
  const retry = async (): Promise<void> => {
    await Promise.all([refreshRoll(), feed.refetchHead().catch(() => {})]);
  };

  /**
   * The sections. On a phone (one column) they are a bar on the bottom edge,
   * under the thumb, and outside the top bar: that bar retracts with a
   * transform, and a fixed child of a transformed box moves with it (#339).
   * Wider, they stay under the roll's name.
   */
  const bottomNav = columns === 1;
  const sections = (
    <nav className={bottomNav ? 'k-nav k-nav--bottom' : 'k-nav'} aria-label="Roll sections">
      <button type="button" aria-current={tab === 'photos'} onClick={() => setTab('photos')}>
        Roll
      </button>
      <button
        type="button"
        aria-current={tab === 'picks'}
        aria-label="Picks: the most hearted photos"
        onClick={() => setTab('picks')}
      >
        Picks
        {top.captures.length > 0 ? <span className="k-cnt">{String(top.captures.length).padStart(2, '0')}</span> : null}
      </button>
      <button type="button" aria-current={tab === 'info'} onClick={() => setTab('info')}>
        Info
      </button>
    </nav>
  );

  return (
    <>
      <div className="k-app">
        <OfflineBanner lost={linkLost} />
        <GuestBar name={rollLabel(roll?.title, slug)} count={photoCount} hidden={barHidden}>
          {bottomNav ? null : sections}
        </GuestBar>
        {bottomNav ? sections : null}

        {/* All five roll statuses, not two. `draft` and `trash` used to render
            nothing at all, so a roll that was not open yet or had been deleted
            looked exactly like a live one with no photographs on it —
            underneath the line "They appear here as the camera sends them",
            which nothing was going to make true. `RollStateBanner` carries the
            other three; `closed` keeps its own component because it prints a
            date. */}
        {roll?.status === 'closed' ? (
          <RollClosed closedAt={roll.closedAt} />
        ) : roll === null ? null : (
          <RollStateBanner status={roll.status} />
        )}

        {/* Page-wide only when there is no roll on screen. A `loadMore` that
            failed with two hundred photographs already loaded used to paint
            "Could not reach the roll" across the top of them; that failure
            belongs to the load-more control, at the bottom, where it is. */}
        {failure !== null && feed.captures.length === 0 ? (
          <LoadFailure
            onRetry={() => void retry()}
            offline={!online}
            reason={apiFailureMessage(failure)}
          />
        ) : null}

        {pickStatus === '' ? null : (
          <p className="k-note" role="status" aria-live="polite" aria-atomic="true">{pickStatus}</p>
        )}

        {tab === 'info' && roll !== null ? <RollInfo roll={roll} slug={slug} photoCount={photoCount} /> : null}

        {tab !== 'info' ? (
          <>
            {tab === 'photos' && feed.captures.length === 0 && feed.loading ? (
              <p className="k-note" role="status" aria-live="polite">Loading photos…</p>
            ) : null}
            {tab === 'photos' && feed.captures.length === 0 && !feed.loading && failure === null ? (
              <div className="k-note" role="status" aria-live="polite">
                <span className="k-blank" aria-hidden="true"><b /><b /><b /><b /></span>
                {/* A closed or archived roll takes no more uploads, so "leave
                    this page open" would be a promise nothing can keep. */}
                <b>{acceptsUploads ? 'No photos yet' : 'No photos'}</b>
                {acceptsUploads ? 'They appear here as the camera sends them. You can leave this page open.' : null}
              </div>
            ) : null}
            {tab === 'picks' && shown.length === 0 && top.loaded ? (
              <div className="k-note" role="status" aria-live="polite">
                <span className="k-blank" aria-hidden="true"><b /><b /><b /><b /></span>
                <b>No hearts yet</b>
                Tap the heart on a photo. The roll&#39;s most hearted photos show here.
              </div>
            ) : null}

            {/* The announcement and the control are two elements, because they
                cannot be one. `role="status"` on a `<button>` REPLACES the
                button role, so assistive technology was told about a live
                region and given no way to activate it — the one control on
                this page that reaches a scrolled thumb was, to a screen
                reader, not a control at all. The span announces; the button
                is a button. */}
            {tab === 'photos' && feed.pending.length > 0 ? (
              <>
                <span className="k-sr" role="status" aria-live="polite">
                  {feed.pending.length} new{' '}
                  {feed.pending.length === 1 ? 'photo' : 'photos'}
                </span>
                <button type="button" className="new-pill" onClick={flushPending}>
                  {feed.pending.length} new
                </button>
              </>
            ) : null}

            {/* Only what is already LOADED can be offered: the feed is
                keyset-paginated and the API has no time index a client could
                ask for a cursor by hour, so this grows as the guest goes
                deeper. Every key in it lands on a row that exists, and the
                last line of the panel says as much. */}
            {indexOpen ? (
              <TimeIndexDialog
                days={days}
                currentHourKey={currentHourKey}
                onJump={(index) => {
                  virtualizer.scrollToIndex(index, { align: 'start' });
                  setIndexOpen(false);
                }}
                onClose={() => setIndexOpen(false)}
              />
            ) : null}

            <div ref={listRef} className="k-stream" role="region" aria-label="Roll photos">
              <div style={{ height: virtualizer.getTotalSize(), width: '100%', position: 'relative' }}>
                {virtualRows.map((virtualRow) => {
                  const item = items[virtualRow.index];
                  return (
                    <div
                      key={virtualRow.key}
                      data-index={virtualRow.index}
                      ref={virtualizer.measureElement}
                      style={{
                        position: 'absolute',
                        top: 0,
                        left: 0,
                        width: '100%',
                        transform: `translateY(${String(virtualRow.start - virtualizer.options.scrollMargin)}px)`,
                      }}
                    >
                      {item === undefined ? null : item.kind === 'day' ? (
                        /* A real day boundary, from the captures' own clocks.
                           It used to be `shortDate(roll.createdAt)` printed
                           once on the very first mark, which put the roll's
                           birthday over a photograph taken ten days later. */
                        <Mark className="k-day" label={item.label} canJump={canJump} onJump={() => setIndexOpen(true)} />
                      ) : item.kind === 'clock' ? (
                        <Mark className="k-clock" label={item.label} canJump={canJump} onJump={() => setIndexOpen(true)} />
                      ) : (
                        <div
                          style={{
                            display: 'grid',
                            gridTemplateColumns: `repeat(${String(columns)}, minmax(0, 1fr))`,
                            gap: `${String(TILE_GAP_PX)}px`,
                            paddingBottom: `${String(TILE_GAP_PX)}px`,
                          }}
                        >
                          {item.captures.map((capture) => (
                            <CaptureTile
                              key={capture.captureId}
                              slug={slug}
                              capture={capture}
                              index={indexOf(capture.captureId)}
                              isNew={freshIds.has(capture.captureId)}
                              picked={picks.has(capture.captureId)}
                              {...(tab === 'picks' ? { hearts: top.hearts.get(capture.captureId) ?? 0 } : {})}
                              onPick={roll?.reactionsEnabled === true ? onPickToggle : null}
                              showClock={hourly}
                              eager={capture.captureId === cover?.captureId}
                            />
                          ))}
                        </div>
                      )}
                    </div>
                  );
                })}
              </div>
            </div>

            {/* One more page did not arrive. Scoped to the control that asked
                for it: the photographs above are still readable, still
                openable and still saveable, so a page-wide alert is a lie
                about the state of the page. */}
            {tab === 'photos' && feed.loadMoreError !== null ? (
              <p className="roll-alert" role="alert">
                <span>
                  {online
                    ? (apiFailureMessage(feed.loadMoreError) ?? 'Could not load more of the roll.')
                    : "You're offline. The rest of the roll is not here yet."}
                </span>
                <button type="button" onClick={() => void feed.loadMore().catch(() => {})}>
                  Try again
                </button>
              </p>
            ) : null}
          </>
        ) : null}
      </div>
      {/* The end mark belongs to the STREAM and only once the stream has
          actually ended. It used to be printed unconditionally, so it sat
          under "Nothing picked", under the Info table, and — worst — directly
          under "Could not reach the roll", where it told a guest whose roll
          had not loaded at all that they had reached the end of it. */}
      {tab === 'photos' && !feed.hasMore && feed.captures.length > 0 && failure === null ? (
        <SiteFooter count={feed.captures.length} />
      ) : null}
    </>
  );
}
