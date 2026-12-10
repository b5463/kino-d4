import { useCallback, useState } from 'react';
import { rollApi, type CaptureView } from '../api/client';
import { evictCaptureAssets } from '../cache/assets';
import { useRollEvents } from './useRollEvents';
import type { RollFeedState } from './useRollFeed';

/**
 * Below this scroll depth a live arrival goes to the "N new" pill instead of
 * shifting the grid under the guest's thumb. Above it the head is on screen and
 * prepending is what live means.
 */
const PREPEND_SCROLL_LIMIT_PX = 80;

/**
 * The feed's live half: the event stream wired to the feed, and which
 * captures arrived through it.
 */
export function useLiveFeed({
  slug,
  feed,
  enabled,
  onRollChanged,
}: {
  slug: string;
  feed: RollFeedState;
  /** False until there is a roll to listen to (not loaded, PIN wanted, no roll). */
  enabled: boolean;
  onRollChanged: () => void | Promise<void>;
}): {
  freshIds: ReadonlySet<string>;
  flushPending: () => void;
  /** The live stream is down and retrying; see `useRollEvents`. */
  linkLost: boolean;
} {
  const removeLive = useCallback(
    (captureId: string): void => {
      const capture = feed.captures.find((candidate) => candidate.captureId === captureId);
      feed.remove(captureId);
      if (capture !== undefined) void evictCaptureAssets(capture, rollApi).catch(() => {});
    },
    [feed],
  );

  // Only captures that arrive through the live event stream get the NEW
  // badge; initial pages and older pages never do. The badge stays for the
  // session — the border highlight animates once and settles.
  const [freshIds, setFreshIds] = useState<ReadonlySet<string>>(new Set());
  const nearTop = (): boolean => window.scrollY <= PREPEND_SCROLL_LIMIT_PX;
  const prependLive = useCallback(
    (capture: CaptureView): void => {
      if (!nearTop()) {
        feed.buffer(capture);
        return;
      }
      feed.prepend(capture);
      setFreshIds((previous) => new Set(previous).add(capture.captureId));
    },
    [feed],
  );

  // The reconnect/pageshow head refetch obeys the same rule as a live arrival:
  // a scrolled guest gets the pill, not a shifted grid.
  const refetchHeadLive = useCallback(
    async (): Promise<void> => feed.refetchHead({ buffer: !nearTop() }),
    [feed],
  );

  const flushPending = (): void => {
    const flushed = feed.flushPending();
    setFreshIds((previous) => {
      const next = new Set(previous);
      for (const id of flushed) next.add(id);
      return next;
    });
    window.scrollTo({ top: 0, behavior: 'smooth' });
  };

  // The host cleared the roll: the list empties in one step, live, and the
  // "N new" pill goes with it. The cached tiles are left to the cache's own
  // expiry — evicting two thousand entries one by one is not worth a stall.
  const clearLive = useCallback((): void => {
    feed.clear();
    setFreshIds(new Set());
  }, [feed]);

  const linkLost = useRollEvents(
    slug,
    {
      prepend: prependLive,
      replace: feed.replace,
      remove: removeLive,
      refetchHead: refetchHeadLive,
      onRollChanged,
      onRollCleared: clearLive,
    },
    rollApi,
    enabled,
  );

  return { freshIds, flushPending, linkLost };
}
