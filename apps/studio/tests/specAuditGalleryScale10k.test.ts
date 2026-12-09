// Spec-audit sweep (Task 13) — the 02/07 checklist items that had no test.
// This file: gallery scale at 10,000 metadata rows, the slowest case of the sweep.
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

import { describe, it } from 'vitest';

import { expectBoundedPageAt, resetAfterEach } from './specAudit.helper';

resetAfterEach();

// ---------------------------------------------------------------------------
// 07 §16 — gallery scale: 0 / 60 / 2,000 / 10,000 metadata rows
// ---------------------------------------------------------------------------

describe('07 §16 — gallery scale', () => {
  it('keeps the rendered page bounded at 10000 metadata rows', async () => {
    await expectBoundedPageAt(10000);
  }, 120000);
});
