// Studio's camera tokens (src/styles/kino-tokens.css) against the firmware
// headers they were copied from. A colour or grid step changed on the camera
// fails here until Studio follows; a colour typed into a customer sheet that
// is not one of the camera's fails too.
import { readdirSync, readFileSync, statSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';

const root = fileURLToPath(new URL('../../../', import.meta.url));
const studio = fileURLToPath(new URL('../', import.meta.url));
const main = join(root, 'firmware/p4/main');
const read = (p: string) => readFileSync(p, 'utf8').replace(/\r\n/g, '\n');

type Rgb = [number, number, number];

/** Every #define and static table in ui_theme.h and the files it includes. */
function firmwareDefs() {
  const theme = read(join(main, 'ui_theme.h'));
  const included = [...theme.matchAll(/#include "([^"]+)"/g)].map((m) => read(join(main, m[1])));
  const layout = read(join(main, 'ui_layout.inc.c'));
  const menu = read(join(main, 'ui_screen_menu.inc.c'));
  const text = [theme, ...included, layout, menu].join('\n');
  const defs = new Map<string, string>();
  for (const m of text.matchAll(/^#define (\w+) (.+?)\s*(?:\/\*.*)?$/gm)) defs.set(m[1], m[2].trim());
  const tables = new Map<string, Rgb[]>();
  for (const m of text.matchAll(/static const uint16_t (\w+)\[\w+\] = \{([^}]*)\}/g)) {
    tables.set(
      m[1],
      [...m[2].matchAll(/RGB\(0x(\w+), 0x(\w+), 0x(\w+)\)/g)].map((c) => [parseInt(c[1], 16), parseInt(c[2], 16), parseInt(c[3], 16)]),
    );
  }
  const colourList = /#define K_COLOURS\(X\)((?:[^\n]*\\\n)*[^\n]*)/.exec(text)?.[1] ?? '';
  return { defs, tables, theme, colourList };
}

const fw = firmwareDefs();

/** A colour name to sRGB, following role aliases (K_FACE -> K_GROUND). */
function colour(name: string): Rgb {
  const idx = /^(\w+)\[(\d+)\]$/.exec(name);
  if (idx) {
    const row = fw.tables.get(idx[1])?.[Number(idx[2])];
    if (!row) throw new Error(`no table row ${name}`);
    return row;
  }
  const v = fw.defs.get(name);
  if (!v) throw new Error(`no #define ${name}`);
  const rgb = /^RGB\(0x(\w+), 0x(\w+), 0x(\w+)\)$/.exec(v);
  if (rgb) return [parseInt(rgb[1], 16), parseInt(rgb[2], 16), parseInt(rgb[3], 16)];
  if (/^K_\w+$/.test(v)) return colour(v);
  throw new Error(`${name} is ${v}, not a colour`);
}

/** A grid constant, following `(2 * GRID)` style expressions. */
function number(name: string): number {
  const v = fw.defs.get(name);
  if (!v) throw new Error(`no #define ${name}`);
  const expr = v.replace(/\b[A-Z_]+\b/g, (n) => String(number(n)));
  if (!/^[\d\s()*+-]+$/.test(expr)) throw new Error(`${name} is ${v}`);
  return Function(`return (${expr});`)() as number;
}

const lin = (c: number) => {
  const s = c / 255;
  return s <= 0.03928 ? s / 12.92 : ((s + 0.055) / 1.055) ** 2.4;
};
const lum = (c: Rgb) => 0.2126 * lin(c[0]) + 0.7152 * lin(c[1]) + 0.0722 * lin(c[2]);
const contrast = (a: Rgb, b: Rgb) => {
  const x = lum(a) + 0.05;
  const y = lum(b) + 0.05;
  return x > y ? x / y : y / x;
};
/** ui_draw_shape.inc.c's mix() and dim_ink(), on 8-bit channels. */
const mix = (a: Rgb, b: Rgb, k: number): Rgb => a.map((v, i) => v + (((b[i] - v) * k) >> 8)) as Rgb;
function dimInk(ink: Rgb, face: Rgb): Rgb {
  for (let k = 128; k >= 0; k -= 8) {
    const c = mix(ink, face, k);
    if (contrast(c, face) >= 4.6) return c;
  }
  return ink;
}
const hex = (c: Rgb) => '#' + c.map((v) => v.toString(16).padStart(2, '0')).join('');
const fromHex = (h: string): Rgb => [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16)) as Rgb;

const css = read(join(studio, 'src/styles/kino-tokens.css'));
const tokens = [...css.matchAll(/^\s*(--k-[\w-]+): ([^;]+); \/\* (.+?) \*\/$/gm)].map((m) => ({
  name: m[1],
  value: m[2].trim(),
  source: m[3].trim(),
}));
const token = (name: string) => {
  const t = tokens.find((x) => x.name === name);
  if (!t) throw new Error(`no token ${name}`);
  return fromHex(t.value);
};

describe('Studio tokens follow the camera', () => {
  it('reads the tokens', () => {
    expect(tokens.length).toBeGreaterThan(30);
  });

  it.each(tokens.map((t) => [t.name, t.source, t.value] as const))('%s is %s', (_name, source, value) => {
    const dim = /^dim_ink\((\S+), (\S+)\)$/.exec(source);
    if (dim) {
      expect(value).toBe(hex(dimInk(colour(dim[1]), colour(dim[2]))));
    } else if (value.startsWith('#')) {
      expect(value).toBe(hex(colour(source)));
    } else {
      expect(value).toBe(`${number(source)}px`);
    }
  });

  it('has a token for every base colour', () => {
    const names = [...fw.colourList.matchAll(/X\((K_\w+)\)/g)].map((m) => m[1]);
    expect(names.length).toBeGreaterThan(5);
    for (const n of names) expect(tokens.some((t) => t.source === n), n).toBe(true);
  });

  it('every K_PAIRS pair Studio draws on the acid start clears its floor', () => {
    const roleRow0: Record<string, string> = {
      K_ACCENT: 'K_LAUNCH[0]',
      K_ACCENT_DOWN: 'K_LAUNCH_DOWN[0]',
      K_ACCENT_INK: 'K_LAUNCH_INK[0]',
      K_SEL: 'K_LAUNCH_SEL[0]',
      K_ACCENT_MARK: 'K_LAUNCH_MARK[0]',
      K_PRESS: 'K_LAUNCH[0]',
      K_PRESS_INK: 'K_LAUNCH_INK[0]',
    };
    const pairs = [...fw.theme.matchAll(/X\((K_\w+), (K_\w+), (\d+),/g)];
    expect(pairs.length).toBeGreaterThan(20);
    for (const [, ink, fill, min] of pairs) {
      const c = contrast(colour(roleRow0[ink] ?? ink), colour(roleRow0[fill] ?? fill));
      expect(c, `${ink} on ${fill}`).toBeGreaterThanOrEqual(Number(min) / 10);
    }
  });

  it('the pairs only Studio draws clear 4.5:1', () => {
    const pairs: [string, string][] = [
      ['--k-accent', '--k-ground'], // the focus ring and a landed mark on the page
      ['--k-dim', '--k-ground'], // a dead control's words
      ['--k-dim-quiet', '--k-ground'],
      ['--k-black-ink', '--k-black'], // the Active Roll page
      ['--k-ink-quiet', '--k-black'],
      ['--k-dim-black', '--k-black'],
      ['--k-accent', '--k-black'],
      ['--k-fault-ink', '--k-black'],
    ];
    for (const [a, b] of pairs) expect(contrast(token(a), token(b)), `${a} on ${b}`).toBeGreaterThanOrEqual(4.5);
  });
});

/** Every file under a directory, recursively. */
function walk(dir: string): string[] {
  return readdirSync(dir).flatMap((f) => {
    const p = join(dir, f);
    return statSync(p).isDirectory() ? walk(p) : [p];
  });
}

describe('Studio draws in the camera palette', () => {
  const allowed = new Set(tokens.filter((t) => t.value.startsWith('#')).map((t) => t.value.toLowerCase()));
  const files = [
    ...walk(join(studio, 'src/customer')).filter((f) => /\.(css|tsx)$/.test(f)),
    join(studio, 'src/styles/theme-kino.css'),
    join(studio, 'src/styles/service.css'),
  ];

  it.each(files.map((f) => [f.slice(studio.length)]))('%s uses only token colours, no gradient, no round corner', (rel) => {
    const text = read(join(studio, rel)).replace(/\/\*[\s\S]*?\*\//g, '');
    const colours = [...text.matchAll(/#[0-9a-fA-F]{6}\b|#[0-9a-fA-F]{3}\b/g)].map((m) => m[0].toLowerCase());
    expect(colours.filter((c) => !allowed.has(c))).toEqual([]);
    expect(text).not.toMatch(/gradient\(/);
    expect(text).not.toMatch(/border-radius:(?!\s*(?:0[;\s]|50%))/);
  });
});
