// The read-only status, config, looks, sounds, calibration, logs and stats reads.

import type { GetModesResponse } from '@kino/kdp';
import type { Case } from '../shared';
import { ShapeError, expectKeys } from '../shared';

export const statusCases: Case[] = [
  {
    name: 'GET_CAMERA_INFO',
    active: false,
    run: async (dev, ctx) => {
      const r = await dev.getCameraInfo();
      if (!Array.isArray(r.cameras) || r.cameras.length !== 4) throw new ShapeError('CAMERA_INFO: needs 4 cameras');
      expectKeys(r.cameras[0], ['id', 'online', 'sensor', 'firmware', 'state'], 'CAMERA_INFO[0]');
      // Which channels are populated, for the per-camera cases below.
      ctx.onlineCams = r.cameras.filter((c) => c.online).map((c) => c.id);
      return `${ctx.onlineCams.length}/4 online`;
    },
  },
  {
    name: 'GET_POWER_STATUS',
    active: false,
    run: async (dev) => {
      const r = await dev.getPowerStatus();
      expectKeys(r, ['batteryV', 'batteryPct', 'state'], 'POWER');
      /* Present-and-null is the answer on a body with no gauge (contract
       * D10), so the keys are required and the numbers are not. Both must
       * agree: a voltage with no percentage, or the reverse, is a firmware
       * that measured half a cell. */
      if ((r.batteryV === null) !== (r.batteryPct === null)) {
        throw new ShapeError('POWER: batteryV and batteryPct disagree about whether the cell was measured');
      }
      if (r.batteryV === null) return `no gauge · ${r.state}`;
      return `${r.batteryV.toFixed(2)} V · ${r.batteryPct}%`;
    },
  },
  {
    name: 'GET_STORAGE_STATUS',
    active: false,
    run: async (dev) => {
      const r = await dev.getStorageStatus();
      expectKeys(r, ['present', 'totalMB', 'freeMB'], 'STORAGE');
      return r.present ? `${r.freeMB} MB free` : 'no card';
    },
  },
  {
    name: 'GET_CONFIG',
    active: false,
    run: async (dev) => {
      const env = await dev.getConfig();
      expectKeys(env, ['schemaVersion', 'configRevision', 'config'], 'CONFIG envelope');
      if (typeof env.schemaVersion !== 'number') throw new ShapeError('CONFIG: schemaVersion must be a number');
      const r = env.config;
      expectKeys(r, ['mode', 'wiggle', 'quad', 'shoot', 'body'], 'CONFIG.config');
      expectKeys(r.wiggle, ['resolution', 'fps', 'recipeId', 'loop', 'direction'], 'CONFIG.wiggle');
      expectKeys(r.quad, ['flash', 'slots'], 'CONFIG.quad');
      return `schema ${env.schemaVersion} · revision ${env.configRevision} · mode ${r.mode}`;
    },
  },
  {
    name: 'GET_MODES',
    active: false,
    run: async (dev) => {
      const r = await dev.client.request<GetModesResponse>(0x20);
      if (!Array.isArray(r.modes)) throw new ShapeError('MODES: modes is not an array');
      const wiggle = r.modes.find((m) => m?.id === 'wiggle');
      if (!wiggle) throw new ShapeError('MODES: missing wiggle');
      if (typeof wiggle.available !== 'boolean') throw new ShapeError('MODES: available is not a boolean');
      // Availability and its reason must agree. A mode that is unavailable for
      // no stated reason, or available with one, is the defect this case exists
      // to catch: both fields were hardcoded constants until firmware 0.4.18.
      for (const m of r.modes) {
        if (m.available && m.unavailableReason !== null) {
          throw new ShapeError(`MODES: ${m.id} is available and still gives a reason`);
        }
        if (!m.available && !m.unavailableReason) {
          throw new ShapeError(`MODES: ${m.id} is unavailable with no reason`);
        }
      }
      if (r.active !== 'wiggle' && r.active !== 'quad') {
        throw new ShapeError(`MODES: unknown active mode ${String(r.active)}`);
      }
      return `active ${r.active} · ${r.modes.map((m) => `${m.id} ${m.available ? 'ok' : 'off'}`).join(', ')}`;
    },
  },
  {
    name: 'GET_RECIPES',
    active: false,
    run: async (dev) => {
      const r = await dev.getRecipes();
      if (!Array.isArray(r.factory) || r.factory.length === 0) throw new ShapeError('RECIPES: no factory looks');
      expectKeys(r.factory[0], ['schema', 'id', 'name', 'capture', 'look'], 'RECIPES.factory[0]');
      return `${r.factory.length} factory · ${r.custom.length} custom`;
    },
  },
  {
    name: 'GET_SOUNDS',
    active: false,
    run: async (dev) => {
      const r = await dev.getSounds();
      expectKeys(r, ['custom', 'maxCustom', 'maxSoundKB'], 'SOUNDS');
      if (!Array.isArray(r.custom)) throw new ShapeError('SOUNDS: custom is not an array');
      // The limits are the reason a host can size an upload before it starts.
      // A device reporting zero slots or zero KB would pass a key check and
      // then refuse every SOUND_BEGIN it was sent.
      if (!(r.maxCustom > 0) || !(r.maxSoundKB > 0)) throw new ShapeError('SOUNDS: maxCustom and maxSoundKB must be positive');
      return `${r.custom.length}/${r.maxCustom} slots · ${r.maxSoundKB} KB max`;
    },
  },
  {
    name: 'CAMERA_STATUS (CAM2)',
    active: false,
    run: async (dev) => {
      const r = await dev.cameraStatus('cam2');
      expectKeys(r, ['id', 'online', 'state'], 'CAMERA_STATUS');
      return `${r.state} · ${r.latencyMs} ms`;
    },
  },
  {
    name: 'CAMERA_CALIBRATE (get)',
    active: false,
    run: async (dev) => {
      const r = await dev.getCalibration();
      expectKeys(r, ['reference', 'cams', 'order', 'spacingMm', 'flash'], 'CALIBRATION');
      return `reference ${r.reference}`;
    },
  },
  {
    name: 'GET_LOGS',
    active: false,
    run: async (dev) => {
      const r = await dev.getLogs();
      if (!Array.isArray(r.entries)) throw new ShapeError('LOGS: entries missing');
      return `${r.entries.length} buffered entries`;
    },
  },
  {
    name: 'GET_RUNTIME_STATS',
    active: false,
    run: async (dev) => {
      const r = await dev.getRuntimeStats();
      expectKeys(r, ['uptimeS', 'resetReason', 'freeHeapKB', 'protocol'], 'STATS');
      return `up ${r.uptimeS}s · ${r.resetReason}`;
    },
  },
];
