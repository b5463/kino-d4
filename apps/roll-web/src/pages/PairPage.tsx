/** Route `/pair`: approves the code a camera shows on its PAIR screen (#312). */
import { useState, type FormEvent } from 'react';
import { Button, Panel } from '@kino/design-system';
import { useHostThemeColor } from '../hooks/useHostThemeColor';
import kinoRoll from '../assets/kino-roll-light.png';
import '../host.css';

/** What the server said about the camera it approved. */
export interface PairedCamera {
  serial: string;
  product: string;
}

/** The one call this page makes. Replaced in tests. */
export type ApprovePairing = (code: string, setupCode: string) => Promise<PairedCamera>;

/** A refusal, with the HTTP status that decides the sentence. */
export class PairError extends Error {
  constructor(readonly status: number) {
    super(`pairing approve answered ${String(status)}`);
  }
}

/**
 * `POST /api/studio/devices/pairing/approve` (`apps/api/src/routes/device-pairing.ts`).
 *
 * The setup code is the server's provisioning token. It goes in the
 * Authorization header of this one request and is kept nowhere: not in
 * storage, not in the URL, and the field is cleared when the call returns.
 */
export const approvePairing: ApprovePairing = async (code, setupCode) => {
  const response = await fetch('/api/studio/devices/pairing/approve', {
    method: 'POST',
    headers: { 'content-type': 'application/json', authorization: `Bearer ${setupCode}` },
    body: JSON.stringify({ code }),
  });
  if (!response.ok) throw new PairError(response.status);
  const body = (await response.json()) as { serial?: unknown; product?: unknown };
  if (typeof body.serial !== 'string' || typeof body.product !== 'string') throw new PairError(502);
  return { serial: body.serial, product: body.product };
};

function pairProblem(caught: unknown): string {
  const status = caught instanceof PairError ? caught.status : 0;
  if (status === 401) return 'The setup code is wrong. Whoever runs the server has it.';
  if (status === 404) {
    return 'No camera is waiting with that code. Codes last 10 minutes. Check the camera screen, or press TRY AGAIN on it.';
  }
  if (status === 409) {
    return 'That camera is already paired with this server. Revoke it first, then pair again.';
  }
  if (status === 429) return 'Too many tries from this network. Wait a minute, then press Approve again.';
  return 'The camera was not paired. Check this device is online, then press Approve again.';
}

/** `k7m-2xq` and `K7M 2XQ` are the code `K7M2XQ`; the server does the same. */
function cleanCode(typed: string): string {
  return typed.replace(/[\s-]/g, '').toUpperCase();
}

export interface PairPageProps {
  approve?: ApprovePairing;
}

export function PairPage({ approve = approvePairing }: PairPageProps = {}) {
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState('');
  const [paired, setPaired] = useState<PairedCamera | null>(null);
  /** The camera's QR code carries `?code=`, so a scan fills the first field. */
  const [prefilled] = useState(() => cleanCode(new URLSearchParams(window.location.search).get('code') ?? ''));
  useHostThemeColor();

  const submit = (event: FormEvent<HTMLFormElement>): void => {
    event.preventDefault();
    const formElement = event.currentTarget;
    const form = new FormData(formElement);
    const code = cleanCode(String(form.get('code') ?? ''));
    const setupCode = String(form.get('setup') ?? '').trim();
    if (code === '') {
      setError('Type the code from the camera screen.');
      return;
    }
    if (setupCode === '') {
      setError('Type the setup code. Whoever runs the server has it.');
      return;
    }
    setBusy(true);
    setError('');
    void (async () => {
      try {
        setPaired(await approve(code, setupCode));
      } catch (caught) {
        setError(pairProblem(caught));
      } finally {
        const field = formElement.elements.namedItem('setup');
        if (field instanceof HTMLInputElement) field.value = '';
        setBusy(false);
      }
    })();
  };

  if (paired !== null) {
    return (
      <main className="roll-shell roll-shell--narrow">
        <div className="roll-brand"><a className="roll-home" href="/" aria-label="KINO Roll: open a roll"><img src={kinoRoll} alt="KINO Roll" /></a> · PAIR<a className="roll-exit" href="/">Open a roll</a></div>
        <Panel title="Camera paired">
          <p role="status">
            {paired.product} <b className="host-code">{paired.serial}</b> is approved.
          </p>
          <p>The camera screen goes back to ROLL in a few seconds. Press START A ROLL on it.</p>
        </Panel>
      </main>
    );
  }

  return (
    <main className="roll-shell roll-shell--narrow">
      <div className="roll-brand"><a className="roll-home" href="/" aria-label="KINO Roll: open a roll"><img src={kinoRoll} alt="KINO Roll" /></a> · PAIR<a className="roll-exit" href="/">Open a roll</a></div>
      <Panel title="Pair a camera">
        <p>
          The camera shows a 6-character code on its PAIR screen. Approving it lets that camera
          start rolls and upload to this server.
        </p>
        <form onSubmit={submit}>
          <div className="host-field">
            <label htmlFor="pair-code">Code on the camera</label>
            <input
              id="pair-code"
              name="code"
              type="text"
              defaultValue={prefilled}
              maxLength={16}
              autoComplete="off"
              autoCapitalize="characters"
              spellCheck={false}
              required
            />
            <p className="host-hint">Check it matches the camera in your hand before you approve.</p>
          </div>
          <div className="host-field">
            <label htmlFor="pair-setup">Setup code</label>
            <input id="pair-setup" name="setup" type="password" autoComplete="off" required />
            <p className="host-hint">Whoever runs the server has it. It is not saved on this device.</p>
          </div>
          <Button variant="primary" type="submit" disabled={busy}>
            {busy ? 'Approving…' : 'Approve'}
          </Button>
        </form>
        {error === '' ? null : <p className="roll-alert" role="alert">{error}</p>}
      </Panel>
    </main>
  );
}
