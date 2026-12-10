// Photos, grouped by day, filtered, and the sentences around them. Pure so
// the page's rules can be asserted without a DOM.

import type { CaptureKind, Pivot } from '@kino/kdp';

export interface PhotoLike {
  id: string;
  kind: CaptureKind;
  /** Epoch ms; null when nothing records when the shutter fired (a folder). */
  ts: number | null;
  favorite: boolean;
}

export type PhotoFilter = 'all' | 'wiggle' | 'quad' | 'favorites';

export const PHOTO_FILTERS: { id: PhotoFilter; label: string }[] = [
  { id: 'all', label: 'All' },
  { id: 'wiggle', label: 'Wigglegrams' },
  { id: 'quad', label: 'Four-ups' },
  { id: 'favorites', label: 'Favourites' },
];

export function filterPhotos<T extends PhotoLike>(list: T[], filter: PhotoFilter): T[] {
  return list.filter((p) => (filter === 'all' ? true : filter === 'favorites' ? p.favorite : p.kind === filter));
}

/** Newest first; photos without a time last. */
export function newestFirst<T extends PhotoLike>(list: T[]): T[] {
  return [...list].sort((a, b) => (b.ts ?? -Infinity) - (a.ts ?? -Infinity));
}

function startOfDay(d: Date): number {
  return new Date(d.getFullYear(), d.getMonth(), d.getDate()).getTime();
}

/** "Today", "Yesterday", "21 September", "21 September 2025" for another year. */
export function dayLabel(ts: number | null, now = new Date()): string {
  if (ts === null) return 'Undated';
  const d = new Date(ts);
  const diff = Math.round((startOfDay(now) - startOfDay(d)) / 86_400_000);
  if (diff === 0) return 'Today';
  if (diff === 1) return 'Yesterday';
  const sameYear = d.getFullYear() === now.getFullYear();
  return d.toLocaleDateString('en-GB', sameYear ? { day: 'numeric', month: 'long' } : { day: 'numeric', month: 'long', year: 'numeric' });
}

export interface DayGroup<T> {
  label: string;
  items: T[];
}

export function groupByDay<T extends PhotoLike>(list: T[], now = new Date()): DayGroup<T>[] {
  const groups: DayGroup<T>[] = [];
  for (const item of newestFirst(list)) {
    const label = dayLabel(item.ts, now);
    const last = groups[groups.length - 1];
    if (last && last.label === label) last.items.push(item);
    else groups.push({ label, items: [item] });
  }
  return groups;
}

/**
 * New photos that landed while browsing are counted, not inserted: the tile
 * under the cursor must stay the tile that was clicked. Deleted ones drop
 * out; the rest are refreshed in place.
 */
export function mergeArrivals<T extends PhotoLike>(shown: T[], onCard: T[]): { kept: T[]; pending: T[] } {
  const byId = new Map(onCard.map((c) => [c.id, c]));
  const kept = shown.map((c) => byId.get(c.id)).filter((c): c is T => c !== undefined);
  const keptIds = new Set(kept.map((c) => c.id));
  return { kept, pending: onCard.filter((c) => !keptIds.has(c.id)) };
}

export function arrivalsLine(n: number): string {
  return `${n} new ${n === 1 ? 'photo' : 'photos'} on the card.`;
}

/** A photo the tether could not write. The raw error names a file, not a fix. */
export const TETHER_FAILED_LINE = "A photo didn't save to this computer. Check the folder is still there and the disk has room, then turn saving off and on.";

/** The card index could not be read. */
export function cardReadLine(error: string): string {
  if (/time(d)? ?out|not answering|did not answer/i.test(error)) return "KINO didn't answer while reading the card. Open Photos again.";
  return "KINO couldn't read the card. Check the card is in KINO, then open Photos again.";
}

export function kindWord(kind: CaptureKind): string {
  return kind === 'wiggle' ? 'Wigglegram' : 'Four-up';
}

export function deleteQuestion(frames: number): string {
  return `Delete this photo? ${frames} ${frames === 1 ? 'frame' : 'frames'}. This cannot be undone.`;
}

export type SaveFormat = 'mp4' | 'gif' | 'one' | 'photos';

/** Every photograph is four lenses; fewer means a lens did not answer at the shutter. */
export const LENS_COUNT = 4;

/** "3 of 4 lenses" for a set with frames missing; null for a full one or one not read yet. */
export function lensesLine(frames: number | null): string | null {
  if (frames === null || frames >= LENS_COUNT) return null;
  return `${frames} of ${LENS_COUNT} lenses`;
}

/**
 * The tile's mark: what the frames say once they are here (null entries are
 * lenses that did not answer); before that, what KINO reported at the shutter.
 */
export function tileLensesLine(frames: (string | null)[] | null, reported: number | null): string | null {
  return lensesLine(frames ? frames.filter((f) => f !== null).length : reported);
}

const COUNT_WORD = ['no', 'one', 'two', 'three', 'four'];

/** "The four photos", or the number the card really holds. */
export function photosLabel(frames: number): string {
  if (frames === 1) return 'The one photo';
  return `The ${COUNT_WORD[frames] ?? String(frames)} photos`;
}

/** What Save offers for each kind, in the order it offers them. `frames`: how many the set really has. */
export function saveOptions(kind: CaptureKind, mp4Ok: boolean, frames: number = LENS_COUNT): { id: SaveFormat; label: string }[] {
  const photos = { id: 'photos' as const, label: photosLabel(frames) };
  if (kind === 'wiggle') {
    return [...(mp4Ok ? [{ id: 'mp4' as const, label: 'Video (MP4)' }] : []), { id: 'gif', label: 'GIF' }, photos];
  }
  return [{ id: 'one', label: 'One image' }, photos];
}

/** "Send to Roll" exists only with somewhere to send to. */
export function canSendToRoll(rollUpload: boolean, rollActive: boolean, onCard: boolean): boolean {
  return rollUpload && rollActive && onCard;
}

/** A click this close to the pin (as a fraction of the frame width) removes it. */
export const PIN_CLEAR_FRACTION = 0.06;

/**
 * Where a click on the frame leaves the pin. `click` is in fractions of the
 * shown frame, `aspect` its height over its width so the distance is round.
 * Near the pin: removed, back to the face or the centre. Anywhere else: the
 * pin moves there.
 */
export function pinAfterClick(click: Pivot, current: Pivot | null, aspect: number): Pivot | null {
  const clamp = (v: number) => Math.min(1, Math.max(0, v));
  const x = clamp(click.x);
  const y = clamp(click.y);
  if (current && Math.hypot(x - current.x, (y - current.y) * aspect) <= PIN_CLEAR_FRACTION) return null;
  return { x: Math.round(x * 1000) / 1000, y: Math.round(y * 1000) / 1000 };
}

/** The note under the photo after a click on it. */
/** The visible line under a wigglegram that says the pin exists. */
export function pinHint(pinned: boolean): string {
  return pinned ? 'Click the pin to remove it.' : 'Click the subject to pin it.';
}

export function pinNote(pin: Pivot | null, saved: boolean): string {
  const what = pin ? 'Pinned here.' : 'Pin removed.';
  return saved ? what : `${what} KINO didn't save it.`;
}
