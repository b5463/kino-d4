import { StrictMode } from 'react';
import { createRoot } from 'react-dom/client';
import { registerSW } from 'virtual:pwa-register';
import { App } from './App';
import { pointManifestAt, watchInstall } from './state/install';
import { launchPath, readLastRoll } from './state/lastRoll';
// The camera's two faces (firmware/UI_DIRECTION.md, Type): Oxanium for caps,
// Inter for sentences. Latin subsets and two weights each, ~66 kB in four
// files: a guest opens this on a phone at a party. The design-system sheets
// are not imported: their bevels and gradients are Studio's old language, and
// roll-web styles the few primitives it borrows (`.kino-button`, `.kino-panel`)
// itself.
import '@fontsource/oxanium/latin-600.css';
import '@fontsource/oxanium/latin-700.css';
import '@fontsource/inter/latin-400.css';
import '@fontsource/inter/latin-600.css';
import './theme.css';
import './launch.css';
import './roll.css';

// Before the first render: the install event can fire as soon as the page
// qualifies, and an installed app's launch is redirected before a route is read.
watchInstall();
const lastRoll = readLastRoll();
const launch = launchPath(window.location.pathname, window.location.search, lastRoll);
if (launch !== null) window.history.replaceState(null, '', launch);
// The landing page too: an install made from `/` still carries the roll.
if (lastRoll !== null) pointManifestAt(lastRoll.slug);

const rootElement = document.getElementById('root');
if (rootElement === null) throw new Error('#root element is missing from index.html');

createRoot(rootElement).render(
  <StrictMode>
    <App />
  </StrictMode>,
);

/**
 * The service worker installs a new build in the background, but the page
 * already open keeps running the old one until every tab of it is gone. A roll
 * left open on a phone all evening is exactly that tab, so a fix shipped
 * mid-party never reached the guests who needed it.
 *
 * `onNeedRefresh` fires when a new build is installed and waiting. It gets one
 * line and one button: nothing reloads under a guest's thumb until they say so.
 * This is not an install prompt — 03§5 forbids prompting install automatically,
 * and this app registers no `beforeinstallprompt` listener, so there is still
 * nowhere for one to come from. A future task can add an explicit "Install"
 * affordance that owns that listener and calls `event.prompt()` itself.
 */
const updateServiceWorker = registerSW({
  immediate: true,
  onNeedRefresh() {
    // Plain DOM rather than a React island: this has to work even when the bug
    // being fixed is in the app tree the new build replaces.
    if (document.querySelector('.k-update') !== null) return;
    // The display route is a television: nobody is there to press Reload, and
    // the bar sat across the QR code all night. It takes the new build itself.
    if (/\/display\/?$/.test(window.location.pathname)) {
      void updateServiceWorker(true);
      return;
    }

    const bar = document.createElement('div');
    bar.className = 'k-update';
    bar.setAttribute('role', 'status');

    const line = document.createElement('span');
    line.textContent = 'A newer version of this page is ready.';
    // "Later" used to be `--k-dim` on the plate: 1.84:1, a control a guest
    // could see was there and could not read. It is a real button and takes
    // the plate's real ink; the stylesheet gives it the recessed key.

    const reload = document.createElement('button');
    reload.type = 'button';
    reload.textContent = 'Reload';
    reload.addEventListener('click', () => {
      reload.disabled = true;
      // `true` tells the waiting worker to take over and reloads the page.
      void updateServiceWorker(true);
    });

    const dismiss = document.createElement('button');
    dismiss.type = 'button';
    dismiss.textContent = 'Later';
    dismiss.addEventListener('click', () => bar.remove());

    bar.append(line, reload, dismiss);
    document.body.append(bar);
  },
});
