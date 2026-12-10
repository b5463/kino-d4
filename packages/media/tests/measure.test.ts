import { describe, expect, it } from 'vitest';
import { measureFrameMoves, movesToOffsets, type LumaPlane } from '../src/measure';
import { alignmentPlan } from '../src/alignment';

const W = 400;
const H = 300;

/** A smooth, structured scene: sums of sinusoids plus a few soft blobs, so sub-pixel sampling is honest. */
function scene(seed = 1): Float32Array {
  const out = new Float32Array(W * H);
  let s = seed;
  const rnd = () => {
    s = (s * 1103515245 + 12345) & 0x7fffffff;
    return s / 0x7fffffff;
  };
  const waves = Array.from({ length: 12 }, () => ({ fx: (rnd() - 0.5) * 0.25, fy: (rnd() - 0.5) * 0.25, ph: rnd() * 6.28, a: 10 + rnd() * 20 }));
  const blobs = Array.from({ length: 14 }, () => ({ x: rnd() * W, y: rnd() * H, r: 8 + rnd() * 30, a: (rnd() - 0.5) * 120 }));
  for (let y = 0; y < H; y += 1) {
    for (let x = 0; x < W; x += 1) {
      let v = 128;
      for (const wv of waves) v += wv.a * Math.sin(wv.fx * x + wv.fy * y + wv.ph);
      for (const b of blobs) {
        const d2 = (x - b.x) ** 2 + (y - b.y) ** 2;
        v += b.a * Math.exp(-d2 / (2 * b.r * b.r));
      }
      out[y * W + x] = v;
    }
  }
  return out;
}

/** Bilinear sample with edge clamp. */
function sample(src: Float32Array, x: number, y: number): number {
  const cx = Math.min(W - 1.001, Math.max(0, x));
  const cy = Math.min(H - 1.001, Math.max(0, y));
  const x0 = Math.floor(cx);
  const y0 = Math.floor(cy);
  const fx = cx - x0;
  const fy = cy - y0;
  const i = y0 * W + x0;
  const v = (k: number): number => src[k] ?? 0;
  return (1 - fy) * ((1 - fx) * v(i) + fx * v(i + 1)) + fy * ((1 - fx) * v(i + W) + fx * v(i + W + 1));
}

/**
 * Exactly what Studio's canvas does with an alignment plan: translate the
 * picture by (dx, dy) and turn it rotDeg clockwise about its centre. Content
 * at p lands at c + R(rot)(p - c) + (dx, dy).
 */
function render(src: Float32Array, dx: number, dy: number, rotDeg: number, gain = 1, lift = 0): Float32Array {
  const out = new Float32Array(W * H);
  const t = (rotDeg * Math.PI) / 180;
  const cos = Math.cos(t);
  const sin = Math.sin(t);
  const cx = W / 2;
  const cy = H / 2;
  for (let y = 0; y < H; y += 1) {
    for (let x = 0; x < W; x += 1) {
      const u = x - dx - cx;
      const v = y - dy - cy;
      // Inverse rotation: R(-rot).
      const sx = cx + u * cos + v * sin;
      const sy = cy - u * sin + v * cos;
      out[y * W + x] = sample(src, sx, sy) * gain + lift;
    }
  }
  return out;
}

function plane(f: Float32Array): LumaPlane {
  const data = new Uint8ClampedArray(f.length);
  for (let i = 0; i < f.length; i += 1) data[i] = Math.round(f[i] ?? 0);
  return { w: W, h: H, data };
}

function centreDiff(a: Float32Array, b: Float32Array): number {
  let sum = 0;
  let n = 0;
  for (let y = H * 0.3; y < H * 0.7; y += 1) {
    for (let x = W * 0.3; x < W * 0.7; x += 1) {
      sum += Math.abs((a[(y | 0) * W + (x | 0)] ?? 0) - (b[(y | 0) * W + (x | 0)] ?? 0));
      n += 1;
    }
  }
  return sum / n;
}

describe('measureFrameMoves', () => {
  const base = scene();

  it('finds a translation to a fraction of a pixel', () => {
    const moved = render(base, 7.4, -2.6, 0);
    const [a, b] = measureFrameMoves([plane(base), plane(moved)], { ref: 0 });
    expect(a).toEqual({ dx: 0, dy: 0, rotDeg: 0, confidence: 1 });
    expect(b).not.toBeNull();
    expect(Math.abs(b!.dx - 7.4)).toBeLessThan(0.3);
    expect(Math.abs(b!.dy + 2.6)).toBeLessThan(0.3);
    expect(Math.abs(b!.rotDeg)).toBeLessThan(0.1);
    expect(b!.confidence).toBeGreaterThan(0.3);
  });

  it('sees past an exposure difference between two sensors', () => {
    const moved = render(base, -5, 3, 0, 1.35, 18);
    const [, b] = measureFrameMoves([plane(base), plane(moved)], { ref: 0 });
    expect(b).not.toBeNull();
    expect(Math.abs(b!.dx + 5)).toBeLessThan(0.3);
    expect(Math.abs(b!.dy - 3)).toBeLessThan(0.3);
  });

  it('reads a small rotation as clockwise-positive and measures it', () => {
    const turned = render(base, 2, 1, 0.9);
    const [, b] = measureFrameMoves([plane(base), plane(turned)], { ref: 0 });
    expect(b).not.toBeNull();
    expect(Math.abs(b!.rotDeg - 0.9)).toBeLessThan(0.2);
    expect(Math.abs(b!.dx - 2)).toBeLessThan(0.4);
    expect(Math.abs(b!.dy - 1)).toBeLessThan(0.4);
  });

  it('reaches a large offset through the pyramid', () => {
    const moved = render(base, 38, -17, 0);
    const [, b] = measureFrameMoves([plane(base), plane(moved)], { ref: 0, range: 50 });
    expect(b).not.toBeNull();
    expect(Math.abs(b!.dx - 38)).toBeLessThan(0.5);
    expect(Math.abs(b!.dy + 17)).toBeLessThan(0.5);
  });

  it('chains four frames outward from the reference and steps over a missing one', () => {
    const f0 = render(base, -9, 0.5, 0);
    const f1 = render(base, -3, 0, 0);
    const f3 = render(base, 9, -0.5, 0);
    const moves = measureFrameMoves([plane(f0), plane(f1), null, plane(f3)], { ref: 1 });
    expect(moves[2]).toBeNull();
    expect(moves[1]).toEqual({ dx: 0, dy: 0, rotDeg: 0, confidence: 1 });
    expect(Math.abs(moves[0]!.dx + 6)).toBeLessThan(0.4);
    expect(Math.abs(moves[3]!.dx - 12)).toBeLessThan(0.5);
    expect(Math.abs(moves[0]!.dy - 0.5)).toBeLessThan(0.4);
    expect(Math.abs(moves[3]!.dy + 0.5)).toBeLessThan(0.4);
  });

  it('refuses a flat scene rather than guessing', () => {
    const flat = new Float32Array(W * H).fill(128);
    const noise = new Float32Array(W * H).map(() => 128 + (Math.random() - 0.5) * 2);
    const [, b] = measureFrameMoves([plane(flat), plane(noise)], { ref: 0 });
    expect(b).toBeNull();
  });

  it('gives one frame a neutral move and throws on mismatched sizes', () => {
    expect(measureFrameMoves([plane(base)])).toEqual([{ dx: 0, dy: 0, rotDeg: 0, confidence: 1 }]);
    expect(measureFrameMoves([])).toEqual([]);
    expect(() => measureFrameMoves([plane(base), { w: 200, h: 150, data: new Uint8Array(200 * 150) }])).toThrow(RangeError);
  });

  it('undoes the moves it measured when run through the alignment plan', () => {
    // Three frames as three sensors would give them: shifted, turned, and
    // exposed differently. The measurement sees the exposed frames; the
    // round trip is checked on the same geometry without the exposure, so
    // what is left is misalignment and nothing else.
    const geometry = [
      { dx: -6.3, dy: 1.2, rot: -0.5 },
      { dx: 0, dy: 0, rot: 0 },
      { dx: 6.1, dy: -0.8, rot: 0.6 },
    ];
    const exposed = [render(base, -6.3, 1.2, -0.5, 1.1, 5), base, render(base, 6.1, -0.8, 0.6, 0.9, -8)];
    const clean = geometry.map((g) => render(base, g.dx, g.dy, g.rot));
    const moves = measureFrameMoves(exposed.map(plane), { ref: 1 });
    // Offsets at the sensor base; the plan scales them back to W.
    const offsets = movesToOffsets(moves, W, 1600);
    const { perFrame } = alignmentPlan(W, H, offsets);
    const corrected = clean.map((f, i) => {
      const move = perFrame[i]!;
      return render(f, move.dx, move.dy, move.rotDeg);
    });
    // Centred on the mean, every corrected frame sits where the middle of the
    // three would: compare them to each other, not to the untouched base.
    expect(centreDiff(clean[0]!, clean[1]!)).toBeGreaterThan(15);
    expect(centreDiff(corrected[0]!, corrected[1]!)).toBeLessThan(1.0);
    expect(centreDiff(corrected[2]!, corrected[1]!)).toBeLessThan(1.0);
  });
});

describe('movesToOffsets', () => {
  it('negates, scales and centres, and leaves a null move neutral', () => {
    const offsets = movesToOffsets(
      [
        { dx: -4, dy: 1, rotDeg: 0.2, confidence: 0.5 },
        { dx: 0, dy: 0, rotDeg: 0, confidence: 1 },
        null,
        { dx: 8, dy: -1, rotDeg: -0.2, confidence: 0.4 },
      ],
      400,
      1600,
    );
    // Mean dx over the three present frames is 4/3; scale 4.
    expect(offsets[0]!.x).toBeCloseTo(-(-4 - 4 / 3) * 4, 6);
    expect(offsets[1]!.x).toBeCloseTo(-(0 - 4 / 3) * 4, 6);
    expect(offsets[3]!.x).toBeCloseTo(-(8 - 4 / 3) * 4, 6);
    expect(offsets[0]!.y).toBeCloseTo(-4, 6);
    expect(offsets[0]!.rot).toBeCloseTo(-0.2, 6);
    expect(offsets[2]).toEqual({ x: 0, y: 0, rot: 0 });
    const sum = offsets[0]!.x + offsets[1]!.x + offsets[3]!.x;
    expect(Math.abs(sum)).toBeLessThan(1e-9);
  });
});

describe('measureFrameMoves numerics', () => {
  // Pinned to the last digit: the window weights are cached per sweep, and the
  // cache must hand back the same vectors the uncached code computed. The full
  // window makes every shifted position clip differently, the hard case.
  it('returns the same moves bit for bit', () => {
    const base = scene(3);
    const frames = [render(base, -9.3, 4.1, 0.6), base, render(base, 11.2, -3.4, -0.8)].map(plane);
    const moves = measureFrameMoves(frames, { ref: 1, window: 1 });
    expect(JSON.stringify(moves)).toBe(PINNED_MOVES);
  });
});

const PINNED_MOVES = '[{"dx":-9.23632875316164,"dy":4.218403177805505,"rotDeg":0.6080144964924089,"confidence":0.9297673854076679},{"dx":0,"dy":0,"rotDeg":0,"confidence":1},{"dx":11.275122139001002,"dy":-3.3237332470778678,"rotDeg":-0.7890802416160522,"confidence":0.9154525993930356}]';
