import { useEffect, useRef } from 'react';
import { createPortal } from 'react-dom';
import { Button, ToolbarFrame } from '@kino/design-system';
import type { HostCaptureView } from '../../api/hostClient';
import { useFocusTrap } from '../../hooks/useFocusTrap';
import { HostImage } from './HostImage';

/**
 * One photo, large, with the same four actions the tile has.
 *
 * A 170 px tile is enough to find a photo and not enough to judge one: whether
 * a face is in it, whether it is the one a guest asked to have removed. The
 * host decides here and moves on with Next, without going back to the grid.
 */

/** The biggest still this capture has. Capture-level only, never one camera's frame. */
export function largeOf(capture: HostCaptureView): string | null {
  const captureLevel = (role: string): string | undefined =>
    capture.assets.find((asset) => asset.role === role && asset.frameIndex === null)?.assetId;
  return captureLevel('kino-still') ?? captureLevel('wiggle-preview') ?? captureLevel('thumb') ?? null;
}

export interface CaptureViewerProps {
  capture: HostCaptureView;
  /** "3 of 41", or empty when the photo is no longer in the filtered list. */
  position: string;
  /** What the photo is, in one word: Visible, Hidden, In trash… */
  state: string;
  assetBlob: (assetId: string, signal?: AbortSignal) => Promise<Blob>;
  busy: boolean;
  undo: boolean;
  onPrevious?: () => void;
  onNext?: () => void;
  onClose: () => void;
  onHide: (captureId: string, next: 'hide' | 'unhide') => void;
  onDelete: (captureId: string) => void;
  onRestore: (captureId: string) => void;
}

export function CaptureViewer({
  capture,
  position,
  state,
  assetBlob,
  busy,
  undo,
  onPrevious,
  onNext,
  onClose,
  onHide,
  onDelete,
  onRestore,
}: CaptureViewerProps) {
  const veilRef = useRef<HTMLDivElement>(null);
  const large = largeOf(capture);
  const deleted = capture.deletedAt !== null;
  const time = new Date(capture.capturedAt).toLocaleTimeString();

  // Focus goes in, Tab stays in, Escape closes, focus returns on close, and
  // everything beside the veil (the whole app) is inert meanwhile.
  useFocusTrap(veilRef, true, onClose);

  // Read through a ref so the listener is attached once, not once per photo.
  const keys = useRef({ onPrevious, onNext });
  keys.current = { onPrevious, onNext };
  useEffect(() => {
    const onKeyDown = (event: KeyboardEvent): void => {
      if (event.key === 'ArrowLeft') keys.current.onPrevious?.();
      if (event.key === 'ArrowRight') keys.current.onNext?.();
    };
    document.addEventListener('keydown', onKeyDown);
    // The page behind must not scroll under the photo.
    const overflow = document.body.style.overflow;
    document.body.style.overflow = 'hidden';
    return () => {
      document.removeEventListener('keydown', onKeyDown);
      document.body.style.overflow = overflow;
    };
  }, []);

  return createPortal(
    <div ref={veilRef} className="host-viewer" onClick={(event) => (event.target === event.currentTarget ? onClose() : undefined)}>
      <div
        className="host-viewer-panel"
        role="dialog"
        aria-modal="true"
        aria-label={`${capture.mode} photo at ${time}, ${state}`}
      >
        <div className="host-viewer-head">
          <span>
            <b>{capture.mode}</b> · {time}
            {position === '' ? '' : ` · ${position}`} · <b data-state={state}>{state}</b>
          </span>
          <Button size="sm" onClick={onClose}>
            Close
          </Button>
        </div>

        <div className="host-viewer-media">
          {large === null ? (
            <div className="host-capture-placeholder">
              {capture.status === 'failed' ? 'No file' : 'No preview yet'}
            </div>
          ) : (
            <HostImage
              key={large}
              className="host-viewer-image"
              assetId={large}
              assetBlob={assetBlob}
              alt={`${capture.mode} photo at ${time}`}
            />
          )}
        </div>

        <ToolbarFrame aria-label="Photo actions" className="host-viewer-actions">
          <Button disabled={onPrevious === undefined} onClick={() => onPrevious?.()}>
            Previous
          </Button>
          {deleted ? (
            <Button variant="primary" disabled={busy} onClick={() => onRestore(capture.captureId)}>
              {undo ? 'Undo delete' : 'Restore'}
            </Button>
          ) : (
            <>
              <Button
                variant="primary"
                disabled={busy}
                onClick={() => onHide(capture.captureId, capture.visible ? 'hide' : 'unhide')}
              >
                {capture.visible ? 'Hide from guests' : 'Show to guests'}
              </Button>
              <Button variant="danger" disabled={busy} onClick={() => onDelete(capture.captureId)}>
                Delete
              </Button>
            </>
          )}
          <Button disabled={onNext === undefined} onClick={() => onNext?.()}>
            Next
          </Button>
        </ToolbarFrame>
        <p className="host-hint">
          {deleted
            ? 'In the trash. Guests cannot see it. Restore brings it back.'
            : capture.visible
              ? 'Guests can see this photo.'
              : 'Hidden. Kept on the server; guests cannot see it.'}
        </p>
      </div>
    </div>,
    document.body,
  );
}
