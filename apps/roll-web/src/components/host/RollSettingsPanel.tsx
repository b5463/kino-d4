import { useState, type FormEvent } from 'react';
import { Button, Panel } from '@kino/design-system';
import type { HostApi, HostRollView } from '../../api/hostClient';
import { Confirm } from './Confirm';

/** Roll settings: the title, whether guests may download, and the PIN. */
export function RollSettingsPanel({
  roll,
  title,
  setTitle,
  busy,
  run,
  update,
}: {
  roll: HostRollView;
  /** The title field. Held by the dashboard, which resets it from each roll read. */
  title: string;
  setTitle: (title: string) => void;
  busy: boolean;
  /** The dashboard's busy wrapper. */
  run: (action: () => Promise<void>) => Promise<void>;
  update: (patch: Parameters<HostApi['updateRoll']>[1]) => Promise<HostRollView | null>;
}) {
  const [pin, setPin] = useState('');
  // Off by default: the dashboard is often open on a phone other people can see.
  const [showPin, setShowPin] = useState(false);
  const [removing, setRemoving] = useState(false);

  return (
    <Panel title="Roll settings">
      <form
        onSubmit={(event: FormEvent) => {
          event.preventDefault();
          void run(async () => void (await update({ title })));
        }}
      >
        <div className="host-field">
          <label htmlFor="host-title">Title</label>
          <div className="host-field-row">
            <input
              id="host-title"
              value={title}
              onChange={(event) => setTitle(event.target.value)}
              maxLength={120}
            />
            <Button type="submit" disabled={busy || title.trim() === ''}>
              Rename
            </Button>
          </div>
        </div>
      </form>
      <p className="host-check">
        <label>
          <input
            type="checkbox"
            checked={roll.downloadsEnabled}
            onChange={(event) =>
              void run(async () => void (await update({ downloadsEnabled: event.target.checked })))
            }
          />
          Guests may download the full-size file
        </label>
      </p>
      <form
        onSubmit={(event: FormEvent) => {
          event.preventDefault();
          void run(async () => {
            await update({ pin });
            setPin('');
          });
        }}
      >
        <div className="host-field">
          <label htmlFor="host-pin">{roll.hasPin ? 'Replace PIN' : 'Set PIN'}</label>
          <div className="host-field-row">
            <input
              id="host-pin"
              type={showPin ? 'text' : 'password'}
              inputMode="numeric"
              autoComplete="new-password"
              value={pin}
              minLength={4}
              onChange={(event) => setPin(event.target.value)}
            />
            <Button
              aria-pressed={showPin}
              aria-label={showPin ? 'Hide PIN' : 'Show PIN'}
              onClick={() => setShowPin((shown) => !shown)}
            >
              {showPin ? 'Hide' : 'Show'}
            </Button>
            <Button type="submit" disabled={busy || pin.length < 4}>
              Save PIN
            </Button>
            {roll.hasPin ? (
              /* One tap used to open the roll to anyone with the link. */
              <Confirm
                open={removing}
                title="Remove PIN"
                body="Anyone with the guest link can open the roll without a PIN."
                confirmLabel="Remove the PIN"
                openLabel="Remove PIN…"
                busy={busy}
                onOpen={() => setRemoving(true)}
                onCancel={() => setRemoving(false)}
                onConfirm={() =>
                  void run(async () => {
                    await update({ pin: null });
                    setRemoving(false);
                  })
                }
              />
            ) : null}
          </div>
          <p className="host-hint">
            {roll.hasPin ? '' : 'Optional. '}At least 4 digits. Guests type it once. Changing or
            removing it sends everyone back to the PIN screen. Tell them the new one first.
          </p>
        </div>
      </form>
    </Panel>
  );
}
