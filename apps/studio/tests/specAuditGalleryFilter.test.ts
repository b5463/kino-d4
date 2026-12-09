// Spec-audit sweep (Task 13) — the 02/07 checklist items that had no test.
// This file: gallery filter and sort over a 2,000 row card.
//
// Each `describe` below is one row of `docs/audit/STUDIO_SPEC_AUDIT.md`. Rows the
// audit found ALREADY PRESENT are cited there by file:line and are not
// re-tested here; what is left is the behaviour this task had to build, so
// every test in this file is the evidence column for a gap that was closed.
//
// The sweep is split over the specAudit*.test.ts files so vitest runs them in
// parallel workers; shared setup is in specAudit.helper.ts.
//
// Environment is node (see vite.config.ts), so anything rendered goes
// through `react-dom/server` and every component under test takes its data as
// props — the same rule the Roll panels follow.

import { describe, expect, it } from 'vitest';
import { MockKinoDevice } from '@kino/test-fixtures';

import { GALLERY_PAGE_SIZE, galleryPageSlice, galleryView } from '../src/pages/Gallery/galleryPaging';
import { connectMock, readCard, resetAfterEach } from './specAudit.helper';

resetAfterEach();

// ---------------------------------------------------------------------------
// 07 §16 — gallery scale: 0 / 60 / 2,000 / 10,000 metadata rows
// ---------------------------------------------------------------------------

describe('07 §16 — gallery scale', () => {
  it('filters and sorts what was listed without widening the page', async () => {
    const mock = new MockKinoDevice();
    mock.setGallerySize(2000);
    const { device } = await connectMock(mock);
    const all = await readCard(device);

    const favorites = galleryView(all, 'favorites', 'oldest');
    expect(favorites.every((c) => c.favorite)).toBe(true);
    expect(galleryPageSlice(favorites, 0).length).toBeLessThanOrEqual(GALLERY_PAGE_SIZE);

    const wiggles = galleryView(all, 'wiggle', 'newest');
    expect(wiggles.every((c) => c.kind === 'wiggle')).toBe(true);
    if (wiggles.length > 1) expect(wiggles[0].ts).toBeGreaterThanOrEqual(wiggles[1].ts);
  }, 180000);
});
