// firmware/updater.ts against the reference device: a target only counts as
// UPDATED when the camera says so afterwards. Three ways it must end FAILED,
// with the rest of the sequence untouched and the camera left in maintenance.
import { afterEach, describe, expect, it, vi } from 'vitest';
import { MockTransport } from '@kino/kdp';
import { MockKinoDevice } from '@kino/test-fixtures';
import { connectTransport, disconnect, getDevice } from '../src/app/session';
import { startUpdate } from '../src/firmware/updater';
import { sha256Hex } from '../src/firmware/hashing';
import type { FwPackage } from '../src/firmware/manifest';
import { setConnection, useConnectionStore } from '../src/state/connectionStore';
import { clearDeviceState } from '../src/state/deviceStore';
import { setUpdateState, useUpdateStore } from '../src/state/updateStore';

const VERSION = '9.9.9';

/** Small images so a run is a handful of chunks; the digests are real. */
async function smallPackage(): Promise<FwPackage> {
  const image = (seed: number) => Uint8Array.from({ length: 40_000 }, (_, i) => (i * 31 + seed) & 0xff);
  const p4Image = image(1);
  const xiaoImage = image(2);
  return {
    manifest: {
      schema: 1,
      product: 'kino-v1',
      version: VERSION,
      protocol: 1,
      p4: { version: VERSION, file: 'p4-app.bin', sha256: await sha256Hex(p4Image) },
      xiao: { version: VERSION, file: 'xiao-app.bin', sha256: await sha256Hex(xiaoImage) },
      compatibility: { hardware: ['v1'], minimumProtocol: 1 },
    },
    p4Image,
    xiaoImage,
    sourceName: 'test package',
  };
}

/**
 * Fake time first, then the device: the mock keeps the Date.now it was
 * built with, and one built on the real clock never finishes a camera reboot
 * in fake time. No ambient captures: one in progress refuses maintenance mode.
 */
async function connectQuietDevice(rebootKeepsPortOpen = false): Promise<MockKinoDevice> {
  vi.useFakeTimers();
  const mock = new MockKinoDevice({ ambientCaptures: false, rebootKeepsPortOpen });
  const pending = connectTransport(() => new MockTransport(mock), 'mock');
  await vi.advanceTimersByTimeAsync(6000);
  await pending;
  return mock;
}

/** Run the device's clock until the update settles. */
async function drive(run: Promise<void>): Promise<void> {
  let done = false;
  void run.finally(() => {
    done = true;
  });
  for (let ms = 0; !done && ms < 180_000; ms += 100) await vi.advanceTimersByTimeAsync(100);
  expect(done).toBe(true);
  await run;
  // A sequence that never reached a target is a broken test, not a result.
  expect(useUpdateStore.getState().fatalError).toBeNull();
}

const target = (id: string) => useUpdateStore.getState().targets.find((t) => t.id === id);

afterEach(async () => {
  vi.restoreAllMocks();
  const pending = disconnect();
  await vi.advanceTimersByTimeAsync(1000).catch(() => {});
  await pending;
  vi.useRealTimers();
  clearDeviceState();
  setUpdateState({ pkg: null, running: false, halted: false, finished: false, targets: [], fatalError: null });
  setConnection({ phase: 'disconnected', fault: null, error: null, transportKind: null });
});

describe('startUpdate', () => {
  it('halts on the failedUpdate scenario: CAM3 FAILED, CAM1-2 UPDATED, CAM4 and P4 not started', async () => {
    const mock = await connectQuietDevice();
    mock.setScenario('failedUpdate', true);

    await drive(startUpdate(await smallPackage()));

    expect(target('cam1')?.status).toBe('updated');
    expect(target('cam2')?.status).toBe('updated');
    expect(target('cam3')).toMatchObject({ status: 'failed' });
    expect(target('cam3')?.error).toMatch(/flash write failed/i);
    expect(target('cam4')?.status).toBe('not-started');
    expect(target('p4')?.status).toBe('not-started');
    expect(useUpdateStore.getState()).toMatchObject({ running: false, halted: true, finished: false });
    // Left in maintenance so RETRY continues from the failed target.
    expect(useConnectionStore.getState().phase).toBe('maintenance');
  }, 60_000);

  it('fails the target when FW_END comes back unverified', async () => {
    await connectQuietDevice();
    vi.spyOn(getDevice()!, 'fwEnd').mockResolvedValue({ ok: true, verified: false });

    await drive(startUpdate(await smallPackage()));

    expect(target('cam1')).toMatchObject({ status: 'failed', error: 'Device rejected the image after transfer' });
    expect(target('cam2')?.status).toBe('not-started');
    expect(target('p4')?.status).toBe('not-started');
    expect(useUpdateStore.getState()).toMatchObject({ halted: true, finished: false });
  }, 60_000);

  it('fails the target when the camera reports the old version after its reboot', async () => {
    await connectQuietDevice();
    const dev = getDevice()!;
    const real = dev.getCameraInfo.bind(dev);
    // The flash "succeeds" and CAM1 comes back on what it ran before.
    vi.spyOn(dev, 'getCameraInfo').mockImplementation(async () => {
      const info = await real();
      return { ...info, cameras: info.cameras.map((c) => (c.id === 'cam1' ? { ...c, firmware: '0.0.1' } : c)) };
    });

    await drive(startUpdate(await smallPackage()));

    expect(target('cam1')?.status).toBe('failed');
    expect(target('cam1')?.error).toBe(`CAM1 rebooted but reports 0.0.1, expected ${VERSION}`);
    expect(target('cam2')?.status).toBe('not-started');
    expect(useUpdateStore.getState()).toMatchObject({ halted: true, finished: false });
  }, 60_000);

  it('finishes with every target UPDATED on a healthy device', async () => {
    await connectQuietDevice();

    await drive(startUpdate(await smallPackage()));

    expect(useUpdateStore.getState().targets.map((t) => t.status)).toEqual(['updated', 'updated', 'updated', 'updated', 'updated']);
    expect(useUpdateStore.getState()).toMatchObject({ halted: false, finished: true });
    expect(useConnectionStore.getState().phase).toBe('connected');
  }, 60_000);

  // KD4-D121BC, 2026-12-11: the body restarted into the new image with COM4
  // still open, no close event, and the update ended "did not come back".
  it('finishes when the body restarts with its port still open', async () => {
    await connectQuietDevice(true);

    await drive(startUpdate(await smallPackage()));

    expect(target('p4')).toMatchObject({ status: 'updated', error: null });
    expect(useUpdateStore.getState()).toMatchObject({ halted: false, finished: true });
    expect(useConnectionStore.getState().phase).toBe('connected');
  }, 60_000);
});
