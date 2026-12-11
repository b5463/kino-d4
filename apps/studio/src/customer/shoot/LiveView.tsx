import { useEffect, useRef, useState } from 'react';
import type { CamId } from '@kino/kdp';
import { CAM_IDS, KinoUnsupportedError } from '@kino/kdp';
import { getDevice } from '../../app/session';
import { useDeviceBusy } from '../../state/deviceBusy';
import { LENS_POSITIONS } from '../physical/fieldBody';
import { liveHeld, trackLiveFrame } from './liveGate';

const GAP_MS = 120;
const RETRY_MS = 1500;
const STORE_KEY = 'kino.studio.live';

/** The line under a live view that has no picture, by how many frames in a row failed. */
export function liveLine(on: boolean, unsupported: boolean, failures: number, held: boolean): string | null {
  if (unsupported) return 'This KINO has no live view. Update KINO.';
  if (!on) return 'Live view is off.';
  if (held) return 'KINO is busy.';
  if (failures >= 3) return 'No live picture from this lens.';
  return null;
}

function readStored(): boolean {
  try {
    return localStorage.getItem(STORE_KEY) !== 'off';
  } catch {
    return true;
  }
}

/**
 * What the lens sees, live. One preview frame after another over USB, a few
 * a second. It starts with the page and stays off the link while anything
 * else holds it: a shot, an update, a save. The lens picked here is this
 * window's; KINO's own screen keeps its own.
 */
export function LiveView({ defaultCam }: { defaultCam: CamId }) {
  const [on, setOn] = useState(readStored);
  const [cam, setCam] = useState<CamId>(defaultCam);
  const [url, setUrl] = useState<string | null>(null);
  const [fps, setFps] = useState(0);
  const [failures, setFailures] = useState(0);
  const [unsupported, setUnsupported] = useState(false);
  const busy = useDeviceBusy((s) => s.owner !== null);
  const urlRef = useRef<string | null>(null);

  useEffect(() => {
    if (!on || unsupported || typeof URL.createObjectURL !== 'function') return;
    let alive = true;
    let count = 0;
    let t0 = performance.now();
    let failed = 0;
    const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));
    void (async () => {
      while (alive) {
        const dev = getDevice();
        if (!dev || liveHeld() || useDeviceBusy.getState().owner !== null || document.hidden) {
          await wait(200);
          continue;
        }
        try {
          const bytes = await trackLiveFrame(dev.previewFrame(cam));
          if (!alive) break;
          const next = URL.createObjectURL(new Blob([new Uint8Array(bytes)], { type: 'image/jpeg' }));
          if (urlRef.current) URL.revokeObjectURL(urlRef.current);
          urlRef.current = next;
          setUrl(next);
          if (failed !== 0) {
            failed = 0;
            setFailures(0);
          }
          count += 1;
          const dt = performance.now() - t0;
          if (dt > 1000) {
            setFps(Math.round((count * 1000) / dt));
            count = 0;
            t0 = performance.now();
          }
          await wait(GAP_MS);
        } catch (e) {
          if (!alive) break;
          if (e instanceof KinoUnsupportedError) {
            setUnsupported(true);
            break;
          }
          failed += 1;
          setFailures(failed);
          await wait(RETRY_MS);
        }
      }
    })();
    return () => {
      alive = false;
      setFps(0);
    };
  }, [on, cam, unsupported]);

  useEffect(
    () => () => {
      if (urlRef.current) URL.revokeObjectURL(urlRef.current);
    },
    [],
  );

  const toggle = () => {
    const next = !on;
    setOn(next);
    try {
      localStorage.setItem(STORE_KEY, next ? 'on' : 'off');
    } catch {
      // Private mode: the choice lasts for this window.
    }
  };

  const line = liveLine(on, unsupported, failures, busy && url === null);
  const at = CAM_IDS.indexOf(cam);

  return (
    <div className="c-live">
      <div className={`c-live-well${on && url && failures < 3 ? '' : ' is-idle'}`}>
        {url ? <img src={url} alt={`Live view, ${LENS_POSITIONS[at] ?? ''} lens`} /> : null}
        {line ? <span className="c-live-line">{line}</span> : null}
      </div>
      <div className="c-live-bar">
        <button type="button" className="c-word" aria-pressed={on} disabled={unsupported} onClick={toggle}>
          Live
        </button>
        <span className="c-live-lenses" role="group" aria-label="Lens for the live view">
          {CAM_IDS.map((id, i) => (
            <button key={id} type="button" className="c-word" aria-pressed={cam === id} aria-label={`${LENS_POSITIONS[i]} lens`} disabled={!on || unsupported} onClick={() => setCam(id)}>
              {i + 1}
            </button>
          ))}
        </span>
        <span className="c-live-rate">{on && fps > 0 ? `${fps} frames a second. Photos are full size.` : 'Preview only. Photos are full size.'}</span>
      </div>
    </div>
  );
}
