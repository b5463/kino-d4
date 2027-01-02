/**
 * The camera's own measurement of one photograph, for a renderer that is not
 * the camera.
 *
 * The body measures every wigglegram when it is opened (firmware
 * `calibrate.h`, `calib_measure()`, and `pure.c`, `pure_match_search()`):
 * each lens against the aiming lens, on a face when there is one and the
 * middle of the frame when there is not, and it turns a lens that is mounted
 * at an angle by the number a host wrote into `body.calibration.camN.rot`.
 * The Roll's baked WebP, MP4 and GIF played the four frames as they came off
 * the sensors, so the photograph on a guest's phone swam where the one on the
 * camera's glass stood still.
 *
 * This is that code again, line for line where the arithmetic is concerned:
 * the same window, the same two-stage sweep, the same second pass on the
 * finer plane, the same parabola, the same exposure bias, the same sign, and
 * the same shift worked out for where the window stands after the turn. It is
 * a second copy of `measure.ts`'s job on purpose. That one is Studio's
 * pyramid match and gives a slightly different answer; the point of this file
 * is that a roll and the camera show the same photograph.
 *
 * Like the rest of this package it has no pixels of its own and no
 * dependencies: the caller hands it 8-bit luma planes.
 */
import { SENSOR_BASE_W, type CamOffset } from './alignment';
import type { LumaPlane } from './measure';

/** `CAL_RANGE`: how far a lens can be out, in sweep pixels. */
export const CAMERA_MATCH_RANGE = 24;
/** `CAL_COARSE`: the sweep's stride. */
export const CAMERA_MATCH_COARSE = 4;
/** `CAL_FINE_RANGE`: the second pass, this far round the first, fine pixels. */
export const CAMERA_MATCH_FINE_RANGE = 4;
/** `CAL_STEP`: every second pixel on both axes. */
export const CAMERA_MATCH_STEP = 2;
/** `CAL_MIN_CONF`: below this the match did not stand out: a flat scene. */
export const CAMERA_MATCH_MIN_CONF = 0.1;
/** `CAL_FINE_W`: the width the camera loads a photograph at to measure it. */
export const CAMERA_FINE_W = 640;

/** `pure_match_params_t`. */
export interface MatchParams {
  /** The window of `a` to match on: [x0, x1) x [y0, y1). */
  x0: number;
  y0: number;
  x1: number;
  y1: number;
  step: number;
  range: number;
  coarse: number;
  guessDx: number;
  guessDy: number;
}

/** `pure_match_t`: `b` sampled at (x + dx, y + dy) matches `a` at (x, y). */
export interface Match {
  dx: number;
  dy: number;
  /** How far the best stood out from the coarse sweep's mean, 0..1. */
  conf: number;
}

type Pixels = Uint8Array | Uint8ClampedArray;

/* Mean absolute difference over the window, `bias` taken off `a` first. -1
 * when the shifted window leaves under 8 px on a side. */
function matchMad(a: Pixels, b: Pixels, w: number, h: number, p: MatchParams, dx: number, dy: number, bias: number): number {
  let { x0, y0, x1, y1 } = p;
  if (x0 + dx < 0) x0 = -dx;
  if (y0 + dy < 0) y0 = -dy;
  if (x1 + dx > w) x1 = w - dx;
  if (y1 + dy > h) y1 = h - dy;
  if (x1 - x0 < 8 || y1 - y0 < 8) return -1;
  let sum = 0;
  let n = 0;
  for (let y = y0; y < y1; y += p.step) {
    const ra = y * w;
    const rb = (y + dy) * w + dx;
    for (let x = x0; x < x1; x += p.step) {
      const d = a[ra + x]! - bias - b[rb + x]!;
      sum += d < 0 ? -d : d;
      n += 1;
    }
  }
  return n > 0 ? sum / n : -1;
}

/* The mean of the window, read the way matchMad reads it; C's integer
 * rounding kept. */
function matchMean(px: Pixels, w: number, p: MatchParams): number {
  let sum = 0;
  let n = 0;
  for (let y = p.y0; y < p.y1; y += p.step) {
    for (let x = p.x0; x < p.x1; x += p.step) {
      sum += px[y * w + x]!;
      n += 1;
    }
  }
  return n > 0 ? Math.floor((sum + Math.floor(n / 2)) / n) : 0;
}

/* The vertex of the parabola through (-1, lo), (0, mid), (1, hi), clamped to
 * half a pixel; 0 when the three do not make a trough. */
function matchVertex(lo: number, mid: number, hi: number): number {
  if (lo < 0 || hi < 0) return 0;
  const den = lo - 2 * mid + hi;
  if (den <= 0) return 0;
  return Math.min(0.5, Math.max(-0.5, (0.5 * (lo - hi)) / den));
}

/** `pure_match_search()`. Null where the C returns false. */
export function cameraMatchSearch(a: Pixels, b: Pixels, w: number, h: number, p: MatchParams): Match | null {
  if (w < 16 || h < 16 || p.step < 1 || p.coarse < 1 || p.range < 1) return null;
  if (p.x0 < 0 || p.y0 < 0 || p.x1 > w || p.y1 > h || p.x1 - p.x0 < 8 || p.y1 - p.y0 < 8) return null;
  if (p.range > w || p.range > h || Math.abs(p.guessDx) > w || Math.abs(p.guessDy) > h) return null;
  const bias = matchMean(a, w, p) - matchMean(b, w, p);

  // The coarse sweep: the whole reach around the guess.
  let best = -1;
  let sum = 0;
  let n = 0;
  let bx = p.guessDx;
  let by = p.guessDy;
  for (let dy = p.guessDy - p.range; dy <= p.guessDy + p.range; dy += p.coarse) {
    for (let dx = p.guessDx - p.range; dx <= p.guessDx + p.range; dx += p.coarse) {
      const s = matchMad(a, b, w, h, p, dx, dy, bias);
      if (s < 0) continue;
      sum += s;
      n += 1;
      if (best < 0 || s < best) {
        best = s;
        bx = dx;
        by = dy;
      }
    }
  }
  if (n === 0 || best < 0) return null;
  const mean = sum / n;
  const conf = mean > 0 ? (mean - best) / mean : 0;

  // Then every position around it that the stride skipped.
  const cx = bx;
  const cy = by;
  for (let dy = cy - p.coarse + 1; dy <= cy + p.coarse - 1; dy += 1) {
    for (let dx = cx - p.coarse + 1; dx <= cx + p.coarse - 1; dx += 1) {
      if (dx === cx && dy === cy) continue;
      const s = matchMad(a, b, w, h, p, dx, dy, bias);
      if (s >= 0 && s < best) {
        best = s;
        bx = dx;
        by = dy;
      }
    }
  }

  const fx = matchVertex(matchMad(a, b, w, h, p, bx - 1, by, bias), best, matchMad(a, b, w, h, p, bx + 1, by, bias));
  const fy = matchVertex(matchMad(a, b, w, h, p, bx, by - 1, bias), best, matchMad(a, b, w, h, p, bx, by + 1, bias));
  return { dx: bx + fx, dy: by + fy, conf };
}

/** RGB, 3 bytes a pixel, to the camera's matching luma: the panel's RGB565
 * precision and its 2/4/1 weights (`cal_luma()`), not Rec. 601. */
export function cameraLuma(rgb: Pixels, w: number, h: number): LumaPlane {
  const data = new Uint8Array(w * h);
  for (let i = 0, o = 0; i < data.length; i += 1, o += 3) {
    data[i] = (2 * (rgb[o]! & 0xf8) + 4 * (rgb[o + 1]! & 0xfc) + (rgb[o + 2]! & 0xf8)) >> 3;
  }
  return { w, h, data };
}

/* `cal_halve()`: a plane halved, two by two averaged. */
function halve(fine: LumaPlane): LumaPlane {
  const w = fine.w >> 1;
  const h = fine.h >> 1;
  const data = new Uint8Array(w * h);
  for (let y = 0; y < h; y += 1) {
    const a = 2 * y * fine.w;
    const b = a + fine.w;
    for (let x = 0; x < w; x += 1) {
      data[y * w + x] = (fine.data[a + 2 * x]! + fine.data[a + 2 * x + 1]! + fine.data[b + 2 * x]! + fine.data[b + 2 * x + 1]! + 2) >> 2;
    }
  }
  return { w, h, data };
}

/* C's `(int)(g >= 0 ? g + 0.5 : g - 0.5)`. */
function roundAway(g: number): number {
  return g >= 0 ? Math.floor(g + 0.5) : Math.ceil(g - 0.5);
}

export interface CameraMeasureInput {
  /**
   * One plane per lens, in lens order, the photograph filling the plane; null
   * for a lens with no frame. All the same size, both sides even. The camera
   * works at `CAMERA_FINE_W` wide.
   */
  fine: readonly (LumaPlane | null)[];
  /** The aiming lens: everything is measured against it. */
  ref: number;
  /** Where to look first, per lens, at the sensor base: the body's stored
   * calibration. Null sweeps round zero. */
  prior?: readonly CamOffset[] | null;
  /** Each lens's turn, degrees, clockwise positive. Absent is 0. */
  rot?: readonly number[] | null;
  /** The window to match on, as fractions of the frame: a face's. Absent is
   * the middle, a fifth in from each edge. */
  window?: { x0: number; y0: number; x1: number; y1: number } | null;
}

export interface CameraMeasured {
  /** The correction per lens at the sensor base, for `alignmentPlan()`; null
   * where the lens was not measured. The aiming lens is all zeros. */
  offsets: (CamOffset | null)[];
  /** How many lenses were measured against the aiming lens. */
  measured: number;
}

/**
 * `calib_measure()`: one photograph's lenses against the aiming lens.
 *
 * SIGN, as in the C: the search finds the (dx, dy) at which lens i sampled at
 * (x + dx, y + dy) matches the reference at (x, y), so its content sits +dx
 * to the right and the correction is -dx, taken after the lens's turn about
 * the middle of the frame.
 */
export function measureLikeCamera(input: CameraMeasureInput): CameraMeasured {
  const count = input.fine.length;
  const offsets: (CamOffset | null)[] = input.fine.map(() => null);
  const ref = input.fine[input.ref];
  if (ref === null || ref === undefined) return { offsets, measured: 0 };
  offsets[input.ref] = { x: 0, y: 0, rot: 0 };

  const fw = ref.w;
  const fh = ref.h;
  const coarseRef = halve(ref);
  const cw = coarseRef.w;
  const ch = coarseRef.h;
  const win = input.window ?? { x0: 0.2, y0: 0.2, x1: 0.8, y1: 0.8 };
  const clampTo = (v: number, hi: number): number => Math.min(hi, Math.max(0, Math.floor(v)));
  const p: MatchParams = {
    x0: clampTo(win.x0 * cw, cw),
    y0: clampTo(win.y0 * ch, ch),
    x1: clampTo(win.x1 * cw, cw),
    y1: clampTo(win.y1 * ch, ch),
    step: CAMERA_MATCH_STEP,
    range: CAMERA_MATCH_RANGE,
    coarse: CAMERA_MATCH_COARSE,
    guessDx: 0,
    guessDy: 0,
  };

  // Sensor pixels in one fine pixel, and in one of the sweep's.
  const fs = SENSOR_BASE_W / fw;
  const ws = 2 * fs;
  // The window's middle from the frame's, at the sensor base: the turn moves
  // whatever is not in the middle, and the shift is worked out for there.
  const wx = ((p.x0 + p.x1) / 2 - cw / 2) * ws;
  const wy = ((p.y0 + p.y1) / 2 - ch / 2) * ws;
  const guess = (sensorPx: number): number => {
    const g = -sensorPx / ws;
    return Number.isFinite(g) && Math.abs(g) <= cw ? roundAway(g) : 0;
  };

  let measured = 0;
  for (let i = 0; i < count; i += 1) {
    const plane = input.fine[i];
    if (i === input.ref || plane === null || plane === undefined) continue;
    if (plane.w !== fw || plane.h !== fh) continue;
    const prior = input.prior ?? null;
    const priorRef = prior?.[input.ref];
    const priorCam = prior?.[i];
    p.guessDx = priorRef !== undefined && priorCam !== undefined ? guess(priorCam.x - priorRef.x) : 0;
    p.guessDy = priorRef !== undefined && priorCam !== undefined ? guess(priorCam.y - priorRef.y) : 0;

    const m = cameraMatchSearch(coarseRef.data, halve(plane).data, cw, ch, p);
    if (m === null || m.conf < CAMERA_MATCH_MIN_CONF) continue;

    // Again on the fine plane, round that answer.
    let mx = m.dx * ws;
    let my = m.dy * ws;
    const f = cameraMatchSearch(ref.data, plane.data, fw, fh, {
      x0: p.x0 * 2,
      y0: p.y0 * 2,
      x1: p.x1 * 2,
      y1: p.y1 * 2,
      step: CAMERA_MATCH_STEP,
      range: CAMERA_MATCH_FINE_RANGE,
      coarse: 1,
      guessDx: roundAway(2 * m.dx),
      guessDy: roundAway(2 * m.dy),
    });
    if (f !== null) {
      mx = f.dx * fs;
      my = f.dy * fs;
    }

    const rot = input.rot?.[i] ?? 0;
    const a = (rot * Math.PI) / 180;
    const qx = wx + mx;
    const qy = wy + my;
    offsets[i] = {
      x: wx - (qx * Math.cos(a) - qy * Math.sin(a)),
      y: wy - (qx * Math.sin(a) + qy * Math.cos(a)),
      rot,
    };
    measured += 1;
  }
  return { offsets, measured };
}
