// @vitest-environment jsdom

import { act } from 'react';
import { createRoot, type Root } from 'react-dom/client';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { ApiError } from '../src/api/client';
import {
  createHostApi,
  type HostApi,
  type HostCameraView,
  type HostCaptureView,
  type HostRollEvent,
  type HostRollView,
} from '../src/api/hostClient';
import {
  LEGACY_HOST_TOKEN_KEY,
  createHostRoll,
  hostTokenFromInput,
  readHostSession,
  signInHost,
  signOutHost,
  takeHostToken,
  type HostGate,
} from '../src/api/hostSession';
import { UpdatedAgo, agoWords } from '../src/components/host/UpdatedAgo';
import { cameraReport, worstCamera } from '../src/components/host/CameraPanel';
import { largeOf } from '../src/components/host/CaptureViewer';
import { HostDashboardPage } from '../src/pages/HostDashboardPage';
import { HostDashboard } from '../src/pages/HostDashboardView';
import { NewRollPage } from '../src/pages/NewRollPage';
import { matchRoute } from '../src/routes';

vi.mock('qrcode', () => ({ default: { toDataURL: vi.fn().mockResolvedValue('data:image/png;base64,qr') } }));

const reactTestGlobal = globalThis as typeof globalThis & { IS_REACT_ACT_ENVIRONMENT?: boolean };
reactTestGlobal.IS_REACT_ACT_ENVIRONMENT = true;
window.scrollTo = (): undefined => undefined;

const roll: HostRollView = {
  rollId: 'roll_1',
  slug: 'ABC234',
  title: 'Launch party',
  status: 'live',
  privacy: 'unlisted',
  hasPin: false,
  downloadsEnabled: true,
  reactionsEnabled: true,
  deviceSerial: null,
  guestUrl: 'https://roll.test/r/ABC234',
  createdAt: '2026-08-20T12:00:00.000Z',
  closedAt: null,
  counts: { captures: 2, pending: 0, hidden: 0 },
  guests: 3,
};

const capture = (id: string, extra: Partial<HostCaptureView> = {}): HostCaptureView => ({
  captureId: id,
  mode: 'wiggle',
  look: null,
  capturedAt: '2026-08-20T12:01:00.000Z',
  createdAt: '2026-08-20T12:01:01.000Z',
  frameCount: 4,
  resolution: '2048x1536',
  status: 'ready',
  assets: [
    { assetId: `${id}_thumb`, role: 'thumb', frameIndex: null },
    { assetId: `${id}_still`, role: 'kino-still', frameIndex: null },
    { assetId: `${id}_frame`, role: 'kino-still', frameIndex: 2 },
  ] as HostCaptureView['assets'],
  visible: true,
  deletedAt: null,
  purgeAfter: null,
  ...extra,
});

const camera: HostCameraView = {
  deviceId: 'dev_1',
  serial: 'KINO-D4-001',
  lastSeenAt: new Date().toISOString(),
  pending: 0,
  uploading: 0,
  failed: 0,
  serverState: 'reachable',
  firmware: '0.4.77',
  uploadPaused: false,
  tokenRevoked: false,
};

function fakeApi(overrides: Partial<HostApi> = {}): HostApi {
  return {
    resolveSession: vi.fn().mockResolvedValue(roll),
    setKeepSignedIn: vi.fn().mockResolvedValue(roll),
    getRoll: vi.fn().mockResolvedValue(roll),
    updateRoll: vi.fn().mockResolvedValue(roll),
    listCaptures: vi.fn().mockResolvedValue({ items: [capture('cap_1'), capture('cap_2')], hasMore: false }),
    getCapture: vi.fn().mockResolvedValue(capture('cap_1')),
    hide: vi.fn().mockResolvedValue({ captureId: 'cap_1', visible: false, deletedAt: null, purgeAfter: null }),
    unhide: vi.fn().mockResolvedValue({ captureId: 'cap_1', visible: true, deletedAt: null, purgeAfter: null }),
    deleteCapture: vi.fn().mockResolvedValue({
      captureId: 'cap_1',
      visible: true,
      deletedAt: '2026-08-20T12:06:00.000Z',
      purgeAfter: '2026-08-27T12:06:00.000Z',
    }),
    restore: vi.fn().mockResolvedValue({ captureId: 'cap_1', visible: true, deletedAt: null, purgeAfter: null }),
    clearRoll: vi.fn().mockResolvedValue({ cleared: 1 }),
    regenerateSlug: vi.fn(),
    replaceHostLink: vi.fn().mockResolvedValue({ hostToken: 'hrt_new', hostUrl: 'https://roll.test/host#token=hrt_new' }),
    removeCamera: vi.fn().mockResolvedValue(roll),
    allowCamera: vi.fn().mockResolvedValue(roll),
    startExport: vi.fn(),
    latestExport: vi.fn().mockResolvedValue(null),
    getExport: vi.fn(),
    exportEstimate: vi.fn().mockRejectedValue(new ApiError(404, 'NOT_FOUND', 'no estimate')),
    assetBlob: vi.fn(() => Promise.resolve(new Blob(['jpeg'], { type: 'image/jpeg' }))),
    events: vi.fn(() => vi.fn()),
    ...overrides,
  };
}

function fakeGate(overrides: Partial<HostGate> = {}): HostGate {
  return {
    take: vi.fn(() => null),
    signIn: vi.fn().mockResolvedValue({ ...roll, session: { cookie: true, keepSignedIn: true } }),
    read: vi.fn().mockResolvedValue(null),
    signOut: vi.fn().mockResolvedValue(undefined),
    createRoll: vi.fn().mockResolvedValue({
      rollId: 'roll_1',
      slug: 'ABC234',
      guestUrl: 'https://roll.test/r/ABC234',
      hostToken: 'hrt_fresh',
      hostUrl: 'https://roll.test/host#token=hrt_fresh',
    }),
    ...overrides,
  };
}

let container: HTMLDivElement;
let root: Root;

beforeEach(() => {
  window.localStorage.clear();
  window.sessionStorage.clear();
  URL.createObjectURL = vi.fn(() => 'blob:picture');
  URL.revokeObjectURL = vi.fn();
  container = document.createElement('div');
  document.body.append(container);
  root = createRoot(container);
});

afterEach(async () => {
  await act(async () => root.unmount());
  container.remove();
  vi.unstubAllGlobals();
  vi.useRealTimers();
});

const within = (scope: ParentNode, label: string): HTMLButtonElement | undefined =>
  [...scope.querySelectorAll('button')].find((item) => item.textContent === label);
const button = (label: string): HTMLButtonElement | undefined => within(document.body, label);

async function waitFor(check: () => boolean, what: string, timeoutMs = 2_000): Promise<void> {
  const deadline = Date.now() + timeoutMs;
  while (!check()) {
    if (Date.now() > deadline) throw new Error(`timed out waiting for ${what}`);
    await act(async () => {
      await new Promise((resolve) => setTimeout(resolve, 0));
    });
  }
}

async function mount(node: React.ReactNode): Promise<void> {
  await act(async () => {
    root.render(node);
    await Promise.resolve();
    await Promise.resolve();
  });
}

function submit(form: HTMLFormElement | null): Promise<void> {
  return act(async () => {
    form?.dispatchEvent(new Event('submit', { bubbles: true, cancelable: true }));
  });
}

/** A `fetch` that records what it was asked and answers JSON. */
function recordFetch(status = 200, body: unknown = roll) {
  const calls: { url: string; init: RequestInit }[] = [];
  const fetchMock = vi.fn((url: string, init: RequestInit = {}) => {
    calls.push({ url, init });
    return Promise.resolve(
      new Response(status === 204 ? null : JSON.stringify(body), {
        status,
        headers: { 'content-type': 'application/json' },
      }),
    );
  });
  vi.stubGlobal('fetch', fetchMock);
  const header = (index: number, name: string): string | undefined =>
    (calls[index]?.init.headers as Record<string, string> | undefined)?.[name];
  return { calls, header };
}

describe('the host token never stays in the browser', () => {
  const store = (initial: Record<string, string> = {}) => {
    const map = new Map(Object.entries(initial));
    return {
      map,
      getItem: (key: string) => map.get(key) ?? null,
      removeItem: (key: string) => void map.delete(key),
    };
  };

  it('takes the token out of the link, strips the address bar, and asks to stay signed in', () => {
    const history = { replaceState: vi.fn() };
    const session = store();
    const local = store();
    const taken = takeHostToken(
      { hash: '#token=hrt_secret-token', pathname: '/host', search: '?from=studio' },
      history,
      session,
      local,
    );
    expect(taken).toEqual({ token: 'hrt_secret-token', keepSignedIn: true });
    expect(history.replaceState).toHaveBeenCalledWith(null, '', '/host?from=studio');
    // Nothing is written anywhere script can read it back from.
    expect(session.map.size).toBe(0);
    expect(local.map.size).toBe(0);
  });

  it('moves a token an older version stored into the cookie session, once, and deletes it', () => {
    const history = { replaceState: vi.fn() };
    const plain = { hash: '', pathname: '/host', search: '' };

    // "Keep me signed in" under 0.6.0: localStorage. Stays kept.
    const local = store({ [LEGACY_HOST_TOKEN_KEY]: 'hrt_kept' });
    const session = store({ [LEGACY_HOST_TOKEN_KEY]: 'hrt_kept' });
    expect(takeHostToken(plain, history, session, local)).toEqual({ token: 'hrt_kept', keepSignedIn: true });
    expect(local.map.size).toBe(0);
    expect(session.map.size).toBe(0);
    // The second page load finds nothing: the cookie is the session now.
    expect(takeHostToken(plain, history, session, local)).toBeNull();

    // A tab-only sign-in stays tab-only.
    const tab = store({ [LEGACY_HOST_TOKEN_KEY]: 'hrt_tab' });
    expect(takeHostToken(plain, history, tab, store())).toEqual({ token: 'hrt_tab', keepSignedIn: false });
    expect(tab.map.size).toBe(0);
    expect(history.replaceState).not.toHaveBeenCalled();
  });

  it('ignores a fragment or a stored value that is not a host token', () => {
    const history = { replaceState: vi.fn() };
    const junk = store({ [LEGACY_HOST_TOKEN_KEY]: '<script>' });
    expect(takeHostToken({ hash: '#token=nope', pathname: '/host', search: '' }, history, junk, store())).toBeNull();
    expect(junk.map.size).toBe(0);
  });

  /** A host has the link they saved, not the token inside it. */
  it('reads the token out of a whole pasted host link', () => {
    expect(hostTokenFromInput('hrt_abc-123')).toBe('hrt_abc-123');
    expect(hostTokenFromInput('  https://kino.test/host#token=hrt_abc-123\n')).toBe('hrt_abc-123');
    expect(hostTokenFromInput('kino.test/host#token=hrt_abc-123')).toBe('hrt_abc-123');
    expect(hostTokenFromInput('https://kino.test/r/ABC234')).toBeNull();
    expect(hostTokenFromInput('https://kino.test/host#')).toBeNull();
    expect(hostTokenFromInput('https://kino.test/host#token=nope')).toBeNull();
  });

  it('sends the token once, as a bearer, on the sign-in request and on no other', async () => {
    const { calls, header } = recordFetch();
    await signInHost('hrt_once', false);
    expect(calls[0]?.url).toBe('/api/host/session');
    expect(calls[0]?.init.method).toBe('POST');
    expect(header(0, 'authorization')).toBe('Bearer hrt_once');
    expect(JSON.parse(String(calls[0]?.init.body))).toEqual({ keepSignedIn: false });

    const api = createHostApi();
    await api.resolveSession();
    await api.hide('cap_1');
    await api.setKeepSignedIn(true);
    await api.replaceHostLink('roll_1');
    await api.removeCamera('roll_1', 'dev_1');
    await api.allowCamera('roll_1', 'dev_1');
    await api.startExport('roll_1', true);
    await api.startExport('roll_1');
    await api.assetBlob('asset_1');
    for (let index = 1; index < calls.length; index += 1) {
      // The cookie carries the session; the header is what the API demands of
      // a cookie-authenticated write so another site cannot forge one.
      expect(header(index, 'authorization'), calls[index]?.url).toBeUndefined();
      expect(header(index, 'x-kino-host'), calls[index]?.url).toBe('1');
      expect(calls[index]?.init.credentials).toBe('same-origin');
    }
    expect(calls.map((call) => `${call.init.method ?? 'GET'} ${call.url}`).slice(1)).toEqual([
      'GET /api/host/session',
      'POST /api/host/captures/cap_1/hide',
      'POST /api/host/session',
      'POST /api/host/rolls/roll_1/host-link',
      'POST /api/host/rolls/roll_1/cameras/dev_1/remove',
      'POST /api/host/rolls/roll_1/cameras/dev_1/allow',
      'POST /api/host/rolls/roll_1/export',
      'POST /api/host/rolls/roll_1/export',
      'GET /api/assets/asset_1/content',
    ]);
    expect(JSON.parse(String(calls[7]?.init.body))).toEqual({ fresh: true });
    expect(calls[8]?.init.body).toBeUndefined();
  });

  it('reads "not signed in" as an answer, and a dead server as an error', async () => {
    recordFetch(401, { code: 'HOST_TOKEN_REQUIRED', message: 'no host token' });
    expect(await readHostSession()).toBeNull();
    recordFetch(502, { message: 'bad gateway' });
    await expect(readHostSession()).rejects.toBeInstanceOf(ApiError);
  });

  it('signs out with a DELETE, and starts a roll with no credential at all', async () => {
    const out = recordFetch(204);
    await signOutHost();
    expect(out.calls[0]?.init.method).toBe('DELETE');

    const made = recordFetch(201, { rollId: 'roll_1', slug: 'ABC234', hostToken: 'hrt_x', hostUrl: '', guestUrl: '' });
    await createHostRoll({ title: 'Party', pin: '4321' });
    expect(made.calls[0]?.url).toBe('/api/host/rolls');
    expect(made.header(0, 'authorization')).toBeUndefined();
    expect(JSON.parse(String(made.calls[0]?.init.body))).toEqual({ title: 'Party', pin: '4321' });
  });

  it('reopens a dropped event stream on its own and reports the link down, then up', async () => {
    vi.useFakeTimers();
    const encoder = new TextEncoder();
    let push: ((text: string) => void) | undefined;
    const fetchMock = vi
      .fn()
      // The server is restarting: the first open fails outright.
      .mockRejectedValueOnce(new TypeError('Failed to fetch'))
      // Then it answers and the stream stays open.
      .mockImplementationOnce(() =>
        Promise.resolve(
          new Response(
            new ReadableStream<Uint8Array>({
              start(controller) {
                push = (text) => controller.enqueue(encoder.encode(text));
              },
            }),
            { status: 200 },
          ),
        ),
      );
    vi.stubGlobal('fetch', fetchMock);
    const links: boolean[] = [];
    const events: HostRollEvent[] = [];
    try {
      const stop = createHostApi().events('roll_1', (event) => events.push(event), (up) => links.push(up));
      await vi.advanceTimersByTimeAsync(0);
      expect(links).toEqual([false]);
      expect(fetchMock).toHaveBeenCalledTimes(1);

      // Backoff after one failure is 1 to 2 s: nothing before 1 s, the retry by 2 s.
      await vi.advanceTimersByTimeAsync(999);
      expect(fetchMock).toHaveBeenCalledTimes(1);
      await vi.advanceTimersByTimeAsync(1_001);
      expect(fetchMock).toHaveBeenCalledTimes(2);
      expect(links).toEqual([false, true]);

      push?.('id: 7\ndata: {"type":"capture.created","captureId":"cap_9"}\n\n');
      await vi.advanceTimersByTimeAsync(0);
      expect(events).toEqual([{ type: 'capture.created', captureId: 'cap_9' }]);
      stop();
    } finally {
      vi.unstubAllGlobals();
      vi.useRealTimers();
    }
  });

  it('answers null for a roll that never had an export', async () => {
    recordFetch(404, { code: 'EXPORT_JOB_NOT_FOUND', message: 'none' });
    expect(await createHostApi().latestExport('roll_1')).toBeNull();
  });
});

describe('/host sign-in', () => {
  it('signs in from the link it was opened with, and offers that link for saving', async () => {
    const gate = fakeGate({ take: vi.fn(() => ({ token: 'hrt_link', keepSignedIn: true })) });
    await mount(<HostDashboardPage gate={gate} api={fakeApi()} />);
    await waitFor(() => container.querySelector('h1')?.textContent === 'Launch party', 'the dashboard');

    expect(gate.signIn).toHaveBeenCalledWith('hrt_link', true);
    expect(gate.read).not.toHaveBeenCalled();
    expect(within(container, 'Copy host link')).toBeDefined();
  });

  it('opens the dashboard on the cookie alone, with no link to show', async () => {
    const gate = fakeGate({
      read: vi.fn().mockResolvedValue({ ...roll, session: { cookie: true, keepSignedIn: true } }),
    });
    await mount(<HostDashboardPage gate={gate} api={fakeApi()} />);
    await waitFor(() => container.querySelector('h1')?.textContent === 'Launch party', 'the dashboard');

    expect(gate.signIn).not.toHaveBeenCalled();
    // The browser does not hold the token, so it cannot rebuild the link.
    expect(within(container, 'Copy host link')).toBeUndefined();
    expect(container.textContent).toContain('The host link itself is not kept here');
  });

  it('shows the paste form when nobody is signed in, with "keep me signed in" on', async () => {
    await mount(<HostDashboardPage gate={fakeGate()} api={fakeApi()} />);
    await waitFor(() => container.querySelector('#host-token') !== null, 'the paste form');

    expect(container.querySelector<HTMLInputElement>('#host-remember')?.checked).toBe(true);
    expect(container.querySelector('a[href="/host/new"]')?.textContent).toBe('Start a roll');
    expect(container.textContent).not.toContain('Nobody can issue a new one');
  });

  it('says why a pasted value was rejected instead of doing nothing', async () => {
    const gate = fakeGate();
    await mount(<HostDashboardPage gate={gate} api={fakeApi()} />);
    await waitFor(() => container.querySelector('#host-token') !== null, 'the paste form');
    container.querySelector<HTMLInputElement>('#host-token')!.value = '   ';
    await submit(container.querySelector('form'));

    expect(container.querySelector('[role="alert"]')?.textContent).toContain('not a host link');
    expect(gate.signIn).not.toHaveBeenCalled();
  });

  it('signs in from a whole pasted host link, session-only when the box is unticked', async () => {
    const gate = fakeGate({
      signIn: vi.fn().mockResolvedValue({ ...roll, session: { cookie: true, keepSignedIn: false } }),
    });
    await mount(<HostDashboardPage gate={gate} api={fakeApi()} />);
    await waitFor(() => container.querySelector('#host-token') !== null, 'the paste form');
    container.querySelector<HTMLInputElement>('#host-token')!.value = 'https://kino.test/host#token=hrt_pasted';
    container.querySelector<HTMLInputElement>('#host-remember')!.checked = false;
    await submit(container.querySelector('form'));
    await waitFor(() => container.querySelector('h1')?.textContent === 'Launch party', 'the dashboard');

    expect(gate.signIn).toHaveBeenCalledWith('hrt_pasted', false);
    // Nothing was put in either store.
    expect(window.sessionStorage.length).toBe(0);
    expect(window.localStorage.getItem(LEGACY_HOST_TOKEN_KEY)).toBeNull();
  });

  it('says a replaced link was refused, and a dead server is a dead server', async () => {
    const refused = fakeGate({
      take: vi.fn(() => ({ token: 'hrt_old', keepSignedIn: true })),
      signIn: vi.fn().mockRejectedValue(new ApiError(401, 'INVALID_HOST_TOKEN', 'unknown host token')),
    });
    await mount(<HostDashboardPage gate={refused} api={fakeApi()} />);
    await waitFor(() => container.querySelector('[role="alert"]') !== null, 'the refusal');
    expect(container.querySelector('[role="alert"]')?.textContent).toContain('It may have been replaced');
    expect(container.querySelector('#host-token')).not.toBeNull();
    await act(async () => root.unmount());

    root = createRoot(container);
    const read = vi.fn().mockRejectedValueOnce(new Error('network')).mockResolvedValue(null);
    await mount(<HostDashboardPage gate={fakeGate({ read })} api={fakeApi()} />);
    await waitFor(() => within(container, 'Try again') !== undefined, 'the retry');
    expect(container.querySelector('[role="alert"]')?.textContent).toContain('The server did not answer');
    await act(async () => within(container, 'Try again')?.click());
    await waitFor(() => read.mock.calls.length === 2, 'the second read');
  });

  it('signs out on the server and goes back to the paste form', async () => {
    const gate = fakeGate({ read: vi.fn().mockResolvedValue({ ...roll, session: { cookie: true, keepSignedIn: true } }) });
    await mount(<HostDashboardPage gate={gate} api={fakeApi()} />);
    await waitFor(() => within(container, 'Sign out') !== undefined, 'the dashboard');
    await act(async () => within(container, 'Sign out')?.click());

    expect(gate.signOut).toHaveBeenCalledTimes(1);
    expect(container.querySelector('#host-token')).not.toBeNull();
  });

  it('turns "keep me signed in" off on the server, and puts the tick back if that fails', async () => {
    const setKeepSignedIn = vi.fn().mockResolvedValueOnce(roll).mockRejectedValue(new Error('offline'));
    const gate = fakeGate({ read: vi.fn().mockResolvedValue({ ...roll, session: { cookie: true, keepSignedIn: true } }) });
    await mount(<HostDashboardPage gate={gate} api={fakeApi({ setKeepSignedIn })} />);
    await waitFor(() => within(container, 'Sign out') !== undefined, 'the dashboard');
    const box = (): HTMLInputElement =>
      [...container.querySelectorAll<HTMLInputElement>('input[type="checkbox"]')].find((item) =>
        item.parentElement?.textContent?.includes('Keep me signed in'),
      ) as HTMLInputElement;
    expect(box().checked).toBe(true);

    await act(async () => box().click());
    expect(setKeepSignedIn).toHaveBeenLastCalledWith(false);
    expect(box().checked).toBe(false);

    await act(async () => box().click());
    await waitFor(() => !box().checked, 'the tick to come back off');
    expect(setKeepSignedIn).toHaveBeenLastCalledWith(true);
  });
});

describe('/host/new: start a roll', () => {
  const fill = (id: string, value: string): void => {
    container.querySelector<HTMLInputElement>(id)!.value = value;
  };

  it('is a route of its own', () => {
    expect(matchRoute('/host/new')).toEqual({ name: 'host-new' });
  });

  it('starts the roll, signs in, and shows the host link once with Send to myself', async () => {
    const gate = fakeGate();
    await mount(<NewRollPage gate={gate} />);
    fill('#new-roll-title', '  Anna and Tom  ');
    await submit(container.querySelector('form'));
    await waitFor(() => container.querySelector('.host-code') !== null, 'the started roll');

    expect(gate.createRoll).toHaveBeenCalledWith({ title: 'Anna and Tom' });
    expect(gate.signIn).toHaveBeenCalledWith('hrt_fresh', true);
    expect(container.querySelector<HTMLInputElement>('input[aria-label="Host link"]')?.value).toBe(
      `${window.location.origin}/host#token=hrt_fresh`,
    );
    expect(within(container, 'Send to myself')).toBeDefined();
    expect(within(container, 'Copy host link')).toBeDefined();
    expect(container.textContent).toContain('It is shown here once');
    // The camera step, with the code to type, and the way on.
    expect(container.querySelector('.host-steps')?.textContent).toContain('ABC234');
    expect(container.querySelector('a.host-go')?.getAttribute('href')).toBe('/host');
    // Nothing kept where a later page load could read it.
    expect(window.localStorage.getItem(LEGACY_HOST_TOKEN_KEY)).toBeNull();
    expect(window.sessionStorage.length).toBe(0);
  });

  it('sends the PIN when one is typed, and refuses a short one before asking the server', async () => {
    const gate = fakeGate();
    await mount(<NewRollPage gate={gate} />);
    fill('#new-roll-title', 'Party');
    fill('#new-roll-pin', '12');
    await submit(container.querySelector('form'));
    expect(container.querySelector('[role="alert"]')?.textContent).toBe(
      'The PIN is 4 digits or more. Add digits, or leave it empty for no PIN.',
    );
    expect(gate.createRoll).not.toHaveBeenCalled();

    fill('#new-roll-pin', '4321');
    container.querySelector<HTMLInputElement>('#new-roll-remember')!.checked = false;
    await submit(container.querySelector('form'));
    await waitFor(() => container.querySelector('.host-code') !== null, 'the started roll');
    expect(gate.createRoll).toHaveBeenCalledWith({ title: 'Party', pin: '4321' });
    expect(gate.signIn).toHaveBeenCalledWith('hrt_fresh', false);
  });

  it('takes digits only for the PIN, the same number pad the guest gets', async () => {
    const gate = fakeGate();
    await mount(<NewRollPage gate={gate} />);
    const pin = container.querySelector<HTMLInputElement>('#new-roll-pin')!;
    // The host's phone opens a number pad, as PinGate does for the guest.
    expect(pin.getAttribute('inputmode')).toBe('numeric');

    // A letter typed or pasted is dropped on the spot, and the line says why.
    await act(async () => {
      pin.value = '12a34';
      pin.dispatchEvent(new Event('input', { bubbles: true }));
    });
    expect(pin.value).toBe('1234');
    expect(container.querySelector('[role="alert"]')?.textContent).toBe(
      'The PIN is digits only. Guests type it on a number pad.',
    );

    // A value that got past the field is refused at Start roll, before the server.
    fill('#new-roll-title', 'Party');
    fill('#new-roll-pin', 'abcd');
    await submit(container.querySelector('form'));
    expect(container.querySelector('[role="alert"]')?.textContent).toBe(
      'The PIN is digits only. Guests type it on a number pad.',
    );
    expect(gate.createRoll).not.toHaveBeenCalled();

    fill('#new-roll-pin', '20261210');
    await submit(container.querySelector('form'));
    await waitFor(() => container.querySelector('.host-code') !== null, 'the started roll');
    expect(gate.createRoll).toHaveBeenCalledWith({ title: 'Party', pin: '20261210' });
  });

  it('refuses an empty name, and says what to do when the server is busy', async () => {
    const gate = fakeGate({ createRoll: vi.fn().mockRejectedValue(new ApiError(429, 'RATE_LIMITED', 'slow down')) });
    await mount(<NewRollPage gate={gate} />);
    fill('#new-roll-title', '   ');
    await submit(container.querySelector('form'));
    expect(container.querySelector('[role="alert"]')?.textContent).toContain('Give the roll a name');
    expect(gate.createRoll).not.toHaveBeenCalled();

    fill('#new-roll-title', 'Party');
    await submit(container.querySelector('form'));
    await waitFor(
      () => container.querySelector('[role="alert"]')?.textContent?.includes('Wait a minute') === true,
      'the rate-limit line',
    );
    expect(container.querySelector('.host-code')).toBeNull();
  });

  it('still hands over the link when the roll was made and the sign-in after it failed', async () => {
    const gate = fakeGate({ signIn: vi.fn().mockRejectedValue(new Error('offline')) });
    await mount(<NewRollPage gate={gate} />);
    fill('#new-roll-title', 'Party');
    await submit(container.querySelector('form'));
    await waitFor(() => container.querySelector('.host-code') !== null, 'the started roll');

    // The roll exists and this is the only copy of its key: it must be shown.
    expect(container.querySelector<HTMLInputElement>('input[aria-label="Host link"]')?.value).toContain('hrt_fresh');
    expect(container.querySelector('[role="alert"]')?.textContent).toContain('was not signed in');
  });
});

describe('host dashboard: link, cameras, large view, age', () => {
  const dashboard = (api: HostApi, props: Partial<Parameters<typeof HostDashboard>[0]> = {}): Promise<void> =>
    mount(<HostDashboard api={api} pollMs={0} {...props} />);

  it('replaces the host link after a confirm and shows the new one once', async () => {
    const replaceHostLink = vi.fn().mockResolvedValue({ hostToken: 'hrt_new', hostUrl: 'x' });
    await dashboard(fakeApi({ replaceHostLink }));
    await waitFor(() => button('Lost or shared it? Replace host link…') !== undefined, 'the panel');

    await act(async () => button('Lost or shared it? Replace host link…')?.click());
    // Asking is not doing.
    expect(replaceHostLink).not.toHaveBeenCalled();
    expect(container.textContent).toContain('The old link stops working at once');

    await act(async () => button('Replace the link')?.click());
    await waitFor(() => container.querySelector('input[aria-label="Host link"]') !== null, 'the new link');
    expect(replaceHostLink).toHaveBeenCalledWith('roll_1');
    expect(container.querySelector<HTMLInputElement>('input[aria-label="Host link"]')?.value).toBe(
      `${window.location.origin}/host#token=hrt_new`,
    );
    expect(container.textContent).toContain('The old one no longer works');
    // The header control now copies the NEW link.
    const writeText = vi.fn().mockResolvedValue(undefined);
    Object.defineProperty(navigator, 'clipboard', { value: { writeText }, configurable: true });
    await act(async () => container.querySelector<HTMLButtonElement>('.roll-head-controls .host-copy button')?.click());
    expect(writeText).toHaveBeenCalledWith(`${window.location.origin}/host#token=hrt_new`);
  });

  it('says the old link still works when replacing it failed', async () => {
    await dashboard(fakeApi({ replaceHostLink: vi.fn().mockRejectedValue(new Error('offline')) }), { token: 'hrt_abc' });
    await waitFor(() => button('Lost or shared it? Replace host link…') !== undefined, 'the panel');
    await act(async () => button('Lost or shared it? Replace host link…')?.click());
    await act(async () => button('Replace the link')?.click());
    await waitFor(() => container.textContent?.includes('The link was not replaced') === true, 'the failure');
    expect(container.textContent).toContain('The old one still works');
  });

  it('removes a camera from this roll, asks first, and allows it again', async () => {
    const withCamera = { ...roll, cameras: [camera] };
    const removed = { ...roll, cameras: [{ ...camera, removed: true }] };
    const removeCamera = vi.fn().mockResolvedValue(removed);
    const allowCamera = vi.fn().mockResolvedValue(withCamera);
    await dashboard(
      fakeApi({
        resolveSession: vi.fn().mockResolvedValue(withCamera),
        getRoll: vi.fn().mockResolvedValue(withCamera),
        removeCamera,
        allowCamera,
      }),
    );
    await waitFor(() => button('Remove camera…') !== undefined, 'the camera list');

    await act(async () => button('Remove camera…')?.click());
    expect(removeCamera).not.toHaveBeenCalled();
    const confirm = container.querySelector('.host-confirm')?.textContent;
    expect(confirm).toContain('from this roll');
    expect(confirm).toContain('Other rolls it is on are not affected');

    await act(async () => button('Remove from this roll')?.click());
    await waitFor(() => container.querySelector('.host-camera[data-word="REMOVED"]') !== null, 'the removed row');
    expect(removeCamera).toHaveBeenCalledWith('roll_1', 'dev_1');
    expect(container.querySelector('.host-camera')?.textContent).toContain('Removed from this roll');
    // Removed already: the only thing to press is the way back.
    expect(button('Remove camera…')).toBeUndefined();

    await act(async () => button('Allow camera again')?.click());
    await waitFor(() => container.querySelector('.host-camera[data-word="REMOVED"]') === null, 'the allowed row');
    expect(allowCamera).toHaveBeenCalledWith('roll_1', 'dev_1');
    expect(button('Remove camera…')).toBeDefined();
  });

  it('calls a camera the operator stopped in Studio STOPPED, not REMOVED', () => {
    const stopped = { ...camera, tokenRevoked: true };
    expect(cameraReport(stopped).word).toBe('STOPPED');
    expect(cameraReport(stopped).note).toContain('KINO Studio');
  });

  it('never lets a removed camera speak for the roll', () => {
    const gone = { ...camera, deviceId: 'dev_gone', removed: true };
    const stopped = { ...camera, deviceId: 'dev_stopped', tokenRevoked: true };
    const working = { ...camera, deviceId: 'dev_live', lastSeenAt: new Date(Date.now() - 30_000).toISOString() };
    expect(cameraReport(gone).word).toBe('REMOVED');
    expect(cameraReport(gone).alarm).toBe(false);
    expect(worstCamera([gone, stopped, working])?.deviceId).toBe('dev_live');
  });

  it('opens a photo large, moderates it there, and steps to the next', async () => {
    const hide = vi.fn().mockResolvedValue({ captureId: 'cap_1', visible: false, deletedAt: null, purgeAfter: null });
    const assetBlob = vi.fn((_assetId: string) => Promise.resolve(new Blob(['jpeg'], { type: 'image/jpeg' })));
    await dashboard(fakeApi({ hide, assetBlob }));
    await waitFor(() => container.querySelector('.host-capture-open') !== null, 'the grid');

    await act(async () => container.querySelector<HTMLButtonElement>('.host-capture-open')?.click());
    const dialog = (): HTMLElement | null => document.body.querySelector('[role="dialog"]');
    expect(dialog()?.getAttribute('aria-label')).toContain('Visible');
    expect(dialog()?.textContent).toContain('1 of 2');
    // The large still, not the tile's thumbnail and not one camera's frame.
    await waitFor(() => assetBlob.mock.calls.some(([id]) => id === 'cap_1_still'), 'the large picture');
    expect(assetBlob.mock.calls.some(([id]) => id === 'cap_1_frame')).toBe(false);
    // The page behind is out of reach while it is open.
    expect(container.hasAttribute('inert')).toBe(true);
    expect(within(dialog()!, 'Previous')?.disabled).toBe(true);

    await act(async () => within(dialog()!, 'Hide from guests')?.click());
    await waitFor(() => within(dialog()!, 'Show to guests') !== undefined, 'the hidden state');
    expect(hide).toHaveBeenCalledWith('cap_1');
    expect(dialog()?.textContent).toContain('guests cannot see it');

    await act(async () => within(dialog()!, 'Next')?.click());
    expect(dialog()?.textContent).toContain('2 of 2');
    expect(within(dialog()!, 'Next')?.disabled).toBe(true);
    await act(async () => document.dispatchEvent(new KeyboardEvent('keydown', { key: 'ArrowLeft' })));
    expect(dialog()?.textContent).toContain('1 of 2');

    await act(async () => document.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape' })));
    expect(dialog()).toBeNull();
    expect(container.hasAttribute('inert')).toBe(false);
  });

  it('deletes and restores from the large view', async () => {
    const api = fakeApi();
    await dashboard(api);
    await waitFor(() => container.querySelector('.host-capture-open') !== null, 'the grid');
    await act(async () => container.querySelector<HTMLButtonElement>('.host-capture-open')?.click());
    const dialog = (): HTMLElement => document.body.querySelector('[role="dialog"]') as HTMLElement;

    await act(async () => within(dialog(), 'Delete')?.click());
    await waitFor(() => within(dialog(), 'Undo delete') !== undefined, 'the trashed state');
    expect(api.deleteCapture).toHaveBeenCalledWith('cap_1');
    await act(async () => within(dialog(), 'Undo delete')?.click());
    await waitFor(() => within(dialog(), 'Delete') !== undefined, 'the restored state');
    expect(api.restore).toHaveBeenCalledWith('cap_1');
    await act(async () => within(dialog(), 'Close')?.click());
  });

  it('picks the capture-level still for the large view, then falls back', () => {
    expect(largeOf(capture('cap_1'))).toBe('cap_1_still');
    const thumbOnly = capture('cap_2', {
      assets: [{ assetId: 't', role: 'thumb', frameIndex: null }] as HostCaptureView['assets'],
    });
    expect(largeOf(thumbOnly)).toBe('t');
    expect(largeOf(capture('cap_3', { assets: [] }))).toBeNull();
  });

  it('names the photo section by what is done there', async () => {
    await dashboard(fakeApi());
    await waitFor(() => container.querySelector('.host-capture-open') !== null, 'the grid');
    expect(container.textContent).toContain('Photos: hide or delete');
    expect(container.textContent).toContain('Tap a photo to see it large');
  });

  it('re-reads the roll on a timer and ends the session when the link was replaced elsewhere', async () => {
    vi.useFakeTimers();
    const getRoll = vi
      .fn()
      .mockResolvedValueOnce({ ...roll, guests: 9 })
      .mockRejectedValue(new ApiError(401, 'INVALID_HOST_TOKEN', 'unknown host token'));
    const onSignOut = vi.fn();
    await dashboard(fakeApi({ getRoll }), { refreshMs: 1_000, onSignOut });
    expect(container.textContent).toContain('3 guests');

    await act(async () => {
      await vi.advanceTimersByTimeAsync(1_000);
    });
    expect(getRoll).toHaveBeenCalledTimes(1);
    expect(container.textContent).toContain('9 guests');

    await act(async () => {
      await vi.advanceTimersByTimeAsync(1_000);
    });
    expect(container.querySelector('[role="alert"]')?.textContent).toContain('no longer signed in');
    // And the timer stops with it.
    await act(async () => {
      await vi.advanceTimersByTimeAsync(5_000);
    });
    expect(getRoll).toHaveBeenCalledTimes(2);
    await act(async () => button('Paste a host link')?.click());
    expect(onSignOut).toHaveBeenCalled();
  });

  it('says how old the numbers are, and raises it when the server stops answering', async () => {
    expect(agoWords(12_400)).toBe('12 s ago');
    expect(agoWords(185_000)).toBe('3 min ago');
    expect(agoWords(2 * 3_600_000 + 5)).toBe('2 h ago');

    const onRefresh = vi.fn();
    await mount(<UpdatedAgo at={1_000_000} now={1_012_000} onRefresh={onRefresh} />);
    const line = (): HTMLElement | null => container.querySelector('.host-updated');
    expect(line()?.textContent).toContain('Updated 12 s ago.');
    expect(line()?.getAttribute('role')).toBeNull();
    await act(async () => within(container, 'Refresh')?.click());
    expect(onRefresh).toHaveBeenCalledTimes(1);

    await mount(<UpdatedAgo at={1_000_000} now={1_120_000} onRefresh={onRefresh} />);
    expect(line()?.textContent).toContain('Updated 2 min ago. The server is not answering.');
    expect(line()?.getAttribute('role')).toBe('alert');

    // Nothing to say before the first read.
    await mount(<UpdatedAgo at={null} onRefresh={onRefresh} />);
    expect(line()).toBeNull();
  });

  it('shows the age on the dashboard itself', async () => {
    await dashboard(fakeApi());
    await waitFor(() => container.querySelector('.host-updated') !== null, 'the age line');
    expect(container.querySelector('.host-updated')?.textContent).toContain('Updated 0 s ago.');
  });
});
