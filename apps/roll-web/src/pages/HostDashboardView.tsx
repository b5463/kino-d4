/** View: the host dashboard, given a working API client. The route that holds the token and the sign-in form is `HostDashboardPage`. */
import { useEffect, useState } from 'react';
import type { HostApi, HostRollView } from '../api/hostClient';
import { Button, Panel, StatusLamp, ToolbarFrame } from '@kino/design-system';
import kinoRoll from '../assets/kino-roll-dark.png';
import { CameraPanel } from '../components/host/CameraPanel';
import { CaptureGrid, type CaptureFilter } from '../components/host/CaptureGrid';
import { Confirm } from '../components/host/Confirm';
import { DangerPanel } from '../components/host/DangerPanel';
import { ExportPanel } from '../components/host/ExportPanel';
import { GuestLinkPanel } from '../components/host/GuestLinkPanel';
import { RollSettingsPanel } from '../components/host/RollSettingsPanel';
import { StatusStrip } from '../components/host/StatusStrip';
import { CopyHostLink, HostAccessPanel, HostLinkWarning } from '../components/host/HostLink';
import { useHostRoll } from '../hooks/useHostRoll';
import { useModeration } from '../hooks/useModeration';
import { useRollExport } from '../hooks/useRollExport';
import { TRASH_GRACE } from '../host/format';
import '../host.css';

export interface HostDashboardProps {
  api: HostApi;
  pollMs?: number;
  /** The token this dashboard is holding, for rebuilding the host link. */
  token?: string;
  remembered?: boolean;
  onRemember?: (remember: boolean) => void;
  /** Forget the token on this device and go back to the paste form. */
  onSignOut?: () => void;
}

export function HostDashboard({
  api,
  pollMs = 1_000,
  token,
  remembered = false,
  onRemember,
  onSignOut,
}: HostDashboardProps) {
  const [error, setError] = useState<string | null>(null);
  const [title, setTitle] = useState('');
  const { roll, setRoll, captures, setCaptures, hasMoreCaptures, loadMoreCaptures, fatal, load } =
    useHostRoll(api, setError, setTitle);
  const [busy, setBusy] = useState(false);
  const [filter, setFilter] = useState<CaptureFilter>('all');
  const [closing, setClosing] = useState(false);
  /**
   * The setup section, once the host has opened or shut it by hand.
   *
   * Null means "nobody has said", and the default below decides: open on a
   * roll with nothing on it, because that host is setting up; shut once there
   * are photographs, because that host is working. Sticky afterwards — a
   * section that reshuts itself the moment the first capture lands would be a
   * section that closes under the hand holding it.
   */
  const [setupOpen, setSetupOpen] = useState<boolean | null>(null);

  /**
   * The camera's word, re-read on a timer as well as on an event.
   *
   * ONLINE going to OFFLINE is the passage of time, not a message: no event
   * arrives, because the thing that happened is that nothing arrived. Without
   * this the strip would keep saying ONLINE, next to "last status 9 s ago",
   * for as long as the tab stayed open.
   */
  const [now, setNow] = useState(() => Date.now());
  useEffect(() => {
    const timer = setInterval(() => setNow(Date.now()), 15_000);
    return () => clearInterval(timer);
  }, []);

  const run = async (action: () => Promise<void>): Promise<void> => {
    setBusy(true);
    setError(null);
    try {
      await action();
    } catch (caught) {
      setError(caught instanceof Error ? caught.message : String(caught));
    } finally {
      setBusy(false);
    }
  };

  const update = async (
    patch: Parameters<HostApi['updateRoll']>[1],
  ): Promise<HostRollView | null> => {
    if (roll === null) return null;
    const next = await api.updateRoll(roll.rollId, patch);
    setRoll(next);
    setTitle(next.title);
    return next;
  };

  const { moderate, trash, restore, undoFor, trashNote } = useModeration({ api, captures, setCaptures, run });
  const exporter = useRollExport({ api, rollId: roll?.rollId, pollMs, setError, run });

  /** The request half of Clear roll; `DangerPanel` owns the confirm and the answer. */
  const clearRoll = async (): Promise<number> => {
    if (roll === null) return 0;
    const { cleared } = await api.clearRoll(roll.rollId);
    const now = new Date().toISOString();
    setCaptures((items) =>
      items.map((item) => (item.deletedAt === null ? { ...item, deletedAt: now } : item)),
    );
    setRoll(await api.getRoll(roll.rollId));
    return cleared;
  };

  if (fatal !== null) {
    return (
      <main className="roll-shell roll-shell--narrow">
        <div className="roll-brand">
          <img src={kinoRoll} alt="KINO Roll" /> · HOST
        </div>
        <Panel title="Host link rejected">
          <p role="alert">
            This host link is no longer accepted. It may have been replaced, or the roll may be
            gone.
          </p>
          <p className="host-detail">{fatal.message}</p>
          <Button variant="primary" onClick={() => onSignOut?.()}>
            Paste a different host link
          </Button>
        </Panel>
      </main>
    );
  }

  if (roll === null) {
    return (
      <main className="roll-shell roll-shell--narrow">
        <div className="roll-brand">
          <img src={kinoRoll} alt="KINO Roll" /> · HOST
        </div>
        <Panel title="Host dashboard">
          <p role="status">
            {error === null ? 'Reading the roll…' : 'The roll did not load. Try again.'}
          </p>
          {/* The server's own words, small: evidence for whoever is asked to help. */}
          {error === null ? null : <p className="host-detail">{error}</p>}
          {/* Nothing else retries a first load that failed on the network. */}
          {error === null ? null : <Button onClick={load}>Try again</Button>}
        </Panel>
      </main>
    );
  }

  const setupIsOpen = setupOpen ?? roll.counts.captures === 0;
  const showCameraPanel = roll.cameras !== undefined && roll.cameras.length > 1;
  const setupContents = [
    'guest link',
    ...(showCameraPanel ? ['cameras'] : []),
    'PIN',
    'download',
    'danger',
  ].join(' · ');

  return (
    <main className="roll-shell">
      <header className="roll-head">
        <div>
          <div className="roll-brand">
            <img src={kinoRoll} alt="KINO Roll" /> · HOST
          </div>
          <h1>{roll.title}</h1>
          {/* Was "WEB CREATED", which sat where a status goes and read as one. */}
          <div className="roll-subhead">
            Code <b>{roll.slug}</b> ·{' '}
            {roll.deviceSerial === null ? 'started from a browser' : `camera ${roll.deviceSerial}`}
            {roll.hasPin ? ' · PIN set' : ''}
          </div>
        </div>
        <ToolbarFrame aria-label="Roll status controls" className="roll-head-controls">
          <StatusLamp
            state={roll.status === 'live' ? 'ok' : 'off'}
            label={roll.status.toUpperCase()}
          />
          {token === undefined ? null : <CopyHostLink token={token} />}
          {roll.status === 'live' ? (
            <Confirm
              open={closing}
              title="Close roll"
              body={
                <>
                  Closing stops new photos being added. Guests can still look and save. Wait until
                  the camera says everything is uploaded, or those photos stay on the camera. You
                  can reopen it.
                </>
              }
              confirmLabel="Close the roll"
              openLabel="Close Roll…"
              busy={busy}
              openDisabled={roll.status !== 'live'}
              onOpen={() => setClosing(true)}
              onCancel={() => setClosing(false)}
              onConfirm={() =>
                void run(async () => {
                  await update({ status: 'closed' });
                  setClosing(false);
                })
              }
            />
          ) : roll.status === 'archived' ? (
            /* Archived is terminal in the API — `ROLL_STATUS_TRANSITIONS` in
               `rolls/rolls.ts` lets an archived roll go only to archived — so
               this used to be a permanently greyed-out "Reopen Roll" with
               nothing anywhere saying why. A dead control is worse than no
               control: it reads as the page being broken. */
            <span className="host-terminal">Archived. It cannot be reopened.</span>
          ) : (
            <Button
              disabled={busy}
              onClick={() => void run(async () => void (await update({ status: 'live' })))}
            >
              Reopen Roll
            </Button>
          )}
        </ToolbarFrame>
      </header>

      {token === undefined ? null : <HostLinkWarning token={token} />}

      {error !== null ? (
        <p className="roll-alert" role="alert">
          <span>
            Something went wrong. Try again.
            <small className="host-detail">{error}</small>
          </span>
        </p>
      ) : null}

      <StatusStrip roll={roll} captures={captures} now={now} onFilter={setFilter} />

      {/* Setup, folded away. See `setupOpen` above for why it starts where it
          starts, and `host.css` for why it is not six panels in a row. */}
      <details
        className="host-setup"
        open={setupIsOpen}
        onToggle={(event) => setSetupOpen((event.currentTarget as HTMLDetailsElement).open)}
      >
        <summary>
          Roll setup
          <span className="host-setup-hint">{setupContents}</span>
        </summary>
        <div className="host-setup-grid">
          <GuestLinkPanel api={api} roll={roll} setRoll={setRoll} busy={busy} run={run} />

          {/* The per-camera list, and only when there is something in it the
              status strip has not already said. One camera's serial, age and
              firmware are in the strip's own foot line, so rendering this
              panel too printed the same camera twice on one screen — and on an
              empty roll printed "No camera has joined this roll yet." twice. */}
          {showCameraPanel ? <CameraPanel cameras={roll.cameras} now={now} /> : null}

          <RollSettingsPanel roll={roll} title={title} setTitle={setTitle} busy={busy} run={run} update={update} />

          <ExportPanel exporter={exporter} slug={roll.slug} now={now} />

          {token === undefined ? null : (
            <HostAccessPanel
              token={token}
              remembered={remembered}
              onRemember={(value) => onRemember?.(value)}
              onSignOut={() => onSignOut?.()}
            />
          )}

          <DangerPanel roll={roll} busy={busy} run={run} onClear={clearRoll} />
        </div>
      </details>

      <Panel title="Photos">
        <p className="host-hint">
          Hidden photos are kept but guests cannot see them. Deleted photos can be restored for{' '}
          {TRASH_GRACE}.
        </p>
        {trashNote !== null ? (
          <p className="host-trash-note" role="status" aria-live="polite">
            {trashNote}
          </p>
        ) : null}
        <CaptureGrid
          captures={captures}
          assetBlob={api.assetBlob}
          busy={busy}
          filter={filter}
          onFilter={setFilter}
          onHide={(captureId, next) => void run(() => moderate(captureId, next))}
          onDelete={trash}
          onRestore={restore}
          undoFor={undoFor}
          hasMore={hasMoreCaptures}
          onNeedMore={loadMoreCaptures}
        />
      </Panel>
    </main>
  );
}
