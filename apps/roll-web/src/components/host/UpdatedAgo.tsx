import { useEffect, useState } from 'react';
import { Button } from '@kino/design-system';

/**
 * How old the numbers on the dashboard are.
 *
 * Photos arrive over the event stream, but the camera's status and the counts
 * are read on a timer. A page that has stopped reaching the server keeps
 * showing its last answer; this line is what tells the host that the answer is
 * two minutes old and not live.
 */

/** Three missed reads at the dashboard's 15 s interval. */
export const UPDATED_STALE_MS = 45_000;

/** "12 s ago" / "3 min ago" / "2 h ago". */
export function agoWords(ms: number): string {
  const seconds = Math.max(0, Math.floor(ms / 1000));
  if (seconds < 60) return `${String(seconds)} s ago`;
  if (seconds < 3600) return `${String(Math.floor(seconds / 60))} min ago`;
  return `${String(Math.floor(seconds / 3600))} h ago`;
}

export function UpdatedAgo({
  at,
  onRefresh,
  now: fixedNow,
}: {
  /** When the roll was last read from the server; null before the first read. */
  at: number | null;
  onRefresh: () => void;
  /** A fixed clock, for tests. */
  now?: number;
}) {
  const [tick, setTick] = useState(() => Date.now());
  useEffect(() => {
    if (fixedNow !== undefined) return;
    const timer = setInterval(() => setTick(Date.now()), 1_000);
    return () => clearInterval(timer);
  }, [fixedNow]);

  if (at === null) return null;
  const age = (fixedNow ?? tick) - at;
  const stale = age > UPDATED_STALE_MS;
  return (
    <p className="host-updated" data-stale={stale} role={stale ? 'alert' : undefined}>
      <span>
        Updated {agoWords(age)}.
        {stale ? ' The server is not answering. Check this device is online.' : ''}
      </span>
      <Button size="sm" onClick={onRefresh}>
        Refresh
      </Button>
    </p>
  );
}
