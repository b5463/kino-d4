import { fileURLToPath } from 'node:url';
import { defineConfig } from 'vitest/config';
import react from '@vitejs/plugin-react';

/**
 * The Roll API's published dev provisioning token (apps/api/src/config.ts).
 * Defined for `vite dev` and Vitest only; a build gets null (roll/bridge.ts).
 */
const DEV_PROVISIONING_TOKEN = 'kino-dev-provisioning-token-do-not-use-in-production';

// Static deploy target: relative base so the bundle works from any path
// (file server subdirectory, GitHub Pages, USB stick) — same rationale as Studio.
export default defineConfig(({ command }) => ({
  base: './',
  plugins: [react()],
  define: {
    __KINO_DEV_PROVISIONING_TOKEN__: command === 'serve' ? JSON.stringify(DEV_PROVISIONING_TOKEN) : 'null',
  },
  server: {
    // Fixed port so docs and QR base URLs stay true across restarts:
    // roll-web 5173, twin 5174, studio 5175 (issue #86).
    port: 5174,
    // The body's shells are imported straight from the released CAD folder,
    // two levels above this app (scene/fieldBodyMeshes.ts). The dev server
    // already reaches the workspace root; Vitest's server defaults to the app
    // root alone and would deny them, so say the repository root here.
    fs: { allow: [fileURLToPath(new URL('../..', import.meta.url))] },
    // A bake (`npm run twin:ui:bake`) rewrites the firmware module in place.
    // Left to Vite, a change under public/ reloads the whole page — which
    // resets the simulator, drops Studio's link and empties the card, the
    // opposite of what someone iterating on ui.c wants. The SCREEN VIEW
    // watches the file itself and restarts only the screen.
    watch: { ignored: ['**/kino-ui.wasm'] },
    // Roll development bridge (issue #75): same-origin /api reaches the Roll
    // API. ws:false keeps SSE passthrough intact — same setup as roll-web.
    proxy: {
      '/api': { target: 'http://localhost:3000', changeOrigin: true, ws: false },
    },
  },
  preview: {
    port: 5174,
    // `vite preview` reads its own proxy config — without it the built Twin
    // loses /api and the Roll bridge 404s (issue #86).
    proxy: {
      '/api': { target: 'http://localhost:3000', changeOrigin: true, ws: false },
    },
  },
  // Workspace packages are TypeScript source ("main": "src/index.ts"); if the
  // dep optimizer prebundles them, edits in packages/* are served stale from
  // node_modules/.vite until a --force restart. Keep them out of the cache.
  optimizeDeps: {
    exclude: ['@kino/kdp', '@kino/schemas', '@kino/hardware-profiles', '@kino/test-fixtures', '@kino/simulator-engine', '@kino/three-assets'],
  },
  build: {
    target: 'es2022',
    sourcemap: true,
    // Three is intentionally a large engine; split it from R3F and use
    // a measured 700 kB ceiling for that one engine chunk instead of Vite's
    // generic 500 kB web-app default. The prior single chunk was 1.16 MB.
    chunkSizeWarningLimit: 700,
    rollupOptions: {
      output: {
        manualChunks(id) {
          if (!id.includes('node_modules')) return undefined;
          if (id.includes('/three/')) return 'three';
          if (id.includes('/@react-three/')) return 'react-three';
          return undefined;
        },
      },
    },
  },
  test: {
    environment: 'node',
    include: ['tests/**/*.test.ts'],
  },
}));
