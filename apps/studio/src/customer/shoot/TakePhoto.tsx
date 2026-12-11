import { useRef, useState } from 'react';
import { getDevice } from '../../app/session';
import { SHUTTER_OWNER, takePhoto } from '../../pages/Shoot/shutter';
import type { ShotOutcome } from '../../pages/Shoot/shutter';
import { partialShotLine } from '../copy';
import { holdLive } from './liveGate';

/** The customer's sentence for a shot. The inspector line the developer shell shows never appears here. */
export function takePhotoNote(shot: ShotOutcome, partialBefore: boolean): string {
  if (!shot.ok) return "KINO didn't take the photo. Try again.";
  if (shot.partialFrames !== undefined) return partialShotLine(shot.partialFrames, partialBefore);
  return shot.line;
}

/**
 * The shutter, from the computer. The result beside the camera updates on
 * its own: KINO reports the shot the same way it reports its own shutter.
 */
export function TakePhoto({ readOnly }: { readOnly: boolean }) {
  const [busy, setBusy] = useState(false);
  const [note, setNote] = useState<string | null>(null);
  // The last shot from here came back short: a second one in a row says restart.
  const lastPartial = useRef(false);

  const shoot = async () => {
    const dev = getDevice();
    if (!dev || busy || readOnly) return;
    setBusy(true);
    setNote(null);
    try {
      // The live view lets go of the link for the shot.
      const shot = await holdLive(() => takePhoto(dev, SHUTTER_OWNER, 'Taking a photo'));
      setNote(takePhotoNote(shot, lastPartial.current));
      if (shot.ok) lastPartial.current = shot.partialFrames !== undefined;
    } finally {
      setBusy(false);
    }
  };

  return (
    <p className="c-take">
      <button
        type="button"
        className="c-word"
        disabled={busy || readOnly}
        title={!busy && readOnly ? 'KINO is busy. Wait for it to finish.' : undefined}
        onClick={() => void shoot()}
      >
        {busy ? 'Taking the photo…' : 'Take a photo'}
      </button>
      <span className="c-quiet"> Or press the shutter on KINO.</span>
      {note ? (
        <span className="c-mark" role="status">
          {' '}
          {note}
        </span>
      ) : null}
    </p>
  );
}
