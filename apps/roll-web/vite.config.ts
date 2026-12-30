import { defineConfig } from 'vitest/config';
import react from '@vitejs/plugin-react';
import { VitePWA } from 'vite-plugin-pwa';
import type { Plugin } from 'vite';

/**
 * The manifest an iPhone install of one roll is made from (#334).
 *
 * iOS gives a home-screen app its own storage, so the roll remembered in
 * Safari is gone when the app first opens. Add to Home Screen keeps the
 * manifest's `start_url`, so on iOS a roll page points its manifest link at
 * `/m/<CODE>.webmanifest` (`pointManifestAt`). The web server answers that from
 * this file (infra/Caddyfile.web): the built manifest, with the roll's code
 * written into `start_url` by a Caddy template. The six characters are cut from
 * a path the server has already matched against the slug alphabet.
 *
 * Made from the manifest `vite-plugin-pwa` has just emitted, so the two cannot
 * drift. `id` stays `/`: it is the same app whichever roll it starts on.
 */
export const ROLL_MANIFEST_FILE = 'roll-manifest.json';
export const ROLL_MANIFEST_START = '/r/{{substr 3 9 .OriginalReq.URL.Path}}?source=pwa';

function rollManifest(): Plugin {
  return {
    name: 'kino-roll-manifest',
    apply: 'build',
    enforce: 'post',
    generateBundle(_options, bundle) {
      const built = bundle['manifest.webmanifest'];
      if (built === undefined || built.type !== 'asset') {
        this.error('manifest.webmanifest is not in the bundle; the per-roll manifest is made from it');
      }
      const manifest = JSON.parse(String(built.source)) as Record<string, unknown>;
      this.emitFile({
        type: 'asset',
        fileName: ROLL_MANIFEST_FILE,
        source: JSON.stringify({ ...manifest, start_url: ROLL_MANIFEST_START }),
      });
    },
  };
}

/**
 * PWA shape, per the Task 26 brief:
 *   - app shell precached (`globPatterns`, the default `injectManifest`-free
 *     `generateSW` strategy already does this for the built assets);
 *   - `/api/*` reads go network-first — a guest at a party with patchy signal
 *     should see today's data the instant the network answers, and only fall
 *     back to a cache when it does not, never the reverse;
 *   - `/api/assets/*` content is cache-first — a photo a guest already
 *     opened should stay a photo, not a refetch, and the API already sets a
 *     short `private` cache-control (`ASSET_CACHE_CONTROL`) that this runtime
 *     cache entry is layered on top of, not a replacement for;
 *   - `registerType: 'prompt'` (not `'autoUpdate'`) plus no `beforeinstallprompt`
 *     listener anywhere in this app is what makes 03§5's "never prompt to
 *     install automatically" true — there is no code path that calls
 *     `event.prompt()` on its own.
 */
export default defineConfig({
  // NOT './': this app is served at fixed, deep, absolute routes
  // (`/r/:slug`, `/r/:slug/c/:captureId`, `/host`) by one host — it is the
  // opposite of Studio's static-bundle-from-anywhere deployment, which is
  // what `base: './'` is for. A relative base makes every asset path resolve
  // against the *route's* directory instead of the site root, so anything
  // one level deep 404s. Confirmed by building both ways and diffing
  // `dist/index.html`.
  base: '/',
  plugins: [
    react(),
    VitePWA({
      registerType: 'prompt',
      injectRegister: false,
      manifest: {
        name: 'KINO Roll',
        short_name: 'KINO Roll',
        description: 'Guest gallery for a KINO Roll',
        // The install splash and the task-switcher card: the camera's page
        // blue, `--k-ground` in src/theme.css (K_GROUND). The splash and the
        // page it becomes are the same surface.
        theme_color: '#1a22e0',
        background_color: '#1a22e0',
        display: 'standalone',
        // A browser with no standalone mode still drops the address bar.
        display_override: ['standalone', 'minimal-ui'],
        // One identity whatever start_url becomes: without `id` the browser
        // derives it from start_url, and changing that orphans every install.
        id: '/',
        scope: '/',
        // One URL for every install, as a manifest must have. `source=pwa`
        // marks a launch, and main.tsx sends a launch to the roll last opened
        // (`launchPath`); with none remembered it is the landing page. Until
        // 0.9 a launch was always "enter a roll code", which made a guest
        // retype the code of the roll they had installed the app from (#322).
        start_url: '/?source=pwa',
        orientation: 'any',
        categories: ['photo', 'social'],
        // The D4 badge from the KINO wordmark, the page blue on the acid launch
        // colour (`--k-launch`, #334; white on a dull blue until then). The
        // "kino" word was the other candidate and lost on measurement: at
        // 5.8:1 it is an unreadable smear in a 48px launcher tile, while the
        // badge stays legible down to about 32px. Art sits inside the middle
        // 78%, so the same file serves `maskable` launchers that cut the tile
        // to a circle or squircle.
        icons: [
          // One entry a purpose: Chrome warns on a combined "any maskable".
          { src: '/icon-192-acid.png', sizes: '192x192', type: 'image/png', purpose: 'any' },
          { src: '/icon-512-acid.png', sizes: '512x512', type: 'image/png', purpose: 'any' },
          { src: '/icon-192-acid.png', sizes: '192x192', type: 'image/png', purpose: 'maskable' },
          { src: '/icon-512-acid.png', sizes: '512x512', type: 'image/png', purpose: 'maskable' },
        ],
        // Chrome's richer install dialog wants one of each form factor.
        screenshots: [
          {
            src: '/screenshots/roll-narrow.png',
            sizes: '780x1688',
            type: 'image/png',
            form_factor: 'narrow',
            label: 'A roll on a phone',
          },
          {
            src: '/screenshots/roll-wide.png',
            sizes: '1920x1080',
            type: 'image/png',
            form_factor: 'wide',
            label: 'A roll on a monitor',
          },
        ],
      },
      workbox: {
        // `woff2` is in the list because the Oxanium and Inter subsets are
        // part of the app SHELL, not content: every line of guest chrome is
        // set in them. Precached they arrive with the build; left out they
        // were fetched at runtime, so the first offline paint fell back to
        // system-ui and the interface changed shape. ~66 kB for the four.
        globPatterns: ['**/*.{js,css,html,svg,png,ico,woff2}'],
        /**
         * Three files in that glob are never rendered on a roll visit, and a
         * roll visit is the only visit that matters at a party.
         *
         *  - `icon-512-acid.png` and `icon-apple-touch-acid.png` are launcher art. A
         *    browser fetches them when the guest INSTALLS the app or adds it to
         *    a home screen, which is a deliberate act with a network behind it;
         *    `icon-192-acid.png` stays precached because it is the one the manifest
         *    is most often read for.
         *  - `kino-roll-light-*.png` is the light wordmark, used by the PIN
         *    gate and the landing page only. A PIN roll fetches it on demand,
         *    once, and every other roll never asks for it at all.
         *
         * That is ~65 kB off the install a guest pays for before they see a
         * photograph. The dark wordmark, the fonts, the CSS and the JS stay:
         * those ARE the roll.
         */
        globIgnores: [
          '**/icon-512-acid.png',
          '**/screenshots/**',
          '**/icon-apple-touch-acid.png',
          '**/assets/kino-roll-light-*.png',
        ],
        navigateFallbackDenylist: [/^\/api\//],
        runtimeCaching: [
          {
            // Everything under /api/ EXCEPT asset bytes and the SSE stream:
            // roll/capture reads, the PIN exchange. The `/events` exclusion
            // is load-bearing, not defensive — `GET /api/rolls/:slug/events`
            // otherwise matches all three clauses below it and the Workbox
            // SW fetch handler DOES see EventSource requests. Caching a
            // `text/event-stream` body that by design never ends means an
            // unbounded, ever-growing Cache Storage entry for the whole
            // visit, and a stale one played back offline would feed a
            // *different*, sourceless EventSource before the real
            // reconnect. Never intercept it at all.
            urlPattern: ({ url, request }) =>
              url.pathname.startsWith('/api/') &&
              !url.pathname.startsWith('/api/assets/') &&
              !url.pathname.endsWith('/events') &&
              request.method === 'GET',
            handler: 'NetworkFirst',
            options: {
              cacheName: 'kino-roll-api',
              networkTimeoutSeconds: 5,
            },
          },
          {
            urlPattern: ({ url }) => url.pathname.startsWith('/api/assets/'),
            handler: 'CacheFirst',
            options: {
              cacheName: 'kino-roll-assets',
              expiration: {
                maxEntries: 500,
                // A host can hide or delete a capture (03§11: "immediate
                // guest removal"), and cache-first alone would keep serving
                // it from any device that already opened it, forever. This
                // bound is a backstop, not the real fix — Tasks 28/29 own
                // the real one: evict the specific asset ids from
                // `kino-roll-assets` on `capture.hidden` / `capture.deleted`
                // (delivered over `rollApi.events()`) rather than waiting on
                // this to expire.
                maxAgeSeconds: 60 * 60 * 24,
              },
            },
          },
        ],
      },
    }),
    rollManifest(),
  ],
  server: {
    // Fixed port so docs, PUBLIC_BASE_URL and QR base URLs stay true across
    // restarts: roll-web 5173, studio 5175 (issue #86).
    port: 5173,
    proxy: {
      // Without this, `npm run dev` serves the SPA on Vite's own port with
      // no API behind it, and every `RollApi` call — which defaults to
      // same-origin — 404s on Vite's HTML fallback instead of reaching
      // `apps/api`. Tasks 27-31 all hit this on their first `npm run dev`.
      '/api': {
        target: 'http://localhost:3000',
        changeOrigin: true,
        // The SSE stream is a long-lived response; without this Vite's dev
        // proxy can time it out like an ordinary slow request.
        ws: false,
      },
    },
  },
  preview: {
    port: 5173,
    // `vite preview` reads its own proxy config (issue #86).
    proxy: {
      '/api': { target: 'http://localhost:3000', changeOrigin: true, ws: false },
    },
  },
  build: {
    target: 'es2022',
    sourcemap: true,
  },
  test: {
    environment: 'node',
    include: ['tests/**/*.test.ts', 'tests/**/*.test.tsx'],
    /*
     * A fixed zone, because shortDate() renders in the LOCAL one.
     *
     * That is the right behaviour - a guest at a party wants the date their
     * own phone says, not UTC - but it makes any test that pins an absolute
     * instant depend on where the machine running it happens to be. One did:
     * `2026-08-14T22:30:00.000Z` is the 14th in UTC and the 15th anywhere
     * east of UTC+1:30, so `pinGate` passed in Bratislava and failed on a CI
     * runner for six weeks while the suite was red for other reasons and
     * nobody read it.
     *
     * UTC rather than a product zone: it is what the runners already use, so
     * a failure here reproduces on a developer machine without argument.
     */
    env: { TZ: 'UTC' },
  },
});
