/**
 * Measuring four frames of one moment against each other — where the subject
 * sits in each, so a player can pin it.
 *
 * A wigglegram reads as one scene rocking only when the subject stays put and
 * the background does the moving. A camera calibration (`alignment.ts`) fixes
 * the lens mounting, but it pins one distance: the plane the body was measured
 * at. A face at 60 cm sits at a different parallax from a wall at 3 m, so a
 * photograph taken closer or further than the calibration shot still swims on
 * a static correction. The reference this camera is measured against (a reel
 * of another four-lens camera, read frame by frame: hard cuts at 10 fps, a
 * 1-2-3-4-3-2 swing, no blending, the subject still to well under a pixel
 * while the background steps evenly) does it per photograph. So does this.
 *
 * ## What it measures
 *
 * Each adjacent pair of frames is matched on the middle of the picture — the
 * subject, in the photographs people take with this camera — by a weighted
 * sum of absolute differences (the middle of the window decides, its edges
 * vote) over a pyramid: a full sweep at a coarse level, then
 * ±2 at each finer one, then a parabola through the three best for a
 * sub-pixel answer. Exposure differs between four sensors, so each plane is
 * normalised to a common mean and contrast first; a camera that meters a
 * stop brighter would otherwise pull the match toward a wrong offset.
 *
 * Rotation is the vertical disagreement between the left and right thirds of
 * the window: parallax is horizontal, so a vertical shift that differs across
 * the picture is the sensor turned on its axis, not depth. Small angles only.
 *
 * ## It measures. It never guesses.
 *
 * A flat scene (a wall, a lens cap) gives a match surface with no minimum
 * worth the name. Its answer comes back `null`, and the caller keeps whatever
 * it had — the calibration, or nothing. A guessed offset moves the subject to
 * a place it never was, silently, on every photograph.
 *
 * ## Why here
 *
 * Studio aligns the preview and the exports on these numbers; the worker that
 * bakes the Roll's WebP and MP4 should align on the same ones, or a guest's
 * copy is a different photograph from the owner's. This module has no pixels
 * of its own — the caller hands it 8-bit luma planes — and no dependencies,
 * for the reason `sequence.ts` gives.
 */

/** One frame as 8-bit luma, row-major, `w * h` long. */
export interface LumaPlane {
  w: number;
  h: number;
  data: Uint8Array | Uint8ClampedArray;
}

/**
 * Where a frame's content sits relative to the reference frame, in the planes'
 * pixels: the subject the reference has at (x, y) is at (x + dx, y + dy) in
 * this frame, turned `rotDeg` clockwise about the picture's centre. The
 * correction that puts it back is the negative of each.
 */
export interface FrameMove {
  dx: number;
  dy: number;
  rotDeg: number;
  /** How far the best match stood out from the sweep, 0..1. */
  confidence: number;
}

export interface MeasureOptions {
  /** The frame everything is measured against. Default: the middle one. */
  ref?: number;
  /** How far a frame may be out, in the planes' pixels. Default: an eighth of the width. */
  range?: number;
  /** The fraction of each axis that forms the matching window, centred. Default 0.6. */
  window?: number;
  /** The matching window itself, in the planes' pixels: a face's, when one was found. Overrides `window`. */
  rect?: { x0: number; y0: number; x1: number; y1: number };
  /** A starting guess per frame, in the result's convention (a calibration, scaled). */
  prior?: ({ dx: number; dy: number } | null)[];
  /** Measure rotation as well. Default true. */
  rotation?: boolean;
  /** Below this the match did not stand out: the frame comes back null. Default 0.08. */
  minConfidence?: number;
}

/** Largest rotation this will report: anything beyond it is a mismatch, not a mount. */
export const MAX_ROT_DEG = 2;

interface Plane {
  w: number;
  h: number;
  data: Float32Array;
}

interface Rect {
  x0: number;
  y0: number;
  x1: number;
  y1: number;
}

/**
 * Measure every frame against the reference. `planes[i]` null means that
 * camera did not answer; its result is null and the chain steps over it.
 */
export function measureFrameMoves(
  planes: (LumaPlane | null)[],
  options: MeasureOptions = {},
): (FrameMove | null)[] {
  const present = planes
    .map((p, i) => (p && p.w >= 32 && p.h >= 32 ? i : -1))
    .filter((i) => i >= 0);
  const out: (FrameMove | null)[] = planes.map(() => null);
  if (present.length < 2) {
    if (present.length === 1) out[present[0]!] = { dx: 0, dy: 0, rotDeg: 0, confidence: 1 };
    return out;
  }
  const first = planes[present[0] ?? 0]!;
  const w = first.w;
  const h = first.h;
  if (present.some((i) => planes[i]!.w !== w || planes[i]!.h !== h)) {
    throw new RangeError('every frame must be the same size to be measured');
  }

  const ref = options.ref !== undefined && present.includes(options.ref) ? options.ref : present[Math.floor((present.length - 1) / 2)]!;
  const range = Math.max(2, Math.round(options.range ?? w / 8));
  const win = Math.min(1, Math.max(0.2, options.window ?? 0.6));
  const rotation = options.rotation ?? true;
  const minConf = options.minConfidence ?? 0.08;
  const centred: Rect = {
    x0: Math.round((w * (1 - win)) / 2),
    y0: Math.round((h * (1 - win)) / 2),
    x1: Math.round((w * (1 + win)) / 2),
    y1: Math.round((h * (1 + win)) / 2),
  };
  const rect = options.rect ? ownRect(options.rect, w, h, centred) : centred;

  const pyramids = new Map<number, Plane[]>();
  for (const i of present) pyramids.set(i, pyramid(normalise(planes[i]!, rect)));

  // Adjacent present frames, chained outward from the reference.
  const pairs: { a: number; b: number; move: FrameMove | null }[] = [];
  for (let k = 0; k + 1 < present.length; k += 1) {
    const a = present[k]!;
    const b = present[k + 1]!;
    const pa = options.prior?.[a];
    const pb = options.prior?.[b];
    const guess = pa && pb ? { dx: pb.dx - pa.dx, dy: pb.dy - pa.dy } : { dx: 0, dy: 0 };
    pairs.push({ a, b, move: measurePair(pyramids.get(a)!, pyramids.get(b)!, rect, guess, range, rotation, minConf) });
  }

  out[ref] = { dx: 0, dy: 0, rotDeg: 0, confidence: 1 };
  const at = present.indexOf(ref);
  // Forward: ref → ref+1 → ...
  let acc: FrameMove = out[ref]!;
  for (let k = at; k < pairs.length; k += 1) {
    const pair = pairs[k]!;
    const m = pair.move;
    if (!m) break;
    acc = { dx: acc.dx + m.dx, dy: acc.dy + m.dy, rotDeg: acc.rotDeg + m.rotDeg, confidence: Math.min(acc.confidence, m.confidence) };
    out[pair.b] = acc;
  }
  // Backward: ref → ref-1 → ...
  acc = out[ref]!;
  for (let k = at - 1; k >= 0; k -= 1) {
    const pair = pairs[k]!;
    const m = pair.move;
    if (!m) break;
    acc = { dx: acc.dx - m.dx, dy: acc.dy - m.dy, rotDeg: acc.rotDeg - m.rotDeg, confidence: Math.min(acc.confidence, m.confidence) };
    out[pair.a] = acc;
  }
  return out;
}

/**
 * A caller's window, clamped to the plane. Under 32 px on a side there is
 * nothing to match on at the coarse levels, and the centred window stands.
 */
function ownRect(r: { x0: number; y0: number; x1: number; y1: number }, w: number, h: number, fallback: Rect): Rect {
  const x0 = Math.max(0, Math.min(w, Math.round(r.x0)));
  const y0 = Math.max(0, Math.min(h, Math.round(r.y0)));
  const x1 = Math.max(0, Math.min(w, Math.round(r.x1)));
  const y1 = Math.max(0, Math.min(h, Math.round(r.y1)));
  if (x1 - x0 < 32 || y1 - y0 < 32) return fallback;
  return { x0, y0, x1, y1 };
}

/** Zero-mean, unit-contrast copy, measured over the matching window. */
function normalise(plane: LumaPlane, rect: Rect): Plane {
  const { w, h, data } = plane;
  let sum = 0;
  let sq = 0;
  let n = 0;
  for (let y = rect.y0; y < rect.y1; y += 1) {
    for (let x = rect.x0; x < rect.x1; x += 1) {
      const v = data[y * w + x] ?? 0;
      sum += v;
      sq += v * v;
      n += 1;
    }
  }
  const mean = n > 0 ? sum / n : 0;
  const sd = n > 0 ? Math.sqrt(Math.max(1e-6, sq / n - mean * mean)) : 1;
  const out = new Float32Array(w * h);
  const gain = 1 / sd;
  for (let i = 0; i < out.length; i += 1) out[i] = ((data[i] ?? 0) - mean) * gain;
  return { w, h, data: out };
}

/** Half-size planes down to about 100 px wide; index 0 is full size. */
function pyramid(p: Plane): Plane[] {
  const levels = [p];
  let cur = p;
  while (cur.w >= 200 && cur.h >= 100) {
    const w = cur.w >> 1;
    const h = cur.h >> 1;
    const data = new Float32Array(w * h);
    for (let y = 0; y < h; y += 1) {
      const r0 = 2 * y * cur.w;
      const r1 = r0 + cur.w;
      for (let x = 0; x < w; x += 1) {
        const d = cur.data;
        data[y * w + x] = 0.25 * ((d[r0 + 2 * x] ?? 0) + (d[r0 + 2 * x + 1] ?? 0) + (d[r1 + 2 * x] ?? 0) + (d[r1 + 2 * x + 1] ?? 0));
      }
    }
    cur = { w, h, data };
    levels.push(cur);
  }
  return levels;
}

/**
 * The weight of a window's pixels: a raised cosine on each axis, so the
 * middle of the window decides and its edges only vote. The subject of a
 * photograph stands in the middle and a little above it (a face over a
 * body), and a textured wall at the window's edge must not out-vote it. The
 * vertical centre sits at 45% of the window's height for that reason.
 */
function weights(from: number, to: number, centre: number): Float32Array {
  const n = to - from;
  const out = new Float32Array(Math.max(0, n));
  const half = Math.max(1, Math.max(centre - from, to - centre));
  for (let i = 0; i < n; i += 1) {
    const u = (from + i - centre) / half;
    out[i] = 0.5 + 0.5 * Math.cos(Math.PI * Math.max(-1, Math.min(1, u)));
  }
  return out;
}

interface WeightSlot {
  from: number;
  to: number;
  centre: number;
  w: Float32Array;
}

/**
 * The last weight vector per axis. A sweep asks for the same clipped span at
 * almost every position, and it used to allocate two arrays and run a cosine
 * per row and column each time. Same inputs, same function: the vectors are
 * the ones the uncached code produced. Callers only read them.
 */
const lastWeights: { x: WeightSlot | null; y: WeightSlot | null } = { x: null, y: null };

function cachedWeights(axis: 'x' | 'y', from: number, to: number, centre: number): Float32Array {
  const hit = lastWeights[axis];
  if (hit && hit.from === from && hit.to === to && hit.centre === centre) return hit.w;
  const w = weights(from, to, centre);
  lastWeights[axis] = { from, to, centre, w };
  return w;
}

/** Weighted mean absolute difference of `a` and `b` shifted by (dx, dy), over `rect` of `a`. */
function sad(a: Plane, b: Plane, rect: Rect, dx: number, dy: number, step: number): number {
  const x0 = Math.max(rect.x0, -dx);
  const y0 = Math.max(rect.y0, -dy);
  const x1 = Math.min(rect.x1, a.w - dx);
  const y1 = Math.min(rect.y1, a.h - dy);
  if (x1 - x0 < 8 || y1 - y0 < 8) return Number.POSITIVE_INFINITY;
  const wx = cachedWeights('x', x0, x1, (rect.x0 + rect.x1) / 2);
  const wy = cachedWeights('y', y0, y1, rect.y0 + (rect.y1 - rect.y0) * 0.45);
  let sum = 0;
  let n = 0;
  const w = a.w;
  for (let y = y0; y < y1; y += step) {
    const ra = y * w;
    const rb = (y + dy) * w + dx;
    const ky = wy[y - y0] ?? 0;
    for (let x = x0; x < x1; x += step) {
      const k = ky * (wx[x - x0] ?? 0);
      sum += k * Math.abs((a.data[ra + x] ?? 0) - (b.data[rb + x] ?? 0));
      n += k;
    }
  }
  return n > 0 ? sum / n : Number.POSITIVE_INFINITY;
}

interface Best {
  dx: number;
  dy: number;
  score: number;
  mean: number;
}

/** The integer (dx, dy) within `radius` of the centre at which `b` best matches `a`. */
function search(a: Plane, b: Plane, rect: Rect, cx: number, cy: number, radius: number, step: number): Best {
  let best: Best = { dx: cx, dy: cy, score: Number.POSITIVE_INFINITY, mean: 0 };
  let sum = 0;
  let n = 0;
  for (let dy = cy - radius; dy <= cy + radius; dy += 1) {
    for (let dx = cx - radius; dx <= cx + radius; dx += 1) {
      const s = sad(a, b, rect, dx, dy, step);
      if (!Number.isFinite(s)) continue;
      sum += s;
      n += 1;
      if (s < best.score) best = { dx, dy, score: s, mean: 0 };
    }
  }
  best.mean = n > 0 ? sum / n : 0;
  return best;
}

/** Parabola through the three scores around the best, per axis: the minimum to a fraction. */
function subpixel(a: Plane, b: Plane, rect: Rect, best: Best, step: number): { dx: number; dy: number } {
  const fit = (m: number, c: number, p: number): number => {
    const den = m - 2 * c + p;
    if (!Number.isFinite(m) || !Number.isFinite(p) || den <= 1e-9) return 0;
    return Math.max(-0.5, Math.min(0.5, (m - p) / (2 * den)));
  };
  const fx = fit(sad(a, b, rect, best.dx - 1, best.dy, step), best.score, sad(a, b, rect, best.dx + 1, best.dy, step));
  const fy = fit(sad(a, b, rect, best.dx, best.dy - 1, step), best.score, sad(a, b, rect, best.dx, best.dy + 1, step));
  return { dx: best.dx + fx, dy: best.dy + fy };
}

function scaleRect(rect: Rect, k: number): Rect {
  return { x0: Math.round(rect.x0 / k), y0: Math.round(rect.y0 / k), x1: Math.round(rect.x1 / k), y1: Math.round(rect.y1 / k) };
}

/** Frame `b` against frame `a`, both as pyramids. Null when the match is flat. */
function measurePair(
  pa: Plane[],
  pb: Plane[],
  rect: Rect,
  guess: { dx: number; dy: number },
  range: number,
  rotation: boolean,
  minConf: number,
): FrameMove | null {
  const top = pa.length - 1;
  const k = 1 << top;
  const a0 = pa[0]!;
  const b0 = pb[0]!;
  // The coarse sweep: the whole reach, every position, at the smallest level.
  let best = search(pa[top]!, pb[top]!, scaleRect(rect, k), Math.round(guess.dx / k), Math.round(guess.dy / k), Math.max(2, Math.ceil(range / k)), 1);
  const confidence = best.mean > 0 ? (best.mean - best.score) / best.mean : 0;
  if (!Number.isFinite(best.score) || confidence < minConf) return null;
  // Then ±2 around twice the previous answer at each finer level.
  for (let level = top - 1; level >= 0; level -= 1) {
    const r = scaleRect(rect, 1 << level);
    const step = level === 0 ? 2 : 1;
    best = search(pa[level]!, pb[level]!, r, best.dx * 2, best.dy * 2, 2, step);
    if (!Number.isFinite(best.score)) return null;
  }
  const fine = subpixel(a0, b0, rect, best, 2);

  let rotDeg = 0;
  const third = Math.floor((rect.x1 - rect.x0) / 3);
  if (rotation && third >= 24) {
    const left: Rect = { ...rect, x1: rect.x0 + third };
    const right: Rect = { ...rect, x0: rect.x1 - third };
    const bl = search(a0, b0, left, best.dx, best.dy, 2, 2);
    const br = search(a0, b0, right, best.dx, best.dy, 2, 2);
    if (Number.isFinite(bl.score) && Number.isFinite(br.score)) {
      const dl = subpixel(a0, b0, left, bl, 2);
      const dr = subpixel(a0, b0, right, br, 2);
      const span = (rect.x1 - third / 2) - (rect.x0 + third / 2);
      const deg = (Math.atan2(dr.dy - dl.dy, span) * 180) / Math.PI;
      rotDeg = Math.max(-MAX_ROT_DEG, Math.min(MAX_ROT_DEG, deg));
    }
  }
  return { dx: fine.dx, dy: fine.dy, rotDeg, confidence };
}

/**
 * The moves as `alignment.ts` offsets: negated (a correction, not a position),
 * scaled from the planes' width to the sensor base, and centred on the frames'
 * mean so the crop that survives them is the smallest and the picture stays
 * where it was framed. A null move is a neutral offset; a caller with a better
 * fallback (the calibration) substitutes it before calling this.
 */
export function movesToOffsets(
  moves: (FrameMove | null)[],
  planeW: number,
  sensorBaseW: number,
): { x: number; y: number; rot: number }[] {
  const scale = sensorBaseW / planeW;
  const have = moves.filter((m): m is FrameMove => m !== null);
  const n = have.length;
  const mx = n > 0 ? have.reduce((s, m) => s + m.dx, 0) / n : 0;
  const my = n > 0 ? have.reduce((s, m) => s + m.dy, 0) / n : 0;
  const mr = n > 0 ? have.reduce((s, m) => s + m.rotDeg, 0) / n : 0;
  return moves.map((m) => (m ? { x: -(m.dx - mx) * scale, y: -(m.dy - my) * scale, rot: -(m.rotDeg - mr) } : { x: 0, y: 0, rot: 0 }));
}
