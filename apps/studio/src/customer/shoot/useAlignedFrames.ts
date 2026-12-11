import { useEffect, useRef, useState } from 'react';
import type { CalibrationData, CamId, CaptureInfo, Pivot } from '@kino/kdp';
import type { CamOffset } from '@kino/media';
import { getDevice } from '../../app/session';
import { downloadCaptureSet, TransferCancelled, TransferHandle } from '../../device/media';
import { useDeviceStore } from '../../state/deviceStore';
import { buildAlignedFrames, captureOffsets, hasAnyOffset, offsetsForFrames } from '../../utils/wiggleRender';
import { loadFaceCascade, measureOffsets } from '../../utils/wiggleMeasure';
import { slotFromFileName, slotIndex } from '../../utils/camSlots';

/** One frame as downloaded: its bytes, an object URL for it, and which lens took it. */
export interface RawFrame {
  name: string;
  data: Uint8Array;
  url: string;
  slot: CamId | null;
}

/** Frames already in memory: a folder on this computer. Nothing is read from a card for these. */
export interface LocalSource {
  raw: RawFrame[];
  info: CaptureInfo | null;
}

export interface AlignedFrames {
  info: CaptureInfo | null;
  /** The frames as they came off the card, in file order. For exports. */
  raw: RawFrame[] | null;
  /** Frame URLs by lens (0 = left), aligned and cropped. Null entries for lenses that did not answer. */
  frames: (string | null)[] | null;
  /** The offsets the frames were aligned with, in `raw` order: what an export must use to match. Null when nothing moved. */
  offsets: CamOffset[] | null;
  /** True when the offsets are this photograph's own measurement, not the calibration. */
  measured: boolean;
  /** The pin the frames were measured on: the owner's, else the card's, else null (face or centre). */
  pin: Pivot | null;
  loading: boolean;
  error: string | null;
}

interface Fetched {
  key: string;
  info: CaptureInfo | null;
  raw: RawFrame[];
}

interface Loaded {
  key: string;
  pinKey: string;
  frames: (string | null)[];
  offsets: CamOffset[] | null;
  measured: boolean;
  pin: Pivot | null;
  /** Decoded copies, held so the browser keeps the bitmaps: a swap must never wait on a decode. */
  warm: HTMLImageElement[];
}

const pinKeyOf = (pin: Pivot | null) => (pin ? `${pin.x.toFixed(4)},${pin.y.toFixed(4)}` : '');

/**
 * The four frames of one photograph, in lens order, aligned.
 *
 * Frames come through the same download path everything else uses, or from
 * `local` when they are already here. Each set is measured against itself
 * (the subject pinned, the lenses' calibration as the starting guess), then
 * shifted and cropped the way an export is, because that is what makes a
 * wigglegram snap instead of swim. Every frame is decoded before the set is
 * handed out, so the first swing is as clean as the tenth. Object URLs are
 * owned by the effects and revoked when the photo changes.
 *
 * `pin`: the point to hold still. `undefined` means the card's own
 * (`info.meta.pivot`) when it has one; `null` means none, face or centre.
 * A new pin re-measures the frames already here; it never re-reads the card.
 *
 * `byHand`: offsets in frame order that replace the measurement, from the
 * hand alignment. Null measures.
 */
export function useAlignedFrames(
  id: string | null,
  local: LocalSource | null = null,
  pin: Pivot | null | undefined = undefined,
  byHand: CamOffset[] | null = null,
): AlignedFrames {
  const calibration = useDeviceStore((s) => s.calibration);
  const [fetched, setFetched] = useState<Fetched | null>(null);
  const [loaded, setLoaded] = useState<Loaded | null>(null);
  const [error, setError] = useState<string | null>(null);
  const key = local ? `local:${local.raw.map((f) => f.url).join('\n')}` : id;

  useEffect(() => {
    setError(null);
    if (!key) return;
    const handle = new TransferHandle();
    let cancelled = false;
    const created: string[] = [];
    void (async () => {
      try {
        let info: CaptureInfo | null;
        let raw: RawFrame[];
        if (local) {
          info = local.info;
          raw = local.raw;
        } else {
          const dev = getDevice();
          if (!dev || !id) return;
          info = await dev.mediaInfo(id);
          const files = await downloadCaptureSet(dev, info, handle);
          if (cancelled) return;
          raw = files.map((f) => ({
            name: f.name,
            data: f.data,
            url: URL.createObjectURL(new Blob([f.data as BlobPart], { type: 'image/jpeg' })),
            slot: slotFromFileName(f.name),
          }));
          created.push(...raw.map((r) => r.url));
        }
        if (cancelled) return;
        setFetched({ key, info, raw });
      } catch (err) {
        if (!cancelled && !(err instanceof TransferCancelled)) setError(err instanceof Error ? err.message : String(err));
      }
    })();
    return () => {
      cancelled = true;
      handle.cancel();
      created.forEach((u) => URL.revokeObjectURL(u));
    };
    // `local` is keyed by its URLs through `key`.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [key]);

  const have = fetched && fetched.key === key ? fetched : null;
  const usePin: Pivot | null = pin === undefined ? (have?.info?.meta?.pivot ?? null) : pin;
  // One key for "how these frames were lined up": the pin, or the hand offsets.
  const pinKey = byHand ? `hand:${byHand.map((o) => `${o.x},${o.y},${o.rot}`).join(';')}` : pinKeyOf(usePin);

  // The aligned URLs of the set on screen. They outlive the effect that made
  // them: a new pin keeps the old frames up until its own are ready.
  const committed = useRef<string[]>([]);

  useEffect(() => {
    if (!have) return;
    let cancelled = false;
    const revoke = (urls: string[]) => urls.forEach((u) => URL.revokeObjectURL(u));
    void (async () => {
      try {
        const aligned = await alignFrames(have.raw, have.info, calibration, usePin, byHand);
        // Listed before the cancelled check: a run cancelled mid-flight has
        // already made its blobs, and nothing else knows their URLs.
        const made = aligned.frames.filter((u): u is string => u !== null && !have.raw.some((r) => r.url === u));
        if (cancelled) {
          revoke(made);
          return;
        }
        const warm = await warmFrames(aligned.frames);
        if (cancelled) {
          revoke(made);
          return;
        }
        const previous = committed.current;
        committed.current = made;
        setLoaded({ key: have.key, pinKey, ...aligned, pin: usePin, warm });
        revoke(previous);
      } catch (err) {
        if (!cancelled) setError(err instanceof Error ? err.message : String(err));
      }
    })();
    return () => {
      cancelled = true;
    };
    // `usePin` is keyed by its fractions through `pinKey`.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [have, calibration, pinKey]);

  // Another photograph, or the view closed: the set on screen is done with.
  useEffect(
    () => () => {
      committed.current.forEach((u) => URL.revokeObjectURL(u));
      committed.current = [];
    },
    [key],
  );

  const current = loaded && loaded.key === key && loaded.pinKey === pinKey ? loaded : null;
  // While a new pin measures, the frames stay up: a blank stage for a click is worse than the old alignment.
  const shown = current ?? (loaded && loaded.key === key ? loaded : null);
  return {
    info: have?.info ?? null,
    raw: have?.raw ?? null,
    frames: shown?.frames ?? null,
    offsets: shown?.offsets ?? null,
    measured: shown?.measured ?? false,
    pin: shown?.pin ?? null,
    loading: key !== null && current === null && error === null,
    error,
  };
}

export interface Alignment {
  frames: (string | null)[];
  offsets: CamOffset[] | null;
  measured: boolean;
}

/**
 * Frame URLs in lens order, aligned: measured on this set, with the
 * calibration as the prior and the fallback. With a `pin` the window is the
 * pin's and no face is looked for. Frames that would not decode come back
 * as they are.
 */
export async function alignFrames(
  raw: RawFrame[],
  info: { meta?: CaptureInfo['meta'] } | null,
  calibration: CalibrationData | null,
  pin: Pivot | null = null,
  byHand: CamOffset[] | null = null,
): Promise<Alignment> {
  const byLens: (string | null)[] = [null, null, null, null];
  const live = calibration ? { cams: calibration.cams } : null;
  const prior = offsetsForFrames(captureOffsets(info, live), raw);
  try {
    const [images, cascade] = await Promise.all([Promise.all(raw.map((f) => loadImage(f.url))), pin || byHand ? null : loadFaceCascade()]);
    const { offsets, measured } = byHand ? { offsets: byHand, measured: false } : measureOffsets(images, prior, cascade, pin);
    const canvases = hasAnyOffset(offsets) ? buildAlignedFrames(images, offsets) : null;
    if (canvases) {
      const blobs = await Promise.all(canvases.map((c) => toBlob(c)));
      raw.forEach((f, i) => {
        const at = slotIndex(f.slot);
        const blob = blobs[i];
        if (at >= 0 && at < 4) byLens[at] = blob ? URL.createObjectURL(blob) : f.url;
      });
      return { frames: byLens, offsets, measured };
    }
  } catch {
    // Fall through to the unaligned frames.
  }
  raw.forEach((f) => {
    const at = slotIndex(f.slot);
    if (at >= 0 && at < 4) byLens[at] = f.url;
  });
  return { frames: byLens, offsets: null, measured: false };
}

/** Frames of a folder on this computer, by lens. */
export function localFrames(files: { name: string; data: Uint8Array }[]): RawFrame[] {
  return files.map((f) => ({
    name: f.name,
    data: f.data,
    url: URL.createObjectURL(new Blob([f.data as BlobPart], { type: 'image/jpeg' })),
    slot: slotFromFileName(f.name),
  }));
}

export function framesByLens(raw: RawFrame[]): (string | null)[] {
  const byLens: (string | null)[] = [null, null, null, null];
  raw.forEach((f, i) => {
    const at = f.slot ? slotIndex(f.slot) : i;
    if (at >= 0 && at < 4) byLens[at] = f.url;
  });
  return byLens;
}

/** Decode every frame now. A frame that will not decode is left to fail where it is shown. */
async function warmFrames(urls: (string | null)[]): Promise<HTMLImageElement[]> {
  const images: HTMLImageElement[] = [];
  await Promise.all(
    urls.map(async (url) => {
      if (!url) return;
      const img = new Image();
      img.src = url;
      images.push(img);
      try {
        await img.decode();
      } catch {
        // Reported where it is shown.
      }
    }),
  );
  return images;
}

function loadImage(url: string): Promise<HTMLImageElement> {
  return new Promise((resolve, reject) => {
    const img = new Image();
    img.onload = () => resolve(img);
    img.onerror = () => reject(new Error(`Could not decode ${url}`));
    img.src = url;
  });
}

function toBlob(canvas: HTMLCanvasElement): Promise<Blob | null> {
  return new Promise((resolve) => canvas.toBlob((b) => resolve(b), 'image/jpeg', 0.92));
}
