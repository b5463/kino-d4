import { useState, type FormEvent } from 'react';
import { Button, Panel } from '@kino/design-system';
import type { HostApi, HostRollView } from '../../api/hostClient';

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
              type="password"
              inputMode="numeric"
              autoComplete="new-password"
              value={pin}
              minLength={4}
              onChange={(event) => setPin(event.target.value)}
            />
            <Button type="submit" disabled={busy || pin.length < 4}>
              Save PIN
            </Button>
            {roll.hasPin ? (
              <Button
                variant="danger"
                disabled={busy}
                onClick={() => void run(async () => void (await update({ pin: null })))}
              >
                Remove PIN
              </Button>
            ) : null}
          </div>
          <p className="host-hint">
            {roll.hasPin
              ? 'Guests type it once to open the roll. At least 4 digits.'
              : 'Optional. At least 4 digits. Guests type it once to open the roll.'}
          </p>
        </div>
      </form>
    </Panel>
  );
}
