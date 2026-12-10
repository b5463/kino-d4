// The body screen over KDP (#246).

import { KinoCommandError, SCREEN_CHUNK_MAX, SCREEN_IDS } from '@kino/kdp';
import type { Case } from '../shared';
import { ShapeError, expectKeys } from '../shared';

export const screenCases: Case[] = [
  {
    /*
     * Passive: a render of what the panel already shows changes nothing on
     * the body. A move or the boot sequence answers BUSY, which is the body
     * being honest about its panel, so the case asks again for 3 s. The first
     * page and the empty answer at the end prove the paging; the whole
     * screen is 250 pages and belongs to scripts/kino-ui-walk.mjs.
     */
    name: 'GET_SCREEN',
    active: false,
    run: async (dev, ctx) => {
      if (ctx.screen !== true) return 'skipped — no screenControl in this firmware';
      const deadline = performance.now() + 3000;
      let info;
      for (;;) {
        try {
          info = await dev.getScreen();
          break;
        } catch (err) {
          if (!(err instanceof KinoCommandError) || err.code !== 'BUSY' || performance.now() > deadline) throw err;
          await new Promise((res) => setTimeout(res, 150));
        }
      }
      expectKeys(info, ['shot', 'width', 'height', 'format', 'bytes', 'chunkMax', 'screen', 'plate'], 'GET_SCREEN');
      if (info.format !== 'rgb565le') throw new ShapeError(`GET_SCREEN: format ${String(info.format)}`);
      if (info.bytes !== info.width * info.height * 2) throw new ShapeError('GET_SCREEN: bytes is not width x height x 2');
      if (info.chunkMax > SCREEN_CHUNK_MAX) throw new ShapeError(`GET_SCREEN: chunkMax ${info.chunkMax} over ${SCREEN_CHUNK_MAX}`);
      if (!(SCREEN_IDS as readonly string[]).includes(info.screen)) {
        throw new ShapeError(`GET_SCREEN: unknown screen ${String(info.screen)}`);
      }
      const first = await dev.getScreenPage(info.shot, 0, info.chunkMax);
      if (first.length !== info.chunkMax) throw new ShapeError(`GET_SCREEN: first page ${first.length} bytes`);
      const tail = await dev.getScreenPage(info.shot, info.bytes, info.chunkMax);
      if (tail.length !== 0) throw new ShapeError('GET_SCREEN: a page at the end is not empty');
      return `${info.screen}${info.plate ? ' (plate)' : ''} · ${info.width}x${info.height} · shot ${info.shot}`;
    },
  },
  {
    /* Active: the plate covers the screen until it is turned off. Off at the
     * end whatever happened, so a failed case does not leave a plate up. */
    name: 'SCREEN_PLATE on/off',
    active: true,
    run: async (dev, ctx) => {
      if (ctx.screen !== true) return 'skipped — no screenControl in this firmware';
      try {
        const on = await dev.screenPlate(true);
        if (on.on !== true) throw new ShapeError('SCREEN_PLATE: on did not answer on: true');
      } finally {
        await dev.screenPlate(false);
      }
      return 'plate shown and dropped';
    },
  },
];
