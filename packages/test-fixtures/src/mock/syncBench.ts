// SYNC_BENCH: the synchronous reply and the job form.

import { CAM_IDS, Cmd, Evt, decodeJson } from '@kino/kdp';
import type {
  CamId,
  Frame,
  SyncBenchCameraEdges,
  SyncBenchRequest,
  SyncBenchResponse,
} from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { FIRMWARE_PROFILES } from '../firmwareProfiles';
import {
  SYNC_BENCH_MAX_GAP_MS,
  SYNC_BENCH_MAX_PULSES,
  SYNC_BENCH_MIN_GAP_MS,
  SYNC_NODE_DEADTIME_US,
  SYNC_PULSE_WIDTH_US,
} from './model';
import { respond, respondError, sendEvent } from './outbound';
import { seeded } from './rng';

// ---- async jobs (04 §15) ----

/**
 * SYNC_BENCH — two shapes, one per kind of profile.
 *
 * On every profile that pins a real build (`simulatedFuture: false`) this is
 * what `handle_sync_bench` does since 0.4.31: one blocking RESPONSE of
 * `SyncBenchResponse` — per-camera **edge counts**, no skew figures, no job.
 * `pulses` 1..200 (default 100) and `gapMs` 20..1000 (default 100) are
 * INVALID_ARGUMENT outside their ranges; a capture in flight is BUSY; a
 * camera that is not on the bus is simply `watched: false`, because the
 * bench counts edges on whatever channels have a sync block and there is
 * no all-four-cameras rule. The run is answered promptly rather than after
 * the real `pulses × gapMs` (up to ~200 s), scaled down so a suite is not
 * held for a wall-clock minute; the figures are what a clean run reports.
 *
 * Only `d4-sim-full` keeps the older async-job form (per-trigger phase
 * samples through JOB_PROGRESS / JOB_COMPLETE), which Studio's skew bench
 * was written against and which no firmware ever spoke. It stays labelled
 * SIMULATED FUTURE with the rest of that profile.
 */
export function handleSyncBench(d: MockKinoDevice, frame: Frame) {
  if (FIRMWARE_PROFILES[d.firmwareProfileId].simulatedFuture) {
    handleSyncBenchJob(d, frame);
    return;
  }
  const req = decodeJson<SyncBenchRequest & { triggers?: number }>(frame.payload);
  // `triggers` is the async design's field; firmware never read it, and a
  // request carrying only that runs the defaults.
  const pulses = typeof req.pulses === 'number' ? Math.trunc(req.pulses) : 100;
  const gapMs = typeof req.gapMs === 'number' ? Math.trunc(req.gapMs) : 100;
  const poll = typeof req.poll === 'boolean' ? req.poll : true;
  if (pulses < 1 || pulses > SYNC_BENCH_MAX_PULSES) {
    respondError(d, frame, 'INVALID_ARGUMENT', 'pulses must be 1..200; a longer run is several calls');
    return;
  }
  if (gapMs < SYNC_BENCH_MIN_GAP_MS || gapMs > SYNC_BENCH_MAX_GAP_MS) {
    respondError(d, frame, 'INVALID_ARGUMENT', 'gapMs must be 20..1000, at least twice the node dead time');
    return;
  }
  if (d.captureBusy()) {
    respondError(d, frame, 'BUSY', 'A capture is running');
    return;
  }
  // Deterministic per run so a seeded Twin replays the same bench.
  const rnd = seeded(0x5e1f ^ pulses ^ (gapMs << 8) ^ d.bootCount);
  const cameras: SyncBenchCameraEdges[] = CAM_IDS.map((cam) => {
    // A node with no sync block at the start of the run is not watched:
    // off the bus, or a build too old to timestamp the edge.
    if (d.busUnreachable(cam) || d.cams[cam].rebootUntil > d.now()) return { cam, watched: false };
    const seqBefore = Math.floor(rnd() * 4000);
    // A noisy link (crc-noise) is the one fault that shows up as bounce on
    // the sync input: extra raw edges the 10 ms dead time rejects.
    const bounce = d.cams[cam].fault === 'crc-noise' ? Math.floor(rnd() * 3) + 1 : 0;
    const accepted = pulses;
    const raw = pulses + bounce;
    const edges: SyncBenchCameraEdges = {
      cam,
      watched: true,
      inputReady: true,
      deadtimeUs: SYNC_NODE_DEADTIME_US,
      seqBefore,
      seqAfter: seqBefore + accepted,
      acceptedEdges: accepted,
      rawEdges: raw,
      rejectedEdges: raw - accepted,
      expected: pulses,
      shortBy: pulses - accepted,
      extraRaw: raw - pulses,
    };
    if (poll) {
      edges.polledMissed = 0;
      edges.polledExtra = 0;
      edges.firstBadPulse = null;
      edges.edgeMonotonic = true;
    }
    edges.clean = accepted === pulses;
    return edges;
  });
  const result: SyncBenchResponse = {
    ok: true,
    pulses,
    gapMs,
    polled: poll,
    refusedByCapture: 0,
    pulseWidthUs: SYNC_PULSE_WIDTH_US,
    cameras,
  };
  // The real run blocks for pulses × gapMs; this one is scaled to a
  // hundredth of that, capped, so the reply is late enough to be visibly
  // a run and early enough for a suite.
  d.after(Math.min(1500, Math.round((pulses * gapMs) / 100)), () => {
    const watched = cameras.filter((c) => c.watched).length;
    d.log('P4', `sync bench: ${pulses} pulses at ${gapMs} ms, ${watched} camera(s) watched`);
    respond(d, frame, result);
  });
}

/** The `d4-sim-full` job form of SYNC_BENCH — see handleSyncBench. */
export function handleSyncBenchJob(d: MockKinoDevice, frame: Frame) {
  const req = decodeJson<{ triggers?: number }>(frame.payload);
  const triggers = Math.min(Math.max(1, Math.floor(req.triggers ?? 20)), 200);
  if (d.anyCamDown() || d.scenarios.cam2Timeout) {
    respondError(d, frame, 'CAMERA_OFFLINE', 'All four cameras are required for a sync bench');
    return;
  }
  const jobId = `job_${++d.jobCounter}`;
  d.jobs.set(jobId, { id: jobId, cmd: Cmd.SYNC_BENCH, step: 0, steps: triggers });
  respond(d, frame, { jobId, accepted: true });
  d.log('P4', `sync bench started — ${triggers} triggers`);

  const samples: { trigger: number; cams: { cam: CamId; gpioUs: number; vsyncPhaseUs: number; exposureUs: number }[] }[] = [];
  // Seeded from the job number so a rerun in the same session differs, but a
  // single run is reproducible from its first sample onward.
  const rnd = seeded(0x5e1f ^ d.jobCounter);
  const batch = Math.max(1, Math.round(triggers / 10));
  let t = 120;

  for (let i = 0; i < triggers; i++) {
    const index = i;
    d.after(t, () => {
      const job = d.jobs.get(jobId);
      if (!job) return; // cancelled by a reboot or a dropped link
      const jitter = d.phaseAligned ? 90 : 400;
      const cams = CAM_IDS.map((cam, c) => {
        const phase = Math.max(0, d.camPhaseUs[cam] + (rnd() * 2 - 1) * jitter);
        return {
          cam,
          gpioUs: Math.round(30 + c * 8 + rnd() * 60),
          vsyncPhaseUs: Math.round(phase),
          exposureUs: Math.round(phase - d.camPhaseUs.cam2 + rnd() * 900),
        };
      });
      samples.push({ trigger: index, cams });
      job.step = index + 1;
      if ((index + 1) % batch === 0 || index + 1 === triggers) {
        sendEvent(d, Evt.JOB_PROGRESS, {
          jobId,
          progress: (index + 1) / triggers,
          step: 'trigger',
          message: `${index + 1}/${triggers} triggers`,
        });
      }
    });
    t += 18;
  }

  d.after(t + 60, () => {
    if (!d.jobs.delete(jobId)) return;
    const spread = (values: number[]) => Math.round(Math.max(...values) - Math.min(...values));
    const perTrigger = samples.map((s) => ({
      trigger: s.trigger,
      gpioSpreadUs: spread(s.cams.map((c) => c.gpioUs)),
      vsyncSpreadUs: spread(s.cams.map((c) => c.vsyncPhaseUs)),
      exposureSpreadUs: spread(s.cams.map((c) => c.exposureUs)),
    }));
    d.log('P4', `sync bench done — ${samples.length} samples`);
    sendEvent(d, Evt.JOB_COMPLETE, {
      jobId,
      result: {
        triggers: samples.length,
        frameIntervalUs: d.frameIntervalUs,
        aligned: d.phaseAligned,
        samples,
        perTrigger,
      },
    });
  });
}
