// Which Twin relay `?twinWs=` may name.
//
// Studio opens a KDP session on whatever answers there: a relay on another
// host could feed it device state, files and firmware replies. So the
// parameter is a development tool only, and only for a relay on this machine.

/** The same rule Twin applies to its own `?ws=` (apps/twin wsBridge `allowedHost`). */
function allowedHost(host: string, pageHost: string): boolean {
  return host === 'localhost' || host === '127.0.0.1' || host === '[::1]' || (pageHost !== '' && host === pageHost);
}

/**
 * The relay URL named by `?twinWs=`, or null when there is none, the build is
 * not a dev build, or it names a host or scheme that is refused.
 */
export function twinRelayParam(search: string, env: { dev: boolean; pageHost: string }): string | null {
  if (!env.dev) return null;
  const given = new URLSearchParams(search).get('twinWs');
  if (given === null || given === '') return null;
  let parsed: URL;
  try {
    parsed = new URL(given);
  } catch {
    return null;
  }
  if (parsed.protocol !== 'ws:' && parsed.protocol !== 'wss:') return null;
  if (!allowedHost(parsed.hostname, env.pageHost)) {
    console.warn(`[studio] refusing twinWs "${given}": only localhost, 127.0.0.1, [::1] or this host`);
    return null;
  }
  return given;
}

/** `twinRelayParam` for the page Studio is running in. */
export function pageTwinRelayParam(): string | null {
  if (typeof window === 'undefined') return null;
  return twinRelayParam(window.location.search, { dev: import.meta.env.DEV, pageHost: window.location.hostname });
}
