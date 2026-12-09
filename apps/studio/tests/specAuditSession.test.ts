// Spec-audit sweep (Task 13) — the 02/07 checklist items that had no test.
// This file: the live session path (simulated gate, restart detection, protocol mismatch).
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

import { afterEach, describe, expect, it, vi } from 'vitest';
import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { MockTransport } from '@kino/kdp';
import { MockKinoDevice } from '@kino/test-fixtures';

import { connectionStrip, useConnectionStore } from '../src/state/connectionStore';
import {
  connectTransport,
  disconnect,
  getDevice,
  isSameCamera,
  isSimulated,
  recheckSession,
} from '../src/app/session';
import { clearLogs, useLogStore } from '../src/state/logStore';
import { putDraftEntry, setDraftDirty, useDraftStore } from '../src/state/draftStore';
import { ConnectionNotice } from '../src/components/ConnectionNotice';
import { resetAfterEach } from './specAudit.helper';

/**
 * The simulator behind the *session* tests below, as opposed to the raw
 * client `connectMock` above. Studio no longer owns a simulator of its own
 * (issue #110), so this file keeps the instance and drives it through the
 * `connectTransport` seam. One instance for the whole module is deliberate:
 * the session-restart and protocol-mismatch tests reconnect to the *same*
 * device and assert on what carried over.
 */
let sessionSim: MockKinoDevice | null = null;

async function connectSessionSim(): Promise<void> {
  sessionSim ??= new MockKinoDevice();
  await connectTransport(() => new MockTransport(sessionSim!), 'mock');
}

resetAfterEach();

// ---------------------------------------------------------------------------
// 02 §5 / §32 — the live handshake (carried ledger item from Task 7)
// ---------------------------------------------------------------------------

/**
 * Studio's connect sequence used to run its own HELLO loop, which meant it
 * never compared the device's boot/session ID across a reconnect: a camera
 * that rebooted looked like the same one, and drafts edited against the old
 * run stayed live. The loop now runs in `@kino/kdp`, which owns the retry,
 * nonce and session machinery — this is the end-to-end proof of the last part.
 */
/**
 * Issue #110. Removing Studio's demo device made this load-bearing: the Roll
 * page lets a session create a Roll on the camera alone, with no Roll server,
 * only when it is talking to a simulator — the reference device mints its own
 * guest URL, so the whole QR flow can be shown. That gate used to ask "is
 * this the demo transport", which was false for KINO Twin, so a Twin session
 * silently could not start a Roll at all. It now asks "is this anything other
 * than a camera on a wire".
 */
describe('#110 — the device-only Roll gate covers Twin, not just the old demo', () => {
  afterEach(async () => {
    await disconnect();
  });

  it('reports a Twin session as simulated', async () => {
    await connectTransport(() => new MockTransport(new MockKinoDevice()), 'twin');
    expect(useConnectionStore.getState().transportKind).toBe('twin');
    expect(isSimulated()).toBe(true);
  }, 20000);

  it('does not call a serial session simulated', async () => {
    await connectTransport(() => new MockTransport(new MockKinoDevice()), 'serial');
    expect(isSimulated()).toBe(false);
  }, 20000);

  it('reports no session as not simulated', async () => {
    await disconnect();
    expect(isSimulated()).toBe(false);
  });
});

describe('02 §5/§32 — session-change detection on the live path', () => {
  afterEach(async () => {
    await disconnect();
    clearLogs();
  });

  it('notices the camera rebooted under it and drops what it had cached', async () => {
    clearLogs();
    await connectSessionSim();
    expect(useConnectionStore.getState().phase).toBe('connected');

    const demo = sessionSim;
    expect(demo).not.toBeNull();
    const before = demo!.currentSessionId();

    // The camera restarts on its own. Nothing asked it to, so the link drop
    // is a fault, not an expected reboot (02 §6 "Hardware error").
    demo!.setScenario('sessionRestart', true);
    await vi.waitFor(() => expect(useConnectionStore.getState().phase).toBe('error'), {
      timeout: 10000,
    });
    expect(useConnectionStore.getState().fault).toBe('hardware');

    // Reconnecting to the same camera: same port, same everything except the
    // boot ID, which is the only thing that says the state is stale.
    await connectSessionSim();
    expect(useConnectionStore.getState().phase).toBe('connected');
    const after = demo!.currentSessionId();
    expect(after).not.toBe(before);

    const said = useLogStore
      .getState()
      .entries.filter((e) => e.msg.includes('camera restarted'));
    expect(said).toHaveLength(1);
    expect(said[0].msg).toContain(before);
    expect(said[0].msg).toContain(after);
  }, 60000);

  it('notices a soft restart even when the transport remains open', async () => {
    clearLogs();
    await connectSessionSim();
    expect(useConnectionStore.getState().phase).toBe('connected');

    const demo = sessionSim!;
    const before = demo.currentSessionId();
    putDraftEntry('shoot', { draft: { jpegQuality: 72 }, base: { jpegQuality: 85 } });
    setDraftDirty('shoot', 'Shoot');

    demo.restartSessionInPlace();
    expect(useConnectionStore.getState().phase).toBe('connected');
    await recheckSession();

    expect(demo.currentSessionId()).not.toBe(before);
    expect(useLogStore.getState().entries.filter((e) => e.msg.includes('camera restarted'))).toHaveLength(1);
    expect(useDraftStore.getState().entries).toEqual({});
    expect(useDraftStore.getState().dirty).toEqual({});
  }, 60000);

  /**
   * The other half: a boot ID that changed while Studio was not attached is
   * not news. The user disconnected deliberately, which already dropped every
   * draft, sound and bench claim — and whatever is plugged in next may not
   * even be the same camera.
   */
  it('says nothing about a restart after a deliberate disconnect', async () => {
    await connectSessionSim();
    expect(useConnectionStore.getState().phase).toBe('connected');
    const before = sessionSim!.currentSessionId();

    await disconnect();
    expect(useConnectionStore.getState().phase).toBe('disconnected');
    clearLogs();

    // Whatever gets connected next boots fresh — a different unit, or the same
    // one power-cycled on the bench. Either way this is a first session.
    sessionSim!.setScenario('sessionRestart', true);
    await connectSessionSim();
    expect(useConnectionStore.getState().phase).toBe('connected');
    expect(sessionSim!.currentSessionId()).not.toBe(before);

    expect(useLogStore.getState().entries.filter((e) => e.msg.includes('camera restarted'))).toHaveLength(0);
  }, 60000);

  /**
   * And the identity guard itself. A true two-unit swap cannot be driven
   * through `connectSessionSim()` — one simulator instance — so the
   * predicate the handler consults is asserted directly.
   */
  it('does not call a different unit a restart', () => {
    const swap = { previous: 'boot-1', current: 'boot-3', deviceId: 'kino-000099' };
    expect(isSameCamera('kino-000012', swap)).toBe(false);
    expect(isSameCamera('kino-000012', { ...swap, deviceId: 'kino-000012' })).toBe(true);
    // Firmware that predates device IDs, and a first connection, both get the
    // benefit of the doubt rather than a silent drop.
    expect(isSameCamera('kino-000012', { previous: 'boot-1', current: 'boot-2' })).toBe(true);
    expect(isSameCamera(null, swap)).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// 07 §14 — the version-mismatch trigger, end to end
// ---------------------------------------------------------------------------

describe('07 §14 — protocol mismatch on the live path', () => {
  afterEach(async () => {
    sessionSim?.setScenario('protocolMismatch', false);
    await disconnect();
    clearLogs();
  });

  it('refuses the session and raises the mismatch fault, not a bare error', async () => {
    // Connect once to get hold of the simulator, then give it firmware that
    // speaks a protocol this build does not.
    await connectSessionSim();
    await disconnect();
    sessionSim!.setScenario('protocolMismatch', true);

    await connectSessionSim();

    const state = useConnectionStore.getState();
    expect(state.phase).toBe('error');
    expect(state.fault).toBe('protocol-mismatch');
    // The message carries both numbers, which is what the banner prints.
    expect(state.error).toContain('protocol 99');
    expect(state.error).toContain('1..1');

    // The strip names it, and the banner explains it.
    expect(connectionStrip(state.phase, state.fault).label).toBe('PROTOCOL MISMATCH');
    const html = renderToStaticMarkup(
      createElement(ConnectionNotice, { phase: state.phase, fault: state.fault, error: state.error }),
    );
    expect(html).toContain('PROTOCOL MISMATCH');
    expect(html).toContain('protocol 99');

    // And nothing was left connected behind the error.
    expect(getDevice()).toBeNull();
  }, 60000);

  it('connects normally again once the scenario is off', async () => {
    await connectSessionSim();
    await disconnect();
    sessionSim!.setScenario('protocolMismatch', true);
    await connectSessionSim();
    expect(useConnectionStore.getState().fault).toBe('protocol-mismatch');

    sessionSim!.setScenario('protocolMismatch', false);
    await connectSessionSim();
    expect(useConnectionStore.getState().phase).toBe('connected');
    expect(useConnectionStore.getState().fault).toBeNull();
  }, 60000);
});
