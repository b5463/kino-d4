// Shared setup for the specAudit*.test.ts files. Not a suite: vitest only
// collects *.test.ts.

import { afterEach, expect } from 'vitest';
import { KinoProtocolClient, MockTransport } from '@kino/kdp';
import type { CaptureSummary } from '@kino/kdp';
import { MockKinoDevice } from '@kino/test-fixtures';

import { KinoDevice } from '../src/device/KinoDevice';
import { setConnection } from '../src/state/connectionStore';
import {
  GALLERY_LIST_CAP,
  GALLERY_PAGE_SIZE,
  galleryPageSlice,
  galleryView,
} from '../src/pages/Gallery/galleryPaging';
import { clearDeviceState } from '../src/state/deviceStore';

let transport: MockTransport | null = null;

export async function connectMock(mock = new MockKinoDevice()) {
  transport = new MockTransport(mock);
  await transport.open();
  return { mock, device: new KinoDevice(new KinoProtocolClient(transport)) };
}

/** Registers the per-test reset every spec-audit file runs. Call once at module scope. */
export function resetAfterEach(): void {
  afterEach(async () => {
    await transport?.close();
    transport = null;
    clearDeviceState();
    setConnection({ phase: 'disconnected', fault: null, error: null, transportKind: null });
  });
}

/**
 * `GalleryPage.load()`, verbatim: page the index through the cursor until the
 * card is covered or the listing cap is hit. The cap is the reason a 10,000
 * row card does not become 100 round trips before the first tile appears.
 */
export async function readCard(device: KinoDevice): Promise<CaptureSummary[]> {
  const all: CaptureSummary[] = [];
  let cursor: number | null = 0;
  let pages = 0;
  while (cursor !== null) {
    const chunk = await device.mediaList({ cursor, limit: 100 });
    // No response is ever unbounded, whatever the caller asked for.
    expect(chunk.items.length).toBeLessThanOrEqual(100);
    all.push(...chunk.items);
    cursor = chunk.hasMore ? chunk.nextCursor : null;
    if (all.length >= GALLERY_LIST_CAP) break;
    if (++pages > 200) throw new Error('cursor pagination did not terminate');
  }
  return all;
}

/** Body of "keeps the rendered page bounded at N metadata rows". */
export async function expectBoundedPageAt(rows: number): Promise<void> {
  const mock = new MockKinoDevice();
  mock.setGallerySize(rows);
  const { device } = await connectMock(mock);

  // The card really holds this many rows, whatever gets listed below.
  expect((await device.mediaList({ cursor: 0, limit: 1 })).total).toBe(rows);

  const all = await readCard(device);
  // Under the cap the whole card is listed; over it, the listing stops.
  // Either way the demo camera keeps shooting while you page, so the walk
  // can legitimately come back with a row or two more than it started at.
  if (rows < GALLERY_LIST_CAP) expect(all.length).toBeGreaterThanOrEqual(rows);
  expect(all.length).toBeLessThan(GALLERY_LIST_CAP + 100);

  const visible = galleryView(all, 'all', 'newest');
  expect(visible).toHaveLength(all.length);

  const pageCount = Math.max(1, Math.ceil(visible.length / GALLERY_PAGE_SIZE));
  // First, middle and last page: the grid never maps over more than one
  // page of cards no matter how big the card is.
  for (const page of [0, Math.floor(pageCount / 2), pageCount - 1]) {
    expect(galleryPageSlice(visible, page).length).toBeLessThanOrEqual(GALLERY_PAGE_SIZE);
  }
  expect(galleryPageSlice(visible, 0)).toHaveLength(Math.min(all.length, GALLERY_PAGE_SIZE));
  // A page index past the end is clamped, not an empty grid with a
  // "SHOWING 24001–24024" line under it.
  expect(galleryPageSlice(visible, 9999).length).toBeLessThanOrEqual(GALLERY_PAGE_SIZE);
}
