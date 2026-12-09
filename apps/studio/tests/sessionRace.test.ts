// connectWith against a session that was torn down or replaced while it was
// still opening, and the HELLO budget a Twin gets.
import { afterEach, describe, expect, it, vi } from 'vitest';
import { KinoProtocolClient, MockTransport } from '@kino/kdp';
import type { Transport, TransportKind } from '@kino/kdp';
import { MockKinoDevice } from '@kino/test-fixtures';
import { connectTransport, disconnect, getDevice } from '../src/app/session';
import { setConnection, useConnectionStore } from '../src/state/connectionStore';
import { clearDeviceState } from '../src/state/deviceStore';

/** A transport whose open() waits for the test to let it through. */
class SlowOpen implements Transport {
  readonly kind: TransportKind = 'mock';
  closed = 0;
  private release: () => void = () => {};
  private entered: () => void = () => {};
  /** Resolves once connectWith has reached open(): its generation is taken. */
  readonly opening = new Promise<void>((r) => {
    this.entered = r;
  });
  private readonly inner: MockTransport;
  constructor(device: MockKinoDevice) {
    this.inner = new MockTransport(device);
  }
  async open(): Promise<void> {
    this.entered();
    await new Promise<void>((r) => {
      this.release = r;
    });
    await this.inner.open();
  }
  letThrough(): void {
    this.release();
  }
  async close(): Promise<void> {
    this.closed++;
    await this.inner.close();
  }
  write(data: Uint8Array): Promise<void> {
    return this.inner.write(data);
  }
  onData(cb: (data: Uint8Array) => void): void {
    this.inner.onData(cb);
  }
  onClose(cb: (reason?: string) => void): void {
    this.inner.onClose(cb);
  }
}

afterEach(async () => {
  vi.restoreAllMocks();
  await disconnect();
  clearDeviceState();
  setConnection({ phase: 'disconnected', fault: null, error: null, transportKind: null });
});

describe('a session torn down while its transport was opening', () => {
  it('closes that transport and installs nothing', async () => {
    const slow = new SlowOpen(new MockKinoDevice());
    const pending = connectTransport(() => slow, 'mock');
    await slow.opening;
    // open() is in flight: teardown cannot reach the transport yet.
    await disconnect();
    expect(slow.closed).toBe(0);

    slow.letThrough();
    await pending;
    expect(slow.closed).toBe(1);
    expect(getDevice()).toBeNull();
    expect(useConnectionStore.getState().phase).toBe('disconnected');
  });

  it('does not let the stale connect tear down the session that replaced it', async () => {
    const slow = new SlowOpen(new MockKinoDevice());
    const stale = connectTransport(() => slow, 'mock');
    await slow.opening;
    await connectTransport(() => new MockTransport(new MockKinoDevice()), 'mock');
    expect(useConnectionStore.getState().phase).toBe('connected');
    const live = getDevice();

    slow.letThrough();
    await stale;
    expect(slow.closed).toBe(1);
    expect(getDevice()).toBe(live);
    expect(useConnectionStore.getState().phase).toBe('connected');
  });
});

describe('the HELLO budget', () => {
  it('gives a Twin 2 s per attempt and leaves every other transport on the client default', async () => {
    const hello = vi.spyOn(KinoProtocolClient.prototype, 'hello');
    await connectTransport(() => new MockTransport(new MockKinoDevice()), 'twin');
    expect(hello.mock.calls[0][0]?.timeoutMs).toBe(2000);

    hello.mockClear();
    await connectTransport(() => new MockTransport(new MockKinoDevice()), 'mock');
    expect(hello.mock.calls[0][0]?.timeoutMs).toBeUndefined();
  });
});
