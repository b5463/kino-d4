// Who is there: HELLO, capabilities, device info.

import type { Case } from '../shared';
import { ShapeError, expectKeys } from '../shared';

export const sessionCases: Case[] = [
  {
    name: 'HELLO',
    active: false,
    run: async (dev) => {
      const nonce = Math.floor(Math.random() * 0xffffffff);
      const r = await dev.hello(nonce, 1500);
      expectKeys(r, ['product', 'protocol'], 'HELLO');
      if (r.nonce !== undefined && r.nonce !== nonce) throw new ShapeError('HELLO: nonce not echoed');
      /* A device that reports a clock source must report one of the four we
       * know how to interpret. `unset` is a perfectly good answer from a body
       * that has never been told the time - what would not be is a plausible
       * timestamp with nothing saying where it came from. `network` is the
       * radio build's SNTP answer (contract D16); this check rejected it and
       * failed HELLO on a body that was behaving correctly. */
      const clock = r.clockSource;
      if (clock !== undefined && !['host', 'network', 'persisted', 'unset'].includes(clock)) {
        throw new ShapeError(`HELLO: unknown clockSource ${String(clock)}`);
      }
      const clockNote = clock === undefined ? 'no clock' : `clock ${clock}`;
      return `${r.product} · protocol ${r.protocol}${r.nonce !== undefined ? ' · nonce echoed' : ' · no nonce echo'} · ${clockNote}`;
    },
  },
  {
    name: 'GET_CAPABILITIES',
    active: false,
    run: async (dev, ctx) => {
      const r = await dev.getCapabilities();
      ctx.bench = r.capabilities.benchDiagnostics === true;
      ctx.gallery = r.capabilities.gallery === true;
      ctx.screen = r.capabilities.screenControl === true;
      // `firmware` is in the response contract and is what the Unsupported
      // panels quote by name, so a device that omits it is a shape failure,
      // not a cosmetic one.
      expectKeys(r, ['protocol', 'hardware', 'firmware', 'capabilities', 'limits', 'configSchemaVersion'], 'CAPABILITIES');
      expectKeys(r.capabilities, ['cameraCount', 'wiggle', 'quad', 'gallery'], 'CAPABILITIES.capabilities');
      expectKeys(r.limits, ['maxUartBaud', 'maxResolution', 'maxGalleryPageSize'], 'CAPABILITIES.limits');
      if (r.capabilities.cameraCount !== 4) throw new ShapeError('CAPABILITIES: cameraCount must be 4 on V1');
      const on = Object.entries(r.capabilities)
        .filter(([, v]) => v === true)
        .map(([k]) => k);
      return `schema ${r.configSchemaVersion} · ${on.length} features · ${r.limits.maxUartBaud / 1000}k max baud`;
    },
  },
  {
    name: 'GET_DEVICE_INFO',
    active: false,
    run: async (dev) => {
      const r = await dev.getDeviceInfo();
      expectKeys(r, ['product', 'hardware', 'serial', 'protocol', 'p4Firmware', 'cameraFirmware', 'sdPresent'], 'DEVICE_INFO');
      if (!Array.isArray(r.cameraFirmware) || r.cameraFirmware.length !== 4) {
        throw new ShapeError('DEVICE_INFO: cameraFirmware must list 4 versions');
      }
      return `${r.serial} · P4 ${r.p4Firmware}`;
    },
  },
];
