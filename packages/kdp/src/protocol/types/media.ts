// KDP wire types: captures and media reads. Import through ../types.

import type { CamId } from './core';
import type { Resolution } from './config';

// ---- Media ----

export type CaptureKind = 'wiggle' | 'quad';

export interface CaptureSummary {
  id: string; // WG_0042 / QD_0007
  kind: CaptureKind;
  ts: number; // epoch ms
  recipeIds: string[]; // 1 entry for wiggle, 4 for quad
  favorite: boolean;
  resolution: Resolution;
  totalKB: number;
}

export interface CaptureFile {
  /**
   * `C1.JPG`..`C4.JPG` — the names the firmware actually writes into
   * `/KINO/CAPTURES/<uuid>/`, and the same names `MediaReadRequest.file`
   * allows. Not `C1_RAW.JPG`: that suffix exists only in the ZIP Studio
   * builds on export, and the mock reporting it here was the one place the
   * two naming schemes met and disagreed.
   */
  name: string;
  sizeBytes: number;
  /**
   * Lowercase-hex SHA-256 of the file, **omitted by every shipped body**:
   * hashing four multi-megabyte JPEGs on request would block the link for
   * seconds, so `kdp_server.c` leaves the key out rather than fill it with a
   * wrong or empty digest (contract D20). A reader that finds it absent must
   * report the transfer as unverified — never invent a digest, and never
   * count a missing one as a match.
   */
  sha256?: string;
}

export interface CaptureInfo extends CaptureSummary {
  files: CaptureFile[];
  /**
   * What the body recorded at the shutter press. **Absent when the capture
   * folder holds no readable `META.JSON`**: the firmware attaches this key
   * only when the document parsed, so a folder written by a body that lost
   * power mid-write, or assembled by hand, answers MEDIA_INFO without it
   * (contract D20). Nothing inside may be defaulted when it is missing — `0`
   * here reads as a measured zero skew and a flat cell.
   */
  meta?: {
    flash: boolean;
    batteryV: number;
    p4Firmware: string;
    cameraFirmware: string[];
    gpioSkewUs: number;
    exposure: { cam: CamId; shutter: string; gain: number }[];
    /** Alignment calibration as it was at the shutter press. Optional and
     * additive (no protocol version bump): current firmware does not record
     * it — a consumer that finds it absent falls back to live calibration
     * and must never invent offsets. `version` identifies the calibration
     * state that produced these numbers. */
    calibration?: {
      version: string;
      cams: Partial<Record<CamId, { x: number; y: number; rot: number }>>;
    };
    /** The point the wigglegram is pinned on, as fractions (0..1) of the
     * aiming lens's frame width and height. Optional and additive (no
     * protocol version bump): firmware 0.4.73 writes it into META.JSON on
     * MEDIA_PIVOT and reads it back here. Absent means pin the face when one
     * is found, else the centre — a consumer must never invent a point. */
    pivot?: Pivot;
  };
}

/** A pivot: fractions (0..1) of the aiming lens's frame width and height. */
export interface Pivot {
  x: number;
  y: number;
}

/**
 * MEDIA_PIVOT — pin or unpin one wigglegram (firmware 0.4.73).
 *
 * `null` removes the pin. The body rewrites the capture's META.JSON with the
 * `pivot` block and answers with what it stored. NACKs: `BAD_REQUEST` (no
 * id, a fraction outside 0..1), `NOT_FOUND` (no capture or no META.JSON to
 * write into), `STORAGE_ERROR` (the rewrite failed). Needs the card, like
 * every other MEDIA_* command.
 */
export interface MediaPivotRequest {
  id: string;
  pivot: Pivot | null;
}

export interface MediaPivotResponse {
  id: string;
  pivot: Pivot | null;
}

export interface MediaListRequest {
  cursor?: number;
  limit?: number;
}

export interface MediaListResponse {
  total: number;
  items: CaptureSummary[];
  nextCursor: number | null;
  hasMore: boolean;
}

export interface CaptureEvent {
  id: string;
  kind: CaptureKind;
  /** Additive; absent on firmware that predates the capture pipeline. */
  captureUuid?: string;
  /** `complete` when every online camera stored a frame, `partial` when some
   * did not. A host that ignores this discovers a missing frame on download
   * instead of at the shutter. */
  status?: 'complete' | 'partial';
  frameCount?: number;
  /** What fired it: `shutter`, `shutter-hold`, `button`, or `host`. */
  triggeredBy?: string;
}

/**
 * MEDIA_READ / MEDIA_THUMB — bytes out of one file in a capture.
 *
 * The reply is the raw file bytes with KDP_FLAG_BINARY set, not JSON: a
 * 300 KB JPEG through base64 would cost a third again in transfer for
 * nothing. The caller knows the offset and length it asked for, so a reply
 * shorter than `length` means end of file. Errors are JSON with the ERROR
 * flag, so the two are never ambiguous.
 */
export interface MediaReadRequest {
  id: string;
  /** `C1.JPG`..`C4.JPG`, `THUMB.JPG` or `META.JSON`. Defaults to `C1.JPG`.
   * An allow-list on the device; anything else is BAD_REQUEST. */
  file?: string;
  offset?: number;
  /** Clamped by the device to what one frame can carry (8192 bytes). */
  length?: number;
}

/**
 * MEDIA_THUMB reads THUMB.JPG, which the device writes at capture time.
 *
 * Paged the same way as MEDIA_READ, for the same reason: a thumbnail is small
 * but not bounded, and a noisy frame can encode past MAX_PAYLOAD. Omitting
 * `offset` and `length` asks for the first 8192 bytes, which is the whole
 * file for any ordinary thumbnail — so the common case is still one round
 * trip and a reply shorter than the cap still means end of file.
 *
 * A capture from firmware that predates thumbnails answers NOT_FOUND, and the
 * client falls back to MEDIA_READ of a frame.
 */
export interface MediaThumbRequest {
  id: string;
  offset?: number;
  length?: number;
}

/**
 * CAMERA_CAPTURE — the product's own shutter, over the wire.
 *
 * The body of the reply is a `kino.capture` v1 document, the same one written
 * to the card as META.JSON, plus the figures that only matter to whoever
 * asked for the capture.
 *
 * `dispatchSpreadUs` (inside `timing`) is how far apart the four capture
 * commands went out. It is NOT any of the three skews, all of which stay null
 * with a reason: the nodes expose on command arrival rather than on a trigger
 * edge, and a free-running rolling shutter's exposure has no fixed
 * relationship to either.
 */
export interface CameraCaptureResult {
  /** The whole reply for a client that only needs to know it worked. */
  ok: true;
  schema: 'kino.capture';
  version: 1;
  id: string;
  captureUuid: string;
  deviceId: string;
  mode: string;
  capturedAt: string;
  /** As in `HelloResponse.clockSource`; `network` only in a radio build. */
  clockSource: 'host' | 'network' | 'persisted' | 'unset';
  frameCount: number;
  resolution: string;
  status: 'complete' | 'partial';
  timing: {
    gpioTriggerSkewUs: null;
    vsyncPhaseSkewUs: null;
    effectiveExposureSkewUs: null;
    unavailableReason: string;
    dispatchSpreadUs: number;
  };
  frames: {
    cam: CamId;
    file: string | null;
    bytes?: number;
    crc32?: string;
    error?: string;
    /**
     * What the sensor was actually told before this frame, echoed by the node
     * and written to `META.JSON` (firmware 0.4.9, contract D19). These are the
     * clamped values the node applied, not the values the P4 asked for — the
     * node clamps to the driver's ranges and reports back what it set.
     *
     * Absent on firmware older than 0.4.9, and absent when nothing has ever
     * been applied to that camera since its node booted. A frame whose
     * `NL_CMD_SENSOR` was NACKed or timed out still carries the object when
     * an earlier apply succeeded — the sensor really does still hold those
     * values, and recording them beats recording nothing. A refusal never
     * blocks the capture.
     *
     * Every member is optional: a node reports only the knobs it has applied,
     * and a driver without a given setter never applies that one.
     */
    sensor?: {
      /** `set_ae_level`, -2..2. The slot's `exposureBias` EV rounded. */
      aeLevel?: number;
      /** `set_gainceiling`, as an x-factor (2..128), not an enum ordinal. */
      gainCeiling?: number;
      denoise?: number;
      sharpness?: number;
      /**
       * Sensor scale 5..63, lower is better — not the 60..95 wire percentage
       * (D12).
       *
       * The one member of this object that records what the frame was ENCODED
       * at rather than what a sensor apply echoed: `NL_CMD_CAPTURE` writes the
       * quality register too, and so does every viewfinder frame, so this is
       * the value the register held at the exposure — the node's echo while
       * `NL_CMD_SENSOR` still owns it, otherwise the quality this capture's own
       * command sent, after the node's clamp (D19, firmware 0.4.10).
       */
      quality?: number;
    };
  }[];
  dir: string;
  bytes: number;
  totalMs: number;
  camerasOnline: number;
}
