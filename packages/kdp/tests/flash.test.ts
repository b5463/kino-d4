import { describe, expect, it } from 'vitest';
import { CAM_IDS, flashBandRisk } from '../src/index';

const PHASES = { cam1: 0, cam2: 5000, cam3: 12000, cam4: 30000 };

describe('flashBandRisk', () => {
  it('a flash longer than one frame lights every window once, not twice', () => {
    const risk = flashBandRisk({ ...PHASES }, 33333, 8000, 20000, 50000);
    for (const cam of CAM_IDS) expect(risk.perCamCoverage[cam]).toBe(1);
    expect(risk.banded).toBe(false);
  });

  it('a pulse that crosses the frame boundary still wraps', () => {
    // Pulse 30000..36000 wraps to 30000..33333 and 0..2667; cam 1 reads 0..8000.
    const risk = flashBandRisk({ ...PHASES }, 33333, 8000, 30000, 6000);
    expect(risk.perCamCoverage.cam1).toBeCloseTo(2667 / 8000, 6);
  });
});
