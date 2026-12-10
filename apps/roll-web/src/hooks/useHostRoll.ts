import { useCallback, useEffect, useRef, useState, type Dispatch, type SetStateAction } from 'react';
import { ApiError } from '../api/client';
import type { HostApi, HostCaptureView, HostRollEvent, HostRollView } from '../api/hostClient';
import { LINK_LOST_GRACE_MS } from './useRollEvents';

export interface HostRoll {
  roll: HostRollView | null;
  setRoll: Dispatch<SetStateAction<HostRollView | null>>;
  captures: HostCaptureView[];
  setCaptures: Dispatch<SetStateAction<HostCaptureView[]>>;
  /** More captures exist past the last page loaded. */
  hasMoreCaptures: boolean;
  loadMoreCaptures: () => void;
  /** The host token was refused (401/403). Terminal for this dashboard. */
  fatal: ApiError | null;
  /** Read the roll and the first page again; the retry after a failed first load. */
  load: () => void;
  /** When the roll was last read from the server (ms), or null before the first read. */
  updatedAt: number | null;
  /**
   * The event stream has been down for longer than `LINK_LOST_GRACE_MS` and
   * is retrying with backoff. False again once a stream answers.
   */
  linkLost: boolean;
}

/**
 * How often the roll is re-read with no event to prompt it.
 *
 * The camera's heartbeat raises no event, so its status and queue only reach
 * this page when the roll is read. Fifteen seconds matches the clock the
 * dashboard already re-renders the camera's age on.
 */
export const HOST_ROLL_REFRESH_MS = 15_000;

/**
 * The roll and its captures as the host dashboard holds them: the first load,
 * further pages, single-capture patches and the event stream that drives them.
 *
 * `setError` and `setTitle` must be React state setters (stable): the load
 * depends on them and re-runs if they change.
 */
export function useHostRoll(
  api: HostApi,
  setError: (message: string | null) => void,
  setTitle: (title: string) => void,
  refreshMs: number = HOST_ROLL_REFRESH_MS,
): HostRoll {
  const [roll, setRoll] = useState<HostRollView | null>(null);
  const [captures, setCaptures] = useState<HostCaptureView[]>([]);
  /** Keyset cursor for the page after the last one loaded; null means the end. */
  const [capturesCursor, setCapturesCursor] = useState<string | null>(null);
  const loadingMoreRef = useRef(false);
  const [fatal, setFatal] = useState<ApiError | null>(null);
  const [updatedAt, setUpdatedAt] = useState<number | null>(null);
  const [linkLost, setLinkLost] = useState(false);

  /**
   * The first page of captures, and only the first page.
   *
   * This used to walk the whole roll before the panel painted: 1,900 captures
   * is thirty-eight sequential requests, and it ran again from the top on
   * `roll.cleared`. A host opening the dashboard to hide one photograph waited
   * for all of it. The grid is virtualised anyway, so the pages after the
   * first are worth exactly as much as the rows on screen — `loadMoreCaptures`
   * fetches them as the host scrolls.
   */
  const refreshCaptures = useCallback(
    async (rollId: string): Promise<void> => {
      const page = await api.listCaptures(rollId);
      setCaptures(page.items);
      setCapturesCursor(page.hasMore ? (page.nextCursor ?? null) : null);
    },
    [api],
  );

  const loadMoreCaptures = useCallback((): void => {
    const rollId = roll?.rollId;
    const cursor = capturesCursor;
    if (rollId === undefined || cursor === null || loadingMoreRef.current) return;
    loadingMoreRef.current = true;
    void api
      .listCaptures(rollId, cursor)
      .then((page) => {
        setCaptures((items) => {
          const known = new Set(items.map((item) => item.captureId));
          return [...items, ...page.items.filter((item) => !known.has(item.captureId))];
        });
        setCapturesCursor(page.hasMore ? (page.nextCursor ?? null) : null);
      })
      .catch(() => {
        // A page that did not arrive is not a page-wide failure: the rows
        // already loaded are still moderatable, and the next scroll asks again.
      })
      .finally(() => {
        loadingMoreRef.current = false;
      });
  }, [api, capturesCursor, roll?.rollId]);

  const refresh = useCallback(async (): Promise<void> => {
    const next = await api.resolveSession();
    setRoll(next);
    setUpdatedAt(Date.now());
    setTitle(next.title);
    await refreshCaptures(next.rollId);
  }, [api, refreshCaptures, setTitle]);

  /**
   * One capture, merged in place.
   *
   * This used to page the keyset feed until the wanted id turned up, because
   * the host API had no single-capture read. For a capture near the bottom of
   * a party's roll that was 36 requests to learn that one derivative had
   * finished. `GET /api/host/captures/:id` is one.
   */
  const patchCapture = useCallback(
    async (captureId: string): Promise<void> => {
      let found: HostCaptureView;
      try {
        found = await api.getCapture(captureId);
      } catch (caught) {
        // Gone for good (purged), or an event for a capture this token cannot
        // see. Anything else is a transport problem and must not empty a tile.
        if (caught instanceof ApiError && caught.status === 404) {
          setCaptures((items) => items.filter((item) => item.captureId !== captureId));
          return;
        }
        throw caught;
      }
      setCaptures((items) =>
        items.some((item) => item.captureId === captureId)
          ? items.map((item) => (item.captureId === captureId ? found : item))
          : // A capture this dashboard has not seen yet goes in by capture
            // time, which is the order the list endpoint itself uses.
            [...items, found].sort(
              (left, right) =>
                new Date(right.capturedAt).getTime() - new Date(left.capturedAt).getTime(),
            ),
      );
    },
    [api],
  );

  const load = useCallback((): void => {
    setError(null);
    void refresh().catch((caught: unknown) => {
      if (caught instanceof ApiError && (caught.status === 401 || caught.status === 403)) {
        setFatal(caught);
        return;
      }
      setError(caught instanceof Error ? caught.message : String(caught));
    });
  }, [refresh, setError]);

  useEffect(load, [load]);

  /**
   * An event says what changed; the dashboard reads back only that.
   *
   * - `capture.updated` / `processing.completed`: one capture changed, and the
   *   roll's counts did not. Patch the capture, ask for nothing else.
   * - `capture.created` / `capture.hidden` / `capture.deleted`: the capture AND
   *   the counts moved. Patch the capture, re-read the roll.
   * - `roll.*`: status and counts only. No capture changed.
   *
   * The full re-list stays where it belongs: the initial load.
   */
  useEffect(() => {
    const rollId = roll?.rollId;
    if (rollId === undefined) return;

    const reconcile = (event: HostRollEvent): void => {
      const refreshRoll = (): Promise<void> =>
        api.getRoll(rollId).then((next) => {
          setRoll(next);
          setUpdatedAt(Date.now());
        });
      const reads: Promise<unknown>[] = [];
      switch (event.type) {
        case 'roll.opened':
        case 'roll.closed':
          reads.push(refreshRoll());
          break;
        // Every capture moved at once (another tab, or this one): one re-list
        // is cheaper than two thousand patches, and the counts moved too.
        case 'roll.cleared':
          reads.push(refreshCaptures(rollId), refreshRoll());
          break;
        // One capture changed and the totals did not.
        case 'capture.updated':
        case 'processing.completed':
          reads.push(patchCapture(event.captureId));
          break;
        // A capture appearing, hidden or trashed moves the totals with it.
        default:
          reads.push(patchCapture(event.captureId), refreshRoll());
      }
      void Promise.all(reads).catch(() => {});
    };

    /**
     * The stream's own state, for the "Lost the connection" line. A drop that
     * reconnects inside the grace says nothing. When a stream answers after
     * the line was up, the roll is read once so the counts and the camera
     * catch up at once instead of on the next timer read; the captures missed
     * in the gap are replayed by the stream itself (`lastEventId`).
     */
    let lostTimer: ReturnType<typeof setTimeout> | null = null;
    let shown = false;
    let stopped = false;
    const onLink = (up: boolean): void => {
      if (stopped) return;
      if (!up) {
        if (lostTimer !== null || shown) return;
        lostTimer = setTimeout(() => {
          lostTimer = null;
          if (stopped) return;
          shown = true;
          setLinkLost(true);
        }, LINK_LOST_GRACE_MS);
        return;
      }
      if (lostTimer !== null) clearTimeout(lostTimer);
      lostTimer = null;
      if (!shown) return;
      shown = false;
      setLinkLost(false);
      void api
        .getRoll(rollId)
        .then((next) => {
          setRoll(next);
          setUpdatedAt(Date.now());
        })
        .catch(() => {});
    };

    const stop = api.events(rollId, reconcile, onLink);
    return () => {
      stopped = true;
      if (lostTimer !== null) clearTimeout(lostTimer);
      setLinkLost(false);
      stop();
    };
  }, [api, patchCapture, refreshCaptures, roll?.rollId]);

  /**
   * The timer read. Only the roll (status, counts, cameras), never the capture
   * list: photos arrive over the event stream. Skipped while the tab is hidden.
   * A refused credential ends the dashboard the same way the first load does:
   * the host link was replaced on another device.
   */
  useEffect(() => {
    const rollId = roll?.rollId;
    if (rollId === undefined || fatal !== null || refreshMs <= 0) return;
    const timer = setInterval(() => {
      if (typeof document !== 'undefined' && document.visibilityState === 'hidden') return;
      api
        .getRoll(rollId)
        .then((next) => {
          setRoll(next);
          setUpdatedAt(Date.now());
        })
        .catch((caught: unknown) => {
          if (caught instanceof ApiError && (caught.status === 401 || caught.status === 403)) {
            setFatal(caught);
          }
          // Anything else: the age on screen keeps growing, which is the report.
        });
    }, refreshMs);
    return () => clearInterval(timer);
  }, [api, fatal, refreshMs, roll?.rollId]);

  return {
    linkLost,
    updatedAt,
    roll,
    setRoll,
    captures,
    setCaptures,
    hasMoreCaptures: capturesCursor !== null,
    loadMoreCaptures,
    fatal,
    load,
  };
}
