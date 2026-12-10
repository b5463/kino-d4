// Which Studio opens. Pure, so every way in can be tested without a page.
//
// The simple shell is the default: a person who plugs in a camera gets the
// photos, the shutter, the update and the Roll, in plain words. The full
// Studio (rail, inspector, every bench) is one deliberate step away:
// the Developer mode switch, which this browser remembers, or `?dev=1`.

export type ShellId = 'customer' | 'engineering' | 'service';

/** Where the Developer mode switch is kept. Its own key: main.tsx reads it before any store loads. */
export const SHELL_KEY = 'kino-studio-shell';

export function wantsService(pathname: string, search: string): boolean {
  const params = new URLSearchParams(search);
  if (params.has('service') || params.has('legacy')) return true;
  return /\/(service|legacy)\/?$/.test(pathname);
}

/** `?name`, `?name=1` and `?name=true` are on; `?name=0` and `?name=false` are off; absent is null. */
function flag(params: URLSearchParams, name: string): boolean | null {
  const value = params.get(name);
  if (value === null) return null;
  return !(value === '0' || value.toLowerCase() === 'false' || value.toLowerCase() === 'off');
}

/**
 * The shell for this address. The address wins over the remembered switch,
 * and it applies to this visit only: `?dev=1` opens the full Studio without
 * changing what the next plain visit opens.
 *
 * - `/service`, `?service=1` and the older `/legacy`, `?legacy=1`: Service.
 * - `?dev=1`: the full Studio. `?dev=0`: the simple shell.
 * - `?customer=1`: the simple shell (the address it had before it was the default).
 * - Otherwise the remembered switch, and with none, the simple shell.
 */
export function chooseShell(pathname: string, search: string, stored: string | null): ShellId {
  if (wantsService(pathname, search)) return 'service';
  const params = new URLSearchParams(search);
  const dev = flag(params, 'dev');
  if (dev !== null) return dev ? 'engineering' : 'customer';
  if (flag(params, 'customer') === true) return 'customer';
  return stored === 'engineering' ? 'engineering' : 'customer';
}

export function storedShell(): string | null {
  try {
    return localStorage.getItem(SHELL_KEY);
  } catch {
    return null;
  }
}

/** The address with the shell parameters taken off, so the remembered switch decides. */
export function withoutShellParams(href: string): string {
  const url = new URL(href);
  url.searchParams.delete('dev');
  url.searchParams.delete('customer');
  return url.toString();
}

/**
 * Turn Developer mode on or off and reload into that shell. A page load, not
 * a re-render: the two shells load different stylesheets into one document,
 * and the camera link is re-opened with one click on the other side.
 */
export function setDeveloperShell(on: boolean): void {
  try {
    localStorage.setItem(SHELL_KEY, on ? 'engineering' : 'customer');
  } catch {
    // Storage blocked: the address below still opens the right shell once.
    const url = new URL(withoutShellParams(window.location.href));
    url.searchParams.set('dev', on ? '1' : '0');
    window.location.assign(url.toString());
    return;
  }
  window.location.assign(withoutShellParams(window.location.href));
}
