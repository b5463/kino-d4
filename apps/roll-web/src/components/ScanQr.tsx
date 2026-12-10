import { useEffect, useRef, useState } from 'react';

/**
 * Corner QR for display mode: scan the screen to join the roll on your phone.
 *
 * `qrcode` is imported on demand, the way the Studio's `GuestQr` does it — the
 * encoder only loads on a display that actually shows the overlay, never for a
 * guest scrolling the feed. The slug is printed beneath because a QR nobody can
 * read out loud is useless over a phone.
 */
export function ScanQr({ slug }: { slug: string }) {
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const [failed, setFailed] = useState(false);
  const url = `${window.location.origin}/r/${encodeURIComponent(slug)}`;

  useEffect(() => {
    let cancelled = false;
    const canvas = canvasRef.current;
    if (canvas === null) return;
    void import('qrcode')
      .then(({ default: QRCode }) => {
        if (cancelled) return;
        // Blue modules on the cream plate, as the camera's ROLL screen draws it.
        return QRCode.toCanvas(canvas, url, { width: 160, margin: 1, color: { dark: '#1a22e0ff', light: '#f1ece2ff' } });
      })
      .then(() => {
        if (!cancelled) setFailed(false);
      })
      .catch(() => {
        if (!cancelled) setFailed(true);
      });
    return () => {
      cancelled = true;
    };
  }, [url]);

  return (
    // On a wall the QR was a naked square with a six-character code under it
    // and nothing saying what either was for. One line does that job.
    <div className="display-qr">
      {failed ? null : (
        <canvas ref={canvasRef} width={160} height={160} role="img" aria-label={`QR code for ${url}`} />
      )}
      <p className="display-qr-call">Scan for the photos</p>
      <code className="display-qr-slug">{slug}</code>
    </div>
  );
}
