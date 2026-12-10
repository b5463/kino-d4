// The firmware update gate.

import { KinoCommandError } from '@kino/kdp';
import type { Case } from '../shared';
import { ShapeError, expectKeys } from '../shared';

export const firmwareCases: Case[] = [
  {
    name: 'FW_QUERY',
    active: false,
    run: async (dev) => {
      const r = await dev.fwQuery();
      expectKeys(r, ['targets'], 'FW_QUERY');
      const targets = Object.keys(r.targets);
      const expected = ['p4', 'cam1', 'cam2', 'cam3', 'cam4'];
      const missing = expected.filter((t) => !targets.includes(t));
      if (missing.length > 0) throw new ShapeError(`FW_QUERY: missing ${missing.join(', ')}`);
      return `5 targets reported`;
    },
  },
  {
    name: 'FW_BEGIN gate (outside maintenance)',
    active: false,
    run: async (dev) => {
      try {
        await dev.fwBegin({ target: 'cam1', size: 1024, sha256: 'a'.repeat(64), version: '0.0.0' });
      } catch (err) {
        if (err instanceof KinoCommandError && /maint/i.test(err.code + err.message)) {
          return 'correctly refused: maintenance required';
        }
        throw err;
      }
      // Accepting a flash session outside maintenance is a firmware bug.
      await dev.fwAbort().catch(() => undefined);
      throw new ShapeError('FW_BEGIN accepted an update outside maintenance mode');
    },
  },
];
