// Device to host: events, replies, and the transport faults a scenario injects
// on the way out (corruption, split writes, coalescing, link drop).

import { Evt, FrameFlags, PROTOCOL_VERSION, encodeFrame, encodeJson } from '@kino/kdp';
import type { Frame } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import type { ScreenReply } from '../MockScreen';
import { stopAmbient } from './ambient';
import { stopUploadDrain } from './uploads';
import { bootSpewBytes } from './wire';

// ---- frame plumbing ----

export function sendEvent(d: MockKinoDevice, type: Evt, payload: unknown) {
  sendFrame(d, { version: PROTOCOL_VERSION, type, flags: FrameFlags.EVENT, seq: 0, payload: encodeJson(payload) });
}

/**
 * Name the reply's kdp type at the call (`satisfies CapabilitiesResponse`):
 * the payload is JSON on the wire, so only the call site can tie this end
 * of the contract to types.ts.
 */
export function respond<T>(d: MockKinoDevice, frame: Frame, payload: T) {
  sendFrame(d, {
    version: PROTOCOL_VERSION,
    type: frame.type,
    flags: FrameFlags.RESPONSE,
    seq: frame.seq,
    payload: encodeJson(payload),
  });
}

export function respondBytes(d: MockKinoDevice, frame: Frame, bytes: Uint8Array) {
  sendFrame(d, {
    version: PROTOCOL_VERSION,
    type: frame.type,
    flags: FrameFlags.RESPONSE | FrameFlags.BINARY,
    seq: frame.seq,
    payload: bytes,
  });
}

export function respondError(d: MockKinoDevice, frame: Frame, code: string, message: string) {
  sendFrame(d, {
    version: PROTOCOL_VERSION,
    type: frame.type,
    flags: FrameFlags.RESPONSE | FrameFlags.ERROR,
    seq: frame.seq,
    payload: encodeJson({ code, message }),
  });
}

export function sendFrame(d: MockKinoDevice, frame: Frame) {
  if (!d.sink) return;
  let bytes: Uint8Array;
  try {
    bytes = encodeFrame(frame);
  } catch {
    // encodeFrame throws on an unencodable frame — a request that arrived
    // with seq 0 makes every response to it unencodable too, so the
    // dispatch error boundary would throw INSIDE its own catch and take
    // the mock down. An unsendable frame is a dropped frame, not a dead
    // device; the host sees the same thing real firmware would show it
    // for garbage input: silence and a resync.
    return;
  }
  if (d.scenarios.badCrc && frame.flags & FrameFlags.RESPONSE) {
    bytes = bytes.slice();
    bytes[bytes.length - 3] ^= 0xff; // corrupt CRC in transit
    d.scenarios.badCrc = false;
    d.scenarioCb?.();
  }
  if (d.scenarios.droppedByte && frame.flags & FrameFlags.RESPONSE) {
    // One byte vanishes mid-frame: CRC fails, the decoder resyncs, the
    // request times out — the shape of a marginal cable, not a NACK.
    const cut = 6 + Math.floor(d.rng() * Math.max(1, bytes.length - 7));
    const shorter = new Uint8Array(bytes.length - 1);
    shorter.set(bytes.subarray(0, cut));
    shorter.set(bytes.subarray(cut + 1), cut);
    bytes = shorter;
    d.scenarios.droppedByte = false;
    d.scenarioCb?.();
  }
  if (d.scenarios.midFrameDisconnect && frame.flags & FrameFlags.RESPONSE) {
    d.scenarios.midFrameDisconnect = false;
    d.scenarioCb?.();
    emit(d, bytes.subarray(0, Math.max(1, Math.floor(bytes.length / 2))));
    dropLink(d);
    return;
  }
  if (d.scenarios.duplicateFrame && frame.flags & FrameFlags.RESPONSE) {
    // A retransmitted duplicate: same bytes twice. The client must settle
    // the request once and drop the second copy by sequence number.
    d.scenarios.duplicateFrame = false;
    d.scenarioCb?.();
    writeOut(d, bytes);
  }
  writeOut(d, bytes);
}

/**
 * The one place bytes leave the device. 04 §19 wants both failure modes of a
 * byte stream visible here: one frame arriving as several reads, and several
 * frames arriving as one. Neither changes the bytes, only their grouping —
 * a decoder that assumes read boundaries are frame boundaries breaks on both.
 */
export function writeOut(d: MockKinoDevice, bytes: Uint8Array) {
  if (d.scenarios.coalescedFrames) {
    d.coalescer.push(bytes);
    return;
  }
  emit(d, bytes);
}

export function emit(d: MockKinoDevice, bytes: Uint8Array) {
  const sink = d.sink;
  if (!sink) return;
  if (d.scenarios.baudMismatch) {
    // A mis-set serial port doesn't drop bytes, it mangles all of them —
    // nothing frames, HELLO can't complete, until the rate is corrected.
    bytes = bytes.map((b) => b ^ 0xa5);
  }
  if (!d.scenarios.splitFrames || bytes.length < 4) {
    sink(bytes);
    return;
  }
  // Two or three writes per frame, always cutting inside the payload so a
  // header lands split across reads at least some of the time.
  let offset = 0;
  while (offset < bytes.length) {
    const remaining = bytes.length - offset;
    const n = remaining <= 3 ? remaining : d.randInt(1, Math.max(1, remaining - 1));
    sink(bytes.subarray(offset, offset + n));
    offset += n;
  }
}

/** ESP32 ROM/bootloader chatter on the same UART — unframed, must resync. */
export function emitBootSpew(d: MockKinoDevice) {
  const sink = d.sink;
  if (!sink) return;
  sink(bootSpewBytes());
}

/** Yank the link without a reboot — no reply, no close frame, just gone. */
export function dropLink(d: MockKinoDevice) {
  const closeCb = d.forceCloseCb;
  stopAmbient(d);
  for (const t of d.timers) clearTimeout(t);
  d.timers.clear();
  d.soakRunning = false; // its timers are gone, see detach()
  // Same teardown as detach(): the device state survives, but nothing
  // scheduled by this connection may outlive it.
  d.coalescer.cancel();
  stopUploadDrain(d);
  d.sink = null;
  d.forceCloseCb = null;
  d.emitTelemetry({ t: 'link', connected: false });
  closeCb?.();
}

export function respondScreen(d: MockKinoDevice, frame: Frame, reply: ScreenReply) {
  if (reply.kind === 'json') respond(d, frame, reply.body);
  else if (reply.kind === 'bytes') respondBytes(d, frame, reply.bytes);
  else respondError(d, frame, reply.code, reply.message);
}
