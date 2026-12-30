/** Route `/host/new`: starts a roll, signs this browser in as its host, and shows the host link once. */
import { useState, type FormEvent } from 'react';
import { Button, Panel } from '@kino/design-system';
import { ApiError } from '../api/client';
import { browserHostGate, type CreatedRoll, type HostGate } from '../api/hostSession';
import { HostLinkOnce } from '../components/host/HostLink';
import { digitsOnly, PIN_MAX, PIN_MIN, pinProblem } from '../host/pin';
import { useHostThemeColor } from '../hooks/useHostThemeColor';
import kinoRoll from '../assets/kino-roll-light.png';
import '../host.css';

/** The API's own bound (`routes/host-rolls.ts`), so the form refuses what the server would. */
const TITLE_MAX = 120;

function createError(caught: unknown): string {
  if (caught instanceof ApiError && caught.status === 429) {
    return 'Too many rolls started from this network. Wait a minute, then press Start roll again.';
  }
  if (caught instanceof ApiError && caught.status === 400) {
    return `The roll was not started. Shorten the name, or use a PIN of ${String(PIN_MIN)} digits or more.`;
  }
  return 'The roll was not started. Check this device is online, then press Start roll again.';
}

export interface NewRollPageProps {
  /** The API calls. Replaced in tests. */
  gate?: HostGate;
}

export function NewRollPage({ gate = browserHostGate }: NewRollPageProps = {}) {
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const [created, setCreated] = useState<CreatedRoll | null>(null);
  /** The roll exists but the sign-in after it failed: the link is the only way in. */
  const [signedIn, setSignedIn] = useState(true);
  useHostThemeColor();

  const submit = (event: FormEvent<HTMLFormElement>): void => {
    event.preventDefault();
    const form = new FormData(event.currentTarget);
    const title = String(form.get('title') ?? '').trim();
    const pin = String(form.get('pin') ?? '');
    const keep = form.get('remember') === 'on';
    if (title === '') {
      setError('Give the roll a name. Guests see it at the top of the page.');
      return;
    }
    const problem = pin === '' ? null : pinProblem(pin);
    if (problem !== null) {
      setError(problem);
      return;
    }
    setBusy(true);
    setError('');
    void (async () => {
      try {
        const roll = await gate.createRoll(pin === '' ? { title } : { title, pin });
        try {
          await gate.signIn(roll.hostToken, keep);
        } catch {
          setSignedIn(false);
        }
        setCreated(roll);
      } catch (caught) {
        setError(createError(caught));
      } finally {
        setBusy(false);
      }
    })();
  };

  if (created !== null) {
    return (
      <main className="roll-shell roll-shell--narrow">
        <div className="roll-brand"><a className="roll-home" href="/" aria-label="KINO Roll: open a roll"><img src={kinoRoll} alt="KINO Roll" /></a> · HOST<a className="roll-exit" href="/">Open a roll</a></div>
        <Panel title="Roll started">
          <p role="status">
            The roll is live. Roll code <b className="host-code">{created.slug}</b>.
          </p>

          <h2 className="host-step">1. Save your host link</h2>
          <p>
            This link opens the dashboard: hide, delete, download, close. It is shown here once.
            Send it to yourself now.
          </p>
          <HostLinkOnce token={created.hostToken} />
          {signedIn ? null : (
            <p className="roll-alert" role="alert">
              This device was not signed in. Open the host link above to reach the dashboard.
            </p>
          )}

          <h2 className="host-step">2. Put the camera on this roll</h2>
          <ol className="host-steps">
            <li>Plug the camera into a computer with its USB-C cable.</li>
            <li>Open KINO Studio on that computer and go to Roll.</li>
            <li>
              Type the roll code <b className="host-code">{created.slug}</b> and join.
            </li>
            <li>The camera screen shows the roll and a QR code. Unplug it. It uploads over Wi-Fi.</li>
          </ol>
          <p className="host-hint">
            Studio asks for a setup code the first time a camera is used with this server. Whoever
            runs the server has it. It is asked once per camera, not once per roll.
          </p>

          <h2 className="host-step">3. Open the dashboard</h2>
          <p>Guests join from the QR code on the camera, or from the guest link on the dashboard.</p>
          <p>
            <a className="host-go" href="/host">Open the dashboard</a>
          </p>
        </Panel>
      </main>
    );
  }

  return (
    <main className="roll-shell roll-shell--narrow">
      <div className="roll-brand"><a className="roll-home" href="/" aria-label="KINO Roll: open a roll"><img src={kinoRoll} alt="KINO Roll" /></a> · HOST<a className="roll-exit" href="/">Open a roll</a></div>
      <Panel title="Start a roll">
        <p>A roll is one event&#39;s photos. You get a host link for yourself and a code for the camera.</p>
        <form onSubmit={submit}>
          <div className="host-field">
            <label htmlFor="new-roll-title">Roll name</label>
            <input id="new-roll-title" name="title" type="text" maxLength={TITLE_MAX} autoComplete="off" required />
            <p className="host-hint">Guests see it. Example: Anna and Tom, 14 June.</p>
          </div>
          <div className="host-field">
            <label htmlFor="new-roll-pin">Guest PIN (optional)</label>
            {/* Digits only, the same number pad the guest gets on the PIN
                screen. A letter typed or pasted is dropped on the spot and the
                line below says why; the length is checked on Start roll, so the
                browser's own bubble never stands in for the plain sentence. */}
            <input
              id="new-roll-pin"
              name="pin"
              type="text"
              inputMode="numeric"
              autoComplete="off"
              maxLength={PIN_MAX}
              onInput={(event) => {
                const field = event.currentTarget;
                const clean = digitsOnly(field.value);
                if (clean === field.value) return;
                field.value = clean;
                setError('The PIN is digits only. Guests type it on a number pad.');
              }}
            />
            <p className="host-hint">
              {PIN_MIN} or more digits. Empty: anyone with the guest link or QR code sees the
              photos. Set: they must also type this PIN. You can add or remove it later.
            </p>
          </div>
          <p className="host-check">
            <label>
              <input id="new-roll-remember" name="remember" type="checkbox" defaultChecked />
              Keep me signed in on this device
            </label>
          </p>
          <Button variant="primary" type="submit" disabled={busy}>
            {busy ? 'Starting…' : 'Start roll'}
          </Button>
        </form>
        {error === '' ? null : <p className="roll-alert" role="alert">{error}</p>}
        <p className="host-hint">
          Already have a roll? <a href="/host">Host sign-in</a>.
        </p>
      </Panel>
    </main>
  );
}
