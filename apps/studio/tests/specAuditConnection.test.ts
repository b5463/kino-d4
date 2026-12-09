// Spec-audit sweep (Task 13) — the 02/07 checklist items that had no test.
// This file: connection strip states, the recovery phase, capability acceptance.
//
// Each `describe` below is one row of `docs/audit/STUDIO_SPEC_AUDIT.md`. Rows the
// audit found ALREADY PRESENT are cited there by file:line and are not
// re-tested here; what is left is the behaviour this task had to build, so
// every test in this file is the evidence column for a gap that was closed.
//
// The sweep is split over the specAudit*.test.ts files so vitest runs them in
// parallel workers; shared setup is in specAudit.helper.ts.
//
// Environment is node (see vite.config.ts), so anything rendered goes
// through `react-dom/server` and every component under test takes its data as
// props — the same rule the Roll panels follow.

import { describe, expect, it } from 'vitest';
import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import type { Capabilities } from '@kino/kdp';

import {
  PHASE_LABEL,
  canStartConnection,
  connectionStrip,
  connectionNotice,
  setConnection,
} from '../src/state/connectionStore';
import { getBenchResult, putBenchResult, resetBenchResults } from '../src/state/benchResults';
import type { ConnectionFault, ConnectionPhase } from '../src/state/connectionStore';
import { ConnectionNotice } from '../src/components/ConnectionNotice';
import { ConnectionStrip } from '../src/components/ConnectionStrip';
import { setDeviceState, supports, useDeviceStore } from '../src/state/deviceStore';
import { navItems } from '../src/components/Sidebar';
import { connectMock, resetAfterEach } from './specAudit.helper';

resetAfterEach();

// ---------------------------------------------------------------------------
// 02 §6 — the connection strip covers all nine states
// ---------------------------------------------------------------------------

/** The nine states 02 §6 names, in spec order, with what Studio must print. */
const NINE_STATES: [string, ConnectionPhase, ConnectionFault | null, string][] = [
  ['Connected', 'connected', null, 'KINO CONNECTED'],
  ['Connecting', 'connecting', null, 'CONNECTING…'],
  ['Reconnecting', 'reconnecting', null, 'RECONNECTING…'],
  ['Maintenance', 'maintenance', null, 'MAINTENANCE'],
  ['Updating', 'updating', null, 'UPDATING'],
  ['Recovery', 'recovery', null, 'RECOVERY NEEDED'],
  ['Disconnected', 'disconnected', null, 'DISCONNECTED'],
  ['Protocol mismatch', 'error', 'protocol-mismatch', 'PROTOCOL MISMATCH'],
  ['Hardware error', 'error', 'hardware', 'HARDWARE ERROR'],
];

describe('02 §6 — connection strip states', () => {
  it.each(NINE_STATES)('names the %s state', (_spec, phase, fault, label) => {
    expect(connectionStrip(phase, fault).label).toBe(label);
  });

  /**
   * `ConnectionStrip` is the lamp both strips render — the sidebar footer
   * (Sidebar.tsx) and the top bar (shell/TopBar.tsx) — so covering it
   * covers both. It takes props: zustand hands `renderToStaticMarkup` its
   * *initial* state, so a store-driven component cannot be driven from here.
   */
  it.each(NINE_STATES)('renders the %s state as lamp + words', (_spec, phase, fault, label) => {
    const html = renderToStaticMarkup(createElement(ConnectionStrip, { phase, fault }));
    expect(html).toContain(label);
    expect(html).toContain('role="status"');
    expect(html).toContain('aria-live="polite"');
    // State is never colour alone: the lamp always ships with its words.
    expect(html).toContain('led-label');
    expect(html).toContain(`led--${connectionStrip(phase, fault).led}`);
  });

  it('gives a fault its own lamp rather than a bare ERROR', () => {
    expect(connectionStrip('error', 'protocol-mismatch').led).toBe('err');
    expect(connectionStrip('error', 'hardware').led).toBe('err');
    expect(connectionStrip('error', null).label).toBe(PHASE_LABEL.error);
    expect(connectionStrip('recovery', null).led).toBe('err');
  });

  /**
   * The toolbar's device cell is the third strip, and it had its own private
   * lamp mapping: on a protocol mismatch the status bar said PROTOCOL MISMATCH
   * while the toolbar 40 px above said ERROR, and in recovery its lamp was off
   * while the other two were red. It renders the shared component now, with
   * the label dropped in the connected state only — the serial sits beside it
   * there and would say the same thing twice.
   */
  it.each(NINE_STATES)('names the %s state in the toolbar cell too', (_spec, phase, fault, label) => {
    const html = renderToStaticMarkup(
      createElement(ConnectionStrip, { phase, fault, silentWhenConnected: true }),
    );
    expect(html).toContain(`led--${connectionStrip(phase, fault).led}`);
    if (phase === 'connected') {
      expect(html).toContain(`aria-label="${label}"`);
      expect(html).toContain('<span class="kino-status-label led-label"></span>');
    } else {
      expect(html).toContain(label);
    }
  });

  it('drops the toolbar wording only where the serial repeats it', () => {
    // The one state where the serial beside the lamp already says it.
    expect(
      renderToStaticMarkup(
        createElement(ConnectionStrip, { phase: 'connected' as const, fault: null, silentWhenConnected: true }),
      ),
    ).toContain('aria-label="KINO CONNECTED"');
    // Maintenance was an unlabelled amber lamp in the toolbar before this.
    expect(
      renderToStaticMarkup(
        createElement(ConnectionStrip, { phase: 'maintenance' as const, fault: null, silentWhenConnected: true }),
      ),
    ).toContain('MAINTENANCE');
  });
});

// ---------------------------------------------------------------------------
// 02 §6 — the `recovery` phase, swept through its consumers
// ---------------------------------------------------------------------------

describe('02 §6 — recovery phase consumers', () => {
  /**
   * A failed reboot used to land in `error`, where a new connection was
   * offered. Adding a phase silently took that away — from the one state
   * where a user is most likely to want to reach for a simulated camera.
   * This also gates Twin discovery, so losing it hides Twin entirely.
   */
  it('still allows a new connection in recovery', () => {
    expect(canStartConnection('recovery')).toBe(true);
    expect(canStartConnection('disconnected')).toBe(true);
    expect(canStartConnection('error')).toBe(true);
    for (const phase of ['connected', 'maintenance', 'updating', 'reconnecting', 'handshaking', 'connecting', 'requesting-port'] as const) {
      expect(canStartConnection(phase), `${phase} has a live session`).toBe(false);
    }
  });

  it('marks bench results stale when the board never came back', () => {
    resetBenchResults();
    setConnection({ phase: 'connected', fault: null });
    putBenchResult('timing', { spreadUs: 1730 });
    expect(getBenchResult('timing')?.staleReason).toBeNull();

    setConnection({ phase: 'recovery', fault: null });
    expect(getBenchResult('timing')?.staleReason).toBe('the link dropped after this run');
    resetBenchResults();
  });

  it('still marks them stale on the states that already did', () => {
    for (const phase of ['disconnected', 'error'] as const) {
      resetBenchResults();
      setConnection({ phase: 'connected', fault: null });
      putBenchResult('timing', { spreadUs: 1730 });
      setConnection({ phase, fault: null });
      expect(getBenchResult('timing')?.staleReason).not.toBeNull();
    }
    resetBenchResults();
  });
});

// ---------------------------------------------------------------------------
// 07 §14 — capability acceptance
// ---------------------------------------------------------------------------

describe('07 §14 — capability acceptance', () => {
  /**
   * A future camera will advertise flags this build has never heard of. The
   * gate reads flags by name, so unknown ones must be inert — not a parse
   * failure, not a nav item, not a crash.
   */
  it('tolerates unknown capability fields from a newer camera', async () => {
    const { device } = await connectMock();
    const caps = await device.getCapabilities();
    const fromTheFuture = {
      ...caps.capabilities,
      depthSensor: true,
      lensCount: 6,
      colorScience: { profile: 'kino-2' },
      rawCapture: ['dng', 'raw12'],
    } as unknown as Capabilities;

    setDeviceState({ capabilities: fromTheFuture });
    const state = useDeviceStore.getState();

    // Known flags still read correctly next to the unknown ones.
    expect(supports(state, 'customSounds')).toBe(true);
    expect(supports(state, 'linkBench')).toBe(true);
    // An unknown flag is neither trusted nor fatal — it simply is not a gate.
    const flags = { developerMode: false, rollUpload: true, gallery: true, wiggle: true, quad: true };
    expect(() => navItems(flags)).not.toThrow();
    expect(navItems(flags).map((i) => i.id)).toContain('roll');
    // The unknown fields survive the round trip into the store rather than
    // being stripped or throwing, and the gate reads them by its ordinary
    // rule — boolean if the device sent one, "assume present" otherwise.
    expect((state.capabilities as unknown as Record<string, unknown>).lensCount).toBe(6);
    expect(supports(state, 'depthSensor' as never)).toBe(true);
    expect(supports(state, 'colorScience' as never)).toBe(true);
  });

  /**
   * Fail-closed gate (audit #58). Three ways to have no loaded set, three
   * different answers: legacy firmware NACKed the command — deliberate
   * everything-on fallback; the query timed out — a device that never
   * answered gets nothing; nothing connected — nothing granted.
   */
  it('grants nothing when the capability query never answered, everything on a legacy NACK', () => {
    setDeviceState({ capabilities: null, capabilitiesState: 'unknown' });
    let state = useDeviceStore.getState();
    expect(supports(state, 'flashControl')).toBe(false);
    expect(supports(state, 'customSounds')).toBe(false);

    setDeviceState({ capabilities: null, capabilitiesState: 'legacy' });
    state = useDeviceStore.getState();
    expect(supports(state, 'flashControl')).toBe(true);
    expect(supports(state, 'linkBench')).toBe(true);

    setDeviceState({ capabilities: null, capabilitiesState: null });
    state = useDeviceStore.getState();
    expect(supports(state, 'flashControl')).toBe(false);
  });

  /**
   * A loaded set that omits a KNOWN flag (audit #CN-3). This is not a
   * hypothetical: the shipped 0.2.0 profile reports no `roll` and no
   * `recipes`, and the gate used to read both omissions as permission, which
   * put a live Roll page in front of a body that NACKs the whole family.
   */
  it('reads a known flag the device omitted as no, and an unknown one as inert', () => {
    setDeviceState({
      capabilities: {
        cameraCount: 4,
        wiggle: true,
        quad: true,
        gallery: true,
        flashControl: false,
        vsyncTelemetry: false,
        phaseCalibration: false,
        xiaoProxyUpdate: false,
        linkBench: false,
        customSounds: false,
        // roll, rollUpload, network, recipes and benchDiagnostics: not sent.
      },
      capabilitiesState: 'loaded',
    });
    const state = useDeviceStore.getState();

    expect(supports(state, 'roll')).toBe(false);
    expect(supports(state, 'rollUpload')).toBe(false);
    expect(supports(state, 'network')).toBe(false);
    expect(supports(state, 'recipes')).toBe(false);
    expect(supports(state, 'benchDiagnostics')).toBe(false);
    // What the device did send is still respected, in both directions.
    expect(supports(state, 'wiggle')).toBe(true);
    expect(supports(state, 'flashControl')).toBe(false);
    // The one true-on-absent flag: firmware older than 0.4.9 never answered
    // the question, and greying the slider would invent a limit (D11/D19).
    expect(supports(state, 'brightnessControl')).toBe(true);
    // A name this build has never heard of is not a gate and does not close one.
    expect(supports(state, 'lidar' as never)).toBe(true);
  });

  it('renders a version-mismatch banner when the camera speaks another protocol', () => {
    const detail = 'Device selected protocol 4; this client speaks 1..1';
    const notice = connectionNotice('error', 'protocol-mismatch', detail);
    expect(notice).not.toBeNull();

    const html = renderToStaticMarkup(
      createElement(ConnectionNotice, { phase: 'error' as const, fault: 'protocol-mismatch' as const, error: detail }),
    );
    expect(html).toContain('PROTOCOL MISMATCH');
    expect(html).toContain(detail);
    // 02 §31: say what to do, not just that something broke.
    expect(html.toLowerCase()).toContain('update');
  });

  it('points a camera that never came back at the recovery procedure', () => {
    const html = renderToStaticMarkup(
      createElement(ConnectionNotice, {
        phase: 'recovery' as const,
        fault: null,
        error: 'KINO did not come back after reboot. Check the cable and reconnect.',
      }),
    );
    expect(html).toContain('RECOVERY NEEDED');
    // The ROM-loader procedure lives in the notice itself — the old text
    // pointed at Updates › Advanced Recovery, which needs a session this
    // state never has (issue #86).
    expect(html).toContain('esptool.py');
    expect(html).toContain('hold BOOT');
  });

  it('says nothing at all in the states that are not faults', () => {
    expect(connectionNotice('connected', null, null)).toBeNull();
    expect(connectionNotice('disconnected', null, null)).toBeNull();
    expect(
      renderToStaticMarkup(
        createElement(ConnectionNotice, { phase: 'connected' as const, fault: null, error: null }),
      ),
    ).toBe('');
  });
});
