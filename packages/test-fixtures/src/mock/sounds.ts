// Custom shutter sounds: GET_SOUNDS, SOUND_BEGIN/CHUNK/END, SOUND_READ, SOUND_DELETE.

import { BUILTIN_SHUTTER_SOUNDS, Cmd, SOUND_NAME_MAX, decodeJson } from '@kino/kdp';
import type { Frame } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { MAX_CUSTOM_SOUNDS, MAX_SOUND_KB, SOUND_ID_RE } from './model';
import { respond, respondBytes, respondError } from './outbound';
import { wavProbeWhy } from './wav';

// ---- firmware ----

// ---- sounds ----

export function handleSound(d: MockKinoDevice, frame: Frame, cmd: Cmd) {
  if (d.scenarios.legacyFirmware) {
    respondError(d, frame, 'UNSUPPORTED_COMMAND', 'Custom sounds not implemented in this firmware');
    return;
  }
  switch (cmd) {
    case Cmd.GET_SOUNDS:
      respond(d, frame, {
        custom: [...d.customSounds.values()].map((s) => s.info),
        maxCustom: MAX_CUSTOM_SOUNDS,
        maxSoundKB: MAX_SOUND_KB,
      });
      return;
    case Cmd.SOUND_BEGIN: {
      const req = decodeJson<{ id: string; name: string; sizeBytes: number; durationMs: number }>(frame.payload);
      if (d.soundSession) {
        respondError(d, frame, 'BUSY', 'A sound upload is already in progress');
        return;
      }
      if ((BUILTIN_SHUTTER_SOUNDS as readonly string[]).includes(req.id)) {
        respondError(d, frame, 'BAD_ID', 'Builtin sound ids cannot be overwritten');
        return;
      }
      /* The id becomes a filename under /sdcard/KINO/SOUNDS, so the pattern
       * is checked before anything else is done with it — firmware validates
       * it (D18) and a mock that did not let a host ship an id the bench
       * refuses. */
      if (typeof req.id !== 'string' || !SOUND_ID_RE.test(req.id)) {
        respondError(d, frame, 'BAD_ID', `Sound id must match ${SOUND_ID_RE.source}`);
        return;
      }
      /* Cap the name, do not trim it. A silently shortened name comes back
       * on the next GET_SOUNDS as a clip the host did not upload, and the
       * host cannot tell that from a name it got wrong itself. */
      const soundName = String(req.name ?? req.id);
      if (soundName.length === 0 || soundName.length > SOUND_NAME_MAX) {
        respondError(d, frame, 'BAD_NAME', `Sound name must be 1 to ${SOUND_NAME_MAX} characters`);
        return;
      }
      if (!req.sizeBytes || req.sizeBytes < 44 || req.sizeBytes > MAX_SOUND_KB * 1024) {
        respondError(d, frame, 'BAD_SIZE', `Sound must be 44 bytes to ${MAX_SOUND_KB} KB`);
        return;
      }
      if (!d.customSounds.has(req.id) && d.customSounds.size >= MAX_CUSTOM_SOUNDS) {
        respondError(d, frame, 'SOUND_SLOTS_FULL', `All ${MAX_CUSTOM_SOUNDS} sound slots are used. Delete one first.`);
        return;
      }
      d.soundSession = {
        id: ++d.soundSessionCounter,
        info: {
          id: req.id,
          name: soundName,
          sizeBytes: req.sizeBytes,
          durationMs: Math.max(0, Math.round(req.durationMs ?? 0)),
        },
        data: new Uint8Array(req.sizeBytes),
        received: 0,
      };
      respond(d, frame, { sessionId: d.soundSession.id, chunkSize: 8192 });
      return;
    }
    case Cmd.SOUND_CHUNK: {
      /* Host→device chunks carry an 8-byte header (kdp-framing.md
       * "Binary payloads"). Checked first, before the session lookup: a
       * frame too short to hold its own header is malformed whatever the
       * session state, and reading it makes getUint32 throw a RangeError
       * inside a setTimeout, where the throw took the whole mock down
       * instead of NACKing one frame. */
      if (frame.payload.length < 8) {
        respondError(d,
          frame,
          'BAD_REQUEST',
          `SOUND_CHUNK needs an 8-byte sessionId/offset header, got ${frame.payload.length}`,
        );
        return;
      }
      const s = d.soundSession;
      if (!s) {
        respondError(d, frame, 'NO_SESSION', 'No sound upload active');
        return;
      }
      const view = new DataView(frame.payload.buffer, frame.payload.byteOffset);
      const sessionId = view.getUint32(0, true);
      const offset = view.getUint32(4, true);
      const data = frame.payload.subarray(8);
      if (sessionId !== s.id) {
        respondError(d, frame, 'BAD_SESSION', 'Stale sound upload session');
        return;
      }
      // No holes (kdp_sounds.c): a resend may start at or before what is
      // in, never past it. The session stays open for the missing bytes.
      if (offset > s.received) {
        respondError(d, frame, 'BAD_OFFSET', `Chunk at ${offset} leaves a gap; next expected at ${s.received}`);
        return;
      }
      if (offset + data.length > s.info.sizeBytes) {
        d.soundSession = null;
        respondError(d, frame, 'BAD_OFFSET', 'Chunk past the announced sound size');
        return;
      }
      s.data.set(data, offset);
      s.received = Math.max(s.received, offset + data.length);
      respond(d, frame, { ok: true, received: s.received });
      return;
    }
    case Cmd.SOUND_END: {
      const s = d.soundSession;
      if (!s) {
        respondError(d, frame, 'NO_SESSION', 'No sound upload active');
        return;
      }
      if (s.received < s.info.sizeBytes) {
        respondError(d, frame, 'SHORT_SOUND', `Received ${s.received} of ${s.info.sizeBytes} bytes`);
        return;
      }
      /* The format check is here and not at SOUND_BEGIN because BEGIN sees
       * only a size and a name (kdp_sounds.c `handle_end`, `wav_probe`).
       * 16 kHz mono 16-bit PCM or BAD_FORMAT with the reason, and the
       * session is gone — the clip never becomes a .WAV the shutter would
       * later try to play as samples. */
      const why = wavProbeWhy(s.data);
      if (why !== null) {
        d.soundSession = null;
        respondError(d, frame, 'BAD_FORMAT', why);
        return;
      }
      d.soundSession = null;
      d.customSounds.set(s.info.id, { info: s.info, data: s.data });
      d.log('P4', `sound stored: ${s.info.name} (${Math.round(s.info.sizeBytes / 1024)} KB)`);
      respond(d, frame, { ok: true, sound: s.info });
      return;
    }
    case Cmd.SOUND_READ: {
      const req = decodeJson<{ id: string; offset: number; length: number }>(frame.payload);
      const entry = d.customSounds.get(req.id);
      if (!entry) {
        respondError(d, frame, 'NOT_FOUND', `No sound ${req.id}`);
        return;
      }
      const offset = Math.max(0, req.offset | 0);
      const length = Math.min(Math.max(1, req.length | 0), 8192);
      respondBytes(d, frame, entry.data.subarray(offset, Math.min(offset + length, entry.data.length)));
      return;
    }
    case Cmd.SOUND_DELETE: {
      const { id } = decodeJson<{ id: string }>(frame.payload);
      if (!d.customSounds.delete(id)) {
        respondError(d, frame, 'NOT_FOUND', `No sound ${id}`);
        return;
      }
      // A deleted clip cannot stay selected — fall back like firmware would.
      if (d.config.shoot.shutterSound === id) {
        d.config.shoot.shutterSound = 'click';
        d.configRevision++;
        d.log('P4', `shutter sound reset to CLICK — ${id} deleted`);
      } else {
        d.log('P4', `sound deleted: ${id}`);
      }
      respond(d, frame, { ok: true });
      return;
    }
  }
}
