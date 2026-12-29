import type { RollView } from '../api/client';
import { InstallApp, useInstallOffered } from './InstallApp';
import { shortDate } from './SiteHeader';

/** The Info tab: what this roll is, in a table. */
export function RollInfo({ roll, slug, photoCount }: { roll: RollView; slug: string; photoCount: number }) {
  const installOffered = useInstallOffered();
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
        {/* One word for the count everywhere a guest reads it: photos.
            "Frames" is kept for the four frames of one wiggle. */}
        <dt>Photos</dt>
        <dd>
          <b>{photoCount}</b> {photoCount === 1 ? 'photo' : 'photos'}
        </dd>
        <dt>Camera</dt>
        <dd><b>KINO D4</b> · four lenses</dd>
        <dt>Saving</dt>
        <dd>{roll.downloadsEnabled ? 'On. You can save these photos' : 'Off for this roll'}</dd>
        <dt>Display</dt>
        <dd>
          <a className="k-link" href={`/r/${encodeURIComponent(slug)}/display?qr=1`}>
            Open this roll on a screen
          </a>
        </dd>
        {/* Only where it can be installed: a row that offers nothing is a
            row a guest presses and learns to ignore. */}
        {installOffered ? (
          <>
            <dt>App</dt>
            <dd>
              <InstallApp />
            </dd>
          </>
        ) : null}
      </dl>
    </div>
  );
}
