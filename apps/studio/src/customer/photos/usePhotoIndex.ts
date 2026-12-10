import { create } from 'zustand';
import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import type { CaptureSummary } from '@kino/kdp';
import { getDevice, onCaptureEvent } from '../../app/session';
import { readCardIndex, singleFlight } from '../../device/cardIndex';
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
  reveal: () => void;
  /** A photo was deleted or changed here; keep the list honest without moving it. */
  update: (id: string, patch: Partial<CaptureSummary> | null) => void;
}

/**
 * The card's index, paged the way the wire contract asks. Arrivals while
 * browsing wait behind one line rather than pushing the grid down.
 */
export function usePhotoIndex(): PhotoIndex {
  const [photos, setPhotos] = useState<CaptureSummary[] | null>(null);
  const [pending, setPending] = useState<CaptureSummary[]>([]);
  const [error, setError] = useState<string | null>(null);
  const alive = useRef(true);
  const shownRef = useRef<CaptureSummary[] | null>(null);
  shownRef.current = photos;

  const walk = useCallback(async (mode: 'replace' | 'merge') => {
    const dev = getDevice();
    if (!dev) return;
    try {
      const limit = galleryPageRequest(useDeviceStore.getState().limits);
      const { items: all } = await readCardIndex(dev, { limit, cap: INDEX_CAP, alive: () => alive.current });
      if (!alive.current) return;
      setError(null);
      const shown = shownRef.current;
      if (mode === 'replace' || shown === null) {
        setPhotos(all);
        setPending([]);
        return;
      }
      const merged = mergeArrivals(shown, all);
      setPhotos(merged.kept);
      setPending(merged.pending);
    } catch (err) {
      if (alive.current) setError(err instanceof Error ? err.message : String(err));
    }
  }, []);
  // One walk at a time on the link; a burst of captures folds into one more.
  const load = useMemo(() => singleFlight(walk, (a, b) => (a === 'replace' || b === 'replace' ? 'replace' : 'merge')), [walk]);

  useEffect(() => {
    alive.current = true;
    void load('replace');
    return () => {
      alive.current = false;
    };
  }, [load]);

  useEffect(() => onCaptureEvent(() => void load('merge')), [load]);

  const reveal = useCallback(() => {
    setPhotos((shown) => [...pending, ...(shown ?? [])]);
    setPending([]);
  }, [pending]);

  const update = useCallback((id: string, patch: Partial<CaptureSummary> | null) => {
    setPhotos((shown) => (shown ? (patch === null ? shown.filter((p) => p.id !== id) : shown.map((p) => (p.id === id ? { ...p, ...patch } : p))) : shown));
  }, []);

  return { photos, pending, error, reveal, update };
}
