import { expect, test } from '@playwright/test';
import type { ConsoleMessage, Page } from '@playwright/test';

// The KINO Twin acceptance walk from apps/twin/README.md, driven headless
// against the same-origin preview pair (built Studio + built Twin on one
// port). Everything here goes through the real UI and the real KDP wire —
// no simulator side channels, no injected state.
//
// One serial test, two pages in one browser context: the Twin is the device
// and Studio is the client, and BroadcastChannel only reaches same-origin
// tabs, so they must share a context and stay open together.

/** Studio re-probes for a Twin tab every 3 s; a device poll is every 4 s and
 * the power/storage slice every 8 s. Cross-application assertions wait on
 * those intervals, never on a fixed sleep. */
/*
 * The budget for anything that has to cross from one app to the other.
 *
 * Doubled on a runner for the reason playwright.config.ts gives: no GPU, the
 * scene through SwiftShader, two tabs on shared cores. Used for the explicit
 * overrides too, so there is one number to change rather than five.
 */
const CROSS_APP_MS = process.env.CI ? 120_000 : 60_000;

interface Failure {
  where: string;
  text: string;
}

/**
 * Browser-reported failures for one page. Resource errors from `/api/` are
 * excluded on purpose: the Twin's Roll development bridge probes
 * `/api/healthz` on power-on, the preview server proxies `/api` to the Roll
 * API on :3000, and that service is not part of this walk. Nothing else is
 * filtered.
 */
function watchForFailures(page: Page, where: string, sink: Failure[]): void {
  page.on('console', (message: ConsoleMessage) => {
    if (message.type() !== 'error') return;
    if (message.location().url.includes('/api/')) return;
    sink.push({ where, text: message.text() });
  });
  page.on('pageerror', (error) => sink.push({ where, text: `pageerror: ${error.message}` }));
}

/** `12 CAPTURES ON CARD` / `10 LISTED · 12 ON CARD` — the card total either
 * way, and `null` while the head still says READING CARD…. */
function capturesOnCard(text: string): number | null {
  const match = /(\d+)\s+(?:CAPTURES\s+)?ON CARD/.exec(text);
  return match ? Number(match[1]) : null;
}

test.describe.configure({ mode: 'serial' });

test('Twin acceptance walk', async ({ context, page }) => {
  test.slow();
  const failures: Failure[] = [];
  watchForFailures(page, 'twin', failures);

  const header = page.locator('.twin-header');
  const shutter = page.locator('.twin-header .twin-header-control').nth(1);
  const inspector = page.locator('.twin-inspector');
  const clearance = page.locator('.twin-clearance-panel');
  const recorderStatus = page
    .locator('.twin-panel-heading')
    .filter({ hasText: 'RECORDER + EXPORTS' })
    .locator('span')
    .nth(1);

  const studio = await context.newPage();
  watchForFailures(studio, 'studio', failures);
  const connectTwin = studio.getByRole('button', { name: 'CONNECT KINO TWIN' });
  const galleryHead = studio.locator('.pagehead-actions');

  /*
   * Click CONNECT KINO TWIN, once.
   *
   * This retried the click for one run, and the retry was a mistake worth
   * leaving a note about. The connect step was failing on CI and I read it as
   * a dropped handshake; it was the same thing everything else on that runner
   * was doing, which is taking longer than the budget allowed. #173 raised the
   * budgets and the connect step passed.
   *
   * The retry then became actively harmful, because its per-attempt timeout
   * was a hardcoded 20 s while CROSS_APP_MS went to 120 s underneath it. So on
   * a slow runner it pressed CONNECT again while the first handshake was still
   * in flight - and the Twin BLOCKS ITS OWN SHUTTER while Studio owns the
   * link, so the next step waited two minutes for a shutter that was never
   * going to come back. A retry whose attempt budget is shorter than the thing
   * it is retrying is not a retry, it is a second request.
   *
   * One attempt, on the budget the rest of the walk uses. If connecting really
   * does drop at 120 s, that is a product question about `void connectTwin()`
   * discarding a rejected handshake, and it should be asked there rather than
   * papered over here.
   */
  async function connectStudioToTwin(): Promise<void> {
    await expect(connectTwin).toBeVisible({ timeout: CROSS_APP_MS });
    await connectTwin.click();
    // The top bar's chip carries the serial and the transport once the
    // handshake is through.
    await expect(studio.locator('.topbar-chip')).toContainText('KD4-SIM-0001 · TWIN', {
      timeout: CROSS_APP_MS,
    });
  }

  async function openStudioPage(label: string): Promise<void> {
    await studio.locator('.rail-nav .rail-item').filter({ hasText: label }).click();
    await expect(studio.locator('.pagehead h1')).toContainText(label);
  }

  /** The Gallery head after the card index has been read. */
  async function captureCount(): Promise<number> {
    await expect(galleryHead).toContainText('ON CARD', { timeout: CROSS_APP_MS });
    const text = await galleryHead.innerText();
    const count = capturesOnCard(text);
    if (count === null) throw new Error(`no capture count in Gallery head: ${JSON.stringify(text)}`);
    return count;
  }

  await test.step('Twin renders the D4 V1 scene without the recovery screen', async () => {
    await page.goto('/dev/twin/');
    // The brand is the wordmark image now, so assert on the mark itself
    // rather than on header text that no longer spells it out.
    await expect(header.getByAltText('KINO D4 twin')).toBeVisible();
    await expect(header).toContainText('D4 V1');
    await expect(page.locator('.twin-fatal')).toHaveCount(0);
    await expect(page.locator('.twin-viewport-canvas canvas')).toBeVisible();
    await expect(page.locator('.twin-statusbar')).toContainText('SIM OFF');
  });

  await test.step('PARTS: a component shows its dimensions and provenance', async () => {
    await page.locator('.twin-tree-label').first().click();
    await expect(inspector.locator('.twin-inspector-name')).toHaveText('Seeed Studio XIAO ESP32-S3 Sense');
    const dims = inspector
      .locator('.twin-inspector-row')
      .filter({ has: page.locator('.twin-inspector-label', { hasText: 'DIMS' }) })
      .locator('.twin-inspector-value');
    await expect(dims).toHaveText(/^[\d.?]+ × [\d.?]+ × [\d.?]+ mm$/);
    await expect(inspector.locator('.twin-badge').first()).toHaveText(
      /OFFICIAL_SPEC|SELLER_SPEC|PROVISIONAL|MEASURED|MEASURE TO LOCK/,
    );
  });

  await test.step('Optics: a lens-FOV scenario plus a pitch change move the overlap figures', async () => {
    await page.locator('#twin-fov-scenario').selectOption('70');
    const commonWidth = page.locator('.twin-optics-table tbody tr td').nth(2);
    await expect(commonWidth).toHaveText(/\d+ mm/);
    const before = await commonWidth.textContent();

    const pitch = page.getByLabel('Camera pitch (mm)');
    const current = Number(await pitch.inputValue());
    const low = Number(await pitch.getAttribute('min'));
    const high = Number(await pitch.getAttribute('max'));
    const target = current === high ? low : high;
    await pitch.fill(String(target));
    await expect(pitch).toHaveValue(String(target));
    await expect(commonWidth).not.toHaveText(before ?? '');
  });

  await test.step('POWER ON boots the simulator to SIM READY', async () => {
    // POWER ON is on the header and on the welcome card until the sim runs.
    await page.getByRole('button', { name: 'POWER ON' }).first().click();
    await expect(header).toContainText('SIM READY', { timeout: CROSS_APP_MS });
    await expect(page.locator('.twin-welcome')).toHaveCount(0);
  });

  await test.step('Studio connects to the Twin over KDP', async () => {
    // `?dev=1` is the full Studio: the rail, the inspector and CONNECT KINO
    // TWIN. A plain /studio/ opens the simple shell, which this walk does
    // not drive.
    await studio.goto('/studio/?dev=1');
    await connectStudioToTwin();
    // Shoot is the home page, and its head line (shots remaining, or no
    // card) renders only once HELLO, DEVICE_INFO, CAPABILITIES and
    // CONFIG_SCHEMA have all completed. The inspector column beside it is
    // what the Overview page used to be; its STATUS section fills from the
    // same replies.
    await expect(studio.locator('.pagehead .microlabel')).toContainText(/SHOTS REMAINING|NO SD CARD/);
    await expect(studio.locator('.insp-sec[data-section="status"] .readybar')).toContainText('KINO IS READY');
    await expect(studio.locator('.insp-sec[data-section="nextshot"]')).toContainText('Mode');
    await expect(header).toContainText('Studio CONNECTED');
  });

  await test.step('A Twin shutter lands in Studio Gallery', async () => {
    await openStudioPage('Gallery');
    const before = await captureCount();

    // The Twin blocks its own shutter while Studio owns the link, so the
    // capture is fired from the device side with Studio disconnected — which
    // also exercises the disconnect/reconnect path.
    await studio.getByRole('button', { name: 'DISCONNECT' }).click();
    await expect(studio.locator('.connect-card')).toBeVisible();
    await expect(shutter).toBeEnabled({ timeout: CROSS_APP_MS });
    await shutter.click();
    await expect(shutter).toHaveText('SHUTTER', { timeout: CROSS_APP_MS });

    await connectStudioToTwin();
    await openStudioPage('Gallery');
    await expect
      .poll(async () => capturesOnCard(await galleryHead.innerText()), { timeout: CROSS_APP_MS })
      .toBe(before + 1);
  });

  await test.step('FAULTS: Studio diagnoses CAM3 offline, then its recovery', async () => {
    await page.getByRole('button', { name: 'FAULTS', exact: true }).click();
    const cam3 = page.locator('.twin-control-row').filter({ hasText: 'CAM3' }).locator('select');
    await cam3.selectOption('offline');

    // The cameras live in the inspector column, open beside whichever page
    // is up; there is no Overview page to walk to.
    const cam3Card = studio.locator('.insp-cam').filter({ hasText: 'CAM 3' });
    await expect(cam3Card).toContainText('OFFLINE', { timeout: CROSS_APP_MS });
    await expect(studio.locator('.readybar')).toContainText('CAM 3 OFFLINE');

    await cam3.selectOption('');
    await expect(cam3Card).toContainText('READY', { timeout: CROSS_APP_MS });
  });

  await test.step('FAULTS: the pack moves in the Twin, and this body has no gauge to tell Studio with', async () => {
    const battery = studio.locator('.datarow').filter({ hasText: 'BATTERY' }).first();
    const twinBattery = page.locator('.twin-status-cell').filter({ hasText: 'BAT' });
    const low = page.locator('.twin-fault-row').filter({ hasText: 'LOW BATTERY' }).locator('input[type=checkbox]');
    const volts = async () => Number((await twinBattery.innerText()).match(/([\d.]+)V/)?.[1] ?? 'NaN');

    // This step used to check BATTERY SAG and assert the sagged voltage
    // appeared in Studio's POWER & STORAGE row. Neither half of that works
    // any more, and both for reasons worth writing down.
    //
    // Studio cannot show it: no sense divider and no gauge bus reach the P4
    // (contract D10), so GET_POWER_STATUS carries batteryV: null and
    // batteryMeasured: false on every profile that pins a real build. The
    // pack figures go on the wire only where the powerTelemetry capability
    // is true, and the base report states it false because the firmware
    // hardcodes it so.
    //
    // And BATTERY SAG cannot be seen anywhere on such a profile: it shapes
    // only that gated wire response and never touches the pack model the
    // Twin draws from, so on a real body it is now an inert switch. LOW
    // BATTERY is the one that moves the pack itself, so it is the fault this
    // walks.
    await expect(battery).toContainText('NOT MEASURED');
    const healthy = await volts();
    expect(healthy).toBeGreaterThan(3.3);

    await low.check();
    // Compared against the reading before rather than to a literal: the
    // displayed volts are computed from state of charge under the current
    // load, so the exact figure belongs to the power profile and moves when
    // it is tuned. What this step is for is that the pack moved.
    await expect.poll(volts, { timeout: CROSS_APP_MS }).toBeLessThan(healthy - 0.1);
    // ...and that it stopped at the wire.
    await expect(battery).toContainText('NOT MEASURED');

    await low.uncheck();
    await expect.poll(volts, { timeout: CROSS_APP_MS }).toBeGreaterThan(healthy - 0.1);
  });

  await test.step('A measured override tags MEASURED and refreshes the clearance findings', async () => {
    await page.getByRole('button', { name: 'PARTS', exact: true }).click();
    // The display, not the pack. This clicked '505573 LiPo' until the released
    // field body landed: the ECNs removed the battery path, the flash
    // assembly, the speaker and the bulk cap from the design, so those parts
    // have no instances any more and the POWER group they made up is not in
    // the tree at all. Any placed part exercises the measured-override flow,
    // and the display is the one that is certain to stay in the body.
    await page.locator('.twin-tree-label').filter({ hasText: 'Guition ESP32-P4' }).click();
    const before = await clearance.innerText();

    await page.getByRole('button', { name: 'MEASURE ACTUAL PART' }).click();
    await page.getByPlaceholder('114.4, 66.8, 9').fill('120, 78, 30');
    await page.getByRole('button', { name: 'SAVE MEASUREMENT' }).click();

    await expect(inspector.locator('.twin-badge').first()).toHaveText('MEASURED');
    await expect(clearance).not.toHaveText(before);
  });

  await test.step('Studio disconnects and the connect screen stays usable', async () => {
    await studio.getByRole('button', { name: 'DISCONNECT' }).click();
    await expect(studio.locator('.connect-card')).toBeVisible();
    await expect(studio.getByRole('button', { name: 'CONNECT KINO CAMERA' })).toBeVisible();
    // The Twin probe keeps running on the home screen, so the Twin is still
    // on offer after a disconnect.
    await expect(connectTwin).toBeVisible({ timeout: CROSS_APP_MS });
    await expect(header).toContainText('Studio NOT CONNECTED', { timeout: CROSS_APP_MS });
  });

  await test.step('SESSIONS: record a capture, stop, and verify the replay', async () => {
    await page.getByRole('button', { name: 'SESSIONS', exact: true }).click();
    await page.getByRole('button', { name: 'RECORD', exact: true }).click();
    await expect(recorderStatus).toHaveText('RECORDING');

    await expect(shutter).toBeEnabled();
    await shutter.click();
    await expect(shutter).toHaveText('SHUTTER', { timeout: CROSS_APP_MS });

    // STOP writes the session file; the download is accepted and discarded.
    const saved = page.waitForEvent('download');
    await page.getByRole('button', { name: 'STOP', exact: true }).click();
    await saved;
    await expect(recorderStatus).toHaveText(/[1-9]\d* EVENTS SAVED/);

    await page.getByRole('button', { name: 'VERIFY', exact: true }).click();
    // VERIFY byte-compares against a device built fresh from the seed. A
    // session recorded in a browser reports a divergence rather than
    // REPLAY OK, from a fresh Twin too (measured 2026-12-09: three fresh
    // Twins, DIVERGED AT 1767, 2073 and 1524 ms, each at the first reply):
    //  - the recorder starts after POWER ON, so the recorded device has
    //    booted and drawn from the seeded generator; the replay device has not;
    //  - the verifier listens from 0 ms and hears the ambient log events the
    //    recording's short-lived shutter client never saw;
    //  - log events carry the device clock in ms, and real timers do not
    //    land on the same millisecond twice.
    // REPLAY OK is proven where time is virtual: packages/simulator-engine
    // tests/replay.test.ts, under fake timers. What is asserted here is that
    // VERIFY returns a verdict and names where the streams parted.
    await expect(recorderStatus).toHaveText(/REPLAY OK|DIVERGED AT \d+ MS/, { timeout: 120_000 });

    await page.getByRole('button', { name: 'REPLAY 1×', exact: true }).click();
    await expect(recorderStatus).toHaveText('REPLAY COMPLETE', { timeout: 120_000 });
  });

  expect(failures, `browser errors during the walk:\n${failures.map((f) => `${f.where}: ${f.text}`).join('\n')}`)
    .toEqual([]);
});
