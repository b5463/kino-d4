import { ApiError } from './client';
import { hostRequest, type HostSessionView } from './hostClient';

/**
 * How a browser becomes, and stops being, a roll's host.
 *
 * A host link is `https://site/host#token=hrt_…`. The token is read out of the
 * fragment once, sent once as a bearer to `POST /api/host/session`, and dropped:
 * the answer sets an httpOnly cookie and every later request rides that. Script
 * on this page cannot read the cookie, so a script that should not be here
 * cannot carry the credential away.
 *
 * Up to roll-web 0.6.0 the token itself was kept in `sessionStorage`, and in
 * `localStorage` for "keep me signed in". `takeHostToken` still reads those
 * keys, once, so a host who was signed in before the change stays signed in,
 * and removes them.
 */

/** Where 0.6.0 and earlier kept the token. Read once, then removed. */
export const LEGACY_HOST_TOKEN_KEY = 'kino.hostToken';

const HOST_TOKEN_PATTERN = /^hrt_[A-Za-z0-9_-]+$/;

type ReadWriteStorage = Pick<Storage, 'getItem' | 'removeItem'>;

/** Storage that is missing (a locked-down browser) must not take the page down. */
function safeStorage(pick: () => Storage): ReadWriteStorage {
  try {
    return pick();
  } catch {
    return { getItem: () => null, removeItem: () => undefined };
  }
}

export interface TakenHostToken {
  token: string;
  /** What to ask the server for: a thirty-day cookie, or one for this browser session. */
  keepSignedIn: boolean;
}

/**
 * The token this page load arrived with, if any, taken out of where it was.
 *
 * From the link's fragment: stripped from the address bar and history before
 * anything else runs. From the old stores: removed from both. Either way no
 * copy is left where script can read it after this returns.
 */
export function takeHostToken(
  location: Pick<Location, 'hash' | 'pathname' | 'search'> = window.location,
  history: Pick<History, 'replaceState'> = window.history,
  session: ReadWriteStorage = safeStorage(() => window.sessionStorage),
  local: ReadWriteStorage = safeStorage(() => window.localStorage),
): TakenHostToken | null {
  const params = new URLSearchParams(location.hash.startsWith('#') ? location.hash.slice(1) : '');
  const fromHash = params.get('token');
  const fromSession = session.getItem(LEGACY_HOST_TOKEN_KEY);
  const fromLocal = local.getItem(LEGACY_HOST_TOKEN_KEY);
  session.removeItem(LEGACY_HOST_TOKEN_KEY);
  local.removeItem(LEGACY_HOST_TOKEN_KEY);

  if (fromHash !== null && HOST_TOKEN_PATTERN.test(fromHash)) {
    history.replaceState(null, '', `${location.pathname}${location.search}`);
    // A fresh link is the host's own device far more often than not.
    return { token: fromHash, keepSignedIn: true };
  }
  // An old "keep me signed in" stays kept; an old tab-only sign-in stays tab-only.
  if (fromLocal !== null && HOST_TOKEN_PATTERN.test(fromLocal)) {
    return { token: fromLocal, keepSignedIn: true };
  }
  if (fromSession !== null && HOST_TOKEN_PATTERN.test(fromSession)) {
    return { token: fromSession, keepSignedIn: false };
  }
  return null;
}

/**
 * The token out of what a host pasted: the bare token, or the whole host link
 * (`https://site/host#token=hrt_…`). A host has the link, not the token.
 */
export function hostTokenFromInput(input: string): string | null {
  const text = input.trim();
  if (HOST_TOKEN_PATTERN.test(text)) return text;
  const hash = text.indexOf('#');
  if (hash === -1) return null;
  const token = new URLSearchParams(text.slice(hash + 1)).get('token');
  return token !== null && HOST_TOKEN_PATTERN.test(token) ? token : null;
}

/** The whole host link for a token this page was just handed. */
export function hostLinkUrl(token: string, origin: string = window.location.origin): string {
  return `${origin}/host#token=${token}`;
}

/** Trades a host link's token for the session cookie. The one request that carries the token. */
export function signInHost(
  token: string,
  keepSignedIn: boolean,
  baseUrl = '',
): Promise<HostSessionView> {
  return hostRequest<HostSessionView>(`${baseUrl}/api/host/session`, {
    method: 'POST',
    headers: { authorization: `Bearer ${token}`, 'content-type': 'application/json' },
    body: JSON.stringify({ keepSignedIn }),
  });
}

/** The roll this browser is signed in to, or null when it is not signed in. */
export async function readHostSession(baseUrl = ''): Promise<HostSessionView | null> {
  try {
    return await hostRequest<HostSessionView>(`${baseUrl}/api/host/session`);
  } catch (caught) {
    if (caught instanceof ApiError && (caught.status === 401 || caught.status === 403)) return null;
    throw caught;
  }
}

/** Sign out on this browser. The host link itself keeps working. */
export async function signOutHost(baseUrl = ''): Promise<void> {
  await hostRequest<undefined>(`${baseUrl}/api/host/session`, { method: 'DELETE' });
}

/** What `POST /api/host/rolls` answers. The only response that carries a new roll's host link. */
export interface CreatedRoll {
  rollId: string;
  slug: string;
  guestUrl: string;
  hostToken: string;
  hostUrl: string;
}

/** Starts a roll. Open to anyone who can reach the server, six a minute per address. */
export function createHostRoll(
  input: { title: string; pin?: string },
  baseUrl = '',
): Promise<CreatedRoll> {
  return hostRequest<CreatedRoll>(`${baseUrl}/api/host/rolls`, {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify(input),
  });
}

/** Everything the `/host` pages need from this module, so a test can replace it. */
export interface HostGate {
  take(): TakenHostToken | null;
  signIn(token: string, keepSignedIn: boolean): Promise<HostSessionView>;
  read(): Promise<HostSessionView | null>;
  signOut(): Promise<void>;
  createRoll(input: { title: string; pin?: string }): Promise<CreatedRoll>;
}

export const browserHostGate: HostGate = {
  take: () => takeHostToken(),
  signIn: (token, keepSignedIn) => signInHost(token, keepSignedIn),
  read: () => readHostSession(),
  signOut: () => signOutHost(),
  createRoll: (input) => createHostRoll(input),
};
