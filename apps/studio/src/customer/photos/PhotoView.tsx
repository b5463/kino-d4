import { useEffect, useMemo, useRef, useState } from 'react';
import { getDevice } from '../../app/session';
import type { KeyboardEvent as ReactKeyboardEvent, MouseEvent } from 'react';
import type { Pivot } from '@kino/kdp';
import type { CamOffset } from '@kino/media';
import { recipeName, supportsMediaPivot, supportsRollUpload, useDeviceFields } from '../../state/deviceStore';
import { useReducedMotion } from '../../hooks/useReducedMotion';
import type { LocalCapture } from '../../device/localImport';
import { alignedSources, buildGifBytes, buildMp4Bytes, buildZipBytes, saveBlob, savedLine } from '../../pages/Gallery/captureExports';
import { mp4Supported } from '../../utils/mp4Support';
import { ConfirmSheet } from '../Dialog';
import { Overflow } from '../looks/Overflow';
import { LENS_POSITIONS } from '../physical/fieldBody';
import { localFrames, useAlignedFrames } from '../shoot/useAlignedFrames';
import type { LocalSource, RawFrame } from '../shoot/useAlignedFrames';
import { FEELS, feelForFps, fpsForFeel, useWiggleStep } from '../shoot/useWiggleStep';
import { slotIndex } from '../../utils/camSlots';
import { AlignByHand } from './AlignByHand';
import { lensSequence, playingLenses, sequenceIn, toggleLens } from './wiggleEdit';
import type { WiggleEdit } from './wiggleEdit';
import { clock } from '../copy';
import { canSendToRoll, dayLabel, deleteQuestion, kindWord, lensesLine, pinAfterClick, pinHint, pinNote, saveOptions } from './photoGroups';
import type { PhotoLike, SaveFormat } from './photoGroups';

export type PhotoChange = 'favourite' | 'unfavourite' | 'deleted';

/**
 * One photograph, the page-wide. A wigglegram is already moving when it
 * opens, hard cuts, at the camera's feel and in the camera's loop, its four
 * frames measured against each other so the subject stays put; a four-up is
 * four frames in a row and one of them large. A click on the wigglegram pins
 * that point: the frames are re-measured on a window around it, and a camera
 * on firmware 0.4.73 or later keeps the pin in META.JSON. A click on the pin
 * removes it. Under the frame, the edit: which lenses play, the order, the
 * loop, the speed; Save writes exactly that. Save, Send to Roll, Favourite,
 * and the few things behind "…", where the lenses are aligned by hand.
 * Space pauses, arrows step, Escape closes.
 */
export function PhotoView({
  summary,
  local,
  rollActive,
  onClose,
  onChanged,
}: {
  summary: PhotoLike & { recipeIds?: string[] };
  /** A photo from a folder on this computer: nothing here may write to a card. */
  local?: LocalCapture;
  rollActive: boolean;
  onClose: () => void;
  onChanged: (change: PhotoChange) => void;
}) {
  const state = useDeviceFields('info', 'config', 'factoryRecipes', 'customRecipes', 'capabilities', 'capabilitiesState');
  const reduced = useReducedMotion();
  const localRaw = useMemo(() => (local ? localFrames(local.frames) : null), [local]);
  useEffect(() => () => localRaw?.forEach((f) => URL.revokeObjectURL(f.url)), [localRaw]);
  const localSource = useMemo<LocalSource | null>(() => (local && localRaw ? { raw: localRaw, info: local.info } : null), [local, localRaw]);
  // undefined: the card's own pin, if META.JSON has one. Set by a click on the frame.
  const [pin, setPin] = useState<Pivot | null | undefined>(undefined);
  // The hand alignment of this photograph, in frame order. Null: Studio measures.
  const [byHand, setByHand] = useState<CamOffset[] | null>(null);
  useEffect(() => {
    setPin(undefined);
    setByHand(null);
  }, [summary.id]);
  const loaded = useAlignedFrames(local ? null : summary.id, localSource, pin, byHand);
  const raw: RawFrame[] | null = loaded.raw;
  const info = loaded.info;
  const frames = loaded.frames;
  const present = frames?.filter((f): f is string => f !== null) ?? [];

  const [paused, setPaused] = useState(reduced);
  const [manual, setManual] = useState<number | null>(null);
  // The camera's own loop and speed to start with: what plays here is what it plays.
  const [edit, setEdit] = useState<WiggleEdit>(() => ({
    on: [true, true, true, true],
    reverse: false,
    bounce: state.config?.wiggle.loop === 'bounce',
    fps: state.config?.wiggle.fps ?? 10,
  }));
  const [aligning, setAligning] = useState(false);
  const [trim, setTrim] = useState(true);
  const [selectedFrame, setSelectedFrame] = useState(0);
  const [favourite, setFavourite] = useState(summary.favorite);
  const [deleteOpen, setDeleteOpen] = useState(false);
  const [note, setNote] = useState<string | null>(null);
  const [sent, setSent] = useState(false);
  const [mp4Ok, setMp4Ok] = useState(false);
  const closeRef = useRef<HTMLButtonElement>(null);
  const returnTo = useRef<HTMLElement | null>(null);

  const fps = edit.fps;
  // Lenses that have a frame, and the order one loop plays them in.
  const available = (frames ?? []).map((f, i) => (f !== null ? i : -1)).filter((i) => i >= 0);
  const sequence = lensSequence(available, edit);
  const step = useWiggleStep(fps, 'continuous', 'ltr', sequence.length, paused || manual !== null);
  const shownAt = (manual ?? step) % Math.max(sequence.length, 1);
  const shownLens = sequence[shownAt] ?? available[0] ?? 0;

  // Focus is taken once, when the view opens, and handed back once, when it
  // closes. Re-run with the key handler, it took the delete sheet's button
  // for the opener and never returned focus to the tile.
  useEffect(() => {
    returnTo.current = document.activeElement as HTMLElement | null;
    closeRef.current?.focus();
    return () => returnTo.current?.focus();
  }, []);

  // What the key handler reads, as of the last render: the frame on screen
  // moves ten times a second and must not re-bind the listener.
  const keys = useRef({ onClose, deleteOpen: deleteOpen || aligning, kind: summary.kind, count: sequence.length, step });
  keys.current = { onClose, deleteOpen: deleteOpen || aligning, kind: summary.kind, count: sequence.length, step };
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      const k = keys.current;
      if (k.deleteOpen) return;
      if (e.key === 'Escape') k.onClose();
      if (k.kind !== 'wiggle' || k.count < 2) return;
      if (e.key === ' ') {
        e.preventDefault();
        setManual(null);
        setPaused((p) => !p);
      }
      if (e.key === 'ArrowRight' || e.key === 'ArrowLeft') {
        e.preventDefault();
        const d = e.key === 'ArrowRight' ? 1 : -1;
        setManual((m) => ((m ?? keys.current.step) + d + k.count) % k.count);
      }
    };
    document.addEventListener('keydown', onKey);
    return () => document.removeEventListener('keydown', onKey);
  }, []);

  useEffect(() => {
    if (summary.kind === 'wiggle') void mp4Supported(800, 600).then(setMp4Ok);
  }, [summary.kind]);

  // The export moves the frames exactly as the player did: same measurement, same crop.
  const offsets = loaded.offsets;

  const save = async (format: SaveFormat) => {
    if (!raw) return;
    setNote(null);
    try {
      const sources = () => alignedSources(raw, trim ? offsets : null);
      // Hand the file over, then say which one: a save used to end in silence.
      const put = (name: string, blob: Blob) => {
        saveBlob(name, blob);
        setNote(savedLine(name));
      };
      // The loop on screen, as positions in the downloaded frames.
      const loop = sequenceIn(sequence, raw.map((f) => { const at = slotIndex(f.slot); return at >= 0 ? at : null; }));
      const order = loop.length >= 2 ? loop : undefined;
      if (format === 'mp4') put(`${summary.id}.mp4`, new Blob([(await buildMp4Bytes(await sources(), fps, order)) as BlobPart], { type: 'video/mp4' }));
      else if (format === 'gif') put(`${summary.id}.gif`, new Blob([buildGifBytes(await sources(), fps, order) as BlobPart], { type: 'image/gif' }));
      else if (format === 'one') {
        const blob = await sideBySide(await sources());
        if (blob) put(`${summary.id}.jpg`, blob);
      } else if (info) put(`${summary.id}.zip`, new Blob([buildZipBytes(raw, info) as BlobPart], { type: 'application/zip' }));
      else {
        raw.forEach((f) => saveBlob(`${summary.id}_${f.name}`, new Blob([f.data as BlobPart], { type: 'image/jpeg' })));
        setNote(`Saved ${raw.length} files to Downloads.`);
      }
    } catch {
      setNote("That didn't save. Try again.");
    }
  };

  const toggleFavourite = async () => {
    const dev = getDevice();
    if (!dev || local) return;
    const next = !favourite;
    setFavourite(next);
    try {
      await dev.mediaFavorite(summary.id, next);
      onChanged(next ? 'favourite' : 'unfavourite');
    } catch {
      setFavourite(!next);
      setNote("KINO didn't save that. Try again.");
    }
  };

  const sendToRoll = async () => {
    const dev = getDevice();
    if (!dev) return;
    try {
      await dev.uploadEnqueue(summary.id);
      setSent(true);
    } catch {
      setNote("Couldn't send. Try again later.");
    }
  };

  /**
   * A click on the playing frame pins that point. The click is read as
   * fractions of the frame shown; that frame is the aligned, cropped one,
   * which sits a few sensor pixels off the aiming lens's own, well inside the
   * 40 % window the match uses. The camera gets the same pin when its
   * firmware has MEDIA_PIVOT; older bodies and folders pin here only.
   */
  const pinAt = (e: MouseEvent<HTMLImageElement>) => {
    if (summary.kind !== 'wiggle' || present.length < 2) return;
    const r = e.currentTarget.getBoundingClientRect();
    if (r.width < 1 || r.height < 1) return;
    placePin(pinAfterClick({ x: (e.clientX - r.left) / r.width, y: (e.clientY - r.top) / r.height }, loaded.pin, r.height / r.width));
  };

  const placePin = (next: Pivot | null) => {
    setPin(next);
    setNote(pinNote(next, true));
    const dev = getDevice();
    if (!dev || local || !supportsMediaPivot(state)) return;
    dev.mediaPivot(summary.id, next).catch(() => setNote(pinNote(next, false)));
  };

  /** The pin without a pointer: Enter on the frame pins the centre, or removes the pin that is there. */
  const pinByKey = (e: ReactKeyboardEvent<HTMLDivElement>) => {
    if (e.key !== 'Enter' || summary.kind !== 'wiggle' || present.length < 2) return;
    e.preventDefault();
    placePin(loaded.pin ? null : { x: 0.5, y: 0.5 });
  };

  const remove = async () => {
    setDeleteOpen(false);
    const dev = getDevice();
    if (!dev) return;
    try {
      await dev.mediaDelete(summary.id);
      onChanged('deleted');
    } catch {
      setNote("KINO didn't delete this photo. Try again.");
    }
  };

  const looks = (summary.recipeIds ?? []).map((id) => recipeName(state, id));
  // A set with a lens missing says so; it is never passed off as four.
  const short = lensesLine(frames ? present.length : null);
  const metaLine = [
    summary.ts !== null ? `${dayLabel(summary.ts)} ${clock(summary.ts)}` : null,
    kindWord(summary.kind),
    short,
    summary.kind === 'wiggle' ? looks[0] : null,
    summary.kind === 'wiggle' ? feelForFps(fps) : null,
  ]
    .filter(Boolean)
    .join(' · ');
  const showSend = canSendToRoll(supportsRollUpload(state), rollActive, !local);

  return (
    <div className="c-photo" role="dialog" aria-modal="true" aria-label={`${kindWord(summary.kind)}${summary.ts !== null ? `, ${clock(summary.ts)}` : ''}`}>
      <div className="c-photo-inner">
        <div className="c-photo-head">
          <span>{metaLine}</span>
          <button ref={closeRef} type="button" className="c-photo-close c-word--quiet" onClick={onClose}>
            Close
          </button>
        </div>
        <div className="c-photo-stage">
          {!frames ? (
            <p className="c-photo-loading">{loaded.error ? "Can't show this one." : 'Reading the photo from the card…'}</p>
          ) : summary.kind === 'wiggle' ? (
            <>
              <div
                className="c-photo-frame"
                role="button"
                tabIndex={present.length < 2 ? -1 : 0}
                aria-label={loaded.pin ? 'Remove the pin' : 'Pin the centre'}
                onKeyDown={pinByKey}
              >
                <img src={frames[shownLens] ?? present[0]} alt={`${LENS_POSITIONS[shownLens]} lens, frame ${shownAt + 1} of ${sequence.length}`} onClick={pinAt} />
                {loaded.pin ? <span className="c-photo-pin" aria-hidden="true" style={{ left: `${loaded.pin.x * 100}%`, top: `${loaded.pin.y * 100}%` }} /> : null}
              </div>
              {/* The pin was reachable only through an aria-label. */}
              {present.length >= 2 ? <p className="c-quiet c-photo-hint">{pinHint(loaded.pin !== null && loaded.pin !== undefined)}</p> : null}
              {present.length >= 2 ? (
                <div className="c-edit" aria-label="Edit this wigglegram">
                  <div className="c-edit-row">
                    <span className="c-edit-label">Lenses</span>
                    <span className="c-edit-set" role="group" aria-label="Lenses that play">
                      {LENS_POSITIONS.map((pos, i) => (
                        <button
                          key={pos}
                          type="button"
                          className="c-word"
                          aria-pressed={available.includes(i) && edit.on[i] !== false}
                          aria-label={`${pos} lens`}
                          disabled={!available.includes(i)}
                          onClick={() => {
                            setManual(null);
                            setEdit((e) => ({ ...e, on: toggleLens(available, e.on, i) }));
                          }}
                        >
                          {i + 1}
                        </button>
                      ))}
                    </span>
                    <span className="c-edit-note">{playingLenses(available, edit.on).length} play. Two at least.</span>
                  </div>
                  <div className="c-edit-row">
                    <span className="c-edit-label">Order</span>
                    <span className="c-edit-set" role="group" aria-label="Order">
                      <button type="button" className="c-word" aria-pressed={!edit.reverse} onClick={() => setEdit((e) => ({ ...e, reverse: false }))}>
                        Left first
                      </button>
                      <button type="button" className="c-word" aria-pressed={edit.reverse} onClick={() => setEdit((e) => ({ ...e, reverse: true }))}>
                        Right first
                      </button>
                    </span>
                  </div>
                  <div className="c-edit-row">
                    <span className="c-edit-label">Loop</span>
                    <span className="c-edit-set" role="group" aria-label="Loop">
                      <button type="button" className="c-word" aria-pressed={!edit.bounce} onClick={() => setEdit((e) => ({ ...e, bounce: false }))}>
                        One way
                      </button>
                      <button type="button" className="c-word" aria-pressed={edit.bounce} onClick={() => setEdit((e) => ({ ...e, bounce: true }))}>
                        Back and forth
                      </button>
                    </span>
                  </div>
                  <div className="c-edit-row">
                    <span className="c-edit-label">Speed</span>
                    <span className="c-edit-set" role="group" aria-label="Speed">
                      {FEELS.map((f) => (
                        <button key={f.name} type="button" className="c-word" aria-pressed={feelForFps(edit.fps) === f.name} onClick={() => setEdit((e) => ({ ...e, fps: fpsForFeel(f.name) }))}>
                          {f.name}
                        </button>
                      ))}
                    </span>
                    <span className="c-edit-note">{edit.fps} frames a second.</span>
                  </div>
                  {byHand ? (
                    <div className="c-edit-row">
                      <span className="c-edit-label">Lenses</span>
                      <span className="c-edit-set">
                        <button type="button" className="c-word" onClick={() => setByHand(null)}>
                          Measure again
                        </button>
                      </span>
                      <span className="c-edit-note">Aligned by hand.</span>
                    </div>
                  ) : null}
                  {offsets ? (
                    <div className="c-edit-row">
                      <span className="c-edit-label">Frame</span>
                      <span className="c-edit-set" role="group" aria-label="Frame">
                        <button type="button" className="c-word" aria-pressed={trim} onClick={() => setTrim(true)}>
                          Trimmed
                        </button>
                        <button type="button" className="c-word" aria-pressed={!trim} onClick={() => setTrim(false)}>
                          Full
                        </button>
                      </span>
                      <span className="c-edit-note">Applies to what Save writes.</span>
                    </div>
                  ) : null}
                </div>
              ) : null}
            </>
          ) : (
            <>
              <div className="c-photo-fourup">
                {frames.map((url, i) =>
                  url ? (
                    <button key={i} type="button" aria-pressed={selectedFrame === i} aria-label={`${LENS_POSITIONS[i]} lens${looks[i] ? `, ${looks[i]}` : ''}`} onClick={() => setSelectedFrame(i)}>
                      <img src={url} alt="" />
                    </button>
                  ) : null,
                )}
              </div>
              {frames[selectedFrame] ? (
                <div className="c-photo-large">
                  <img src={frames[selectedFrame]!} alt={`${LENS_POSITIONS[selectedFrame]} lens, large`} />
                </div>
              ) : null}
            </>
          )}
        </div>
        <div className="c-photo-actions">
          {raw ? <Overflow trigger="Save" quiet={false} items={saveOptions(summary.kind, mp4Ok, raw.length).map((o) => ({ label: o.label, onSelect: () => void save(o.id) }))} /> : null}
          {showSend ? (
            <button type="button" className="c-word" disabled={sent} onClick={() => void sendToRoll()}>
              {sent ? 'Sent to the Roll' : 'Send to Roll'}
            </button>
          ) : null}
          {!local ? (
            <button type="button" className="c-word" aria-pressed={favourite} onClick={() => void toggleFavourite()}>
              {favourite ? 'Favourite ●' : 'Favourite'}
            </button>
          ) : null}
          {!local ? (
            <Overflow
              items={[
                { label: favourite ? 'Unfavourite' : 'Favourite', onSelect: () => void toggleFavourite() },
                ...(raw && raw.length >= 2 ? [{ label: 'Align lenses by hand', onSelect: () => setAligning(true) }] : []),
                { label: 'Delete', warning: true, onSelect: () => setDeleteOpen(true) },
              ]}
            />
          ) : null}
          {note ? <span className="c-mark">{note}</span> : null}
        </div>
      </div>
      {aligning && raw ? <AlignByHand frames={raw} start={offsets} onUse={setByHand} onClose={() => setAligning(false)} /> : null}
      <ConfirmSheet open={deleteOpen} confirmLabel="Delete" warning onCancel={() => setDeleteOpen(false)} onConfirm={() => void remove()}>
        <p>{deleteQuestion(present.length || 4)}</p>
      </ConfirmSheet>
    </div>
  );
}

/** The four frames side by side as one image, in lens order, no labels. */
async function sideBySide(sources: (HTMLImageElement | HTMLCanvasElement)[]): Promise<Blob | null> {
  if (sources.length === 0) return null;
  const w = sources[0] instanceof HTMLImageElement ? sources[0].naturalWidth : sources[0]!.width;
  const h = sources[0] instanceof HTMLImageElement ? sources[0].naturalHeight : sources[0]!.height;
  const canvas = document.createElement('canvas');
  canvas.width = w * sources.length;
  canvas.height = h;
  const ctx = canvas.getContext('2d')!;
  sources.forEach((s, i) => ctx.drawImage(s, i * w, 0, w, h));
  return new Promise((resolve) => canvas.toBlob(resolve, 'image/jpeg', 0.92));
}
