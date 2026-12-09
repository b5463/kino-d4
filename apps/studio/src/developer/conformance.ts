// Protocol conformance suite: fires each command at the connected device
// and classifies the response. Green across the board is the acceptance
// bar for real P4 firmware — Studio is the test harness.
//
// The cases live in conformance/cases/, one file per command family; the
// order below is the run order, and later cases read what earlier ones set.

import type { KinoDevice } from '../device/KinoDevice';
import { KinoCommandError, KinoTimeoutError, KinoUnsupportedError } from '@kino/kdp';
import type { Case, Ctx } from './conformance/shared';
import { ShapeError } from './conformance/shared';
import { sessionCases } from './conformance/cases/session';
import { statusCases } from './conformance/cases/status';
import { benchCases } from './conformance/cases/bench';
import { captureCases } from './conformance/cases/capture';
import { mediaCases } from './conformance/cases/media';
import { firmwareCases } from './conformance/cases/firmware';
import { cameraCases } from './conformance/cases/camera';
import { screenCases } from './conformance/cases/screen';
import { writesCases } from './conformance/cases/writes';

export type ConformanceStatus = 'pass' | 'shape' | 'unsupported' | 'timeout' | 'error' | 'skipped';

export interface ConformanceResult {
  name: string;
  active: boolean;
  status: ConformanceStatus;
  detail: string;
  ms: number;
}

/** In run order: GET_CAPABILITIES and GET_CAMERA_INFO set the gates later cases read. */
const CASES: Case[] = [
  ...sessionCases,
  ...statusCases,
  ...benchCases,
  ...captureCases,
  ...mediaCases,
  ...firmwareCases,
  ...cameraCases,
  ...screenCases,
  ...writesCases,
];

export function conformanceCaseCount(includeActive: boolean): number {
  return CASES.filter((c) => includeActive || !c.active).length;
}

export async function runConformance(
  dev: KinoDevice,
  includeActive: boolean,
  onProgress?: (done: number, total: number, current: string) => void,
): Promise<ConformanceResult[]> {
  const ctx: Ctx = {};
  const selected = CASES.filter((c) => includeActive || !c.active);
  const results: ConformanceResult[] = [];
  for (let i = 0; i < selected.length; i++) {
    const testCase = selected[i];
    onProgress?.(i, selected.length, testCase.name);
    const t0 = performance.now();
    try {
      const detail = await testCase.run(dev, ctx);
      results.push({
        name: testCase.name,
        active: testCase.active,
        status: detail.startsWith('skipped') ? 'skipped' : 'pass',
        detail,
        ms: Math.round(performance.now() - t0),
      });
    } catch (err) {
      const ms = Math.round(performance.now() - t0);
      if (err instanceof ShapeError) {
        results.push({ name: testCase.name, active: testCase.active, status: 'shape', detail: err.message, ms });
      } else if (err instanceof KinoTimeoutError) {
        results.push({ name: testCase.name, active: testCase.active, status: 'timeout', detail: 'no response', ms });
      } else if (err instanceof KinoUnsupportedError || (err instanceof KinoCommandError && err.code === 'UNKNOWN_CMD')) {
        // The client raises KinoUnsupportedError for UNSUPPORTED_COMMAND;
        // matching only the legacy UNKNOWN_CMD code reported every genuinely
        // unsupported command as 'error' instead of 'unsupported'.
        results.push({ name: testCase.name, active: testCase.active, status: 'unsupported', detail: err.message, ms });
      } else {
        results.push({
          name: testCase.name,
          active: testCase.active,
          status: 'error',
          detail: err instanceof Error ? err.message : String(err),
          ms,
        });
      }
    }
  }
  onProgress?.(selected.length, selected.length, 'done');
  return results;
}
