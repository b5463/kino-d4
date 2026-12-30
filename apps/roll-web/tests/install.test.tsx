// @vitest-environment jsdom

import { act } from 'react';
import { createRoot, type Root } from 'react-dom/client';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { InstallApp } from '../src/components/InstallApp';
import { COLUMN_BREAKPOINTS } from '../src/hooks/useColumnCount';
import { TILE_SIZES } from '../src/feed/tileSources';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { installState, pointManifestAt, rollManifestPath, watchInstall } from '../src/state/install';
import { launchPath } from '../src/state/lastRoll';

const reactTestGlobal = globalThis as typeof globalThis & { IS_REACT_ACT_ENVIRONMENT?: boolean };
reactTestGlobal.IS_REACT_ACT_ENVIRONMENT = true;

const IPHONE =
  'Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.0 Mobile/15E148 Safari/604.1';
const IPAD =
  'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.0 Safari/605.1.15';
const CHROME_IOS =
  'Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) CriOS/130.0 Mobile/15E148 Safari/604.1';
const FIREFOX = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:133.0) Gecko/20100101 Firefox/133.0';

const facts = { standalone: false, installed: false, hasPrompt: false, userAgent: FIREFOX, touchPoints: 0 };

describe('installState', () => {
  it('offers the button only once the browser has handed over its prompt', () => {
    expect(installState(facts)).toBe('none');
    expect(installState({ ...facts, hasPrompt: true })).toBe('available');
  });

  it('offers nothing in an installed app, prompt or not', () => {
    expect(installState({ ...facts, hasPrompt: true, standalone: true })).toBe('installed');
    expect(installState({ ...facts, hasPrompt: true, installed: true })).toBe('installed');
    expect(installState({ ...facts, userAgent: IPHONE, standalone: true })).toBe('installed');
  });

  it('gives Safari on an iPhone or iPad the instruction instead', () => {
    expect(installState({ ...facts, userAgent: IPHONE, touchPoints: 5 })).toBe('ios');
    expect(installState({ ...facts, userAgent: IPAD, touchPoints: 5 })).toBe('ios');
  });

  it('does not mistake a Mac for an iPad, or Chrome on iOS for Safari', () => {
    expect(installState({ ...facts, userAgent: IPAD, touchPoints: 0 })).toBe('none');
    expect(installState({ ...facts, userAgent: CHROME_IOS, touchPoints: 5 })).toBe('none');
  });
});

describe('launchPath', () => {
  const last = { slug: 'ABC23D', title: 'Party' };

  it('sends an installed launch to the roll last opened', () => {
    expect(launchPath('/', '?source=pwa', last)).toBe('/r/ABC23D');
  });

  it('leaves the landing page alone when it was asked for by hand', () => {
    expect(launchPath('/', '', last)).toBeNull();
    expect(launchPath('/', '?source=pwa', null)).toBeNull();
    expect(launchPath('/host', '?source=pwa', last)).toBeNull();
  });

  it('leaves an iPhone install on the roll it was made from, until another is opened', () => {
    // Fresh home-screen storage: nothing remembered, the URL is the roll.
    expect(launchPath('/r/ABC23D', '?source=pwa', null)).toBeNull();
    expect(launchPath('/r/ABC23D', '?source=pwa', last)).toBeNull();
    // A roll scanned in the app since then wins over the installed one.
    expect(launchPath('/r/XYZ789', '?source=pwa', last)).toBe('/r/ABC23D');
    // A capture or the display page is never a launch URL; they are left alone.
    expect(launchPath('/r/XYZ789/display', '?source=pwa', last)).toBeNull();
    expect(launchPath('/r/XYZ789', '', last)).toBeNull();
  });
});

describe('the per-roll manifest', () => {
  const realAgent = navigator.userAgent;
  const agent = (value: string, touchPoints: number): void => {
    Object.defineProperty(navigator, 'userAgent', { value, configurable: true });
    Object.defineProperty(navigator, 'maxTouchPoints', { value: touchPoints, configurable: true });
  };
  let link: HTMLLinkElement;

  beforeEach(() => {
    link = document.createElement('link');
    link.rel = 'manifest';
    link.setAttribute('href', '/manifest.webmanifest');
    document.head.append(link);
  });

  afterEach(() => {
    link.remove();
    agent(realAgent, 0);
  });

  it('is a path only for a real roll code', () => {
    expect(rollManifestPath('ABC23D')).toBe('/m/ABC23D.webmanifest');
    expect(rollManifestPath('abc23d')).toBeNull();
    expect(rollManifestPath('../../x')).toBeNull();
  });

  it('replaces the manifest link in Safari on iOS and nowhere else', () => {
    agent(FIREFOX, 0);
    pointManifestAt('ABC23D');
    expect(link.getAttribute('href')).toBe('/manifest.webmanifest');

    agent(CHROME_IOS, 5);
    pointManifestAt('ABC23D');
    expect(link.getAttribute('href')).toBe('/manifest.webmanifest');

    agent(IPHONE, 5);
    pointManifestAt('not a code');
    expect(link.getAttribute('href')).toBe('/manifest.webmanifest');
    pointManifestAt('ABC23D');
    expect(link.getAttribute('href')).toBe('/m/ABC23D.webmanifest');
  });

  it('is served only for the slug alphabet the app accepts', () => {
    // The server cuts the code out of the path into a JSON string, so its
    // matcher is the only thing between a request and that string.
    const caddy = readFileSync(resolve(process.cwd(), '../../infra/Caddyfile.web'), 'utf8');
    expect(caddy).toContain('path_regexp ^/m/[23456789A-HJKMNP-Z]{6}\\.webmanifest$');
    expect(caddy).toContain('rewrite * /roll-manifest.json');
  });
});

describe('InstallApp', () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeEach(() => {
    container = document.createElement('div');
    document.body.append(container);
    root = createRoot(container);
  });

  afterEach(() => {
    act(() => root.unmount());
    container.remove();
  });

  it('draws nothing until the browser offers, and prompts only on a press', async () => {
    watchInstall();
    act(() => root.render(<InstallApp />));
    expect(container.textContent).toBe('');

    const prompt = vi.fn(() => Promise.resolve());
    const offer = Object.assign(new Event('beforeinstallprompt', { cancelable: true }), {
      prompt,
      userChoice: Promise.resolve({ outcome: 'accepted' as const }),
    });
    act(() => {
      window.dispatchEvent(offer);
    });
    // Held, so the browser shows no banner of its own.
    expect(offer.defaultPrevented).toBe(true);
    expect(prompt).not.toHaveBeenCalled();

    const button = container.querySelector('button');
    expect(button?.textContent).toBe('Install KINO Roll');
    await act(async () => {
      button?.click();
      await Promise.resolve();
    });
    expect(prompt).toHaveBeenCalledTimes(1);
    // One event answers one prompt: the button goes with it.
    expect(container.querySelector('button')).toBeNull();
  });
});

describe('wide screens', () => {
  it('keeps the tile `sizes` in step with the column breakpoints', () => {
    for (const [query, columns] of COLUMN_BREAKPOINTS) {
      expect(TILE_SIZES).toContain(query);
      const slot = TILE_SIZES.split(',')
        .map((part) => part.trim())
        .find((part) => part.startsWith(query));
      const vw = Number(/(\d+)vw/.exec(slot ?? '')?.[1]);
      // A tile is a column: 100 / columns, to the whole number above.
      expect(vw).toBeGreaterThanOrEqual(Math.floor(100 / columns));
      expect(vw).toBeLessThanOrEqual(Math.ceil(100 / columns) + 1);
    }
  });

  it('never lets a tile pass about 640 px on a 2560 or 3840 px monitor', () => {
    const columnsAt = (width: number): number =>
      COLUMN_BREAKPOINTS.find(([query]) => width >= Number(/(\d+)px/.exec(query)?.[1]))?.[1] ?? 1;
    expect(columnsAt(1920)).toBe(4);
    expect(columnsAt(2560)).toBe(6);
    expect(columnsAt(3840)).toBe(8);
    expect(2560 / columnsAt(2560)).toBeLessThan(640);
    expect(3840 / columnsAt(3840)).toBeLessThan(640);
  });
});
