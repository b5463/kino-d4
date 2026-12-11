import { useEffect } from 'react';
import { canStartConnection, useConnectionStore } from '../state/connectionStore';
import { connectSerialPort } from '../app/session';

/** Espressif's USB Serial/JTAG: what the body answers as. */
const ESPRESSIF_VID = 0x303a;

/**
 * The one port Studio may open without being asked, or null.
 *
 * `granted` is what `navigator.serial.getPorts()` returned: ports this
 * browser was allowed before, or in the desktop app the ports its shell lets
 * through. Exactly one Espressif port is KINO. With several (the body and
 * its lenses on a bench) nothing is opened: opening a lens restarts it, so
 * the person presses Connect and chooses.
 */
export function portToOpenUnasked<P extends { getInfo(): { usbVendorId?: number } }>(granted: P[]): P | null {
  const espressif = granted.filter((p) => {
    const vid = p.getInfo().usbVendorId;
    // A port with no USB ids is still one the person granted here.
    return vid === undefined || vid === ESPRESSIF_VID;
  });
  return espressif.length === 1 ? espressif[0]! : null;
}

/** Tries after the first unasked open, and the pause before each. */
export const UNASKED_RETRIES = 4;
export const UNASKED_RETRY_MS = 4000;

/**
 * Whether an unasked open that ended like this is worth another try.
 *
 * A body that is still starting answers nothing: 5 s to its first reply, 14 s
 * with the radio (KD4-D121BC). Studio opened the port once, the handshake
 * failed, and the window sat on "KINO is not answering" beside a camera that
 * was up ten seconds later; the port never re-enumerates, so no `connect`
 * event came either. A protocol mismatch is not retried: waiting cannot fix it.
 */
export function retryUnasked(phase: string, fault: string | null, attempt: number): boolean {
  return phase === 'error' && fault !== 'protocol-mismatch' && attempt < UNASKED_RETRIES;
}

/**
 * Studio recognises KINO; the person does not have to tell it.
 *
 * - On start: a granted KINO port that is already plugged in is connected.
 * - On plug-in: the browser raises `connect` on `navigator.serial` when a
 *   granted port appears. With no session, or while Studio waits for a camera
 *   that left or did not come back after a restart, that port is connected.
 *
 * A first connection in a browser still goes through Connect KINO: nothing
 * has been granted yet, and the browser only shows its chooser on a click.
 */
export function useSerialWatch(): void {
  useEffect(() => {
    if (typeof navigator === 'undefined' || !('serial' in navigator)) return;
    const serial = navigator.serial;
    let alive = true;

    const idle = () => {
      const { phase, fault } = useConnectionStore.getState();
      const waiting = phase === 'disconnected' || phase === 'recovery' || (phase === 'error' && fault === 'hardware');
      return waiting && canStartConnection(phase);
    };

    const openTheOne = async () => {
      if (!idle()) return;
      const port = portToOpenUnasked(await serial.getPorts());
      // The await above is long enough for a click on Connect KINO to land.
      if (!port || !idle()) return;
      for (let attempt = 0; alive; attempt += 1) {
        await connectSerialPort(port);
        const failed = useConnectionStore.getState();
        if (!retryUnasked(failed.phase, failed.fault, attempt)) return;
        await new Promise((r) => setTimeout(r, UNASKED_RETRY_MS));
        // The same failure still showing: nobody pressed Connect or left meanwhile.
        const now = useConnectionStore.getState();
        if (now.phase !== 'error' || now.error !== failed.error) return;
      }
    };

    const onConnect = () => void openTheOne().catch(() => {});
    serial.addEventListener('connect', onConnect);
    void openTheOne().catch(() => {});
    return () => {
      alive = false;
      serial.removeEventListener('connect', onConnect);
    };
  }, []);
}
