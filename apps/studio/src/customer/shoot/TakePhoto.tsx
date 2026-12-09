import { useState } from 'react';
import { getDevice } from '../../app/session';
import { SHUTTER_OWNER, takePhoto } from '../../pages/Shoot/shutter';

/**
 * The shutter, from the computer. The result beside the camera updates on
 * its own: KINO reports the shot the same way it reports its own shutter.
 */
export function TakePhoto({ readOnly }: { readOnly: boolean }) {
  const [busy, setBusy] = useState(false);
  const [note, setNote] = useState<string | null>(null);

  const shoot = async () => {
    const dev = getDevice();
    if (!dev || busy || readOnly) return;
    setBusy(true);
    setNote(null);
    try {
      const shot = await takePhoto(dev, SHUTTER_OWNER, 'Taking a photo');
      setNote(shot.ok ? shot.line : "KINO didn't take the photo. Try again.");
    } finally {
      setBusy(false);
    }
  };

  return (
    <p className="c-take" style={{ marginTop: 24 }}>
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
