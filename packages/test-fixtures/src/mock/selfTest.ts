// SELF_TEST: the ordered check list and its events.

import { Evt } from '@kino/kdp';
import type { Frame, SelfTestCheck } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { cameraInfo } from './info';
import { respond, respondError, sendEvent } from './outbound';

// ---- self test ----

/**
 * SELF_TEST: the six checks `selftest_task` runs, by name and in order
 * (firmware/p4/main/kdp_server.c) — "P4 heap", "PSRAM", "SD card",
 * "SD write", "CAM1 link", "CAM1 sensor" — each announced `running` and
 * then reported with the firmware's own detail strings, the last carrying
 * `done: true` and the results array. Only what this hardware implements:
 * no gauge row on a body with no gauge, no flash row on a body with no
 * emitter, no speaker row because nothing measures one. The count grows
 * with the milestones, never with the demo.
 */
export function handleSelfTest(d: MockKinoDevice, frame: Frame) {
  if (d.selfTestRunning) {
    respondError(d, frame, 'BUSY', 'Self test already running');
    return;
  }
  d.selfTestRunning = true;
  respond(d, frame, { started: true });
  const cam1 = cameraInfo(d, 'cam1');
  const checks: { name: string; run: () => SelfTestCheck }[] = [
    {
      name: 'P4 heap',
      run: () => {
        const kb = d.randInt(148, 176);
        return { name: 'P4 heap', status: kb > 32 ? 'pass' : 'fail', detail: `${kb} KB free` };
      },
    },
    { name: 'PSRAM', run: () => ({ name: 'PSRAM', status: 'pass', detail: '32 MB' }) },
    {
      name: 'SD card',
      run: () =>
        d.scenarios.sdMissing
          ? { name: 'SD card', status: 'fail', detail: 'no card' }
          : { name: 'SD card', status: 'pass', detail: `${d.scenarios.sdFull ? 0 : d.sdFreeMB} MB free` },
    },
    {
      name: 'SD write',
      run: () => {
        if (d.scenarios.sdMissing) return { name: 'SD write', status: 'skip', detail: 'no card' };
        if (d.captureBusy()) return { name: 'SD write', status: 'skip', detail: 'capture busy' };
        if (d.scenarios.sdFull) return { name: 'SD write', status: 'fail', detail: 'WRITE_FAILED' };
        d.storageWriteTest = 'pass';
        return { name: 'SD write', status: 'pass', detail: '64 KB verified' };
      },
    },
    {
      name: 'CAM1 link',
      run: () =>
        cam1.online
          ? { name: 'CAM1 link', status: 'pass', detail: `answered in ${Math.max(1, Math.round(cam1.latencyMs))} ms` }
          : { name: 'CAM1 link', status: 'fail', detail: 'no answer at 921600 baud' },
    },
    {
      name: 'CAM1 sensor',
      run: () =>
        !cam1.online
          ? { name: 'CAM1 sensor', status: 'skip', detail: 'link down' }
          : cam1.sensorDetected
            ? { name: 'CAM1 sensor', status: 'pass', detail: `${cam1.sensor} (${cam1.sensor === 'OV5640' ? '0x5640' : '0x3660'})` }
            : { name: 'CAM1 sensor', status: 'fail', detail: 'node answers, no sensor' },
    },
  ];
  const results: SelfTestCheck[] = [];
  let t = 250;
  checks.forEach((check, i) => {
    d.after(t, () => sendEvent(d, Evt.SELF_TEST, { index: i, total: checks.length, name: check.name, status: 'running' }));
    d.after(t + 220, () => {
      const result = check.run();
      results.push(result);
      const last = i === checks.length - 1;
      sendEvent(d, Evt.SELF_TEST, {
        index: i,
        total: checks.length,
        name: result.name,
        status: result.status,
        detail: result.detail,
        ...(last ? { done: true, results } : {}),
      });
      if (last) {
        const passed = results.filter((r) => r.status === 'pass').length;
        d.log('P4', `self-test done — ${passed}/${checks.length} pass`);
        d.selfTestRunning = false;
      }
    });
    t += d.randInt(280, 420);
  });
}
