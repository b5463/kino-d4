/** Route `/host`: signs this browser in as a roll's host. The dashboard it shows is `HostDashboardView`. */
import { useCallback, useEffect, useMemo, useRef, useState, type FormEvent } from 'react';
import { ApiError } from '../api/client';
import { createHostApi, type HostApi } from '../api/hostClient';
import { browserHostGate, hostTokenFromInput, type HostGate } from '../api/hostSession';
import { useHostThemeColor } from '../hooks/useHostThemeColor';
import { HostDashboard } from './HostDashboardView';
import { Button, Panel } from '@kino/design-system';
import kinoRoll from '../assets/kino-roll-light.png';
import '../host.css';

type Phase = 'checking' | 'signed-out' | 'signed-in';

const REFUSED = 'That host link is not accepted. It may have been replaced. Ask whoever replaced it for the new one.';
const UNREACHABLE = 'The server did not answer. Check this device is online, then try again.';

function signInError(caught: unknown): string {
  if (caught instanceof ApiError && (caught.status === 401 || caught.status === 403)) return REFUSED;
  if (caught instanceof ApiError && caught.status === 429) {
    return 'Too many tries from this network. Wait a minute, then try again.';
  }
  return UNREACHABLE;
}

export interface HostDashboardPageProps {
  /** Sign-in and sign-out. Replaced in tests. */
  gate?: HostGate;
  api?: HostApi;
}

export function HostDashboardPage({ gate = browserHostGate, api: givenApi }: HostDashboardPageProps = {}) {
  const [phase, setPhase] = useState<Phase>('checking');
  /**
   * The token, only for a page load that arrived with it (a fresh link, or a
   * paste). It lets the host copy the link somewhere durable. A page load that
   * found the cookie has no token and cannot show the link.
   */
  const [linkToken, setLinkToken] = useState<string | null>(null);
  const [keep, setKeep] = useState(true);
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);
  const api = useMemo(() => givenApi ?? createHostApi(), [givenApi]);
  useHostThemeColor();

  const signIn = useCallback(
    async (token: string, keepSignedIn: boolean): Promise<void> => {
      setBusy(true);
      try {
        const session = await gate.signIn(token, keepSignedIn);
        setKeep(session.session?.keepSignedIn ?? keepSignedIn);
        setLinkToken(token);
        setError('');
        setPhase('signed-in');
      } catch (caught) {
        setError(signInError(caught));
        setPhase('signed-out');
      } finally {
        setBusy(false);
      }
    },
    [gate],
  );

  const check = useCallback((): void => {
    setPhase('checking');
    setError('');
    const taken = gate.take();
    if (taken !== null) {
      void signIn(taken.token, taken.keepSignedIn);
      return;
    }
    gate
      .read()
      .then((session) => {
        if (session === null) {
          setPhase('signed-out');
          return;
        }
        setKeep(session.session?.keepSignedIn ?? false);
        setPhase('signed-in');
      })
      .catch(() => {
        setError(UNREACHABLE);
        setPhase('signed-out');
      });
  }, [gate, signIn]);

  // Once per mount. `take()` empties what it reads, so a second run (React's
  // development double-invoke) would find nothing and race the sign-in.
  const started = useRef(false);
  useEffect(() => {
    if (started.current) return;
    started.current = true;
    check();
  }, [check]);

  const signOut = (): void => {
    setLinkToken(null);
    setPhase('signed-out');
    setError('');
    // The cookie is cleared by the server's answer. If that request fails the
    // page says so: a host on a borrowed machine must know they are still in.
    gate.signOut().catch(() => {
      setError('Sign-out did not reach the server. You may still be signed in on this device. Try again.');
    });
  };

  if (phase === 'signed-in') {
    return (
      <HostDashboard
        api={api}
        token={linkToken ?? undefined}
        remembered={keep}
        onRemember={(value) => {
          setKeep(value);
          api.setKeepSignedIn(value).catch(() => setKeep(!value));
        }}
        onSignOut={signOut}
      />
    );
  }

  return (
    <main className="roll-shell roll-shell--narrow">
      <div className="roll-brand"><a className="roll-home" href="/" aria-label="KINO Roll: open a roll"><img src={kinoRoll} alt="KINO Roll" /></a> · HOST<a className="roll-exit" href="/">Open a roll</a></div>
      <Panel title="Host dashboard">
        {phase === 'checking' ? (
          <p role="status">Signing in…</p>
        ) : (
          <>
            <p>Paste your host link.</p>
            <form onSubmit={(event: FormEvent<HTMLFormElement>) => {
              event.preventDefault();
              const form = new FormData(event.currentTarget);
              // The whole link or the bare token: a host has the link.
              const next = hostTokenFromInput(String(form.get('token') ?? ''));
              if (next === null) {
                setError('That is not a host link. Paste the whole link you saved when the roll was made.');
                return;
              }
              void signIn(next, form.get('remember') === 'on');
            }}>
              <div className="host-field">
                <label htmlFor="host-token">Host link</label>
                <input id="host-token" name="token" type="password" autoComplete="off" required />
                <p className="host-hint">The link you saved when the roll was made. Paste all of it.</p>
              </div>
              <p className="host-check">
                <label>
                  <input id="host-remember" name="remember" type="checkbox" defaultChecked />
                  Keep me signed in on this device
                </label>
              </p>
              <Button variant="primary" type="submit" disabled={busy}>Open dashboard</Button>
            </form>
            <p className="host-hint">
              Signed in for 30 days on this device. Untick it on a borrowed machine: closing the
              browser then signs you out.
            </p>
            <p className="host-hint">
              No roll yet? <a href="/host/new">Start a roll</a>. Lost the link? Anyone still signed
              in as host can replace it under Roll setup.
            </p>
          </>
        )}
        {error === '' ? null : <p className="roll-alert" role="alert">{error}</p>}
        {phase === 'signed-out' && error === UNREACHABLE ? <Button onClick={check}>Try again</Button> : null}
      </Panel>
    </main>
  );
}
