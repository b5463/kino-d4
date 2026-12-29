import type { CaptureView } from '../api/client';
import { assetOf } from '../captures';

/**
 * How wide a tile is, as the browser needs it for `sizes`: the column count
 * `useColumnCount` derives from the same breakpoints, with a ceiling. From
 * 2000 px up the columns multiply (5, 6, 8) so a tile stays near 400 to 500 px
 * on a 2560 or 3840 px monitor.
 *
 * The ceiling is the correction. This was pure `vw` with no cap, and the
 * comment above it claimed the stream was capped at 900 px from 720 px up —
 * `roll.css` caps the page CHROME at 900 px (`.k-bar`, `.k-exif`, `.k-acts`,
 * `.k-info`, `.k-note`, `.frame-strip`) and deliberately leaves the stream
 * full-bleed, so on a 2560 px display four columns really are 640 px each and
 * the tiles keep growing with the window. 640 px is the honest cap: nothing
 * this app serves a tile from is wider (`kino-still` is 1280 px, a `thumb` 720,
 * and the device-uploaded thumbs 288), so promising more than that only makes
 * the browser fetch the largest candidate it can find on every screen.
 */
export const TILE_SIZES =
  '(min-width: 3200px) 13vw, (min-width: 2400px) 17vw, (min-width: 2000px) 20vw, (min-width: 1600px) min(25vw, 640px), (min-width: 1100px) min(33vw, 640px), (min-width: 720px) 50vw, 100vw';

/**
 * Below this device pixel ratio a `thumb` is enough for a tile; at or above
 * it, it is not. One tile is the full phone width, so a 360–430 px CSS tile
 * at 2× already wants 720–860 device pixels and at 3× wants 1080–1290. A
 * `thumb` is 720 px at best and 288 px on the device-uploaded rows this roll
 * is full of, which is where the visible 4× upscale came from.
 */
const TILE_STILL_DPR = 2;

/**
 * The still a tile paints, and the rule that decides it.
 *
 * ## The rule
 *
 * A `srcset` candidate has to be describable — the browser picks by width, so
 * an asset with no recorded width cannot be one. The worker records widths;
 * a DEVICE-uploaded `thumb` does not (`width: null` on every such row), and
 * that is most of them. The old code therefore emitted no `srcset` at all and
 * left a 288 px thumb painted across 1170 device pixels.
 *
 * So, in order:
 *
 *  1. Build the `srcset` from the candidates whose widths ARE known. Two or
 *     more of them and the browser decides, which is always the better answer
 *     — a desktop column at 1× takes the small one, a 3× phone the large one.
 *  2. Fewer than two describable candidates and there is nothing to choose
 *     between, so this picks the single `src` itself, by device pixel ratio:
 *     under 2× the poster thumb is enough for one-tile-per-row; at 2× or more
 *     it is not, and the 1280 px `kino-still` becomes the `src` instead.
 *  3. No still with a known width either — take the poster and accept it.
 *
 * The hero on the capture page is unaffected: it never uses a thumb at all
 * (`heroStill`), and this is the feed's rule only.
 *
 * `dpr` is a parameter rather than a `window` read so the rule is testable.
 */
export function tileSources(
  capture: Pick<CaptureView, 'assets'>,
  assetUrl: (assetId: string) => string,
  dpr: number = typeof window === 'undefined' ? 1 : window.devicePixelRatio,
): { src: string; srcSet?: string; sizes?: string } | undefined {
  const poster = assetOf(capture, ['thumb', 'kino-still', 'wiggle-preview']);
  if (poster === undefined) return undefined;
  const candidates = ['thumb', 'kino-still', 'enhanced-still']
    .flatMap((role) =>
      // Capture-level rows only. A per-camera `thumb` is 720 px too, so it
      // would collide with the capture's own in the width map below and the
      // browser would pick one camera's frame for the whole tile.
      capture.assets.filter((asset) => asset.role === role && asset.frameIndex === null),
    )
    .filter((asset) => asset.width !== null && asset.width > 0);
  const widths = new Map<number, string>();
  for (const asset of candidates) widths.set(asset.width ?? 0, asset.assetId);

  if (widths.size >= 2) {
    const srcSet = [...widths.entries()]
      .sort(([left], [right]) => left - right)
      .map(([width, assetId]) => `${assetUrl(assetId)} ${String(width)}w`)
      .join(', ');
    return { src: assetUrl(poster.assetId), srcSet, sizes: TILE_SIZES };
  }

  // Step 2. Only reached when the poster's own width is unrecorded, because a
  // poster WITH a width is itself one of the describable candidates and a
  // second one would have taken the branch above.
  if (poster.width === null && dpr >= TILE_STILL_DPR) {
    const still = ['kino-still', 'enhanced-still']
      .flatMap((role) =>
        capture.assets.filter((asset) => asset.role === role && asset.frameIndex === null),
      )
      .find((asset) => asset.width !== null && asset.width > 0);
    if (still !== undefined) return { src: assetUrl(still.assetId) };
  }

  return { src: assetUrl(poster.assetId) };
}
