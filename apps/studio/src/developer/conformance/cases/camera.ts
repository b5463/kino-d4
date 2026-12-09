// Per-camera test and preview.

import type { Case } from '../shared';
import { ShapeError, expectKeys, camMissing } from '../shared';

export const cameraCases: Case[] = [
  {
    name: 'CAMERA_TEST (CAM2)',
    active: true,
    run: async (dev, ctx) => {
      const absent = camMissing(ctx, 'cam2');
      if (absent) return absent;
      const r = await dev.cameraTest('cam2');
      expectKeys(r, ['ok', 'jpegKB'], 'CAMERA_TEST');
      return `jpeg ${r.jpegKB} KB in ${r.durationMs} ms`;
    },
  },
  {
    name: 'CAMERA_PREVIEW frame',
    active: true,
    run: async (dev, ctx) => {
      /* Aimed at a channel that is actually populated rather than at CAM2 by
       * name: on a one-camera bench unit the hardcoded CAM2 turned an
       * UNSUPPORTED_COMMAND answer — the thing this case is here to record —
       * into "CAM2 is offline". The first online channel is enough to learn
       * whether the opcode exists. */
      const cam = ctx.onlineCams?.[0];
      if (ctx.onlineCams !== undefined && cam === undefined) return 'skipped — no camera is fitted on this unit';
      const bytes = await dev.previewFrame(cam ?? 'cam2');
      if (bytes[0] !== 0xff || bytes[1] !== 0xd8) throw new ShapeError('PREVIEW: not a JPEG');
      return `${(cam ?? 'cam2').toUpperCase()} · ${bytes.length} bytes`;
    },
  },
];
