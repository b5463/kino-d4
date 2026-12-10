import { useState, type FormEvent } from 'react';
import { Button, Panel, ToolbarFrame } from '@kino/design-system';
import type { HostRollView } from '../../api/hostClient';
import { TRASH_GRACE } from '../../host/format';

/** Danger: clearing the roll, behind the roll code typed back. */
export function DangerPanel({
  roll,
  busy,
  run,
  onClear,
}: {
  roll: HostRollView;
  busy: boolean;
  /** The dashboard's busy wrapper. */
  run: (action: () => Promise<void>) => Promise<void>;
  /** Trash every capture and re-read the roll. Answers how many were cleared. */
  onClear: () => Promise<number>;
}) {
  // Clear roll: the confirm is open, what the host has typed, and the answer.
  const [clearing, setClearing] = useState(false);
  const [clearCode, setClearCode] = useState('');
  const [clearResult, setClearResult] = useState<string | null>(null);

  /**
   * Clears the roll. The confirm is the roll code typed back, not a dialog
   * button: a host with 2,000 test captures and a party starting in an hour
   * must not be able to do this with a mis-tap. Rows go to the trash for the
   * grace period, so the dashboard shows them TRASHED rather than gone.
   */
  const clearRoll = async (): Promise<void> => {
    setClearResult(null);
    const cleared = await onClear();
    setClearing(false);
    setClearCode('');
    setClearResult(
      `Cleared ${String(cleared)} ${cleared === 1 ? 'photo' : 'photos'}. In the trash for ${TRASH_GRACE}. Restore them from the In trash filter.`,
    );
  };

  return (
    <Panel title="Danger">
      <div className="host-danger" data-clearing={clearing}>
        {clearing ? (
          <form
            aria-label="Clear roll"
            onSubmit={(event: FormEvent) => {
              event.preventDefault();
              if (clearCode.trim().toUpperCase() !== roll.slug.toUpperCase()) return;
              void run(clearRoll);
            }}
          >
            <p>
              This puts all <b>{roll.counts.captures}</b> photos in the trash. Guests see the roll
              empty at once. They can be restored for {TRASH_GRACE}.
            </p>
            <label htmlFor="host-clear-code">
              Type the roll code <code>{roll.slug}</code> to confirm
            </label>
            <input
              id="host-clear-code"
              autoComplete="off"
              autoCapitalize="characters"
              spellCheck={false}
              value={clearCode}
              onChange={(event) => setClearCode(event.target.value)}
            />
            <ToolbarFrame aria-label="Clear roll confirmation">
              <Button
                type="submit"
                variant="danger-solid"
                disabled={busy || clearCode.trim().toUpperCase() !== roll.slug.toUpperCase()}
              >
                {busy ? 'Clearing…' : `Clear ${roll.counts.captures} photos`}
              </Button>
              <Button
                type="button"
                disabled={busy}
                onClick={() => {
                  setClearing(false);
                  setClearCode('');
                }}
              >
                Cancel
              </Button>
            </ToolbarFrame>
          </form>
        ) : (
          <>
            <p>
              Clear roll: every photo goes to the trash. They can be restored for{' '}
              {TRASH_GRACE}.
            </p>
            <Button
              variant="danger"
              disabled={busy || roll.counts.captures === 0}
              onClick={() => {
                setClearResult(null);
                setClearing(true);
              }}
            >
              Clear roll…
            </Button>
          </>
        )}
        {clearResult !== null ? (
          <p role="status" aria-live="polite" aria-atomic="true">
            {clearResult}
          </p>
        ) : null}
      </div>
    </Panel>
  );
}
