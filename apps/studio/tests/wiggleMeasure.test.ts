import { describe, expect, it } from 'vitest';
import { FACE_W, MEASURE_W, PIN_WINDOW, faceRect, offsetsFromMoves, pinRect, priorMoves } from '../src/utils/wiggleMeasure';
import { stepAt } from '../src/customer/shoot/useWiggleStep';

// The pixels are measured in packages/media (measure.test.ts). What Studio
// adds is the decision: when the measurement stands, when the calibration
// does, and that an export and the player cannot disagree about which.
const PRIOR = [
  { x: 4, y: -2, rot: 0 },
  { x: 0, y: 0, rot: 0 },
  { x: -4, y: 2, rot: 0.1 },
  { x: 8, y: 0, rot: 0 },
];

describe('offsetsFromMoves', () => {
  it('uses the measurement when every present frame measured', () => {
    const moves = [
      { dx: -3, dy: 0, rotDeg: 0, confidence: 0.5 },
      { dx: 0, dy: 0, rotDeg: 0, confidence: 1 },
      { dx: 3, dy: 0, rotDeg: 0, confidence: 0.5 },
      { dx: 6, dy: 0, rotDeg: 0, confidence: 0.4 },
    ];
    const out = offsetsFromMoves(moves, PRIOR, [true, true, true, true], MEASURE_W);
    expect(out.measured).toBe(true);
    // Centred on the mean (1.5), negated, at four sensor pixels per plane pixel.
    expect(out.offsets.map((o) => o.x)).toEqual([18, 6, -6, -18]);
  });

  it('falls back to the calibration as a whole when one frame did not measure', () => {
    const moves = [{ dx: -3, dy: 0, rotDeg: 0, confidence: 0.5 }, { dx: 0, dy: 0, rotDeg: 0, confidence: 1 }, null, { dx: 6, dy: 0, rotDeg: 0, confidence: 0.4 }];
    const out = offsetsFromMoves(moves, PRIOR, [true, true, true, true], MEASURE_W);
    expect(out.measured).toBe(false);
    expect(out.offsets).toBe(PRIOR);
  });

  it('ignores a missing camera and still measures the rest', () => {
    const moves = [{ dx: -3, dy: 0, rotDeg: 0, confidence: 0.5 }, { dx: 0, dy: 0, rotDeg: 0, confidence: 1 }, null, { dx: 3, dy: 0, rotDeg: 0, confidence: 0.4 }];
    const out = offsetsFromMoves(moves, PRIOR, [true, true, false, true], MEASURE_W);
    expect(out.measured).toBe(true);
    expect(out.offsets[2]).toEqual({ x: 0, y: 0, rot: 0 });
  });

  it('keeps the calibration with fewer than two frames', () => {
    const out = offsetsFromMoves([{ dx: 0, dy: 0, rotDeg: 0, confidence: 1 }, null, null, null], PRIOR, [true, false, false, false], MEASURE_W);
    expect(out.measured).toBe(false);
    expect(out.offsets).toBe(PRIOR);
  });
});

describe('priorMoves', () => {
  it('turns a sensor-base correction into a plane-pixel position', () => {
    // A +4 sensor-px correction means the content sits 4 px left, which is -1 at 400 wide.
    expect(priorMoves(PRIOR, MEASURE_W)[0]).toEqual({ dx: -1, dy: 0.5 });
  });
});

describe('stepAt', () => {
  it('holds every frame for the same number of paints at 10 fps on 60 Hz', () => {
    const paints = Array.from({ length: 120 }, (_, i) => i * (1000 / 60) + (i % 3) * 0.001);
    const steps = paints.map((t) => stepAt(t, 100, 6));
    const holds: number[] = [];
    let run = 1;
    for (let i = 1; i < steps.length; i += 1) {
      if (steps[i] === steps[i - 1]) run += 1;
      else {
        holds.push(run);
        run = 1;
      }
    }
    expect(new Set(holds)).toEqual(new Set([6]));
  });

  it('counts from the start, so a stall costs no drift', () => {
    expect(stepAt(0, 100, 6)).toBe(0);
    expect(stepAt(250, 100, 6)).toBe(2);
    expect(stepAt(1234, 100, 6)).toBe(12 % 6);
  });
});

describe('faceRect', () => {
  it('is null without a face', () => {
    expect(faceRect([], { w: FACE_W, h: 1000 }, MEASURE_W)).toBeNull();
  });

  it('scales the faces\' window from the face plane to the match plane', () => {
    // A face of 100 px at (400, 300) on the 800-wide plane: its window is
    // 220 wide (100 + 2 x 60 of pad) but the match needs 0.4 of the plane,
    // so 320 x 400, centred on the face; then halved to the 400-wide plane.
    const r = faceRect([{ x: 400, y: 300, size: 100, score: 30 }], { w: FACE_W, h: 1000 }, MEASURE_W)!;
    expect(r).not.toBeNull();
    expect(r.x0).toBeCloseTo(120, 0);
    expect(r.x1).toBeCloseTo(280, 0);
    expect(r.y0).toBeCloseTo(50, 0);
    expect(r.y1).toBeCloseTo(250, 0);
  });
});

describe('pinRect', () => {
  it('is PIN_WINDOW of each axis centred on the pin', () => {
    expect(PIN_WINDOW).toBe(0.4);
    // 0.4 of 400 x 300 is 160 x 120, centred on (200, 150).
    expect(pinRect({ x: 0.5, y: 0.5 }, { w: MEASURE_W, h: 300 })).toEqual({ x0: 120, y0: 90, x1: 280, y1: 210 });
  });

  it('slides the window inside the plane at an edge, same size', () => {
    const r = pinRect({ x: 0.02, y: 0.99 }, { w: MEASURE_W, h: 300 });
    expect(r).toEqual({ x0: 0, y0: 180, x1: 160, y1: 300 });
  });

  it('holds a pin outside 0..1 to the edge', () => {
    expect(pinRect({ x: -3, y: 7 }, { w: MEASURE_W, h: 300 })).toEqual({ x0: 0, y0: 180, x1: 160, y1: 300 });
  });
});
