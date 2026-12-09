// Builds a release bundle from a clean checkout (issue #13).
//
//   npm run release                 Studio only (firmware images optional)
//   npm run release -- --firmware   require both firmware images too
//   npm run release -- --out DIR    default: dist/release
//   npm run release -- --skip-build bundle what is already built; the manifest
//                                   then says `checksRun: false`
//
// The bundle is a directory containing the Studio bundle, any firmware
// images, a machine-readable kino.release manifest, and SHA256SUMS. Every
// digest is computed from the bytes on disk after the build — nothing is
// copied from a build log or a previous run.
//
// Reproducibility: the manifest records the git commit and whether the tree
// was dirty. A release built from a dirty tree is still emitted (the bundle
// is useful for testing) but it says so, in the manifest and on stdout,
// because a dirty release cannot be rebuilt from its own recorded commit.
//
// `--out` is destructive: the target directory is deleted before the bundle is
// written. It is validated before anything is removed — see assertOutIsSafe.
import { createHash } from 'node:crypto';
import { cp, mkdir, readFile, readdir, rm, stat, writeFile } from 'node:fs/promises';
import { spawnSync } from 'node:child_process';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const args = process.argv.slice(2);
const outArg = args.indexOf('--out');
const OUT = path.resolve(ROOT, outArg === -1 ? 'dist/release' : (args[outArg + 1] ?? 'dist/release'));
const REQUIRE_FIRMWARE = args.includes('--firmware');
const SKIP_BUILD = args.includes('--skip-build');

// One string, shell:true — npm needs a shell on Windows, and passing an
// argv array alongside it is what Node deprecated in DEP0190.
function run(commandLine) {
  const result = spawnSync(commandLine, { cwd: ROOT, stdio: 'inherit', shell: true });
  if (result.status !== 0) {
    console.error(`[release] ${commandLine} failed (${String(result.status)})`);
    process.exit(result.status ?? 1);
  }
}

/** stdout, or null when the command failed. Empty output is not a failure. */
function capture(commandLine) {
  const result = spawnSync(commandLine, { cwd: ROOT, encoding: 'utf8', shell: true });
  return result.status === 0 ? result.stdout.trim() : null;
}

/**
 * What an ESP-IDF app image says about itself, or null when it is not one.
 *
 * esp_app_desc_t starts at byte 32 (24-byte image header, 8-byte segment
 * header): magic 0xABCD5432, `version[32]` at +16, `project_name[32]` at +48.
 * `version` is `git describe` of the checkout that built it, cut to 31
 * characters. It is not firmware/VERSION.
 */
function appDescription(image) {
  if (image.length < 112 || image.readUInt32LE(32) !== 0xabcd5432) return null;
  const field = (offset) => image.subarray(offset, offset + 32).toString('latin1').replace(/\0[\s\S]*$/, '');
  return { describe: field(48), project: field(80) };
}

async function sha256(file) {
  return createHash('sha256').update(await readFile(file)).digest('hex');
}

/** Every file under `dir`, relative to `base`, sorted for a stable manifest. */
async function walk(dir, base = dir) {
  const out = [];
  for (const entry of await readdir(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) out.push(...(await walk(full, base)));
    else out.push(path.relative(base, full).split(path.sep).join('/'));
  }
  return out.sort();
}

async function exists(file) {
  try {
    await stat(file);
    return true;
  } catch {
    return false;
  }
}

// What a bundle this script wrote looks like from the outside. `studio/` and
// `firmware/` are the payload directories; the two files are what makes a
// directory recognisable as a previous run rather than something of yours.
const BUNDLE_ENTRIES = new Set(['release.json', 'SHA256SUMS', 'studio', 'firmware']);

/**
 * `--out` ends in `rm -rf`, so it is checked before anything is deleted.
 *
 * Two separate failures, both reachable by a plausible typo:
 *
 *   --out .       resolves to the repository root
 *   --out ..      resolves above it
 *   --out /tmp/x  or C:\… — outside the tree entirely
 *
 * and, having survived that, a directory that holds something other than a
 * bundle this script wrote: `--out docs` would delete the documentation.
 * Refusing costs one flag; the alternative is unrecoverable.
 */
async function assertOutIsSafe() {
  const relative = path.relative(ROOT, OUT);
  if (relative === '' || relative.startsWith('..') || path.isAbsolute(relative)) {
    throw new Error(
      `[release] refusing --out ${OUT}\n` +
        '  the release directory must be inside the repository and must not be the repository root.\n' +
        '  default: dist/release',
    );
  }
  if (!(await exists(OUT))) return;
  const entries = await readdir(OUT);
  const foreign = entries.filter((entry) => !BUNDLE_ENTRIES.has(entry));
  const isPriorBundle = entries.includes('release.json') && entries.includes('SHA256SUMS');
  if (foreign.length > 0 || (entries.length > 0 && !isPriorBundle)) {
    throw new Error(
      `[release] refusing to delete ${OUT}\n` +
        `  it is not a release bundle this script wrote: ${(foreign.length > 0 ? foreign : entries).slice(0, 8).join(', ')}\n` +
        '  a bundle directory contains release.json and SHA256SUMS and nothing else.\n' +
        '  delete it yourself, or point --out at a new directory.',
    );
  }
}

// ---- the destination, checked before the build and long before the rm below
try {
  await assertOutIsSafe();
} catch (error) {
  console.error(error.message);
  process.exit(1);
}

// ---- gates: a release must not be cut from a tree that fails its own checks
// The same three commands ci.yml's build-test job runs. twin:ui:check and the
// API and worker suites are not here: they need wasi-sdk and live services.
if (!SKIP_BUILD) {
  // npm 9 exits 0 when a workspace script fails, so the gates below cannot
  // go red under it. package.json pins npm 10.
  const npmMajor = Number((capture('npm --version') ?? '0').split('.')[0]);
  if (npmMajor < 10) {
    console.error(`[release] npm ${capture('npm --version')} hides failing workspace scripts; install npm 10 (npm i -g npm@10.9.8)`);
    process.exit(1);
  }
  run('npm run check');
  run('npm run test:unit');
  run('npm run build');
}

const versions = JSON.parse(await readFile(path.join(ROOT, 'versions.json'), 'utf8'));
const studioVersion = versions.software.find((entry) => entry.name === 'kino-studio')?.version;
if (!studioVersion) {
  console.error('[release] versions.json has no kino-studio entry');
  process.exit(1);
}
const commit = capture('git rev-parse HEAD') || 'unknown';
// A tree git cannot describe is not known to be clean.
const status = capture('git status --porcelain');
const dirty = status === null || status.length > 0;

await rm(OUT, { recursive: true, force: true });
await mkdir(path.join(OUT, 'studio'), { recursive: true });

// ---- Studio bundle
const studioDist = path.join(ROOT, 'apps/studio/dist');
if (!(await exists(studioDist))) {
  console.error('[release] apps/studio/dist is missing — run without --skip-build');
  process.exit(1);
}
await cp(studioDist, path.join(OUT, 'studio'), { recursive: true });

// ---- firmware images, when this tree has built them
const firmwareTargets = [
  { id: 'main', app: 'p4', bin: 'kino-p4.bin', chip: 'esp32p4' },
  { id: 'cameraNode', app: 'camnode', bin: 'kino-camnode.bin', chip: 'esp32s3' },
];
const firmwareVersion = (await readFile(path.join(ROOT, 'firmware/VERSION'), 'utf8')).trim();
const targets = {};
let firmwareIncluded = 0;

for (const target of firmwareTargets) {
  const built = path.join(ROOT, 'firmware', target.app, 'build', target.bin);
  if (!(await exists(built))) {
    if (REQUIRE_FIRMWARE) {
      console.error(
        `[release] ${target.bin} is missing. Build it first:\n` +
          `  docker run --rm -v "$PWD:/project" -w /project/firmware/${target.app} espressif/idf:v5.5.1 idf.py build`,
      );
      process.exit(1);
    }
    continue;
  }
  // build/ holds whatever was built last, experiments included. The image is
  // stamped with firmware/VERSION below, so it has to be that firmware.
  const image = await readFile(built);
  const description = appDescription(image);
  const project = target.bin.replace(/\.bin$/, '');
  const refuse = (why) => {
    console.error(`[release] ${target.bin}: ${why}`);
    process.exit(1);
  };
  if (description === null) refuse('no esp_app_desc at byte 32, so this is not an ESP-IDF app image.');
  if (description.project !== project) refuse(`built as project "${description.project}", expected "${project}".`);
  // KINO_FW_VERSION is compiled in as a C string.
  if (!image.includes(Buffer.from(`${firmwareVersion}\0`, 'latin1'))) {
    refuse(`does not contain firmware/VERSION ${firmwareVersion}. It was built before the bump; rebuild it.`);
  }
  // The commit the build describes itself by. Absent when the build saw no
  // git, or exactly a tag; then there is nothing to compare.
  const origin = /(?:^|-g)([0-9a-f]{7,40})(-d[a-z]*)?$/.exec(description.describe);
  const stale = origin !== null && !commit.startsWith(origin[1]);
  const builtDirty = origin !== null && origin[2] !== undefined;
  if (stale || builtDirty) {
    const why = `built from ${description.describe}${stale ? `, not from ${commit.slice(0, 12)}` : ''}${builtDirty ? ' (uncommitted changes at build time)' : ''}.`;
    // --firmware is the publishing path. Without it the bundle is for testing.
    if (REQUIRE_FIRMWARE) refuse(`${why} Rebuild from this commit.`);
    console.warn(`[release] WARNING ${target.bin}: ${why}`);
  }
  await mkdir(path.join(OUT, 'firmware'), { recursive: true });
  const dest = path.join(OUT, 'firmware', target.bin);
  await cp(built, dest);
  targets[target.id] = {
    file: `firmware/${target.bin}`,
    sha256: await sha256(dest),
    version: firmwareVersion,
    chip: target.chip,
    builtFrom: description.describe,
  };
  firmwareIncluded++;
}

// ---- the machine-readable manifest
//
// `compatibleHardware` carries the strings devices report, not the
// design-revision label: the compatibility gate compares against what the
// camera says (issue #90). The list and its reasons are DEVICE_HARDWARE in
// scripts/firmware-daemon.mjs: change both.
const release = {
  schema: 'kino.release',
  version: 1,
  studio: { version: studioVersion, path: 'studio/' },
  ...(firmwareIncluded > 0
    ? {
        firmware: {
          schema: 'kino.firmware-manifest',
          version: 1,
          release: firmwareVersion,
          channel: 'release',
          protocolMin: versions.protocol.kdp,
          protocolMax: versions.protocol.kdp,
          compatibleHardware: ['V1', 'kino-v1', 'D4-V1'],
          targets,
        },
      }
    : {}),
  protocol: versions.protocol,
  hardware: { revision: versions.hardware.revision, designVersion: versions.hardware.designVersion },
  source: { commit, dirty },
  // false under --skip-build: nothing checked this tree before it was bundled.
  checksRun: !SKIP_BUILD,
  builtAt: new Date().toISOString(),
  tags: {
    studio: `kino-studio-v${studioVersion}`,
    ...(firmwareIncluded > 0 ? { firmware: `kino-fw-v${firmwareVersion}` } : {}),
  },
};
await writeFile(path.join(OUT, 'release.json'), `${JSON.stringify(release, null, 2)}\n`);

// ---- checksums over everything the bundle ships, manifest included
const files = (await walk(OUT)).filter((file) => file !== 'SHA256SUMS');
const sums = [];
for (const file of files) sums.push(`${await sha256(path.join(OUT, file))}  ${file}`);
await writeFile(path.join(OUT, 'SHA256SUMS'), `${sums.join('\n')}\n`);

console.log(`[release] ${OUT}`);
console.log(`[release] studio ${studioVersion}${firmwareIncluded > 0 ? `, firmware ${firmwareVersion} (${firmwareIncluded}/2 targets)` : ', no firmware images'}`);
console.log(`[release] ${files.length} files, commit ${commit.slice(0, 12)}${dirty ? ' (DIRTY — not reproducible from this commit)' : ''}`);
if (SKIP_BUILD) console.log('[release] --skip-build: no check, test or build ran (checksRun: false)');
console.log('[release] verify with: sha256sum -c SHA256SUMS');
