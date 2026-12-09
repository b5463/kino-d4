import { expect, test } from '@playwright/test';

/*
 * The device UI's right-hand layout, walked on the Twin's SCREEN VIEW (#177).
 *
 * The screen view runs the real ui.c as wasm on a 2D canvas. At 1X the canvas
 * is 800x480 CSS pixels, so a logical UI coordinate is a mouse offset, and a
 * screen is recognised by a few pixels the layout guarantees: the menu's
 * plate, the rule under every detail header, the lit COLOUR segment on
 * LOOK. The walk is the thumb's: SHOOT from the card, LOOK from the finder's
 * bar, back, the menu from the finder, then each row and back, then the two
 * guards (a drag off a row, a press on the palm edge) and the shutter.
 *
 * Every tap is a coordinate the layout constants in ui.c place. Moving a
 * control there without moving it here is exactly what this spec catches.
 */

// The Twin wears launch row 0, acid, so the plate is always this colour there
// and what is selected is acid (K_LAUNCH_SEL, the same on every row).
const CARD = [0xd4, 0xff, 0x00]; // K_LAUNCH[0]: the SHOOT plate
const GROUND = [0x1a, 0x22, 0xe0]; // K_GROUND: the page
const INK = [0xf1, 0xec, 0xe2]; // K_INK: the rule under every detail header, a live control's frame
const DEAD = [0x4b, 0x53, 0xff]; // K_RULE: a dead control's frame
const SEL = [0xd4, 0xff, 0x00]; // K_SEL, acid on every launch row: a lit segment

type Rgb = [number, number, number];
const near = (p: Rgb, c: number[], tol = 24): boolean => p.every((v, i) => Math.abs(v - (c[i] ?? 0)) <= tol);
const ground = (p: Rgb): boolean => near(p, GROUND);
const sleep = (ms: number): Promise<void> => new Promise((r) => setTimeout(r, ms));

test.describe.configure({ mode: 'serial' });

test('Twin hand walk: the device UI for the hand on the shutter', async ({ page }) => {
  test.slow();
  const failures: string[] = [];
  page.on('pageerror', (e) => failures.push(`pageerror: ${e.message}`));
  page.on('console', (m) => {
    if (m.type() !== 'error') return;
    if (m.location().url.includes('/api/')) return; // no KINO server behind the preview
    failures.push(m.text());
  });

  await page.goto('/dev/twin/#screen');
  await page.getByRole('button', { name: 'POWER ON' }).first().click();
  const status = page.locator('.twin-screenview-status');
  await expect(status).toHaveText(/^FIRMWARE ui\.c/, { timeout: 60_000 });
  await page.getByRole('button', { name: '1X', exact: true }).click();

  const canvas = page.locator('canvas.twin-screenview-canvas');
  const box = await canvas.boundingBox();
  if (!box) throw new Error('no screen canvas');
  expect(Math.round(box.width)).toBe(800);
  expect(Math.round(box.height)).toBe(480);

  const px = (x: number, y: number): Promise<Rgb> =>
    page.evaluate(([px, py]) => {
      const c = document.querySelector('canvas.twin-screenview-canvas') as HTMLCanvasElement;
      const d = c.getContext('2d')!.getImageData(px, py, 1, 1).data;
      return [d[0], d[1], d[2]] as [number, number, number];
    }, [x, y] as [number, number]);

  async function tap(x: number, y: number, hold = 90): Promise<void> {
    await page.mouse.move(box!.x + x, box!.y + y);
    await page.mouse.down();
    await sleep(hold);
    await page.mouse.up();
    await sleep(700); // a move is 420 ms, plus the frame after it
  }
  async function drag(x0: number, y0: number, x1: number, y1: number): Promise<void> {
    await page.mouse.move(box!.x + x0, box!.y + y0);
    await page.mouse.down();
    await sleep(60);
    await page.mouse.move(box!.x + x1, box!.y + y1, { steps: 6 });
    await sleep(60);
    await page.mouse.up();
    await sleep(700);
  }
  async function reach(name: string, pred: () => Promise<boolean>, ms = 8000): Promise<void> {
    const t0 = Date.now();
    while (Date.now() - t0 < ms) {
      if (await pred()) return;
      await sleep(100);
    }
    throw new Error(`did not reach ${name}`);
  }

  // The menu: the SHOOT plate is the top 192 rows of the glass, bezel to
  // bezel, and the five rows sit under it. Both points are on the plate, clear
  // of SHOOT (set from the left margin) and of the mark at the right margin.
  // The third probe is the rule under the first row (y 248..249). The start
  // fills the whole glass with the launch shade while the lenses answer, and
  // the plate's two probes alone would take that for the menu.
  const isMenu = async (): Promise<boolean> =>
    near(await px(560, 20), CARD) && near(await px(660, 100), CARD) && near(await px(700, 248), INK);
  // Every detail screen draws one 2 px rule under its header, y 60..61; the menu, SHOOT and PHOTO do not.
  const hasHeader = async (): Promise<boolean> => near(await px(400, 60), INK, 12);
  // SHOOT: the page under the MENU plate and along the bar, and no header
  // rule. The bar probe sits in the TIMER panel past its widest word,
  // TIMER 10 S, which ends near x 770: the panel face or the margin, never a
  // letter.
  const isShoot = async (): Promise<boolean> =>
    ground(await px(676, 14)) && ground(await px(776, 462)) && !(await hasHeader()) && !(await isMenu());
  // LOOK: the header, the lit COLOUR segment, the back button's face (732..784,
  // clear of its arrow, which runs 749..767 on y 31).
  const isLook = async (): Promise<boolean> => (await hasHeader()) && near(await px(128, 438), SEL) && ground(await px(740, 31));
  const isDetail = async (): Promise<boolean> => (await hasHeader()) && !(await isMenu());

  const step = async (name: string, action: () => Promise<void>, check: () => Promise<boolean>): Promise<void> => {
    await test.step(name, async () => {
      await action();
      await reach(name, check);
    });
  };

  // The start (#245) ends on its own in 1.8-2.8 s; the menu is the first
  // screen. The card covers both probes about 0.2 s before the rows are down,
  // and a tap during the start would cut it short and press nothing, so the
  // walk waits the build out before its first tap.
  await reach('menu after boot', isMenu, 15_000);
  await sleep(900);
  // A fresh body shows its first-start note once, and its scrim hides the
  // card; GOT IT is the note's one row (0.4.77), at y 296.
  if (!(await isMenu())) await tap(400, 296);

  await step('SHOOT from the plate', () => tap(400, 96), isShoot);
  // MODE, the decisions group's outer end (x 564..651); the TIMER panel beyond
  // it, 660..780, switches the self-timer and opens nothing.
  await step('LOOK from the finder bar', () => tap(600, 462), isLook);
  await step('back to SHOOT', () => tap(752, 31), isShoot);
  await step('menu from the finder', () => tap(726, 31), isMenu);
  // The rows are 56 px, LOOK first, under the plate: MZ_ROW_Y(i) in ui.c.
  const row = (i: number): [number, number] => [400, 220 + i * 56];
  await step('GALLERY row', () => tap(...row(1)), isDetail);
  // The gallery's page is 0-based in ui.c and 1-based in the page script
  // (#247): the Twin opened on the second page's arrows. The demo card holds
  // 22 captures, four pages. On the first, PREV is dead and NEXT live: a live
  // control wears a K_INK frame and a dead one a K_RULE frame (ctl_face()),
  // read at the middle of the top edge.
  // The header pair: PREV 616..668, NEXT 672..724, y 5..57 (hd_prev_x()).
  const firstOf = async (prevX: number, nextX: number, y: number, w: number): Promise<boolean> =>
    near(await px(prevX + w / 2, y), DEAD) && near(await px(nextX + w / 2, y), INK);
  const galleryFirst = async (): Promise<boolean> => (await hasHeader()) && firstOf(616, 672, 5, 52);
  await test.step('the gallery opens on its first page', () =>
    reach('PREV dead and NEXT live on the first page', galleryFirst));
  // The newest photograph, the first tile: PREV dead on PHOTO's pair
  // (622..699 and 707..784, y 232..284; PH_PN_Y), NEXT live. PHOTO draws no
  // header hairline.
  await step('the newest photograph', () => tap(142, 172), async () =>
    !(await hasHeader()) && firstOf(622, 707, 232, 78));
  await step('back to the gallery', () => tap(752, 31), galleryFirst);
  await step('back from GALLERY', () => tap(752, 31), isMenu);
  await step('SETTINGS row', () => tap(...row(3)), isDetail);
  await step('back from SETTINGS', () => tap(752, 31), isMenu);
  await step('POWER row', () => tap(...row(4)), isDetail);
  await step('back from POWER', () => tap(752, 31), isMenu);
  await step('LOOK row', () => tap(...row(0)), isLook);
  await step('back from LOOK to the menu', () => tap(752, 31), isMenu);
  // A press that slides off the plate onto a row does nothing: the drift guard.
  await step('drift guard', () => drag(600, 100, 600, 300), isMenu);
  // A press on the palm's edge does nothing: the edge guard.
  await step('edge guard', () => tap(797, 300), isMenu);
  // The shutter key from the menu opens SHOOT.
  await step('the shutter opens SHOOT', () => page.keyboard.press('Space'), isShoot);

  expect(failures, failures.join('\n')).toEqual([]);
});
