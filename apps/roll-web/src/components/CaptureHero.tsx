import type { CSSProperties, ReactNode } from 'react';
import type { CaptureAssetDetail, CaptureDetail as CaptureDetailView, RollApi } from '../api/client';
import { aspectOf, cameraLabel, frameSource, quadRatio } from '../capture/assets';
import { playerPlayback } from './playback';
import { SafeImage } from './SafeImage';
import { NoPicture } from './StatusChip';
import { WigglePlayer } from './WigglePlayer';

function assetImage(asset: CaptureAssetDetail, api: RollApi, alt = '') {
  // The frame's own ratio, so the box is right before the bytes arrive and a
  // 4:3 frame is never letterboxed into a square or squeezed into 16:9.
  const aspect = aspectOf(asset);
  return (
    <SafeImage
      key={asset.assetId}
      src={api.assetUrl(asset.assetId)}
      alt={alt}
      className="photo-img"
      width={asset.width ?? undefined}
      height={asset.height ?? undefined}
      style={aspect === null ? undefined : { aspectRatio: aspect }}
      retry
    />
  );
}

/**
 * A contact-sheet-sized picture: the small derivative's bytes drawn at the
 * frame's own shape.
 *
 * `aspectRatio` comes from whichever of the two rows recorded a size, so the
 * box is the right shape before any bytes arrive and nothing reflows when
 * they do. `width`/`height` are the intrinsic size of the FILE being fetched
 * — they have to describe the bytes, not the frame, or the browser's own
 * ratio would disagree with the CSS one.
 */
function sheetImage(
  source: CaptureAssetDetail,
  frame: { width: number | null; height: number | null },
  api: RollApi,
  alt: string,
  aspectFallback: string,
) {
  const aspect = aspectOf(frame) ?? aspectOf(source) ?? aspectFallback;
  return (
    <SafeImage
      src={api.assetUrl(source.assetId)}
      alt={alt}
      className="photo-img"
      // The intrinsic size of the FILE, plus the ratio of the frame, so the
      // box is right before the bytes land and nothing reflows when they do.
      width={source.width ?? undefined}
      height={source.height ?? undefined}
      // Behind the hero. These are contact-sheet copies of pictures the guest
      // has not asked to look at yet; the one they ARE looking at must not
      // queue behind them on a party uplink.
      loading="lazy"
      decoding="async"
      fetchPriority="low"
      style={{ aspectRatio: aspect }}
    />
  );
}

/**
 * What the hero shows for this capture, and whether that is a picture at all.
 *
 * A function and not a component: the caller needs `heroBlank` for the facts
 * row beside it, and the elements must keep their place in the caller's tree.
 */
export function heroMedia({
  capture,
  api,
  originals,
  originalUrls,
  still,
  frame,
  pinnedFrame,
  failed,
  setFrame,
}: {
  capture: CaptureDetailView;
  api: RollApi;
  /** The `original-frame` assets, by camera number. */
  originals: CaptureAssetDetail[];
  /** Their URLs, memoised by the caller so the player keeps its frames. */
  originalUrls: string[];
  still: CaptureAssetDetail | undefined;
  /** The pinned frame's slot, or null for the default view. */
  frame: number | null;
  pinnedFrame: CaptureAssetDetail | undefined;
  failed: boolean;
  setFrame: (frame: number | null) => void;
}): { media: ReactNode; heroBlank: boolean } {
  let media;
  // True when the hero has no picture at all and `NoPicture` is standing in
  // for one. It already prints the state in full, so the facts row below must
  // not print it a second time.
  let heroBlank = false;
  if (pinnedFrame !== undefined) {
    const picture = assetImage(pinnedFrame, api, `${cameraLabel(pinnedFrame, frame ?? 0)} frame`);
    // On a quad the big frame is itself the way back to the 2x2: one tap,
    // no extra control. A wiggle's pinned frame stays a plain picture - its
    // way back is the strip, where the pressed thumb un-pins.
    media =
      capture.mode === 'quad' ? (
        <button type="button" className="photo-open" aria-label="Show all frames" onClick={() => setFrame(null)}>
          {picture}
        </button>
      ) : (
        picture
      );
  } else if (failed) {
    // A failed capture gets no player: whatever frames exist may be half
    // written. The still, if the worker made one, is the honest picture.
    heroBlank = still === undefined;
    media = heroBlank ? <NoPicture status="failed" /> : assetImage(still!, api, 'Failed photo');
  } else if (capture.mode === 'wiggle') {
    // Playback is not a download: a host turning saves off must not freeze
    // the photograph or hide the frames it was built from.
    //
    // The baked loop first. The worker measures each photograph the way the
    // camera does and cuts the frames to the part all four lenses saw; the
    // frames as uploaded swim, and the feed tile beside this page already
    // shows the baked one. The frame player is for a capture not baked yet.
    const baked = capture.assets.find((asset) => asset.role === 'wiggle-webp');
    heroBlank = baked === undefined && originalUrls.length < 2 && still === undefined;
    media = heroBlank ? (
      <NoPicture status="processing" />
    ) : baked !== undefined ? (
      assetImage(baked, api, 'Wiggle photo')
    ) : originalUrls.length >= 2 ? (
      <WigglePlayer
        frames={originalUrls}
        {...playerPlayback(capture.playback)}
        poster={still === undefined ? undefined : api.assetUrl(still.assetId)}
      />
    ) : (
      assetImage(still!, api, 'Wiggle photo')
    );
  } else if (capture.mode === 'quad') {
    const columns = Math.ceil(Math.sqrt(capture.frameCount));
    // One hero child, not three. The grid, the look and the chip used to be
    // separate flex items of a ROW flexbox, so on a phone the four frames
    // shared the width with the label and rendered as a stack of thumbnails
    // in the top-left corner with the look floating beside them.
    media = (
      <div
        className="photo-quad-wrap"
        style={{ '--quad-ratio': quadRatio(originals, columns).toFixed(4) } as CSSProperties}
      >
        <div
          aria-label="Quad frames"
          data-columns={columns}
          className="photo-quad"
          style={{ gridTemplateColumns: `repeat(${String(columns)}, minmax(0, 1fr))` }}
        >
          {/* Every frame in the overview is a tap target: it pins that frame
              to the full hero width, where a picture can be looked at. */}
          {originals.map((asset, index) => (
            <figure key={asset.assetId} className="photo-figure">
              <button
                type="button"
                className="photo-open"
                aria-label={`Show ${cameraLabel(asset, index)} large`}
                onClick={() => setFrame(index)}
              >
{sheetImage(frameSource(capture, asset), asset, api, `${cameraLabel(asset, index)} frame`, '4 / 3')}
              </button>
              <figcaption>{cameraLabel(asset, index)}</figcaption>
            </figure>
          ))}
        </div>
        {/* One look, once, as a caption row under the grid. `look` is a single
            value for the whole capture on the guest wire — there are no
            per-camera recipeIds there — so printing it under all four frames
            claimed four recipes that do not exist. */}
        <p className="photo-look">{capture.look ?? 'KINO standard'}</p>
      </div>
    );
  } else {
    heroBlank = still === undefined;
    media = heroBlank ? <NoPicture status="processing" /> : assetImage(still!, api, 'KINO photo');
  }

  return { media, heroBlank };
}
