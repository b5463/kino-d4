import { useEffect, useRef, useState } from 'react';
import type { KeyboardEvent as ReactKeyboardEvent } from 'react';
import type { CamCalibration, CamId } from '@kino/kdp';
import { CAM_IDS, NEUTRAL_CAL } from '@kino/kdp';
import type { CamOffset } from '@kino/media';
import { getDevice, refreshCalibration } from '../../app/session';
import { useDeviceStore } from '../../state/deviceStore';
import { LENS_POSITIONS } from '../physical/fieldBody';
import type { RawFrame } from '../shoot/useAlignedFrames';

/** Every lens is laid over this one. */
const REF: CamId = 'cam2';
/** How far a frame moves on its own photograph. A near subject sits 100 px and more apart between lenses. */
const LIMIT = { x: 400, y: 400, rot: 2 } as const;
/** What KINO's calibration stores. */
const KINO_LIMIT = 40;
const ROT_STEP = 0.05;

export type Nudge = Pick<CamCalibration, 'x' | 'y' | 'rot'>;

const still = (): Nudge => ({ x: 0, y: 0, rot: 0 });

/**
 * Where each lens starts: the alignment on screen (`start`, in frame order),
 * rewritten so the centre-left lens stands still. Zeros when nothing moved.
 */
export function startNudges(frames: { slot: CamId | null }[], start: CamOffset[] | null): Record<CamId, Nudge> {
  const out = { cam1: still(), cam2: still(), cam3: still(), cam4: still() };
  if (!start) return out;
  const refAt = frames.findIndex((f) => f.slot === REF);
  const ref = refAt >= 0 ? (start[refAt] ?? still()) : still();
  frames.forEach((f, i) => {
    const o = start[i];
    if (!f.slot || !o) return;
    out[f.slot] = { x: Math.round(o.x - ref.x), y: Math.round(o.y - ref.y), rot: Math.round((o.rot - ref.rot) * 100) / 100 };
  });
  return out;
}

/** The nudges as offsets in frame order: what the player and a save take. */
export function frameOffsets(frames: { slot: CamId | null }[], nudges: Record<CamId, Nudge>): CamOffset[] {
  return frames.map((f) => (f.slot ? { ...nudges[f.slot] } : still()));
}

/** One step of a nudge, clamped. Pixels are whole; the angle keeps two decimals. */
export function nudged(at: Nudge, key: keyof Nudge, by: number): Nudge {
  const max = LIMIT[key];
  const raw = Math.min(max, Math.max(-max, at[key] + by));
  return { ...at, [key]: key === 'rot' ? Math.round(raw * 100) / 100 : Math.round(raw) };
}

/** "+3", "-1", "0": a sign on everything but zero. */
export function signed(v: number, decimals = 0): string {
  const s = v.toFixed(decimals);
  return v > 0 ? `+${s}` : s;
}

function loadImage(url: string): Promise<HTMLImageElement> {
  return new Promise((resolve, reject) => {
    const img = new Image();
    img.onload = () => resolve(img);
    img.onerror = () => reject(new Error('decode failed'));
    img.src = url;
  });
}

/**
 * The lenses, aligned by hand on one photograph. One lens is laid over the
 * centre-left one as a difference: where the two agree the picture goes
 * black. Nudge until the subject is black, then use it: the player and every
 * save of this photograph take the numbers. A body that keeps a lens
 * calibration can store them too; the D1 body does not.
 */
export function AlignByHand({
  frames,
  start,
  onUse,
  onClose,
}: {
  frames: RawFrame[];
  /** The alignment on screen, in frame order. */
  start: CamOffset[] | null;
  onUse: (offsets: CamOffset[]) => void;
  onClose: () => void;
}) {
  const calibration = useDeviceStore((s) => s.calibration);
  const present = CAM_IDS.filter((id) => frames.some((f) => f.slot === id));
  const movable = present.filter((id) => id !== REF);
  const [cam, setCam] = useState<CamId>(() => movable[0] ?? 'cam1');
  const [images, setImages] = useState<Partial<Record<CamId, HTMLImageElement>> | null>(null);
  const [offsets, setOffsets] = useState<Record<CamId, Nudge>>(() => startNudges(frames, start));
  const [mix, setMix] = useState(false);
  const [busy, setBusy] = useState(false);
  const [note, setNote] = useState<string | null>(null);
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const closeRef = useRef<HTMLButtonElement>(null);

  useEffect(() => {
    closeRef.current?.focus();
  }, []);

  useEffect(() => {
    let cancelled = false;
    void Promise.all(frames.filter((f) => f.slot !== null).map(async (f) => ({ slot: f.slot as CamId, img: await loadImage(f.url) }))).then(
      (loaded) => {
        if (cancelled) return;
        const bySlot: Partial<Record<CamId, HTMLImageElement>> = {};
        for (const { slot, img } of loaded) bySlot[slot] = img;
        setImages(bySlot);
      },
      () => {
        if (!cancelled) setNote("Can't show this photo.");
      },
    );
    return () => {
      cancelled = true;
    };
  }, [frames]);

  const at = offsets[cam];

  useEffect(() => {
    const canvas = canvasRef.current;
    const ref = images?.[REF];
    const top = images?.[cam];
    if (!canvas || !ref || !top) return;
    const w = Math.min(ref.naturalWidth, 1600);
    const h = Math.round((ref.naturalHeight / ref.naturalWidth) * w);
    if (canvas.width !== w) canvas.width = w;
    if (canvas.height !== h) canvas.height = h;
    // Offsets are sensor pixels; the canvas may be smaller than the sensor.
    const scale = w / ref.naturalWidth;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.globalCompositeOperation = 'source-over';
    ctx.globalAlpha = 1;
    ctx.clearRect(0, 0, w, h);
    ctx.drawImage(ref, 0, 0, w, h);
    ctx.save();
    if (mix) ctx.globalAlpha = 0.5;
    else ctx.globalCompositeOperation = 'difference';
    ctx.translate(w / 2 + at.x * scale, h / 2 + at.y * scale);
    ctx.rotate((at.rot * Math.PI) / 180);
    ctx.drawImage(top, -w / 2, -h / 2, w, h);
    ctx.restore();
  }, [images, cam, at, mix]);

  const move = (key: keyof Nudge, by: number) => setOffsets((o) => ({ ...o, [cam]: nudged(o[cam], key, by) }));

  const onKey = (e: ReactKeyboardEvent<HTMLDivElement>) => {
    if (e.key === 'Escape') {
      e.stopPropagation();
      onClose();
      return;
    }
    const step = e.shiftKey ? 5 : 1;
    const by: Record<string, [keyof Nudge, number]> = {
      ArrowLeft: ['x', -step],
      ArrowRight: ['x', step],
      ArrowUp: ['y', -step],
      ArrowDown: ['y', step],
    };
    const hit = by[e.key];
    if (!hit) return;
    e.preventDefault();
    move(hit[0], hit[1]);
  };

  const applyToPhoto = () => {
    onUse(frameOffsets(frames, offsets));
    onClose();
  };

  const save = async () => {
    const dev = getDevice();
    if (!dev || !calibration) return;
    setBusy(true);
    setNote(null);
    try {
      const fit = (v: number) => Math.min(KINO_LIMIT, Math.max(-KINO_LIMIT, v));
      const merged = {} as Record<CamId, CamCalibration>;
      for (const id of CAM_IDS) {
        const o = offsets[id];
        merged[id] = { ...(calibration.cams[id] ?? NEUTRAL_CAL), x: fit(o.x), y: fit(o.y), rot: o.rot };
      }
      await dev.applyCalibration(merged);
      await refreshCalibration();
      applyToPhoto();
    } catch {
      setNote("KINO didn't save the alignment. Try again.");
    } finally {
      setBusy(false);
    }
  };

  const hasRef = present.includes(REF);
  const blocked = !hasRef ? 'This photo has no centre-left frame. The lenses are aligned against it.' : movable.length === 0 ? 'This photo has only one frame.' : null;

  return (
    <div className="c-align" role="dialog" aria-modal="true" aria-label="Align lenses by hand" onKeyDown={onKey}>
      <div className="c-photo-head">
        <span>Align lenses by hand</span>
        <button ref={closeRef} type="button" className="c-photo-close c-word--quiet" onClick={onClose}>
          Cancel
        </button>
      </div>
      {blocked ? (
        <p className="c-photo-loading">{blocked}</p>
      ) : (
        <div className="c-align-body">
          <div className="c-align-stage">{images ? <canvas ref={canvasRef} aria-label={`${LENS_POSITIONS[CAM_IDS.indexOf(cam)]} lens over the centre-left lens`} /> : <p className="c-photo-loading">Reading the photo…</p>}</div>
          <div className="c-edit">
            <div className="c-edit-row">
              <span className="c-edit-label">Lens</span>
              <span className="c-edit-set" role="group" aria-label="Lens to move">
                {movable.map((id) => (
                  <button key={id} type="button" className="c-word" aria-pressed={cam === id} aria-label={`${LENS_POSITIONS[CAM_IDS.indexOf(id)]} lens`} onClick={() => setCam(id)}>
                    {CAM_IDS.indexOf(id) + 1}
                  </button>
                ))}
              </span>
              <span className="c-edit-note">Over lens 2.</span>
            </div>
            <div className="c-edit-row">
              <span className="c-edit-label">Move</span>
              <span className="c-edit-set" role="group" aria-label="Move">
                <button type="button" className="c-word" aria-label="Left" onClick={() => move('x', -1)}>
                  ←
                </button>
                <button type="button" className="c-word" aria-label="Right" onClick={() => move('x', 1)}>
                  →
                </button>
                <button type="button" className="c-word" aria-label="Up" onClick={() => move('y', -1)}>
                  ↑
                </button>
                <button type="button" className="c-word" aria-label="Down" onClick={() => move('y', 1)}>
                  ↓
                </button>
              </span>
              <span className="c-edit-note">{`X ${signed(at.x)}  Y ${signed(at.y)} px. Arrow keys too; Shift moves 5.`}</span>
            </div>
            <div className="c-edit-row">
              <span className="c-edit-label">Turn</span>
              <span className="c-edit-set" role="group" aria-label="Turn">
                <button type="button" className="c-word" aria-label="Turn left" onClick={() => move('rot', -ROT_STEP)}>
                  ↺
                </button>
                <button type="button" className="c-word" aria-label="Turn right" onClick={() => move('rot', ROT_STEP)}>
                  ↻
                </button>
              </span>
              <span className="c-edit-note">{`${signed(at.rot, 2)}°`}</span>
            </div>
            <div className="c-edit-row">
              <span className="c-edit-label">View</span>
              <span className="c-edit-set" role="group" aria-label="View">
                <button type="button" className="c-word" aria-pressed={!mix} onClick={() => setMix(false)}>
                  Difference
                </button>
                <button type="button" className="c-word" aria-pressed={mix} onClick={() => setMix(true)}>
                  Mix
                </button>
              </span>
              <span className="c-edit-note">{mix ? 'Both frames, half each.' : 'Black where the two agree. Line up what should stand still.'}</span>
            </div>
          </div>
          <div className="c-photo-actions">
            <button type="button" className="c-word" disabled={busy} onClick={applyToPhoto}>
              Use on this photo
            </button>
            {calibration ? (
              <button type="button" className="c-word c-word--quiet" disabled={busy} onClick={() => void save()}>
                {busy ? 'Saving…' : 'Save to KINO too'}
              </button>
            ) : null}
            {note ? <span className="c-mark">{note}</span> : null}
          </div>
        </div>
      )}
    </div>
  );
}
