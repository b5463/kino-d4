// Milestone 1B bench diagnostics: storage self-test and bench, camera link
// statistics, soak test, hardware validation, link bench.

import { CAM_IDS, Cmd, Evt, decodeJson } from '@kino/kdp';
import type {
  CamId,
  CameraLinkStats,
  Frame,
  HwValidationItem,
  StorageBenchPass,
  StorageBenchRequest,
  StorageBenchResult,
  StorageSelfTestPhase,
  StorageSelfTestResult,
} from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { FIRMWARE_PROFILES } from '../firmwareProfiles';
import {
  STORAGE_BENCH_BLOCK_KB,
  STORAGE_BENCH_PASSES,
  STORAGE_BENCH_SIZE_KB,
  STORAGE_BENCH_SMALL_KB,
  freshLinkCounters,
} from './model';
import { respond, respondError, sendEvent } from './outbound';

// ---- Milestone 1B bench diagnostics ----

export function hex8(d: MockKinoDevice): string {
  // `>>> 0` after the OR, not before: `a | b` is a signed int32 and a high
  // bit set produced "-16497241" where a CRC's 8 hex digits were promised.
  return (((d.randInt(0, 0xffff) << 16) | d.randInt(0, 0xffff)) >>> 0).toString(16).padStart(8, '0');
}

export function mockUuid(d: MockKinoDevice): string {
  const h = (n: number) => Array.from({ length: n }, () => d.randInt(0, 15).toString(16)).join('');
  return `${h(8)}-${h(4)}-4${h(3)}-${(8 + d.randInt(0, 3)).toString(16)}${h(3)}-${h(12)}`;
}

/**
 * One simulated diagnostic capture over the node link. Shared by
 * CAMERA_TEST and CAMERA_SOAK_TEST so faults behave identically in both.
 * Legacy fault codes (CAM_OFFLINE / CAM_UNREACHABLE / SENSOR_MISSING) are
 * checked by the callers; this covers the 1B failure kinds.
 */
export function benchCapture(d: MockKinoDevice, cam: CamId): {
  ok: boolean;
  code?: string;
  message?: string;
  jpegBytes?: number;
  requestToNodeMs?: number;
  readyMs?: number;
  transferMs?: number;
  sdMs?: number;
  crc?: string;
  nodeHeapKB?: number;
  nodePsramKB?: number;
} {
  const link = d.linkStats[cam];
  link.lastSequence += 4;
  link.txFrames += 3;
  link.txBytes += 180;
  // A capture is the most expensive round trip the link makes, so it is
  // the one that sets the high-water mark. Seeded, like every other
  // number this device reports.
  link.latencyMaxMs = Math.max(link.latencyMaxMs, d.randInt(4, 14));

  if (d.busUnreachable(cam)) {
    link.timeouts++;
    link.lastError = 'TIMEOUT';
    return { ok: false, code: 'CAMERA_OFFLINE', message: `${cam.toUpperCase()} did not answer` };
  }
  if (d.cams[cam].fault === 'sensor-missing') {
    return { ok: false, code: 'SENSOR_NOT_DETECTED', message: `${cam.toUpperCase()} sensor not detected` };
  }
  if (d.scenarios.sdMissing) {
    d.sdErrors++;
    return { ok: false, code: 'SD_NOT_MOUNTED', message: 'No durable storage path' };
  }
  if (d.scenarios.sdFull) {
    d.sdErrors++;
    return { ok: false, code: 'SD_WRITE_FAILED', message: 'Card full' };
  }

  const jpegBytes = d.randInt(300, 560) * 1024;
  const chunks = Math.ceil(jpegBytes / 8192);
  if (d.cams[cam].fault === 'crc-noise') {
    link.crcErrors += d.randInt(1, 3);
    link.decoderResyncs += 1;
    link.rxFrames += chunks;
    link.rxBytes += jpegBytes;
    link.lastError = 'TRANSFER_CRC_MISMATCH';
    return { ok: false, code: 'TRANSFER_CRC_MISMATCH', message: 'Node and transfer checksums disagree' };
  }

  link.txFrames += chunks;
  link.txBytes += chunks * 90;
  link.rxFrames += chunks + 3;
  link.rxBytes += jpegBytes + chunks * 18 + 400;
  const slow = d.cams[cam].fault === 'slow-uart' ? 8 : 1;
  if (d.scenarios.memoryLeak) d.leakKB += d.randInt(2, 5);
  d.captureProven = true;
  return {
    ok: true,
    jpegBytes,
    requestToNodeMs: d.randInt(2, 6),
    readyMs: d.randInt(140, 260),
    transferMs: Math.round(((jpegBytes * 10 * slow) / d.uartBaud) * 1000),
    sdMs: d.randInt(60, 180),
    crc: hex8(d),
    nodeHeapKB: 96 - d.leakKB,
    nodePsramKB: 7900 - 4 * d.leakKB,
  };
}

/** Full CameraTestResult payload from one successful benchCapture. */
export function captureResult(d: MockKinoDevice, cam: CamId, r: ReturnType<typeof benchCapture>) {
  const totalMs = r.requestToNodeMs! + r.readyMs! + r.transferMs! + r.sdMs!;
  const heapBase = 162 - d.leakKB;
  return {
    ok: true,
    cam,
    captureUuid: mockUuid(d),
    captureId: `TC_${String(++d.captureCounter).padStart(6, '0')}`,
    resolution: '1600x1200',
    jpegBytes: r.jpegBytes!,
    jpegKB: Math.round(r.jpegBytes! / 1024),
    durationMs: totalMs,
    timing: {
      requestToNodeMs: r.requestToNodeMs!,
      captureCommandToJpegReadyMs: r.readyMs!,
      jpegTransferMs: r.transferMs!,
      sdWriteMs: r.sdMs!,
      totalMs,
    },
    // The three checksums agree on a clean path — a mismatch is a NACK,
    // never a "successful" capture with disagreeing sums.
    checksums: { nodeJpegCrc32: r.crc!, transferCrc32: r.crc!, storedFileCrc32: r.crc!, match: true },
    memory: {
      p4HeapKBBefore: heapBase + d.randInt(0, 4),
      p4HeapKBAfter: heapBase - d.randInt(0, 2),
      p4PsramKBBefore: 12900,
      p4PsramKBAfter: 12900 - d.randInt(0, 8),
      nodeHeapKB: r.nodeHeapKB!,
      nodePsramKB: r.nodePsramKB!,
    },
  };
}

export function handleStorageSelfTest(d: MockKinoDevice, frame: Frame) {
  if (d.captureBusy()) {
    respondError(d, frame, 'BUSY', 'A capture or soak run is active');
    return;
  }
  const missing = d.scenarios.sdMissing;
  const full = d.scenarios.sdFull;
  d.after(missing ? 50 : 420, () => {
    const failedPhase: StorageSelfTestPhase | null = missing ? 'MOUNT_FAILED' : full ? 'WRITE_FAILED' : null;
    const ok = failedPhase === null;
    d.storageWriteTest = ok ? 'pass' : 'fail';
    if (!ok) d.sdErrors++;
    d.log('SD', ok ? 'self-test pass — 64 KB written, read back, verified' : `self-test FAIL — ${failedPhase}`);
    const result: StorageSelfTestResult = {
      ok,
      failedPhase,
      durationMs: ok ? 412 : 45,
      bytesTested: ok ? 65536 : 0,
    };
    respond(d, frame, result);
  });
}

/**
 * STORAGE_BENCH, as `handle_storage_bench` answers it (contract commands.md,
 * "STORAGE_BENCH — 0x4c"): a blocking request under the capture lock
 * (BUSY), arguments **clamped** to the firmware's bounds rather than
 * refused, `sizeKB` accepted beside `sizeMB`, a NACK whose code is the
 * failing phase, and the typed five figures plus the additive block —
 * `ok`, `failedPhase`, `passes`, `totalMs`, `cleanupOk`, and two per-pass
 * records, `sustained` (the sized run) and `small` (64 KiB, comparable with
 * STORAGE_SELF_TEST). Numbers come off the seeded rng, never Math.random,
 * so a seeded Twin replays the same card. The worst block is deliberately
 * far above the mean: real cards stall on an internal erase, and a bench
 * that only ever reports a tidy average never exercises the readout that
 * matters.
 */
export function handleStorageBench(d: MockKinoDevice, frame: Frame) {
  if (d.captureBusy()) {
    respondError(d, frame, 'BUSY', 'A capture or soak run is active');
    return;
  }
  const req = decodeJson<StorageBenchRequest>(frame.payload);
  const clamp = (v: number, b: { min: number; max: number }) => Math.min(b.max, Math.max(b.min, v));
  const askedKB =
    typeof req.sizeKB === 'number' && req.sizeKB > 0
      ? req.sizeKB
      : typeof req.sizeMB === 'number' && req.sizeMB > 0
        ? req.sizeMB * 1024
        : STORAGE_BENCH_SIZE_KB.default;
  const sizeKB = clamp(Math.round(askedKB), STORAGE_BENCH_SIZE_KB);
  const blockKB = clamp(Math.round(typeof req.blockKB === 'number' && req.blockKB > 0 ? req.blockKB : STORAGE_BENCH_BLOCK_KB.default), STORAGE_BENCH_BLOCK_KB);
  const passes = clamp(Math.round(typeof req.passes === 'number' && req.passes > 0 ? req.passes : STORAGE_BENCH_PASSES.default), STORAGE_BENCH_PASSES);
  if (d.scenarios.sdMissing) {
    respondError(d, frame, 'SD_NOT_MOUNTED', 'Benchmark stopped at SD_NOT_MOUNTED after 0 ms — no card mounted');
    return;
  }
  if (d.scenarios.sdFull) {
    respondError(d, frame, 'WRITE_FAILED', 'Benchmark stopped at WRITE_FAILED after 12 ms — no free space on the card');
    return;
  }
  const writeMBs = Math.round(d.rand(7.5, 11.5) * 100) / 100;
  const readMBs = Math.round(d.rand(15, 21) * 100) / 100;
  const pass = (kb: number, chunkKB: number): StorageBenchPass => {
    const bytes = kb * 1024;
    const chunkBytes = Math.min(chunkKB, kb) * 1024;
    const chunks = Math.ceil(bytes / chunkBytes);
    const writeMs = Math.max(1, Math.round((bytes / 1048576 / writeMBs) * 1000));
    const readMs = Math.max(1, Math.round((bytes / 1048576 / readMBs) * 1000));
    const meanUs = Math.round((writeMs * 1000) / chunks);
    const p95Us = Math.round(meanUs * d.rand(1.6, 2.2));
    const worstUs = Math.round(p95Us * d.rand(3, 9));
    const crc = hex8(d);
    return {
      bytes,
      writeMs,
      readMs,
      writeBytesPerSec: Math.round((bytes * 1000) / writeMs),
      readBytesPerSec: Math.round((bytes * 1000) / readMs),
      crc32Written: crc,
      crc32Read: crc,
      crcMatch: true,
      chunkBytes,
      chunks,
      worstWriteChunkUs: worstUs,
      bestWriteChunkUs: Math.max(1, Math.round(meanUs * d.rand(0.4, 0.7))),
      meanWriteChunkUs: meanUs,
      p95WriteChunkUs: p95Us,
    };
  };
  const sustained = pass(sizeKB, blockKB);
  const small = pass(STORAGE_BENCH_SMALL_KB, blockKB);
  const totalMs = (sustained.writeMs + sustained.readMs) * passes + small.writeMs + small.readMs + d.randInt(20, 60);
  const result: StorageBenchResult = {
    writeMBs,
    readMBs,
    worstBlockMs: sustained.worstWriteChunkUs / 1000,
    p95BlockMs: sustained.p95WriteChunkUs / 1000,
    bytes: sustained.bytes,
    ok: true,
    failedPhase: null,
    passes,
    totalMs,
    cleanupOk: true,
    sustained,
    small,
  };
  // Hold the lock for a scaled-down run, capped so a large request does
  // not stall the fixture's clock for a real minute.
  const holdMs = Math.min(2000, Math.round(totalMs / 20));
  d.captureBusyUntil = Math.max(d.captureBusyUntil, d.now() + holdMs);
  d.after(holdMs, () => {
    // A verified round trip at a megabyte rather than 64 KB — the same
    // evidence the firmware records for HWV SD_LDO_CH4.
    d.benchProven = true;
    d.log('SD', `bench ${sizeKB} KB × ${passes} @ ${blockKB} KB — write ${writeMBs} MB/s, worst block ${result.worstBlockMs.toFixed(1)} ms`);
    respond(d, frame, result);
  });
}

export function handleLinkStats(d: MockKinoDevice, frame: Frame) {
  const { cam } = decodeJson<{ cam: CamId }>(frame.payload);
  if (!CAM_IDS.includes(cam)) {
    respondError(d, frame, 'INVALID_ARGUMENT', 'cam must be cam1..cam4');
    return;
  }
  const link = d.linkStats[cam];
  const stats: CameraLinkStats = {
    cam,
    baud: d.uartBaud,
    connected: !d.busUnreachable(cam),
    rxFrames: link.rxFrames,
    txFrames: link.txFrames,
    rxBytes: link.rxBytes,
    txBytes: link.txBytes,
    crcErrors: link.crcErrors,
    decoderResyncs: link.decoderResyncs,
    timeouts: link.timeouts,
    retries: link.retries,
    duplicateFrames: link.duplicateFrames,
    lastSequence: link.lastSequence,
    latencyMaxMs: link.latencyMaxMs,
    lastNodeBootReason: d.busUnreachable(cam) ? null : 'power-on',
    lastError: link.lastError,
    // Every preview frame is a capture, a chunked read and a release over
    // this UART, so the finder's rate is a link measurement.
    viewfinderFpsX10: d.viewfinderFpsX10(cam),
  };
  respond(d, frame, stats);
}

export function handleLinkStatsReset(d: MockKinoDevice, frame: Frame) {
  const { cam } = decodeJson<{ cam: CamId }>(frame.payload);
  if (!CAM_IDS.includes(cam)) {
    respondError(d, frame, 'INVALID_ARGUMENT', 'cam must be cam1..cam4');
    return;
  }
  const keepSeq = d.linkStats[cam].lastSequence;
  d.linkStats[cam] = freshLinkCounters();
  d.linkStats[cam].lastSequence = keepSeq;
  respond(d, frame, { ok: true });
}

export function handleSoakTest(d: MockKinoDevice, frame: Frame) {
  const req = decodeJson<{ cam?: CamId; captures?: number; delayMs?: number; keepAll?: boolean }>(frame.payload);
  const cam = (req.cam ?? 'cam1') as CamId;
  if (!CAM_IDS.includes(cam)) {
    respondError(d, frame, 'INVALID_ARGUMENT', 'cam must be cam1..cam4');
    return;
  }
  if (d.busUnreachable(cam)) {
    respondError(d, frame, 'CAMERA_OFFLINE', `${cam.toUpperCase()} did not answer`);
    return;
  }
  if (d.scenarios.sdMissing) {
    respondError(d, frame, 'SD_NOT_MOUNTED', 'No durable storage path');
    return;
  }
  if (d.soakRunning) {
    respondError(d, frame, 'BUSY', 'A soak run is already active');
    return;
  }

  const captures = Math.min(Math.max(1, Math.floor(req.captures ?? 100)), 1000);
  const jobId = `job_${++d.jobCounter}`;
  d.jobs.set(jobId, { id: jobId, cmd: Cmd.CAMERA_SOAK_TEST, step: 0, steps: captures });
  d.soakRunning = true;
  respond(d, frame, { jobId, accepted: true });

  // The simulated bench compresses the requested delay the same way the
  // SYNC_BENCH mock compresses triggers — the summary math is what matters.
  const tick = Math.min(Math.max(100, Math.floor(req.delayMs ?? 1000)), 200);
  const batch = Math.max(1, Math.round(captures / 10));
  let successful = 0;
  let failed = 0;
  let crcErrors = 0;
  let timeouts = 0;
  let sdErrorCount = 0;
  const jpeg: number[] = [];
  const ready: number[] = [];
  const transfer: number[] = [];
  const sdWrite: number[] = [];
  const errorCounts = new Map<string, number>();
  let firstUuid: string | null = null;
  let lastUuid: string | null = null;
  const leakStart = d.leakKB;

  for (let i = 0; i < captures; i++) {
    d.after(40 + i * tick, () => {
      const job = d.jobs.get(jobId);
      if (!job) return; // cancelled by a reboot or a dropped link
      const r = benchCapture(d, cam);
      if (r.ok) {
        successful++;
        jpeg.push(r.jpegBytes!);
        ready.push(r.readyMs!);
        transfer.push(r.transferMs!);
        sdWrite.push(r.sdMs!);
        const uuid = mockUuid(d);
        if (firstUuid === null) firstUuid = uuid;
        lastUuid = uuid;
      } else {
        failed++;
        if (r.code === 'TRANSFER_CRC_MISMATCH') crcErrors++;
        if (r.code === 'CAMERA_OFFLINE') timeouts++;
        if (r.code!.startsWith('SD_')) sdErrorCount++;
        errorCounts.set(r.code!, (errorCounts.get(r.code!) ?? 0) + 1);
      }
      job.step = i + 1;
      if ((i + 1) % batch === 0 || i + 1 === captures) {
        sendEvent(d, Evt.JOB_PROGRESS, {
          jobId,
          progress: (i + 1) / captures,
          step: 'capture',
          message: `${i + 1}/${captures} captures, ${failed} failed`,
        });
      }
    });
  }

  const stat = (xs: number[]) => ({
    min: xs.length > 0 ? Math.min(...xs) : null,
    max: xs.length > 0 ? Math.max(...xs) : null,
    avg: xs.length > 0 ? Math.round(xs.reduce((a, b) => a + b, 0) / xs.length) : null,
  });

  d.after(40 + captures * tick + 60, () => {
    if (!d.jobs.delete(jobId)) return;
    d.soakRunning = false;
    const j = stat(jpeg);
    const rd = stat(ready);
    const tr = stat(transfer);
    const sw = stat(sdWrite);
    const leaked = d.leakKB - leakStart;
    sendEvent(d, Evt.JOB_COMPLETE, {
      jobId,
      result: {
        cam,
        attempted: captures,
        successful,
        failed,
        crcErrors,
        timeouts,
        nodeResets: 0,
        p4Resets: 0,
        sdErrors: sdErrorCount,
        minJpegBytes: j.min, maxJpegBytes: j.max, avgJpegBytes: j.avg,
        minCaptureReadyMs: rd.min, maxCaptureReadyMs: rd.max, avgCaptureReadyMs: rd.avg,
        minTransferMs: tr.min, maxTransferMs: tr.max, avgTransferMs: tr.avg,
        minSdWriteMs: sw.min, maxSdWriteMs: sw.max, avgSdWriteMs: sw.avg,
        heapDeltaKB: leaked > 0 ? -leaked : d.randInt(-1, 1),
        psramDeltaKB: leaked > 0 ? -4 * leaked : d.randInt(-2, 2),
        firstCaptureUuid: firstUuid,
        lastCaptureUuid: lastUuid,
        errors: Array.from(errorCounts, ([code, count]) => ({ code, count })),
      },
    });
    d.log('P4', `soak ${jobId} done — ${successful}/${captures} ok, ${failed} failed`);
  });
}

/**
 * GET_HW_VALIDATION: the runtime registry, mirrored row for row from
 * `hwv_item_t` (firmware/p4/main/hardware_validation.h) with the wire ids
 * `ITEM_IDS` carries in the matching `.c` — no `HWV_` prefix on the wire,
 * that is the C enum's spelling. 56 rows, in enum order, because the
 * registry is append-only (statuses persist in NVS by index) and a host
 * that counts them must see the number the firmware reports.
 *
 * An item is `validated` only on the terms the firmware uses: the real
 * event, on this unit. The rows nothing in firmware marks — CAM_PWR_EN,
 * SYNC_TRIGGER, the dead FLASH_EN_GPIO28 — stay `unvalidated` here too,
 * and the C6 rows flip only on the simulated-future profile with the radio
 * up, since no default build drives a pin toward the coprocessor.
 */
export function handleHwValidation(d: MockKinoDevice, frame: Frame) {
  const sd = !d.scenarios.sdMissing;
  const future = FIRMWARE_PROFILES[d.firmwareProfileId].simulatedFuture;
  const radioUp = future && !d.scenarios.wifiLost && d.networks.some((n) => n.autoJoin);
  const serverUp = radioUp && !d.scenarios.rollServerUnreachable;
  const item = (id: string, ok: boolean, detail?: string): HwValidationItem =>
    ok ? { id, status: 'validated', ...(detail ? { detail } : {}) } : { id, status: 'unvalidated' };
  const camUp = (id: CamId) => !d.busUnreachable(id) && d.cams[id].rebootUntil <= d.now();
  const sensorUp = (id: CamId) => camUp(id) && d.cams[id].fault !== 'sensor-missing';
  const sensorName = (id: CamId) => (d.cams[id].sensorProfile === 'OV5640_AF' ? 'OV5640' : 'OV3660');
  const camRows = (id: CamId): HwValidationItem[] => {
    const label = id.toUpperCase();
    return [
      item(`${label}_UART`, camUp(id), 'node HELLO answered'),
      item(`${label}_NODE_LINK`, camUp(id), 'node HELLO answered'),
      item(`${label}_SENSOR_DETECT`, sensorUp(id), sensorName(id)),
      item(`${label}_JPEG_TRANSFER`, d.captureProven && camUp(id), 'transfer CRC matched node CRC'),
      item(`${label}_SD_WRITE`, d.captureProven && camUp(id) && sd, 'frame written and closed clean'),
    ];
  };
  const items: HwValidationItem[] = [
    // The host is literally talking to this device, so its Studio
    // transport is proven by construction.
    item('USB_SERIAL_JTAG', true, 'host frame decoded over USB-Serial-JTAG'),
    item('SD_CLK_GPIO43', sd, 'mounted'),
    item('SD_CMD_GPIO44', sd, 'mounted'),
    item('SD_D0_GPIO39', sd, 'mounted'),
    item('SD_D1_GPIO40', sd, 'mounted'),
    item('SD_D2_GPIO41', sd, 'mounted'),
    item('SD_D3_GPIO42', sd, 'mounted'),
    item('SD_LDO_CH4', sd, d.benchProven ? 'bench read-back CRC verified' : 'mounted'),
    // JP1 pins 7 and 9; board_d4v1.h BOARD_CAM1_TX / BOARD_CAM1_RX.
    item('CAM1_TX_GPIO52', camUp('cam1'), 'node HELLO answered'),
    item('CAM1_RX_GPIO51', camUp('cam1'), 'node HELLO answered'),
    item('CAM1_BAUD_921600', camUp('cam1'), 'node HELLO at 921600'),
    item('CAM1_NODE_LINK', camUp('cam1'), 'node HELLO answered'),
    item('CAM1_SENSOR_DETECT', sensorUp('cam1'), sensorName('cam1')),
    item('CAM1_CAPTURE', d.captureProven, 'checksummed capture'),
    item('CAM1_JPEG_TRANSFER', d.captureProven, 'transfer CRC matched node CRC'),
    item('CAM1_SD_WRITE', d.captureProven && sd, 'stored file checksum verified'),
    // The body. Each flips on the real event: the panel lit, the codec
    // answered, samples were clocked out. All of that happened at boot.
    item('DSI_PANEL_ST7701', true, 'init table accepted, DPI running'),
    item('BACKLIGHT_GPIO23', true, 'driven high at panel init'),
    item('I2C_SHARED_BUS', true, 'GT911 and ES8311 both answered'),
    item('TOUCH_GT911', true, 'first touch reported'),
    item('AUDIO_ES8311', true, 'answered at 0x18 on the shared bus'),
    item('AUDIO_AMP_GPIO11', d.config.body.sounds.startup, 'samples clocked out with the amp enabled'),
    // Driving the pin proves the P4 end and nothing past it: unmarked,
    // like the firmware, until a meter on the bank's rail says otherwise.
    item('CAM_PWR_EN_GPIO31', false),
    ...camRows('cam2'),
    ...camRows('cam3'),
    ...camRows('cam4'),
    // The shared trigger: capture.c drives it; the row waits on a node that
    // says it saw the edge, or a scope on JP1 19.
    item('SYNC_TRIGGER_GPIO32', false),
    // Dead row since ECN-0003 — GPIO28 went to the shutter and the flash has
    // no P4 pin. Can never flip on a D4-V1 body; kept for its NVS index.
    item('FLASH_EN_GPIO28', false),
    item('BTN_SHUTTER', d.shutterPressed, 'GPIO28 pressed on JP1 21'),
    // ESP32-C6 radio, in bring-up order. None can flip in the default build.
    item('SD_SLOT0', sd, 'mounted on slot 0'),
    item('C6_EN_GPIO54', radioUp, 'enable line behaviour measured'),
    item('C6_SDIO_PINS', radioUp, 'hosted transport enumerated on slot 1'),
    item('C6_LINK_HANDSHAKE', radioUp, 'transport usable both directions'),
    item('C6_SLAVE_VERSION', radioUp, 'hosted slave version matched'),
    item('C6_WIFI_SCAN', radioUp, 'scan returned networks'),
    item('C6_WIFI_ASSOCIATE', radioUp, 'associated to a named network'),
    item('C6_DHCP', radioUp, '192.168.1.74'),
    item('C6_DNS', serverUp, 'API host name resolved'),
    item('C6_SNTP', radioUp && d.clockSource === 'network', 'wall clock adopted from the network'),
    item('C6_TLS', serverUp, 'certificate-verified HTTPS response'),
    item('SD_C6_COEXIST', radioUp && sd, 'scan succeeded before and after card I/O'),
    item('C6_ROLL_UPLOAD', serverUp && d.uploads.uploaded > 0, 'one capture reached a Roll'),
    item('ROLL_DEVICE_REGISTER', serverUp && d.rollCredentials !== null, 'server issued a device credential'),
    item('ROLL_RECONNECT', false),
  ];
  respond(d, frame, { p4ResetReason: d.resetReason, items });
}

// ---- UART link benchmark ----

export function handleLinkBench(d: MockKinoDevice, frame: Frame) {
  if (d.scenarios.legacyFirmware) {
    respondError(d, frame, 'UNSUPPORTED_COMMAND', 'Link benchmark not implemented in this firmware');
    return;
  }
  const req = decodeJson<{ baud?: number; bytes?: number }>(frame.payload);
  const baud = req.baud ?? d.uartBaud;
  const bytes = Math.min(req.bytes ?? 262_144, 1_048_576);

  // Error behavior rises with baud: clean to 1.5M, marginal at 2M on the
  // longest harness, unusable at 3M until wiring is improved.
  const errorRate =
    baud <= 921_600 ? 0 : baud <= 1_500_000 ? 0 : baud <= 2_000_000 ? 0.0000012 : 0.000045;

  d.after(900, () => {
    const channels = CAM_IDS.map((cam, i) => {
      // CAM4 sits at the end of the longest run in the V1 harness.
      const penalty = i === 3 ? 2.2 : i === 0 ? 1.3 : 1;
      const crcErrors = Math.round(bytes * errorRate * penalty * d.rand(0.6, 1.4));
      const framingErrors = crcErrors > 0 ? Math.round(crcErrors * d.rand(0.1, 0.5)) : 0;
      // Payload throughput after 8N1 framing and protocol overhead.
      let kbytesPerSec = Math.round(((baud / 10) * d.rand(0.86, 0.93)) / 1024);
      // KINO Twin §20 slow-uart: this channel degrades, dragging the
      // overall bench duration up since it becomes the slowest channel.
      if (d.cams[cam].fault === 'slow-uart') kbytesPerSec = Math.round(kbytesPerSec / 8);
      return { cam, bytes, kbytesPerSec, crcErrors, framingErrors };
    });
    const clean = channels.every((c) => c.crcErrors === 0 && c.framingErrors === 0);
    // Concurrent transfer: wall clock is the slowest channel, not the sum.
    const slowest = Math.min(...channels.map((c) => c.kbytesPerSec));
    const durationMs = Math.round((bytes / 1024 / slowest) * 1000);
    d.log(
      'P4',
      `link bench @ ${baud}: ${clean ? 'clean' : 'errors'} · ${slowest} KB/s per channel`,
    );
    respond(d, frame, { baud, durationMs, channels, clean, concurrent: true });
  });
}
