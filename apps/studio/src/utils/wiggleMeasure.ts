// Per-photograph alignment: the four frames measured against each other on
// this computer, so the subject is pinned in every wigglegram Studio shows or
// exports, whatever distance it was shot at.
//
// The calibration (`wiggleRender.ts`, `captureOffsets`) corrects the mounting
// of the lenses; it pins the one distance the body was measured at. The
// reference these wigglegrams are judged against pins the subject of each
// photograph to under a pixel, and that takes a measurement per photograph.
// The arithmetic is `@kino/media`'s `measureFrameMoves` (no pixels of its
// own); this file turns decoded JPEGs into the luma planes it reads, and its
// moves into the offsets `alignmentPlan` already consumes.
//
// What the match pins is what sits in its window. The reference reel pins
// the face, even when a hat brim or a phone fills the middle of the frame;
// so the reference frame is searched for faces first (`@kino/media`'s
// `findFaces`, the pico cascade) and, when it has one, the window is the
// faces'. No face, and the window is the centred one it always was.

import { faceWindow, findFaces, measureFrameMoves, movesToOffsets, parseFaceCascade, SENSOR_BASE_W } from '@kino/media';
import type { CamOffset, Face, FaceCascade, FrameMove, LumaPlane } from '@kino/media';
import type { Pivot } from '@kino/kdp';
import facefinderUrl from '@kino/media/assets/facefinder?url';

/**
 * The window around a pinned point, as a fraction of each axis. The same
 * floor `faceWindow` keeps for a small face: narrower is too little texture
 * for the coarse levels of the match.
 */
export const PIN_WINDOW = 0.4;

/**
 * The width the frames are matched at. One pixel here is four sensor pixels
 * at the 1600-wide base; the parabola fit under it reads to a fraction, so
 * the answer lands within about a sensor pixel. Finer costs decode time on
 * every photograph opened and buys nothing a screen can show.
 */
export const MEASURE_W = 400;

/**
 * The width faces are looked for at. The detector's floor is a face of
 * about 20 px, and at MEASURE_W a face across a room (the reference reel's
 * portraits: 32 px in a 700 px frame) is under it. Twice the width is four
 * times the work, once per photograph: about 200 ms on a laptop.
 */
export const FACE_W = 800;

/**
 * Clusters under this did not stand out. On the reference reel at this
 * scale the smallest faces score 6 to 8 and a frame with no face in it
 * scores nothing above 3.
 */
export const FACE_MIN_SCORE = 5;

export interface MeasuredOffsets {
  /** Offsets in frame order, for `buildAlignedFrames`: measured, or the prior when the measurement did not stand. */
  offsets: CamOffset[];
  /** True when every present frame measured and the offsets are this photograph's own. */
  measured: boolean;
  /** True when the window was a face's. */
  face: boolean;
}

let cascade: Promise<FaceCascade | null> | null = null;

/**
 * The face cascade, fetched once from the bundle. Null when it cannot be
 * had (a build without the asset, a fetch that failed): the window stays
 * centred and the photograph is as it was before faces.
 */
export function loadFaceCascade(): Promise<FaceCascade | null> {
  cascade ??= fetch(facefinderUrl)
    .then(async (r) => (r.ok ? parseFaceCascade(new Uint8Array(await r.arrayBuffer())) : null))
    .catch(() => null);
  return cascade;
}

/**
 * The faces' window on `facePlane`, scaled to a plane `planeW` wide: the
 * rect `measureFrameMoves` takes. Null when there is no face to pin.
 */
export function faceRect(faces: Face[], facePlane: { w: number; h: number }, planeW: number): { x0: number; y0: number; x1: number; y1: number } | null {
  const win = faceWindow(faces, facePlane);
  if (!win) return null;
  const k = planeW / facePlane.w;
  return { x0: win.x0 * k, y0: win.y0 * k, x1: win.x1 * k, y1: win.y1 * k };
}

/**
 * The window to measure on when the owner pinned a point: PIN_WINDOW of
 * each axis centred on it, shifted to stay inside the plane. The pin is in
 * fractions of the frame, so this holds at any plane width.
 */
export function pinRect(pin: Pivot, plane: { w: number; h: number }): { x0: number; y0: number; x1: number; y1: number } {
  const span = (at: number, full: number): [number, number] => {
    const half = (full * PIN_WINDOW) / 2;
    let lo = Math.min(Math.max(at, 0), 1) * full - half;
    let hi = lo + 2 * half;
    if (lo < 0) {
      hi -= lo;
      lo = 0;
    }
    if (hi > full) {
      lo -= hi - full;
      hi = full;
    }
    return [Math.max(0, Math.round(lo)), Math.min(full, Math.round(hi))];
  };
  const [x0, x1] = span(pin.x, plane.w);
  const [y0, y1] = span(pin.y, plane.h);
  return { x0, y0, x1, y1 };
}

/** An image as 8-bit luma at MEASURE_W wide, through a canvas. */
export function lumaPlane(img: HTMLImageElement, width = MEASURE_W): LumaPlane {
  const w = Math.min(width, img.naturalWidth);
  const h = Math.max(1, Math.round((img.naturalHeight * w) / Math.max(1, img.naturalWidth)));
  const canvas = document.createElement('canvas');
  canvas.width = w;
  canvas.height = h;
  const ctx = canvas.getContext('2d', { willReadFrequently: true })!;
  ctx.imageSmoothingEnabled = true;
  ctx.imageSmoothingQuality = 'high';
  ctx.drawImage(img, 0, 0, w, h);
  const rgba = ctx.getImageData(0, 0, w, h).data;
  const data = new Uint8ClampedArray(w * h);
  for (let i = 0, j = 0; i < data.length; i += 1, j += 4) {
    // 601 weights, integer: enough for a matching surface.
    data[i] = ((rgba[j] ?? 0) * 77 + (rgba[j + 1] ?? 0) * 150 + (rgba[j + 2] ?? 0) * 29) >> 8;
  }
  return { w, h, data };
}

/**
 * The moves as offsets, or the prior.
 *
 * All or nothing: a measured frame is centred on the mean of the measured
 * frames, a prior one is not, and a wigglegram half on each would put the
 * subject in two places. A frame that did not measure (a flat scene, a frame
 * the chain could not reach) sends the whole photograph back to the
 * calibration, which is the honest answer the firmware gives too.
 */
export function offsetsFromMoves(moves: (FrameMove | null)[], prior: CamOffset[], present: boolean[], planeW: number, face = false): MeasuredOffsets {
  const complete = moves.every((m, i) => !present[i] || m !== null);
  if (!complete || present.filter(Boolean).length < 2) return { offsets: prior, measured: false, face: false };
  return { offsets: movesToOffsets(moves, planeW, SENSOR_BASE_W), measured: true, face };
}

/** The prior, as the moves' convention and scale: a correction negated, in plane pixels. */
export function priorMoves(prior: CamOffset[], planeW: number): ({ dx: number; dy: number } | null)[] {
  const k = planeW / SENSOR_BASE_W;
  return prior.map((o) => ({ dx: -o.x * k, dy: -o.y * k }));
}

/**
 * Measure a capture's decoded frames. `images` and `prior` are in frame
 * order; a null image is a camera that did not answer. With a `pin`, the
 * window is the pin's and no face is looked for. Otherwise, with a
 * `cascade`, the reference frame (the middle present one, as the match
 * picks it) is searched for faces and the window is theirs.
 */
export function measureOffsets(images: (HTMLImageElement | null)[], prior: CamOffset[], cascade: FaceCascade | null = null, pin: Pivot | null = null): MeasuredOffsets {
  const planes = images.map((img) => (img ? lumaPlane(img) : null));
  const present = planes.map((p) => p !== null);
  const first = planes.find((p) => p !== null);
  const planeW = first?.w ?? MEASURE_W;
  const have = images.filter((img): img is HTMLImageElement => img !== null);
  if (have.length < 2) return { offsets: prior, measured: false, face: false };
  let rect: { x0: number; y0: number; x1: number; y1: number } | null = null;
  if (pin && first) {
    rect = pinRect(pin, first);
  } else if (cascade) {
    const ref = have[Math.floor((have.length - 1) / 2)]!;
    const facePlane = lumaPlane(ref, FACE_W);
    rect = faceRect(findFaces(facePlane, cascade, { minScore: FACE_MIN_SCORE }), facePlane, planeW);
  }
  try {
    const moves = measureFrameMoves(planes, { prior: priorMoves(prior, planeW), rect: rect ?? undefined });
    return offsetsFromMoves(moves, prior, present, planeW, rect !== null && !pin);
  } catch {
    // Frames of two sizes: a folder with a mixed set. The prior still applies.
    return { offsets: prior, measured: false, face: false };
  }
}
