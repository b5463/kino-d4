import { describe, expect, it } from 'vitest';
import { readFileSync } from 'node:fs';
import { clusterDetections, faceWindow, findFaces, parseFaceCascade } from '../src/faces';
import type { LumaPlane } from '../src/measure';

// The detector itself was checked against OpenCV's Haar cascade on the
// K4MERA reel frames (2026-12-04): the same faces within 2 px of centre at
// 560 wide, none where Haar finds none. Those frames are not ours to commit,
// so this file tests the file format, the clustering and the window, and
// that a plane with no face in it says so.
const cascadeBytes = () => new Uint8Array(readFileSync(new URL('../assets/facefinder', import.meta.url)));

describe('parseFaceCascade', () => {
  it('reads the shipped cascade', () => {
    const c = parseFaceCascade(cascadeBytes());
    expect(c.depth).toBe(6);
    expect(c.trees).toBe(468);
    expect(c.codes.length).toBe(468 * 4 * 64);
    expect(c.preds.length).toBe(468 * 64);
    expect(c.thresholds.length).toBe(468);
    expect(Array.from(c.thresholds).every((t) => Number.isFinite(t))).toBe(true);
    // Each tree's root node is the unused slot: four zeros.
    expect(Array.from(c.codes.slice(0, 4))).toEqual([0, 0, 0, 0]);
    expect(Array.from(c.codes.slice(256, 260))).toEqual([0, 0, 0, 0]);
  });

  it('refuses a file whose size does not match its header', () => {
    const bytes = cascadeBytes();
    expect(() => parseFaceCascade(bytes.subarray(0, bytes.length - 1))).toThrow(RangeError);
    expect(() => parseFaceCascade(new Uint8Array(8))).toThrow(RangeError);
  });
});

describe('clusterDetections', () => {
  it('merges overlapping windows into one face with the scores summed', () => {
    const faces = clusterDetections(
      [
        { r: 100, c: 100, s: 40, q: 10 },
        { r: 102, c: 101, s: 42, q: 8 },
        { r: 98, c: 103, s: 38, q: 6 },
        { r: 300, c: 300, s: 40, q: 4 },
      ],
      0.2,
      5,
    );
    expect(faces).toHaveLength(1);
    expect(faces[0]!.score).toBe(24);
    expect(faces[0]!.x).toBeCloseTo(101.33, 1);
    expect(faces[0]!.y).toBeCloseTo(100, 1);
    expect(faces[0]!.size).toBeCloseTo(40, 1);
  });

  it('keeps separate faces separate, strongest first', () => {
    const faces = clusterDetections(
      [
        { r: 100, c: 100, s: 40, q: 10 },
        { r: 300, c: 300, s: 40, q: 30 },
      ],
      0.2,
      5,
    );
    expect(faces.map((f) => f.score)).toEqual([30, 10]);
  });
});

describe('faceWindow', () => {
  it('is null without faces', () => {
    expect(faceWindow([], { w: 400, h: 500 })).toBeNull();
  });

  it('is the faces grown by the pad, at least the minimum fraction of the plane, inside it', () => {
    // One face at the top left corner: the window cannot start before 0, so
    // it slides right and down to keep its minimum width and height.
    const w = faceWindow([{ x: 20, y: 20, size: 30, score: 20 }], { w: 400, h: 500 })!;
    expect(w.x0).toBe(0);
    expect(w.x1).toBe(160);
    expect(w.y0).toBe(0);
    expect(w.y1).toBe(200);
  });

  it('spans two people and ignores the small face on the poster behind them', () => {
    const w = faceWindow(
      [
        { x: 150, y: 200, size: 80, score: 40 },
        { x: 290, y: 210, size: 70, score: 25 },
        { x: 380, y: 60, size: 20, score: 12 },
      ],
      { w: 400, h: 500 },
    )!;
    // 150 - 40 - 48 = 62 .. 290 + 35 + 48 = 373. Vertically 112 .. 293 is
    // 181 px, under the 200 px minimum, so it grows to 200 about its middle.
    expect(w).toEqual({ x0: 62, y0: 103, x1: 373, y1: 303 });
  });
});

describe('findFaces', () => {
  it('finds nothing in a plane without a face', () => {
    const w = 200;
    const h = 150;
    const data = new Uint8Array(w * h);
    let seed = 7;
    for (let i = 0; i < data.length; i += 1) {
      seed = (seed * 1103515245 + 12345) & 0x7fffffff;
      data[i] = ((i % w) * 255) / w + ((seed >> 16) % 32);
    }
    const plane: LumaPlane = { w, h, data };
    expect(findFaces(plane, parseFaceCascade(cascadeBytes()), { minScore: 3 })).toEqual([]);
  });

  it('ends when asked for a scale step that cannot grow', () => {
    const plane: LumaPlane = { w: 48, h: 48, data: new Uint8ClampedArray(48 * 48).fill(128) };
    const cascade = parseFaceCascade(cascadeBytes());
    for (const scaleStep of [1, 0.5, 0, Number.NaN]) {
      expect(findFaces(plane, cascade, { scaleStep })).toEqual([]);
    }
  });
});
