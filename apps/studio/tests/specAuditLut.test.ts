// Spec-audit sweep (Task 13) — the 02/07 checklist items that had no test.
// This file: `.cube` LUT import.
//
// Each `describe` below is one row of `docs/audit/STUDIO_SPEC_AUDIT.md`. Rows the
// audit found ALREADY PRESENT are cited there by file:line and are not
// re-tested here; what is left is the behaviour this task had to build, so
// every test in this file is the evidence column for a gap that was closed.
//
// The sweep is split over the specAudit*.test.ts files so vitest runs them in
// parallel workers; shared setup is in specAudit.helper.ts.
//
// Environment is node (see vite.config.ts), so anything rendered goes
// through `react-dom/server` and every component under test takes its data as
// props — the same rule the Roll panels follow.

import { describe, expect, it } from 'vitest';

import { parseCubeLut, DEVICE_LUT_SIZE } from '../src/recipes/cubeLut';

// ---------------------------------------------------------------------------
// 02 §14 — LUT support: `.cube` import, 17×17×17 device LUT
// ---------------------------------------------------------------------------

/**
 * A real `.cube` file, generated rather than pasted: at 17³ the data block is
 * 4,913 lines, and the point of the fixture is the size, not the numbers. The
 * ramp is the identity transform, so a parse can be checked entry by entry.
 */
function syntheticCube(size: number, title = 'KINO Bench Ramp'): string {
  const lines = [`TITLE "${title}"`, `LUT_3D_SIZE ${size}`, 'DOMAIN_MIN 0.0 0.0 0.0', 'DOMAIN_MAX 1.0 1.0 1.0', ''];
  const last = size - 1;
  for (let b = 0; b < size; b++) {
    for (let g = 0; g < size; g++) {
      for (let r = 0; r < size; r++) {
        lines.push(`${(r / last).toFixed(6)} ${(g / last).toFixed(6)} ${(b / last).toFixed(6)}`);
      }
    }
  }
  return lines.join('\n');
}

describe('02 §14 — .cube LUT import', () => {
  it('parses a 17×17×17 cube into a Float32Array of RGB triplets', () => {
    const lut = parseCubeLut(syntheticCube(DEVICE_LUT_SIZE));

    expect(lut.title).toBe('KINO Bench Ramp');
    expect(lut.size).toBe(17);
    expect(lut.data).toBeInstanceOf(Float32Array);
    expect(lut.data.length).toBe(17 * 17 * 17 * 3);

    // Red runs fastest — entry 0 is black, entry 1 is one red step.
    expect([lut.data[0], lut.data[1], lut.data[2]]).toEqual([0, 0, 0]);
    expect(lut.data[3]).toBeCloseTo(1 / 16, 5);
    // And the last entry is white.
    const end = lut.data.length - 3;
    expect(lut.data[end]).toBeCloseTo(1, 5);
    expect(lut.data[end + 2]).toBeCloseTo(1, 5);
  });

  it('takes a cube with comments, blank lines and CRLF endings', () => {
    const body = syntheticCube(DEVICE_LUT_SIZE)
      .split('\n')
      .flatMap((line, i) => (i === 0 ? ['# exported by some grading app', '', line] : [line]))
      .join('\r\n');
    expect(parseCubeLut(body).data.length).toBe(17 * 17 * 17 * 3);
  });

  it('rejects a cube that is not 17×17×17 and says what KINO wants', () => {
    expect(() => parseCubeLut(syntheticCube(33))).toThrow(/33×33×33/);
    expect(() => parseCubeLut(syntheticCube(33))).toThrow(/17×17×17/);
  });

  it('rejects a 1D LUT rather than reading its rows as a cube', () => {
    const text = ['TITLE "curve"', 'LUT_1D_SIZE 32', '0.0 0.0 0.0', '1.0 1.0 1.0'].join('\n');
    expect(() => parseCubeLut(text)).toThrow(/1D/);
  });

  it('rejects a file with no LUT_3D_SIZE at all', () => {
    expect(() => parseCubeLut('0.0 0.0 0.0\n1.0 1.0 1.0\n')).toThrow(/LUT_3D_SIZE/);
  });

  it('rejects a truncated data block and states both counts', () => {
    const full = syntheticCube(DEVICE_LUT_SIZE).split('\n');
    const short = full.slice(0, full.length - 10).join('\n');
    expect(() => parseCubeLut(short)).toThrow(/4913/);
    expect(() => parseCubeLut(short)).toThrow(/4903/);
  });

  it('rejects a row that is not three numbers', () => {
    const rows = syntheticCube(DEVICE_LUT_SIZE).split('\n');
    rows[8] = '0.5 not-a-number 0.5';
    expect(() => parseCubeLut(rows.join('\n'))).toThrow(/Line 9/);
  });
});
