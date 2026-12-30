import type { CaptureView } from '../api/client';
import { clockMark } from '../clock';
import { shortDate } from '../components/SiteHeader';

/** A day boundary, a clock mark, or a row of captures filed under the mark above. */
export type StreamItem =
  | { kind: 'day'; key: string; label: string; at: string }
  /**
   * `hour` is the `HH:00` this mark files under, computed here from the same
   * `Date` the day boundary already needed. `timeIndex` used to re-parse
   * `at` into a fresh `Date` per mark to work it out again, which on a roll
   * with 1,900 captures is a second full pass of date parsing on every live
   * arrival.
   */
  | { kind: 'clock'; key: string; label: string; at: string; hour: string }
  | { kind: 'row'; key: string; captures: CaptureView[] };

/** `2026-8-7` — the calendar day a capture belongs to, in the guest's own zone. */
function dayKey(at: Date): string {
  return `${String(at.getFullYear())}-${String(at.getMonth())}-${String(at.getDate())}`;
}

/**
 * How coarse a clock mark is, for a given column count.
 *
 * A mark ends the row it is standing over, so on a phone (one column) a mark
 * per MINUTE costs nothing: every tile is its own row anyway. On two, three or
 * four columns it cost everything — the captures on this roll are minutes
 * apart, so every group held one tile, every row broke after one tile, and a
 * 1440 px desktop feed was a single left-hand column with two thirds of the
 * screen black. Above one column the mark is the HOUR and the minutes fill
 * the rows underneath it; the tile then prints its own minute (`showClock`).
 */
export function markGranularity(columns: number): 'minute' | 'hour' {
  return columns > 1 ? 'hour' : 'minute';
}

/**
 * The stream: day boundaries, clock marks, and rows of tiles under them.
 *
 * The day comes from each capture's OWN `capturedAt`. It used to come from
 * `roll.createdAt` printed once on the very first mark, which on this roll put
 * `29.08.26` over a photograph taken on 07.09 and left a roll spanning ten
 * days with no boundary anywhere in it.
 */
export function streamItems(captures: readonly CaptureView[], columns: number): StreamItem[] {
  const items: StreamItem[] = [];
  const hourly = markGranularity(columns) === 'hour';
  let day: string | null = null;
  let mark: string | null = null;
  let row: CaptureView[] = [];

  const flush = (): void => {
    if (row.length === 0) return;
    items.push({ kind: 'row', key: `r_${row[0]!.captureId}`, captures: row });
    row = [];
  };

  for (const capture of captures) {
    const at = new Date(capture.capturedAt);
    const clock = clockMark(capture.capturedAt);
    const nextDay = Number.isNaN(at.getTime()) ? null : dayKey(at);
    if (nextDay !== null && nextDay !== day) {
      flush();
      day = nextDay;
      // A new day restarts the clock marks: 23:50 and 00:10 are different
      // hours anyway, but two consecutive days can share one.
      mark = null;
      items.push({
        kind: 'day',
        key: `d_${capture.captureId}`,
        label: shortDate(capture.capturedAt),
        at: capture.capturedAt,
      });
    }
    const hour = clock === '' ? '' : `${clock.slice(0, 2)}:00`;
    const nextMark = clock === '' ? '' : hourly ? hour : clock;
    if (nextMark !== mark) {
      flush();
      mark = nextMark;
      items.push({
        kind: 'clock',
        key: `t_${capture.captureId}`,
        label: nextMark,
        at: capture.capturedAt,
        hour,
      });
    }
    row.push(capture);
    if (row.length === columns) flush();
  }
  flush();
  return items;
}

/**
 * A ranked list as rows, with no day or clock marks: PICKS is in order of
 * hearts, and a mark every time the hour changed would be one a tile.
 */
export function rankedItems(captures: readonly CaptureView[], columns: number): StreamItem[] {
  const items: StreamItem[] = [];
  const width = Math.max(1, columns);
  for (let at = 0; at < captures.length; at += width) {
    const row = captures.slice(at, at + width);
    items.push({ kind: 'row', key: `p_${row[0]!.captureId}`, captures: row });
  }
  return items;
}

/**
 * A clock mark's own height: `.k-clock` is 7 + 5 px of padding around one
 * 13 px line. Measured, not guessed — the virtualiser corrects it from the
 * real element on the first measure anyway; this only has to be close enough
 * that the scrollbar is not a lie before that happens.
 */
export const CLOCK_ROW_PX = 28;

/** A day boundary is the same line with a rule beside it and more air. */
export const DAY_ROW_PX = 46;

/**
 * The facts strip under every tile (`.k-overlay`): index, four-mark, minute,
 * state and the heart, on the page rather than over the photograph, as the
 * camera's GALLERY draws a tile. 44 px, the heart's target.
 */
export const TILE_STRIP_PX = 44;

/** The page between two rows of tiles, and between two tiles in a row. */
export const TILE_GAP_PX = 2;

/**
 * How tall one row of tiles is, from the width it actually has.
 *
 * The estimate used to be a flat 220 px against a real ~300 px row, so the
 * total height was a third short: the scrollbar claimed the roll was shorter
 * than it is and the page grew under the guest's thumb as each page measured
 * itself. A tile is a 4:3 picture over the facts strip, and `columns` of them
 * share the stream's width, so the height follows from the width and nothing
 * else; the gap is the row's `paddingBottom`.
 */
export function rowEstimate(streamWidth: number, columns: number): number {
  const tile = Math.max(1, streamWidth) / Math.max(1, columns);
  return Math.round(tile * 0.75) + TILE_STRIP_PX + TILE_GAP_PX;
}

/** One entry in the time index: a label and the stream row it jumps to. */
export interface HourMark {
  key: string;
  /** `21:00`. The day it belongs to is the heading above it. */
  label: string;
  /** Index into the stream, which is what `scrollToIndex` takes. */
  index: number;
}

/** One day of the loaded roll, and the hours inside it. */
export interface DayMark extends HourMark {
  hours: HourMark[];
}

/**
 * The time index, derived from the marks already in the stream.
 *
 * A roll is an evening — or, on this one, ten days — and 1,900 captures is
 * four hundred screens of linear scrolling. This is the shortest thing that
 * makes that navigable without inventing a second data source: the stream
 * already files captures under day and clock marks, so the first mark of each
 * hour IS the row a "21:00" jump should land on. Nothing is fetched for it and
 * nothing is guessed.
 *
 * It can only offer what is LOADED — the feed is keyset-paginated and the API
 * has no time index a client could ask for a cursor by hour — so it grows as
 * the guest goes deeper. That is honest: every key in it lands on a row that
 * exists, and the panel says so.
 *
 * Days rather than a flat hour list because a flat list repeats the same six
 * characters on every key and gives the eye nothing to land on. The heading
 * carries the day once and the hours under it stay two digits wide.
 */
export function timeIndex(items: readonly StreamItem[]): DayMark[] {
  const days: DayMark[] = [];
  const seen = new Set<string>();

  items.forEach((item, index) => {
    if (item.kind === 'day') {
      days.push({ key: `d_${item.at}`, label: item.label, index, hours: [] });
      return;
    }
    if (item.kind !== 'clock') return;
    // Any falsy hour, not just the empty string: `streamItems` writes `''` for
    // an `at` it could not parse, and this function is pure and is called on
    // hand-built lists, where the field can be missing outright. An index key
    // labelled `undefined` lands the guest nowhere.
    if (!item.hour) return;
    // A stream that starts mid-day (it cannot, but the function is pure and
    // is called on hand-built lists in the tests) still gets a heading.
    if (days.length === 0) {
      days.push({ key: `d_${item.at}`, label: shortDate(item.at), index, hours: [] });
    }
    const day = days[days.length - 1]!;
    const label = item.hour;
    const key = `${day.key} ${label}`;
    if (seen.has(key)) return;
    seen.add(key);
    day.hours.push({ key, label, index });
  });

  return days.filter((day) => day.hours.length > 0);
}

/** How many hours the whole index offers — under two there is nothing to jump between. */
export function indexSize(days: readonly DayMark[]): number {
  return days.reduce((total, day) => total + day.hours.length, 0);
}
