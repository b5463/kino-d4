// @vitest-environment jsdom

import { act } from 'react';
import { createRoot, type Root } from 'react-dom/client';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import type { CaptureView, RollApi } from '../src/api/client';
import { useLoadMoreAtEnd } from '../src/hooks/useLoadMoreAtEnd';
import { useRollFeed, type RollFeedState } from '../src/hooks/useRollFeed';

const reactTestGlobal = globalThis as typeof globalThis & { IS_REACT_ACT_ENVIRONMENT?: boolean };
reactTestGlobal.IS_REACT_ACT_ENVIRONMENT = true;

function capture(captureId: string, capturedAt: string): CaptureView {
  return {
    captureId,
    mode: 'single',
    look: null,
    capturedAt,
    createdAt: capturedAt,
    frameCount: 1,
    resolution: '1600x1200',
    status: 'ready',
    playback: null,
    assets: [],
  };
}

function apiWith(listCaptures: RollApi['listCaptures']): RollApi {
  return {
    getRoll: vi.fn(),
    submitPin: vi.fn(),
    listCaptures,
    getCapture: vi.fn(),
    assetUrl: (id) => `/api/assets/${id}/content`,
    react: vi.fn(),
    requestRender: vi.fn(),
    listPicks: vi.fn().mockResolvedValue({ captures: [], hearts: new Map() }),
    events: vi.fn(),
  };
}

/** The feed page's wiring with the guest parked at the bottom of the list. */
function Harness({ api, observed }: { api: RollApi; observed: { feed: RollFeedState | null } }) {
  const feed = useRollFeed('party', api);
  observed.feed = feed;
  useLoadMoreAtEnd({
    active: true,
    atEnd: feed.captures.length > 0,
    hasMore: feed.hasMore,
    loadMoreError: feed.loadMoreError,
    loadMore: feed.loadMore,
  });
  return <p>{feed.captures.length}</p>;
}

const settle = async (): Promise<void> => {
  for (let turn = 0; turn < 20; turn += 1) {
    await act(async () => {
      await new Promise((resolve) => setTimeout(resolve, 0));
    });
  }
};

describe('load more at the end of the feed', () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeEach(() => {
    container = document.createElement('div');
    document.body.append(container);
    root = createRoot(container);
  });

  afterEach(async () => {
    await act(async () => root.unmount());
    container.remove();
  });

  it('asks once for a page that fails, then waits for the guest', async () => {
    const first = { items: [capture('cap_2', '2026-08-14T20:02:00.000Z')], hasMore: true, nextCursor: 'c1' };
    const second = { items: [capture('cap_1', '2026-08-14T20:01:00.000Z')], hasMore: false, nextCursor: null };
    const listCaptures = vi
      .fn()
      .mockResolvedValueOnce(first)
      .mockRejectedValue(new Error('offline'));
    const observed: { feed: RollFeedState | null } = { feed: null };

    await act(async () => {
      root.render(<Harness api={apiWith(listCaptures)} observed={observed} />);
    });
    await settle();

    // The first page and one attempt at the second. It used to keep asking.
    expect(listCaptures).toHaveBeenCalledTimes(2);
    expect(observed.feed?.loadMoreError?.message).toBe('offline');

    // "Try again" is the guest's request; when it works the trigger resumes.
    listCaptures.mockResolvedValue(second);
    await act(async () => {
      await observed.feed?.loadMore();
    });
    await settle();
    expect(listCaptures).toHaveBeenCalledTimes(3);
    expect(observed.feed?.loadMoreError).toBeNull();
    expect(container.textContent).toBe('2');
  });

  it('keeps paging while pages arrive', async () => {
    const listCaptures = vi
      .fn()
      .mockResolvedValueOnce({ items: [capture('cap_3', '2026-08-14T20:03:00.000Z')], hasMore: true, nextCursor: 'c1' })
      .mockResolvedValueOnce({ items: [capture('cap_2', '2026-08-14T20:02:00.000Z')], hasMore: true, nextCursor: 'c2' })
      .mockResolvedValueOnce({ items: [capture('cap_1', '2026-08-14T20:01:00.000Z')], hasMore: false, nextCursor: null });
    const observed: { feed: RollFeedState | null } = { feed: null };

    await act(async () => {
      root.render(<Harness api={apiWith(listCaptures)} observed={observed} />);
    });
    await settle();

    expect(listCaptures).toHaveBeenCalledTimes(3);
    expect(container.textContent).toBe('3');
  });
});
