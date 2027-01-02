import { useRef, type ReactElement } from 'react';
import type { AssetRole, CaptureAssetDetail, CaptureDetail as CaptureDetailView, RollApi } from '../api/client';
import { assetsByRole, fileName } from '../capture/assets';
import { useFocusTrap } from '../hooks/useFocusTrap';

/** The lens the camera frames and meters with; its frame is the photograph. */
const AIMING_LENS = 2;

/**
 * Hand the file to the system share sheet when the browser can, because a
 * plain download does not reach Photos on iOS — it lands in Files, if
 * anywhere. The sheet offers "Save Image"/"Save Video", which is what a
 * guest actually wants. Anything else falls through to the download link.
 */
async function shareFile(url: string, name: string, mime: string): Promise<boolean> {
  if (typeof navigator.share !== 'function' || typeof navigator.canShare !== 'function') return false;
  try {
    // Asked first with an empty file of the same type: `canShare` goes by
    // the type, and a "no" used to cost the whole download here and then a
    // second one from the plain link.
    if (!navigator.canShare({ files: [new File([], name, { type: mime })] })) return false;
    const body = await fetch(url).then((r) => (r.ok ? r.blob() : null));
    if (body === null) return false;
    const file = new File([body], name, { type: mime });
    if (!navigator.canShare({ files: [file] })) return false;
    await navigator.share({ files: [file] });
    return true;
  } catch (caught) {
    // A cancelled share is a decision, not a failure.
    if (caught instanceof DOMException && caught.name === 'AbortError') return true;
    return false;
  }
}

/**
 * The plain download, without leaving the page (#339).
 *
 * It was `window.location.href = url`. In an installed app that is a
 * navigation with no address bar and no back button: where the browser shows
 * the file instead of saving it, the guest is left on a picture with no way
 * back to the roll. A `download` link pressed in place asks for the same file
 * and stays where it is.
 */
function downloadHere(url: string, name: string): void {
  const link = document.createElement('a');
  link.href = url;
  link.download = name;
  link.rel = 'noopener';
  document.body.append(link);
  link.click();
  link.remove();
}

/**
 * The Save sheet is a modal, so it has to behave like one.
 *
 * It carried `role="dialog" aria-modal="true"` and none of what those two
 * attributes promise: focus stayed on the Save button behind it, Escape did
 * nothing, and a screen reader or a keyboard walked straight past the sheet
 * into a page it was covering. All three are the same fix.
 *
 * `inert` on the page behind is what makes "the background is not there"
 * true for the tab order, the pointer AND the accessibility tree at once —
 * a hand-rolled tab trap only ever covers the first. The sheet is a child
 * of the article, so the article cannot be the inert element; its two
 * children that are NOT the sheet are marked instead.
 *
 * `useFocusTrap` is that fix; it is shared with the feed's time index.
 */
export function SaveSheet({
  capture,
  api,
  originals,
  requestedRoles,
  onRequestRender,
  onShare,
  onClose,
}: {
  capture: CaptureDetailView;
  api: RollApi;
  /** The `original-frame` assets, by camera number. */
  originals: CaptureAssetDetail[];
  /**
   * Renders already asked for. Kept by the page, not here: the sheet unmounts
   * when it closes, and a reopened sheet must still say "Preparing…".
   */
  requestedRoles: ReadonlySet<AssetRole>;
  onRequestRender: (role: AssetRole) => Promise<void>;
  onShare: () => Promise<void>;
  onClose: () => void;
}) {
  const sheetRef = useRef<HTMLDivElement>(null);
  useFocusTrap(sheetRef, true, (event) => {
    event.preventDefault();
    onClose();
  });

  /** A save row: download link when the asset exists, render request until then. */
  const saveAction = (role: AssetRole, label: string, hint: string, lead: ReactElement): ReactElement => {
    const asset = assetsByRole(capture, role)[0];
    if (asset !== undefined) {
      const href = api.assetUrl(asset.assetId, { download: true });
      return (
        <a
          className="action-link"
          href={href}
          download
          onClick={(event) => {
            event.preventDefault();
            const name = fileName(capture, role, asset.mime);
            void shareFile(href, name, asset.mime).then((shared) => {
              if (!shared) downloadHere(href, name);
              onClose();
            });
          }}
        >
          {lead}
          {label}
          {/* The end of "Preparing…": the row this guest asked for says it is done. */}
          <span className="k-hint">{requestedRoles.has(role) ? 'Ready. Tap to save' : hint}</span>
        </a>
      );
    }
    return (
      <button
        type="button"
        className="action-link"
        disabled={requestedRoles.has(role)}
        onClick={() => void onRequestRender(role)}
      >
        {lead}
        {label}
        <span className="k-hint">{requestedRoles.has(role) ? 'Preparing…' : hint}</span>
      </button>
    );
  };

  // SAVE PHOTO is a still, never an animation or a video — a guest tapping
  // "save photo" on a wiggle wants a picture their camera roll can show.
  // Never the thumb: a 720 px tile is not a photograph anyone wants to keep.
  //
  // The row says ORIGINAL and prints the capture's resolution, so it hands
  // over a full-size frame (#349). It used to prefer the gallery still: a
  // 1280 px WebP of about 50 kB under a label reading 2048x1536. The frame
  // is the aiming lens's, lens 2, which is the picture the viewfinder
  // showed; with that lens missing, the middle of what is stored. The still
  // is what is left when no frame is.
  const stillRoles = ['enhanced-still', 'kino-still'];
  const savablePhoto =
    originals.find((frame) => frame.frameIndex === AIMING_LENS) ??
    originals[Math.floor(originals.length / 2)] ??
    stillRoles.flatMap((role) => assetsByRole(capture, role))[0];
  // The leading mark on a row IS the shape you are about to save.
  const box = (w: number, h: number): ReactElement => (
    <span className="k-lead" aria-hidden="true"><i style={{ width: w, height: h }} /></span>
  );
  const bars = (
    <span className="k-lead" aria-hidden="true"><b /><b /><b /><b /></span>
  );

  // ORIGINAL is a still that already exists, so it is a plain link; the rest
  // may still need building the first time somebody asks for them.
  const derived: [AssetRole, string, string, ReactElement][] = [
    ...(capture.mode === 'wiggle'
      ? ([
          ['wiggle-mp4', 'Wiggle video (MP4)', 'to Photos', bars],
          // The one a chat app plays where it lands (#340).
          ['gif', 'Wiggle GIF', 'for chats', bars],
        ] as [AssetRole, string, string, ReactElement][])
      : []),
    ['social-9x16', 'Story', '9:16', box(11, 18)],
    ['social-4x5', 'Post', '4:5', box(14, 18)],
    ['social-1x1', 'Square', '1:1', box(17, 17)],
  ];

  const originalHref =
    savablePhoto === undefined ? null : api.assetUrl(savablePhoto.assetId, { download: true });

  return (
    <div className="k-sheet" role="dialog" aria-modal="true" aria-label="Save" ref={sheetRef}>
      <button type="button" className="k-veil" aria-label="Close" onClick={() => onClose()} />
      <menu className="k-tray">
        <li><div className="k-grip" aria-hidden="true" /><p className="k-tray-head">Save · goes to your photos</p></li>
        {originalHref === null || savablePhoto === undefined ? null : (
          <li>
            <a
              className="action-link"
              href={originalHref}
              download
              onClick={(event) => {
                event.preventDefault();
                const name = fileName(capture, 'original', savablePhoto.mime);
                void shareFile(originalHref, name, savablePhoto.mime).then((shared) => {
                  if (!shared) downloadHere(originalHref, name);
                  onClose();
                });
              }}
            >
              {box(20, 15)}
              Original
              <span className="k-hint">{capture.resolution}</span>
            </a>
          </li>
        )}
        {derived.map(([role, label, hint, lead]) => (
          <li key={role}>{saveAction(role, label, hint, lead)}</li>
        ))}
        <li>
          <button
            type="button"
            className="action-link k-share"
            aria-label="Share"
            onClick={() => {
              void onShare();
              onClose();
            }}
          >
            <span className="k-lead" aria-hidden="true">
              <i style={{ width: 15, height: 15, borderStyle: 'dashed' }} />
            </span>
            Share a link
            <span className="k-hint">anyone with the roll</span>
          </button>
        </li>
        <li>
          <button type="button" className="action-link k-cancel" onClick={() => onClose()}>
            Cancel
          </button>
        </li>
      </menu>
    </div>
  );
}
