// TwinBusTransport must release its carrier on every way out, and
// bridgeTwinChannel must not leave a channel behind when the relay is down.
import { afterEach, describe, expect, it, vi } from 'vitest';
import { TwinBusTransport } from '../src/transport/TwinBusTransport';
import { bridgeTwinChannel } from '../src/transport/WebSocketTransport';
import type { TwinWireBus, TwinWireMsg } from '../src/transport/twinWire';

class FakeBus implements TwinWireBus {
  readonly subscribers = new Set<(msg: TwinWireMsg) => void>();
  readonly downs = new Set<(reason: string) => void>();
  closeCalls = 0;

  post(msg: TwinWireMsg): void {
    if (msg.t === 'connect') {
      const client = msg.client;
      queueMicrotask(() => this.deliver({ t: 'accept', client }));
    }
  }
  subscribe(cb: (msg: TwinWireMsg) => void): () => void {
    this.subscribers.add(cb);
    return () => this.subscribers.delete(cb);
  }
  onDown(cb: (reason: string) => void): () => void {
    this.downs.add(cb);
    return () => this.downs.delete(cb);
  }
  close(): void {
    this.closeCalls++;
  }
  deliver(msg: TwinWireMsg) {
    for (const cb of [...this.subscribers]) cb(msg);
  }
  drop(reason: string) {
    for (const cb of [...this.downs]) cb(reason);
  }
}

/** A transport that records the client id it connected with, per bus. */
function harness() {
  const buses: FakeBus[] = [];
  const clients: string[] = [];
  const transport = new TwinBusTransport(async () => {
    const bus = new FakeBus();
    const post = bus.post.bind(bus);
    bus.post = (msg) => {
      if (msg.t === 'connect') clients.push(msg.client);
      post(msg);
    };
    buses.push(bus);
    return bus;
  });
  return { transport, buses, clients };
}

afterEach(() => {
  vi.unstubAllGlobals();
});

describe('TwinBusTransport teardown', () => {
  it('a Twin-initiated close releases the bus and the transport can reopen', async () => {
    const { transport, buses, clients } = harness();
    const closes: Array<string | undefined> = [];
    transport.onClose((r) => closes.push(r));
    await transport.open();

    buses[0].deliver({ t: 'close', client: clients[0], reason: 'Device rebooted' });
    expect(closes).toEqual(['Device rebooted']);
    expect(buses[0].closeCalls).toBe(1);
    expect(buses[0].subscribers.size).toBe(0);
    expect(buses[0].downs.size).toBe(0);

    await transport.open();
    expect(buses).toHaveLength(2);
    await transport.close();
    expect(buses[1].closeCalls).toBe(1);
  });

  it('a carrier drop releases the bus', async () => {
    const { transport, buses } = harness();
    const closes: Array<string | undefined> = [];
    transport.onClose((r) => closes.push(r));
    await transport.open();

    buses[0].drop('Twin bridge connection lost');
    expect(closes).toEqual(['Twin bridge connection lost']);
    expect(buses[0].closeCalls).toBe(1);
    expect(buses[0].subscribers.size).toBe(0);
    // close() after the drop stays silent: the caller was already told.
    await transport.close();
    expect(closes).toHaveLength(1);
  });
});

describe('bridgeTwinChannel', () => {
  it('opens no channel when the relay cannot be reached', async () => {
    let opened = 0;
    let closed = 0;
    class CountingChannel {
      constructor() {
        opened++;
      }
      postMessage() {}
      addEventListener() {}
      removeEventListener() {}
      close() {
        closed++;
      }
    }
    vi.stubGlobal('BroadcastChannel', CountingChannel);

    await expect(bridgeTwinChannel({ url: 'ws://127.0.0.1:59998' })).rejects.toThrow(/Twin bridge/);
    expect(opened - closed).toBe(0);
  });
});
