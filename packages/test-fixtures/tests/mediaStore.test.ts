// The demo card must list the same bytes on a replay, and must not keep every
// frame it ever synthesized.
import { afterEach, describe, expect, it, vi } from 'vitest';
import { LruCache, MockMediaStore } from '../src/MockMediaStore';

const NOW = 1_755_244_800_000;

afterEach(() => {
  vi.useRealTimers();
  vi.restoreAllMocks();
});

describe('MockMediaStore determinism', () => {
  it('dates the gallery off the injected clock, not the wall clock', () => {
    vi.useFakeTimers();
    vi.setSystemTime(NOW);
    const a = new MockMediaStore({ now: () => NOW }).list();
    vi.setSystemTime(NOW + 3_600_000);
    const b = new MockMediaStore({ now: () => NOW }).list();
    expect(b).toEqual(a);
  });

  it('a live capture lists the same timestamp and skew whatever Math.random says', async () => {
    const take = async (r: number) => {
      vi.spyOn(Math, 'random').mockReturnValue(r);
      const store = new MockMediaStore({ now: () => NOW });
      store.setMediaInfoAsShipped(false);
      const id = store.addLiveCapture(7, 'wiggle', ['party-neg'], true);
      const info = await store.info(id);
      vi.restoreAllMocks();
      return info;
    };
    const a = await take(0.1);
    const b = await take(0.9);
    expect(a?.ts).toBe(NOW);
    expect(b).toEqual(a);
  });
});

describe('MockMediaStore cache', () => {
  it('LruCache drops the least recently used entry', () => {
    const c = new LruCache<string, number>(2);
    c.set('a', 1);
    c.set('b', 2);
    c.get('a');
    c.set('c', 3);
    expect(c.get('b')).toBeUndefined();
    expect(c.get('a')).toBe(1);
    expect(c.get('c')).toBe(3);
    expect(c.size).toBe(2);
  });

  it('an evicted frame comes back byte for byte, and live frames are never evicted', async () => {
    const store = new MockMediaStore({ now: () => NOW });
    store.resize(300);
    const live = new Uint8Array([0xff, 0xd8, 1, 2, 3, 0xff, 0xd9]);
    const liveId = store.addLiveCapture(9001, 'wiggle', ['party-neg'], true, { frames: [live, null, null, null] });
    const ids = store.list().map((c) => c.id).filter((id) => id !== liveId);
    const first = await store.fileBytesByIndex(ids[0]!, 0);
    // Far more frames than the cache holds.
    for (const id of ids.slice(1, 200)) await store.fileBytesByIndex(id, 0);
    expect(await store.fileBytesByIndex(ids[0]!, 0)).toEqual(first);
    expect(await store.fileBytesByIndex(liveId, 0)).toBe(live);
  });
});
