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

import { measureFrameMoves, movesToOffsets, SENSOR_BASE_W } from '@kino/media';
import type { CamOffset, FrameMove, LumaPlane } from '@kino/media';

/**
 * The width the frames are matched at. One pixel here is four sensor pixels
 * at the 1600-wide base; the parabola fit under it reads to a fraction, so
 * the answer lands within about a sensor pixel. Finer costs decode time on
 * every photograph opened and buys nothing a screen can show.
 */
export const MEASURE_W = 400;

export interface MeasuredOffsets {
  /** Offsets in frame order, for `buildAlignedFrames`: measured, or the prior when the measurement did not stand. */
  offsets: CamOffset[];
  /** True when every present frame measured and the offsets are this photograph's own. */
  measured: boolean;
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
export function offsetsFromMoves(moves: (FrameMove | null)[], prior: CamOffset[], present: boolean[], planeW: number): MeasuredOffsets {
  const complete = moves.every((m, i) => !present[i] || m !== null);
  if (!complete || present.filter(Boolean).length < 2) return { offsets: prior, measured: false };
  return { offsets: movesToOffsets(moves, planeW, SENSOR_BASE_W), measured: true };
}

/** The prior, as the moves' convention and scale: a correction negated, in plane pixels. */
export function priorMoves(prior: CamOffset[], planeW: number): ({ dx: number; dy: number } | null)[] {
  const k = planeW / SENSOR_BASE_W;
  return prior.map((o) => ({ dx: -o.x * k, dy: -o.y * k }));
}

/**
 * Measure a capture's decoded frames. `images` and `prior` are in frame
 * order; a null image is a camera that did not answer.
 */
export function measureOffsets(images: (HTMLImageElement | null)[], prior: CamOffset[]): MeasuredOffsets {
  const planes = images.map((img) => (img ? lumaPlane(img) : null));
  const present = planes.map((p) => p !== null);
  const planeW = planes.find((p) => p !== null)?.w ?? MEASURE_W;
  if (present.filter(Boolean).length < 2) return { offsets: prior, measured: false };
  try {
    const moves = measureFrameMoves(planes, { prior: priorMoves(prior, planeW) });
    return offsetsFromMoves(moves, prior, present, planeW);
  } catch {
    // Frames of two sizes: a folder with a mixed set. The prior still applies.
    return { offsets: prior, measured: false };
  }
}
