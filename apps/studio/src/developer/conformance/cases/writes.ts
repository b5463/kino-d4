// Writes that change the camera: config and maintenance mode.

import { KinoCommandError } from '@kino/kdp';
import type { Case } from '../shared';
import { ShapeError } from '../shared';

export const writesCases: Case[] = [
  {
    name: 'SET_CONFIG round trip',
    active: true,
    run: async (dev) => {
      const before = await dev.getConfig();
      await dev.applyConfig({ wiggle: { ...before.config.wiggle } });
      const after = await dev.getConfig();
      if (after.config.wiggle.fps !== before.config.wiggle.fps) {
        throw new ShapeError('SET_CONFIG: value drifted on no-op write');
      }
      if (after.configRevision === before.configRevision) {
        throw new ShapeError('SET_CONFIG: configRevision did not increment');
      }
      return `revision ${before.configRevision} → ${after.configRevision}`;
    },
  },
  {
    name: 'MAINTENANCE enter/exit',
    active: true,
    run: async (dev) => {
      /* Twice each way, as the updater does it: a retry re-enters a body
       * already in maintenance, and a halted run exits one the deadline may
       * already have let go. Both answer ok (contract commands.md, D4-V1).
       *
       * Enter waits up to 2 s for the capture lock and then answers
       * INVALID_STATE. A capture can hold it longer than that: one set takes
       * about 4.7 s to cross the links at 921600 baud, and a shot someone
       * takes on the body (or the reference device's own ambient shots) can
       * land just before this case. So retry until the lock has had about
       * 15 s to clear, and report a refusal that outlasts that: it means
       * something is holding the pipeline that one capture does not explain. */
      const deadline = performance.now() + 15000;
      for (;;) {
        try {
          await dev.enterMaintenance();
          break;
        } catch (err) {
          if (!(err instanceof KinoCommandError) || err.code !== 'INVALID_STATE') throw err;
          if (performance.now() > deadline) throw err;
          await new Promise((res) => setTimeout(res, 1500));
        }
      }
      await dev.enterMaintenance();
      await dev.exitMaintenance();
      await dev.exitMaintenance();
      return 'entered and exited cleanly, twice each';
    },
  },
];
