import { readFileSync } from 'node:fs';
import { defineConfig } from 'vitest/config';
import react from '@vitejs/plugin-react';

// The shipped version comes from the manifest `npm run version:check` polices,
// not from a string typed into a component.
const { version } = JSON.parse(
  readFileSync(new URL('./package.json', import.meta.url), 'utf8'),
) as { version: string };

// Static deploy target: relative base so the bundle works from any path
// (file server subdirectory, GitHub Pages, USB stick).
export default defineConfig({
  base: './',
  plugins: [react()],
  define: {
    __APP_VERSION__: JSON.stringify(version),
  },
  server: {
    // Fixed port so docs stay true: roll-web 5173, twin 5174, studio 5175.
    // /api proxied like the other apps, so the Roll server panel works
    // against a local API with the default same-origin-style URL (issue #86).
    port: 5175,
    proxy: {
      '/api': { target: 'http://localhost:3000', changeOrigin: true, ws: false },
    },
  },
  preview: {
    port: 5175,
    proxy: {
      '/api': { target: 'http://localhost:3000', changeOrigin: true, ws: false },
    },
  },
  build: {
    target: 'es2022',
    sourcemap: true,
    rollupOptions: {
      output: {
        manualChunks(id) {
          if (!id.includes('node_modules')) return undefined;
          if (id.includes('/react/') || id.includes('/react-dom/') || id.includes('/zustand/')) return 'react';
          if (id.includes('/qrcode/')) return 'qrcode';
          if (id.includes('/zod/')) return 'schemas';
          // Left to the dynamic import that loads it (Gallery MP4 save):
          // in `vendor` it was downloaded at startup.
          if (id.includes('/mp4-muxer/')) return undefined;
          return 'vendor';
        },
      },
    },
  },
  test: {
    environment: 'node',
    // .tsx as well: a component that renders a measurement is tested by
    // rendering it (react-dom/server — no DOM, no extra dependency).
    include: ['tests/**/*.test.ts', 'tests/**/*.test.tsx'],
  },
});
