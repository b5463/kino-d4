import { useEffect, useRef, useState } from 'react';
import { useFocusTrap } from '../hooks/useFocusTrap';
import { rollCodeFromScan } from '../state/rollCode';

/** The part of the Barcode Detection API this uses; it is in no lib.dom yet. */
interface QrDetector {
  detect(source: HTMLVideoElement): Promise<Array<{ rawValue: string }>>;
}
type QrDetectorCtor = new (options: { formats: string[] }) => QrDetector;

/** Milliseconds between reads. A phone decodes a frame in 10 to 40 ms. */
const READ_EVERY_MS = 160;
/** The longest side handed to the JavaScript decoder. A screen-sized code needs no more. */
const DECODE_MAX_PX = 720;

function refusal(caught: unknown): string {
  const name = caught instanceof DOMException ? caught.name : '';
  if (name === 'NotAllowedError' || name === 'SecurityError') {
    return 'The camera is blocked for this page. Allow it in the browser, or type the code.';
  }
  if (name === 'NotFoundError' || name === 'OverconstrainedError') {
    return 'No camera found. Type the code.';
  }
  return 'The camera did not start. Type the code.';
}

export interface ScanCodeProps {
  onCode(slug: string): void;
  onClose(): void;
}

/**
 * The camera, full screen, reading until it sees a roll code.
 *
 * The browser's own detector where there is one (Android), and `jsqr` where
 * there is not (every iPhone). `jsqr` is imported on demand, so a guest who
 * types the code never downloads it.
 */
export function ScanCode({ onCode, onClose }: ScanCodeProps) {
  const panelRef = useRef<HTMLDivElement>(null);
  const videoRef = useRef<HTMLVideoElement>(null);
  const [line, setLine] = useState('Starting the camera…');
  const [failed, setFailed] = useState(false);
  // Read through refs: a new closure per render must not restart the camera.
  const onCodeRef = useRef(onCode);
  onCodeRef.current = onCode;

  useFocusTrap(panelRef, true, onClose);

  useEffect(() => {
    let stopped = false;
    let stream: MediaStream | null = null;
    let timer: ReturnType<typeof setTimeout> | undefined;

    const read = async (): Promise<void> => {
      const video = videoRef.current;
      if (stopped || video === null) return;

      const Detector = (window as unknown as { BarcodeDetector?: QrDetectorCtor }).BarcodeDetector;
      let detector: QrDetector | null = null;
      try {
        detector = Detector === undefined ? null : new Detector({ formats: ['qr_code'] });
      } catch {
        detector = null;
      }
      const decode = detector === null ? (await import('jsqr')).default : null;
      const canvas = document.createElement('canvas');
      const context = canvas.getContext('2d', { willReadFrequently: true });

      const once = async (): Promise<string | null> => {
        if (video.readyState < video.HAVE_CURRENT_DATA || video.videoWidth === 0) return null;
        if (detector !== null) {
          const found = await detector.detect(video);
          return found[0]?.rawValue ?? null;
        }
        if (decode === null || context === null) return null;
        const scale = Math.min(1, DECODE_MAX_PX / Math.max(video.videoWidth, video.videoHeight));
        canvas.width = Math.round(video.videoWidth * scale);
        canvas.height = Math.round(video.videoHeight * scale);
        context.drawImage(video, 0, 0, canvas.width, canvas.height);
        const frame = context.getImageData(0, 0, canvas.width, canvas.height);
        return decode(frame.data, frame.width, frame.height, { inversionAttempts: 'dontInvert' })?.data ?? null;
      };

      const tick = async (): Promise<void> => {
        if (stopped) return;
        try {
          const text = await once();
          if (stopped) return;
          if (text !== null) {
            const slug = rollCodeFromScan(text);
            if (slug !== null) {
              onCodeRef.current(slug);
              return;
            }
            setLine('That is not a roll code. Point at the code on the camera.');
          }
        } catch {
          // One bad frame; the next read is another try.
        }
        timer = setTimeout(() => void tick(), READ_EVERY_MS);
      };
      void tick();
    };

    void (async () => {
      try {
        stream = await navigator.mediaDevices.getUserMedia({
          audio: false,
          video: { facingMode: { ideal: 'environment' } },
        });
        if (stopped) {
          for (const track of stream.getTracks()) track.stop();
          return;
        }
        const video = videoRef.current;
        if (video === null) return;
        video.srcObject = stream;
        await video.play();
        setLine('Point at the code on the camera.');
        await read();
      } catch (caught) {
        if (stopped) return;
        setFailed(true);
        setLine(refusal(caught));
      }
    })();

    return () => {
      stopped = true;
      if (timer !== undefined) clearTimeout(timer);
      if (stream !== null) for (const track of stream.getTracks()) track.stop();
    };
  }, []);

  return (
    <div className="k-scan" ref={panelRef} role="dialog" aria-modal="true" aria-label="Scan the code" tabIndex={-1}>
      {/* `playsInline` and `muted`: without them iOS opens its own full-screen
          player, or refuses to start the stream at all. */}
      <video ref={videoRef} className="k-scan-view" playsInline muted hidden={failed} />
      {failed ? null : <div className="k-scan-frame" aria-hidden="true" />}
      <div className="k-scan-plate">
        <p role="status" aria-live="polite">{line}</p>
        <button type="button" className="k-scan-close" onClick={onClose}>
          Close
        </button>
      </div>
    </div>
  );
}
