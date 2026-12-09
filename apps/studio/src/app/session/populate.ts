// Reading device truth into the stores: the full populate on connect, SYNC,
// the re-read after an in-place restart, and the single-value refreshes.

import { KinoTimeoutError, KinoUnsupportedError } from '@kino/kdp';
import { CONFIG_SCHEMA_VERSION } from '@kino/kdp';
import type { KinoDevice } from '../../device/KinoDevice';
import { pollFailed, pollSucceeded, setDeviceState, setPolledState, supports, useDeviceStore } from '../../state/deviceStore';
import { resetDrafts } from '../../state/draftStore';
import { claimDevice, releaseDevice } from '../../state/deviceBusy';
import { recordCamera } from '../../state/knownCameras';
import { message, session, tolerate } from './state';

export async function populateAll() {
  const device = session.device;
  if (!device) return;
  const info = await device.getDeviceInfo();

  // A draft edited against one camera must never be applied to another.
  const prevSerial = useDeviceStore.getState().info?.serial;
  if (prevSerial && prevSerial !== info.serial) resetDrafts();

  // Capability negotiation. A NACK means firmware that predates the command
  // (legacy: deliberate everything-on fallback); a timeout — even after the
  // client's read retry — means the answer never arrived, and the gate stays
  // closed rather than granting the full surface to a device that never
  // answered (audit #58).
  let capabilities = null as Awaited<ReturnType<KinoDevice['getCapabilities']>> | null;
  let capabilitiesState: 'loaded' | 'legacy' | 'unknown' = 'loaded';
  try {
    capabilities = await device.getCapabilities();
  } catch (err) {
    if (err instanceof KinoUnsupportedError) capabilitiesState = 'legacy';
    else if (err instanceof KinoTimeoutError) capabilitiesState = 'unknown';
    else throw err;
  }

  // Milestone 1B firmware (issue #72) implements a narrow, honest surface:
  // power, config, recipes and calibration NACK UNSUPPORTED_COMMAND. Each
  // read degrades to "absent" on its own instead of failing the whole
  // connection — Studio must work against the firmware that exists, not
  // only against the finished simulator.
  const dev = device;
  const [cams, power, storage, envelope, recipes, calibration, stats, modes] = await Promise.all([
    dev.getCameraInfo(),
    tolerate(() => dev.getPowerStatus()),
    dev.getStorageStatus(),
    tolerate(() => dev.getConfig()),
    tolerate(() => dev.getRecipes()),
    tolerate(() => dev.getCalibration()),
    tolerate(() => dev.getRuntimeStats()),
    // GET_MODES carries per-mode availability with the camera's own reason;
    // a firmware that predates it leaves the Shoot page on its two defaults.
    tolerate(() => dev.getModes()),
  ]);

  // Sounds arrived after V1 firmware — absence is a state, not an error.
  // Legacy firmware gets the probe (everything-on rule); an unanswered
  // capability query does not.
  let sounds = null as Awaited<ReturnType<KinoDevice['getSounds']>> | null;
  if (capabilitiesState === 'legacy' || capabilities?.capabilities.customSounds) {
    try {
      sounds = await device.getSounds();
    } catch (err) {
      if (!(err instanceof KinoUnsupportedError || err instanceof KinoTimeoutError)) throw err;
    }
  }

  if (envelope && envelope.schemaVersion !== undefined && envelope.schemaVersion > CONFIG_SCHEMA_VERSION) {
    throw new Error(
      `Camera config schema ${envelope.schemaVersion} is newer than this KINO Studio (${CONFIG_SCHEMA_VERSION}). Update Studio.`,
    );
  }

  setDeviceState({
    info,
    cameras: cams.cameras,
    power,
    storage,
    config: envelope?.config ?? null,
    configRevision: envelope?.configRevision ?? 0,
    capabilities: capabilities?.capabilities ?? null,
    capabilitiesState,
    limits: capabilities?.limits ?? null,
    firmwareLabel: capabilities?.firmware ?? info.p4Firmware,
    factoryRecipes: recipes?.factory ?? [],
    customRecipes: recipes?.custom ?? [],
    sounds: sounds?.custom ?? [],
    soundLimits: sounds ? { maxCustom: sounds.maxCustom, maxSoundKB: sounds.maxSoundKB } : null,
    calibration,
    stats,
    modes,
  });
  // After the state above, not inside it: the gate reads the capabilities
  // that call just stored.
  await pollNetworkRoll(dev);
  recordCamera(info, session.lastKind !== 'serial');
}

/**
 * Re-read every device-owned value (toolbar SYNC / F5).
 *
 * This is many round trips at 921600, so it takes the same exclusive claim the
 * benches take. Without it a reflexive F5 contended on the UART with a running
 * burn-in and both reported numbers as if nothing had happened.
 */
export async function refreshAll(): Promise<'done' | 'blocked' | 'offline' | 'failed'> {
  if (!session.device) return 'offline';
  if (!claimDevice('sync', 'SYNC')) return 'blocked';
  try {
    await populateAll();
    pollSucceeded();
    return 'done';
  } catch (err) {
    // The first read in `populateAll` is GET_DEVICE_INFO and it is not
    // tolerated there — on connect a camera that cannot answer it has failed
    // the handshake. On a SYNC it is a missed read: the values on screen stay
    // and the poll store records why, the same as a failed poll. Left to
    // propagate, it surfaced as "Uncaught (in promise) KinoTimeoutError" from
    // the toolbar's `void refreshAll()`.
    pollFailed(message(err), err instanceof KinoTimeoutError);
    return 'failed';
  } finally {
    releaseDevice('sync');
  }
}

/**
 * Re-read every device-owned value after an in-place restart, once.
 *
 * Fenced the same way `refreshAll` is: the exclusive claim, so the re-read
 * does not contend on the UART with a running bench, and a device handle
 * check, so a link torn down since the restart is not populated from.
 * Returns true when the state is current again; a blocked claim or a failed
 * read leaves the flag set and the next poll tries again.
 */
export async function drainStaleSession(): Promise<boolean> {
  if (!session.staleAfterRestart) return true;
  if (!session.device) return false;
  if (!claimDevice('session-restart', 'RE-READING KINO')) return false;
  try {
    await populateAll();
    session.staleAfterRestart = false;
    pollSucceeded();
    return true;
  } finally {
    releaseDevice('session-restart');
  }
}

/**
 * Re-read GET_DEVICE_INFO after a write that changes it (mode, active look).
 *
 * A timeout here is a missed read, not a failed write: the write already
 * ACKed. It is recorded the way a missed poll is, in the poll store,
 * instead of rejecting into whichever `void` call site asked, which was
 * an unhandled KinoTimeoutError in the console and nothing on screen. Any
 * other error (a NACK, a closed link) still propagates to the caller.
 */
export async function refreshDeviceInfo() {
  const device = session.device;
  if (!device) return;
  try {
    setDeviceState({ info: await device.getDeviceInfo() });
  } catch (err) {
    if (err instanceof KinoTimeoutError) {
      pollFailed(message(err), true);
      return;
    }
    throw err;
  }
}

/**
 * Re-read GET_MODES after SET_MODE: `active` moves, and availability may have
 * changed with it. Tolerated like the populate read — a firmware without the
 * command leaves the store's null alone.
 */
export async function refreshModes() {
  const device = session.device;
  if (!device) return;
  try {
    setDeviceState({ modes: await device.getModes() });
  } catch (err) {
    if (err instanceof KinoUnsupportedError) return;
    if (err instanceof KinoTimeoutError) {
      pollFailed(message(err), true);
      return;
    }
    throw err;
  }
}

export async function refreshConfig() {
  const device = session.device;
  if (!device) return;
  const envelope = await device.getConfig();
  setDeviceState({ config: envelope.config, configRevision: envelope.configRevision ?? 0 });
}

export async function refreshRecipes() {
  const device = session.device;
  if (!device) return;
  const recipes = await device.getRecipes();
  setDeviceState({ factoryRecipes: recipes.factory, customRecipes: recipes.custom });
}

export async function refreshSounds() {
  const device = session.device;
  if (!device) return;
  const sounds = await device.getSounds();
  setDeviceState({
    sounds: sounds.custom,
    soundLimits: { maxCustom: sounds.maxCustom, maxSoundKB: sounds.maxSoundKB },
  });
}

export async function refreshCalibration() {
  const device = session.device;
  if (!device) return;
  setDeviceState({ calibration: await device.getCalibration() });
}

/**
 * NETWORK_STATUS / ROLL_STATUS on the slow tick.
 *
 * Same three states the rest of the session uses: the capability is absent
 * (never ask, leave null), the command NACKs or times out (leave null — the
 * row prints NOT REPORTED), or it answers (store it). The two commands are
 * gated independently because a firmware can have the radio without the
 * Roll service. A failure here must not abort the poll that carries camera
 * state, so each read is tolerated on its own.
 */
export async function pollNetworkRoll(dev: KinoDevice): Promise<void> {
  const state = useDeviceStore.getState();
  const [network, roll] = await Promise.all([
    supports(state, 'network') ? tolerate(() => dev.networkStatus()) : Promise.resolve(null),
    supports(state, 'roll') ? tolerate(() => dev.rollStatus()) : Promise.resolve(null),
  ]);
  setPolledState({ network, roll });
}
