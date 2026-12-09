// Firmware update transfer: FW_BEGIN, FW_CHUNK, FW_END and the apply/reboot chain.

import { ALL_TARGETS, decodeJson } from '@kino/kdp';
import type { Frame, FwBeginResponse, FwEndResponse, LogSource, TargetId } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { profileForVersion } from '../firmwareProfiles';
import { sha256Hex } from '../sha256';
import { isCamTarget } from './model';
import { respond, respondError } from './outbound';

export function handleFwBegin(d: MockKinoDevice, frame: Frame) {
  const req = decodeJson<{ target: TargetId; size: number; sha256: string; version: string }>(frame.payload);
  if (!d.maintenance) {
    respondError(d, frame, 'MAINT_REQUIRED', 'Enter maintenance mode before updating firmware');
    return;
  }
  if (d.fwSession) {
    respondError(d, frame, 'BUSY', `Update already in progress for ${d.fwSession.target}`);
    return;
  }
  // The firmware's order: target, then size (kdp_server.c handle_fw_begin).
  if (!ALL_TARGETS.includes(req.target)) {
    respondError(d, frame, 'INVALID_ARGUMENT', 'target must be p4 or cam1..cam4');
    return;
  }
  // A missing or fractional size used to pass and allocate an empty image.
  if (!Number.isInteger(req.size) || req.size <= 0 || req.size > 4 * 1024 * 1024) {
    respondError(d, frame, 'BAD_SIZE', 'Image size out of range');
    return;
  }
  if (typeof req.sha256 !== 'string' || !/^[0-9a-f]{64}$/i.test(req.sha256)) {
    respondError(d, frame, 'INVALID_ARGUMENT', 'sha256 must be 64 hex digits');
    return;
  }
  if (req.target === 'c6') {
    // Honest refusal rather than a simulated flash. This device has no radio
    // coprocessor, so there is no image to replace and no version to report
    // afterwards; pretending otherwise would let a host believe it had
    // updated a chip that does not exist.
    respondError(d, frame, 'CAM_UNREACHABLE', 'This device has no C6 radio coprocessor');
    return;
  }
  if (isCamTarget(req.target) && d.busUnreachable(req.target)) {
    respondError(d, frame, 'CAM_UNREACHABLE', `${req.target.toUpperCase()} is offline`);
    return;
  }
  const failAt = req.target === 'cam3' && d.scenarios.failedUpdate ? Math.floor(req.size * 0.6) : null;
  d.fwSession = {
    id: ++d.fwSessionCounter,
    target: req.target,
    size: req.size,
    sha256: req.sha256,
    version: req.version,
    received: 0,
    failAt,
    image: new Uint8Array(req.size),
  };
  d.fwStates[req.target] = { state: 'receiving' };
  if (isCamTarget(req.target)) d.cams[req.target].updating = true;
  d.log('P4', `fw begin ${req.target} — ${req.version}, ${Math.round(req.size / 1024)} KB`);
  d.emitTelemetry({ t: 'fw', target: req.target, state: 'receiving', pct: 0 });
  respond(d, frame, { sessionId: d.fwSession.id, chunkSize: 8192 } satisfies FwBeginResponse);
}

export function handleFwChunk(d: MockKinoDevice, frame: Frame) {
  const s = d.fwSession;
  if (!s) {
    respondError(d, frame, 'NO_SESSION', 'No firmware session active');
    return;
  }
  const view = new DataView(frame.payload.buffer, frame.payload.byteOffset);
  const sessionId = view.getUint32(0, true);
  const offset = view.getUint32(4, true);
  const dataLen = frame.payload.length - 8;
  if (sessionId !== s.id) {
    respondError(d, frame, 'BAD_SESSION', 'Stale firmware session');
    return;
  }
  // As fw_update.c: in order, no gaps. A lone last chunk used to pass the
  // FW_END length check with nothing before it.
  if (offset !== s.received) {
    respondError(d, frame, 'BAD_OFFSET', 'Chunks must arrive in order');
    return;
  }
  if (s.failAt !== null && offset + dataLen >= s.failAt) {
    const pct = Math.round((offset / s.size) * 100);
    d.log('P4', `${s.target} flash write failed at 0x${offset.toString(16)}`);
    d.fwStates[s.target] = { state: 'error', error: 'flash write failed' };
    if (isCamTarget(s.target)) d.cams[s.target].updating = false;
    d.fwSession = null;
    d.scenarios.failedUpdate = false; // one-shot — a retry will succeed
    d.scenarioCb?.();
    d.emitTelemetry({ t: 'fw', target: s.target, state: 'error', pct });
    respondError(d, frame, 'FLASH_WRITE', `${s.target.toUpperCase()} flash write failed at ${pct}%`);
    return;
  }
  if (offset + dataLen > s.size) {
    respondError(d, frame, 'BAD_OFFSET', `Chunk ends at ${offset + dataLen}, image is ${s.size} bytes`);
    return;
  }
  s.image.set(frame.payload.subarray(8), offset);
  s.received = offset + dataLen;
  d.emitTelemetry({ t: 'fw', target: s.target, state: 'receiving', pct: Math.round((s.received / s.size) * 100) });
  respond(d, frame, { ok: true, received: s.received });
}

export function handleFwEnd(d: MockKinoDevice, frame: Frame) {
  const s = d.fwSession;
  if (!s) {
    respondError(d, frame, 'NO_SESSION', 'No firmware session active');
    return;
  }
  if (s.received < s.size) {
    respondError(d, frame, 'SHORT_IMAGE', `Received ${s.received} of ${s.size} bytes`);
    return;
  }
  d.fwSession = null;
  const target = s.target;
  d.fwStates[target] = { state: 'verifying' };
  d.emitTelemetry({ t: 'fw', target, state: 'verifying' });
  // Real verification: hash what actually arrived against the declared
  // digest. Answering `verified: true` without hashing would let a corrupt
  // image pass end-to-end in the reference device.
  const actualSha = sha256Hex(s.image);
  if (actualSha !== s.sha256.toLowerCase()) {
    d.log('P4', `${target} sha256 mismatch — image rejected, nothing flashed`);
    d.fwStates[target] = { state: 'error', error: 'sha256 mismatch' };
    if (isCamTarget(target)) d.cams[target].updating = false;
    d.emitTelemetry({ t: 'fw', target, state: 'error' });
    respondError(d, frame, 'SHA256_MISMATCH', `${target.toUpperCase()} image hash does not match FW_BEGIN declaration`);
    return;
  }
  respond(d, frame, { ok: true, verified: true } satisfies FwEndResponse);
  d.log('P4', `${target} image received — sha256 verified`);

  // afterLifecycle, not after(): a host that hangs up after the FW_END ack
  // must not leave the target stuck in `verifying` and never rebooted.
  if (target === 'p4') {
    d.afterLifecycle(900, () => {
      d.fwStates.p4 = { state: 'applying' };
      d.emitTelemetry({ t: 'fw', target, state: 'applying' });
      d.log('P4', 'writing p4 ota partition');
    });
    d.afterLifecycle(2200, () => {
      d.p4Fw = s.version;
      // Issue #72: installing an artifact whose version maps to a known
      // firmware profile makes the device BECOME that firmware — flashing
      // the real 0.1.0 build produces an honest Milestone 1B device.
      const mapped = profileForVersion(s.version);
      if (mapped && mapped !== d.firmwareProfileId) d.setFirmwareProfile(mapped);
      d.fwStates.p4 = { state: 'rebooting' };
      d.emitTelemetry({ t: 'fw', target, state: 'rebooting' });
      d.log('P4', 'update applied — rebooting');
    });
    d.afterLifecycle(2800, () => d.reboot('ota-update'));
  } else if (isCamTarget(target)) {
    d.afterLifecycle(900, () => {
      d.fwStates[target] = { state: 'applying' };
      d.emitTelemetry({ t: 'fw', target, state: 'applying' });
      d.log('P4', `${target} flashing app partition`);
    });
    d.afterLifecycle(2400, () => {
      d.fwStates[target] = { state: 'rebooting' };
      d.cams[target].updating = false;
      d.cams[target].rebootUntil = d.now() + 1800;
      d.emitTelemetry({ t: 'fw', target, state: 'rebooting' });
      d.log(('C' + target.slice(-1)) as LogSource, 'rebooting into new firmware');
    });
    d.afterLifecycle(4300, () => {
      d.cams[target].fw = s.version;
      d.fwStates[target] = { state: 'ready' };
      d.emitTelemetry({ t: 'fw', target, state: 'ready' });
      d.log(('C' + target.slice(-1)) as LogSource, `OV3660 ready — fw ${s.version}`);
    });
  }
}
