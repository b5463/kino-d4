/**
 * The roll last opened on this phone, so the landing page can offer a way
 * back. localStorage may be absent or throw (private mode, blocked storage);
 * every access is guarded and a failure means "nothing remembered".
 */
import { pointManifestAt } from './install';

const KEY = 'kino-roll:last';

export interface LastRoll {
  slug: string;
  title: string;
}

export function rememberRoll(slug: string, title: string): void {
  try {
    window.localStorage.setItem(KEY, JSON.stringify({ slug, title }));
  } catch {
    // Storage unavailable; the landing page simply has no way back to offer.
  }
  // An iPhone's home-screen app starts with empty storage, so the roll has to
  // ride in the manifest the install is made from (#334).
  pointManifestAt(slug);
}

/**
 * Where an installed app should open, or null to stay put.
 *
 * The manifest's `start_url` is `/?source=pwa`: one URL for every install, as
 * a manifest has to have. An installed app that opened on "Open a roll" every
 * time made the guest type the code of the roll they installed it from, so a
 * launch goes to the roll last opened. Only a launch: `/` typed or linked to
 * is still the landing page, which is how a guest changes rolls.
 *
 * An iPhone install made from a roll starts at `/r/<CODE>?source=pwa` (#334):
 * iOS gives the home-screen app its own storage, so the code is in the URL the
 * install keeps. With nothing remembered that launch stays where it is; a roll
 * opened in the app since then wins over the one it was installed from.
 */
export function launchPath(pathname: string, search: string, last: LastRoll | null): string | null {
  if (last === null) return null;
  if (new URLSearchParams(search).get('source') !== 'pwa') return null;
  const target = `/r/${encodeURIComponent(last.slug)}`;
  if (pathname === '/') return target;
  const installedFrom = /^\/r\/([^/]+)\/?$/.exec(pathname)?.[1];
  if (installedFrom === undefined || installedFrom === encodeURIComponent(last.slug)) return null;
  return target;
}

export function readLastRoll(): LastRoll | null {
  try {
    const raw = window.localStorage.getItem(KEY);
    if (raw === null) return null;
    const parsed: unknown = JSON.parse(raw);
    if (typeof parsed !== 'object' || parsed === null) return null;
    const { slug, title } = parsed as { slug?: unknown; title?: unknown };
    if (typeof slug !== 'string' || slug === '') return null;
    return { slug, title: typeof title === 'string' ? title : '' };
  } catch {
    return null;
  }
}
