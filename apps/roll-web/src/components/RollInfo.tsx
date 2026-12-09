import type { RollView } from '../api/client';
import { shortDate } from './SiteHeader';

/** The Info tab: what this roll is, in a table. */
export function RollInfo({ roll, slug, photoCount }: { roll: RollView; slug: string; photoCount: number }) {
  return (
    <div className="k-info">
      <dl>
        <dt>Roll</dt>
        <dd><b>{roll.title}</b></dd>
        {/* The code, because it is what a guest reads out to somebody
            who wants in and there was nowhere else on the app to find
            it once the QR card had been put down. */}
        <dt>Code</dt>
        <dd><b className="k-code">{slug}</b></dd>
        {/* "Date" claimed one day for a roll that can run for ten. This
            is the day the roll was opened, and it says so. */}
        <dt>Started</dt>
        <dd>{shortDate(roll.createdAt)}</dd>
        {/* One word for the count everywhere: FRAMES. The header window
            prints `1918 FR`, this row prints `1918 frames`, and the two
            no longer disagree about what is being counted. */}
        <dt>Frames</dt>
        <dd>
          <b>{photoCount}</b> {photoCount === 1 ? 'frame' : 'frames'}
        </dd>
        <dt>Camera</dt>
        <dd><b>KINO D4</b> · four lenses</dd>
        <dt>Saving</dt>
        <dd>{roll.downloadsEnabled ? 'On — you can keep these photographs' : 'Off for this roll'}</dd>
        <dt>Display</dt>
        <dd>
          <a className="k-link" href={`/r/${encodeURIComponent(slug)}/display`}>
            Open this roll on a screen
          </a>
        </dd>
      </dl>
    </div>
  );
}
