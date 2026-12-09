// The state the screens read, pushed into the module from the simulated camera.

import type { CamId } from '@kino/kdp';
import { CAM_IDS } from '@kino/kdp';
import type { MockKinoDevice } from '@kino/test-fixtures';
import { profileById } from '@kino/test-fixtures';
import { useSimStore } from '../../state/simStore';
import { useRollBridge } from '../../roll/bridge';
import { getDisplayPreview } from '../../scene/displayPreview';
import { NET_REASON, NET_STATE, POWER_STAGE, SD_CAPACITY_BYTES, SERVER, VF_H, VF_W, flattenConfig, rgbaToRgb565 } from '../firmwareUiState';
import type { Kui } from './kui';
import { writeStr } from './kui';

/** How often the viewfinder panes are refreshed from the virtual sensor while SHOOT is up. */
const VF_REFRESH_MS = 120;
/** The temperature a node reports when it has none: CAMLINK_TEMP_UNKNOWN. */
const TEMP_UNKNOWN = -2147483648;
const CAMLINK_TEMP_C = 36;

/** Everything but the viewfinder panes: config, looks, sounds, cameras, card, radio, Roll. */
export function pushState(x: Kui, device: MockKinoDevice, captureCount: number): void {
  const str = (slot: number, s: string) => writeStr(x, slot, s);
  const sim = useSimStore.getState();
  const snapshot = sim.snapshot;

  x.kui_cfg_clear();
  for (const [k, v] of flattenConfig(device.readConfig())) x.kui_cfg_set(str(0, k), str(1, v));

  x.kui_looks_clear();
  for (const look of device.recipesForBody()) x.kui_look_add(str(0, look.id), str(1, look.name));
  x.kui_sounds_clear();
  for (const clip of device.soundsForBody()) x.kui_sound_add(str(0, clip.id), str(1, clip.name));

  x.kui_set_serial(str(0, 'KD4-SIM-0001'));
  x.kui_set_power(POWER_STAGE.AWAKE, 0, 1, 1, sim.studioConnected ? 1 : 0);
  // The page's wall clock stands in for the host-set clock a real camera
  // gets over HELLO: enough for the screen to notice a late night.
  x.kui_set_local_hour(new Date().getHours());
  x.kui_set_audio_ready(1);
  x.kui_set_capture_count(captureCount);

  const profile = profileById(snapshot?.firmwareProfile);
  let dead = 0;
  CAM_IDS.forEach((id: CamId, index) => {
    const cam = snapshot?.cams[id];
    const online = !!snapshot && (cam?.fault ?? null) !== 'offline' && cam?.fault !== 'power-open';
    if (!online) dead |= 1 << index;
    x.kui_set_cam(index, online ? 1 : 0, str(0, cam?.fw ?? ''), str(1, online ? 'OV3660' : ''),
                  online ? CAMLINK_TEMP_C : TEMP_UNKNOWN, online ? 4 : 0);
  });
  x.kui_set_vf_dead(dead);

  const sdPresent = snapshot?.sdPresent ?? true;
  x.kui_set_storage(sdPresent ? 1 : 0, sdPresent ? 1 : 0, SD_CAPACITY_BYTES,
                    (snapshot?.sdFreeMB ?? 0) * 1024 * 1024, str(0, ''));

  // The radio: the honest profiles have no route to the C6 (network:false),
  // which is exactly what the CONNECTION screen has a state for.
  const radio = profile?.capabilities?.network !== false;
  if (!radio) {
    x.kui_set_net(NET_STATE.C6_NOT_ROUTED, NET_REASON.TRANSPORT_UNKNOWN, 0, str(0, ''), str(1, ''), 0, 0, 0);
  } else if (snapshot?.wifi === 'connected') {
    x.kui_set_net(NET_STATE.IP_READY, NET_REASON.NONE, 1, str(0, 'KINO-BENCH'), str(1, '192.168.1.74'), -57, 6, 1);
  } else {
    x.kui_set_net(NET_STATE.WIFI_IDLE, NET_REASON.NONE, 1, str(0, ''), str(1, ''), 0, 0, 1);
  }

  const bridge = useRollBridge.getState();
  const joined = snapshot?.roll.joined ?? false;
  const roll = bridge.roll;
  x.kui_set_roll(joined || roll ? 1 : 0, str(0, roll?.rollId ?? ''), str(1, roll?.slug ?? ''),
                 str(2, roll?.guestUrl ?? ''), str(3, roll?.title ?? snapshot?.roll.name ?? ''), 0, Date.now());
  const uploads = snapshot?.uploads;
  x.kui_set_queue(uploads?.pending ?? bridge.queued, uploads?.uploading ?? (bridge.uploading ? 1 : 0),
                  uploads?.failed ?? bridge.failed, uploads?.uploaded ?? bridge.uploaded, 1,
                  (uploads?.uploading ?? 0) > 0 || bridge.uploading ? 1 : 0, 0,
                  roll ? (bridge.online ? SERVER.REACHABLE : SERVER.UNREACHABLE) : SERVER.UNKNOWN, 0, 0,
                  str(4, bridge.lastError ?? ''));
}

/** The SHOOT panes: the virtual sensor's preview, for every camera that is up. */
export class ViewfinderFeed {
  private lastVfMs = 0;

  push(x: Kui): void {
    if (!x.kui_vf_wanted()) return;
    const now = performance.now();
    if (now - this.lastVfMs < VF_REFRESH_MS) return;
    const preview = getDisplayPreview();
    if (!preview) return;
    const source = preview as HTMLCanvasElement;
    const ctx = source.getContext?.('2d');
    if (!ctx || source.width !== VF_W || source.height !== VF_H) return;
    this.lastVfMs = now;
    const rgba = ctx.getImageData(0, 0, VF_W, VF_H).data;
    for (let cam = 0; cam < 4; cam++) {
      const ptr = x.kui_vf_ptr(cam);
      rgbaToRgb565(rgba, new Uint16Array(x.memory.buffer, ptr, VF_W * VF_H));
    }
    // Say so, or the shim never counts the pane live - and when this stops
    // being said (hidden tab, stalled renderer) the pane goes NO RECENT
    // FRAME after two seconds, the way the camera's own driver reports it.
    x.kui_vf_landed?.(0xf);
  }
}
