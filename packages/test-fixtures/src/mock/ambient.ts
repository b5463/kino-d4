// Background log lines an idle body writes, so the log view is not empty.

import type { CamId, LogSource } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { simulateCapture } from './capture';
import { effectiveCapabilities, powerStage } from './info';

// ---- ambient simulation ----

export function startAmbient(d: MockKinoDevice) {
  const tickLog = () => {
    emitAmbientLog(d);
    d.logTimer = setTimeout(tickLog, d.randInt(900, 2600));
  };
  d.logTimer = setTimeout(tickLog, 600);

  if (!d.ambientCaptures) return;
  const tickCapture = () => {
    simulateCapture(d);
    d.captureTimer = setTimeout(tickCapture, d.randInt(9000, 22000));
  };
  d.captureTimer = setTimeout(tickCapture, 5000);
}

export function stopAmbient(d: MockKinoDevice) {
  if (d.logTimer) clearTimeout(d.logTimer);
  if (d.captureTimer) clearTimeout(d.captureTimer);
  d.logTimer = null;
  d.captureTimer = null;
}

export function emitAmbientLog(d: MockKinoDevice) {
  d.batteryV = Math.max(3.3, d.batteryV - d.rand(0.0001, 0.0005));
  const camSrc = d.pick(['C1', 'C2', 'C3', 'C4'] as LogSource[]);
  const options: [LogSource, string][] = [
    ['P4', d.pick(['touch: mode dial', 'ui idle', 'preview stream 12 fps', 'wiggle armed', 'heap ok'])],
    [camSrc, d.pick(['AE converged in 3 frames', `exposure locked 1/60 gain ${d.randInt(4, 16)}`, 'awb warm bias applied', `frame sync ok, skew ${d.randInt(60, 420)} us`])],
    [
      'PWR',
      effectiveCapabilities(d).powerTelemetry
        ? `battery ${d.batteryV.toFixed(2)} V`
        : `display ${powerStage(d).stage}, idle ${powerStage(d).idleSeconds} s`,
    ],
    ['SD', d.pick([`free ${(d.sdFreeMB / 1024).toFixed(1)} GB`, `write burst ${d.rand(3.2, 4.4).toFixed(1)} MB/s`])],
    ['PROTO', d.pick(['usb host poll ok', 'trigger bus idle'])],
  ];
  const weights = [4, 5, 1, 1, 1];
  const total = weights.reduce((a, b) => a + b, 0);
  let roll = d.rng() * total;
  let idx = 0;
  for (let i = 0; i < weights.length; i++) {
    roll -= weights[i];
    if (roll <= 0) { idx = i; break; }
  }
  const [src, msg] = options[idx];
  const camId = /^C[1-4]$/.test(src) ? (`cam${src[1]}` as CamId) : null;
  if (camId && (d.busUnreachable(camId) || (camId === 'cam2' && d.scenarios.cam2Timeout))) return;
  if (src === 'SD' && d.scenarios.sdMissing) return;
  d.log(src, msg);
}
