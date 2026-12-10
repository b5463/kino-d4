// The card: MEDIA_LIST, MEDIA_INFO, MEDIA_THUMB, MEDIA_READ.

import type { Case } from '../shared';
import { ShapeError, expectKeys } from '../shared';

export const mediaCases: Case[] = [
  {
    name: 'MEDIA_LIST',
    active: false,
    run: async (dev, ctx) => {
      const r = await dev.mediaList({ cursor: 0, limit: 2 });
      expectKeys(r, ['total', 'items', 'nextCursor', 'hasMore'], 'MEDIA_LIST');
      if (!Array.isArray(r.items)) throw new ShapeError('MEDIA_LIST: items missing');
      if (r.items.length > 2) throw new ShapeError('MEDIA_LIST: limit not honored');
      if (r.total > 2 && !r.hasMore) throw new ShapeError('MEDIA_LIST: hasMore false with more items available');
      if (r.items.length > 0) {
        expectKeys(r.items[0], ['id', 'kind', 'ts'], 'MEDIA_LIST.items[0]');
        ctx.captureId = r.items[0].id;
      }
      return `${r.total} captures · page of ${r.items.length} · nextCursor ${String(r.nextCursor)}`;
    },
  },
  {
    name: 'MEDIA_INFO',
    active: false,
    run: async (dev, ctx) => {
      if (!ctx.captureId) return 'skipped — empty card';
      const r = await dev.mediaInfo(ctx.captureId);
      /* `meta` is not required. The handler attaches it only when the
       * capture's META.JSON parsed (contract D20), so demanding the key here
       * would fail a body that is behaving as the contract says. Its presence
       * is reported below instead. */
      expectKeys(r, ['files'], 'MEDIA_INFO');
      /*
       * Files present, not four files.
       *
       * This demanded exactly four, which was true while every capture came
       * from a body with four cameras wired. It is not true of a partial
       * capture, which is a state the capture pipeline reports on purpose -
       * a dead CAM3 costs you CAM3 and nothing else. Requiring four here
       * would mark honest behaviour as a protocol failure.
       *
       * The stronger check is that the file count agrees with the capture's
       * own frameCount: a capture claiming four frames with two on the card
       * is a real defect, and this catches it where a fixed 4 could not.
       */
      if (!Array.isArray(r.files) || r.files.length === 0) {
        throw new ShapeError('MEDIA_INFO: a capture with no files');
      }
      expectKeys(r.files[0], ['name', 'sizeBytes'], 'MEDIA_INFO.files[0]');
      const claimed = (r as unknown as { frameCount?: number }).frameCount;
      if (typeof claimed === 'number' && claimed !== r.files.length) {
        throw new ShapeError(`MEDIA_INFO: claims ${claimed} frames, ${r.files.length} on the card`);
      }
      /* sha256 is in the contract and firmware omits it rather than filling
       * it in wrong: hashing four multi-megabyte JPEGs on request blocks the
       * link for seconds. Absent is reported, not failed. */
      const digests = r.files.filter((f) => typeof f.sha256 === 'string' && f.sha256.length === 64).length;
      ctx.fileName = r.files[0].name;
      return `${ctx.captureId} · ${r.files.length} file(s) · ${digests} digest(s) · meta ${r.meta ? 'present' : 'absent'}`;
    },
  },
  {
    name: 'MEDIA_THUMB',
    active: false,
    run: async (dev, ctx) => {
      if (!ctx.captureId) return 'skipped — empty card';
      /*
       * Not every capture on a card has a thumbnail, and this suite makes the
       * ones that do not. CAMERA_TEST stores a `TC_*` single-frame capture
       * with C1.JPG and no THUMB.JPG, and it runs before this case, so on the
       * bench MEDIA_INFO's newest-capture pick landed on one and this case
       * reported `error` for a body behaving correctly. Ask the capture
       * whether it has one, and say so rather than fail if it does not.
       */
      const info = await dev.mediaInfo(ctx.captureId);
      const hasThumb = info.files.some((f) => f.name.toUpperCase() === 'THUMB.JPG');
      if (!hasThumb) {
        return `skipped — ${ctx.captureId} carries no THUMB.JPG (a CAMERA_TEST capture does not write one)`;
      }
      const bytes = await dev.mediaThumb(ctx.captureId);
      if (bytes.length < 100) throw new ShapeError('THUMB: too small to be a JPEG');
      if (bytes[0] !== 0xff || bytes[1] !== 0xd8) throw new ShapeError('THUMB: not a JPEG');
      /* A first page is capped at 8192 bytes by both the reference device and
       * firmware. Anything larger means a device ignoring the cap, which puts
       * it one noisy frame away from overrunning MAX_PAYLOAD. */
      if (bytes.length > 8192) throw new ShapeError(`THUMB: ${bytes.length} B in one page, cap is 8192`);
      return `${bytes.length} bytes`;
    },
  },
  {
    name: 'MEDIA_READ',
    active: false,
    run: async (dev, ctx) => {
      if (!ctx.captureId || !ctx.fileName) return 'skipped — empty card';
      const head = await dev.mediaRead(ctx.captureId, ctx.fileName, 0, 256);
      if (head.length === 0) throw new ShapeError('MEDIA_READ: empty chunk');
      /* The first two bytes of a stored frame are a JPEG SOI. Checking them
       * separates "the device answered" from "the device sent the file",
       * which a length alone cannot. */
      if (ctx.fileName.endsWith('.JPG') && (head[0] !== 0xff || head[1] !== 0xd8)) {
        throw new ShapeError('MEDIA_READ: first chunk is not a JPEG');
      }
      /* Offsets have to actually seek. Reading the same 16 bytes from 0 and
       * from 128 and getting the same answer is a device ignoring `offset`,
       * which looks perfectly healthy until a client assembles a file out of
       * pages and gets page one repeated. */
      const mid = await dev.mediaRead(ctx.captureId, ctx.fileName, 128, 16);
      const same = mid.length === 16 && mid.every((b, i) => b === head[128 + i]);
      if (mid.length === 16 && !same) throw new ShapeError('MEDIA_READ: offset returns the wrong bytes');
      return `${head.length} B @ 0 · ${mid.length} B @ 128 · offsets agree`;
    },
  },
];
