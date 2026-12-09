// The gallery's pages and the photo viewer's frames, decoded off the card.

import type { MockMediaStore } from '@kino/test-fixtures';
import { GALLERY_PAGE, GALLERY_TILE_H, GALLERY_TILE_W, TILE, rgbaToRgb565 } from '../firmwareUiState';
import type { Kui } from './kui';
import { writeStr } from './kui';

async function decodeInto(bytes: Uint8Array, w: number, h: number): Promise<Uint8ClampedArray | null> {
  try {
    const bitmap = await createImageBitmap(new Blob([bytes as BlobPart], { type: 'image/jpeg' }));
    const canvas = document.createElement('canvas');
    canvas.width = w;
    canvas.height = h;
    const ctx = canvas.getContext('2d');
    if (!ctx) return null;
    ctx.drawImage(bitmap, 0, 0, w, h);
    bitmap.close();
    return ctx.getImageData(0, 0, w, h).data;
  } catch {
    return null;
  }
}

export interface GalleryHost {
  /** The module now running; a different one means the work in hand is stale. */
  current(): Kui | null;
  media(): MockMediaStore;
  /** Run a pass soon, unless one is running. */
  wake(): void;
}

export class GalleryFeed {
  page = 1;
  private gen = 0;
  private ids = '';

  constructor(private readonly host: GalleryHost) {}

  /** A fresh module: page one, and every slot sent again. */
  reset(): void {
    this.page = 1;
    this.ids = '';
  }

  async refresh(): Promise<void> {
    const x = this.host.current();
    if (!x) return;
    const gen = ++this.gen;
    const media = this.host.media();
    const all = media.list();
    const pages = Math.max(1, Math.ceil(all.length / GALLERY_PAGE));
    if (this.page > pages) this.page = pages;
    if (this.page < 1) this.page = 1;
    const page = all.slice((this.page - 1) * GALLERY_PAGE, this.page * GALLERY_PAGE);
    const ids = page.map((c) => `${c.id}:${c.favorite ? 1 : 0}`).join(',') + `#${all.length}`;
    const unchanged = ids === this.ids;
    this.ids = ids;
    x.kui_gallery_set(all.length, this.page, pages, unchanged ? 0 : 1);
    if (unchanged) return;
    for (let i = 0; i < GALLERY_PAGE; i++) {
      const c = page[i];
      if (!c) {
        x.kui_gallery_slot(i, writeStr(x, 0, ''), writeStr(x, 1, ''), writeStr(x, 2, ''), 0, 0, 0, TILE.EMPTY);
        continue;
      }
      x.kui_gallery_slot(i, writeStr(x, 0, c.id), writeStr(x, 1, c.id), writeStr(x, 2, c.kind), 4, 0, c.favorite ? 1 : 0, TILE.PENDING);
    }
    for (let i = 0; i < page.length; i++) {
      const c = page[i];
      const [thumb, info] = await Promise.all([media.thumb(c.id), media.info(c.id)]);
      if (gen !== this.gen || this.host.current() !== x) return;
      const frames = info?.files.length ?? 4;
      const partial = frames < 4 ? 1 : 0;
      const rgba = thumb ? await decodeInto(thumb, GALLERY_TILE_W, GALLERY_TILE_H) : null;
      if (gen !== this.gen || this.host.current() !== x) return;
      if (rgba) rgbaToRgb565(rgba, new Uint16Array(x.memory.buffer, x.kui_gallery_tile_ptr(i), GALLERY_TILE_W * GALLERY_TILE_H));
      x.kui_gallery_slot(i, writeStr(x, 0, c.id), writeStr(x, 1, c.id), writeStr(x, 2, c.kind), frames, partial,
                         c.favorite ? 1 : 0, rgba ? TILE.READY : TILE.NO_IMAGE);
    }
    x.kui_gallery_set(all.length, this.page, pages, 0);
    this.host.wake();
  }

  async provideFrames(id: string, w: number, h: number, gen: number): Promise<void> {
    const x = this.host.current();
    if (!x) return;
    const media = this.host.media();
    let have = 0;
    for (let cam = 0; cam < 4; cam++) {
      const bytes = await media.fileBytesByIndex(id, cam);
      if (this.host.current() !== x) return;
      const ptr = x.kui_photo_frame_ptr(cam, gen);
      if (!ptr) return; // a newer request superseded this one
      const rgba = bytes ? await decodeInto(bytes, w, h) : null;
      if (this.host.current() !== x) return;
      const again = x.kui_photo_frame_ptr(cam, gen);
      if (!again) return;
      if (rgba) {
        rgbaToRgb565(rgba, new Uint16Array(x.memory.buffer, again, w * h));
        have |= 1 << cam;
      }
    }
    x.kui_photo_frames_done(gen, have);
    this.host.wake();
  }
}
