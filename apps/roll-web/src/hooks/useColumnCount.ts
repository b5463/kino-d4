import { useEffect, useState } from 'react';

/**
 * One photograph per row on a phone; two on a tablet, three on a laptop,
 * four on a wide desktop. A 4:3 tile is a third of 1440 px = 480 px wide and
 * a quarter of 1920 px = 480 px wide, so the tile never shrinks as the window
 * grows past a laptop - it gains a column instead.
 *
 * The stream is full-bleed at every width: `roll.css` caps the page chrome at
 * 900 px and says in its own comment that the stream is not part of that. So a
 * column really is a quarter of the window on a wide screen and keeps growing
 * with it, which is why `TILE_SIZES` — which must agree with this — carries a
 * pixel ceiling rather than bare `vw`.
 */
export const COLUMN_BREAKPOINTS: readonly [query: string, columns: number][] = [
  ['(min-width: 3200px)', 8],
  ['(min-width: 2400px)', 6],
  ['(min-width: 2000px)', 5],
  ['(min-width: 1600px)', 4],
  ['(min-width: 1100px)', 3],
  ['(min-width: 720px)', 2],
];

export function useColumnCount(): number {
  const pick = (): number => {
    if (typeof window.matchMedia !== 'function') return 1;
    for (const [query, columns] of COLUMN_BREAKPOINTS) {
      if (window.matchMedia(query).matches) return columns;
    }
    return 1;
  };
  const [columns, setColumns] = useState(pick);

  useEffect(() => {
    if (typeof window.matchMedia !== 'function') return;
    const media = COLUMN_BREAKPOINTS.map(([query]) => window.matchMedia(query));
    const changed = (): void => setColumns(pick());
    for (const entry of media) entry.addEventListener('change', changed);
    return () => {
      for (const entry of media) entry.removeEventListener('change', changed);
    };
  }, []);

  return columns;
}
