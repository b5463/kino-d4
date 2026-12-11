import { useEffect, useState } from 'react';
import type { CaptureSummary } from '@kino/kdp';
import { getDevice, onCaptureEvent } from '../../app/session';
import { readNewest } from '../../device/cardIndex';
import { getThumbUrl } from '../../device/media';
import { useDeviceStore } from '../../state/deviceStore';
import { clock } from '../copy';
import { PhotoView } from '../photos/PhotoView';
import { kindWord } from '../photos/photoGroups';
import { pauseLive } from './liveGate';

/** Shots kept in the strip. */
export const STRIP_LENGTH = 8;

/** The newest `n` of a card page, newest first. An id listed twice is shown once. */
export function newestShots<T extends { id: string; ts: number | null }>(items: T[], n: number = STRIP_LENGTH): T[] {
  const seen = new Set<string>();
  const once = items.filter((item) => (seen.has(item.id) ? false : (seen.add(item.id), true)));
  return once.sort((a, b) => (b.ts ?? 0) - (a.ts ?? 0)).slice(0, n);
}

/**
 * The last shots on the card, newest first, beside the live view. A shot
 * taken while this page is open lands at the head with a mark on it. A click
 * opens the photograph here, with the editor.
 */
export function Filmstrip({ onOpenPhotos }: { onOpenPhotos: () => void }) {
  const rollView = useDeviceStore((s) => s.roll);
  const [shots, setShots] = useState<CaptureSummary[] | null>(null);
  const [thumbs, setThumbs] = useState<Record<string, string>>({});
  const [fresh, setFresh] = useState<Set<string>>(() => new Set());
  const [open, setOpen] = useState<CaptureSummary | null>(null);
  const [failed, setFailed] = useState(false);

  useEffect(() => {
    let alive = true;
    // One read at a time on the link; a burst of shots folds into one more.
    // Local to this run of the effect, so an unmount never strands the next.
    let reading = false;
    let again = false;
    // The shot the camera just reported: the read repeats until the card lists it.
    let want: string | null = null;
    const read = async () => {
      if (reading) {
        again = true;
        return;
      }
      reading = true;
      try {
        do {
          again = false;
          const dev = getDevice();
          if (!dev) return;
          // The card lists newest first, so the strip is the head of page one.
          const asked = want;
          const items = await readNewest(dev, { limit: STRIP_LENGTH, want: asked, alive: () => alive });
          if (!alive) return;
          if (want === asked) want = null;
          const list = newestShots(items);
          setShots(list);
          setFailed(false);
          for (const shot of list) {
            if (!alive) return;
            try {
              const url = await getThumbUrl(dev, shot.id);
              if (alive) setThumbs((t) => (t[shot.id] === url ? t : { ...t, [shot.id]: url }));
            } catch {
              // The cell stays empty; opening it still reads the frames.
            }
          }
        } while (again && alive);
      } catch {
        if (alive) setFailed(true);
      } finally {
        reading = false;
      }
    };
    void read();
    const off = onCaptureEvent((e) => {
      // The body names the event by its CAP number and the card by the folder's UUID.
      setFresh((f) => new Set(f).add(e.captureUuid ?? e.id).add(e.id));
      want = e.captureUuid ?? null;
      void read();
    });
    return () => {
      alive = false;
      off();
    };
  }, []);

  // An open photograph reads its frames off the card: the live view waits behind it.
  const viewing = open !== null;
  useEffect(() => (viewing ? pauseLive() : undefined), [viewing]);

  const rollActive = rollView?.active === true && rollView.roll !== null;

  return (
    <div className="c-strip-col" aria-label="Last shots">
      <p className="c-strip-head">
        <span>Last shots</span>
        <button type="button" className="c-word c-word--quiet" onClick={onOpenPhotos}>
          All photos
        </button>
      </p>
      {shots && shots.length === 0 && !failed ? <p className="c-quiet">No photos on the card yet.</p> : null}
      {failed ? <p className="c-quiet">Could not read the card. The next shot reads it again.</p> : null}
      <div className="c-strip-cells">
        {(shots ?? []).map((shot) => (
          <button
            key={shot.id}
            type="button"
            className={`c-strip-cell${fresh.has(shot.id) ? ' is-new' : ''}`}
            aria-label={`${kindWord(shot.kind)}${shot.ts !== null ? `, ${clock(shot.ts)}` : ''}${fresh.has(shot.id) ? ', new' : ''}`}
            onClick={() => setOpen(shot)}
          >
            {thumbs[shot.id] ? <img src={thumbs[shot.id]} alt="" /> : null}
            {fresh.has(shot.id) ? <span className="c-strip-new">New</span> : null}
            {shot.ts !== null ? <span className="c-strip-time">{clock(shot.ts)}</span> : null}
          </button>
        ))}
      </div>
      {open ? (
        <PhotoView
          key={open.id}
          summary={open}
          rollActive={rollActive}
          onClose={() => setOpen(null)}
          onChanged={(change) => {
            if (change === 'deleted') {
              setShots((s) => s?.filter((p) => p.id !== open.id) ?? s);
              setOpen(null);
            }
          }}
        />
      ) : null}
    </div>
  );
}
