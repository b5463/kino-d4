// request() re-sends a timed-out command only when it is in RETRYABLE_READS.
// A read that is sent twice costs one round trip. A capture, a config write or
// a delete that is sent twice runs twice on the device.
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import {
  Cmd,
  FrameDecoder,
  FrameFlags,
  KinoProtocolClient,
  KinoTimeoutError,
  PROTOCOL_VERSION,
  encodeFrame,
  encodeJson,
} from '../src/index';
import type { Frame, Transport } from '../src/index';

const TIMEOUT_MS = 100;
/** Past the retry delay and a second full timeout, with room to spare. */
const SETTLE_MS = 10 * TIMEOUT_MS;

/** Records every frame the host writes; `onFrame` decides what comes back. */
class RecordingTransport implements Transport {
  readonly kind = 'mock' as const;
  readonly seen: Frame[] = [];
  private dataCb: ((data: Uint8Array) => void) | null = null;
  private readonly outbound = new FrameDecoder();
  onFrame: (frame: Frame, nth: number) => Uint8Array | null = () => null;

  open = async (): Promise<void> => {};
  close = async (): Promise<void> => {};
  onData(cb: (data: Uint8Array) => void): void {
    this.dataCb = cb;
  }
  onClose(): void {}
  async write(data: Uint8Array): Promise<void> {
    for (const frame of this.outbound.push(data)) {
      this.seen.push(frame);
      const reply = this.onFrame(frame, this.seen.length);
      if (reply) queueMicrotask(() => this.dataCb?.(reply));
    }
  }
}

function reply(frame: Frame, body: unknown): Uint8Array {
  return encodeFrame({
    version: PROTOCOL_VERSION,
    type: frame.type,
    flags: FrameFlags.RESPONSE,
    seq: frame.seq,
    payload: encodeJson(body),
  });
}

beforeEach(() => {
  vi.useFakeTimers();
});

afterEach(() => {
  vi.useRealTimers();
});

describe('request retry on timeout', () => {
  it.each([
    ['CAMERA_CAPTURE', Cmd.CAMERA_CAPTURE],
    ['SET_CONFIG', Cmd.SET_CONFIG],
    ['MEDIA_DELETE', Cmd.MEDIA_DELETE],
  ] as const)('%s is sent once and never re-sent', async (_name, cmd) => {
    const t = new RecordingTransport(); // the device stays silent
    const client = new KinoProtocolClient(t);

    const outcome = client.request(cmd, {}, TIMEOUT_MS).catch((e: unknown) => e);
    await vi.advanceTimersByTimeAsync(SETTLE_MS);

    expect(await outcome).toBeInstanceOf(KinoTimeoutError);
    expect(t.seen.map((f) => f.type)).toEqual([cmd]);
    expect(client.stats.readRetries).toBe(0);
    expect(client.stats.timeouts).toBe(1);
    client.dispose();
  });

  it('GET_DEVICE_INFO is re-sent once, under a fresh sequence', async () => {
    const t = new RecordingTransport();
    const client = new KinoProtocolClient(t);
    // Silent to the first request, answers the second.
    t.onFrame = (f, nth) => (nth === 2 ? reply(f, { ok: true }) : null);

    const outcome = client.request(Cmd.GET_DEVICE_INFO, undefined, TIMEOUT_MS);
    await vi.advanceTimersByTimeAsync(SETTLE_MS);

    await expect(outcome).resolves.toEqual({ ok: true });
    expect(t.seen.map((f) => f.type)).toEqual([Cmd.GET_DEVICE_INFO, Cmd.GET_DEVICE_INFO]);
    expect(t.seen[1].seq).not.toBe(t.seen[0].seq);
    expect(client.stats.readRetries).toBe(1);
    client.dispose();
  });

  it('a read that times out twice is not sent a third time', async () => {
    const t = new RecordingTransport();
    const client = new KinoProtocolClient(t);

    const outcome = client.request(Cmd.GET_DEVICE_INFO, undefined, TIMEOUT_MS).catch((e: unknown) => e);
    await vi.advanceTimersByTimeAsync(SETTLE_MS);

    expect(await outcome).toBeInstanceOf(KinoTimeoutError);
    expect(t.seen).toHaveLength(2);
    expect(client.stats.readRetries).toBe(1);
    client.dispose();
  });
});
