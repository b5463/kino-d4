// CAMERA_CALIBRATE: the calibration procedures and their stored result.

import { CAM_IDS, Evt, NEUTRAL_CAL, decodeJson } from '@kino/kdp';
import type { CamCalibration, CamId, Frame, LogSource } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { neutralCalibration } from './defaults';
import { respond, respondError, sendEvent } from './outbound';

// ---- calibration ----

export function handleCalibrate(d: MockKinoDevice, frame: Frame) {
  const req = decodeJson<{
    action:
      | 'get'
      | 'start'
      | 'apply'
      | 'reset'
      | 'order-blink'
      | 'order-save'
      | 'spacing-save'
      | 'flash-test'
      | 'flash-save';
    offsets?: Record<CamId, CamCalibration>;
    cam?: CamId;
    order?: [CamId, CamId, CamId, CamId];
    spacingMm?: [number, number, number, number];
    spacingSource?: 'nominal' | 'measured';
    flash?: { level: 'low' | 'medium' | 'high'; distance: '0.5-1' | '1-2' | '2-3' };
  }>(frame.payload);
  if (req.action === 'get') {
    respond(d, frame, d.calibration);
    return;
  }
  if (req.action === 'order-blink' && req.cam) {
    // Real hardware strobes that module's status LED; the demo just logs it.
    d.log(('C' + req.cam.slice(-1)) as LogSource, 'identify: status LED strobing');
    respond(d, frame, { ok: true });
    return;
  }
  if (req.action === 'order-save' && req.order) {
    const unique = new Set(req.order);
    if (unique.size !== 4) {
      respondError(d, frame, 'BAD_ORDER', 'Each physical position needs a different camera');
      return;
    }
    d.calibration.order = req.order;
    d.calibration.orderVerifiedAt = d.nowIso();
    d.log('P4', `camera order saved: ${req.order.map((c) => c.slice(-1)).join('-')}`);
    respond(d, frame, { ok: true });
    return;
  }
  if (req.action === 'spacing-save' && req.spacingMm) {
    d.calibration.spacingMm = req.spacingMm;
    d.calibration.spacingSource = req.spacingSource ?? 'measured';
    d.log('P4', 'lens spacing saved');
    respond(d, frame, { ok: true });
    return;
  }
  if (req.action === 'flash-test') {
    if (d.anyCamDown() || d.scenarios.cam2Timeout) {
      respondError(d, frame, 'CAM_UNREACHABLE', 'All four cameras are required for a flash test');
      return;
    }
    // KINO Twin §20 flashOverload: the driver reports a fault and a
    // thermal flag instead of a clip-percentage result.
    if (d.scenarios.flashOverload) {
      d.log('PWR', 'flash driver fault — thermal cutout');
      d.after(300, () =>
        respond(d, frame, { results: [], suggested: d.calibration.flash.level, fault: true, thermal: 'hot' }),
      );
      return;
    }
    d.log('P4', 'flash test capture — full pulse');
    d.after(900, () => {
      const level = req.flash?.level ?? d.calibration.flash.level;
      const base = level === 'low' ? 1.4 : level === 'medium' ? 3.1 : 6.2;
      const clip = () => Math.round((base + d.rand(-0.8, 1.2)) * 10) / 10;
      const results = CAM_IDS.map((cam) => ({ cam, clippedPct: Math.max(0.2, clip()) }));
      const avg = results.reduce((a, r) => a + r.clippedPct, 0) / 4;
      const suggested = avg > 5 ? 'low' : avg > 2.5 ? 'medium' : 'high';
      respond(d, frame, { results, suggested });
    });
    return;
  }
  if (req.action === 'flash-save' && req.flash) {
    d.calibration.flash = { ...req.flash, calibratedAt: d.nowIso() };
    d.log('P4', `flash calibration saved: ${req.flash.level.toUpperCase()}`);
    respond(d, frame, { ok: true });
    return;
  }
  if (req.action === 'apply' && req.offsets) {
    d.calibration.cams = req.offsets;
    d.calibration.capturedAt = d.nowIso();
    d.calibration.saved = true;
    d.log('P4', 'calibration written to NVS');
    respond(d, frame, { ok: true });
    return;
  }
  if (req.action === 'reset') {
    d.calibration = neutralCalibration();
    d.log('P4', 'calibration reset to neutral');
    respond(d, frame, { ok: true });
    return;
  }
  // start
  for (const id of CAM_IDS) {
    if (d.busUnreachable(id)) {
      respondError(d, frame, 'CAM_UNREACHABLE', `${id.toUpperCase()} is offline — all four cameras are required`);
      return;
    }
    if (d.cams[id].fault === 'sensor-missing') {
      respondError(d, frame, 'SENSOR_MISSING', `${id.toUpperCase()} sensor not detected — all four cameras are required`);
      return;
    }
  }
  if (d.scenarios.cam2Timeout) {
    respondError(d, frame, 'CAM_UNREACHABLE', 'CAM2 is not answering — all four cameras are required');
    return;
  }
  respond(d, frame, { started: true });
  let t = 400;
  for (const id of CAM_IDS) {
    d.after(t, () => {
      d.log(('C' + id.slice(-1)) as LogSource, 'calibration frame captured');
      sendEvent(d, Evt.CALIBRATION, { step: 'capture', cam: id });
    });
    t += d.randInt(500, 800);
  }
  d.after(t + 200, () => sendEvent(d, Evt.CALIBRATION, { step: 'analyze', message: 'comparing against CAM2' }));
  d.after(t + 1600, () => {
    const jitter = (scale: number) => Math.round(d.rand(-scale, scale) * 1000) / 1000;
    const offsets: Record<CamId, CamCalibration> = {
      cam1: { ev: jitter(0.25), r: 1 + jitter(0.04), g: 1 + jitter(0.02), b: 1 + jitter(0.05), x: d.randInt(-6, 6), y: d.randInt(-4, 4), rot: jitter(0.4) },
      cam2: { ...NEUTRAL_CAL },
      cam3: { ev: jitter(0.25), r: 1 + jitter(0.04), g: 1 + jitter(0.02), b: 1 + jitter(0.05), x: d.randInt(-6, 6), y: d.randInt(-4, 4), rot: jitter(0.4) },
      cam4: { ev: jitter(0.3), r: 1 + jitter(0.05), g: 1 + jitter(0.02), b: 1 + jitter(0.06), x: d.randInt(-8, 8), y: d.randInt(-5, 5), rot: jitter(0.5) },
    };
    d.log('P4', 'calibration analysis complete');
    sendEvent(d, Evt.CALIBRATION, { step: 'result', offsets });
  });
}
