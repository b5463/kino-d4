// CAMERA_PHASE: per-camera sensor phase offsets.

import { CAM_IDS, Evt, decodeJson } from '@kino/kdp';
import type { CamId, Frame, LogSource } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { respond, respondError, sendEvent } from './outbound';

export function phaseSnapshot(d: MockKinoDevice, aligned: boolean) {
  const cams = CAM_IDS.map((cam) => ({ cam, phaseUs: Math.round(d.effectivePhaseUs(cam)) }));
  const values = cams.map((c) => c.phaseUs);
  return {
    cams,
    spreadUs: Math.round(Math.max(...values) - Math.min(...values)),
    frameIntervalUs: d.frameIntervalUs,
    reference: 'cam2' as CamId,
    aligned,
  };
}

export function handlePhase(d: MockKinoDevice, frame: Frame) {
  if (d.scenarios.legacyFirmware) {
    respondError(d, frame, 'UNSUPPORTED_COMMAND', 'Phase calibration not implemented in this firmware');
    return;
  }
  const req = decodeJson<{ action: 'measure' | 'rephase' | 'reset' }>(frame.payload);
  if (req.action === 'measure') {
    d.after(400, () => respond(d, frame, phaseSnapshot(d, d.phaseAligned)));
    return;
  }
  if (req.action === 'reset') {
    d.camPhaseUs = { cam1: 7_420, cam2: 0, cam3: 21_880, cam4: 2_910 };
    d.phaseAligned = false;
    d.log('P4', 'sensor phase reset — sensors free-running');
    respond(d, frame, phaseSnapshot(d, false));
    return;
  }
  // Re-phase: restart each sensor with a compensating delay. Convergence
  // is partial per iteration, exactly like the real bench procedure.
  respond(d, frame, { started: true });
  let t = 500;
  for (const cam of CAM_IDS) {
    d.after(t, () => {
      d.log(('C' + cam.slice(-1)) as LogSource, 'sensor restart with phase offset');
      sendEvent(d, Evt.PHASE, { step: 'rephase', cam });
    });
    t += d.randInt(300, 500);
  }
  d.after(t + 300, () => {
    for (const cam of CAM_IDS) {
      if (cam === 'cam2') continue;
      // Each pass removes most of the remaining error but never all of it.
      d.camPhaseUs[cam] = d.camPhaseUs[cam] * d.rand(0.06, 0.16) + d.rand(-120, 120);
    }
    const snapshot = phaseSnapshot(d, false);
    d.phaseAligned = snapshot.spreadUs < 1200;
    const final = phaseSnapshot(d, d.phaseAligned);
    d.log('P4', `sensor phase spread now ${(final.spreadUs / 1000).toFixed(2)} ms`);
    sendEvent(d, Evt.PHASE, { step: 'result', ...final });
  });
}
