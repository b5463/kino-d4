import { memo } from 'react';
import { rollApi, type CaptureView } from '../api/client';
import { assetOf } from '../captures';
import { clockMark } from '../clock';
import { tileSources } from '../feed/tileSources';
import { SafeImage } from './SafeImage';
import { CAMERA_SLOTS, NoPicture, StatusChip } from './StatusChip';

/** The camera numbers that answered, from `frameIndex` (1-based camera number), sorted. */
export function camerasPresent(capture: Pick<CaptureView, 'assets'>): number[] {
  return capture.assets
    .filter((asset) => asset.role === 'original-frame')
    .map((asset) => asset.frameIndex)
    .filter((index): index is number => index !== null)
    .sort((left, right) => left - right);
}

/**
 * One bar per CAMERA SLOT, 1 to 4, lit when a frame from that camera exists
 * and dark when it does not — cameras 1, 3, 4 show slot 2 unlit. Each lit bar
 * carries `data-pos`, the frame's index in the stored list, which is the index
 * a live player publishes on `data-frame`; the stylesheet lights the matching
 * bar so the mark is the playhead, not a badge kept in step by hand. Until
 * the feed knows which cameras answered it lights the first `frameCount`
 * slots. A single-frame capture collapses to one wide bar.
 */
export function FrameMark({ capture }: { capture: Pick<CaptureView, 'assets' | 'frameCount'> }) {
  if (capture.frameCount < 2) return <span className="k-frames k-frames--solo" aria-hidden="true"><b /></span>;
  const known = camerasPresent(capture);
  // `known.length > 0` was the wrong test and it made the mark lie.
  //
  // A feed row does not always list every `original-frame` a capture has —
  // plenty of rows on this roll carry `frameCount: 4` and exactly one of them
  // — so "some originals were listed" is not "these are the cameras that
  // answered". With the old test such a capture drew ONE lit bar and three
  // empty slots: a complete photograph accused of losing three cameras, and
  // the emptier the slot became legible the worse the accusation read.
  //
  // Only a list that accounts for every frame the capture claims can be read
  // as the roster. A genuinely partial capture still shows its gaps, because
  // its `frameCount` IS the number of cameras that answered (three cameras,
  // `frameCount: 3`, `original-frame` 1, 3 and 4 — slot 2 empty).
  const complete = known.length >= capture.frameCount;
  const cameras = complete ? known : Array.from({ length: Math.min(capture.frameCount, CAMERA_SLOTS) }, (_unused, index) => index + 1);
  return (
    <span className="k-frames" aria-hidden="true">
      {Array.from({ length: CAMERA_SLOTS }, (_unused, index) => {
        const camera = index + 1;
        const position = cameras.indexOf(camera);
        return position === -1 ? (
          <b key={camera} data-cam={camera} data-missing="" />
        ) : (
          <b key={camera} data-cam={camera} data-pos={position} />
        );
      })}
    </span>
  );
}

/**
 * Exported for the tile-level tests; the page is the only caller.
 *
 * Memoised: the virtualiser re-renders the page on every scroll step, and each
 * visible tile then re-ran `tileSources` for a picture that had not changed.
 * Every prop is a primitive, a capture object the feed keeps by reference, or
 * a stable callback, so the default shallow compare is enough.
 */
export const CaptureTile = memo(function CaptureTile({
  slug,
  capture,
  index,
  isNew,
  picked,
  hearts,
  onPick,
  showClock = false,
  eager = false,
}: {
  slug: string;
  capture: CaptureView;
  /**
   * The capture's place in the roll, zero-padded — or null when this surface
   * cannot know it. The Picks tab is the null case: a pick can be a capture
   * that is not in any loaded feed page, so the lookup missed and the tile
   * printed `000`, which is a number and a wrong one. Nothing is better than
   * a wrong frame number, and the clock beside it still identifies the shot.
   */
  index: string | null;
  isNew: boolean;
  picked: boolean;
  /** Hearts from the whole roll, printed beside the heart on PICKS. Absent on the roll itself. */
  hearts?: number;
  /** Null when the roll has hearts turned off; the control is not rendered. */
  onPick: ((captureId: string) => void) | null;
  /**
   * Print this tile's own minute in the overlay. Set when the row mark above
   * is only an hour — on two or more columns a row holds a whole hour, so
   * without this the minute a photograph was taken is nowhere on the feed.
   */
  showClock?: boolean;
  /**
   * The first photograph on the roll. Every tile was `loading="lazy"`,
   * including the one above the fold, so the picture a guest opens the roll to
   * see waited for a layout pass before the browser would even ask for it.
   */
  eager?: boolean;
}) {
  const poster = assetOf(capture, ['thumb', 'kino-still', 'wiggle-preview']);
  const failed = capture.status === 'failed';
  // A failed capture shows its still if the worker made one, never a bake.
  const animated = failed ? undefined : assetOf(capture, ['wiggle-webp', 'wiggle-preview']);
  // The grid never mounts the live player. A baked animation is one request
  // of a few tens of kB; the live player is four full-resolution originals
  // per tile, times every tile on screen, on party Wi-Fi. Until the worker
  // has baked one the tile is the thumb, still, wearing "Processing…". The
  // live player belongs to the capture page, where the guest asked for that
  // one photograph.
  const source = animated ?? poster;
  // A baked animation is one file at one size; a still gets the srcset.
  const stillSources = animated === undefined ? tileSources(capture, (id) => rollApi.assetUrl(id)) : undefined;
  const media =
    source === undefined ? (
      <NoPicture status={failed ? 'failed' : 'processing'} />
    ) : (
      <SafeImage
        // `stillSources.src`, not the poster: when no candidate can be
        // described the rule above has already chosen the one file this tile
        // should fetch, and re-deriving it here would throw that away.
        src={stillSources?.src ?? rollApi.assetUrl(source.assetId)}
        srcSet={stillSources?.srcSet}
        sizes={stillSources?.sizes}
        alt=""
        // The tile is 4:3 by stylesheet, so this is not what shapes the box —
        // it is the intrinsic size of the FILE, which is what stops the
        // browser reflowing the row when the bytes turn out to disagree with
        // the estimate. Absent on the device-uploaded rows, which record none.
        width={source.width ?? undefined}
        height={source.height ?? undefined}
        loading={eager ? 'eager' : 'lazy'}
        fetchPriority={eager ? 'high' : undefined}
        className="photo-img"
      />
    );
  // failed and partial come from the wire; a wiggle with no bake yet is
  // processing whatever the status column says, because that is what the
  // guest is looking at.
  const chipStatus =
    failed || capture.status === 'partial'
      ? capture.status
      : capture.mode === 'wiggle' && animated === undefined
        ? 'processing'
        : capture.status;
  const present = camerasPresent(capture).length || capture.frameCount;

  return (
    <div className="k-shot" data-new={isNew || undefined}>
      <a
        className="k-open"
        href={`/r/${encodeURIComponent(slug)}/c/${encodeURIComponent(capture.captureId)}`}
        aria-label={
          index === null
            ? `Open photo from ${clockMark(capture.capturedAt)}`
            : `Open photo ${index} from ${clockMark(capture.capturedAt)}`
        }
      >
        {media}
      </a>
      {isNew ? <span className="k-new">New</span> : null}
      <div className="k-overlay">
        <span className="k-idx">
          <FrameMark capture={capture} />
          {index === null ? null : <span className="k-no">{index}</span>}
          {showClock || index === null ? <span className="k-at">{clockMark(capture.capturedAt)}</span> : null}
          {/* Motion off: the range is spelled out, since the bars cannot move.
              A baked animation moves without the player, so it is not still.
              With the minute printed there is no room for both, and the bars
              beside it already say how many frames there are. */}
          {capture.frameCount >= 2 && animated === undefined && !showClock ? (
            <span className="k-still">1-{capture.frameCount}</span>
          ) : null}
          {/* The state of the photograph, on the line that already carries
              what this photograph IS — never a plate dropped on the picture.
              A tile with no picture at all says it in the empty window
              instead, so the word is not printed twice. */}
          {source === undefined ? null : <StatusChip status={chipStatus} present={present} />}
        </span>
        {/* No heart when the roll has hearts off. It used to be rendered
            unconditionally and to write only to this phone, while the capture
            page's heart posted a reaction and WAS gated on
            `roll.reactionsEnabled` \u2014 two hearts meaning two things through one
            storage key, so hearting a tile and opening it showed an empty
            heart with a count of zero. One behaviour, one gate. */}
        {onPick === null ? null : (
          <button
            type="button"
            className="k-pick"
            aria-pressed={picked}
            aria-label={
              index === null
                ? picked
                  ? 'Remove heart'
                  : 'Add heart'
                : picked
                  ? `Remove pick ${index}`
                  : `Pick ${index}`
            }
            onClick={() => onPick(capture.captureId)}
          >
            {picked ? '\u2665' : '\u2661'}
            {hearts === undefined ? null : <span className="k-pick-n">{hearts}</span>}
          </button>
        )}
      </div>
    </div>
  );
});
