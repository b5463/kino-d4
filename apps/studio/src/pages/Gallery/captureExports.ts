// Whole-capture exports: animated GIF, MP4, ZIP package and contact sheet.
// Everything here works on the four frames the inspector already holds, so
// the same functions serve a capture read off the camera and one imported
// from a folder on this computer.

import type { CaptureInfo } from '@kino/kdp';
import { buildZip } from '../../utils/zip';
import { encodeGif } from '../../utils/gif';
import type { GifFrame } from '../../utils/gif';
import { buildAlignedFrames } from '../../utils/wiggleRender';
import type { CamOffset } from '../../utils/wiggleRender';
import { bounceSequence } from '../../utils/bounce';
import { slotLabel, slotTag } from '../../utils/camSlots';
import type { CaptureFrame } from './useCaptureFrames';

export { bounceSequence } from '../../utils/bounce';

export type FrameSource = HTMLImageElement | HTMLCanvasElement;

export { downloadBlob as saveBlob, savedLine } from '../../utils/download';

export async function loadFrameImages(frames: CaptureFrame[]): Promise<HTMLImageElement[]> {
  return Promise.all(
    frames.map(
      (f) =>
        new Promise<HTMLImageElement>((resolve, reject) => {
          const img = new Image();
          img.onload = () => resolve(img);
          img.onerror = () => reject(new Error('decode failed'));
          img.src = f.url;
        }),
    ),
  );
}

/** `offsets` null means export the full frame — no alignment, no crop. */
export async function alignedSources(
  frames: CaptureFrame[],
  offsets: CamOffset[] | null,
): Promise<FrameSource[]> {
  const imgs = await loadFrameImages(frames);
  if (offsets === null) return imgs;
  return buildAlignedFrames(imgs, offsets) ?? imgs;
}

/** `sequence` is the order one loop plays, as indices into `sources`; out and back over all of them when absent. */
export function buildGifBytes(sources: FrameSource[], fps: number, sequence?: number[]): Uint8Array {
  if (sources.length === 0) throw new Error('This capture has no frames to export.');
  const first = sources[0];
  const srcW = first instanceof HTMLImageElement ? first.naturalWidth : first.width;
  const srcH = first instanceof HTMLImageElement ? first.naturalHeight : first.height;
  const w = Math.min(srcW, 640);
  const h = Math.round((srcH / srcW) * w);
  const canvas = document.createElement('canvas');
  canvas.width = w;
  canvas.height = h;
  const ctx = canvas.getContext('2d', { willReadFrequently: true })!;
  const delayMs = 1000 / fps;
  const gifFrames: GifFrame[] = (sequence ?? bounceSequence(sources.length)).map((idx) => {
    ctx.drawImage(sources[idx], 0, 0, w, h);
    return { rgba: ctx.getImageData(0, 0, w, h).data, delayMs };
  });
  return encodeGif(w, h, gifFrames);
}

export async function buildMp4Bytes(sources: FrameSource[], fps: number, sequence?: number[]): Promise<Uint8Array> {
  // The encoder and mp4-muxer load on the first MP4 save, not at startup.
  const { encodeWiggleMp4 } = await import('../../utils/mp4');
  return encodeWiggleMp4(sources, fps, 4, sequence);
}

export function buildZipBytes(frames: CaptureFrame[], info: CaptureInfo): Uint8Array {
  // The slot comes off the frame's own name, not its position: a capture
  // missing CAM2 used to ship C3's bytes inside the file called C2_RAW.JPG.
  const entries = frames.map((f, i) => ({ name: `${slotTag(f.slot, i)}_RAW.JPG`, data: f.data }));
  entries.push({ name: 'metadata.json', data: new TextEncoder().encode(JSON.stringify(info, null, 2)) });
  return buildZip(entries);
}

/** 2×2 sheet, CAM label burned into each tile, `caption` along the foot. */
export async function buildContactSheet(frames: CaptureFrame[], caption: string): Promise<Blob | null> {
  if (frames.length === 0) return null;
  const imgs = await loadFrameImages(frames);
  const fw = imgs[0].naturalWidth;
  const fh = imgs[0].naturalHeight;
  const pad = 12;
  // Two across, as many rows as there are frames — a capture missing a camera
  // is three tiles, not four, and must not be laid out for four.
  const cols = Math.min(2, imgs.length);
  const rows = Math.ceil(imgs.length / 2);
  const canvas = document.createElement('canvas');
  canvas.width = fw * cols + pad * (cols + 1);
  canvas.height = fh * rows + pad * (rows + 1) + 26;
  const ctx = canvas.getContext('2d')!;
  ctx.fillStyle = '#f2f4f7';
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  imgs.forEach((img, i) => {
    const x = pad + (i % 2) * (fw + pad);
    const y = pad + Math.floor(i / 2) * (fh + pad);
    ctx.drawImage(img, x, y);
    ctx.fillStyle = 'rgba(20,32,48,0.8)';
    ctx.fillRect(x + 6, y + fh - 24, 52, 18);
    ctx.fillStyle = '#fff';
    ctx.font = '700 12px Consolas, monospace';
    // The tile is labelled with the camera that took it, read off the file
    // name — the position in the sheet says nothing about which one that is.
    ctx.fillText(slotLabel(frames[i].slot, i), x + 11, y + fh - 11);
  });
  ctx.fillStyle = '#536273';
  ctx.font = '700 13px Consolas, monospace';
  ctx.fillText(caption, pad, canvas.height - 10);
  return new Promise<Blob | null>((r) => canvas.toBlob(r, 'image/jpeg', 0.9));
}
