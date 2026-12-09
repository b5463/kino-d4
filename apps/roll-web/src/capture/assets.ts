import type { CaptureAssetDetail, CaptureDetail as CaptureDetailView } from '../api/client';
import { clockMark } from '../clock';

/**
 * Sorted by `frameIndex`, which is the 1-based CAMERA NUMBER, never a position.
 * A sparse capture (cameras 1, 3, 4) lists three assets with frameIndex 1, 3, 4;
 * the frame's place in this list is its playhead slot, its frameIndex its name.
 */
export function assetsByRole(capture: Pick<CaptureDetailView, 'assets'>, role: string): CaptureAssetDetail[] {
  return capture.assets
    .filter((asset) => asset.role === role)
    .sort((left, right) => (left.frameIndex ?? 0) - (right.frameIndex ?? 0));
}

/** `CAM 3` — the camera that shot this frame, from frameIndex, never the array slot. */
export function cameraLabel(asset: { frameIndex: number | null }, fallbackSlot: number): string {
  return `CAM ${String(asset.frameIndex ?? fallbackSlot + 1)}`;
}

/** `1-4` when every camera answered, `1, 3, 4` when one did not. */
export function framesLabel(originals: readonly { frameIndex: number | null }[], frameCount: number): string {
  const cameras = originals
    .map((asset) => asset.frameIndex)
    .filter((index): index is number => index !== null);
  if (cameras.length === 0) return frameCount >= 2 ? `1-${String(frameCount)}` : '1';
  const contiguous = cameras.every((camera, position) => camera === position + 1);
  if (cameras.length === 1) return String(cameras[0]);
  return contiguous ? `1-${String(cameras.length)}` : cameras.join(', ');
}

/**
 * The still the hero shows when it is not playing frames: the processed look
 * first (`enhanced-still`, then the device's own `kino-still`, 1280 px), then
 * the middle ORIGINAL frame — the same camera the worker's still would show.
 * Never `thumb`: that is a 480–720 px feed tile, and on a phone the hero is
 * the full viewport width at 2–3× DPR, where a tile reads as a blurred
 * thumbnail scaled up. A thumb never appears on this page at all.
 */
export function heroStill(capture: CaptureDetailView): CaptureAssetDetail | undefined {
  const processed = ['enhanced-still', 'kino-still'].flatMap((role) => assetsByRole(capture, role))[0];
  if (processed !== undefined) return processed;
  const originals = assetsByRole(capture, 'original-frame');
  return originals[Math.floor(originals.length / 2)] ?? originals[0];
}

/**
 * The cheapest asset that depicts a given FRAME — that frame, not the capture.
 *
 * ## What this is for
 *
 * The 97 px strip and the 2x2 overview drew four `original-frame` assets: four
 * full 1600x1200 JPEGs, ~754 kB over four object fetches, for eight boxes none
 * of which is wider than 195 CSS px. With fifty guests on venue Wi-Fi that was
 * the dominant traffic on this page.
 *
 * The obvious substitution — draw the capture's `thumb` in every cell — was
 * tried and reverted, correctly. A capture-level derivative is ONE camera's
 * picture (`stillSource` in `worker/src/jobs/capture.ts`), so it painted the
 * same view in all four cells: on this roll CAM 1 to CAM 4 are visibly
 * different, and a strip whose whole job is "pick a camera by what it saw"
 * became four copies of camera 3 with different captions. Not a cheaper strip,
 * a wrong one.
 *
 * The worker now writes a `thumb` per camera as well as the capture-level one
 * (`worker/src/jobs/thumbnail.ts`), each carrying its own `frameIndex`, so
 * there is finally something per-camera and small to draw. The order below is
 * the order of increasing bytes for the SAME picture, and nothing in it is
 * allowed to be a different camera:
 *
 *  1. that frame's own `thumb` — 720 px WebP, tens of kB;
 *  2. that frame's own `kino-still`/`enhanced-still`, if a per-frame one ever
 *     exists — no worker writes one today, and the lookup costs nothing;
 *  3. the original.
 *
 * A capture-level row is matched only for a SINGLE-frame capture, where "the
 * capture's picture" and "this frame" are the same photograph. That is what
 * `frameIndex === null` may not mean on a quad, and the check is the whole
 * difference between this and the reverted version.
 *
 * The hero is deliberately not a caller: it shows the full original (or the
 * processed still), because that is the picture a guest is actually looking at.
 */
const FRAME_SOURCE_ROLES = ['thumb', 'enhanced-still', 'kino-still'] as const;

export function frameSource(
  capture: Pick<CaptureDetailView, 'assets' | 'frameCount'>,
  frame: CaptureAssetDetail,
): CaptureAssetDetail {
  const solo = capture.frameCount < 2;
  for (const role of FRAME_SOURCE_ROLES) {
    const asset = capture.assets.find(
      (candidate) =>
        candidate.role === role &&
        // This camera's own derivative, or — on a one-frame capture only — the
        // capture's, which depicts that same single frame.
        (candidate.frameIndex === frame.frameIndex || (solo && candidate.frameIndex === null)),
    );
    if (asset !== undefined) return asset;
  }
  return frame;
}

/** `1600 / 1200` from the asset row, or null when the worker did not record a size. */
export function aspectOf(asset: { width: number | null; height: number | null }): string | null {
  if (asset.width === null || asset.height === null || asset.width <= 0 || asset.height <= 0) return null;
  return `${String(asset.width)} / ${String(asset.height)}`;
}

/**
 * Width over height of the whole quad: `columns` frames across, the rows it
 * takes below, each frame at the first frame's ratio. Landscape and desktop
 * cap the quad's width from this so the block fits the viewport height
 * without scrolling; portrait ignores it and takes the full width.
 */
export function quadRatio(
  frames: readonly { width: number | null; height: number | null }[],
  columns: number,
): number {
  const first = frames.find((frame) => aspectOf(frame) !== null);
  const frame = first === undefined ? 4 / 3 : (first.width ?? 4) / (first.height ?? 3);
  const rows = Math.max(1, Math.ceil(Math.max(frames.length, 1) / columns));
  return (columns * frame) / rows;
}

/**
 * Which frame a quad opens on. A phone in portrait is ~390 CSS px wide: a
 * 2x2 of 4:3 frames puts each picture at 195x146, which is a contact sheet,
 * not a photograph - the operator's words were "you cannot even make out the
 * pictures". So on a narrow screen the page opens on ONE frame, the full
 * width, with the CAM strip under it to switch; a tap on the big frame goes
 * back to the 2x2. A desktop has the room and opens on the overview. Null
 * means the overview. Pure so it can be tested without a window; the caller
 * passes what `matchMedia` said.
 */
export function initialQuadFrame(
  capture: Pick<CaptureDetailView, 'mode' | 'assets'>,
  narrow: boolean,
): number | null {
  if (!narrow || capture.mode !== 'quad') return null;
  return assetsByRole(capture, 'original-frame').length > 0 ? 0 : null;
}

/** The width under which a quad opens on one frame. */
export const NARROW = '(max-width: 600px)';

function two(n: number): string {
  return String(n).padStart(2, '0');
}

/** `2026.08.22 21:40` — the way the camera writes a time. */
export function stampOf(value: string): string {
  const d = new Date(value);
  if (Number.isNaN(d.getTime())) return '';
  return `${String(d.getFullYear())}.${two(d.getMonth() + 1)}.${two(d.getDate())} ${clockMark(value)}`;
}

const EXT: Record<string, string> = {
  'image/jpeg': 'jpg',
  'image/webp': 'webp',
  'image/png': 'png',
  'video/mp4': 'mp4',
  'image/gif': 'gif',
};

/** `KINO_0003_wiggle.mp4` — what the file is called once it is off the phone. */
export function fileName(
  capture: { captureId: string; capturedAt: string },
  role: string,
  mime: string,
): string {
  const stamp = stampOf(capture.capturedAt).replace(/[.: ]/g, '');
  const kind = role.replace(/^kino-|^social-/, '');
  return `KINO_${stamp}_${kind}.${EXT[mime] ?? 'bin'}`;
}
