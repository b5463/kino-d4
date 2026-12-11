// The card index walk both galleries share, and the guard that keeps a burst
// of capture events from starting one walk each on the same serial link.
import { describe, expect, it } from 'vitest';
import type { CaptureSummary, MediaListRequest, MediaListResponse } from '@kino/kdp';
import { readCardIndex, singleFlight } from '../src/device/cardIndex';

function card(count: number) {
  const requests: MediaListRequest[] = [];
  const rows = Array.from({ length: count }, (_, i) => ({ id: `WG${String(i).padStart(6, '0')}` }) as CaptureSummary);
  return {
    requests,
    async mediaList(req: MediaListRequest = {}): Promise<MediaListResponse> {
      requests.push(req);
      const cursor = req.cursor ?? 0;
      const limit = req.limit ?? 50;
      const items = rows.slice(cursor, cursor + limit);
      const next = cursor + items.length;
      return { items, total: count, hasMore: next < count, nextCursor: next < count ? next : null } as MediaListResponse;
    },
  };
}

describe('readCardIndex', () => {
  it('follows the cursor until the card is covered and reports the card total', async () => {
    const dev = card(120);
    const index = await readCardIndex(dev, { limit: 50, cap: 5000 });
    expect(index.items).toHaveLength(120);
    expect(index.total).toBe(120);
    expect(dev.requests.map((r) => r.cursor)).toEqual([0, 50, 100]);
  });

  it('stops once the cap is held, on a page boundary', async () => {
    const dev = card(500);
    const index = await readCardIndex(dev, { limit: 50, cap: 100 });
    expect(index.items).toHaveLength(100);
    expect(index.total).toBe(500);
    expect(dev.requests).toHaveLength(2);
  });

  it('stops asking when the reader has gone', async () => {
    const dev = card(500);
    let alive = true;
    const index = await readCardIndex(dev, {
      limit: 50,
      cap: 5000,
      alive: () => {
        const was = alive;
        alive = false;
        return was;
      },
    });
    expect(dev.requests).toHaveLength(1);
    expect(index.items).toHaveLength(50);
  });
});

describe('singleFlight', () => {
  function gated() {
    const started: string[] = [];
    const releases: (() => void)[] = [];
    const run = (mode: string) =>
      new Promise<void>((resolve) => {
        started.push(mode);
        releases.push(resolve);
      });
    return { started, releases, run };
  }
  const settle = () => new Promise((r) => setTimeout(r, 0));

  it('folds a burst during a run into one follow-up run', async () => {
    const g = gated();
    const load = singleFlight(g.run, (a, b) => (a === 'replace' || b === 'replace' ? 'replace' : 'merge'));
    const first = load('replace');
    const burst = [load('merge'), load('merge'), load('merge')];
    expect(g.started).toEqual(['replace']);

    g.releases[0]();
    await first;
    await settle();
    // One more walk for the three events, not three.
    expect(g.started).toEqual(['replace', 'merge']);

    g.releases[1]();
    await Promise.all(burst);
    await settle();
    expect(g.started).toHaveLength(2);
  });

  it('lets a queued replace outrank a queued merge', async () => {
    const g = gated();
    const load = singleFlight(g.run, (a, b) => (a === 'replace' || b === 'replace' ? 'replace' : 'merge'));
    void load('merge');
    void load('merge');
    void load('replace');
    g.releases[0]();
    await settle();
    expect(g.started).toEqual(['merge', 'replace']);
    g.releases[1]();
  });

  it('keeps draining after a run that throws', async () => {
    const started: number[] = [];
    const load = singleFlight<number>(
      async (n) => {
        started.push(n);
        if (n === 1) throw new Error('walk failed');
      },
      (_a, b) => b,
    );
    await load(1);
    await load(2);
    expect(started).toEqual([1, 2]);
  });
});

describe('a long card is shown as it is read', () => {
  it('hands over the rows so far after every page', async () => {
    const dev = card(40);
    const seen: [number, number | null][] = [];
    await readCardIndex(dev, { limit: 16, cap: 5000, onPage: (items, total) => seen.push([items.length, total]) });
    expect(seen).toEqual([
      [16, 40],
      [32, 40],
      [40, 40],
    ]);
  });
  it('stops on the page that reaches a row the reader already has', async () => {
    const dev = card(100);
    const { items } = await readCardIndex(dev, { limit: 16, cap: 5000, until: (page) => page.some((p) => p.id === 'WG000020') });
    expect(dev.requests).toHaveLength(2);
    expect(items).toHaveLength(32);
  });
});
