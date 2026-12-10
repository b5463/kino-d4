// The internal-RAM gate for a body image, over KDP (#257).
//
//   npx tsx scripts/kino-mem-gate.mjs --port COM4            read the running body
//   npx tsx scripts/kino-mem-gate.mjs --port COM4 --reboot   restart it first, then read
//   npx tsx scripts/kino-mem-gate.mjs --port COM4 --min-dma 20 --min-free 60
//
// Exit 0 when the largest internal DMA block and the internal free heap are
// at or over the floors, 1 when either is under, 2 for a usage or link
// failure. Run it on the image that ships (the radio build) before a
// release: at 7 to 15 KB of DMA block the camera links starve and a starved
// link looks exactly like a dead lens. The block reads 23 or 31 KB boot to
// boot on a good image, so the floor is 20.
import { SerialPort } from 'serialport';
import { encodeFrame, FrameDecoder, encodeJson, decodeJson, nextSeq } from '../packages/kdp/src/protocol/packet.ts';
import { Cmd, FrameFlags } from '../packages/kdp/src/protocol/commands.ts';

const args = process.argv.slice(2);
const opt = (name, fallback) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : fallback;
};
const portPath = opt('--port', process.env.KINO_PORT);
const minDma = Number(opt('--min-dma', '20'));
const minFree = Number(opt('--min-free', '60'));
const settleS = Number(opt('--settle', '25'));
if (!portPath || !Number.isFinite(minDma) || !Number.isFinite(minFree)) {
  console.error('usage: kino-mem-gate.mjs --port <COM4> [--reboot] [--min-dma 20] [--min-free 60] [--settle 25]');
  process.exit(2);
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

async function session(run) {
  const port = new SerialPort({ path: portPath, baudRate: 921600, autoOpen: false });
  const decoder = new FrameDecoder();
  const waiting = new Map();
  let seq = 0;
  port.on('data', (buf) => {
    for (const f of decoder.push(new Uint8Array(buf))) {
      if (f.flags & FrameFlags.EVENT) continue;
      const w = waiting.get(f.seq);
      if (w) {
        waiting.delete(f.seq);
        w(f);
      }
    }
  });
  const request = (type, body, timeoutMs = 5000) => {
    seq = nextSeq(seq);
    const mine = seq;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        waiting.delete(mine);
        reject(new Error(`no answer to 0x${type.toString(16)}`));
      }, timeoutMs);
      waiting.set(mine, (f) => {
        clearTimeout(timer);
        resolve(decodeJson(f.payload));
      });
      port.write(
        Buffer.from(encodeFrame({ version: 1, type, flags: FrameFlags.NONE, seq: mine, payload: encodeJson(body) })),
        (e) => e && reject(e),
      );
    });
  };
  await new Promise((res, rej) => port.open((e) => (e ? rej(e) : res())));
  try {
    return await run(request);
  } finally {
    await new Promise((res) => port.close(() => res()));
  }
}

try {
  if (args.includes('--reboot')) {
    await session((request) => request(Cmd.REBOOT, {}).catch(() => null));
    console.log(`restarting; reading in ${settleS} s`);
    await sleep(settleS * 1000);
  }
  // Three reads two seconds apart: the worst of them is the figure.
  const reads = await session(async (request) => {
    const out = [];
    for (let i = 0; i < 3; i++) {
      if (i > 0) await sleep(2000);
      out.push(await request(Cmd.GET_RUNTIME_STATS, {}));
    }
    return out;
  });
  const info = await session((request) => request(Cmd.GET_DEVICE_INFO, {}));
  const dma = Math.min(...reads.map((r) => r.largestInternalDmaKB));
  const free = Math.min(...reads.map((r) => r.internalFreeKB));
  const low = Math.min(...reads.map((r) => r.internalMinFreeKB));
  const last = reads.at(-1);
  console.log(
    `${info.serial} ${info.p4Firmware}, up ${last.uptimeS} s (${last.resetReason}): ` +
      `largest internal DMA block ${dma} KB, internal free ${free} KB, lowest since boot ${low} KB, ` +
      `recovery reserve ${last.recoveryReady ? 'ready' : 'not ready'}`,
  );
  if (!last.recoveryReady) {
    console.log('note: no recovery reserve, so this is not the radio image; the floors are set for the radio image');
  }
  const failed = [];
  if (!(dma >= minDma)) failed.push(`largest internal DMA block ${dma} KB is under ${minDma} KB`);
  if (!(free >= minFree)) failed.push(`internal free ${free} KB is under ${minFree} KB`);
  if (failed.length > 0) {
    for (const f of failed) console.error(`FAIL: ${f}`);
    process.exit(1);
  }
  console.log(`PASS: DMA block >= ${minDma} KB, internal free >= ${minFree} KB`);
} catch (e) {
  console.error(`link: ${e.message}`);
  process.exit(2);
}
