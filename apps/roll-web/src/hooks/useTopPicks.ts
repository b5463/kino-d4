import { useEffect, useState } from 'react';
import { rollApi, type CaptureView, type RollApi } from '../api/client';

/** How often the list is read again while PICKS is open. Hearts arrive from other phones. */
export const TOP_PICKS_REFRESH_MS = 15_000;

export interface TopPicks {
  /** The roll's most hearted photographs, most hearts first. */
  captures: CaptureView[];
  /** Hearts on each, by capture id. */
  hearts: ReadonlyMap<string, number>;
  /** False until the first answer, so "No hearts yet" is not shown over a list that is on its way. */
  loaded: boolean;
}

const EMPTY: TopPicks = { captures: [], hearts: new Map(), loaded: false };

/**
 * PICKS: what the whole roll hearted, not what this phone did (#339).
 *
 * Read when the tab opens, again whenever `version` changes (this guest's own
 * heart), and on a slow timer while it stays open. Not read at all while the
 * tab is closed: most guests never open it. A failed read keeps the last list.
 */
export function useTopPicks(slug: string, active: boolean, version: unknown, api: RollApi = rollApi): TopPicks {
  const [state, setState] = useState<{ slug: string; picks: TopPicks }>({ slug, picks: EMPTY });

  useEffect(() => {
    if (!active) return;
    let stopped = false;
    const read = (): void => {
      void api
        .listPicks(slug)
        .then((picks) => {
          if (!stopped) setState({ slug, picks: { ...picks, loaded: true } });
        })
        .catch(() => {});
    };
    read();
    const timer = setInterval(read, TOP_PICKS_REFRESH_MS);
    return () => {
      stopped = true;
      clearInterval(timer);
    };
  }, [active, api, slug, version]);

  // Another roll's list is never shown under this roll's name.
  return state.slug === slug ? state.picks : EMPTY;
}
