// Config writes, fenced by the exclusive claim.

import type { KinoConfig } from '@kino/kdp';
import { setDeviceState } from '../../state/deviceStore';
import { resetDrafts } from '../../state/draftStore';
import { blockedBy, claimDevice, releaseDevice } from '../../state/deviceBusy';
import type { ConfigDiff } from '../../utils/diffConfig';
import { refreshConfig } from './populate';
import { session } from './state';

/** Owner id every config write identifies itself by. */
const CONFIG_OWNER = 'config';

/**
 * Write config, read it back, store what the camera actually kept.
 *
 * Fenced by the exclusive claim like the benches are: a SET/SAVE/GET on a
 * link a burn-in is measuring corrupts that measurement and can be refused
 * BUSY by the firmware halfway through, which would leave SET applied and
 * SAVE not. It is three short round trips, so the claim is held briefly, and
 * a blocked write says who has the link instead of going out anyway.
 *
 * Returns the config the camera reports afterwards and the requested fields it
 * did not keep. Every page's APPLY goes through here.
 */
export async function applyConfigChecked(
  patch: Partial<KinoConfig>,
): Promise<{ config: KinoConfig; refused: ConfigDiff[] }> {
  const dev = session.device;
  if (!dev) throw new Error('KINO is not connected.');
  if (!claimDevice(CONFIG_OWNER, 'SAVING SETTINGS')) {
    throw new Error(`${blockedBy(CONFIG_OWNER) ?? 'Another operation'} is using the link — nothing was written.`);
  }
  try {
    const { envelope, refused } = await dev.applyConfig(patch);
    setDeviceState({ config: envelope.config, configRevision: envelope.configRevision ?? 0 });
    return { config: envelope.config, refused };
  } finally {
    releaseDevice(CONFIG_OWNER);
  }
}

/**
 * RESET_CONFIG, fenced and followed by a full re-read.
 *
 * The command has been in the firmware since kdp_server.c:1103 with no way to
 * invoke it from anywhere in Studio. It is not FACTORY_RESET: no reboot, no
 * credentials touched, just every setting back to the firmware's defaults —
 * so it needs no reconnect, only fresh state and dropped drafts, because
 * every draft on screen was edited against settings that no longer exist.
 */
export async function resetConfigToDefaults(): Promise<void> {
  const dev = session.device;
  if (!dev) throw new Error('KINO is not connected.');
  if (!claimDevice(CONFIG_OWNER, 'RESETTING SETTINGS')) {
    throw new Error(`${blockedBy(CONFIG_OWNER) ?? 'Another operation'} is using the link — nothing was changed.`);
  }
  try {
    await dev.resetConfig();
  } finally {
    releaseDevice(CONFIG_OWNER);
  }
  resetDrafts();
  await refreshConfig();
}
