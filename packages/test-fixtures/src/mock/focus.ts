// CAMERA_FOCUS: autofocus runs and manual lens positions.

import { CAM_IDS, decodeJson } from '@kino/kdp';
import type { CamId, FocusMode, Frame, LogSource } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { respond, respondError } from './outbound';

/**
 * CAMERA_FOCUS (audit #55). Requires the autofocus capability — firmware
 * without an AF sensor NACKs UNSUPPORTED_COMMAND, exactly like any other
 * capability-gated group. Per-cam AF faults shape every outcome.
 */
export function handleCameraFocus(d: MockKinoDevice, frame: Frame) {
  if (!d.hasAutofocus()) {
    respondError(d, frame, 'UNSUPPORTED_COMMAND', 'No autofocus camera is fitted');
    return;
  }
  const req = decodeJson<{ action: string; cam?: CamId; position?: number; locked?: boolean; mode?: FocusMode }>(
    frame.payload,
  );

  if (req.action === 'trigger') {
    const cams = d.afCams();
    if (cams.length === 0) {
      respondError(d, frame, 'CAM_UNREACHABLE', 'No reachable autofocus camera');
      return;
    }
    let pending = cams.length;
    for (const id of cams) {
      const cam = d.cams[id];
      const focus = cam.focus!;
      focus.state = 'searching';
      focus.locked = false;
      d.emitTelemetry({ t: 'af', cam: id, state: 'searching' });
      const settle = () => {
        if (--pending === 0) {
          respond(d, frame, {
            cams: Object.fromEntries(cams.map((c) => [c, { ...d.cams[c].focus! }])),
          });
        }
      };
      const fault = cam.fault;
      if (fault === 'af-timeout') {
        d.after(900, () => {
          focus.state = 'failed';
          d.log(('C' + id.slice(-1)) as LogSource, 'AF timeout — no lock');
          d.emitTelemetry({ t: 'af', cam: id, state: 'failed' });
          settle();
        });
      } else if (fault === 'af-fail' || fault === 'vcm-stuck') {
        d.after(d.randInt(250, 400), () => {
          focus.state = 'failed';
          d.log(('C' + id.slice(-1)) as LogSource, fault === 'vcm-stuck' ? 'VCM stuck — lens did not move' : 'AF failed to converge');
          d.emitTelemetry({ t: 'af', cam: id, state: 'failed' });
          settle();
        });
      } else if (fault === 'af-hunt') {
        // Oscillate twice, then lock — the party-light hunting pattern.
        d.after(250, () => d.emitTelemetry({ t: 'af', cam: id, state: 'locked' }));
        d.after(450, () => d.emitTelemetry({ t: 'af', cam: id, state: 'searching' }));
        d.after(800, () => {
          focus.state = 'locked';
          focus.locked = true;
          focus.vcmPosition = d.randInt(120, 240);
          focus.estimatedDistanceM = Math.round(d.rand(0.8, 3.0) * 10) / 10;
          d.log(('C' + id.slice(-1)) as LogSource, 'AF locked after hunting');
          d.emitTelemetry({ t: 'af', cam: id, state: 'locked' });
          settle();
        });
      } else {
        d.after(d.randInt(250, 450), () => {
          focus.state = 'locked';
          focus.locked = true;
          focus.vcmPosition = d.randInt(120, 240);
          focus.estimatedDistanceM = Math.round(d.rand(0.8, 3.0) * 10) / 10;
          d.emitTelemetry({ t: 'af', cam: id, state: 'locked' });
          settle();
        });
      }
    }
    return;
  }

  if (req.action === 'lock') {
    for (const id of d.afCams()) {
      const focus = d.cams[id].focus!;
      focus.locked = req.locked !== false;
      if (!focus.locked && focus.state === 'locked') focus.state = 'idle';
    }
    respond(d, frame, { ok: true, locked: req.locked !== false });
    return;
  }

  if (req.action === 'set') {
    const id = req.cam;
    if (!id || !CAM_IDS.includes(id)) {
      respondError(d, frame, 'INVALID_ARGUMENT', 'set requires a cam');
      return;
    }
    const cam = d.cams[id];
    if (cam.sensorProfile !== 'OV5640_AF' || !cam.focus) {
      respondError(d, frame, 'UNSUPPORTED_COMMAND', `${id.toUpperCase()} has no focus drive`);
      return;
    }
    if (cam.fault === 'vcm-stuck') {
      respondError(d, frame, 'VCM_STUCK', `${id.toUpperCase()} lens does not move`);
      return;
    }
    const position = Math.max(0, Math.min(255, Math.round(Number(req.position) || 0)));
    cam.focus.mode = 'manual';
    cam.focus.state = 'locked';
    cam.focus.locked = true;
    cam.focus.vcmPosition = position;
    cam.focus.estimatedDistanceM = null; // a set position is a position, not a measured distance
    d.emitTelemetry({ t: 'af', cam: id, state: 'locked' });
    respond(d, frame, { ok: true, cam: id, position });
    return;
  }

  if (req.action === 'mode') {
    const mode = req.mode;
    if (mode !== 'party-auto' && mode !== 'party-fixed' && mode !== 'manual') {
      respondError(d, frame, 'INVALID_ARGUMENT', 'mode must be party-auto | party-fixed | manual');
      return;
    }
    d.config.wiggle.focusMode = mode;
    for (const id of d.afCams()) {
      const cam = d.cams[id];
      cam.focus!.mode = mode;
      if (mode === 'party-fixed') {
        const stored = d.calibration.cams[id]?.focusPosition;
        if (typeof stored === 'number') {
          cam.focus!.state = 'locked';
          cam.focus!.locked = true;
          cam.focus!.vcmPosition = stored;
        } else {
          cam.focus!.state = 'idle'; // nothing stored yet — store-fixed first
          cam.focus!.locked = false;
        }
      }
    }
    d.configRevision++;
    respond(d, frame, { ok: true, mode });
    return;
  }

  if (req.action === 'store-fixed') {
    const stored: CamId[] = [];
    for (const id of d.afCams()) {
      const focus = d.cams[id].focus!;
      if (focus.state === 'locked' && focus.vcmPosition !== null) {
        d.calibration.cams[id].focusPosition = focus.vcmPosition;
        stored.push(id);
      }
    }
    if (stored.length === 0) {
      respondError(d, frame, 'NOT_LOCKED', 'No camera holds a locked focus to store');
      return;
    }
    d.log('P4', `PARTY FIXED positions stored for ${stored.map((c) => c.toUpperCase()).join(' ')}`);
    respond(d, frame, { ok: true, stored });
    return;
  }

  respondError(d, frame, 'INVALID_ARGUMENT', `Unknown focus action "${String(req.action)}"`);
}
