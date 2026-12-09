/** View: one photo, given its data. The route that loads it and handles the PIN gate and 404s is `CaptureDetailPage`. */
import { useEffect, useMemo, useRef, useState, type CSSProperties } from 'react';
import {
  rollApi,
  type AssetRole,
  type CaptureDetail as CaptureDetailView,
  type RollApi,
  type RollView,
} from '../api/client';
import {
  aspectOf,
  assetsByRole,
  cameraLabel,
  frameSource,
  framesLabel,
  heroStill,
  initialQuadFrame,
  NARROW,
  stampOf,
} from '../capture/assets';
import { clockMark } from '../clock';
import { heroMedia } from '../components/CaptureHero';
import { SafeImage } from '../components/SafeImage';
import { SaveSheet } from '../components/SaveSheet';
import { StatusChip } from '../components/StatusChip';
import { toggleReaction } from '../state/picks';

// The pure helpers this page was split from, still importable from here.
export {
  aspectOf,
  cameraLabel,
  fileName,
  frameSource,
  framesLabel,
  heroStill,
  initialQuadFrame,
  quadRatio,
  stampOf,
} from '../capture/assets';

export interface CaptureDetailProps {
  slug: string;
  capture: CaptureDetailView;
  roll: RollView;
  api?: RollApi;
  shareUrl?: string;
}

/** Mode-aware capture presentation, separated from loading so it is acceptance-testable. */
export function CaptureDetail({
  slug,
  capture: initialCapture,
  roll,
  api = rollApi,
  shareUrl,
}: CaptureDetailProps) {
  const [capture, setCapture] = useState(initialCapture);
  // One status line for everything this page reports back — a copied link, a
  // failed share, a render the platform refused.
  // `detail` is the server's own words, printed small under the line.
  const [note, setNote] = useState({ line: '', detail: '' });
  const status = note.line;
  const setStatus = (line: string, detail = ''): void => setNote({ line, detail });
  const [reacting, setReacting] = useState(false);
  const [saving, setSaving] = useState(false);
  // null = the default view (wigglegram, or the quad overview); a number pins
  // one D4 frame. A quad on a phone starts pinned - see `initialQuadFrame`.
  const [frame, setFrame] = useState<number | null>(() =>
    initialQuadFrame(
      initialCapture,
      typeof window !== 'undefined' && typeof window.matchMedia === 'function' && window.matchMedia(NARROW).matches,
    ),
  );
  const heroRef = useRef<HTMLDivElement>(null);

  useEffect(() => setCapture(initialCapture), [initialCapture]);

  const originals = useMemo(() => assetsByRole(capture, 'original-frame'), [capture.assets]);
  const still = heroStill(capture);
  // Memoized on the assets, not rebuilt every render: a fresh array is a new
  // `frames` prop, and the player reads that as a new set of frames — it
  // restarted the preload and dropped back to the poster on every re-render.
  const originalUrls = useMemo(
    () => originals.map((asset) => api.assetUrl(asset.assetId)),
    [api, originals],
  );
  const currentShareUrl =
    shareUrl ??
    (typeof window === 'undefined'
      ? `/r/${encodeURIComponent(slug)}/c/${encodeURIComponent(capture.captureId)}`
      : window.location.href);

  const share = async (): Promise<void> => {
    try {
      if (typeof navigator.share === 'function') {
        await navigator.share({ title: roll.title, url: currentShareUrl });
        setStatus('Shared');
      } else {
        await navigator.clipboard.writeText(currentShareUrl);
        setStatus('Link copied');
      }
    } catch (caught) {
      if (caught instanceof DOMException && caught.name === 'AbortError') return;
      setStatus('Could not share');
    }
  };

  /**
   * The heart.
   *
   * `void react()` with only a `finally` meant every failure was an unhandled
   * promise rejection and the guest saw nothing move: the host turning hearts
   * off between this page rendering and the tap answers 409
   * `REACTIONS_DISABLED`, and that is a sentence, not a crash. `toggleReaction`
   * is the shared behaviour — the feed tile's heart is the same call — and it
   * hands back either the server's new count or a line for the status row.
   */
  const react = async (): Promise<void> => {
    if (reacting) return;
    setReacting(true);
    setStatus('');
    try {
      const result = await toggleReaction(slug, capture.captureId, api);
      if ('failed' in result) {
        setStatus(result.failed);
        return;
      }
      setCapture((current) => ({
        ...current,
        reacted: result.reacted,
        reactionCount: result.count,
      }));
    } finally {
      setReacting(false);
    }
  };

  // Lazy derivatives (wiggle MP4, social crops): request once, then wait for
  // the capture to refresh with the finished asset over SSE. The row in the
  // Save sheet turns to "Ready. Tap to save" when the asset is on the capture.
  const [requestedRoles, setRequestedRoles] = useState<ReadonlySet<AssetRole>>(new Set());
  const requestRender = async (role: AssetRole): Promise<void> => {
    setRequestedRoles((previous) => new Set(previous).add(role));
    setStatus('');
    try {
      const outcome = await api.requestRender(slug, capture.captureId, role);
      // Already rendered (somebody else asked first): no SSE event is coming
      // for a finished file, so read the capture now.
      if (outcome === 'ready') setCapture(await api.getCapture(slug, capture.captureId));
    } catch (caught) {
      setRequestedRoles((previous) => {
        const next = new Set(previous);
        next.delete(role);
        return next;
      });
      // The row used to revert to its idle label with nothing said, so a
      // guest saw "Preparing…" flicker back to a hint and had no idea the
      // request had failed. Say so, in the one status line this page has.
      setStatus('Could not make that file. Try again.', caught instanceof Error ? caught.message : '');
    }
  };

  const pinnedFrame = frame === null ? undefined : originals[frame];
  const failed = capture.status === 'failed';
  // Width over height of what the hero shows, for the landscape height cap.
  const heroAsset = pinnedFrame ?? originals[0] ?? still;
  const heroRatio =
    heroAsset === undefined || aspectOf(heroAsset) === null
      ? null
      : ((heroAsset.width ?? 4) / (heroAsset.height ?? 3)).toFixed(4);

  const { media, heroBlank } = heroMedia({
    capture,
    api,
    originals,
    originalUrls,
    still,
    frame,
    pinnedFrame,
    failed,
    setFrame,
  });

  // The strip under the hero: a wiggle's frames, and a quad's four looks -
  // on a quad it is how a phone moves between the four full-width pictures.
  // Two frames at least: with one there is nothing to move between, and a
  // strip of one thumb is one enormous square under the same picture.
  //
  // A quad showing its OVERVIEW is already four frames on screen, each of them
  // a tap target for the same thing the strip does. Repeating them underneath
  // as a second, smaller row of the same four pictures — which is what a
  // desktop got, since a wide screen opens on the overview — is a contact
  // sheet of the contact sheet. So on a quad the strip appears only once one
  // frame is filling the hero and the others are off screen, which is the
  // state it was built for. A wiggle always has it: its hero is one moving
  // picture and the strip is the only way to see the frames apart.
  const showFrameStrip =
    !failed &&
    originals.length > 1 &&
    (capture.mode === 'wiggle' || (capture.mode === 'quad' && frame !== null));

  return (
    <article className="photo-page">
      <h1 className="k-sr">{`${roll.title} — photo from ${clockMark(capture.capturedAt)}`}</h1>

      <div
        ref={heroRef}
        className="k-hero"
        style={heroRatio === null ? undefined : ({ '--hero-ratio': heroRatio } as CSSProperties)}
      >
        {media}
      </div>

      {showFrameStrip ? (
        <>
          <h2 className="k-sr">The frames</h2>
          <div aria-label="Original frame strip" className="frame-strip">
            {/* `data-slot` is the frame's place in the stored list — the same
                index the player publishes on `data-frame` — so the playhead
                follows position while the printed name follows the camera. */}
            {originals.map((asset, index) => (
              <button
                key={asset.assetId}
                type="button"
                className="frame-thumb"
                data-slot={index}
                aria-pressed={frame === index}
                aria-label={`${cameraLabel(asset, index)} frame`}
                onClick={() => setFrame(frame === index ? null : index)}
              >
{/* A 97 px cell of a picture the guest has not opened. Square by
                    CSS; `aspect-ratio` here too so the row has its height
                    before any bytes arrive. Low priority and lazy: the hero
                    is the picture being looked at and goes first. */}
                <SafeImage
                  src={api.assetUrl(frameSource(capture, asset).assetId)}
                  alt=""
                  loading="lazy"
                  decoding="async"
                  fetchPriority="low"
                  style={{ aspectRatio: '1 / 1' }}
                />
                <span aria-hidden="true">{cameraLabel(asset, index)}</span>
              </button>
            ))}
          </div>
        </>
      ) : null}

      <dl className="k-exif">
        <div><dt>shot</dt><dd>{stampOf(capture.capturedAt)}</dd></div>
        <div><dt>device</dt><dd>D4</dd></div>
        <div>
          <dt>frames</dt>
          <dd>{framesLabel(originals, capture.frameCount)}</dd>
        </div>
        {pinnedFrame === undefined ? null : (
          <div><dt>showing</dt><dd>{cameraLabel(pinnedFrame, frame ?? 0)}</dd></div>
        )}
        {/* The state reads as a FACT of this photograph, in the row of facts,
            not as a plate floating over the picture in the hero. `partial` is
            deliberately absent: `frames` already prints `1, 3, 4` right beside
            this, and "3 OF 4" next to it is the same sentence twice. */}
        {!heroBlank && (capture.status === 'failed' || capture.status === 'processing') ? (
          <div>
            <dt>state</dt>
            <dd><StatusChip status={capture.status} present={originals.length} /></dd>
          </div>
        ) : null}
      </dl>

      <div className="k-acts" aria-label="Photo actions">
        {roll.downloadsEnabled ? (
          <button type="button" className="k-save" onClick={() => setSaving(true)}>
            Save
          </button>
        ) : (
          <span className="k-save" aria-disabled="true">Saving is off for this roll</span>
        )}
        {roll.reactionsEnabled ? (
          <button
            type="button"
            className="k-icon"
            aria-pressed={capture.reacted}
            aria-label={capture.reacted ? 'Remove heart' : 'Add heart'}
            disabled={reacting}
            onClick={() => void react()}
          >
            {capture.reacted ? '\u2665' : '\u2661'} {capture.reactionCount}
          </button>
        ) : null}
      </div>
      {status === '' ? null : (
        <p className="k-status" role="status" aria-live="polite" aria-atomic="true">
          {status}
          {note.detail === '' ? null : <small>{note.detail}</small>}
        </p>
      )}

      {/* One save action, one plain list. The crop ratios used to sit in a
          second box competing with "Save photo"; they are formats of the same
          decision, so they belong behind the same control. */}
      {saving ? (
        <SaveSheet
          capture={capture}
          api={api}
          originals={originals}
          requestedRoles={requestedRoles}
          onRequestRender={requestRender}
          onShare={share}
          onClose={() => setSaving(false)}
        />
      ) : null}
    </article>
  );
}
