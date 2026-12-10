// Issue #72: the complete Studio loop against the reference device over raw
// KDP bytes (MockTransport + MockKinoDevice): connect, read the whole
// populateAll surface, run the bench buttons, shoot, watch the photo land
// in the gallery with real JPEG bytes, and push it into the Roll upload
// queue. A camera fault set on the device side reaches Studio only through
// the protocol.
import { describe, it, expect, afterEach } from 'vitest';
import { KinoProtocolClient, MockTransport, Cmd } from '@kino/kdp';
import type { CameraInfo, CapabilitiesResponse, MediaListResponse } from '@kino/kdp';
import { MockKinoDevice } from '@kino/test-fixtures';
import { KinoDevice } from '../src/device/KinoDevice';

describe('Studio ↔ reference device end to end', () => {
  let transport: MockTransport | null = null;

  afterEach(async () => {
    await transport?.close();
    transport = null;
  });

  it('connects, shoots, sees the photo, and queues it for upload', async () => {
    const device = new MockKinoDevice({ seed: 11 });
    device.setUartBaud(3000000); // keep the simulated transfer short
    transport = new MockTransport(device);
    await transport.open();
    const client = new KinoProtocolClient(transport);
    const dev = new KinoDevice(client);

    // Connect + the full populateAll read surface Studio performs.
    const hello = await client.hello();
    expect(hello.product).toBe('KINO');
    const info = await dev.getDeviceInfo();
    expect(info.serial).toMatch(/^KINO\d+$/);
    const caps = await client.request<CapabilitiesResponse>(Cmd.GET_CAPABILITIES);
    expect(caps.capabilities.gallery).toBe(true);
    expect(caps.capabilities.benchDiagnostics).toBe(true);
    const cams = await dev.getCameraInfo();
    expect(cams.cameras).toHaveLength(4);
    await dev.getPowerStatus();
    await dev.getStorageStatus();
    await dev.getConfig();
    await dev.getRecipes();
    await dev.getCalibration();
    await dev.getRuntimeStats();

    // Bench diagnostics buttons: test capture + link stats + hw validation.
    const test = await dev.cameraTest('cam1');
    expect(test.ok).toBe(true);
    const stats = await dev.cameraLinkStats('cam1');
    expect(stats.cam).toBe('cam1');
    const hw = await dev.getHwValidation();
    expect(hw.items.length).toBeGreaterThan(0);

    // Shoot: the same CAMERA_CAPTURE the Shoot page fires.
    const before = await dev.mediaList({ cursor: 0, limit: 1 });
    await client.request(Cmd.CAMERA_CAPTURE, {});
    let after: MediaListResponse = before;
    for (let i = 0; i < 100 && after.total <= before.total; i++) {
      await new Promise((r) => setTimeout(r, 100));
      after = await dev.mediaList({ cursor: 0, limit: 1 });
    }
    expect(after.total).toBe(before.total + 1);
    const captureId = after.items[0].id;

    // The photo is really there: thumbnail and full frame are JPEG bytes.
    const thumb = await dev.mediaThumb(captureId);
    expect([thumb[0], thumb[1]]).toEqual([0xff, 0xd8]);
    const frame = await dev.mediaRead(captureId, 'C1.JPG', 0, 4096);
    expect([frame[0], frame[1]]).toEqual([0xff, 0xd8]);
    const detail = await dev.mediaInfo(captureId);
    expect(detail.files.length).toBeGreaterThan(0);

    // Photo uploading: create a Roll, push the capture into the queue.
    const roll = await dev.rollCreate('E2E party');
    expect(roll.rollId).toBeTruthy();
    const enqueue = await dev.uploadEnqueue(captureId);
    expect(enqueue.ok).toBe(true);
    expect(enqueue.queue.pending + enqueue.queue.uploading + enqueue.queue.uploaded).toBeGreaterThan(0);

    // A device-side fault is visible only through the protocol.
    device.setCamFault('cam3', 'offline');
    const status = await client.request<CameraInfo>(Cmd.CAMERA_STATUS, { cam: 'cam3' });
    expect(status.state).toBe('offline');

    client.dispose();
  }, 30000);
});
