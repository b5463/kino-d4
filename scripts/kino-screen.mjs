#!/usr/bin/env node
// Read the body's screen over KDP and write it as a PNG, with an optional tap
// or key first (GET_SCREEN, UI_TAP, UI_KEY - firmware 0.4.63, #246):
//
//   npx tsx scripts/kino-screen.mjs --port COM8 --out shot.png
//   npx tsx scripts/kino-screen.mjs --port COM8 --tap 720,31 --out menu.png
//   npx tsx scripts/kino-screen.mjs --port COM8 --key shutter --wait 2500 --out review.png
//
// GET_SCREEN {} renders the current screen once, on the UI task, and describes
// the canvas; { shot, offset, length } pages it out as RGB565, low byte first,
// 3072 bytes a page, 250 pages for 800x480. The PNG is the logical landscape
// the host_preview renders use, so a bench picture lines up with a golden.
//
// A tap lands as a touch at logical pixels (the same coordinates host_preview
// and the Twin at 1X use); a dimmed glass takes the first tap as a wake, so a
// tap that did not open anything wants sending again. --wait is the pause
// between the tap or key and the render, for the move it starts.
//
// Framing is imported from packages/kdp, as every bench script here does.
import { writeFileSync } from 'node:fs';
import { deflateSync } from 'node:zlib';
import { SerialPort } from 'serialport';
import {
  encodeFrame,
  FrameDecoder,
  encodeJson,
  decodeJson,
  nextSeq,
} from '../packages/kdp/src/protocol/packet.ts';
import { Cmd, FrameFlags } from '../packages/kdp/src/protocol/commands.ts';

const args = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};
const portPath = opt('--port', process.env.KINO_PORT);
if (!portPath) {
  console.error(
    'usage: kino-screen.mjs --port <COM8|/dev/ttyACM0> [--tap x,y] [--key shutter|fn] [--wait ms] [--out shot.png]',
  );
  process.exit(2);
}
const out = opt('--out', 'shot.png');
const tap = opt('--tap', '');
const key = opt('--key', '');
const waitMs = Number(opt('--wait', '400'));
const timeoutMs = Number(opt('--timeout', '5000'));

const port = new SerialPort({ path: portPath, baudRate: 921600, autoOpen: false });
const decoder = new FrameDecoder();
let seq = 0;
const waiting = new Map();
port.on('data', (chunk) => {
  for (const frame of decoder.push(new Uint8Array(chunk))) {
    if (frame.flags & FrameFlags.EVENT) continue;
    const pending = waiting.get(frame.seq);
    if (pending) {
      waiting.delete(frame.seq);
      pending(frame);
    }
  }
});
const open = () => new Promise((resolve, reject) => port.open((e) => (e ? reject(e) : resolve())));
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

/** One request, one reply. `raw` keeps a binary payload as bytes. */
function request(type, body, raw = false) {
  seq = nextSeq(seq);
  const mySeq = seq;
  const payload = body === undefined ? new Uint8Array(0) : encodeJson(body);
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      waiting.delete(mySeq);
      reject(new Error(`timeout after ${timeoutMs} ms waiting for 0x${type.toString(16)}`));
    }, timeoutMs);
    waiting.set(mySeq, (f) => {
      clearTimeout(timer);
      const err = !!(f.flags & FrameFlags.ERROR);
      resolve({ ok: !err, body: raw && !err ? f.payload : decodeJson(f.payload) });
    });
    port.write(
      Buffer.from(encodeFrame({ version: 1, type, flags: FrameFlags.NONE, seq: mySeq, payload })),
    );
  });
}

// A PNG writer for one RGB image, so the bench needs nothing beyond node.
function crc32(buf) {
  let crc = 0xffffffff;
  for (let n = 0; n < buf.length; n++) {
    let c = (crc ^ buf[n]) & 0xff;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    crc = (crc >>> 8) ^ c;
  }
  return (crc ^ 0xffffffff) >>> 0;
}
function pngChunk(type, data) {
  const len = Buffer.alloc(4);
  len.writeUInt32BE(data.length);
  const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(body));
  return Buffer.concat([len, body, crc]);
}
function png(width, height, rgb) {
  const stride = width * 3 + 1;
  const rows = Buffer.alloc(stride * height);
  for (let y = 0; y < height; y++) {
    rows[y * stride] = 0; // filter: none
    rgb.copy(rows, y * stride + 1, y * width * 3, (y + 1) * width * 3);
  }
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0);
  ihdr.writeUInt32BE(height, 4);
  ihdr[8] = 8; // bit depth
  ihdr[9] = 2; // colour type: RGB
  return Buffer.concat([
    Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]),
    pngChunk('IHDR', ihdr),
    pngChunk('IDAT', deflateSync(rows)),
    pngChunk('IEND', Buffer.alloc(0)),
  ]);
}

await open();
await sleep(300);
if (tap) {
  const [x, y] = tap.split(',').map(Number);
  const r = await request(Cmd.UI_TAP, { x, y });
  console.log(`tap ${x},${y}: ${JSON.stringify(r.body)}`);
  await sleep(waitMs);
}
if (key) {
  const r = await request(Cmd.UI_KEY, { key });
  console.log(`key ${key}: ${JSON.stringify(r.body)}`);
  await sleep(waitMs);
}

const info = await request(Cmd.GET_SCREEN, {});
if (!info.ok) {
  console.error(`GET_SCREEN refused: ${JSON.stringify(info.body)}`);
  port.close();
  process.exit(1);
}
const { shot, width, height, bytes, chunkMax, screen } = info.body;
console.log(`shot ${shot}: ${width}x${height}, ${bytes} B, screen "${screen}"`);
const raw = Buffer.alloc(bytes);
let offset = 0;
while (offset < bytes) {
  const r = await request(Cmd.GET_SCREEN, { shot, offset, length: chunkMax }, true);
  if (!r.ok) {
    console.error(`page at ${offset} refused: ${JSON.stringify(r.body)}`);
    break;
  }
  const page = Buffer.from(r.body);
  if (page.length === 0) break;
  page.copy(raw, offset);
  offset += page.length;
}
// The read past the end releases the render on the body.
await request(Cmd.GET_SCREEN, { shot, offset: bytes, length: 0 }, true).catch(() => {});

const rgb = Buffer.alloc(width * height * 3);
for (let i = 0; i < width * height; i++) {
  const v = raw[i * 2] | (raw[i * 2 + 1] << 8);
  rgb[i * 3] = (((v >> 11) & 0x1f) * 255) / 31;
  rgb[i * 3 + 1] = (((v >> 5) & 0x3f) * 255) / 63;
  rgb[i * 3 + 2] = ((v & 0x1f) * 255) / 31;
}
writeFileSync(out, png(width, height, rgb));
console.log(`wrote ${out} (${offset} of ${bytes} bytes)`);
port.close();
