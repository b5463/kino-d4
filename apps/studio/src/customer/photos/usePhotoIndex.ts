import { create } from 'zustand';
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import type { CaptureSummary } from '@kino/kdp';
import { getDevice, onCaptureEvent } from '../../app/session';
import { readCardIndex, readNewest, singleFlight } from '../../device/cardIndex';
import { useDeviceStore } from '../../state/deviceStore';
import { galleryPageRequest } from '../../utils/limits';
import { mergeArrivals } from './photoGroups';

/** How many index rows Studio reads in one visit. Nobody scrolls to card 7,412. */
export const INDEX_CAP = 5000;

/**
 * Frames stored, by capture id, for every shot KINO reported short since
 * Studio opened. The card index carries no frame count, so this is how a
 * tile is marked before its frames are read.
 */
export const usePartialShots = create<Record<string, number>>(() => ({}));

onCaptureEvent((e) => {
  if (e.status === 'partial' && typeof e.frameCount === 'number') usePartialShots.setState({ [e.id]: e.frameCount });
});

export interface PhotoIndex {
  /** The list on screen. Null before the first read. */
  photos: CaptureSummary[] | null;
  /** Arrivals waiting behind "N new photos on the card." */
  pending: CaptureSummary[];
  error: string | null;
  /** Rows read and rows on the card while the first read runs. Null when it is done. */
  reading: { have: number; total: number } | null;
  reveal: () => void;
  /** A photo was deleted or changed here; keep the list honest without moving it. */
  update: (id: string, patch: Partial<CaptureSummary> | null) => void;
}

interface Walk {
  mode: 'replace' | 'merge';
  /** The shot KINO just reported, by folder name: the head is re-read until it is listed. */
  want: string | null;
}

/**
 * The card's index, paged the way the wire contract asks. The first read
 * fills the list page by page. Arrivals while browsing wait behind one line
 * rather than pushing the grid down, and cost one page, not the card.
 */
export function usePhotoIndex(): PhotoIndex {
  const [photos, setPhotos] = useState<CaptureSummary[] | null>(null);
  const [pending, setPending] = useState<CaptureSummary[]>([]);
  const [error, setError] = useState<string | null>(null);
  const [reading, setReading] = useState<PhotoIndex['reading']>(null);
  const alive = useRef(true);
  const shownRef = useRef<CaptureSummary[] | null>(null);
  shownRef.current = photos;
  const pendingRef = useRef<CaptureSummary[]>([]);
  pendingRef.current = pending;

  const walk = useCallback(async ({ mode, want }: Walk) => {
    const dev = getDevice();
    if (!dev) return;
    const live = () => alive.current;
    try {
      const limit = galleryPageRequest(useDeviceStore.getState().limits);
      const shown = shownRef.current;
      if (mode === 'merge' && shown !== null) {
        const known = new Set(shown.map((p) => p.id));
        let head = await readNewest(dev, { limit, want, alive: live });
        // More arrived than one page holds: walk down to the list on screen.
        if (head.length > 0 && known.size > 0 && !head.some((p) => known.has(p.id))) {
          head = (await readCardIndex(dev, { limit, cap: INDEX_CAP, alive: live, until: (page) => page.some((p) => known.has(p.id)) })).items;
        }
        if (!alive.current) return;
        setError(null);
        const seen = new Set<string>();
        const onCard = [...head, ...pendingRef.current, ...shown].filter((p) => (seen.has(p.id) ? false : (seen.add(p.id), true)));
        const merged = mergeArrivals(shown, onCard);
        setPhotos(merged.kept);
        setPending(merged.pending);
        return;
      }
      const { items: all } = await readCardIndex(dev, {
        limit,
        cap: INDEX_CAP,
        alive: live,
        onPage: (items, total) => {
          if (!alive.current) return;
          setPhotos([...items]);
          setReading(total !== null && items.length < Math.min(total, INDEX_CAP) ? { have: items.length, total } : null);
        },
      });
      if (!alive.current) return;
      setError(null);
      setPhotos(all);
      setPending([]);
    } catch (err) {
      if (alive.current) setError(err instanceof Error ? err.message : String(err));
    } finally {
      if (alive.current) setReading(null);
    }
  }, []);
  // One walk at a time on the link; a burst of captures folds into one more.
  const load = useMemo(
    () => singleFlight(walk, (a, b): Walk => ({ mode: a.mode === 'replace' || b.mode === 'replace' ? 'replace' : 'merge', want: b.want ?? a.want })),
    [walk],
  );

  useEffect(() => {
    alive.current = true;
    void load({ mode: 'replace', want: null });
    return () => {
      alive.current = false;
    };
  }, [load]);

  useEffect(() => onCaptureEvent((e) => void load({ mode: 'merge', want: e.captureUuid ?? null })), [load]);

  const reveal = useCallback(() => {
    setPhotos((shown) => [...pending, ...(shown ?? [])]);
    setPending([]);
  }, [pending]);

  const update = useCallback((id: string, patch: Partial<CaptureSummary> | null) => {
    setPhotos((shown) => (shown ? (patch === null ? shown.filter((p) => p.id !== id) : shown.map((p) => (p.id === id ? { ...p, ...patch } : p))) : shown));
  }, []);

  return { photos, pending, error, reading, reveal, update };
}
