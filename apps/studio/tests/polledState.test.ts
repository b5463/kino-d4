// Poller writes: a tick that reads the same values must not re-render every
// page on the device store, and poll health lives in its own store.
import { afterEach, describe, expect, it } from 'vitest';
import type { CameraInfo } from '@kino/kdp';
import { clearDeviceState, pollFailed, pollSucceeded, setPolledState, useDeviceStore, usePollStore } from '../src/state/deviceStore';

const cam = (online: boolean) => ({ id: 'cam1', online, sensor: 'OV3660', firmware: '0.4.56', state: 'ready' }) as unknown as CameraInfo;

afterEach(() => clearDeviceState());

describe('setPolledState', () => {
  it('keeps the held object when the new answer reads the same', () => {
    setPolledState({ cameras: [cam(true)] });
    const held = useDeviceStore.getState().cameras;
    let writes = 0;
    const unsub = useDeviceStore.subscribe(() => writes++);
    setPolledState({ cameras: [cam(true)] });
    unsub();
    expect(writes).toBe(0);
    expect(useDeviceStore.getState().cameras).toBe(held);
  });

  it('stores a value that changed', () => {
    setPolledState({ cameras: [cam(true)] });
    setPolledState({ cameras: [cam(false)] });
    expect(useDeviceStore.getState().cameras[0].online).toBe(false);
  });

  it('writes only the keys that moved', () => {
    setPolledState({ cameras: [cam(true)], stats: null });
    const held = useDeviceStore.getState().cameras;
    setPolledState({ cameras: [cam(true)], stats: { uptimeS: 5 } as never });
    expect(useDeviceStore.getState().cameras).toBe(held);
    expect(useDeviceStore.getState().stats).toEqual({ uptimeS: 5 });
  });
});

describe('poll health', () => {
  it('changes without touching the device store', () => {
    let writes = 0;
    const unsub = useDeviceStore.subscribe(() => writes++);
    pollSucceeded();
    pollFailed('timed out');
    unsub();
    expect(writes).toBe(0);
    expect(usePollStore.getState().poll.failures).toBe(1);
    expect(usePollStore.getState().poll.lastError).toBe('timed out');
  });
});
