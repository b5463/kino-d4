#!/usr/bin/env node
// Build KINO Twin's device screen - the P4 firmware's ui.c as WebAssembly -
// and place it where the Twin loads it.
//
//   npm run twin:ui:bake            build firmware/p4/twin_ui/kino-ui.wasm and
//                                   copy it to apps/twin/src/display/firmware/
//   npm run twin:ui:check           rebuild in firmware/p4/twin_ui (ignored
//                                   build output) and compare with the
//                                   committed artifact; fail on drift
//
// One artifact. There used to be a second, built with private Windows 98
// shell artwork for the menu tiles; the interface has no baked artwork left
// in it, so there is nothing to keep out of the public build.
//
// The toolchain is wasi-sdk, pinned here by version and digest the way the
// firmware pins espressif/idf. Set WASI_SDK to an unpacked root, or let this
// script fetch the pinned release into .cache/ (gitignored) on first use.
import { createHash } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import { existsSync, readFileSync, mkdirSync, copyFileSync, rmSync } from 'node:fs';
import { join, resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const SRC = join(root, 'firmware', 'p4', 'twin_ui');
const OUT = join(root, 'apps', 'twin', 'src', 'display', 'firmware', 'kino-ui.wasm');

// wasi-sdk 34.0. Each digest is the SHA-256 GitHub records for the release
// asset (`gh api repos/WebAssembly/wasi-sdk/releases/tags/wasi-sdk-34`,
// assets[].digest). A new version needs four new digests.
const WASI_SDK_VERSION = '34';
const WASI_SDK_ASSETS = {
  'darwin-arm64': { name: 'wasi-sdk-34.0-arm64-macos.tar.gz', sha256: '9c59398106b417f8f14913380fdf0097a8cc0ff4af9eb3ce0065a859e88d49e9' },
  'darwin-x64': { name: 'wasi-sdk-34.0-x86_64-macos.tar.gz', sha256: '87d27fa8adc68dee59bfbf2e22a6d34ef717c34d6bf1d8af2a56fc929d9ce0eb' },
  'linux-x64': { name: 'wasi-sdk-34.0-x86_64-linux.tar.gz', sha256: 'b761e3a0721dbae9c09a0059e5fdb2bf917d1b4a8a7b430fb3b5aafb0984b2c4' },
  'linux-arm64': { name: 'wasi-sdk-34.0-arm64-linux.tar.gz', sha256: 'f7e243dff54d60bcc576e94d6166b69f410f2500ae4a9ceef34315be10e77971' },
};

const args = new Set(process.argv.slice(2));
const check = args.has('--check');

function sha256(path) {
  return createHash('sha256').update(readFileSync(path)).digest('hex');
}

function findWasiSdk() {
  if (process.env.WASI_SDK) {
    if (!existsSync(join(process.env.WASI_SDK, 'bin', 'clang'))) {
      throw new Error(`WASI_SDK=${process.env.WASI_SDK} has no bin/clang`);
    }
    return process.env.WASI_SDK;
  }
  const key = `${process.platform}-${process.arch}`;
  const asset = WASI_SDK_ASSETS[key];
  if (!asset) throw new Error(`no pinned wasi-sdk for ${key}; set WASI_SDK to an unpacked release`);
  // Checked before the download: an entry without a digest would be run unverified.
  if (!asset.sha256) throw new Error(`${asset.name} has no pinned sha256 in scripts/bake-twin-ui.mjs`);
  const cache = join(root, '.cache', 'wasi-sdk');
  const dir = join(cache, asset.name.replace(/\.tar\.gz$/, ''));
  if (existsSync(join(dir, 'bin', 'clang'))) return dir;
  mkdirSync(cache, { recursive: true });
  const url = `https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-${WASI_SDK_VERSION}/${asset.name}`;
  console.log(`[twin-ui] fetching ${url}`);
  const tar = join(cache, asset.name);
  // -f: without it an HTTP error page is saved as the tarball and curl exits 0.
  const curl = spawnSync('curl', ['-fsSL', '-o', tar, url], { stdio: 'inherit' });
  if (curl.status !== 0) throw new Error('wasi-sdk download failed');
  const got = sha256(tar);
  if (got !== asset.sha256) {
    rmSync(tar);
    throw new Error(`wasi-sdk digest mismatch for ${asset.name}: got ${got}, pinned ${asset.sha256}`);
  }
  const untar = spawnSync('tar', ['xzf', tar, '-C', cache], { stdio: 'inherit' });
  if (untar.status !== 0) throw new Error('wasi-sdk unpack failed');
  rmSync(tar);
  if (!existsSync(join(dir, 'bin', 'clang'))) throw new Error(`unpacked wasi-sdk has no bin/clang at ${dir}`);
  return dir;
}

function build(wasiSdk) {
  const make = spawnSync('make', ['-C', SRC, '-B', `WASI_SDK=${wasiSdk}`], {
    stdio: ['ignore', 'pipe', 'pipe'],
    encoding: 'utf8',
  });
  if (make.status !== 0) {
    process.stderr.write(make.stdout ?? '');
    process.stderr.write(make.stderr ?? '');
    throw new Error('make failed');
  }
  const built = join(SRC, 'kino-ui.wasm');
  if (!existsSync(built)) throw new Error('make produced no kino-ui.wasm');
  return built;
}

const wasiSdk = findWasiSdk();
const built = build(wasiSdk);

if (check) {
  if (!existsSync(OUT)) {
    console.error(`[twin-ui] ${OUT} is missing - run npm run twin:ui:bake`);
    process.exit(1);
  }
  const a = sha256(built);
  const b = sha256(OUT);
  if (a !== b) {
    console.error(`[twin-ui] drift: built ${a.slice(0, 12)} != committed ${b.slice(0, 12)} - run npm run twin:ui:bake`);
    process.exit(1);
  }
  console.log(`[twin-ui] committed kino-ui.wasm matches the source (${a.slice(0, 12)})`);
} else {
  mkdirSync(dirname(OUT), { recursive: true });
  copyFileSync(built, OUT);
  console.log(`[twin-ui] wrote ${OUT} (${readFileSync(OUT).length} bytes)`);
}
