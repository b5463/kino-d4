// The receive path must survive bad input: a frame that is not JSON, a
// subscriber that throws, a false magic in line noise. Each of these used to
// cost every frame behind it.
import { afterEach, describe, expect, it, vi } from 'vitest';
import {
  Cmd,
  Evt,
  FrameDecoder,
  FrameFlags,
  KinoCommandError,
  KinoProtocolClient,
  PARTIAL_FRAME_MAX_AGE_MS,
  PROTOCOL_VERSION,
  TWIN_PARTIAL_FRAME_MAX_AGE_MS,
  encodeFrame,
  encodeJson,
} from '../src/index';
import type { Frame, KinoProtocolClientOptions, Transport } from '../src/index';

const NOT_JSON = new Uint8Array([0x7b, 0x6f, 0x6f, 0x70, 0x73]); // "{oops"

/** A false `KI` header announcing 1000 payload bytes that never arrive. */
function falseMagic(): Uint8Array {
  const b = new Uint8Array(14);
  b[0] = 0x4b;
  b[1] = 0x49;
  new DataView(b.buffer).setUint32(10, 1000, true);
  return b;
}

function concat(...parts: Uint8Array[]): Uint8Array {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let at = 0;
  for (const p of parts) {
    out.set(p, at);
    at += p.length;
  }
  return out;
}

function eventFrame(type: Evt, payload: Uint8Array): Uint8Array {
  return encodeFrame({ version: PROTOCOL_VERSION, type, flags: FrameFlags.EVENT, seq: 0, payload });
}

/** Hands every host frame to `onFrame`, which answers with raw bytes. */
class LoopTransport implements Transport {
  readonly kind = 'mock' as const;
  private dataCb: ((data: Uint8Array) => void) | null = null;
  private readonly outbound = new FrameDecoder();
  onFrame: (frame: Frame) => Uint8Array | null = () => null;

  open = async (): Promise<void> => {};
  close = async (): Promise<void> => {};
  onData(cb: (data: Uint8Array) => void): void {
    this.dataCb = cb;
  }
  onClose(): void {}
  async write(data: Uint8Array): Promise<void> {
    for (const frame of this.outbound.push(data)) {
      const reply = this.onFrame(frame);
      if (reply) queueMicrotask(() => this.dataCb?.(reply));
    }
  }
  feed(data: Uint8Array) {
    this.dataCb?.(data);
  }
}

function reply(frame: Frame, payload: Uint8Array, flags = FrameFlags.RESPONSE): Uint8Array {
  return encodeFrame({ version: PROTOCOL_VERSION, type: frame.type, flags, seq: frame.seq, payload });
}

afterEach(() => {
  vi.restoreAllMocks();
});

describe('client receive path', () => {
  it('an event that is not JSON does not cost the response behind it', async () => {
    vi.spyOn(console, 'error').mockImplementation(() => {});
    const t = new LoopTransport();
    const client = new KinoProtocolClient(t);
    client.onEvent(Evt.LOG, () => {});
    t.onFrame = (f) => concat(eventFrame(Evt.LOG, NOT_JSON), reply(f, encodeJson({ ok: true })));

    await expect(client.request(Cmd.SET_CONFIG, {}, 200)).resolves.toEqual({ ok: true });
  });

  it('a throwing subscriber starves neither the other subscribers nor the response', async () => {
    vi.spyOn(console, 'error').mockImplementation(() => {});
    const t = new LoopTransport();
    const client = new KinoProtocolClient(t);
    const seen: unknown[] = [];
    client.onEvent(Evt.LOG, () => {
      throw new Error('subscriber bug');
    });
    client.onEvent(Evt.LOG, (p) => seen.push(p));
    t.onFrame = (f) => concat(eventFrame(Evt.LOG, encodeJson({ n: 1 })), reply(f, encodeJson({ ok: true })));

    await expect(client.request(Cmd.SET_CONFIG, {}, 200)).resolves.toEqual({ ok: true });
    expect(seen).toEqual([{ n: 1 }]);
  });

  it('an ERROR response that is not JSON still rejects the request', async () => {
    const t = new LoopTransport();
    const client = new KinoProtocolClient(t);
    t.onFrame = (f) => reply(f, NOT_JSON, FrameFlags.RESPONSE | FrameFlags.ERROR);

    const err = await client.request(Cmd.SET_CONFIG, {}, 200).catch((e: unknown) => e);
    expect(err).toBeInstanceOf(KinoCommandError);
    expect((err as KinoCommandError).code).toBe('ERROR');
  });
});

describe('partial-frame expiry', () => {
  it('the decoder holds real frames behind a false magic until expire()', () => {
    const dec = new FrameDecoder();
    const real = eventFrame(Evt.LOG, encodeJson({ n: 1 }));
    expect(dec.push(concat(falseMagic(), real))).toEqual([]);

    const freed = dec.expire();
    expect(freed).toHaveLength(1);
    expect(freed[0].type).toBe(Evt.LOG);
    // One discarded false frame is one resync, not two.
    expect(dec.stats.resyncs).toBe(1);
    expect(dec.stats.discardedBytes).toBe(14);
  });

  it('expire() is a no-op with nothing pending, and leaves a lone first magic byte alone', () => {
    const dec = new FrameDecoder();
    expect(dec.expire()).toEqual([]);
    dec.push(new Uint8Array([0x4b]));
    expect(dec.expire()).toEqual([]);
    expect(dec.stats.resyncs).toBe(0);
    // The byte is still the start of the next frame.
    const real = eventFrame(Evt.LOG, encodeJson({}));
    expect(dec.push(real.subarray(1))).toHaveLength(1);
  });

  it('a reply behind a false magic arrives once the line has been quiet 250 ms', async () => {
    vi.useFakeTimers();
    try {
      const t = new LoopTransport();
      const client = new KinoProtocolClient(t);
      t.onFrame = (f) => concat(falseMagic(), reply(f, encodeJson({ ok: true })));

      let settled: unknown = null;
      void client.request(Cmd.SET_CONFIG, {}, 2000).then((v) => (settled = v));
      await vi.advanceTimersByTimeAsync(200);
      expect(settled).toBeNull();
      await vi.advanceTimersByTimeAsync(100);
      // Released by the quiet-line timer, long before the request timeout.
      expect(settled).toEqual({ ok: true });
      expect(client.stats.timeouts).toBe(0);
      expect(client.stats.resyncs).toBe(1);
      client.dispose();
      expect(vi.getTimerCount()).toBe(0);
    } finally {
      vi.useRealTimers();
    }
  });

  it('waits the longer twin limit on a twin transport, and the option overrides it', async () => {
    vi.useFakeTimers();
    try {
      const run = (kind: 'mock' | 'twin', options: KinoProtocolClientOptions = {}) => {
        const t = new LoopTransport();
        Object.defineProperty(t, 'kind', { value: kind });
        const client = new KinoProtocolClient(t, options);
        t.onFrame = (f) => concat(falseMagic(), reply(f, encodeJson({ ok: true })));
        let settled: unknown = null;
        // dispose() rejects a request still waiting; that is not under test.
        void client
          .request(Cmd.SET_CONFIG, {}, 5000)
          .then((v) => (settled = v))
          .catch(() => {});
        const settledAfter = async (ms: number): Promise<unknown> => {
          await vi.advanceTimersByTimeAsync(ms);
          return settled;
        };
        return { client, settledAfter };
      };

      const twin = run('twin');
      expect(await twin.settledAfter(TWIN_PARTIAL_FRAME_MAX_AGE_MS - 100)).toBeNull();
      expect(await twin.settledAfter(200)).toEqual({ ok: true });
      twin.client.dispose();

      const off = run('mock', { partialFrameMaxAgeMs: null });
      expect(await off.settledAfter(PARTIAL_FRAME_MAX_AGE_MS * 4)).toBeNull();
      expect(vi.getTimerCount()).toBe(1); // only the request timeout
      off.client.dispose();
    } finally {
      vi.useRealTimers();
    }
  });

  it('does not expire a frame that is still arriving', () => {
    const t = new LoopTransport();
    const client = new KinoProtocolClient(t);
    const seen: unknown[] = [];
    client.onEvent(Evt.LOG, (p) => seen.push(p));
    const real = eventFrame(Evt.LOG, encodeJson({ n: 2 }));
    t.feed(real.subarray(0, 10));
    expect(client.expireStalePartialFrame()).toBe(0);
    t.feed(real.subarray(10));
    expect(seen).toEqual([{ n: 2 }]);
  });
});
