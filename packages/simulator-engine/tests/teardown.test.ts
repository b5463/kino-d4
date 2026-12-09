// Nothing a simulator, a replay or a recorder scheduled may outlive it.
import { describe, expect, it, vi } from 'vitest';
import { Cmd, FrameFlags, PROTOCOL_VERSION, encodeFrame, encodeJson } from '@kino/kdp';
import { TwinSimulator } from '../src/TwinSimulator';
import { SimRecorder } from '../src/recorder';
import type { SimSessionDoc } from '../src/recorder';
import { replaySession } from '../src/replay';

function hello(seq: number): Uint8Array {
  return encodeFrame({ version: PROTOCOL_VERSION, type: Cmd.HELLO, flags: FrameFlags.NONE, seq, payload: encodeJson({ nonce: 1 }) });
}

function bytesToB64(bytes: Uint8Array): string {
  let s = '';
  for (const b of bytes) s += String.fromCharCode(b);
  return btoa(s);
}

describe('teardown', () => {
  it('TwinSimulator.dispose() silences its device', () => {
    vi.useFakeTimers();
    try {
      const sim = new TwinSimulator({ seed: 3 });
      const out: Uint8Array[] = [];
      sim.device.attach(
        (bytes) => out.push(bytes),
        () => {},
      );
      sim.device.receive(hello(1)); // the reply is queued a few ms out
      sim.dispose();
      vi.advanceTimersByTime(5_000);
      expect(out).toEqual([]);
      expect(vi.getTimerCount()).toBe(0);
    } finally {
      vi.useRealTimers();
    }
  });

  it('replaySession cancel() drops the queued deliveries and settles done', async () => {
    vi.useFakeTimers();
    try {
      const doc: SimSessionDoc = {
        schema: 'kino.sim-session',
        version: 1,
        seed: 5,
        profile: 'd4-v1',
        startedAtIso: '2026-01-01T00:00:00.000Z',
        events: [
          { atMs: 100, kind: 'in', b64: bytesToB64(hello(1)) },
          { atMs: 300, kind: 'in', b64: bytesToB64(hello(2)) },
        ],
      };
      const { sim, done, cancel } = replaySession(doc);
      const receive = vi.spyOn(sim.device, 'receive');
      cancel();
      await done;
      sim.dispose();
      vi.advanceTimersByTime(5_000);
      expect(receive).not.toHaveBeenCalled();
      expect(vi.getTimerCount()).toBe(0);
    } finally {
      vi.useRealTimers();
    }
  });

  it('SimRecorder.dispose() unsubscribes from the simulator', () => {
    vi.useFakeTimers();
    try {
      const sim = new TwinSimulator({ seed: 4 });
      const recorder = new SimRecorder(sim);
      recorder.dispose();
      recorder.start();
      sim.powerOn();
      vi.advanceTimersByTime(3_000);
      expect(recorder.stop().events).toEqual([]);
      sim.dispose();
    } finally {
      vi.useRealTimers();
    }
  });

  it('a power sample takes one device snapshot', () => {
    vi.useFakeTimers();
    try {
      const sim = new TwinSimulator({ seed: 6 });
      sim.powerOn();
      vi.advanceTimersByTime(4_000); // past boot
      const snapshot = vi.spyOn(sim.device, 'twinSnapshot');
      vi.advanceTimersByTime(500);
      expect(snapshot).toHaveBeenCalledTimes(1);
      sim.dispose();
    } finally {
      vi.useRealTimers();
    }
  });
});
