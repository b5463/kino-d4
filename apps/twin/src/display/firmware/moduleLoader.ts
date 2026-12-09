// Fetching and compiling kino-ui.wasm, which sits beside this file.

import { moduleHash } from '../moduleHash';

export interface Compiled {
  module: WebAssembly.Module;
  /** Where the bytes came from — the place a rebuilt bake will land too. */
  url: URL;
  /** Fingerprint of the bytes (moduleHash), so a rebuild is recognisable. */
  hash: string;
  /** When the bytes were fetched, epoch ms. */
  loadedAt: number;
}

/** What the screen is running, for anyone who shows it. */
export interface FirmwareUiLoaded {
  url: string;
  hash: string;
  loadedAt: number;
}

/** Where the module is. One build, bundled with the app. */
function moduleUrl(): URL {
  return new URL('./kino-ui.wasm', import.meta.url);
}

/**
 * The bytes at `url`, or null when nothing is there. Always straight from the
 * server: a bake overwrites the file in place, and a cached copy would show
 * the build before the one just made.
 */
export async function fetchModuleBytes(url: URL): Promise<ArrayBuffer | null> {
  try {
    const response = await fetch(url, { cache: 'no-store' });
    if (!response.ok) return null;
    return await response.arrayBuffer();
  } catch {
    return null;
  }
}

export async function compileFrom(url: URL): Promise<Compiled | null> {
  const bytes = await fetchModuleBytes(url);
  if (!bytes) return null;
  try {
    const module = await WebAssembly.compile(bytes);
    return { module, url, hash: moduleHash(bytes), loadedAt: Date.now() };
  } catch {
    return null; // not a module (a stale HTML 404 page, a half-written bake)
  }
}

export async function compileModule(): Promise<Compiled | null> {
  if (typeof WebAssembly === 'undefined' || typeof fetch === 'undefined') return null;
  return compileFrom(moduleUrl());
}
