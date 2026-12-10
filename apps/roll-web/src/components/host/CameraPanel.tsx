import { useState } from 'react';
import { Button, Panel, StatusLamp, type StatusLampState } from '@kino/design-system';
import type { HostCameraView } from '../../api/hostClient';
import { Confirm } from './Confirm';

/**
 * The camera, in the camera's own words.
 *
 * During a party the host's question is not "how many captures are there" but
 * "is the camera uploading?". The camera answers that on its own screen with
 * four words — ONLINE, OFFLINE, KINO NOT ANSWERING, UPLOAD PAUSED — a big
 * count, and up to three lines about the queue. The source is `firmware/p4/
 * main/ui.c`, the roll screen; every string below is copied from it rather
 * than paraphrased. A host holding the camera in one hand and a phone in the
 * other must not have to translate between them.
 *
 * ## What the server can actually see
 *
 * The heartbeat (`POST /api/device/rolls/:rollId/heartbeat`) carries
 * `pending`, `uploading`, `failed`, `serverState` and `firmware`, and nothing
 * else — the body schema is `.strict()`. So:
 *
 *  - KINO NOT ANSWERING is `serverState === 'unreachable'`, which is exactly
 *    the firmware's `server_quiet`: the heartbeat got here, so Wi-Fi is up,
 *    and the camera still says it cannot deliver.
 *  - OFFLINE is a heartbeat that stopped arriving. A camera with no Wi-Fi
 *    cannot report that it has no Wi-Fi, so silence *is* the report, and
 *    OFFLINE is the camera's own word for the state the host is looking at.
 *  - UPLOAD PAUSED is `uploadPaused === true`, which the heartbeat and
 *    `GET /api/host/rolls/:rollId` now carry (`rolls.ts`, `RollCamera`). It is
 *    three-valued on the wire — `null` is "this firmware does not report it" —
 *    so only the explicit `true` shows the word; `null` must never be read as
 *    "not paused", because nobody asked that camera.
 *  - NOT REPORTING is the one word here that is not the camera's, and it is
 *    reserved for the one thing the camera cannot say: nothing has ever
 *    arrived. Firmware older than the heartbeat is silent and may be uploading
 *    perfectly; calling that OFFLINE would be a lie about hardware the host
 *    can see is switched on.
 */

/** A heartbeat older than this is not a report of anything current. */
export const CAMERA_STALE_MS = 120_000;

export type CameraWord =
  | 'ONLINE'
  | 'OFFLINE'
  | 'KINO NOT ANSWERING'
  | 'UPLOAD PAUSED'
  | 'NOT REPORTING'
  | 'REMOVED'
  | 'STOPPED';

export interface CameraReport {
  word: CameraWord;
  lamp: StatusLampState;
  /** The queue line, in the camera's wording. Empty when nothing is known. */
  queue: string;
  /** The camera's own second line: "Uploading now", "Saved safely on camera". */
  line2: string;
  /** One plain sentence about what the word means here. */
  note: string;
  /** "12 s ago", or "never" for a camera that has not reported at all. */
  seen: string;
  /** True when this camera is the reason the host should put the phone down. */
  alarm: boolean;
}

/** "12 s ago" / "9 m ago" / "2 h ago" / "3 d ago". */
export function relativeTime(iso: string, now: number = Date.now()): string {
  const then = new Date(iso).getTime();
  if (Number.isNaN(then)) return 'unknown';
  const seconds = Math.max(0, Math.round((now - then) / 1000));
  if (seconds < 60) return `${String(seconds)} s ago`;
  if (seconds < 3600) return `${String(Math.floor(seconds / 60))} m ago`;
  if (seconds < 86_400) return `${String(Math.floor(seconds / 3600))} h ago`;
  return `${String(Math.floor(seconds / 86_400))} d ago`;
}

/**
 * What one camera says about itself.
 *
 * `waiting` follows the firmware: `q.pending + q.card_pending`, which is the
 * queue *excluding* the frame in flight. The one being uploaded right now is
 * "Uploading now", not one of the waiting, so the two screens print the same
 * number rather than differing by one.
 */
export function cameraReport(camera: HostCameraView, now: number = Date.now()): CameraReport {
  const waiting = camera.pending ?? 0;
  const inFlight = camera.uploading ?? 0;
  const silent = camera.pending === null && camera.uploading === null;
  const queue = silent ? '' : waiting + inFlight === 0 ? 'All uploaded' : `${String(waiting)} waiting to upload`;

  // The host removed it from this roll. Nothing it last said matters: the
  // server refuses it on this roll until the host allows it again.
  if (camera.removed === true) {
    return {
      word: 'REMOVED',
      lamp: 'off',
      queue: '',
      line2: '',
      note: 'Removed from this roll. It cannot upload to this roll. Other rolls it is on are not affected. Photos on its card stay there. The roll code does not bring it back; press Allow camera again.',
      seen: camera.lastSeenAt === null ? 'never' : relativeTime(camera.lastSeenAt, now),
      alarm: false,
    };
  }

  // The operator stopped it in KINO Studio. A host cannot undo that.
  if (camera.tokenRevoked === true) {
    return {
      word: 'STOPPED',
      lamp: 'off',
      queue: '',
      line2: '',
      note: 'Stopped in KINO Studio. It cannot upload to any roll. Photos on its card stay there. To use it again, set Roll up on it again in KINO Studio.',
      seen: camera.lastSeenAt === null ? 'never' : relativeTime(camera.lastSeenAt, now),
      alarm: false,
    };
  }

  if (camera.lastSeenAt === null) {
    return {
      word: 'NOT REPORTING',
      lamp: 'off',
      queue: '',
      line2: '',
      note: 'This camera does not report how it is doing. It may still be uploading: watch for new photos on this page.',
      seen: 'never',
      alarm: false,
    };
  }

  const seen = relativeTime(camera.lastSeenAt, now);

  /**
   * Silence, not a state the camera announced. Everything below the word is
   * as old as the heartbeat, so the counters are shown and dated rather than
   * shown as if they were current.
   *
   * This is deliberately ahead of the UPLOAD PAUSED branch. `uploadPaused` is
   * a field in a heartbeat, so a camera that paused and then went off the air
   * keeps sending nothing and its last message keeps saying "paused" for as
   * long as the tab is open. OFFLINE is the newer fact of the two: the host
   * cannot go and unpause a camera that is not on.
   */
  if (now - new Date(camera.lastSeenAt).getTime() > CAMERA_STALE_MS) {
    return {
      word: 'OFFLINE',
      lamp: 'off',
      queue,
      line2: 'Saved safely on camera',
      note: `No status for ${seen.replace(' ago', '')}. The camera is off, asleep, or out of Wi-Fi. Nothing below is newer than that.`,
      seen,
      alarm: waiting > 0,
    };
  }

  /**
   * UPLOAD PAUSED, and it is the worst of the four words.
   *
   * The camera halts its own queue when the server refuses its upload
   * credential (`firmware/HARDWARE_VALIDATION.md`: "a credential fault shows
   * UPLOAD PAUSED and 'Check the roll in Studio.'"). Nothing at all leaves the
   * card until somebody re-provisions it — unlike OFFLINE and KINO NOT
   * ANSWERING, waiting does not fix this one — so it says so, and it says the
   * other half too, because a host reading an alarm needs to know what is at
   * stake: the photographs are on the card and none of them are lost.
   */
  if (camera.uploadPaused === true) {
    return {
      word: 'UPLOAD PAUSED',
      lamp: 'err',
      queue,
      line2: 'Saved safely on camera',
      note: 'Check the roll in Studio. The roll refused this camera, so nothing uploads until it is set up again. Photos stay safe on the camera meanwhile. Waiting will not clear it.',
      seen,
      alarm: true,
    };
  }

  if (camera.serverState === 'unreachable') {
    return {
      word: 'KINO NOT ANSWERING',
      lamp: 'err',
      queue,
      line2: 'Saved safely on camera',
      note: 'The camera has Wi-Fi but cannot reach the roll. Photos are safe on the camera and upload when it is back. Nothing to do.',
      seen,
      alarm: true,
    };
  }

  // Kept for a server that reports it, though no deployed heartbeat does:
  // `serverState` is `unknown | reachable | unreachable` on the wire today.
  if (camera.serverState === 'offline') {
    return {
      word: 'OFFLINE',
      lamp: 'off',
      queue,
      line2: 'Saved safely on camera',
      note: 'No Wi-Fi. They go when Wi-Fi returns.',
      seen,
      alarm: waiting > 0,
    };
  }

  return {
    word: 'ONLINE',
    lamp: 'ok',
    queue,
    line2: inFlight > 0 ? 'Uploading now' : waiting > 0 ? 'Starting upload' : '',
    note:
      waiting + inFlight === 0
        ? 'Everything the camera has shot is here.'
        : 'Photos are leaving the camera.',
    seen,
    alarm: false,
  };
}

/**
 * The camera the status strip speaks for, on a roll that has several.
 *
 * Two rules, in this order, because the strip answers one question — "is the
 * camera uploading?" — and has room for one camera plus "+N more".
 *
 *  1. **A camera that is stuck wins.** UPLOAD PAUSED and KINO NOT ANSWERING
 *     are things the host has to go and fix, so they take the headline
 *     whatever else is on the roll.
 *  2. **Otherwise the freshest heartbeat wins** — the camera actually doing
 *     the work.
 *
 * Rule 2 is not a tidiness preference. A live roll here had one camera
 * uploading with six waiting and three that had joined and never sent a
 * heartbeat; ranking purely by how far a word is from ONLINE put NOT
 * REPORTING in the headline and hid the only camera that was working. NOT
 * REPORTING says of itself that the camera "may be uploading perfectly well",
 * so it is an absence of news, not news — it belongs in "+3 more cameras" and
 * in the setup panel's list, not at the top of the page.
 */
const ALARM_SEVERITY: Record<CameraWord, number> = {
  'UPLOAD PAUSED': 0,
  'KINO NOT ANSWERING': 1,
  OFFLINE: 2,
  'NOT REPORTING': 3,
  ONLINE: 4,
  REMOVED: 5,
  STOPPED: 5,
};

/** Removed from this roll, or stopped in Studio: either way it uploads nothing here. */
function isOut(camera: HostCameraView): boolean {
  return camera.removed === true || camera.tokenRevoked === true;
}

export function worstCamera(
  cameras: HostCameraView[],
  now: number = Date.now(),
): HostCameraView | null {
  let best: HostCameraView | null = null;
  let bestAlarm = Number.POSITIVE_INFINITY;
  let bestSeen = Number.NEGATIVE_INFINITY;

  for (const camera of cameras) {
    const report = cameraReport(camera, now);
    // An alarming camera is ranked by how bad it is; everything else is ranked
    // by how recently it spoke, so the two orderings never mix.
    const alarm = report.alarm ? ALARM_SEVERITY[report.word] : Number.POSITIVE_INFINITY;
    // A removed camera never speaks for the roll while another one is on it.
    const seen =
      camera.lastSeenAt === null || isOut(camera)
        ? Number.NEGATIVE_INFINITY
        : new Date(camera.lastSeenAt).getTime();

    if (best === null || alarm < bestAlarm || (alarm === bestAlarm && seen > bestSeen)) {
      best = camera;
      bestAlarm = alarm;
      bestSeen = seen;
    }
  }
  return best;
}

function CameraRow({
  camera,
  now,
  busy,
  onRemove,
  onAllow,
}: {
  camera: HostCameraView;
  now: number;
  busy: boolean;
  onRemove?: (camera: HostCameraView) => Promise<void>;
  onAllow?: (camera: HostCameraView) => Promise<void>;
}) {
  const report = cameraReport(camera, now);
  const failed = camera.failed ?? 0;
  const [asking, setAsking] = useState(false);
  const [removing, setRemoving] = useState(false);
  const [error, setError] = useState('');
  const allow = (): void => {
    if (onAllow === undefined) return;
    setRemoving(true);
    setError('');
    onAllow(camera)
      .catch((caught: unknown) =>
        setError(
          `The camera is still removed from this roll. Try again. (${caught instanceof Error ? caught.message : String(caught)})`,
        ),
      )
      .finally(() => setRemoving(false));
  };
  return (
    <li className="host-camera" data-word={report.word}>
      <div className="host-camera-head">
        <StatusLamp state={report.lamp} label={report.word} />
        <strong className="host-camera-serial">{camera.serial}</strong>
      </div>
      {report.queue === '' ? null : <div className="host-camera-queue">{report.queue}</div>}
      {/* Whose count this is, said in the line itself. The moderation filter
          bar a screen below carries a "Failed to process" count from the
          captures table, and the two are different numbers about different
          things — see `stuckItems`. */}
      {failed > 0 && !isOut(camera) ? (
        <div className="host-camera-failed">
          {String(failed)} {failed === 1 ? 'photo' : 'photos'} did not upload. Safe on the
          camera&#39;s card.
        </div>
      ) : null}
      <p className="host-camera-note">{report.note}</p>
      <div className="host-camera-foot">
        Last heard from {report.seen}
        {camera.firmware === null ? '' : ` · software ${camera.firmware}`}
      </div>
      {camera.removed === true && onAllow !== undefined ? (
        <div className="host-camera-remove">
          <Button size="sm" disabled={busy || removing} onClick={allow}>
            Allow camera again
          </Button>
          {error === '' ? null : <p className="roll-alert" role="alert">{error}</p>}
        </div>
      ) : null}
      {onRemove === undefined || isOut(camera) ? null : (
        <div className="host-camera-remove">
          <Confirm
            open={asking}
            title={`Remove camera ${camera.serial} from this roll`}
            body={
              <>
                Remove {camera.serial} from this roll? It stops uploading to this roll at once.
                Other rolls it is on are not affected. Photos already here stay. Photos still on
                the camera stay on its card. The roll code does not bring it back; to let it
                upload here again, press Allow camera again.
              </>
            }
            confirmLabel="Remove from this roll"
            openLabel="Remove camera…"
            size="sm"
            busy={busy || removing}
            onOpen={() => setAsking(true)}
            onCancel={() => setAsking(false)}
            onConfirm={() => {
              setRemoving(true);
              setError('');
              onRemove(camera)
                .then(() => setAsking(false))
                .catch((caught: unknown) =>
                  setError(
                    `The camera was not removed. It can still upload. Try again. (${caught instanceof Error ? caught.message : String(caught)})`,
                  ),
                )
                .finally(() => setRemoving(false));
            }}
          />
          {error === '' ? null : <p className="roll-alert" role="alert">{error}</p>}
        </div>
      )}
    </li>
  );
}

export function CameraPanel({
  cameras,
  now = Date.now(),
  busy = false,
  onRemove,
  onAllow,
}: {
  cameras: HostCameraView[] | undefined;
  now?: number;
  busy?: boolean;
  /** Removes the camera from this roll only. Absent: the list is read-only. */
  onRemove?: (camera: HostCameraView) => Promise<void>;
  /** Lets a camera removed from this roll upload to it again. */
  onAllow?: (camera: HostCameraView) => Promise<void>;
}) {
  return (
    <Panel title={cameras !== undefined && cameras.length > 1 ? 'Cameras' : 'Camera'}>
      {cameras === undefined ? (
        // The field is not in the reply at all: an older API, not an empty roll.
        <p className="host-quiet">Camera state is not shown here. New photos on this page mean it is uploading.</p>
      ) : cameras.length === 0 ? (
        <p className="host-quiet">
          No camera has joined this roll yet. Type the roll code in KINO Studio to join one.
        </p>
      ) : (
        <ul className="host-cameras">
          {cameras.map((camera) => (
            <CameraRow
              key={camera.deviceId}
              camera={camera}
              now={now}
              busy={busy}
              onRemove={onRemove}
              onAllow={onAllow}
            />
          ))}
        </ul>
      )}
    </Panel>
  );
}
