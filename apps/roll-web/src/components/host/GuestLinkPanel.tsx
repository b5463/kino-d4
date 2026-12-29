import { useMemo, useState } from 'react';
import { Panel, ToolbarFrame } from '@kino/design-system';
import type { HostApi, HostRollView } from '../../api/hostClient';
import { DISPLAY_POOL } from '../../captures';
import { Confirm } from './Confirm';
import { QrCard } from './QrCard';

/** Guest link: the QR, the two guest surfaces, and issuing a new code. */
export function GuestLinkPanel({
  api,
  roll,
  setRoll,
  busy,
  run,
}: {
  api: HostApi;
  roll: HostRollView;
  setRoll: (roll: HostRollView) => void;
  busy: boolean;
  /** The dashboard's busy wrapper. */
  run: (action: () => Promise<void>) => Promise<void>;
}) {
  const [rotating, setRotating] = useState(false);
  // `href` is the button; `typed` is what a host reads off the phone and types on the TV.
  const display = useMemo(() => {
    const path = `/r/${roll.slug}/display`;
    try {
      const url = new URL(roll.guestUrl);
      return { href: `${url.origin}${path}?qr=1`, typed: `${url.host}${path}` };
    } catch {
      return { href: `${path}?qr=1`, typed: path };
    }
  }, [roll]);

  return (
    <Panel title="Guest link">
      <QrCard guestUrl={roll.guestUrl} slug={roll.slug} />
      {/* New tabs, both of them: the guest link used to navigate the host
          out of their own dashboard and then ask them for the PIN. */}
      <ToolbarFrame aria-label="Guest surfaces" className="host-qr-actions">
        <a className="kino-button kino-button--sm" href={roll.guestUrl} target="_blank" rel="noreferrer noopener">
          Open guest view
        </a>
        <a className="kino-button kino-button--sm" href={display.href} target="_blank" rel="noreferrer noopener">
          Open TV display
        </a>
      </ToolbarFrame>
      <p className="host-hint">
        On the TV&#39;s browser, or a laptop plugged into it, open <b>{display.typed}</b>. Shows the
        newest {DISPLAY_POOL}.
      </p>
      <div className="host-rotate">
        <Confirm
          open={rotating}
          title="Regenerate guest link"
          body="A new code is issued and the old link, and every printed QR of it, stops working at once."
          confirmLabel="Issue a new code"
          openLabel="Regenerate guest link…"
          size="sm"
          busy={busy}
          onOpen={() => setRotating(true)}
          onCancel={() => setRotating(false)}
          onConfirm={() =>
            void run(async () => {
              const rotated = await api.regenerateSlug(roll.rollId);
              setRoll({ ...roll, slug: rotated.slug, guestUrl: rotated.guestUrl });
              setRotating(false);
            })
          }
        />
      </div>
    </Panel>
  );
}
