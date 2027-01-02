import { readFile } from 'node:fs/promises';
import { fileURLToPath } from 'node:url';
import sharp from 'sharp';
import {
  CAMERA_FINE_W,
  cameraLuma,
  faceWindow,
  findFaces,
  measureLikeCamera,
  parseFaceCascade,
  type CamOffset,
  type FaceCascade,
  type LumaPlane,
} from '@kino/media';
import { SHARP_INPUT } from '../images/decode';
import { log } from '../log';

/**
 * One photograph measured the way the camera measures it when it is opened on
 * the glass (`@kino/media` `measureLikeCamera`, a port of the firmware's
 * `calib_measure()`), so the Roll's WebP, MP4 and GIF stand still where the
 * camera's own playback does.
 *
 * This file is the part with pixels in it: the planes the camera would have
 * loaded, at the sizes it loads them, and the face it would have pinned.
 */

/** One frame as decoded, EXIF-oriented raw RGB. */
export interface MeasurableFrame {
  data: Buffer;
  width: number;
  height: number;
  /** The lens, 1-based, from the asset row; null when the row has none. */
  frameIndex: number | null;
}

/** The lens the camera aims with unless told otherwise (`shoot.viewfinder`). */
const AIMING_LENS = 2;
/** `CAL_FACE_W`: the tile faces are looked for in is 480 wide, and a 2048-wide
 * photograph is drawn 384 wide inside it (the scaler works in sixteenths). */
const FACE_W = 384;
/** `CAL_FACE_MIN_SCORE`. */
const FACE_MIN_SCORE = 5;
/** The widest and the tallest frame that is measured, as width over height.
 * A plane is 640 wide whatever the frame's shape, so a frame 8 px wide and a
 * million tall would ask for a plane of 80 million rows. No sensor on the
 * camera is outside 3:4 to 4:3; anything past 1:3 to 3:1 is not a photograph. */
const MAX_ASPECT = 3;

/** The cascade the firmware embeds and Studio fetches: the one file. */
const CASCADE_PATH = fileURLToPath(
  new URL('../../../../packages/media/assets/facefinder', import.meta.url),
);

let cascade: Promise<FaceCascade | null> | null = null;

/** Read once. Null when the file cannot be had: the window is then the middle
 * of the frame, which is what the camera does with no cascade. */
function faceCascade(): Promise<FaceCascade | null> {
  cascade ??= readFile(CASCADE_PATH)
    .then((bytes) => parseFaceCascade(new Uint8Array(bytes)))
    .catch((err: unknown) => {
      log.warn('face cascade not loaded; wiggles are measured on the middle of the frame', {
        error: err instanceof Error ? err.message : String(err),
      });
      return null;
    });
  return cascade;
}

/** True for a frame whose planes have a bounded size: see `MAX_ASPECT`. */
export function measurable(width: number, height: number): boolean {
  if (!Number.isInteger(width) || !Number.isInteger(height) || width < 64 || height < 64) return false;
  return width <= height * MAX_ASPECT && height <= width * MAX_ASPECT;
}

function even(value: number): number {
  return Math.max(2, Math.round(value / 2) * 2);
}

async function plane(frame: MeasurableFrame, width: number): Promise<LumaPlane> {
  const height = even((width * frame.height) / frame.width);
  const data = await sharp(frame.data, {
    ...SHARP_INPUT,
    raw: { width: frame.width, height: frame.height, channels: 3 },
  })
    .resize({ width, height, fit: 'fill' })
    .raw()
    .toBuffer();
  return cameraLuma(data, width, height);
}

/**
 * The correction for every frame, in `frames` order, at the sensor base, or
 * null when the photograph could not be measured whole.
 *
 * All or nothing, as on the camera: a wigglegram half measured and half
 * calibrated puts the subject in two places. `calibration` is the body's
 * stored one in the same order when the capture carries it: where the sweep
 * looks first, and each lens's turn.
 */
export async function measureWiggle(
  frames: readonly MeasurableFrame[],
  calibration: readonly CamOffset[] | null,
): Promise<CamOffset[] | null> {
  if (frames.length < 2) return null;
  const first = frames[0]!;
  if (frames.some((frame) => frame.width !== first.width || frame.height !== first.height)) {
    return null;
  }
  if (!measurable(first.width, first.height)) return null;

  const aiming = frames.findIndex((frame) => frame.frameIndex === AIMING_LENS);
  const ref = aiming >= 0 ? aiming : Math.floor((frames.length - 1) / 2);

  let window: { x0: number; y0: number; x1: number; y1: number } | null = null;
  const faces = await faceCascade();
  if (faces !== null) {
    const facePlane = await plane(frames[ref]!, FACE_W);
    const found = faceWindow(findFaces(facePlane, faces, { minScore: FACE_MIN_SCORE }), facePlane, 0.6, 0.4);
    if (found !== null) {
      window = {
        x0: found.x0 / facePlane.w,
        y0: found.y0 / facePlane.h,
        x1: found.x1 / facePlane.w,
        y1: found.y1 / facePlane.h,
      };
    }
  }

  const fine: LumaPlane[] = [];
  for (const frame of frames) fine.push(await plane(frame, CAMERA_FINE_W));

  const { offsets } = measureLikeCamera({
    fine,
    ref,
    prior: calibration,
    rot: calibration?.map((cam) => cam.rot) ?? null,
    window,
  });
  if (offsets.some((offset) => offset === null)) return null;
  return offsets as CamOffset[];
}
