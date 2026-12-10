// #283 reviewer findings: a failed update check is not "up to date", a
// camera that misses a poll is not READY, the Twin relay and the Roll server
// only take local or https addresses, a busy port is not a broken cable, and
// SHOOT takes a photo against the reference device.
import { afterEach, describe, expect, it, vi } from 'vitest';
import { MockTransport } from '@kino/kdp';
import type { DeviceInfo, Transport } from '@kino/kdp';
import { MockKinoDevice } from '@kino/test-fixtures';
import { connectTransport, disconnect, getDevice, onCaptureEvent } from '../src/app/session';
import { portInUse } from '../src/app/session/connect';
import {
  NOT_ANSWERING_LABEL,
  PORT_IN_USE_ACTION,
  PORT_IN_USE_SENTENCE,
  connectionNotice,
  connectionStrip,
  setConnection,
  useConnectionStore,
} from '../src/state/connectionStore';
import { clearDeviceState, pollFailed, pollSucceeded, useDeviceStore, usePollStore } from '../src/state/deviceStore';
import { claimDevice, releaseDevice, resetDeviceBusy, useDeviceBusy } from '../src/state/deviceBusy';
import { connectCopy } from '../src/customer/copy';
import { checkForUpdateAgain, recordUpdateCheck, updateLine, useUpdateCheckStore } from '../src/customer/kino/useUpdateCheck';
import { UPDATE_SERVER_UNREACHABLE, listFirmwareReleases } from '../src/firmware/catalog';
import type { CatalogRelease } from '../src/firmware/catalog';
import { statusBar } from '../src/pages/Overview/inspectorSections';
import { twinRelayParam } from '../src/utils/twinRelay';
import {
  HttpRollServerClient,
  INSECURE_SERVER_MESSAGE,
  SERVER_UNREACHABLE_MESSAGE,
  insecureRollServerUrl,
} from '../src/roll/HttpRollServerClient';
import { SHUTTER_OWNER, shootBlockedReason, takePhoto } from '../src/pages/Shoot/shutter';
import { savedLine } from '../src/utils/download';
import { pinHint } from '../src/customer/photos/photoGroups';

afterEach(() => {
  vi.unstubAllGlobals();
  vi.restoreAllMocks();
});

describe('1. the update check', () => {
  const info = { p4Firmware: '0.4.76', serial: 'KD4-0412' } as DeviceInfo;
  const release = (v: string): CatalogRelease => ({ release: v, compatible: true, channel: 'stable', publishedAt: '', reasons: [], notes: null, manifest: {} as CatalogRelease['manifest'] });

  it('says up to date only when the catalog answered', () => {
    expect(updateLine(null, 'ok', '0.4.76')).toBe('KINO is up to date, 0.4.76.');
    expect(updateLine(null, 'failed', '0.4.76')).toBe(
      "Couldn't check for updates. Check this computer's internet, then press Check again. KINO has 0.4.76.",
    );
    expect(updateLine(null, 'pending', '0.4.76')).not.toContain('up to date');
    expect(updateLine(release('0.5.0'), 'ok', '0.4.76')).toBe('KINO 0.5.0 is ready.');
  });

  it('records a failed check as failed and a good one as ok', () => {
    recordUpdateCheck({ ok: false, error: UPDATE_SERVER_UNREACHABLE }, info);
    expect(useUpdateCheckStore.getState()).toMatchObject({ check: 'failed', available: null });
    recordUpdateCheck({ ok: true, value: [release('0.4.76'), release('0.5.0')] }, info);
    expect(useUpdateCheckStore.getState().check).toBe('ok');
    expect(useUpdateCheckStore.getState().available?.release).toBe('0.5.0');
  });

  it('asks the catalog again when Check again is pressed after a failed check', async () => {
    const full = { ...info, hardware: 'D4-V1', protocol: 1 } as DeviceInfo;
    useDeviceStore.setState({ info: full });
    recordUpdateCheck({ ok: false, error: UPDATE_SERVER_UNREACHABLE }, full);
    const fetched = vi.fn(async () => new Response('bad gateway', { status: 502 }));
    vi.stubGlobal('fetch', fetched);
    checkForUpdateAgain();
    // Pending while it asks: the row must not keep saying the old failure.
    expect(useUpdateCheckStore.getState()).toMatchObject({ check: 'pending', serial: 'KD4-0412' });
    await vi.waitFor(() => expect(useUpdateCheckStore.getState().check).toBe('failed'));
    expect(fetched).toHaveBeenCalledTimes(1);
    clearDeviceState();
  });

  it('turns a 502 and a dead network into one plain line with the cause as detail', async () => {
    vi.stubGlobal('fetch', vi.fn(async () => new Response('bad gateway', { status: 502 })));
    expect(await listFirmwareReleases('v1', 1)).toEqual({ ok: false, error: UPDATE_SERVER_UNREACHABLE, detail: 'Firmware catalog returned 502' });
    vi.stubGlobal('fetch', vi.fn(async () => Promise.reject(new TypeError('Failed to fetch'))));
    const offline = await listFirmwareReleases('v1', 1);
    expect(offline).toMatchObject({ ok: false, error: UPDATE_SERVER_UNREACHABLE });
    expect(UPDATE_SERVER_UNREACHABLE).toBe("Couldn't reach the update server. Check this computer's internet and try again.");
  });
});

describe('3. connection health', () => {
  afterEach(() => clearDeviceState());

  it('shows NOT ANSWERING from the first unanswered read and clears on the next good poll', () => {
    expect(connectionStrip('connected', null, 0).label).toBe('KINO CONNECTED');
    pollFailed('timed out', true);
    const unanswered = usePollStore.getState().poll.unanswered;
    expect(unanswered).toBe(1);
    expect(connectionStrip('connected', null, unanswered)).toEqual({ label: NOT_ANSWERING_LABEL, led: 'warn' });
    pollSucceeded();
    expect(usePollStore.getState().poll.unanswered).toBe(0);
    expect(connectionStrip('connected', null, 0).label).toBe('KINO CONNECTED');
  });

  it('does not call a refused read unanswered, and leaves other phases alone', () => {
    pollFailed('timed out', true);
    pollFailed('BUSY');
    expect(usePollStore.getState().poll).toMatchObject({ failures: 2, unanswered: 0 });
    expect(connectionStrip('error', 'hardware', 2).label).toBe('HARDWARE ERROR');
    expect(connectionStrip('updating', null, 2).label).toBe('UPDATING');
  });

  it('says UPDATING, not READY, in the inspector during a firmware update', () => {
    const state = { ...useDeviceStore.getState(), cameras: [], storage: null, power: null };
    expect(statusBar(state, 'connected', 0)).toMatchObject({ headline: 'KINO IS READY', note: 'NOTHING TO FIX' });
    expect(statusBar(state, 'updating', 0)).toMatchObject({ severity: 'warn', headline: 'UPDATING', note: 'KEEP USB CONNECTED' });
    expect(statusBar(state, 'connected', 1)).toMatchObject({ severity: 'warn', headline: 'KINO NOT ANSWERING' });
  });
});

describe('3. a camera that stops answering, on the real poller', () => {
  afterEach(async () => {
    const pending = disconnect();
    await vi.advanceTimersByTimeAsync(1000).catch(() => {});
    await pending;
    vi.useRealTimers();
    clearDeviceState();
    setConnection({ phase: 'disconnected', fault: null, error: null, transportKind: null });
  });

  it('is NOT ANSWERING after the first missed poll and still connected until the third', async () => {
    vi.useFakeTimers();
    const mock = new MockKinoDevice();
    const pending = connectTransport(() => new MockTransport(mock), 'mock');
    await vi.advanceTimersByTimeAsync(6000);
    await pending;
    expect(useConnectionStore.getState().phase).toBe('connected');

    mock.detach();
    for (let i = 0; i < 4 && usePollStore.getState().poll.unanswered === 0; i++) {
      await vi.advanceTimersByTimeAsync(4000);
      await vi.advanceTimersByTimeAsync(3500);
    }
    const { phase, fault } = useConnectionStore.getState();
    expect(phase).toBe('connected');
    expect(usePollStore.getState().poll.unanswered).toBe(1);
    expect(connectionStrip(phase, fault, usePollStore.getState().poll.unanswered).label).toBe(NOT_ANSWERING_LABEL);

    for (let i = 0; i < 4 && useConnectionStore.getState().phase === 'connected'; i++) {
      await vi.advanceTimersByTimeAsync(4000);
      await vi.advanceTimersByTimeAsync(3500);
    }
    expect(useConnectionStore.getState()).toMatchObject({ phase: 'error', fault: 'hardware' });
  }, 30_000);
});

describe('4. ?twinWs=', () => {
  const dev = { dev: true, pageHost: 'localhost' };

  it('takes a relay on this machine in a dev build', () => {
    expect(twinRelayParam('?twinWs=ws://localhost:5180', dev)).toBe('ws://localhost:5180');
    expect(twinRelayParam('?twinWs=ws://127.0.0.1:5179', dev)).toBe('ws://127.0.0.1:5179');
    expect(twinRelayParam('?twinWs=ws://[::1]:5179', dev)).toBe('ws://[::1]:5179');
    expect(twinRelayParam('?twinWs=ws://bench.local:5179', { dev: true, pageHost: 'bench.local' })).toBe('ws://bench.local:5179');
  });

  it('refuses another host, another scheme, and every address outside a dev build', () => {
    vi.spyOn(console, 'warn').mockImplementation(() => undefined);
    expect(twinRelayParam('?twinWs=ws://evil.example:5179', dev)).toBeNull();
    expect(twinRelayParam('?twinWs=wss://localhost.evil.example', dev)).toBeNull();
    expect(twinRelayParam('?twinWs=http://localhost:5179', dev)).toBeNull();
    expect(twinRelayParam('?twinWs=not a url', dev)).toBeNull();
    expect(twinRelayParam('', dev)).toBeNull();
    expect(twinRelayParam('?twinWs=ws://localhost:5179', { dev: false, pageHost: 'localhost' })).toBeNull();
  });
});

describe('5. the Roll server address', () => {
  it('allows https anywhere and http on this machine only', () => {
    expect(insecureRollServerUrl('https://kino.acronym.sk')).toBe(false);
    expect(insecureRollServerUrl('http://localhost:3000')).toBe(false);
    expect(insecureRollServerUrl('http://127.0.0.1:3000')).toBe(false);
    expect(insecureRollServerUrl('http://kino.acronym.sk')).toBe(true);
    expect(insecureRollServerUrl('http://192.168.1.20:3000')).toBe(true);
    expect(insecureRollServerUrl('ftp://localhost')).toBe(true);
    expect(insecureRollServerUrl('not a url')).toBe(true);
    // A relative address is the origin Studio was served from.
    expect(insecureRollServerUrl('', 'https://studio.example/app/')).toBe(false);
    expect(insecureRollServerUrl('', 'http://studio.example/app/')).toBe(true);
  });

  it('never sends the provisioning token to a refused address', async () => {
    const fetchMock = vi.fn(async () => new Response('{}', { status: 200 }));
    vi.stubGlobal('fetch', fetchMock);
    const client = new HttpRollServerClient('http://roll.example.test', 'fleet-secret');
    expect(await client.testConnection()).toEqual({ ok: false, error: INSECURE_SERVER_MESSAGE });
    await expect(client.registerDevice('KINO000012', 'KINO', 'V1')).rejects.toMatchObject({
      code: 'INSECURE_SERVER_URL',
      message: INSECURE_SERVER_MESSAGE,
    });
    expect(fetchMock).not.toHaveBeenCalled();
  });

  it('still registers against localhost over http, with the token', async () => {
    const fetchMock = vi.fn(async (_url: RequestInfo | URL, _init?: RequestInit) =>
      new Response(JSON.stringify({ deviceId: 'dev_1', deviceToken: 'tok' }), { status: 200 }),
    );
    vi.stubGlobal('fetch', fetchMock);
    const client = new HttpRollServerClient('http://localhost:3000', 'fleet-secret');
    await expect(client.registerDevice('KINO000012', 'KINO', 'V1')).resolves.toMatchObject({ deviceId: 'dev_1' });
    const init = fetchMock.mock.calls[0]?.[1];
    expect((init?.headers as Record<string, string>).authorization).toBe('Bearer fleet-secret');
  });

  it('says the server cannot be reached, not "Failed to fetch"', async () => {
    vi.stubGlobal('fetch', vi.fn(async () => Promise.reject(new TypeError('Failed to fetch'))));
    const client = new HttpRollServerClient('https://roll.example.test');
    expect(await client.testConnection()).toEqual({ ok: false, error: SERVER_UNREACHABLE_MESSAGE });
    expect(SERVER_UNREACHABLE_MESSAGE).toBe("Can't reach the Roll server. Check the address and this computer's internet.");
  });
});

describe('8. a port something else holds', () => {
  afterEach(async () => {
    await disconnect();
    setConnection({ phase: 'disconnected', fault: null, error: null, transportKind: null });
  });

  const refusing = (name: string): Transport => ({
    kind: 'serial',
    open: () => Promise.reject(Object.assign(new Error('Failed to open serial port.'), { name })),
    close: async () => undefined,
    write: async () => undefined,
    onData: () => undefined,
    onClose: () => undefined,
  });

  it('knows the two errors SerialPort.open() gives for a port it cannot have', () => {
    expect(portInUse(Object.assign(new Error('x'), { name: 'NetworkError' }))).toBe(true);
    expect(portInUse(Object.assign(new Error('x'), { name: 'InvalidStateError' }))).toBe(true);
    expect(portInUse(new Error('Serial port opened but streams are unavailable'))).toBe(false);
  });

  it('reports PORT IN USE with what to close, not a broken cable', async () => {
    await connectTransport(() => refusing('NetworkError'), 'serial');
    const { phase, fault, error } = useConnectionStore.getState();
    expect({ phase, fault }).toEqual({ phase: 'error', fault: 'port-busy' });
    expect(connectionStrip(phase, fault).label).toBe('PORT IN USE');
    const notice = connectionNotice(phase, fault, error);
    expect(notice?.body).toBe("Another program or browser tab is using KINO's USB port. Close it, then connect again.");
    expect(notice?.body).not.toMatch(/serial monitor/i);
    expect(notice?.body).not.toMatch(/cable/i);
    expect(connectCopy(phase, fault, error, true, null)).toMatchObject({ sentence: PORT_IN_USE_SENTENCE, body: PORT_IN_USE_ACTION });
  });

  it('keeps HARDWARE ERROR for any other open failure', async () => {
    await connectTransport(() => refusing('NotFoundError'), 'serial');
    expect(useConnectionStore.getState().fault).toBe('hardware');
  });
});

describe('6. SHOOT against the reference device', () => {
  let sim: MockKinoDevice | null = null;
  afterEach(async () => {
    resetDeviceBusy();
    await disconnect();
    sim = null;
  });
  const connectSim = async () => {
    sim = new MockKinoDevice();
    await connectTransport(() => new MockTransport(sim!), 'mock');
    return getDevice()!;
  };

  it('takes a photo, reports it, frees the link and raises the capture event the gallery listens to', async () => {
    const dev = await connectSim();
    const seen = new Promise<string>((resolve) => {
      const off = onCaptureEvent((e) => {
        off();
        resolve(e.id);
      });
    });
    const shot = await takePhoto(dev);
    expect(shot.ok).toBe(true);
    expect(shot.line).toMatch(/^Saved/);
    expect(useDeviceBusy.getState().owner).toBeNull();
    expect(await seen).toMatch(/\S/);
  }, 20_000);

  it('is refused with the holder named while something else has the link', async () => {
    const dev = await connectSim();
    const capture = vi.spyOn(dev, 'captureNow');
    claimDevice('burnin', 'BURN-IN');
    const shot = await takePhoto(dev);
    expect(shot).toEqual({ ok: false, line: 'BURN-IN is using the link. Wait for it to finish.' });
    expect(capture).not.toHaveBeenCalled();
    expect(useDeviceBusy.getState().owner).toBe('burnin');
    releaseDevice('burnin');
  });

  it("shows the camera's reason when it will not shoot", async () => {
    const dev = await connectSim();
    sim!.setScenario('sdFull', true);
    const shot = await takePhoto(dev);
    expect(shot.ok).toBe(false);
    expect(shot.line).toMatch(/^KINO did not take the photo: .*SD card full/);
    expect(useDeviceBusy.getState().owner).toBeNull();
  });

  it('shoots under the viewfinder claim without taking or dropping it', async () => {
    const dev = await connectSim();
    claimDevice('viewfinder', 'VIEWFINDER');
    expect((await takePhoto(dev, 'viewfinder')).ok).toBe(true);
    expect(useDeviceBusy.getState()).toMatchObject({ owner: 'viewfinder', label: 'VIEWFINDER' });
    expect(SHUTTER_OWNER).not.toBe('viewfinder');
  });

  it('gives the disabled reason for the button', () => {
    expect(shootBlockedReason(null, true)).toBeNull();
    expect(shootBlockedReason('SYNC', true)).toBe('SYNC is using the link. Wait for it to finish.');
    expect(shootBlockedReason(null, false)).toMatch(/not ready/);
  });
});

describe('10. photo view lines', () => {
  it('names the saved file and says the pin exists', () => {
    expect(savedLine('WG000058.gif')).toBe('Saved WG000058.gif to Downloads.');
    expect(pinHint(false)).toBe('Click the subject to pin it.');
    expect(pinHint(true)).toBe('Click the pin to remove it.');
  });
});
