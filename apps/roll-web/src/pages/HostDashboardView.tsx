/** View: the host dashboard, given a working API client. The route that holds the token and the sign-in form is `HostDashboardPage`. */
import { useEffect, useState } from 'react';
import type { HostApi, HostRollView } from '../api/hostClient';
import { Button, Panel, StatusLamp, ToolbarFrame } from '@kino/design-system';
import kinoRoll from '../assets/kino-roll-light.png';
import { CameraPanel } from '../components/host/CameraPanel';
import { CaptureGrid, type CaptureFilter } from '../components/host/CaptureGrid';
import { Confirm } from '../components/host/Confirm';
import { DangerPanel } from '../components/host/DangerPanel';
import { ExportPanel } from '../components/host/ExportPanel';
import { GuestLinkPanel } from '../components/host/GuestLinkPanel';
import { RollSettingsPanel } from '../components/host/RollSettingsPanel';
import { StatusStrip } from '../components/host/StatusStrip';
import { UpdatedAgo } from '../components/host/UpdatedAgo';
import { LINK_LOST_LINE } from '../components/OfflineBanner';
import { CopyHostLink, HostAccessPanel, HostLinkWarning } from '../components/host/HostLink';
import { useHostRoll } from '../hooks/useHostRoll';
import { useModeration } from '../hooks/useModeration';
import { useRollExport } from '../hooks/useRollExport';
import { TRASH_GRACE } from '../host/format';
import '../host.css';

export interface HostDashboardProps {
  api: HostApi;
  pollMs?: number;
  /** The host link's token, on the page load that arrived with it. Not kept anywhere. */
  token?: string;
  /** How often the roll is re-read on a timer. 0 turns the timer off. */
  refreshMs?: number;
  remembered?: boolean;
  onRemember?: (remember: boolean) => void;
  /** Forget the token on this device and go back to the paste form. */
  onSignOut?: () => void;
}

export function HostDashboard({
  api,
  pollMs = 1_000,
  token,
  refreshMs,
  remembered = false,
  onRemember,
  onSignOut,
}: HostDashboardProps) {
  const [error, setError] = useState<string | null>(null);
  const [title, setTitle] = useState('');
  const {
    roll,
    setRoll,
    captures,
    setCaptures,
    hasMoreCaptures,
    loadMoreCaptures,
    fatal,
    load,
    updatedAt,
    linkLost,
  } = useHostRoll(api, setError, setTitle, refreshMs);
  /** The link this page can show: the one it arrived with, or the one it just made. */
  const [linkToken, setLinkToken] = useState(token);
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

  /** Replaces the host link; the answer is the only copy of the new token. */
  const replaceHostLink = async (): Promise<string> => {
    if (roll === null) throw new Error('the roll is not loaded');
    const { hostToken } = await api.replaceHostLink(roll.rollId);
    setLinkToken(hostToken);
    return hostToken;
  };

  const removeCamera = async (deviceId: string): Promise<void> => {
    if (roll === null) return;
    setRoll(await api.removeCamera(roll.rollId, deviceId));
  };

  const allowCamera = async (deviceId: string): Promise<void> => {
    if (roll === null) return;
    setRoll(await api.allowCamera(roll.rollId, deviceId));
  };

  if (fatal !== null) {
    return (
      <main className="roll-shell roll-shell--narrow">
        <div className="roll-brand">
          <a className="roll-home" href="/" aria-label="KINO Roll: open a roll"><img src={kinoRoll} alt="KINO Roll" /></a> · HOST<a className="roll-exit" href="/">Open a roll</a>
        </div>
        <Panel title="Host link rejected">
          <p role="alert">
            This device is no longer signed in to the roll. The host link was replaced, or the
            roll is gone. Paste the new host link.
          </p>
          <p className="host-detail">{fatal.message}</p>
          <Button variant="primary" onClick={() => onSignOut?.()}>
            Paste a host link
          </Button>
        </Panel>
      </main>
    );
  }

  if (roll === null) {
    return (
      <main className="roll-shell roll-shell--narrow">
        <div className="roll-brand">
          <a className="roll-home" href="/" aria-label="KINO Roll: open a roll"><img src={kinoRoll} alt="KINO Roll" /></a> · HOST<a className="roll-exit" href="/">Open a roll</a>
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
  // One camera is already in the status strip, but the list is where it is
  // removed, so it shows for one as well. An empty list would only repeat the
  // strip's "No camera has joined".
  const showCameraPanel = roll.cameras !== undefined && roll.cameras.length > 0;
  const setupContents = [
    'guest link',
    ...(showCameraPanel ? ['cameras'] : []),
    'PIN',
    'download',
    'host access',
    'danger',
  ].join(' · ');

  return (
    <main className="roll-shell">
      <header className="roll-head">
        <div>
          <div className="roll-brand">
            <a className="roll-home" href="/" aria-label="KINO Roll: open a roll"><img src={kinoRoll} alt="KINO Roll" /></a> · HOST<a className="roll-exit" href="/">Open a roll</a>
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
          {linkToken === undefined ? null : <CopyHostLink token={linkToken} />}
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

      {linkToken === undefined ? null : <HostLinkWarning token={linkToken} />}

      {error !== null ? (
        <p className="roll-alert" role="alert">
          <span>
            Something went wrong. Try again.
            <small className="host-detail">{error}</small>
          </span>
        </p>
      ) : null}

      {linkLost ? (
        <p className="roll-alert" role="status" aria-live="polite">
          {LINK_LOST_LINE}
        </p>
      ) : null}

      <UpdatedAgo at={updatedAt} onRefresh={load} />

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

          {showCameraPanel ? (
            <CameraPanel
              cameras={roll.cameras}
              now={now}
              busy={busy}
              onRemove={(camera) => removeCamera(camera.deviceId)}
              onAllow={(camera) => allowCamera(camera.deviceId)}
            />
          ) : null}

          <RollSettingsPanel roll={roll} title={title} setTitle={setTitle} busy={busy} run={run} update={update} />

          <ExportPanel exporter={exporter} now={now} />

          <HostAccessPanel
            token={linkToken}
            remembered={remembered}
            busy={busy}
            onRemember={(value) => onRemember?.(value)}
            onSignOut={() => onSignOut?.()}
            onReplace={replaceHostLink}
          />

          <DangerPanel roll={roll} busy={busy} run={run} onClear={clearRoll} />
        </div>
      </details>

      <Panel title="Photos: hide or delete">
        <p className="host-hint">
          Tap a photo to see it large. Hidden photos are kept but guests cannot see them. Deleted
          photos can be restored for {TRASH_GRACE}.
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
