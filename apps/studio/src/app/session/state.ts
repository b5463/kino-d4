// The session's module-level state, in one object so every session/*.ts
// module reads and writes the same values (an imported `let` is read-only).

import { KinoTimeoutError, KinoUnsupportedError } from '@kino/kdp';
import type { KinoProtocolClient, Transport, TransportKind } from '@kino/kdp';
import type { KinoDevice } from '../../device/KinoDevice';
import { CLIENT_VERSION } from '../version';

/**
 * Reported in HELLO so the device's own log names the peer (04 §4).
 *
 * With the version in it. It used to be the bare product name, so a camera log
 * pulled off a unit in the field said a KINO Studio had spoken to it and not
 * which one — the field exists to answer exactly that.
 */
export const CLIENT_NAME = CLIENT_VERSION;

/**
 * Owner id the poller identifies itself by against `deviceBusy`. It never
 * takes the claim — a poll that stole the link from a bench would be the same
 * bug the other way round — it only checks whether someone else holds it.
 */
export const POLL_OWNER = 'poll';

export const SILENT_POLLS_LIMIT = 3;

export const session = {
  transport: null as Transport | null,
  client: null as KinoProtocolClient | null,
  device: null as KinoDevice | null,
  lastKind: null as TransportKind | null,
  pollTimer: null as ReturnType<typeof setInterval> | null,
  pollInFlight: false,
  expectRebootUntil: 0,
  generation: 0,
  reconnecting: false,
  /** The transport factory of the live session, for a close Studio has to raise itself. */
  lastFactory: null as (() => Transport) | null,
  /**
   * Polls in a row that got no answer at all. A NACK or a busy device is an
   * answer; only a timeout counts, and one is not a disconnect. Three are:
   * twelve seconds of a link nobody is on the other end of.
   */
  silentPolls: 0,
  /**
   * Boot/session ID of the last camera this Studio spoke to. Studio builds a
   * fresh protocol client per connection, so the client cannot notice a reboot
   * on its own — it has to be handed what the previous one saw (04 §17).
   *
   * `lastDeviceId` is what keeps that from lying: two boot IDs only mean a
   * restart if they came from the same unit. Both are cleared whenever Studio
   * lets go of a camera deliberately.
   */
  lastSessionId: null as string | null,
  lastDeviceId: null as string | null,
  /**
   * Set when the camera restarted under a link that never closed, cleared once
   * device truth has been read again. See `drainStaleSession`.
   */
  staleAfterRestart: false,
};

export function getDevice(): KinoDevice | null {
  return session.device;
}

/**
 * True for any transport that is not a real camera on a wire. Studio has no
 * simulator of its own any more — KINO Twin is it — but a simulated session
 * still differs from hardware in ways the UI must respect: there is no Roll
 * server behind it, and the device mints its own guest URL.
 */
export function isSimulated(): boolean {
  return session.lastKind !== null && session.lastKind !== 'serial';
}

/** Firmware updater calls this right before a P4 reboot is expected. */
export function expectDeviceReboot(windowMs = 45000) {
  session.expectRebootUntil = Date.now() + windowMs;
}

/**
 * Disarm the window `expectDeviceReboot` opened, for a caller that armed it
 * and then learned no reboot is coming (a refused command, a failed FW_END).
 * An armed window left behind makes the next unrelated transport close look
 * like an expected reboot and starts a reconnect loop for nothing.
 */
export function cancelExpectedReboot() {
  session.expectRebootUntil = 0;
}

/** True while the store still holds values from a boot that has ended. */
export function isSessionStale(): boolean {
  return session.staleAfterRestart;
}

/**
 * A read that may be absent: an unsupported command or an unanswered one
 * becomes null, anything else still throws.
 */
export async function tolerate<T>(read: () => Promise<T>): Promise<T | null> {
  try {
    return await read();
  } catch (err) {
    if (err instanceof KinoUnsupportedError || err instanceof KinoTimeoutError) return null;
    throw err;
  }
}

export function message(err: unknown): string {
  return err instanceof Error ? err.message : String(err);
}

export function sleep(ms: number) {
  return new Promise((r) => setTimeout(r, ms));
}
