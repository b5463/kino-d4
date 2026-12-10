/**
 * Where the faces are, so the wigglegram can pin one.
 *
 * `measure.ts` matches the four frames on a window, and the window decides
 * what stays still. A centred window pins whatever has the most texture in
 * the middle of the picture; the reference reel pins the face, even when a
 * hat brim or a phone in a hand sits nearer the lens and fills the middle.
 * This finds the faces so the window can be theirs.
 *
 * The detector is pico (Markuš et al., "Object Detection with Pixel
 * Intensity Comparisons Organized in Decision Trees", 2014): a cascade of
 * depth-6 decision trees whose nodes compare two pixels of the candidate
 * window, read from the `facefinder` cascade Nenad Markus publishes under
 * the MIT licence (assets/facefinder, 468 trees, 240 KB). It needs no
 * matrix library and runs over a 400 px plane in a few milliseconds, which
 * is the whole reason it is here and a neural detector is not. This file is
 * a fresh implementation of the published algorithm over that cascade's
 * binary layout.
 *
 * It finds frontal and near-frontal faces of about 20 px and up. A face in
 * profile, or under a hat's shadow, may not register; then the caller keeps
 * its centred window and the photograph is no worse than before.
 */

import type { LumaPlane } from './measure';

export interface FaceCascade {
  /** Depth of every tree. */
  depth: number;
  trees: number;
  /** Per tree, 4 bytes per node (two pixel coordinates in 1/256 of the window), node 0 unused. */
  codes: Int8Array;
  /** Per tree, one prediction per leaf. */
  preds: Float32Array;
  /** Per tree, the running score below which the window is rejected. */
  thresholds: Float32Array;
}

/** One face: its centre and its size (the square's side), in plane pixels. */
export interface Face {
  x: number;
  y: number;
  size: number;
  /** Summed detection score of the cluster; higher is surer. */
  score: number;
}

export interface FindFacesOptions {
  /** Smallest face side, px. Default 20. */
  minSize?: number;
  /** Largest face side, px. Default: the plane's shorter side. */
  maxSize?: number;
  /** Window step as a fraction of its size. Default 0.1. */
  shift?: number;
  /** Size ratio between scales. Default 1.1. */
  scaleStep?: number;
  /** Clusters below this score are dropped. Default 20. */
  minScore?: number;
  /** Overlap at which two detections are the same face. Default 0.2. */
  overlap?: number;
}

/**
 * The cascade from its file bytes: an 8-byte header, then depth and tree
 * count as little-endian int32, then per tree the node codes (4 bytes a
 * node, the root's four omitted), the leaf predictions and the threshold.
 */
export function parseFaceCascade(bytes: Uint8Array): FaceCascade {
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (bytes.byteLength < 16) throw new RangeError('face cascade: too short');
  const depth = view.getInt32(8, true);
  const trees = view.getInt32(12, true);
  if (depth < 1 || depth > 10 || trees < 1 || trees > 10_000) throw new RangeError('face cascade: bad header');
  const leaves = 1 << depth;
  const perTree = 4 * leaves - 4 + 4 * leaves + 4;
  if (bytes.byteLength !== 16 + trees * perTree) throw new RangeError('face cascade: size does not match its header');
  const codes = new Int8Array(trees * 4 * leaves);
  const preds = new Float32Array(trees * leaves);
  const thresholds = new Float32Array(trees);
  let p = 16;
  for (let t = 0; t < trees; t += 1) {
    const base = t * 4 * leaves;
    for (let i = 4; i < 4 * leaves; i += 1) {
      codes[base + i] = view.getInt8(p);
      p += 1;
    }
    for (let i = 0; i < leaves; i += 1) {
      preds[t * leaves + i] = view.getFloat32(p, true);
      p += 4;
    }
    thresholds[t] = view.getFloat32(p, true);
    p += 4;
  }
  return { depth, trees, codes, preds, thresholds };
}

/**
 * The cascade's score for a window of side `s` centred at (c, r), or a
 * negative number once a stage rejects it.
 */
function classify(plane: LumaPlane, cascade: FaceCascade, r: number, c: number, s: number): number {
  const { data, w } = plane;
  const { depth, trees, codes, preds, thresholds } = cascade;
  const leaves = 1 << depth;
  const r256 = r * 256;
  const c256 = c * 256;
  let root = 0;
  let score = 0;
  for (let t = 0; t < trees; t += 1) {
    let idx = 1;
    for (let d = 0; d < depth; d += 1) {
      const n = root + 4 * idx;
      const p1 = ((r256 + (codes[n] ?? 0) * s) >> 8) * w + ((c256 + (codes[n + 1] ?? 0) * s) >> 8);
      const p2 = ((r256 + (codes[n + 2] ?? 0) * s) >> 8) * w + ((c256 + (codes[n + 3] ?? 0) * s) >> 8);
      idx = 2 * idx + ((data[p1] ?? 0) <= (data[p2] ?? 0) ? 1 : 0);
    }
    score += preds[t * leaves + idx - leaves] ?? 0;
    if (score <= (thresholds[t] ?? 0)) return -1;
    root += 4 * leaves;
  }
  return score - (thresholds[trees - 1] ?? 0);
}

interface Detection {
  r: number;
  c: number;
  s: number;
  q: number;
}

function overlapOf(a: Detection, b: Detection): number {
  const x0 = Math.max(a.c - a.s / 2, b.c - b.s / 2);
  const y0 = Math.max(a.r - a.s / 2, b.r - b.s / 2);
  const x1 = Math.min(a.c + a.s / 2, b.c + b.s / 2);
  const y1 = Math.min(a.r + a.s / 2, b.r + b.s / 2);
  const inter = Math.max(0, x1 - x0) * Math.max(0, y1 - y0);
  return inter / (a.s * a.s + b.s * b.s - inter);
}

/**
 * Merge overlapping detections into faces: the strongest first, everything
 * that overlaps it averaged into it, the scores summed. Exported for the
 * test; `findFaces` is the entry.
 */
export function clusterDetections(dets: Detection[], overlap: number, minScore: number): Face[] {
  const sorted = [...dets].sort((a, b) => b.q - a.q);
  const taken = new Array<boolean>(sorted.length).fill(false);
  const faces: Face[] = [];
  for (let i = 0; i < sorted.length; i += 1) {
    if (taken[i]) continue;
    const seed = sorted[i]!;
    let r = 0;
    let c = 0;
    let s = 0;
    let q = 0;
    let n = 0;
    for (let j = i; j < sorted.length; j += 1) {
      const d = sorted[j]!;
      if (taken[j] || overlapOf(seed, d) <= overlap) continue;
      taken[j] = true;
      r += d.r;
      c += d.c;
      s += d.s;
      q += d.q;
      n += 1;
    }
    if (q >= minScore) faces.push({ x: c / n, y: r / n, size: s / n, score: q });
  }
  return faces.sort((a, b) => b.score - a.score);
}

/** Every face in the plane, strongest first. */
export function findFaces(plane: LumaPlane, cascade: FaceCascade, options: FindFacesOptions = {}): Face[] {
  const minSize = Math.max(8, options.minSize ?? 20);
  const maxSize = options.maxSize ?? Math.min(plane.w, plane.h);
  const shift = options.shift ?? 0.1;
  // A step of 1 or less (or NaN) never reaches maxSize: the scan would not end.
  const asked = options.scaleStep ?? 1.1;
  const scaleStep = asked >= 1.01 ? asked : 1.01;
  const dets: Detection[] = [];
  for (let s = minSize; s <= maxSize; s *= scaleStep) {
    const step = Math.max(shift * s, 1);
    const edge = s / 2 + 1;
    for (let r = edge; r <= plane.h - edge; r += step) {
      for (let c = edge; c <= plane.w - edge; c += step) {
        const q = classify(plane, cascade, r | 0, c | 0, s | 0);
        if (q > 0) dets.push({ r, c, s, q });
      }
    }
  }
  return clusterDetections(dets, options.overlap ?? 0.2, options.minScore ?? 20);
}

/**
 * The window to measure on when faces were found: the faces' bounding box,
 * grown by `pad` of the largest face on each side (the hair, the shoulders:
 * the parts that move with the face), never narrower than `minFraction` of
 * the plane on either axis (a small face alone is too little texture for
 * the coarse levels of the match; the window is centre-weighted, so the
 * face still decides), shifted to stay inside the plane. Null when there is
 * no face worth pinning, and the caller keeps its centred window.
 */
export function faceWindow(
  faces: Face[],
  plane: { w: number; h: number },
  pad = 0.6,
  minFraction = 0.4,
): { x0: number; y0: number; x1: number; y1: number } | null {
  if (faces.length === 0) return null;
  const best = faces[0]!;
  // Faces of a comparable size to the strongest: the people in the picture,
  // not a poster on the wall behind them.
  const kept = faces.filter((f) => f.size >= best.size * 0.5 && f.score >= best.score * 0.25);
  const grow = best.size * pad;
  const span = (lo: number, hi: number, full: number): [number, number] => {
    const min = full * minFraction;
    if (hi - lo < min) {
      const mid = (lo + hi) / 2;
      lo = mid - min / 2;
      hi = mid + min / 2;
    }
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
  const [x0, x1] = span(Math.min(...kept.map((f) => f.x - f.size / 2)) - grow, Math.max(...kept.map((f) => f.x + f.size / 2)) + grow, plane.w);
  const [y0, y1] = span(Math.min(...kept.map((f) => f.y - f.size / 2)) - grow, Math.max(...kept.map((f) => f.y + f.size / 2)) + grow, plane.h);
  return { x0, y0, x1, y1 };
}
