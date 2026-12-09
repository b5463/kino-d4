/** Route `/host`: holds the host token and the sign-in form. The dashboard it shows is `HostDashboardView`. */
import { useEffect, useMemo, useState, type FormEvent } from 'react';
import {
  clearHostToken,
  consumeHostToken,
  createHostApi,
  hostTokenFromInput,
  isHostTokenRemembered,
  rememberHostToken,
  storeHostToken,
} from '../api/hostClient';
import { HostDashboard } from './HostDashboardView';
import { Button, Panel } from '@kino/design-system';
import kinoRoll from '../assets/kino-roll-dark.png';
import '../host.css';

/**
 * The `/host` surface is deliberately light — pale blue-grey page, white
 * panels — while the guest image browser is near-black, and the document's one
 * `theme-color` is the guest's. On a phone that painted a black status bar over
 * a pale page. The manifest belongs to the guest app; this route sets its own
 * colour at runtime and puts the tag back the way it found it on the way out.
 */
const HOST_THEME_COLOR = '#e9edf2';

function useHostThemeColor(): void {
  useEffect(() => {
    /**
     * A tag of our own at the head of `<head>`, rather than an edit to the one
     * already there. The document's `theme-color` belongs to the guest app and
     * is rewritten from the manifest by `vite-plugin-pwa` — an edit to it gets
     * overwritten. A browser honours the FIRST applicable `theme-color`, so
     * prepending wins without touching anybody else's tag, and removing it on
     * the way out leaves the guest colour exactly as it was.
     */
    const tag = document.createElement('meta');
    tag.name = 'theme-color';
    tag.content = HOST_THEME_COLOR;
    tag.dataset.surface = 'host';
    document.head.prepend(tag);

    /**
     * And held there. The PWA layer rewrites the first `theme-color` in the
     * document from the manifest after startup — measured in dev: the tag
     * came back as the guest blue a moment after mount. Re-asserting is two
     * lines; guessing at the plugin's timing is not.
     */
    const keep = new MutationObserver(() => {
      if (tag.content !== HOST_THEME_COLOR) tag.content = HOST_THEME_COLOR;
    });
    keep.observe(tag, { attributes: true, attributeFilter: ['content'] });

    return () => {
      keep.disconnect();
      tag.remove();
    };
  }, []);
}

export function HostDashboardPage() {
  const [token, setToken] = useState(() => consumeHostToken());
  const [remembered, setRemembered] = useState(() => isHostTokenRemembered());
  const [error, setError] = useState('');
  const api = useMemo(() => (token === null ? null : createHostApi(token)), [token]);
  useHostThemeColor();

  const signOut = (): void => {
    clearHostToken();
    setRemembered(false);
    setToken(null);
    setError('');
  };

  if (api !== null && token !== null) {
    return (
      <HostDashboard
        api={api}
        token={token}
        remembered={remembered}
        onRemember={(value) => {
          rememberHostToken(token, value);
          setRemembered(value);
        }}
        onSignOut={signOut}
      />
    );
  }

  return (
    <main className="roll-shell roll-shell--narrow">
      <div className="roll-brand"><img src={kinoRoll} alt="KINO Roll" /> · HOST</div>
      {/* The panel's own title band is the heading. This used to carry both a
          band reading PRIVATE DASHBOARD and an <h1> reading "Host dashboard"
          one line below it, which is the same thing said twice at two sizes. */}
      <Panel title="Host dashboard">
        <p>Paste your host link.</p>
        {/* A rejected token used to do nothing whatsoever: the button
            appeared to work and the page never moved or explained itself. */}
        <form onSubmit={(event: FormEvent<HTMLFormElement>) => {
          event.preventDefault();
          const form = new FormData(event.currentTarget);
          // The whole link or the bare token: a host has the link.
          const next = hostTokenFromInput(String(form.get('token') ?? ''));
          const keep = form.get('remember') === 'on';
          if (next !== null && storeHostToken(next)) {
            rememberHostToken(next, keep);
            setRemembered(keep);
            setError('');
            setToken(next);
            return;
          }
          setError('That is not a host link. Paste the whole link you saved when the roll was made.');
        }}>
          <div className="host-field">
            <label htmlFor="host-token">Host link</label>
            <input id="host-token" name="token" type="password" autoComplete="off" required />
            <p className="host-hint">The link you saved when the roll was made. Paste all of it.</p>
          </div>
          <p className="host-check">
            <label>
              <input id="host-remember" name="remember" type="checkbox" />
              Keep me signed in on this device
            </label>
          </p>
          <Button variant="primary" type="submit">Open dashboard</Button>
        </form>
        <p className="host-hint">
          Each roll has one host link. Nobody can issue a new one. Left unticked, closing this
          tab signs you out.
        </p>
        {error === '' ? null : <p className="roll-alert" role="alert">{error}</p>}
      </Panel>
    </main>
  );
}
