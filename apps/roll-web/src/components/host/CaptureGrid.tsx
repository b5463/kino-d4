import { useEffect, useLayoutEffect, useMemo, useRef, useState } from 'react';
import { useWindowVirtualizer } from '@tanstack/react-virtual';
import { Button, ToolbarFrame } from '@kino/design-system';
import type { HostCaptureView } from '../../api/hostClient';
import { CaptureViewer } from './CaptureViewer';
import { HostImage } from './HostImage';

/**
 * The moderation grid.
 *
 * A wedding roll is not fifty captures, it is two thousand. Painted whole, that
 * was ~13,400 DOM nodes and ~1,800 `<img>` elements in one page — the phone it
 * is meant to be moderated from could not scroll it. Rows are virtualised
 * against the window scroller, the same mechanism the guest feed uses, so the
 * document holds one screen of tiles plus a little overscan whatever the roll's
 * size.
 *
 * The filter bar is the other half of the same problem: finding 47 hidden
 * captures among 1,900 by scrolling is not finding them.
 */

export const CAPTURE_FILTERS = ['all', 'pending', 'hidden', 'trash', 'failed'] as const;
export type CaptureFilter = (typeof CAPTURE_FILTERS)[number];

/**
 * The bar's words.
 *
 * "Failed to process", not "Failed". The status strip above carries the
 * camera's own count of photographs it gave up sending, and a bar reading
 * "Failed 0" beside "4 photographs the camera gave up sending" read as the
 * page arguing with itself. This count is captures the server took in and
 * could not process; the label says so. See `StatusStrip.stuckItems`.
 */
const FILTER_LABEL: Record<CaptureFilter, string> = {
  all: 'All',
  pending: 'Pending',
  hidden: 'Hidden',
  trash: 'In trash',
  failed: 'Failed to process',
};

export function matchesFilter(capture: HostCaptureView, filter: CaptureFilter): boolean {
  const trashed = capture.deletedAt !== null;
  switch (filter) {
    case 'all':
      return true;
    case 'trash':
      return trashed;
    case 'hidden':
      return !trashed && !capture.visible;
    case 'failed':
      return !trashed && capture.status === 'failed';
    case 'pending':
      return !trashed && capture.status !== 'ready' && capture.status !== 'failed';
  }
}

/**
 * The tile's picture: the capture's own derivative, not one camera's.
 *
 * `frameIndex === null` is what keeps that true. `thumb` now holds a
 * capture-level tile AND one per camera (worker `jobs/thumbnail.ts`), so a bare
 * role match would put a single camera's frame on the host's tile — the same
 * mistake the guest feed's `assetOf` avoids the same way.
 */
export function posterOf(capture: HostCaptureView): string | null {
  const captureLevel = (role: string): string | undefined =>
    capture.assets.find((asset) => asset.role === role && asset.frameIndex === null)?.assetId;
  return captureLevel('thumb') ?? captureLevel('kino-still') ?? captureLevel('wiggle-preview') ?? null;
}

/** What a tile says it is, in one word, for the placeholder and the label. */
export function tileState(capture: HostCaptureView): string {
  if (capture.deletedAt !== null) return 'In trash';
  if (!capture.visible) return 'Hidden';
  if (capture.status === 'failed') return 'Failed';
  if (capture.status !== 'ready') return 'Processing';
  return 'Visible';
}

/** Tile width the CSS grid lands on, and the height one row of them needs. */
const MIN_TILE = 170;

/**
 * Border, padding, the meta line and the button row under the 4:3 media.
 *
 * Bigger on a touch screen, because the buttons are: `host.css` gives every
 * control on this surface a 44px minimum under `(pointer: coarse)`, so the
 * chrome under the picture is a 44px row plus the meta line rather than a 24px
 * row plus the meta line. Only the first estimate depends on this — rows on
 * screen are measured — but an estimate 20px short per row is 40 rows of drift
 * by the bottom of a party's roll.
 */
function tileChrome(): number {
  const coarse =
    typeof window !== 'undefined' &&
    typeof window.matchMedia === 'function' &&
    window.matchMedia('(pointer: coarse)').matches;
  return coarse ? 82 : 60;
}

interface GridMetrics {
  columns: number;
  rowHeight: number;
  scrollMargin: number;
  /** False until the runway has been measured once. */
  ready: boolean;
}

function useGridMetrics(ref: React.RefObject<HTMLDivElement | null>): GridMetrics {
  const [metrics, setMetrics] = useState<GridMetrics>({
    columns: 1,
    rowHeight: 200,
    scrollMargin: 0,
    ready: false,
  });

  useLayoutEffect(() => {
    const element = ref.current;
    if (element === null) return;
    const measure = (): void => {
      const width = element.clientWidth;
      const columns = Math.max(1, Math.floor((width + 8) / (MIN_TILE + 8)));
      const tile = columns === 0 ? MIN_TILE : (width - (columns - 1) * 8) / columns;
      setMetrics({
        columns,
        // 4:3 media plus the meta line and the button row. Rounded up, never
        // below a floor: a zero estimate makes the virtualiser render nothing.
        rowHeight: Math.max(120, Math.round((tile * 3) / 4) + tileChrome()),
        scrollMargin: element.getBoundingClientRect().top + window.scrollY,
        ready: true,
      });
    };
    measure();
    if (typeof ResizeObserver !== 'function') return;
    const observer = new ResizeObserver(measure);
    observer.observe(element);
    window.addEventListener('resize', measure);
    return () => {
      observer.disconnect();
      window.removeEventListener('resize', measure);
    };
  }, [ref]);

  return metrics;
}

export interface CaptureGridProps {
  captures: HostCaptureView[];
  assetBlob: (assetId: string, signal?: AbortSignal) => Promise<Blob>;
  busy: boolean;
  filter: CaptureFilter;
  onFilter: (filter: CaptureFilter) => void;
  onHide: (captureId: string, next: 'hide' | 'unhide') => void;
  onDelete: (captureId: string) => void;
  onRestore: (captureId: string) => void;
  /** The capture deleted by the last click, which gets the Undo wording. */
  undoFor: string | null;
  /** There are more pages of captures than are loaded. */
  hasMore?: boolean;
  /**
   * Ask for the next page: the host has scrolled to within two rows of what is
   * loaded. The dashboard used to page the ENTIRE roll before it painted
   * anything — thirty-eight sequential requests for 1,900 captures, again on
   * `roll.cleared` — so the moderation panel a host opened to hide one
   * photograph took half a minute to appear.
   */
  onNeedMore?: () => void;
}

export function CaptureGrid({
  captures,
  assetBlob,
  busy,
  filter,
  onFilter,
  onHide,
  onDelete,
  onRestore,
  undoFor,
  hasMore = false,
  onNeedMore,
}: CaptureGridProps) {
  const counts = useMemo(() => {
    const out: Record<CaptureFilter, number> = { all: 0, pending: 0, hidden: 0, trash: 0, failed: 0 };
    for (const capture of captures) {
      for (const name of CAPTURE_FILTERS) if (matchesFilter(capture, name)) out[name] += 1;
    }
    return out;
  }, [captures]);

  // Newest first, which is the order the list endpoint already uses; the filter
  // narrows that order, it never reorders it.
  const shown = useMemo(
    () => captures.filter((capture) => matchesFilter(capture, filter)),
    [captures, filter],
  );

  const gridRef = useRef<HTMLDivElement>(null);
  const metrics = useGridMetrics(gridRef);

  /**
   * The photo open in the large view, by id.
   *
   * Its place in the filtered list is remembered: hiding a photo while the
   * Hidden filter is off, or restoring one while looking at the trash, takes
   * it out of `shown`, and Next must then mean the photo that moved into its
   * place rather than nothing.
   */
  const [viewing, setViewing] = useState<string | null>(null);
  const lastIndex = useRef(0);
  const viewed = viewing === null ? undefined : captures.find((item) => item.captureId === viewing);
  const found = viewed === undefined ? -1 : shown.findIndex((item) => item.captureId === viewing);
  if (found >= 0) lastIndex.current = found;
  const previous = shown[(found >= 0 ? found : lastIndex.current) - 1];
  const next = found >= 0 ? shown[found + 1] : shown[lastIndex.current];
  // Near the end of what is loaded: ask for the next page before Next runs out.
  useEffect(() => {
    if (viewing !== null && hasMore && onNeedMore !== undefined && found >= shown.length - 3) onNeedMore();
  }, [found, hasMore, onNeedMore, shown.length, viewing]);

  return (
    <>
      {/* Sticky: two thousand tiles is a long way back to the control that
          chose them, and on a phone it is the only way to change filter
          without scrolling to the top of the panel. */}
      <ToolbarFrame aria-label="Photo filter" className="host-filters">
        {CAPTURE_FILTERS.map((name) => (
          <Button
            key={name}
            size="sm"
            variant={name === filter ? 'primary' : 'default'}
            aria-pressed={name === filter}
            // Empty filters stay live rather than disabled. "Failed to
            // process 0" is a fact the host wants to read, and being able to
            // select it and see "Nothing failed to process." is how they
            // confirm it rather than assume.
            onClick={() => onFilter(name)}
          >
            {FILTER_LABEL[name]} {counts[name]}
          </Button>
        ))}
      </ToolbarFrame>

      {shown.length === 0 ? (
        <p className="host-quiet">
          {captures.length === 0
            ? 'No photos yet. They appear here as the camera uploads them.'
            : filter === 'failed'
              ? 'Nothing failed to process.'
              : `Nothing in ${FILTER_LABEL[filter]}.`}
        </p>
      ) : null}

      <div ref={gridRef} className="host-captures-window">
        {metrics.ready ? (
          <VirtualRows
            shown={shown}
            metrics={metrics}
            filter={filter}
            assetBlob={assetBlob}
            busy={busy}
            hasMore={hasMore}
            onNeedMore={onNeedMore}
            onHide={onHide}
            onDelete={onDelete}
            onRestore={onRestore}
            undoFor={undoFor}
            onOpen={setViewing}
          />
        ) : null}
      </div>

      {viewed === undefined ? null : (
        <CaptureViewer
          capture={viewed}
          state={tileState(viewed)}
          position={found >= 0 ? `${String(found + 1)} of ${String(shown.length)}${hasMore ? '+' : ''}` : ''}
          assetBlob={assetBlob}
          busy={busy}
          undo={undoFor === viewed.captureId}
          onPrevious={previous === undefined ? undefined : () => setViewing(previous.captureId)}
          onNext={next === undefined ? undefined : () => setViewing(next.captureId)}
          onClose={() => setViewing(null)}
          onHide={onHide}
          onDelete={onDelete}
          onRestore={onRestore}
        />
      )}
    </>
  );
}

/**
 * Mounted only once the runway has been measured.
 *
 * `scrollMargin` moving under a live virtualiser makes it correct the window
 * scroll to compensate — a page that jumps under the host's thumb the instant
 * the grid appears. Deferring the mount means the virtualiser is born with the
 * right offset and never has to.
 */
function VirtualRows({
  shown,
  metrics,
  filter,
  assetBlob,
  busy,
  onHide,
  onDelete,
  onRestore,
  undoFor,
  hasMore,
  onNeedMore,
  onOpen,
}: {
  shown: HostCaptureView[];
  metrics: GridMetrics;
  filter: CaptureFilter;
  onOpen: (captureId: string) => void;
} & Pick<
  CaptureGridProps,
  'assetBlob' | 'busy' | 'onHide' | 'onDelete' | 'onRestore' | 'undoFor' | 'hasMore' | 'onNeedMore'
>) {
  const { columns, rowHeight, scrollMargin } = metrics;
  const rows = Math.ceil(shown.length / columns);

  const virtualizer = useWindowVirtualizer({
    count: rows,
    estimateSize: () => rowHeight + 8,
    overscan: 3,
    scrollMargin,
  });

  /**
   * Measure the rows that are actually on screen, so the estimate only has to
   * be right for rows nobody has reached yet.
   *
   * Only where the browser can measure: `measureElement` reads `offsetHeight`,
   * which is 0 under jsdom, and a measured height of zero collapses the whole
   * runway. `ResizeObserver` is the honest test for "this is a real layout".
   */
  const measureRow =
    typeof ResizeObserver === 'function' ? virtualizer.measureElement : undefined;

  // A filter change shortens the list under the scroller; without this the
  // virtualiser keeps offsets from the old, longer one.
  useEffect(() => virtualizer.measure(), [filter, rowHeight, columns, virtualizer]);

  // Two rows of headroom, which is one screen of overscan plus a little: the
  // next page is asked for before the host reaches the bottom rather than
  // after they hit it.
  const virtualRows = virtualizer.getVirtualItems();
  const lastRow = virtualRows[virtualRows.length - 1];
  useEffect(() => {
    if (hasMore && onNeedMore !== undefined && lastRow !== undefined && lastRow.index >= rows - 2) {
      onNeedMore();
    }
  }, [hasMore, lastRow, onNeedMore, rows]);

  return (
    <div className="host-captures-runway" style={{ height: `${String(virtualizer.getTotalSize())}px` }}>
      {virtualRows.map((row) => {
        const start = row.index * columns;
        return (
          <div
            key={row.key}
            className="host-captures-row"
            data-index={row.index}
            ref={measureRow}
            style={{
              gridTemplateColumns: `repeat(${String(columns)}, minmax(0, 1fr))`,
              transform: `translateY(${String(row.start - virtualizer.options.scrollMargin)}px)`,
            }}
          >
            {shown.slice(start, start + columns).map((capture) => (
              <CaptureTile
                key={capture.captureId}
                capture={capture}
                assetBlob={assetBlob}
                busy={busy}
                onHide={onHide}
                onDelete={onDelete}
                onRestore={onRestore}
                undo={undoFor === capture.captureId}
                onOpen={onOpen}
              />
            ))}
          </div>
        );
      })}
    </div>
  );
}

function CaptureTile({
  capture,
  assetBlob,
  busy,
  onHide,
  onDelete,
  onRestore,
  undo,
  onOpen,
}: {
  capture: HostCaptureView;
  onOpen: (captureId: string) => void;
  assetBlob: (assetId: string, signal?: AbortSignal) => Promise<Blob>;
  busy: boolean;
  onHide: (captureId: string, next: 'hide' | 'unhide') => void;
  onDelete: (captureId: string) => void;
  onRestore: (captureId: string) => void;
  undo: boolean;
}) {
  const poster = posterOf(capture);
  const deleted = capture.deletedAt !== null;
  const state = tileState(capture);
  const time = new Date(capture.capturedAt).toLocaleTimeString();
  return (
    <article
      data-capture-id={capture.captureId}
      data-muted={!capture.visible || deleted}
      data-state={state}
      className="host-capture"
      // The state used to be carried by loose text next to the tile, which a
      // screen reader read as a stray word belonging to nothing.
      aria-label={`${capture.mode} photo at ${time} — ${state}`}
    >
      {/* The picture, whatever the state — a hidden capture is still the
          photograph the host has to look at to decide whether to unhide it,
          and painting the word "Hidden" over it took that away. The state is
          a corner chip instead, and only when the state is not the ordinary
          one: every tile stamped "Visible" said nothing 90% of the time. */}
      {/* The picture is the way into the large view: a tile this size is
          enough to find a photo and not enough to judge one. */}
      <button
        type="button"
        className="host-capture-open"
        aria-label={`See large: ${capture.mode} photo at ${time}`}
        onClick={() => onOpen(capture.captureId)}
      >
        {poster === null ? (
          <div className="host-capture-placeholder">
            {capture.status === 'failed' ? 'No file' : 'No preview yet'}
          </div>
        ) : (
          <HostImage className="roll-media" assetId={poster} assetBlob={assetBlob} />
        )}
      </button>
      {state === 'Visible' ? null : <span className="host-capture-badge">{state}</span>}
      <div className="host-capture-meta">
        <b>{capture.mode}</b> · {time}
      </div>
      {deleted ? (
        <ToolbarFrame aria-label={`Restore ${capture.mode} photo`}>
          <Button size="sm" disabled={busy} onClick={() => onRestore(capture.captureId)}>
            {undo ? 'Undo delete' : 'Restore'}
          </Button>
        </ToolbarFrame>
      ) : (
        <ToolbarFrame aria-label={`Hide or delete ${capture.mode} photo`}>
          <Button
            size="sm"
            disabled={busy}
            onClick={() => onHide(capture.captureId, capture.visible ? 'hide' : 'unhide')}
          >
            {capture.visible ? 'Hide' : 'Unhide'}
          </Button>
          <Button size="sm" variant="danger" disabled={busy} onClick={() => onDelete(capture.captureId)}>
            Delete
          </Button>
        </ToolbarFrame>
      )}
    </article>
  );
}
