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

    const idle = () => {
      const { phase, fault } = useConnectionStore.getState();
      const waiting = phase === 'disconnected' || phase === 'recovery' || (phase === 'error' && fault === 'hardware');
      return waiting && canStartConnection(phase);
    };

    const openTheOne = async () => {
      if (!idle()) return;
      const port = portToOpenUnasked(await serial.getPorts());
      // The await above is long enough for a click on Connect KINO to land.
      if (port && idle()) void connectSerialPort(port);
    };

    const onConnect = () => void openTheOne().catch(() => {});
    serial.addEventListener('connect', onConnect);
    void openTheOne().catch(() => {});
    return () => serial.removeEventListener('connect', onConnect);
  }, []);
}
