// The 4 s device poll of a live session.

import { KinoTimeoutError } from '@kino/kdp';
import { useConnectionStore } from '../../state/connectionStore';
import { pollFailed, pollPaused, pollSucceeded, setPolledState } from '../../state/deviceStore';
import { blockedBy } from '../../state/deviceBusy';
import { linkSilent, recheckSession } from './connect';
import { drainStaleSession, pollNetworkRoll } from './populate';
import { message, POLL_OWNER, session, SILENT_POLLS_LIMIT } from './state';

export function startPolling() {
  stopPolling();
  let tick = 0;
  session.pollTimer = setInterval(async () => {
    if (!session.device || session.pollInFlight) return;
    const phase = useConnectionStore.getState().phase;
    if (phase !== 'connected' && phase !== 'maintenance') return;
    // The exclusive claim is not advisory. `deviceBusy` exists because four
    // things measuring one UART at once produce four wrong numbers, and the
    // poller was the one participant that never asked: camera info every 4 s,
    // storage and power every 8 s and a full HELLO every 12 s went out through
    // a claimed bench, so every timing and power figure Studio printed was
    // measured on a contended link. It stands down instead, and the values on
    // screen are marked as held rather than quietly ageing.
    const holder = blockedBy(POLL_OWNER);
    if (holder !== null) {
      pollPaused(holder);
      return;
    }
    session.pollInFlight = true;
    tick++;
    try {
      // Every third poll (~12 s), prove that the process behind a still-open
      // transport is the same boot we populated state from.
      if (tick % 3 === 0) await recheckSession();
      const device = session.device;
      if (!device) return;
      // A restart noticed above (or on an earlier tick) invalidated every
      // cached device value. Spend this tick re-reading them instead of
      // topping up state that belongs to a dead boot.
      if (session.staleAfterRestart) {
        await drainStaleSession();
        return;
      }
      const cams = await device.getCameraInfo();
      setPolledState({ cameras: cams.cameras });
      if (tick % 2 === 0) {
        const [power, storage] = await Promise.all([device.getPowerStatus(), device.getStorageStatus()]);
        setPolledState({ power, storage });
      }
      if (tick % 3 === 0) {
        setPolledState({ stats: await device.getRuntimeStats() });
      }
      // Wi-Fi and Roll are the slowest-changing things Overview prints, and
      // NETWORK_STATUS crosses to the radio — every 5th poll (~20 s) is
      // often enough for a status lamp and rare enough not to compete with
      // the camera poll for the link.
      if (tick % 5 === 0) await pollNetworkRoll(device);
      session.silentPolls = 0;
      pollSucceeded();
    } catch (err) {
      // A single missed poll (busy device, injected timeout) is not a
      // disconnect. The transport close handler owns real disconnects.
      //
      // It is not nothing either: swallowing it left the last good power,
      // storage and camera state on screen with no way to tell it apart from
      // a live reading. The values stay — they are all there is — and the
      // poll store records how old they are and why.
      // A timeout also turns the strip to NOT ANSWERING until a poll lands.
      pollFailed(message(err), err instanceof KinoTimeoutError);
      // A run of them is something else. A transport that never closes —
      // USB CDC on a hung board, a relay whose Twin let go — leaves Studio
      // CONNECTED with every read timing out, indefinitely. Three unanswered
      // polls in a row (the third carries the liveness HELLO) is the link
      // gone, and it is reported as one.
      if (err instanceof KinoTimeoutError && ++session.silentPolls >= SILENT_POLLS_LIMIT) {
        session.silentPolls = 0;
        linkSilent();
      }
    } finally {
      session.pollInFlight = false;
    }
  }, 4000);
}

export function stopPolling() {
  if (session.pollTimer) clearInterval(session.pollTimer);
  session.pollTimer = null;
  session.pollInFlight = false;
}
