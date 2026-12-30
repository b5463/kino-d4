import { useEffect, useState } from 'react';
import { isRollCode } from './rollCode';

/**
 * Installing the app, on the guest's own press (03§5: never prompted).
 *
 * Chrome, Edge and Android fire `beforeinstallprompt` once the page qualifies.
 * This module takes that event at startup and keeps it, which also stops
 * Android's own banner: the browser asks nobody until `install()` is called
 * from a button. iOS has no such event and no API at all, so there the app
 * can only say where Add to Home Screen is.
 */
export type InstallState = 'available' | 'ios' | 'installed' | 'none';

/** The part of `BeforeInstallPromptEvent` this uses; it is in no lib.dom yet. */
interface InstallPromptEvent extends Event {
  prompt(): Promise<void>;
  readonly userChoice: Promise<{ outcome: 'accepted' | 'dismissed' }>;
}

let held: InstallPromptEvent | null = null;
let installed = false;
const listeners = new Set<() => void>();

function changed(): void {
  for (const listener of listeners) listener();
}

/** What the facts add up to. Pure, so the rule is tested without a browser. */
export function installState(facts: {
  standalone: boolean;
  installed: boolean;
  hasPrompt: boolean;
  userAgent: string;
  touchPoints: number;
}): InstallState {
  if (facts.standalone || facts.installed) return 'installed';
  if (facts.hasPrompt) return 'available';
  // An iPad says "Macintosh" since iPadOS 13; a Mac has no touch points.
  const ios =
    /iPhone|iPad|iPod/.test(facts.userAgent) ||
    (/Macintosh/.test(facts.userAgent) && facts.touchPoints > 1);
  // Chrome and Firefox on iOS cannot add to the home screen from a page.
  if (ios && !/CriOS|FxiOS|EdgiOS/.test(facts.userAgent)) return 'ios';
  return 'none';
}

function standalone(): boolean {
  if (typeof window.matchMedia === 'function' && window.matchMedia('(display-mode: standalone)').matches) {
    return true;
  }
  // iOS's own flag for a page opened from the home screen.
  return (navigator as Navigator & { standalone?: boolean }).standalone === true;
}

function current(): InstallState {
  return installState({
    standalone: standalone(),
    installed,
    hasPrompt: held !== null,
    userAgent: navigator.userAgent,
    touchPoints: navigator.maxTouchPoints,
  });
}

/**
 * The manifest an install of `slug` is made from: `/m/<CODE>.webmanifest`, the
 * built manifest with `start_url` set to that roll (infra/Caddyfile.web).
 */
export function rollManifestPath(slug: string): string | null {
  return isRollCode(slug) ? `/m/${slug}.webmanifest` : null;
}

/**
 * Points the page's manifest at `slug`, in Safari on iOS only.
 *
 * Add to Home Screen reads the manifest link as it stands at that moment and
 * keeps its `start_url`. Everywhere else the installed app shares the
 * browser's storage, the remembered roll is enough, and the one manifest stays.
 */
export function pointManifestAt(slug: string): void {
  if (typeof document === 'undefined' || current() !== 'ios') return;
  const href = rollManifestPath(slug);
  const link = document.head.querySelector<HTMLLinkElement>('link[rel="manifest"]');
  if (href === null || link === null) return;
  link.href = href;
}

/** Call once at startup, before the first render. */
export function watchInstall(): void {
  window.addEventListener('beforeinstallprompt', (event) => {
    event.preventDefault();
    held = event as InstallPromptEvent;
    changed();
  });
  window.addEventListener('appinstalled', () => {
    held = null;
    installed = true;
    changed();
  });
}

/** The browser's install dialog. True when the guest accepted it. */
export async function install(): Promise<boolean> {
  const event = held;
  if (event === null) return false;
  // One event answers one prompt; the browser fires another if it is declined.
  held = null;
  await event.prompt();
  const { outcome } = await event.userChoice;
  changed();
  return outcome === 'accepted';
}

export function useInstallState(): InstallState {
  const [state, setState] = useState<InstallState>(current);
  useEffect(() => {
    const listener = (): void => setState(current());
    listeners.add(listener);
    listener();
    return () => {
      listeners.delete(listener);
    };
  }, []);
  return state;
}
