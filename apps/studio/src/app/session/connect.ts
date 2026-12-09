// Opening, handshaking, losing and closing a session, and the reboots that
// reconnect on their own.

import { KinoHandshakeError, KinoProtocolClient, PROTOCOL_VERSION } from '@kino/kdp';
import type { Transport, TransportKind } from '@kino/kdp';
import { BroadcastTransport, SerialTransport, WebSocketTransport, webSerialSupported } from '@kino/kdp';
import { KinoDevice } from '../../device/KinoDevice';
import { clearSoundCache } from '../../device/sounds';
import { clearThumbCache } from '../../device/media';
import { setConnection, useConnectionStore } from '../../state/connectionStore';
import type { ConnectionFault } from '../../state/connectionStore';
import { clearDeviceState } from '../../state/deviceStore';
import { resetDrafts } from '../../state/draftStore';
import { resetDeviceBusy } from '../../state/deviceBusy';
import { wireEvents } from './bus';
import { populateAll } from './populate';
import { startPolling, stopPolling } from './poller';
import { CLIENT_NAME, expectDeviceReboot, message, session, sleep } from './state';

export function waitForPhase(phase: string, timeoutMs: number): Promise<void> {
  return new Promise((resolve, reject) => {
    if (useConnectionStore.getState().phase === phase) {
      resolve();
      return;
    }
    const timer = setTimeout(() => {
      unsub();
      reject(new Error(`KINO did not come back within ${Math.round(timeoutMs / 1000)}s`));
    }, timeoutMs);
    const unsub = useConnectionStore.subscribe((s) => {
      if (s.phase === phase) {
        clearTimeout(timer);
        unsub();
        resolve();
      }
    });
  });
}

/**
 * Open a session on a transport this module does not know how to build.
 * Studio's own entry points are `connectSerial` and `connectTwin`; this is
 * the seam the test suites drive a `MockTransport` through, so the reference
 * simulator stays out of the shipped bundle.
 */
export async function connectTransport(factory: () => Transport, kind: TransportKind): Promise<void> {
  await connectWith(factory, kind);
}

export async function connectSerial(): Promise<void> {
  if (!webSerialSupported()) {
    setConnection({
      phase: 'error',
      fault: null,
      error: 'This browser has no Web Serial support. Use desktop Chrome or Edge.',
    });
    return;
  }
  setConnection({ phase: 'requesting-port', error: null });
  let port: SerialPort;
  try {
    port = await navigator.serial.requestPort();
  } catch {
    // User dismissed the picker — not an error state.
    setConnection({ phase: 'disconnected' });
    return;
  }
  await connectWith(() => new SerialTransport(port), 'serial');
}

/**
 * Open a port the browser already granted — the one the customer picked
 * earlier this session, re-exposed after a re-plug or a restart. No picker:
 * `navigator.serial` raises `connect` for a granted port and the customer
 * shell hands it here, which is what "plug it back in and it will carry on"
 * means in practice.
 */
export async function connectSerialPort(port: SerialPort): Promise<void> {
  if (!webSerialSupported()) return;
  await connectWith(() => new SerialTransport(port), 'serial');
}

/**
 * KINO Twin §10 option 2: a Twin in another same-origin tab over
 * BroadcastTransport — or, given a relay URL (issue #29), a Twin in another
 * browser/container/machine over WebSocketTransport. Same
 * connect/handshake/populate path as serial either way; the twin is just
 * another transport kind, not a special case.
 */
export async function connectTwin(wsUrl?: string): Promise<void> {
  await connectWith(() => (wsUrl ? new WebSocketTransport(wsUrl) : new BroadcastTransport()), 'twin');
}

/**
 * HELLO budget per attempt for a Twin. The client's 500 ms default is sized
 * for a UART; a Twin answers from a browser tab's task queue, behind its own
 * rendering, and a late reply is discarded because each attempt has a new
 * nonce. Three attempts at 2 s still fail a dead Twin in about 6 s.
 */
export const TWIN_HELLO_TIMEOUT_MS = 2000;

/** What each transport kind is called in a "could not open" error. */
const OPEN_TARGET_LABEL: Record<TransportKind, string> = {
  serial: 'serial port',
  // Reachable only from the test suites; Studio itself never opens one.
  mock: 'simulated device',
  twin: 'KINO Twin',
};

/**
 * What `SerialPort.open()` rejects with when the port cannot be had:
 * NetworkError when the OS refuses it (another program has it open),
 * InvalidStateError when this page already opened it. SerialTransport passes
 * both through unchanged.
 */
export function portInUse(err: unknown): boolean {
  const name = (err as { name?: unknown } | null)?.name;
  return name === 'NetworkError' || name === 'InvalidStateError';
}

async function connectWith(factory: () => Transport, kind: TransportKind): Promise<void> {
  await teardown(false);
  session.lastKind = kind;
  session.lastFactory = factory;
  session.silentPolls = 0;
  const gen = ++session.generation;
  // While the reconnect loop runs, the shell stays up with a REBOOTING
  // banner — intermediate phases would flash the connect screen instead.
  setConnection(
    session.reconnecting
      ? { transportKind: kind, error: null, fault: null }
      : { phase: 'connecting', transportKind: kind, error: null, fault: null },
  );

  const t = factory();
  t.onClose((reason) => handleTransportClose(gen, factory, reason));
  try {
    await t.open();
  } catch (err) {
    // Superseded while opening: the newer session owns the screen.
    if (gen !== session.generation) return;
    if (!session.reconnecting) {
      // The port is the hardware as far as Studio can see it: nothing else
      // can be diagnosed until it opens. A port another program holds is
      // the one case that is not the cable.
      setConnection({
        phase: 'error',
        fault: kind === 'serial' && portInUse(err) ? 'port-busy' : 'hardware',
        error: `Could not open ${OPEN_TARGET_LABEL[kind]}: ${message(err)}`,
      });
    }
    return;
  }
  // A teardown during open() could not close `t`: `transport` was still null.
  if (gen !== session.generation) {
    await t.close().catch(() => {});
    return;
  }

  session.transport = t;
  const c = new KinoProtocolClient(t);
  session.client = c;
  session.device = new KinoDevice(c);
  wireEvents(c);

  if (!session.reconnecting) setConnection({ phase: 'handshaking' });
  try {
    await handshake(c, kind);
    await populateAll();
    // HELLO above raises sessionChanged on every reconnect to the same unit.
    // The populate that just ran is the re-read that flag asks for.
    session.staleAfterRestart = false;
  } catch (err) {
    // A stale call must not tear down the session that replaced it.
    if (gen !== session.generation) return;
    await teardown(false);
    if (!session.reconnecting) {
      setConnection({ phase: 'error', fault: handshakeFault(err), error: `Handshake failed: ${message(err)}` });
    }
    return;
  }
  // Torn down or replaced while the handshake ran: its client is already disposed.
  if (gen !== session.generation) return;

  setConnection({ phase: 'connected', fault: null });
  startPolling();
}

/**
 * An ESP32 spews ROM boot text before firmware runs, so the first bytes on
 * the wire are usually garbage. The frame decoder resynchronizes on the
 * magic, and HELLO is retried with a fresh nonce per attempt so a stale
 * buffered reply can never be mistaken for a live one.
 *
 * All of that lives in the protocol client (04 §4/§17), and Studio used to
 * run its own copy of the retry loop, which never compared boot IDs at all.
 *
 * The live poller also calls `recheckSession()` periodically. That covers a
 * watchdog/soft restart where the USB CDC endpoint remains open and there is
 * therefore no reconnect on which to run this initial handshake again.
 */
async function handshake(c: KinoProtocolClient, kind: TransportKind): Promise<void> {
  const hello = await c.hello({
    protocolMin: PROTOCOL_VERSION,
    protocolMax: PROTOCOL_VERSION,
    clientVersion: CLIENT_NAME,
    ...(kind === 'twin' ? { timeoutMs: TWIN_HELLO_TIMEOUT_MS } : {}),
    // A fresh client per connection would otherwise read every reconnect as
    // a first session and never raise sessionChanged.
    knownSessionId: session.lastSessionId,
  });
  if (hello.product !== 'KINO') {
    throw new Error(`Device answered as "${hello.product}" — not a KINO`);
  }
  session.lastSessionId = c.sessionId;
  session.lastDeviceId = hello.deviceId ?? null;
}

/**
 * Re-run HELLO on the existing link so a new boot/session ID is observable
 * even when USB CDC never closes. The protocol client's session-change event
 * performs the same cache invalidation used by reconnect detection.
 */
export async function recheckSession(): Promise<void> {
  const c = session.client;
  if (!c) return;
  const hello = await c.hello({
    protocolMin: PROTOCOL_VERSION,
    protocolMax: PROTOCOL_VERSION,
    clientVersion: CLIENT_NAME,
    knownSessionId: session.lastSessionId,
    attempts: 1,
  });
  if (hello.product !== 'KINO') throw new Error(`Device answered as "${hello.product}" — not a KINO`);
  // Ignore a reply from a connection that was torn down while HELLO was in
  // flight. Its IDs must not contaminate the next camera's handshake.
  if (session.client !== c) return;
  session.lastSessionId = c.sessionId;
  session.lastDeviceId = hello.deviceId ?? null;
}

/**
 * A protocol the device selected outside our range is the one handshake
 * failure the user can act on differently: it needs a different build, not a
 * different cable. 02 §6 gives it its own connection-strip state.
 */
function handshakeFault(err: unknown): ConnectionFault | null {
  return err instanceof KinoHandshakeError && err.reason === 'protocol' ? 'protocol-mismatch' : null;
}

/**
 * The link is open and nobody answers. Raise the close the transport never
 * will, with the reason on it, and let the close handler do what it does for
 * a cable pulled: reconnect if a reboot was expected, HARDWARE ERROR if not.
 * The transport is closed afterwards under a new generation, so its own
 * close callback is stale and cannot overwrite the reason.
 */
export function linkSilent(): void {
  const factory = session.lastFactory;
  const t = session.transport;
  if (!factory || !t) return;
  handleTransportClose(session.generation, factory, 'KINO stopped answering: three reads in a row timed out. Check the cable, then connect again.');
  session.generation++;
  void t.close().catch(() => {});
}

function handleTransportClose(gen: number, factory: () => Transport, reason?: string) {
  if (gen !== session.generation) return; // stale transport from a previous session
  stopPolling();
  // A bench that was mid-run no longer holds anything.
  resetDeviceBusy();
  session.client?.dispose(reason ?? 'Connection closed');
  session.client = null;
  session.device = null;
  session.transport = null;

  const rebootExpected = Date.now() < session.expectRebootUntil;
  if (rebootExpected) {
    setConnection({ phase: 'reconnecting' });
    void reconnectLoop(factory);
    return;
  }

  clearDeviceState();
  clearThumbCache();
  session.staleAfterRestart = false;
  const phase = useConnectionStore.getState().phase;
  if (phase === 'connected' || phase === 'maintenance' || phase === 'updating') {
    // A live session whose link went away without anyone asking: the cable,
    // the port or the board. 02 §6 calls that a hardware error, not a plain
    // disconnect — the user did not do this.
    setConnection({ phase: 'error', fault: 'hardware', error: reason ?? 'KINO disconnected unexpectedly' });
  } else {
    setConnection({ phase: 'disconnected', fault: null });
  }
}

async function reconnectLoop(factory: () => Transport) {
  session.reconnecting = true;
  try {
    for (let attempt = 1; attempt <= 12; attempt++) {
      await sleep(1500);
      if (Date.now() > session.expectRebootUntil + 20000) break;
      try {
        await connectWith(factory, session.lastKind ?? 'serial');
        if (useConnectionStore.getState().phase === 'connected') {
          session.expectRebootUntil = 0;
          return;
        }
      } catch {
        // keep trying
      }
      setConnection({ phase: 'reconnecting' });
    }
  } finally {
    session.reconnecting = false;
  }
  session.expectRebootUntil = 0;
  clearDeviceState();
  clearThumbCache();
  session.staleAfterRestart = false;
  // The board was told to reboot and never answered again. That is the 02 §22
  // recovery situation, and 02 §6 gives it its own strip state rather than
  // filing it under ERROR with everything else.
  setConnection({
    phase: 'recovery',
    fault: null,
    error: 'KINO did not come back after reboot. Check the cable and reconnect.',
  });
}

export async function disconnect(): Promise<void> {
  session.expectRebootUntil = 0;
  await teardown(true);
  setConnection({ phase: 'disconnected', transportKind: null, error: null, fault: null });
}

async function teardown(clearState: boolean) {
  session.generation++;
  stopPolling();
  const t = session.transport;
  session.transport = null;
  session.client?.dispose();
  session.client = null;
  session.device = null;
  if (t) {
    try {
      await t.close();
    } catch {
      // Port already gone.
    }
  }
  if (clearState) {
    clearDeviceState();
    clearSoundCache();
    // Thumbnails are object URLs holding JPEG bytes off a card this session
    // no longer has. Nothing else revoked them, and nothing else can.
    clearThumbCache();
    session.staleAfterRestart = false;
    // Drafts and any bench claim belong to the camera that just left.
    resetDrafts();
    resetDeviceBusy();
    // So does its boot ID. Studio let go of that camera deliberately and has
    // just dropped everything the ID would have protected, so carrying it into
    // the next connection can only produce a false "camera restarted" — loudly
    // and wrongly, if the next thing plugged in is a different unit.
    session.lastSessionId = null;
    session.lastDeviceId = null;
  }
}

/**
 * Reconnect after a user-requested reboot (or factory reset). A refused
 * command (M1B firmware NACKs FACTORY_RESET) means no reboot is coming: the
 * armed window must be disarmed, or the next unrelated transport close is
 * misread as an expected reboot. The error propagates so the button that
 * asked can say what happened — a `void` call site swallowing it is how
 * "ERASE EVERYTHING" turned into silence (issue #80).
 */
export async function rebootAndReconnect(): Promise<void> {
  const device = session.device;
  if (!device) return;
  expectDeviceReboot(30000);
  try {
    await device.reboot();
  } catch (err) {
    session.expectRebootUntil = 0;
    throw err;
  }
}

export async function factoryResetAndReconnect(): Promise<void> {
  const device = session.device;
  if (!device) return;
  expectDeviceReboot(30000);
  try {
    await device.factoryReset();
  } catch (err) {
    session.expectRebootUntil = 0;
    throw err;
  }
}
