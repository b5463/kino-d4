/** How long the trash keeps a capture before the purge. Said out loud, in words. */
export const TRASH_GRACE = '7 days';

/** "≈17 GB" — an estimate, printed as one. */
export function formatBytes(bytes: number): string {
  if (!Number.isFinite(bytes) || bytes <= 0) return '0 B';
  const units = ['B', 'kB', 'MB', 'GB', 'TB'];
  const step = Math.min(units.length - 1, Math.floor(Math.log10(bytes) / 3));
  const value = bytes / 1000 ** step;
  return `${value >= 100 || step === 0 ? value.toFixed(0) : value.toFixed(1)} ${units[step] ?? 'B'}`;
}

/**
 * Export job states, in words.
 *
 * The panel printed the raw enum — "Export queued", "Export running" — which
 * is the worker's vocabulary, not a host's.
 */
export function exportWording(status: string): string {
  switch (status) {
    case 'queued':
    case 'pending':
      return 'Queued. The server is getting to it.';
    case 'running':
    case 'processing':
      return 'Making the ZIP. This takes a few minutes. Keep this page open.';
    case 'done':
    case 'ready':
    case 'completed':
      return 'Ready.';
    case 'failed':
      return 'The ZIP failed. Press Get all photos again.';
    default:
      return `Export: ${status}`;
  }
}

/**
 * How long a queued export has been queued, in words.
 *
 * Not decoration. The export is handed to a worker over BullMQ, and a
 * deployment whose worker is down (measured on the dev API: a job sat at
 * `queued` for the whole session) leaves this panel saying "Queued. The server
 * is getting to it." for ever. The host is entitled to know that "for ever"
 * has so far been four minutes, and to stop watching.
 */
export function waitedFor(ms: number): string {
  const seconds = Math.max(0, Math.round(ms / 1000));
  // No-break spaces: the line lives in a flex box that wraps, and a plain
  // space let it break between the figure and its unit — "Waiting 0" then "s."
  // on the next line, seen on the dev API at 1440px.
  if (seconds < 60) return `${String(seconds)}\u00a0s`;
  const minutes = Math.floor(seconds / 60);
  if (minutes < 60) return `${String(minutes)}\u00a0min`;
  return `${String(Math.floor(minutes / 60))}\u00a0h ${String(minutes % 60)}\u00a0min`;
}

/**
 * How long a wait has to be before saying it is worth the words.
 *
 * "Waiting 0 s." next to "Queued. The server is getting to it." is the page
 * talking for the sake of it. The number exists to tell a host that a queued
 * export has been queued for four minutes and the worker is probably down, and
 * it only starts being that after a few seconds.
 */
export const EXPORT_WAIT_FLOOR_MS = 5_000;

/**
 * How long the panel keeps asking about one export before it stops.
 *
 * Ten minutes. A ZIP of a party roll is minutes of work, so this is not a
 * timeout on the job — the job is on the server and unaffected — it is a bound
 * on this page hammering the API once a second for ever about a job whose
 * worker is not running.
 */
export const EXPORT_POLL_LIMIT_MS = 10 * 60_000;
