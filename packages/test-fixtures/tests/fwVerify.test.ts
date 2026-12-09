import { describe, expect, it, vi } from 'vitest';
import {
  Cmd,
  FrameDecoder,
  FrameFlags,
  KinoProtocolClient,
  MockTransport,
  PROTOCOL_VERSION,
  decodeJson,
  encodeFrame,
  encodeJson,
} from '@kino/kdp';
import { MockKinoDevice } from '../src/MockKinoDevice';
import { sha256Hex } from '../src/sha256';

describe('sha256Hex', () => {
  it('matches the FIPS 180-4 test vectors', () => {
    expect(sha256Hex(new Uint8Array(0))).toBe('e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855');
    expect(sha256Hex(new TextEncoder().encode('abc'))).toBe(
      'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad',
    );
  });
});

async function connect() {
  const mock = new MockKinoDevice({ seed: 3, ambientCaptures: false });
  const transport = new MockTransport(mock);
  await transport.open();
  const client = new KinoProtocolClient(transport);
  await client.hello({ attempts: 1 });
  return { mock, client, transport };
}

function chunkFrame(sessionId: number, offset: number, data: Uint8Array): Uint8Array {
  const buf = new Uint8Array(8 + data.length);
  const view = new DataView(buf.buffer);
  view.setUint32(0, sessionId, true);
  view.setUint32(4, offset, true);
  buf.set(data, 8);
  return buf;
}

describe('firmware image verification (FW_END)', () => {
  const image = new Uint8Array(4096).map((_, i) => (i * 31 + 7) & 0xff);

  it('verifies a correct image against the declared sha256', async () => {
    const { client, transport } = await connect();
    try {
      await client.request(Cmd.ENTER_MAINTENANCE, {});
      const begin = await client.request<{ sessionId: number }>(Cmd.FW_BEGIN, {
        target: 'cam1',
        size: image.length,
        sha256: sha256Hex(image),
        version: '0.2.0',
      });
      await client.requestBinary(Cmd.FW_CHUNK, chunkFrame(begin.sessionId, 0, image));
      const end = await client.request<{ ok: boolean; verified: boolean }>(Cmd.FW_END, {});
      expect(end).toMatchObject({ ok: true, verified: true });
    } finally {
      client.dispose();
      await transport.close();
    }
  });

  it('rejects an image whose bytes do not match the declared sha256 and flashes nothing', async () => {
    const { mock, client, transport } = await connect();
    try {
      await client.request(Cmd.ENTER_MAINTENANCE, {});
      const begin = await client.request<{ sessionId: number }>(Cmd.FW_BEGIN, {
        target: 'cam1',
        size: image.length,
        sha256: sha256Hex(image), // declares the good image…
        version: '9.9.9',
      });
      const corrupted = image.slice();
      corrupted[100] ^= 0xff; // …but one byte flips in transit
      await client.requestBinary(Cmd.FW_CHUNK, chunkFrame(begin.sessionId, 0, corrupted));
      await expect(client.request(Cmd.FW_END, {})).rejects.toThrow(/sha256|hash/i);
      expect(mock.twinSnapshot().cams.cam1.fw).not.toBe('9.9.9');
    } finally {
      client.dispose();
      await transport.close();
    }
  });
});

describe('firmware session input checks', () => {
  const image = new Uint8Array(4096).map((_, i) => (i * 13 + 1) & 0xff);
  const good = { target: 'cam1', size: image.length, sha256: sha256Hex(image), version: '0.2.0' };

  it('FW_BEGIN refuses a bad target, size or digest with the firmware codes', async () => {
    const { client, transport } = await connect();
    try {
      await client.request(Cmd.ENTER_MAINTENANCE, {});
      const refuse = (req: object) => client.request(Cmd.FW_BEGIN, req).catch((e: { code?: string }) => e.code);
      expect(await refuse({ ...good, target: 'cam9' })).toBe('INVALID_ARGUMENT');
      expect(await refuse({ ...good, size: undefined })).toBe('BAD_SIZE');
      expect(await refuse({ ...good, size: 10.5 })).toBe('BAD_SIZE');
      expect(await refuse({ ...good, size: '4096' })).toBe('BAD_SIZE');
      expect(await refuse({ ...good, sha256: undefined })).toBe('INVALID_ARGUMENT');
      expect(await refuse({ ...good, sha256: 'abc' })).toBe('INVALID_ARGUMENT');
      // Nothing was opened by any of them.
      await expect(client.request(Cmd.FW_BEGIN, good)).resolves.toMatchObject({ sessionId: expect.any(Number) });
    } finally {
      client.dispose();
      await transport.close();
    }
  });

  it('FW_STATUS and CAMERA_PREVIEW answer an unknown target with INVALID_ARGUMENT, not a TypeError', async () => {
    const { client, transport } = await connect();
    try {
      await expect(client.request(Cmd.FW_STATUS, { target: 'cam9' })).rejects.toMatchObject({ code: 'INVALID_ARGUMENT' });
      await expect(client.request(Cmd.CAMERA_PREVIEW, { cam: 'cam9' })).rejects.toMatchObject({ code: 'INVALID_ARGUMENT' });
    } finally {
      client.dispose();
      await transport.close();
    }
  });

  it('FW_CHUNK takes chunks in order only: the last chunk alone is BAD_OFFSET', async () => {
    const { client, transport } = await connect();
    try {
      await client.request(Cmd.ENTER_MAINTENANCE, {});
      const begin = await client.request<{ sessionId: number }>(Cmd.FW_BEGIN, good);
      const tail = image.subarray(2048);
      await expect(client.requestBinary(Cmd.FW_CHUNK, chunkFrame(begin.sessionId, 2048, tail))).rejects.toMatchObject({
        code: 'BAD_OFFSET',
      });
      await expect(client.request(Cmd.FW_END, {})).rejects.toMatchObject({ code: 'SHORT_IMAGE' });
      await client.requestBinary(Cmd.FW_CHUNK, chunkFrame(begin.sessionId, 0, image.subarray(0, 2048)));
      await client.requestBinary(Cmd.FW_CHUNK, chunkFrame(begin.sessionId, 2048, tail));
      await expect(client.request(Cmd.FW_END, {})).resolves.toMatchObject({ verified: true });
    } finally {
      client.dispose();
      await transport.close();
    }
  });

  it('SOUND_CHUNK refuses a gap and keeps the session for the missing bytes', async () => {
    const { client, transport } = await connect();
    try {
      const begin = await client.request<{ sessionId: number }>(Cmd.SOUND_BEGIN, { id: 'snd-gap', name: 'gap', sizeBytes: 64 });
      const half = new Uint8Array(32);
      await expect(client.requestBinary(Cmd.SOUND_CHUNK, chunkFrame(begin.sessionId, 32, half))).rejects.toMatchObject({
        code: 'BAD_OFFSET',
      });
      await expect(client.requestBinary(Cmd.SOUND_CHUNK, chunkFrame(begin.sessionId, 0, half))).resolves.toMatchObject({
        received: 32,
      });
    } finally {
      client.dispose();
      await transport.close();
    }
  });
});

describe('mock device timers', () => {
  function raw(dev: MockKinoDevice) {
    const out = new FrameDecoder();
    const replies: Array<{ type: number; flags: number; body: unknown }> = [];
    dev.attach(
      (b) => {
        for (const f of out.push(b)) {
          if (f.flags & FrameFlags.EVENT) continue;
          let body: unknown = null;
          try {
            body = decodeJson(f.payload);
          } catch {
            body = null;
          }
          replies.push({ type: f.type, flags: f.flags, body });
        }
      },
      () => {},
    );
    let seq = 1;
    const send = (cmd: Cmd, payload: Uint8Array) =>
      dev.receive(encodeFrame({ version: PROTOCOL_VERSION, type: cmd, flags: FrameFlags.NONE, seq: seq++, payload }));
    return { replies, send };
  }

  it('a camera update finishes after the host hangs up on the FW_END ack', () => {
    vi.useFakeTimers();
    try {
      const dev = new MockKinoDevice({ seed: 3, ambientCaptures: false });
      const { replies, send } = raw(dev);
      const image = new Uint8Array(1024).fill(7);
      send(Cmd.ENTER_MAINTENANCE, encodeJson({}));
      vi.advanceTimersByTime(200);
      send(Cmd.FW_BEGIN, encodeJson({ target: 'cam2', size: image.length, sha256: sha256Hex(image), version: '7.7.7' }));
      vi.advanceTimersByTime(200);
      const sessionId = (replies.at(-1)?.body as { sessionId: number }).sessionId;
      send(Cmd.FW_CHUNK, chunkFrame(sessionId, 0, image));
      vi.advanceTimersByTime(200);
      send(Cmd.FW_END, encodeJson({}));
      vi.advanceTimersByTime(200);
      expect(replies.at(-1)?.body).toMatchObject({ verified: true });

      dev.detach();
      vi.advanceTimersByTime(10_000);
      expect(dev.twinSnapshot().cams.cam2.fw).toBe('7.7.7');
    } finally {
      vi.useRealTimers();
    }
  });

  it('fired timers do not pile up', () => {
    vi.useFakeTimers();
    try {
      const dev = new MockKinoDevice({ seed: 3, ambientCaptures: false });
      const { send } = raw(dev);
      for (let i = 0; i < 200; i++) send(Cmd.GET_DEVICE_INFO, encodeJson({}));
      vi.advanceTimersByTime(5_000);
      const held = dev as unknown as { timers: Set<unknown>; captureTimers: Set<unknown> };
      expect(held.timers.size).toBe(0);
      expect(held.captureTimers.size).toBe(0);
      dev.detach();
    } finally {
      vi.useRealTimers();
    }
  });
});
