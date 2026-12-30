/**
 * The web palette is the camera's palette.
 *
 * `src/theme.css` copies the colours out of `firmware/p4/main/ui_palette.h`
 * and the roles out of `ui_theme.h`. This parses both headers, so a colour
 * changed on the camera and not here (or here and not on the camera) fails.
 * It also measures every text pair in the camera's K_PAIRS and every pair this
 * app paints, from the CSS values, against the camera's floors.
 */
import { readFileSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';
import { LAUNCH_ROWS, launchRow } from '../src/state/launch';

const here = dirname(fileURLToPath(import.meta.url));
const read = (path: string): string => readFileSync(resolve(here, path), 'utf8');

const palette = read('../../../firmware/p4/main/ui_palette.h');
const theme = read('../../../firmware/p4/main/ui_theme.h');
const css = read('../src/theme.css');

const hex = (r: string, g: string, b: string): string =>
  `#${[r, g, b].map((part) => Number.parseInt(part, 16).toString(16).padStart(2, '0')).join('')}`;
const RGB = /RGB\(0x([0-9a-f]{2}), 0x([0-9a-f]{2}), 0x([0-9a-f]{2})\)/i;

/** `K_INK_QUIET` -> `--k-ink-quiet`. */
const cssName = (constant: string): string => `--${constant.toLowerCase().replace(/_/g, '-')}`;

/** Every custom property in theme.css, as written. */
const declared = new Map<string, string>(
  Array.from(css.matchAll(/(--k-[a-z-]+):\s*([^;]+);/g), (match) => [match[1] ?? '', (match[2] ?? '').trim()]),
);

/** A property's colour, following `var()` to the end. */
function resolveCss(name: string, seen: string[] = []): string {
  const value = declared.get(name);
  if (value === undefined) throw new Error(`theme.css has no ${name}`);
  if (seen.includes(name)) throw new Error(`theme.css loops at ${name}`);
  const alias = /^var\((--k-[a-z-]+)\)$/.exec(value);
  return alias?.[1] === undefined ? value.toLowerCase() : resolveCss(alias[1], [...seen, name]);
}

/** The camera's base colours: `#define K_X RGB(...)`. */
const colours = new Map<string, string>(
  Array.from(palette.matchAll(new RegExp(`#define (K_[A-Z_]+) ${RGB.source}`, 'gi')), (match) => [
    match[1] ?? '',
    hex(match[2] ?? '', match[3] ?? '', match[4] ?? ''),
  ]),
);

/** Row 0 of each launch table: `static const uint16_t K_LAUNCH_X[...] = { RGB(...), ...`. */
const launchRow0 = new Map<string, string>(
  Array.from(palette.matchAll(new RegExp(`(K_LAUNCH[A-Z_]*)\\[K_LAUNCH[A-Z_]*_N\\] = \\{\\s*${RGB.source}`, 'gi')), (match) => [
    match[1] ?? '',
    hex(match[2] ?? '', match[3] ?? '', match[4] ?? ''),
  ]),
);

/**
 * The roles: `#define K_ROLE K_OTHER` in either header. ui_theme.h holds the
 * launch-shade roles as statics (`#define K_ACCENT s_accent`); ui.c fills
 * those from the K_LAUNCH tables, and this table is that fill.
 */
const STATICS: Record<string, string> = {
  s_accent: 'K_LAUNCH',
  s_accent_down: 'K_LAUNCH_DOWN',
  s_accent_ink: 'K_LAUNCH_INK',
  s_sel: 'K_LAUNCH_SEL',
  s_accent_mark: 'K_LAUNCH_MARK',
};
const roles = new Map<string, string>(
  Array.from(`${palette}\n${theme}`.matchAll(/#define (K_[A-Z_]+) (K_[A-Z_]+|s_[a-z_]+)\s*$/gm), (match) => [
    match[1] ?? '',
    STATICS[match[2] ?? ''] ?? match[2] ?? '',
  ]),
);

/** A camera constant's colour, through its roles. */
function resolveCamera(constant: string, seen: string[] = []): string {
  const colour = colours.get(constant) ?? launchRow0.get(constant);
  if (colour !== undefined) return colour;
  const next = roles.get(constant);
  if (next === undefined || seen.includes(constant)) throw new Error(`the headers do not define ${constant}`);
  return resolveCamera(next, [...seen, constant]);
}

/** WCAG relative luminance, the formula ui.c's rel_lum() uses. */
function luminance(colour: string): number {
  const channel = (offset: number): number => {
    const value = Number.parseInt(colour.slice(offset, offset + 2), 16) / 255;
    return value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4;
  };
  return 0.2126 * channel(1) + 0.7152 * channel(3) + 0.0722 * channel(5);
}
function contrast(a: string, b: string): number {
  const [hi, lo] = [luminance(a), luminance(b)].sort((x, y) => y - x) as [number, number];
  return (hi + 0.05) / (lo + 0.05);
}

/** Every row of each launch table, in order: `K_LAUNCH_INK` -> ['#08080a', ...]. */
const launchRows = new Map<string, string[]>(
  Array.from(palette.matchAll(/(K_LAUNCH[A-Z_]*)\[K_LAUNCH[A-Z_]*_N\] = \{([^}]*)\}/g), (match) => [
    match[1] ?? '',
    Array.from((match[2] ?? '').matchAll(new RegExp(RGB.source, 'gi')), (rgb) => hex(rgb[1] ?? '', rgb[2] ?? '', rgb[3] ?? '')),
  ]),
);

/** launch.css: `:root[data-launch="N"] { --k-launch-x: #...; }`, one block a row. */
const launchCss = new Map<number, Map<string, string>>(
  Array.from(read('../src/launch.css').matchAll(/:root\[data-launch="(\d+)"\]\s*\{([^}]*)\}/g), (block) => [
    Number(block[1]),
    new Map(Array.from((block[2] ?? '').matchAll(/(--k-[a-z-]+):\s*(#[0-9a-f]{6});/gi), (d) => [d[1] ?? '', (d[2] ?? '').toLowerCase()])),
  ]),
);

describe('launch.css against the camera (#335)', () => {
  const rows = launchRows.get('K_LAUNCH')?.length ?? 0;

  it('has one block for every row after 0, and the app counts the same rows', () => {
    expect(rows).toBe(LAUNCH_ROWS);
    expect([...launchCss.keys()].sort()).toEqual(Array.from({ length: rows - 1 }, (_, i) => i + 1));
  });

  it('has every table at the camera value in every row', () => {
    for (const [row, declaredRow] of launchCss) {
      for (const [constant, values] of launchRows) {
        expect({ row, constant, value: declaredRow.get(cssName(constant)) }).toEqual({ row, constant, value: values[row] });
      }
    }
  });

  it('keeps the plate readable and the marks visible in every row', () => {
    const ground = resolveCss('--k-ground');
    for (const [row, r] of launchCss) {
      const get = (name: string): string => r.get(name) ?? '';
      // --k-accent-ink on --k-accent and on --k-accent-down: the roll plate.
      expect({ row, ok: contrast(get('--k-launch-ink'), get('--k-launch')) >= 4.5 }).toEqual({ row, ok: true });
      expect({ row, ok: contrast(get('--k-launch-ink'), get('--k-launch-down')) >= 4.5 }).toEqual({ row, ok: true });
      // --k-sel-ink (the ground) on --k-sel, and the mark on the ground.
      expect({ row, ok: contrast(ground, get('--k-launch-sel')) >= 4.5 }).toEqual({ row, ok: true });
      expect({ row, ok: contrast(get('--k-launch-mark'), ground) >= 3 }).toEqual({ row, ok: true });
    }
  });

  it('draws row 0 for no row, a row it has no colours for, and anything that is not a row', () => {
    expect([null, undefined, 0, 4, 15, -1, 1.5, Number.NaN].map(launchRow)).toEqual([0, 0, 0, 0, 0, 0, 0, 0]);
    expect([1, 2, 3].map(launchRow)).toEqual([1, 2, 3]);
  });
});

describe('theme.css against the camera', () => {
  it('found the camera palette in the headers', () => {
    expect(colours.size).toBeGreaterThanOrEqual(11);
    expect(launchRow0.size).toBe(5);
    expect(roles.get('K_SEL_INK')).toBe('K_GROUND');
  });

  it('has every base colour at the camera value', () => {
    for (const [constant, colour] of colours) {
      expect({ constant, value: resolveCss(cssName(constant)) }).toEqual({ constant, value: colour });
    }
  });

  it('has the launch shade at row 0 of the camera tables', () => {
    for (const [constant, colour] of launchRow0) {
      expect({ constant, value: resolveCss(cssName(constant)) }).toEqual({ constant, value: colour });
    }
  });

  it('points every role it declares where the camera points it', () => {
    let checked = 0;
    for (const constant of roles.keys()) {
      const name = cssName(constant);
      if (!declared.has(name)) continue;
      checked += 1;
      expect({ constant, value: resolveCss(name) }).toEqual({ constant, value: resolveCamera(constant) });
    }
    // face, on, on-ink, title, mark, accent, accent-down, accent-ink, sel,
    // sel-ink, accent-mark.
    expect(checked).toBeGreaterThanOrEqual(11);
  });

  it('declares nothing the camera does not have, apart from the web grid and type', () => {
    const webOnly = ['--k-grid', '--k-page-m', '--k-inset-text', '--k-frame', '--k-target', '--k-caps', '--k-sans'];
    for (const name of declared.keys()) {
      if (webOnly.includes(name)) continue;
      const constant = name.slice(2).toUpperCase().replace(/-/g, '_');
      expect({ name, known: colours.has(constant) || launchRow0.has(constant) || roles.has(constant) }).toEqual({
        name,
        known: true,
      });
    }
  });
});

describe('contrast', () => {
  /** Every X(ink, fill, min10, ...) in K_PAIRS whose floor is text, 4.5. */
  const pairs = Array.from(theme.matchAll(/X\((K_[A-Z_]+), (K_[A-Z_]+), (\d+),/g), (match) => ({
    ink: match[1] ?? '',
    fill: match[2] ?? '',
    floor: Number(match[3]) / 10,
  }));

  it('clears every K_PAIRS floor with the web values, launch row 0', () => {
    expect(pairs.length).toBeGreaterThan(20);
    for (const { ink, fill, floor } of pairs) {
      // A role the web does not declare is still the camera's colour.
      const value = (constant: string): string =>
        declared.has(cssName(constant)) ? resolveCss(cssName(constant)) : resolveCamera(constant);
      const measured = Math.round(contrast(value(ink), value(fill)) * 100) / 100;
      expect({ pair: `${ink} on ${fill}`, clears: measured >= floor }).toEqual({ pair: `${ink} on ${fill}`, clears: true });
    }
  });

  /**
   * What roll-web paints as text, ink on fill. Add a pair here in the same
   * change that first paints it.
   */
  const WEB_TEXT: Array<[string, string, string]> = [
    ['--k-ink', '--k-ground', 'every word on the page'],
    ['--k-ink-quiet', '--k-ground', 'captions, readings, second lines'],
    ['--k-fault-ink', '--k-ground', 'a failed photo, an error line, a destructive button'],
    ['--k-on-ink', '--k-on', 'a control under a finger, the update bar, NEW, a state badge'],
    ['--k-accent-ink', '--k-accent', 'the roll plate: name, count, SAVE, OPEN ROLL'],
    ['--k-accent-ink', '--k-accent-down', 'the plate buttons under a finger'],
    ['--k-sel-ink', '--k-sel', 'the tab in use, the hour you are in, a picked heart'],
    ['--k-ground', '--k-fault', 'the lost-connection line, a pressed destructive control'],
  ];

  it.each(WEB_TEXT)('%s on %s clears 4.5 (%s)', (ink, fill) => {
    expect(contrast(resolveCss(ink), resolveCss(fill))).toBeGreaterThanOrEqual(4.5);
  });

  /** Marks and frames, 3.0: the four-mark cells, the frames, the focus ring. */
  const WEB_MARKS: Array<[string, string]> = [
    ['--k-ink', '--k-ground'],
    ['--k-accent-mark', '--k-ground'],
    ['--k-fault', '--k-ground'],
    ['--k-edge', '--k-ground'],
  ];

  it.each(WEB_MARKS)('%s on %s clears 3.0', (mark, fill) => {
    expect(contrast(resolveCss(mark), resolveCss(fill))).toBeGreaterThanOrEqual(3);
  });
});
