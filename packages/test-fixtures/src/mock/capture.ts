// One four-camera capture, start to CAPTURE_DONE, and the timing it reports.

import { CAM_IDS, Evt } from '@kino/kdp';
import type { CamId, LogSource } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { FRAME_SOURCE_TIMEOUT_MS, within } from './frameSource';
import { sendEvent } from './outbound';

export function simulateCapture(d: MockKinoDevice) {
  // The trigger consumes the arm, whether or not anyone armed first: an
  // unarmed capture still leaves nothing waiting behind it.
  for (const id of CAM_IDS) d.cams[id].armedUntil = 0;
  // audit #57 cameraPowerTransient: one channel browns out as the group
  // draws capture current — the camera power-cycles mid-shot and the set
  // comes back incomplete, exactly the §18 partial-group behavior.
  if (d.scenarios.cameraPowerTransient) {
    d.scenarios.cameraPowerTransient = false;
    const victim = d.pick([...CAM_IDS]);
    d.cams[victim].rebootUntil = d.now() + 1500;
    d.log('PWR', `${victim.toUpperCase()} channel brownout during capture — power-cycling`);
    d.scenarioCb?.();
  }
  const captureId = d.captureCounter;
  const n = String(d.captureCounter++).padStart(4, '0');
  const mode = d.config.mode;
  // A shutter press is the body's activity clock; the pipeline holds the
  // capture lock until the frames are on the card (set below, once the
  // transfer time is known).
  d.lastActivityAt = d.now();
  // KINO Twin §20 flashUnavailable: the capture proceeds — nothing about
  // §18's "no Roll/server condition may block a capture" scopes to flash,
  // but a missing flash still isn't a reason to fail the shot — only the
  // flash itself is skipped, and it says so in the log.
  const flashFires = d.config.wiggle.flash && !d.scenarios.flashUnavailable;
  // KINO Twin §5 telemetry tap: nothing per-cam is known yet at trigger time.
  d.emitTelemetry({ t: 'capture', phase: 'begin', id: captureId, cams: {} });
  d.log('P4', `${mode} capture ${n} triggered${flashFires ? ' — flash' : ''}`);
  if (d.config.wiggle.flash && !flashFires) d.log('P4', 'flash unavailable — capture without flash');
  // KINO Twin §20 batterySag: the transient dip GET_POWER_STATUS reports
  // right after a capture draws current.
  if (d.scenarios.batterySag) d.batterySagUntil = d.now() + 700;
  let delay = 60;
  // PARTY AUTO (audit #55): focus → lock → arm → capture. The group waits
  // for one AF pass; a camera whose AF fails still shoots (soft frame beats
  // no frame at a party), it just reports failed. PARTY FIXED and MANUAL
  // add no delay — the lens is already where it was told to be.
  if (d.hasAutofocus() && (d.config.wiggle.focusMode ?? 'party-auto') === 'party-auto') {
    for (const id of d.afCams()) {
      const focus = d.cams[id].focus!;
      focus.state = 'searching';
      focus.locked = false;
      d.emitTelemetry({ t: 'af', cam: id, state: 'searching' });
      const failing = focus && ['af-fail', 'vcm-stuck', 'af-timeout'].includes(d.cams[id].fault ?? '');
      d.afterCapture(300, () => {
        if (failing) {
          focus.state = 'failed';
        } else {
          focus.state = 'locked';
          focus.locked = true;
          focus.vcmPosition = d.randInt(120, 240);
          focus.estimatedDistanceM = Math.round(d.rand(0.8, 3.0) * 10) / 10;
        }
        d.emitTelemetry({ t: 'af', cam: id, state: focus.state });
      });
    }
    delay += 350;
  }
  let skipped = 0;
  for (const id of CAM_IDS) {
    const cam = d.cams[id];
    const src = ('C' + id.slice(-1)) as LogSource;
    if (d.camDown(id)) {
      skipped++;
      d.afterCapture(delay, () => { d.log('P4', `${id.toUpperCase()} no frame — group incomplete`); d.camTimeouts++; });
      continue;
    }
    if (id === 'cam2' && d.scenarios.cam2Timeout) {
      skipped++;
      d.afterCapture(delay + 900, () => { d.log('P4', 'C2 frame timeout after 900 ms'); d.camTimeouts++; cam.uartErrors++; });
      continue;
    }
    cam.jpegKB = d.randInt(300, 560);
    // KINO Twin §20 slow-uart: this camera's transfer takes 8x as long.
    cam.durationMs = d.randInt(130, 280) * (cam.fault === 'slow-uart' ? 8 : 1);
    cam.gpioSkewUs = d.randInt(60, 450);
    cam.lastCaptureAt = d.now();
    if (cam.fault === 'crc-noise') {
      // KINO Twin §20 crc-noise: errors climb each transfer, and the
      // capture log line reports the retries that absorbed them.
      const retries = d.randInt(1, 3);
      cam.uartErrors += retries;
      d.afterCapture(delay, () => d.log(src, `jpeg ${cam.jpegKB} KB in ${cam.durationMs} ms — ${retries} retries (crc noise)`));
    } else {
      d.afterCapture(delay, () => d.log(src, `jpeg ${cam.jpegKB} KB in ${cam.durationMs} ms`));
    }
    delay += d.randInt(15, 45);
  }
  if (d.scenarios.sdMissing || d.scenarios.sdFull) {
    const reason = d.scenarios.sdMissing ? 'no card' : 'card full';
    d.afterCapture(delay + 120, () => { d.sdErrors++; d.log('SD', `capture ${n} lost — ${reason}`); });
    return;
  }
  // Sequential CAM1→4 UART transfer happens before the SD commit; at
  // 921600 baud a four-frame set takes a few seconds.
  // Concurrent transfer on four UARTs: wall clock is the slowest
  // channel, not the sum of four sequential transfers.
  const transferMs = Math.round((380 * 1024) / ((d.uartBaud / 10) * 0.9) * 1000);
  d.captureBusyUntil = Math.max(d.captureBusyUntil, d.now() + delay + transferMs);
  d.afterCapture(delay + transferMs, () => {
    d.sdFreeMB = Math.max(0, d.sdFreeMB - 2);
    if (skipped > 0) {
      d.log('SD', `capture ${n} committed incomplete — ${4 - skipped}/4 frames`);
      return; // incomplete sets are marked, not published as wigglegrams
    }
    const number = d.captureCounter - 1;
    const kind = mode;
    const recipeIds =
      kind === 'quad'
        ? CAM_IDS.map((id) => d.config.quad.slots[id].recipeId)
        : [d.config.wiggle.recipeId];
    const finalize = (assets?: { frames?: (Uint8Array | null)[]; thumb?: Uint8Array | null }) => {
      const capId = d.media.addLiveCapture(number, kind, recipeIds, flashFires, assets);
      d.log('SD', `${capId} committed`);
      sendEvent(d, Evt.CAPTURE, { id: capId, kind });
      d.emitTelemetry({ t: 'sd', activity: 'write' });
      const camsReport: Partial<Record<CamId, { jpegKB: number; durationMs: number }>> = {};
      for (const camId of CAM_IDS) {
        if (d.camDown(camId) || (camId === 'cam2' && d.scenarios.cam2Timeout)) continue;
        camsReport[camId] = { jpegKB: d.cams[camId].jpegKB, durationMs: d.cams[camId].durationMs };
      }
      d.emitTelemetry({ t: 'capture', phase: 'committed', id: captureId, capId, kind, cams: camsReport });
    };
    const source = d.frameSource;
    if (source) {
      // Virtual sensors (issue #72): render the actual scene from each
      // optical center — the capture's files ARE those renders. A failed
      // render for one camera falls back to synthesis for that camera.
      const phaseMs = d.now() - d.bootedAt;
      void (async () => {
        try {
          // Bounded for the same reason as the preview: one camera whose
          // render never returns must not stop the capture committing.
          const frames = await Promise.all(
            CAM_IDS.map((camId) =>
              within(
                () => source({ cam: camId, kind: 'capture', width: 800, height: 600, phaseMs, flash: flashFires }),
                FRAME_SOURCE_TIMEOUT_MS,
              ),
            ),
          );
          const thumb = await within(
            () => source({ cam: 'cam2', kind: 'thumb', width: 200, height: 150, phaseMs, flash: flashFires }),
            FRAME_SOURCE_TIMEOUT_MS,
          );
          finalize({ frames, thumb });
        } catch {
          finalize();
        }
      })();
    } else {
      finalize();
    }
  });
}

// ---- timing: GPIO edge vs sensor frame phase ----

export function measureTiming(d: MockKinoDevice) {
  // GPIO distribution: wire + ISR entry. Small and mostly irrelevant.
  const gpio = CAM_IDS.map((_id, i) => Math.round(d.rand(30, 90) + i * d.rand(3, 12)));
  const gpioMin = Math.min(...gpio);

  // VSYNC phase: how long each sensor waits for its next frame start.
  // This is what decides which frame the sensor actually hands over.
  const jitter = d.phaseAligned ? 90 : 400;
  const phases = CAM_IDS.map((id) =>
    Math.max(0, d.effectivePhaseUs(id) + d.rand(-jitter, jitter)),
  );
  const phaseRef = phases[1]; // CAM2 reference

  const cams = CAM_IDS.map((camId, i) => {
    const vsyncPhaseUs = Math.round(phases[i]);
    // Effective exposure = trigger arrival + wait for frame start +
    // rolling-shutter row offset for the subject band.
    const rolling = d.rand(0, 900);
    return {
      cam: camId,
      gpioUs: Math.round(gpio[i] - gpioMin),
      vsyncPhaseUs,
      exposureUs: Math.round(phases[i] - phaseRef + rolling),
      // KINO Twin §20 no-vsync: this camera can't be trusted for phase.
      vsyncMeasured: !d.scenarios.legacyFirmware && d.cams[camId].fault !== 'no-vsync',
    };
  });

  const spread = (values: number[]) => Math.round(Math.max(...values) - Math.min(...values));
  const result = {
    cams,
    gpioSpreadUs: spread(cams.map((c) => c.gpioUs)),
    vsyncSpreadUs: spread(cams.map((c) => c.vsyncPhaseUs)),
    exposureSpreadUs: spread(cams.map((c) => c.exposureUs)),
    vsyncMeasured: !d.scenarios.legacyFirmware,
    frameIntervalUs: d.frameIntervalUs,
  };
  d.log(
    'P4',
    `timing: gpio ${result.gpioSpreadUs} us · vsync ${(result.vsyncSpreadUs / 1000).toFixed(2)} ms`,
  );
  return result;
}
