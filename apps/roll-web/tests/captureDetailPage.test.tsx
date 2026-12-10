// @vitest-environment jsdom

import { act } from 'react';
import { createRoot, type Root } from 'react-dom/client';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { ApiError, rollApi, type CaptureDetail, type RollView } from '../src/api/client';
import { CaptureDetailPage } from '../src/pages/CaptureDetailPage';

const reactTestGlobal = globalThis as typeof globalThis & { IS_REACT_ACT_ENVIRONMENT?: boolean };
reactTestGlobal.IS_REACT_ACT_ENVIRONMENT = true;

/** Just enough EventSource for the hook: named listeners and a close. */
class FakeEventSource {
  addEventListener(): void {}
  close(): void {}
}

const roll: RollView = {
  title: 'Friday party',
  status: 'live',
  photoCount: 1,
  downloadsEnabled: true,
  reactionsEnabled: true,
  createdAt: '2026-08-14T19:00:00.000Z',
  closedAt: null,
};

function detail(status: string): CaptureDetail {
  return {
    captureId: 'cap_1',
    mode: 'single',
    look: null,
    capturedAt: '2026-08-14T20:00:00.000Z',
    createdAt: '2026-08-14T20:00:01.000Z',
    frameCount: 1,
    resolution: '1600x1200',
    status,
    playback: null,
    reactionCount: 0,
    reacted: false,
    assets: [
      { role: 'kino-still', assetId: 'asset_still', frameIndex: null, mime: 'image/jpeg', bytes: 9, width: 1280, height: 960 },
    ],
  };
}

describe('capture page after the tab was away', () => {
  let container: HTMLDivElement;
  let root: Root;
  let hidden = false;

  const setHidden = async (value: boolean): Promise<void> => {
    hidden = value;
    await act(async () => {
      document.dispatchEvent(new Event('visibilitychange'));
      await Promise.resolve();
      await Promise.resolve();
    });
  };

  beforeEach(() => {
    hidden = false;
    Object.defineProperty(document, 'hidden', { configurable: true, get: () => hidden });
    container = document.createElement('div');
    document.body.append(container);
    root = createRoot(container);
    vi.spyOn(rollApi, 'getRoll').mockResolvedValue(roll);
    vi.spyOn(rollApi, 'events').mockImplementation(() => new FakeEventSource() as unknown as EventSource);
  });

  afterEach(async () => {
    await act(async () => root.unmount());
    container.remove();
    vi.restoreAllMocks();
    Object.defineProperty(document, 'hidden', { configurable: true, value: false });
  });

  async function open(): Promise<void> {
    await act(async () => {
      root.render(<CaptureDetailPage slug="party" captureId="cap_1" />);
      await Promise.resolve();
      await Promise.resolve();
      await Promise.resolve();
    });
  }

  const state = (): string | undefined =>
    [...container.querySelectorAll('.k-exif dt')].find((term) => term.textContent === 'state')?.nextElementSibling
      ?.textContent ?? undefined;

  /**
   * The stream is shut while the tab is hidden, so a `processing.completed`
   * sent while the phone was locked is never delivered. The page said
   * "processing" until it was reloaded.
   */
  it('re-reads the capture when the tab comes back', async () => {
    const getCapture = vi
      .spyOn(rollApi, 'getCapture')
      .mockResolvedValueOnce(detail('processing'))
      .mockResolvedValue(detail('ready'));
    await open();
    expect(state()).toBeDefined();
    expect(getCapture).toHaveBeenCalledTimes(1);

    await setHidden(true);
    await setHidden(false);

    expect(getCapture).toHaveBeenCalledTimes(2);
    expect(state()).toBeUndefined();
    expect(container.querySelector('.photo-page')).not.toBeNull();
  });

  it('keeps the photograph on screen when that re-read fails', async () => {
    vi.spyOn(rollApi, 'getCapture')
      .mockResolvedValueOnce(detail('ready'))
      .mockRejectedValue(new Error('offline'));
    await open();

    await setHidden(true);
    await setHidden(false);

    expect(container.querySelector('.photo-page')).not.toBeNull();
    expect(container.textContent).not.toContain('Loading photo');
  });

  it('shows the capture as gone when it was removed while the tab was away', async () => {
    vi.spyOn(rollApi, 'getCapture')
      .mockResolvedValueOnce(detail('ready'))
      .mockRejectedValue(new ApiError(404, 'CAPTURE_NOT_FOUND', 'no such capture'));
    await open();

    await setHidden(true);
    await setHidden(false);

    expect(container.querySelector('.photo-page')).toBeNull();
  });
});
