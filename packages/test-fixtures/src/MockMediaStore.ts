// Demo SD card. Captures are synthesized party scenes drawn on canvas with
// real per-camera parallax (near layers shift more between CAM1..CAM4), so
// wiggle playback in the gallery is a genuine four-viewpoint animation.
// In Node (unit tests) canvas is unavailable — deterministic pseudo-JPEG
// bytes keep the transfer protocol fully testable.

import type { CamId, CaptureInfo, CaptureSummary, CaptureFile, Pivot } from '@kino/kdp';
import { CAM_IDS } from '@kino/kdp';
import { seeded as mulberry32 } from './mock/rng';
import { sha256Hex } from './sha256';

/**
 * Everything MEDIA_READ will serve out of a capture folder.
 *
 * An allow-list, not a filter: the P4 joins this name onto the capture's
 * directory path, so anything not on the list has to be refused before it
 * becomes a path. These are the names the firmware actually writes —
 * `/KINO/CAPTURES/<uuid>/C1.JPG` and friends — and the same set
 * `MediaReadRequest.file` documents. `C1_RAW.JPG` is deliberately NOT here:
 * that suffix belongs to the ZIP Studio builds on export and never appears on
 * the card.
 */
export const MEDIA_READ_FILES = [
  'C1.JPG',
  'C2.JPG',
  'C3.JPG',
  'C4.JPG',
  'THUMB.JPG',
  'META.JSON',
] as const;

export type MediaReadFile = (typeof MEDIA_READ_FILES)[number];

/** Bytes, or the specific refusal the device would send. See `fileBytes`. */
export type MediaFileResult =
  | { ok: true; bytes: Uint8Array }
  | { ok: false; code: 'BAD_REQUEST' | 'NOT_FOUND'; message: string };

const W = 800;
const H = 600;
const PARALLAX = 16; // px shift of the nearest layer between adjacent cams

function hashId(id: string): number {
  let h = 2166136261;
  for (let i = 0; i < id.length; i++) {
    h ^= id.charCodeAt(i);
    h = Math.imul(h, 16777619);
  }
  return h >>> 0;
}

const BG_PAIRS: [string, string][] = [
  ['#31174d', '#8a2c5c'],
  ['#101d3c', '#274b83'],
  ['#3c1020', '#a03e28'],
  ['#0e2e2a', '#1e6e5a'],
  ['#241038', '#5b2a86'],
  ['#301b0c', '#8a5a1e'],
];

const LIGHT_COLORS = ['#ff5f8a', '#4fc3f7', '#ffd54f', '#9575ff', '#4dd0a1', '#ff8a4f'];

interface StoredCapture {
  summary: CaptureSummary;
  flash: boolean;
  gpioSkewUs: number;
  /** 04 §17 corrupt-JPEG fixture: MEDIA_READ returns truncated garbage. */
  corrupt?: boolean;
  /** 04 §17 incomplete/missing-frame fixtures: this camera index never landed. */
  missingFrameIdx?: number;
  /** MEDIA_PIVOT: the pin the host set, as the META.JSON `pivot` block. */
  pivot?: Pivot;
}

/** Captures the demo party left on the card. */
const DEMO_CAPTURES = 22;

/**
 * 04 §17 fixtures occupy the final slots of a non-empty generated gallery,
 * so `resize(n)` still means exactly n captures while normal demo galleries
 * keep something for Studio's error paths to exercise. Ids sit
 * well outside the generated WGNNNNNN/QDNNNNNN range so they can never
 * collide with a live or generated capture.
 */
const FIXTURE_CAPTURES: { id: string; corrupt?: boolean; missingFrameIdx?: number }[] = [
  { id: 'WG999901', corrupt: true },
  { id: 'WG999902', missingFrameIdx: 3 }, // incomplete: trailing frame never arrived
  { id: 'WG999903', missingFrameIdx: 1 }, // missing frame: a mid-sequence gap
];

/**
 * Synthesized frames kept in memory. Synthesis is deterministic per capture,
 * so an evicted frame comes back byte for byte; without a bound a full pull
 * of the 2048-capture gallery held 8192 frames.
 */
const FILE_CACHE_ENTRIES = 32 * 4;
const THUMB_CACHE_ENTRIES = 256;

/** Least recently used first: Map keeps insertion order, a hit re-inserts. */
export class LruCache<K, V> {
  private readonly map = new Map<K, V>();
  constructor(private readonly max: number) {}
  get size(): number {
    return this.map.size;
  }
  get(key: K): V | undefined {
    const v = this.map.get(key);
    if (v === undefined) return undefined;
    this.map.delete(key);
    this.map.set(key, v);
    return v;
  }
  set(key: K, value: V): void {
    this.map.delete(key);
    this.map.set(key, value);
    while (this.map.size > this.max) {
      const oldest = this.map.keys().next().value as K;
      this.map.delete(oldest);
    }
  }
  delete(key: K): void {
    this.map.delete(key);
  }
  clear(): void {
    this.map.clear();
  }
}

export class MockMediaStore {
  private captures: StoredCapture[] | null = null;
  private fileCache = new LruCache<string, Uint8Array>(FILE_CACHE_ENTRIES);
  private thumbCache = new LruCache<string, Uint8Array>(THUMB_CACHE_ENTRIES);
  /**
   * Frames a live capture brought with it (the Twin's renders). They cannot
   * be synthesized again, so they never go through the bounded cache.
   */
  private liveFiles = new Map<string, Uint8Array>();
  private liveThumbs = new Map<string, Uint8Array>();
  /** The device's clock, so a seeded device lists the same gallery twice. */
  private readonly now: () => number;

  constructor(opts?: { now?: () => number }) {
    this.now = opts?.now ?? Date.now;
  }
  private count = DEMO_CAPTURES;
  /** On by default — see DEFAULT_SCENARIOS.mediaInfoAsShipped. */
  private asShipped = true;

  /**
   * Answer MEDIA_INFO the way a shipped body answers it (contract D20).
   *
   * Two facts under one switch, because a mock that always sent both fields
   * was a device no host could be tested against: the firmware **never**
   * computes a per-file `sha256` — hashing four multi-megabyte JPEGs on
   * request would block the link for seconds — and it attaches `meta` only
   * when the capture's `META.JSON` could be read. While this is on, the
   * store also refuses META.JSON on MEDIA_READ, so the missing `meta` has the
   * reason the firmware would have had rather than being a bare omission.
   */
  setMediaInfoAsShipped(on: boolean) {
    this.asShipped = on;
  }

  /**
   * Resize the simulated card. 04 §19 asks for a 2,000+ entry gallery, which
   * is what pagination and the virtualized grid actually have to survive.
   * Media stays lazy — nothing is rendered until it is read.
   */
  resize(count: number) {
    const next = Math.max(0, Math.floor(count));
    if (next === this.count) return;
    this.count = next;
    this.captures = null; // includes any live captures taken since the last resize
    this.fileCache.clear();
    this.thumbCache.clear();
    this.liveFiles.clear();
    this.liveThumbs.clear();
  }

  /** Captures the card currently holds, before any live shooting. */
  get size(): number {
    return this.count;
  }

  private ensure(): StoredCapture[] {
    if (this.captures) return this.captures;
    const rnd = mulberry32(0xd4c4);
    const list: StoredCapture[] = [];
    const wiggleRecipes = ['party-neg', 'party-neg', 'superia', 'vivid', 'mono', 'warm-2007', 'disposable', 'chrome'];
    // 04 §17: the first two wiggle shots the loop produces carry an explicit
    // lighting-condition look tag, standing in for "dark party" and "direct
    // flash" fixtures. Picked by kind rather than index so a quad slot (whose
    // recipeIds must stay a 4-entry per-camera list) never gets overwritten.
    const lookTags = ['dark-party', 'direct-flash'];
    let lookTagsAssigned = 0;
    // A 2,000-shot card spans more than one night; step back proportionally
    // so timestamps stay ordered and plausible instead of piling up.
    const partyStart = this.now() - 1000 * 60 * 60 * 38 - this.count * 8 * 60 * 1000;
    let ts = partyStart;
    const fixtureCount = Math.min(FIXTURE_CAPTURES.length, this.count);
    const generatedCount = this.count - fixtureCount;
    for (let i = 0; i < generatedCount; i++) {
      const isQuad = rnd() < 0.3;
      // /DCIM folder naming: WG000041, QD000041
      const n = String(40 + i).padStart(6, '0');
      const id = isQuad ? `QD${n}` : `WG${n}`;
      ts += Math.floor(rnd() * 14 + 2) * 60 * 1000;
      const lookTag = !isQuad && lookTagsAssigned < lookTags.length ? lookTags[lookTagsAssigned++] : null;
      list.push({
        summary: {
          id,
          kind: isQuad ? 'quad' : 'wiggle',
          ts,
          recipeIds: lookTag
            ? [lookTag]
            : isQuad
              ? ['party-neg', 'motion', 'raw-digi', 'mono']
              : [wiggleRecipes[Math.floor(rnd() * wiggleRecipes.length)]],
          favorite: rnd() < 0.18,
          resolution: '1600x1200',
          totalKB: 0, // filled lazily after first encode
        },
        flash: rnd() < 0.8,
        gpioSkewUs: Math.floor(rnd() * 380 + 60),
      });
    }
    // 04 §17 fault fixtures. Timestamped before the party even started so
    // they always sort to the end of the gallery — pagination and "the first
    // capture" tests against the normal party set stay unaffected by their
    // presence, regardless of gallery size.
    FIXTURE_CAPTURES.slice(0, fixtureCount).forEach((f, i) => {
      list.push({
        summary: {
          id: f.id,
          kind: 'wiggle',
          ts: partyStart - 1000 * 60 * 60 - i * 60_000,
          recipeIds: ['party-neg'],
          favorite: false,
          resolution: '1600x1200',
          totalKB: 0,
        },
        flash: true,
        gpioSkewUs: 120,
        corrupt: f.corrupt,
        missingFrameIdx: f.missingFrameIdx,
      });
    });
    this.captures = list;
    return list;
  }

  /**
   * Register a capture taken while connected (ambient party shooting).
   *
   * `assets` (issue #72) carries real per-camera JPEG bytes rendered by a
   * frame source — the Twin's virtual sensors. When present they become the
   * capture's actual files (MEDIA_READ serves them, MEDIA_THUMB serves the
   * thumb) instead of the lazily synthesized placeholder frames. A null
   * entry falls back to synthesis for that camera only.
   */
  addLiveCapture(
    number: number,
    kind: 'wiggle' | 'quad',
    recipeIds: string[],
    flash: boolean,
    assets?: { frames?: (Uint8Array | null)[]; thumb?: Uint8Array | null },
  ): string {
    const list = this.ensure();
    const id = `${kind === 'wiggle' ? 'WG' : 'QD'}${String(number).padStart(6, '0')}`;
    let totalKB = 0;
    if (assets?.frames) {
      for (let cam = 0; cam < 4; cam++) {
        const bytes = assets.frames[cam];
        if (bytes && bytes.length > 0) {
          this.liveFiles.set(`${id}/${cam}`, bytes);
          totalKB += Math.round(bytes.length / 1024);
        }
      }
    }
    if (assets?.thumb && assets.thumb.length > 0) this.liveThumbs.set(id, assets.thumb);
    list.push({
      summary: {
        id,
        kind,
        ts: this.now(),
        recipeIds,
        favorite: false,
        resolution: '1600x1200',
        totalKB,
      },
      flash,
      // Drawn from the id, not Math.random: a replay has to list the same skew.
      gpioSkewUs: Math.floor(mulberry32(hashId(id))() * 380 + 60),
    });
    return id;
  }

  list(): CaptureSummary[] {
    return this.ensure()
      .map((c) => c.summary)
      .slice()
      .sort((a, b) => b.ts - a.ts);
  }

  countSummary() {
    const all = this.ensure();
    return {
      wiggles: all.filter((c) => c.summary.kind === 'wiggle').length,
      quads: all.filter((c) => c.summary.kind === 'quad').length,
    };
  }

  setFavorite(id: string, favorite: boolean): boolean {
    const c = this.ensure().find((x) => x.summary.id === id);
    if (!c) return false;
    c.summary.favorite = favorite;
    return true;
  }

  /**
   * MEDIA_PIVOT: store the pin as the firmware stores it, in the capture's
   * META.JSON. False when there is no such capture, or no document to write
   * into — the corrupt fixture is a folder with frames and no readable
   * META.JSON, so it answers NOT_FOUND like the body does. The pin survives
   * `mediaInfoAsShipped`: that switch withholds `meta` from MEDIA_INFO, it
   * does not empty the card.
   */
  setPivot(id: string, pivot: Pivot | null): boolean {
    const c = this.ensure().find((x) => x.summary.id === id);
    if (!c || c.corrupt) return false;
    if (pivot) c.pivot = { x: pivot.x, y: pivot.y };
    else delete c.pivot;
    return true;
  }

  pivot(id: string): Pivot | null {
    return this.ensure().find((x) => x.summary.id === id)?.pivot ?? null;
  }

  delete(id: string): boolean {
    const all = this.ensure();
    const idx = all.findIndex((x) => x.summary.id === id);
    if (idx === -1) return false;
    all.splice(idx, 1);
    for (const cam of [0, 1, 2, 3]) {
      this.fileCache.delete(`${id}/${cam}`);
      this.liveFiles.delete(`${id}/${cam}`);
    }
    this.thumbCache.delete(id);
    this.liveThumbs.delete(id);
    return true;
  }

  async info(id: string): Promise<(CaptureInfo & { corrupt?: boolean }) | null> {
    const c = this.ensure().find((x) => x.summary.id === id);
    if (!c) return null;
    const files: CaptureFile[] = [];
    for (let cam = 0; cam < 4; cam++) {
      // 04 §17 incomplete/missing-frame fixtures: a frame that never landed
      // is skipped rather than failing the whole capture — MEDIA_INFO still
      // answers, just with fewer than four files.
      const bytes = await this.fileBytesByIndex(id, cam);
      if (!bytes) continue;
      // `C1.JPG`, matching CaptureFile.name, the MEDIA_READ allow-list and
      // what the firmware writes to the card. It reported `C1_RAW.JPG` here
      // and then accepted both spellings on MEDIA_READ, so a host could round
      // trip a name the real body will refuse.
      files.push(
        this.asShipped
          ? { name: `C${cam + 1}.JPG`, sizeBytes: bytes.length }
          : { name: `C${cam + 1}.JPG`, sizeBytes: bytes.length, sha256: sha256Hex(bytes) },
      );
    }
    c.summary.totalKB = Math.round(files.reduce((a, f) => a + f.sizeBytes, 0) / 1024);
    if (this.asShipped) {
      // No readable META.JSON, so no meta key — not an empty object and not
      // zeroed fields. A host must render the absence, never a 0 V cell.
      return { ...c.summary, files, corrupt: c.corrupt === true };
    }
    const rnd = mulberry32(hashId(id) ^ 7);
    return {
      ...c.summary,
      files,
      corrupt: c.corrupt === true,
      meta: {
        flash: c.flash,
        batteryV: Math.round((3.55 + rnd() * 0.5) * 100) / 100,
        p4Firmware: '0.1.0',
        cameraFirmware: ['0.1.0', '0.1.0', '0.1.0', '0.1.0'],
        gpioSkewUs: c.gpioSkewUs,
        exposure: CAM_IDS.map((cam: CamId) => ({
          cam,
          shutter: c.flash ? '1/60' : '1/30',
          gain: Math.floor(rnd() * 12 + 4),
        })),
        // Only when a pin was set: absent is a meaning of its own (face, else centre).
        ...(c.pivot ? { pivot: { ...c.pivot } } : {}),
      },
    };
  }

  /**
   * Serve one file out of a capture folder for MEDIA_READ.
   *
   * The result is a discriminated union rather than `Uint8Array | null`
   * because the device has two different refusals here and a null cannot tell
   * them apart: a name off the allow-list is `BAD_REQUEST` (the host asked for
   * something that can never exist), a name on it that this capture does not
   * hold is `NOT_FOUND` (a frame that never landed, a thumbnail from firmware
   * that predates thumbnails). A mock that answered NOT_FOUND to both let a
   * host ship a path-traversal-shaped request and read the reply as an empty
   * gallery.
   */
  async fileBytes(id: string, name?: string): Promise<MediaFileResult> {
    // `MediaReadRequest.file` is optional and defaults to the first frame.
    const file = (name ?? 'C1.JPG').toUpperCase();
    if (!(MEDIA_READ_FILES as readonly string[]).includes(file)) {
      return {
        ok: false,
        code: 'BAD_REQUEST',
        message: `file must be one of ${MEDIA_READ_FILES.join(', ')}`,
      };
    }
    const missing = (what: string): MediaFileResult => ({
      ok: false,
      code: 'NOT_FOUND',
      message: `No ${what} in ${id}`,
    });

    if (file === 'THUMB.JPG') {
      const bytes = await this.thumb(id);
      return bytes ? { ok: true, bytes } : missing('THUMB.JPG');
    }
    if (file === 'META.JSON') {
      const bytes = await this.metaJson(id);
      return bytes ? { ok: true, bytes } : missing('META.JSON');
    }
    const camIdx = Number(file.charAt(1)) - 1;
    const bytes = await this.fileBytesByIndex(id, camIdx);
    return bytes ? { ok: true, bytes } : missing(file);
  }

  /**
   * The capture document the firmware writes beside the frames.
   *
   * Built from the same stored capture `MEDIA_INFO` answers from, so the two
   * cannot describe different photographs. It is a plausible `kino.capture`
   * v1 document, not a byte-identical copy of the firmware's — the mock has no
   * capture UUID, no node firmware versions of its own, and inventing them
   * would be a fixture pretending to be evidence.
   */
  private async metaJson(id: string): Promise<Uint8Array | null> {
    // The document MEDIA_INFO's `meta` is read out of. When it is not
    // readable the two must agree, or a host could recover through
    // MEDIA_READ what MEDIA_INFO said the body did not have.
    if (this.asShipped) return null;
    const info = await this.info(id);
    if (!info) return null;
    // On the card the pin is a top-level block; MEDIA_INFO folds it into `meta`.
    const { pivot, ...meta } = info.meta ?? {};
    const doc = {
      schema: 'kino.capture',
      version: 1,
      id: info.id,
      mode: info.kind,
      capturedAt: new Date(info.ts).toISOString(),
      /* The mock has never been told the host's clock, and says so rather
       * than claiming a dated timestamp is authoritative. */
      clockSource: 'unset',
      frameCount: info.files.length,
      resolution: info.resolution,
      status: info.files.length === CAM_IDS.length ? 'complete' : 'partial',
      files: info.files,
      meta: info.meta ? meta : undefined,
      ...(pivot ? { pivot } : {}),
    };
    return new TextEncoder().encode(JSON.stringify(doc, null, 2));
  }

  async fileBytesByIndex(id: string, camIdx: number): Promise<Uint8Array | null> {
    const key = `${id}/${camIdx}`;
    const cached = this.liveFiles.get(key) ?? this.fileCache.get(key);
    if (cached) return cached;
    const c = this.ensure().find((x) => x.summary.id === id);
    if (!c) return null;
    if (c.missingFrameIdx === camIdx) return null; // 04 §17: this frame never arrived
    const bytes = c.corrupt ? corruptJpegBytes(`${id}/${camIdx}`) : await synthesizeFrame(c, camIdx);
    this.fileCache.set(key, bytes);
    return bytes;
  }

  async thumb(id: string): Promise<Uint8Array | null> {
    const cached = this.liveThumbs.get(id) ?? this.thumbCache.get(id);
    if (cached) return cached;
    const c = this.ensure().find((x) => x.summary.id === id);
    if (!c) return null;
    const bytes = await synthesizeFrame(c, 1, 200, 150);
    this.thumbCache.set(id, bytes);
    return bytes;
  }
}

// ---- scene synthesis ----

async function synthesizeFrame(c: StoredCapture, camIdx: number, w = W, h = H): Promise<Uint8Array> {
  if (typeof document === 'undefined') {
    // Small frames (thumbs) must fit a single protocol frame; full frames
    // travel through chunked MEDIA_READ and can be large.
    return w <= 400
      ? fakeJpegBytes(`${c.summary.id}/${camIdx}/${w}`, 4000, 6000)
      : fakeJpegBytes(`${c.summary.id}/${camIdx}/${w}`, 24000, 40000);
  }
  const canvas = document.createElement('canvas');
  canvas.width = w;
  canvas.height = h;
  const ctx = canvas.getContext('2d')!;
  const rnd = mulberry32(hashId(c.summary.id));
  const scale = w / W;
  // Parallax: how far this viewpoint sits from the rig center (CAM1..CAM4).
  const eye = (camIdx - 1.5) * PARALLAX * scale;

  const [bgTop, bgBot] = BG_PAIRS[Math.floor(rnd() * BG_PAIRS.length)];
  const grad = ctx.createLinearGradient(0, 0, 0, h);
  grad.addColorStop(0, bgTop);
  grad.addColorStop(1, bgBot);
  ctx.fillStyle = grad;
  ctx.fillRect(0, 0, w, h);

  // Far layer: hanging party lights (depth ~0.15).
  for (let i = 0; i < 9; i++) {
    const x = rnd() * w + eye * 0.15;
    const y = rnd() * h * 0.35;
    const color = LIGHT_COLORS[Math.floor(rnd() * LIGHT_COLORS.length)];
    const r = (6 + rnd() * 14) * scale;
    const glow = ctx.createRadialGradient(x, y, 0, x, y, r * 3);
    glow.addColorStop(0, color);
    glow.addColorStop(1, 'transparent');
    ctx.fillStyle = glow;
    ctx.fillRect(x - r * 3, y - r * 3, r * 6, r * 6);
  }

  // Mid layer: light streaks (depth ~0.4).
  ctx.globalAlpha = 0.5;
  for (let i = 0; i < 4; i++) {
    const x0 = rnd() * w + eye * 0.4;
    const y0 = rnd() * h * 0.6;
    ctx.strokeStyle = LIGHT_COLORS[Math.floor(rnd() * LIGHT_COLORS.length)];
    ctx.lineWidth = (2 + rnd() * 4) * scale;
    ctx.beginPath();
    ctx.moveTo(x0, y0);
    ctx.quadraticCurveTo(x0 + 120 * scale, y0 + (rnd() - 0.5) * 160 * scale, x0 + 260 * scale, y0 + (rnd() - 0.5) * 80 * scale);
    ctx.stroke();
  }
  ctx.globalAlpha = 1;

  // Floor.
  ctx.fillStyle = 'rgba(8, 10, 16, 0.55)';
  ctx.fillRect(0, h * 0.74, w, h * 0.26);

  // People silhouettes: nearest shift the most between cameras.
  const people = 2 + Math.floor(rnd() * 3);
  for (let i = 0; i < people; i++) {
    const depth = 0.55 + rnd() * 0.45; // 0.55 far .. 1 near
    const px = rnd() * (w * 0.8) + w * 0.1 + eye * depth;
    const ph = (h * 0.28 + rnd() * h * 0.3) * depth;
    const pw = ph * (0.32 + rnd() * 0.1);
    const py = h * 0.86 - ph;
    ctx.fillStyle = `rgba(6, 8, 14, ${0.72 + depth * 0.25})`;
    // body
    ctx.fillRect(px - pw / 2, py + ph * 0.28, pw, ph * 0.72);
    // head
    ctx.beginPath();
    ctx.arc(px, py + ph * 0.16, ph * 0.13, 0, Math.PI * 2);
    ctx.fill();
    // one raised arm, party rules
    if (rnd() < 0.6) {
      ctx.save();
      ctx.translate(px + (rnd() < 0.5 ? -1 : 1) * pw * 0.45, py + ph * 0.36);
      ctx.rotate((rnd() - 0.2) * 1.1);
      ctx.fillRect(-pw * 0.09, -ph * 0.34, pw * 0.18, ph * 0.36);
      ctx.restore();
    }
  }

  // Flash character: bright center falloff + hard vignette.
  if (c.flash) {
    const fl = ctx.createRadialGradient(w / 2, h * 0.45, 0, w / 2, h * 0.45, w * 0.75);
    fl.addColorStop(0, 'rgba(255, 250, 235, 0.34)');
    fl.addColorStop(0.55, 'rgba(255, 245, 225, 0.10)');
    fl.addColorStop(1, 'rgba(0, 0, 0, 0.30)');
    ctx.fillStyle = fl;
    ctx.fillRect(0, 0, w, h);
  }

  // Cheap-sensor noise.
  ctx.globalAlpha = 0.06;
  for (let i = 0; i < 260 * scale; i++) {
    ctx.fillStyle = rnd() > 0.5 ? '#fff' : '#000';
    ctx.fillRect(rnd() * w, rnd() * h, 1.5, 1.5);
  }
  ctx.globalAlpha = 1;

  // Per-module sensor variation. Real OV3660 units differ slightly in
  // brightness and channel balance even with identical settings — this is
  // what sensor-matching calibration measures and corrects. CAM2 is the
  // reference, so it stays neutral.
  const VARIATION = [
    { brightness: 1.045, r: 1.03, b: 0.98 },
    { brightness: 1.0, r: 1.0, b: 1.0 },
    { brightness: 0.975, r: 0.99, b: 1.03 },
    { brightness: 1.02, r: 0.97, b: 1.04 },
  ][camIdx] ?? { brightness: 1, r: 1, b: 1 };

  if (VARIATION.brightness !== 1) {
    ctx.filter = `brightness(${VARIATION.brightness})`;
    ctx.drawImage(canvas, 0, 0);
    ctx.filter = 'none';
  }
  if (VARIATION.r !== 1 || VARIATION.b !== 1) {
    // Cheap channel trim: tint overlay in the direction of the imbalance.
    ctx.globalCompositeOperation = 'overlay';
    ctx.globalAlpha = Math.min(0.18, Math.abs(VARIATION.r - VARIATION.b) * 3);
    ctx.fillStyle = VARIATION.r > VARIATION.b ? '#ff9a5a' : '#5aa0ff';
    ctx.fillRect(0, 0, w, h);
    ctx.globalCompositeOperation = 'source-over';
    ctx.globalAlpha = 1;
  }

  // Quad slots get their recipe character; wiggles stay matched.
  if (c.summary.kind === 'quad') {
    const filters = [
      'saturate(1.15) contrast(1.08)', // party-neg
      'saturate(1.05) blur(1.2px) brightness(1.05)', // motion
      'none', // raw-digi
      'grayscale(1) contrast(1.3)', // mono
    ];
    const f = filters[camIdx] ?? 'none';
    if (f !== 'none') {
      ctx.filter = f;
      ctx.drawImage(canvas, 0, 0);
      ctx.filter = 'none';
    }
  }

  // CAM number burn-in, like the debug builds of the real firmware.
  ctx.font = `700 ${Math.max(10, 13 * scale)}px Consolas, monospace`;
  ctx.fillStyle = 'rgba(255,255,255,0.5)';
  ctx.fillText(`C${camIdx + 1}`, 8 * scale, h - 8 * scale);

  const quality = w <= 400 ? 0.7 : 0.78;
  const bytes = await encodeJpeg(canvas, quality);
  // Thumbs answer in one protocol frame — stay under MAX_PAYLOAD.
  if (w <= 400 && bytes.length > 15000) return encodeJpeg(canvas, 0.45);
  return bytes;
}

async function encodeJpeg(canvas: HTMLCanvasElement, quality: number): Promise<Uint8Array> {
  const blob = await new Promise<Blob | null>((resolve) => canvas.toBlob(resolve, 'image/jpeg', quality));
  if (!blob) throw new Error('JPEG encode failed');
  return new Uint8Array(await blob.arrayBuffer());
}

// ---- live viewfinder synthesis ----

const PREVIEW_W = 320;
const PREVIEW_H = 240;

/**
 * One animated viewfinder frame, ~CAM2 viewpoint. Time-based phase moves
 * the lights and people so polling at 4–6 fps reads as live video.
 */
export async function renderPreviewFrame(camIdx: number, phaseMs: number): Promise<Uint8Array> {
  if (typeof document === 'undefined') {
    return fakeJpegBytes(`preview/${camIdx}/${Math.floor(phaseMs / 250)}`, 5000, 4000);
  }
  const canvas = document.createElement('canvas');
  canvas.width = PREVIEW_W;
  canvas.height = PREVIEW_H;
  const ctx = canvas.getContext('2d')!;
  const t = phaseMs / 1000;
  const eye = (camIdx - 1.5) * 6;

  const bg = ctx.createLinearGradient(0, 0, 0, PREVIEW_H);
  bg.addColorStop(0, '#241038');
  bg.addColorStop(1, '#5b2a86');
  ctx.fillStyle = bg;
  ctx.fillRect(0, 0, PREVIEW_W, PREVIEW_H);

  for (let i = 0; i < 5; i++) {
    const x = ((i * 73 + Math.sin(t * 0.9 + i) * 26 + eye * 0.2) % (PREVIEW_W + 40)) - 20;
    const y = 22 + ((i * 37) % 60) + Math.cos(t * 1.3 + i * 2) * 8;
    const g = ctx.createRadialGradient(x, y, 0, x, y, 26);
    g.addColorStop(0, LIGHT_COLORS[i % LIGHT_COLORS.length]);
    g.addColorStop(1, 'transparent');
    ctx.fillStyle = g;
    ctx.fillRect(x - 26, y - 26, 52, 52);
  }

  ctx.fillStyle = 'rgba(8,10,16,0.5)';
  ctx.fillRect(0, PREVIEW_H * 0.76, PREVIEW_W, PREVIEW_H * 0.24);

  for (let i = 0; i < 3; i++) {
    const sway = Math.sin(t * (1.1 + i * 0.4) + i * 2.1) * 9;
    const px = 60 + i * 95 + sway + eye;
    const ph = 90 + i * 14 + Math.abs(Math.sin(t * 2 + i)) * 6; // dancing
    const pw = ph * 0.36;
    const py = PREVIEW_H * 0.88 - ph;
    ctx.fillStyle = 'rgba(6,8,14,0.9)';
    ctx.fillRect(px - pw / 2, py + ph * 0.26, pw, ph * 0.74);
    ctx.beginPath();
    ctx.arc(px, py + ph * 0.14, ph * 0.12, 0, Math.PI * 2);
    ctx.fill();
  }

  // sensor noise
  ctx.globalAlpha = 0.07;
  for (let i = 0; i < 120; i++) {
    ctx.fillStyle = Math.random() > 0.5 ? '#fff' : '#000';
    ctx.fillRect(Math.random() * PREVIEW_W, Math.random() * PREVIEW_H, 1, 1);
  }
  ctx.globalAlpha = 1;

  const bytes = await encodeJpeg(canvas, 0.6);
  // One preview frame = one protocol frame; keep under MAX_PAYLOAD.
  if (bytes.length > 15000) return encodeJpeg(canvas, 0.4);
  return bytes;
}

/** Node fallback: deterministic bytes with JPEG magic, for protocol tests. */
function fakeJpegBytes(seedText: string, baseSize = 24_000, spread = 40_000): Uint8Array {
  const rnd = mulberry32(hashId(seedText));
  const size = baseSize + Math.floor(rnd() * spread);
  const bytes = new Uint8Array(size);
  bytes.set([0xff, 0xd8, 0xff, 0xe0, 0x00, 0x10, 0x4a, 0x46, 0x49, 0x46, 0x00]);
  for (let i = 11; i < size - 2; i++) bytes[i] = Math.floor(rnd() * 256);
  bytes[size - 2] = 0xff;
  bytes[size - 1] = 0xd9;
  return bytes;
}

/**
 * 04 §17 corrupt-JPEG fixture: short, random bytes with the SOI marker
 * deliberately wrong so a JPEG magic-byte check fails — unlike `fakeJpegBytes`,
 * which is always a well-formed (if fake) JPEG.
 */
function corruptJpegBytes(seedText: string): Uint8Array {
  const rnd = mulberry32(hashId(seedText));
  const size = 800 + Math.floor(rnd() * 400);
  const bytes = new Uint8Array(size);
  for (let i = 0; i < size; i++) bytes[i] = Math.floor(rnd() * 256);
  bytes[0] = 0x00;
  bytes[1] = 0x00;
  return bytes;
}
