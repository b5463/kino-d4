// Hold the camera's own screens against host_preview's render of the same
// state (#246).
//
//   node scripts/kino-ui-compare.mjs --port COM8 --dir compare/     walk the body, then compare
//   node scripts/kino-ui-compare.mjs --walk compare/                compare a saved walk again
//   node scripts/kino-ui-compare.mjs --walk walk/ --bench-state dumps/ --overlay extra.json
//
// A walk with --state (kino-ui-walk.mjs) saves NN-<screen>.png and
// state.json: every KDP reply the screens draw from, read again just before
// each picture. `preview --state` (firmware/p4/host_preview) draws the same
// screens from that file, and this prints, per screen, how many pixels
// differ, their share of the pixels compared, and the box they sit in.
//
// A picture is not state. The finder's tiles and the gallery's thumbnails
// are left out of the comparison: the preview writes <screen>.mask.pgm, the
// pixels its own drawing code puts a picture on, and the table says how many
// were left out. Nothing else is.
//
// The preview is a Linux program. On Linux it is built and run in place; on
// Windows this runs it in Docker (espressif/idf:v5.5.1, the image the golden
// hashes are made with; KINO_PREVIEW_IMAGE names another), or in WSL with
// --runner wsl. --renders <dir> with --no-render compares renders made some
// other way.
//
// --bench-state builds state.json from a directory of saved replies, one
// <COMMAND>.txt per command as kino-console prints them (the JSON starts at
// the first line that is "{"). --overlay is a JSON file merged over the
// result: the replies a later dump got wrong for the moment of the walk, and
// the `ui` block for what no reply carries (state_render.inc.c lists it).
//
// Exit status: 0 when every walked screen matches, 1 when one differs or was
// not rendered, 2 for a usage, link or build failure.
import { spawnSync } from 'node:child_process';
import { existsSync, mkdirSync, readdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { deflateSync, inflateSync } from 'node:zlib';

const USAGE = `usage: node scripts/kino-ui-compare.mjs (--port <COM8> | --mock | --walk <dir>) [options]

  --port <path>        walk the camera first (kino-ui-walk.mjs --walk --state), into --dir
  --mock               walk the reference device instead; its screens are not ui.c's,
                       so this proves the plumbing and every screen differs
  --dir <dir>          where a walk from --port is saved, default ui-compare
  --walk <dir>         a saved walk: NN-<screen>.png, and state.json unless --state names it
  --state <file>       the state file, default <walk>/state.json
  --bench-state <dir>  build the state file from saved <COMMAND>.txt replies
  --overlay <file>     JSON merged over the state built by --bench-state
  --renders <dir>      where the preview's pictures go, default <walk>/render
  --no-render          compare the renders already in --renders
  --diff <dir>         save <screen>.png with the differing pixels marked, default <walk>/diff
  --runner <how>       native | docker | wsl; default native on Linux, docker elsewhere
  --firmware <dir>     the firmware tree to build the preview from, default this repo's

Exit status: 0 every walked screen matches, 1 a screen differs or has no
render, 2 usage, link or build failure.`;

const args = process.argv.slice(2);
const VALUED = new Set(['--port', '--dir', '--walk', '--state', '--bench-state', '--overlay', '--renders', '--diff', '--runner', '--firmware']);
const FLAGS = new Set(['--mock', '--no-render', '--help', '-h']);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};
const has = (name) => args.includes(name);
const usage = (msg) => {
  console.error(`${msg}\n\n${USAGE}`);
  process.exit(2);
};
if (has('-h') || has('--help')) {
  console.log(USAGE);
  process.exit(0);
}
for (const a of args) {
  if (a.startsWith('-') && !VALUED.has(a) && !FLAGS.has(a)) usage(`unknown option: ${a}`);
}
for (const flag of VALUED) {
  const i = args.indexOf(flag);
  if (i >= 0 && (args[i + 1] === undefined || args[i + 1].startsWith('--'))) usage(`${flag} needs a value`);
}

const repo = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const port = opt('--port');
const live = port !== undefined || has('--mock');
if (!live && !opt('--walk')) usage('--port, --mock or --walk is required');
if (live && opt('--walk')) usage('--port walks into --dir; --walk compares a saved one');
const walkDir = resolve(live ? opt('--dir', 'ui-compare') : opt('--walk'));
const statePath = resolve(opt('--state', join(walkDir, 'state.json')));
const renderDir = resolve(opt('--renders', join(walkDir, 'render')));
const diffDir = resolve(opt('--diff', join(walkDir, 'diff')));
const firmware = resolve(opt('--firmware', join(repo, 'firmware')));
const runner = opt('--runner', process.platform === 'linux' ? 'native' : 'docker');
if (!['native', 'docker', 'wsl'].includes(runner)) usage('--runner takes native, docker or wsl');
const IMAGE = process.env.KINO_PREVIEW_IMAGE ?? 'espressif/idf:v5.5.1';

const SCREENS = ['menu', 'shoot', 'look', 'gallery', 'roll', 'settings', 'display', 'sound', 'connection', 'storage', 'about', 'status', 'power'];
const W = 800;
const H = 480;

const run = (cmd, argv, what) => {
  const r = spawnSync(cmd, argv, { stdio: ['ignore', 'inherit', 'inherit'] });
  if (r.error) {
    console.error(`${what}: ${r.error.message}`);
    process.exit(2);
  }
  return r.status ?? 1;
};

// ---- the walk ----

if (live) {
  mkdirSync(walkDir, { recursive: true });
  const walk = join(repo, 'scripts', 'kino-ui-walk.mjs');
  // The walk imports the TypeScript packages, so it runs under tsx: its CLI
  // through this node, not npx, which on Windows needs a shell and then
  // splits a path with a space in it.
  const tsx = join(repo, 'node_modules', 'tsx', 'dist', 'cli.mjs');
  const r = spawnSync(process.execPath, [tsx, walk, ...(port !== undefined ? ['--port', port] : ['--mock']), '--walk', '--dir', walkDir, '--state', statePath], {
    stdio: ['ignore', 'inherit', 'inherit'],
  });
  if (r.error || r.status === 2) {
    console.error(`the walk did not run${r.error ? `: ${r.error.message}` : ''}`);
    process.exit(2);
  }
  if (r.status !== 0) console.log('the walk missed a screen; comparing the ones it saved');
}

// ---- the state file, from saved replies ----

/** b over a: objects and arrays member by member, anything else replaced. */
function merge(a, b) {
  if (b === null || typeof b !== 'object') return b;
  if (a === null || typeof a !== 'object') a = Array.isArray(b) ? [] : {};
  for (const [k, v] of Object.entries(b)) a[k] = merge(a[k], v);
  return a;
}

const benchDir = opt('--bench-state');
if (benchDir) {
  const state = {};
  for (const name of readdirSync(benchDir).sort()) {
    const m = /^([A-Z_]+)\.txt$/.exec(name);
    if (!m) continue;
    const text = readFileSync(join(benchDir, name), 'utf8');
    const at = text.search(/^\{/m);
    if (at < 0) {
      console.log(`  ${name}: no JSON reply in it, left out`);
      continue;
    }
    try {
      state[m[1]] = JSON.parse(text.slice(at));
    } catch (err) {
      console.error(`${join(benchDir, name)}: ${err.message}`);
      process.exit(2);
    }
  }
  const overlay = opt('--overlay');
  if (overlay) merge(state, JSON.parse(readFileSync(overlay, 'utf8')));
  mkdirSync(dirname(statePath), { recursive: true });
  writeFileSync(statePath, `${JSON.stringify(state, null, 1)}\n`);
  console.log(`state from ${benchDir}${overlay ? ` and ${overlay}` : ''}: ${statePath}`);
} else if (opt('--overlay')) {
  usage('--overlay goes with --bench-state');
}
if (!existsSync(statePath)) {
  console.error(`no state file at ${statePath}; walk with --state, or build one with --bench-state`);
  process.exit(2);
}

// ---- the render ----

if (!has('--no-render')) {
  mkdirSync(renderDir, { recursive: true });
  const hp = join(firmware, 'p4', 'host_preview');
  let status;
  if (runner === 'native') {
    status = run('make', ['-C', hp, 'preview'], 'make');
    if (status === 0) status = run(join(hp, 'preview'), ['--state', statePath, '--out-dir', renderDir], 'preview');
  } else if (runner === 'docker') {
    status = run(
      'docker',
      [
        'run', '--rm', '--entrypoint', '/bin/bash',
        '-v', `${firmware}:/fw`,
        '-v', `${dirname(statePath)}:/state:ro`,
        '-v', `${renderDir}:/out`,
        IMAGE, '-c',
        `make -s -C /fw/p4/host_preview preview && /fw/p4/host_preview/preview --state "/state/$1" --out-dir /out`,
        'preview', statePath.slice(dirname(statePath).length + 1),
      ],
      'docker',
    );
  } else {
    const wsl = (p) => {
      const r = spawnSync('wsl', ['wslpath', '-a', p.replace(/\\/g, '/')], { encoding: 'utf8' });
      if (r.status !== 0) {
        console.error(`wslpath ${p}: ${r.stderr}`);
        process.exit(2);
      }
      return r.stdout.trim();
    };
    status = run('wsl', ['make', '-s', '-C', wsl(hp), 'preview'], 'wsl');
    if (status === 0) status = run('wsl', [`${wsl(hp)}/preview`, '--state', wsl(statePath), '--out-dir', wsl(renderDir)], 'wsl');
  }
  if (status !== 0) {
    console.error(`the preview did not build or render (${runner}, exit ${status})`);
    process.exit(2);
  }
}

// ---- the pictures ----

/** An 8-bit RGB or RGBA PNG, not interlaced, to packed RGB. */
function readPng(path) {
  const buf = readFileSync(path);
  if (buf.readUInt32BE(0) !== 0x89504e47) throw new Error(`${path} is not a PNG`);
  let at = 8;
  let w = 0;
  let h = 0;
  let bpp = 3;
  const idat = [];
  while (at < buf.length) {
    const len = buf.readUInt32BE(at);
    const type = buf.toString('ascii', at + 4, at + 8);
    const data = buf.subarray(at + 8, at + 8 + len);
    if (type === 'IHDR') {
      w = data.readUInt32BE(0);
      h = data.readUInt32BE(4);
      if (data[8] !== 8 || (data[9] !== 2 && data[9] !== 6) || data[12] !== 0) {
        throw new Error(`${path}: only 8-bit RGB or RGBA, not interlaced`);
      }
      bpp = data[9] === 6 ? 4 : 3;
    } else if (type === 'IDAT') {
      idat.push(data);
    }
    at += 12 + len;
  }
  const raw = inflateSync(Buffer.concat(idat));
  const stride = w * bpp;
  const cur = Buffer.alloc(stride);
  let prev = Buffer.alloc(stride);
  const rgb = Buffer.alloc(w * h * 3);
  for (let y = 0; y < h; y++) {
    const row = y * (stride + 1);
    const f = raw[row];
    for (let i = 0; i < stride; i++) {
      const x = raw[row + 1 + i];
      const a = i >= bpp ? cur[i - bpp] : 0;
      const b = prev[i];
      const c = i >= bpp ? prev[i - bpp] : 0;
      let p = 0;
      if (f === 1) p = a;
      else if (f === 2) p = b;
      else if (f === 3) p = (a + b) >> 1;
      else if (f === 4) {
        const q = a + b - c;
        const pa = Math.abs(q - a);
        const pb = Math.abs(q - b);
        const pc = Math.abs(q - c);
        p = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
      }
      cur[i] = (x + p) & 0xff;
    }
    for (let x = 0; x < w; x++) cur.copy(rgb, (y * w + x) * 3, x * bpp, x * bpp + 3);
    cur.copy(prev);
  }
  return { w, h, rgb };
}

/** A binary PPM (P6) or PGM (P5), 255 max. */
function readPnm(path) {
  const buf = readFileSync(path);
  let at = 0;
  const token = () => {
    while (buf[at] === 0x20 || buf[at] === 0x0a || buf[at] === 0x0d || buf[at] === 0x09) at++;
    const from = at;
    while (at < buf.length && buf[at] > 0x20) at++;
    return buf.toString('ascii', from, at);
  };
  const magic = token();
  const w = Number(token());
  const h = Number(token());
  const max = Number(token());
  at++;
  const ch = magic === 'P6' ? 3 : magic === 'P5' ? 1 : 0;
  if (ch === 0 || max !== 255 || buf.length - at < w * h * ch) throw new Error(`${path} is not a whole P5 or P6`);
  return { w, h, data: buf.subarray(at, at + w * h * ch) };
}

function writePng(path, w, h, rgb) {
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) rgb.copy(raw, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3);
  const table = new Int32Array(256).map((_, n) => {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    return c;
  });
  const chunk = (type, data) => {
    const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
    let c = -1;
    for (const b of body) c = table[(c ^ b) & 0xff] ^ (c >>> 8);
    const out = Buffer.alloc(body.length + 8);
    out.writeUInt32BE(data.length, 0);
    body.copy(out, 4);
    out.writeUInt32BE((c ^ -1) >>> 0, body.length + 4);
    return out;
  };
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(w, 0);
  ihdr.writeUInt32BE(h, 4);
  ihdr[8] = 8;
  ihdr[9] = 2;
  writeFileSync(
    path,
    Buffer.concat([
      Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
      chunk('IHDR', ihdr),
      chunk('IDAT', deflateSync(raw)),
      chunk('IEND', Buffer.alloc(0)),
    ]),
  );
}

// ---- the comparison ----

const shots = new Map();
for (const name of readdirSync(walkDir)) {
  const m = /^\d+-([a-z]+)\.png$/.exec(name);
  if (m) shots.set(m[1], join(walkDir, name));
}
if (shots.size === 0) {
  console.error(`no NN-<screen>.png in ${walkDir}`);
  process.exit(2);
}
mkdirSync(diffDir, { recursive: true });

const rows = [];
let bad = 0;
for (const screen of SCREENS) {
  const shotPath = shots.get(screen);
  if (!shotPath) {
    rows.push([screen, 'not walked', '', '', '']);
    continue;
  }
  const renderPath = join(renderDir, `${screen}.ppm`);
  const maskPath = join(renderDir, `${screen}.mask.pgm`);
  if (!existsSync(renderPath) || !existsSync(maskPath)) {
    rows.push([screen, 'NO RENDER', '', '', '']);
    bad++;
    continue;
  }
  const shot = readPng(shotPath);
  const render = readPnm(renderPath);
  const mask = readPnm(maskPath);
  if (shot.w !== W || shot.h !== H || render.w !== W || render.h !== H || mask.w !== W || mask.h !== H) {
    rows.push([screen, `SIZE ${shot.w}x${shot.h} against ${render.w}x${render.h}`, '', '', '']);
    bad++;
    continue;
  }
  let differ = 0;
  let left = 0;
  let x0 = W;
  let y0 = H;
  let x1 = -1;
  let y1 = -1;
  // The screenshot at a third of its light, the differing pixels red, the
  // pixels left out blue.
  const marked = Buffer.alloc(W * H * 3);
  for (let i = 0; i < W * H; i++) {
    const o = i * 3;
    const r = shot.rgb[o];
    const g = shot.rgb[o + 1];
    const b = shot.rgb[o + 2];
    marked[o] = r / 3;
    marked[o + 1] = g / 3;
    marked[o + 2] = b / 3;
    if (mask.data[i] !== 0) {
      left++;
      marked[o + 2] = 96 + b / 3;
      continue;
    }
    if (r === render.data[o] && g === render.data[o + 1] && b === render.data[o + 2]) continue;
    differ++;
    marked[o] = 255;
    marked[o + 1] = 0;
    marked[o + 2] = 0;
    const x = i % W;
    const y = (i - x) / W;
    if (x < x0) x0 = x;
    if (x > x1) x1 = x;
    if (y < y0) y0 = y;
    if (y > y1) y1 = y;
  }
  writePng(join(diffDir, `${screen}.png`), W, H, marked);
  const compared = W * H - left;
  if (differ > 0) bad++;
  rows.push([
    screen,
    differ === 0 ? 'match' : 'DIFFERS',
    String(differ),
    compared > 0 ? `${((100 * differ) / compared).toFixed(3)} %` : '',
    differ > 0 ? `x ${x0}..${x1}  y ${y0}..${y1}` : '',
    left > 0 ? `${left} px (${((100 * left) / (W * H)).toFixed(1)} %) picture` : '',
  ]);
}

const head = ['screen', 'result', 'differing px', 'of compared', 'box', 'left out'];
const width = head.map((h, c) => Math.max(h.length, ...rows.map((r) => (r[c] ?? '').length)));
const line = (r) => r.map((v, c) => (v ?? '').padEnd(width[c])).join('  ').trimEnd();
console.log(`\n${line(head)}`);
for (const r of rows) console.log(line(r));
const walked = rows.filter((r) => r[1] !== 'not walked').length;
console.log(
  `\n${walked - bad} of ${walked} walked screens match the render of ${statePath}` +
    `\nmarked pictures in ${diffDir} (red differs, blue left out)`,
);
process.exit(bad > 0 ? 1 : 0);
