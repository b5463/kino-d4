import { describe, expect, it } from 'vitest';
import { cameraLuma, cameraMatchSearch, measureLikeCamera, type LumaPlane } from '../src';

/** A textured plane: value noise, smooth enough for a sub-pixel trough. */
function scene(w: number, h: number): Float64Array {
  const out = new Float64Array(w * h);
  let seed = 7;
  const rand = (): number => {
    seed = (seed * 1664525 + 1013904223) >>> 0;
    return seed / 0xffffffff;
  };
  const waves = Array.from({ length: 24 }, () => ({
    fx: 0.02 + rand() * 0.25,
    fy: 0.02 + rand() * 0.25,
    p: rand() * 6.28,
    a: 10 + rand() * 20,
  }));
  for (let y = 0; y < h; y += 1) {
    for (let x = 0; x < w; x += 1) {
      let v = 128;
      for (const k of waves) v += k.a * Math.sin(x * k.fx + y * k.fy + k.p) * 0.3;
      out[y * w + x] = v;
    }
  }
  return out;
}

/** The scene seen by a lens whose content sits (dx, dy) to the right and down, `gain` brighter. */
function lens(src: Float64Array, w: number, h: number, dx: number, dy: number, gain = 0): LumaPlane {
  const data = new Uint8Array(w * h);
  for (let y = 0; y < h; y += 1) {
    for (let x = 0; x < w; x += 1) {
      const sx = Math.min(w - 1, Math.max(0, x - dx));
      const sy = Math.min(h - 1, Math.max(0, y - dy));
      data[y * w + x] = Math.min(255, Math.max(0, Math.round(src[sy * w + sx]! + gain)));
    }
  }
  return { w, h, data };
}

const W = 640;
const H = 480;
const src = scene(W, H);

describe('cameraMatchSearch', () => {
  it('finds a whole-pixel shift and ignores a brightness difference', () => {
    const a = lens(src, W, H, 0, 0);
    const b = lens(src, W, H, 9, -4, 18);
    const m = cameraMatchSearch(a.data, b.data, W, H, {
      x0: 128, y0: 96, x1: 512, y1: 384, step: 2, range: 24, coarse: 4, guessDx: 0, guessDy: 0,
    });
    expect(m).not.toBeNull();
    expect(m!.dx).toBeCloseTo(9, 1);
    expect(m!.dy).toBeCloseTo(-4, 1);
    expect(m!.conf).toBeGreaterThan(0.3);
  });

  it('refuses a window or a reach that does not fit the plane', () => {
    const a = lens(src, W, H, 0, 0);
    const base = { x0: 0, y0: 0, x1: 64, y1: 64, step: 2, range: 24, coarse: 4, guessDx: 0, guessDy: 0 };
    expect(cameraMatchSearch(a.data, a.data, W, H, { ...base, x1: W + 1 })).toBeNull();
    expect(cameraMatchSearch(a.data, a.data, W, H, { ...base, x1: 4 })).toBeNull();
    expect(cameraMatchSearch(a.data, a.data, W, H, { ...base, range: 0 })).toBeNull();
  });
});

describe('measureLikeCamera', () => {
  it('gives the correction at the sensor base, zero for the aiming lens', () => {
    // 640 wide is 2.5 sensor pixels a pixel: content 8 px right is -20 to correct.
    const fine = [lens(src, W, H, -12, 6), lens(src, W, H, 0, 0), lens(src, W, H, 8, 2), lens(src, W, H, 20, -4)];
    const { offsets, measured } = measureLikeCamera({ fine, ref: 1 });
    expect(measured).toBe(3);
    expect(offsets[1]).toEqual({ x: 0, y: 0, rot: 0 });
    expect(offsets[0]!.x).toBeCloseTo(30, 0);
    expect(offsets[0]!.y).toBeCloseTo(-15, 0);
    expect(offsets[2]!.x).toBeCloseTo(-20, 0);
    expect(offsets[2]!.y).toBeCloseTo(-5, 0);
    expect(offsets[3]!.x).toBeCloseTo(-50, 0);
    expect(offsets[3]!.y).toBeCloseTo(10, 0);
  });

  it('starts from the calibration: a shift past the sweep is found with a prior and not without', () => {
    // 70 px at 640 is 35 sweep pixels, beyond the 24 the sweep reaches.
    const fine = [lens(src, W, H, 0, 0), lens(src, W, H, 70, 0)];
    const prior = [{ x: 0, y: 0, rot: 0 }, { x: -170, y: 0, rot: 0 }];
    const found = measureLikeCamera({ fine, ref: 0, prior });
    expect(found.offsets[1]!.x).toBeCloseTo(-175, 0);
    const blind = measureLikeCamera({ fine, ref: 0 });
    const second = blind.offsets[1] ?? null;
    expect(second === null || Math.abs(second.x + 175) > 5).toBe(true);
  });

  it('leaves a flat frame unmeasured', () => {
    const flat: LumaPlane = { w: W, h: H, data: new Uint8Array(W * H).fill(90) };
    const { offsets, measured } = measureLikeCamera({ fine: [lens(src, W, H, 0, 0), flat], ref: 0 });
    expect(measured).toBe(0);
    expect(offsets[1]).toBeNull();
  });

  it('carries the turn, and works the shift out for the window after it', () => {
    const fine = [lens(src, W, H, 0, 0), lens(src, W, H, 8, 0)];
    const window = { x0: 0.5, y0: 0.2, x1: 0.9, y1: 0.8 };
    const straight = measureLikeCamera({ fine, ref: 0, window });
    const turned = measureLikeCamera({ fine, ref: 0, window, rot: [0, 1] });
    expect(turned.offsets[1]!.rot).toBe(1);
    // The window sits 320 sensor px right of the middle: a 1 degree turn moves
    // it about 5.6 px down, and the shift takes that back out.
    expect(turned.offsets[1]!.y - straight.offsets[1]!.y).toBeCloseTo(-Math.sin(Math.PI / 180) * (320 + 20), 0);
  });

  it('measures nothing without the aiming lens', () => {
    const r = measureLikeCamera({ fine: [lens(src, W, H, 0, 0), null], ref: 1 });
    expect(r.measured).toBe(0);
    expect(r.offsets).toEqual([null, null]);
  });
});

describe('cameraLuma', () => {
  it('weighs 2/4/1 at the precision of the panel', () => {
    const plane = cameraLuma(new Uint8Array([255, 255, 255, 7, 3, 7, 200, 100, 50]), 3, 1);
    expect(Array.from(plane.data)).toEqual([(2 * 248 + 4 * 252 + 248) >> 3, 0, (2 * 200 + 4 * 100 + 48) >> 3]);
  });
});
