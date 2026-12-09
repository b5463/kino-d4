// MEDIA_*: list, info, thumb, read, delete, favorite, pivot.

import { Cmd, decodeJson } from '@kino/kdp';
import type { Frame, MediaPivotResponse } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { parsePivot } from './defaults';
import { respond, respondBytes, respondError } from './outbound';

// ---- media (P4 file server) ----

export async function handleMedia(d: MockKinoDevice, frame: Frame, cmd: Cmd) {
  if (d.scenarios.sdMissing) {
    d.sdErrors++;
    respondError(d, frame, 'SD_MISSING', 'No SD card mounted');
    return;
  }
  try {
    switch (cmd) {
      case Cmd.MEDIA_LIST: {
        const req = decodeJson<{ cursor?: number; limit?: number }>(frame.payload);
        const all = d.media.list();
        const cursor = Math.max(0, req.cursor ?? 0);
        const limit = Math.min(Math.max(1, req.limit ?? 100), 100);
        const items = all.slice(cursor, cursor + limit);
        const next = cursor + items.length;
        respond(d, frame, {
          total: all.length,
          items,
          nextCursor: next < all.length ? next : null,
          hasMore: next < all.length,
        });
        d.emitTelemetry({ t: 'sd', activity: 'read' });
        return;
      }
      case Cmd.MEDIA_INFO: {
        const { id } = decodeJson<{ id: string }>(frame.payload);
        const info = await d.media.info(id);
        if (!info) respondError(d, frame, 'NOT_FOUND', `No capture ${id}`);
        else {
          respond(d, frame, info);
          d.emitTelemetry({ t: 'sd', activity: 'read' });
        }
        return;
      }
      case Cmd.MEDIA_THUMB: {
        /* Paged exactly like MEDIA_READ. A thumbnail is small but not
         * bounded: a noisy 320x240 frame can encode past MAX_PAYLOAD, and a
         * reply that silently did not fit would reach the client as a
         * truncated JPEG rather than as an error. Omitting offset and
         * length still asks for the first page, so a caller that knows its
         * thumbnails are small needs no extra round trip. */
        const req = decodeJson<{ id: string; offset?: number; length?: number }>(frame.payload);
        const bytes = await d.media.thumb(req.id);
        if (!bytes) respondError(d, frame, 'NOT_FOUND', `No capture ${req.id}`);
        else {
          const offset = Math.max(0, req.offset ?? 0);
          const length = Math.min(Math.max(1, req.length ?? 8192), 8192);
          respondBytes(d, frame, bytes.subarray(offset, Math.min(offset + length, bytes.length)));
          d.emitTelemetry({ t: 'sd', activity: 'read' });
        }
        return;
      }
      case Cmd.MEDIA_READ: {
        const req = decodeJson<{ id: string; file?: string; offset?: number; length?: number }>(frame.payload);
        /* `file` is an allow-list on the device (MediaReadRequest), and the
         * two refusals are different answers: a name that can never exist is
         * BAD_REQUEST, a name that could but does not is NOT_FOUND. Omitting
         * it asks for C1.JPG. */
        const result = await d.media.fileBytes(req.id, req.file);
        if (!result.ok) {
          respondError(d, frame, result.code, result.message);
          return;
        }
        const bytes = result.bytes;
        const offset = Math.max(0, (req.offset ?? 0) | 0);
        const length = Math.min(Math.max(1, (req.length ?? 8192) | 0), 8192);
        respondBytes(d, frame, bytes.subarray(offset, Math.min(offset + length, bytes.length)));
        d.emitTelemetry({ t: 'sd', activity: 'read' });
        return;
      }
      case Cmd.MEDIA_DELETE: {
        const { id } = decodeJson<{ id: string }>(frame.payload);
        if (!d.media.delete(id)) respondError(d, frame, 'NOT_FOUND', `No capture ${id}`);
        else {
          d.log('SD', `${id} deleted`);
          respond(d, frame, { ok: true });
          d.emitTelemetry({ t: 'sd', activity: 'write' });
        }
        return;
      }
      case Cmd.MEDIA_FAVORITE: {
        const { id, favorite } = decodeJson<{ id: string; favorite: boolean }>(frame.payload);
        if (!d.media.setFavorite(id, favorite)) respondError(d, frame, 'NOT_FOUND', `No capture ${id}`);
        else {
          respond(d, frame, { ok: true });
          d.emitTelemetry({ t: 'sd', activity: 'write' });
        }
        return;
      }
      case Cmd.MEDIA_PIVOT: {
        // Firmware 0.4.73: the pin goes into META.JSON as a top-level
        // block, fractions of the aiming lens's frame. Null removes it.
        const req = decodeJson<{ id?: unknown; pivot?: unknown }>(frame.payload);
        const id = typeof req.id === 'string' ? req.id : '';
        const pivot = req.pivot === null ? null : parsePivot(req.pivot);
        if (!id || pivot === undefined) {
          respondError(d, frame, 'BAD_REQUEST', 'MEDIA_PIVOT needs an id and a pivot {x, y} in 0..1, or null');
          return;
        }
        if (!d.media.setPivot(id, pivot)) respondError(d, frame, 'NOT_FOUND', `No META.JSON for ${id}`);
        else {
          d.log('SD', pivot ? `${id} pinned at ${pivot.x.toFixed(2)},${pivot.y.toFixed(2)}` : `${id} pin removed`);
          respond(d, frame, { id, pivot: d.media.pivot(id) } satisfies MediaPivotResponse);
          d.emitTelemetry({ t: 'sd', activity: 'write' });
        }
        return;
      }
      default:
        respondError(d, frame, 'UNKNOWN_CMD', 'Unhandled media command');
    }
  } catch (err) {
    respondError(d, frame, 'MEDIA_ERROR', err instanceof Error ? err.message : String(err));
  }
}
