import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { ApiError, createRollApi, MalformedPayloadError, PinRequiredError } from '../src/api/client';

/** A minimal `Response`-shaped stub, built only from what the client reads. */
function jsonResponse(status: number, body: unknown): Response {
  const text = JSON.stringify(body);
  return {
    ok: status >= 200 && status < 300,
    status,
    statusText: 'stub',
    json: () => Promise.resolve(body),
    text: () => Promise.resolve(text),
  } as unknown as Response;
}

/** A 2xx with no body at all — `res.text()` resolves to `''`. */
function emptyResponse(status: number): Response {
  return {
    ok: status >= 200 && status < 300,
    status,
    statusText: 'stub',
    json: () => Promise.reject(new Error('no body to parse')),
    text: () => Promise.resolve(''),
  } as unknown as Response;
}

/**
 * A fake `EventSource` that records every `addEventListener` call instead of
 * opening a connection, so the named-event wiring can be asserted directly
 * and `onmessage` usage can be proven absent without a real network.
 */
class FakeEventSource {
  static readonly CONNECTING = 0;
  static readonly OPEN = 1;
  static readonly CLOSED = 2;

  readonly url: string;
  readonly withCredentials: boolean;
  readyState = FakeEventSource.CONNECTING;
  onmessage: ((event: MessageEvent) => void) | null = null;

  readonly listeners = new Map<string, Array<(event: Event) => void>>();

  constructor(url: string | URL, init?: EventSourceInit) {
    this.url = url.toString();
    this.withCredentials = init?.withCredentials ?? false;
  }

  addEventListener(type: string, listener: (event: Event) => void): void {
    const existing = this.listeners.get(type) ?? [];
    existing.push(listener);
    this.listeners.set(type, existing);
  }

  removeEventListener(): void {
    // Unused by the client; present only to satisfy the EventSource shape.
  }

  dispatch(type: string, event: Event): void {
    for (const listener of this.listeners.get(type) ?? []) listener(event);
  }

  close(): void {
    this.readyState = FakeEventSource.CLOSED;
  }
}

describe('createRollApi', () => {
  let fetchMock: ReturnType<typeof vi.fn>;

  beforeEach(() => {
    fetchMock = vi.fn();
    vi.stubGlobal('fetch', fetchMock);
  });

  afterEach(() => {
    vi.unstubAllGlobals();
  });

  describe('PIN flow', () => {
    it('getRoll throws PinRequiredError on a 401 PIN_REQUIRED, and a retry after submitPin succeeds', async () => {
      const api = createRollApi();

      fetchMock.mockResolvedValueOnce(
        jsonResponse(401, { code: 'PIN_REQUIRED', message: 'this roll is PIN protected' }),
      );

      await expect(api.getRoll('abc123')).rejects.toBeInstanceOf(PinRequiredError);

      fetchMock.mockResolvedValueOnce(jsonResponse(200, { ok: true }));
      await api.submitPin('abc123', '4242');

      const [pinUrl, pinInit] = fetchMock.mock.calls[1] as [string, RequestInit];
      expect(pinUrl).toBe('/api/rolls/abc123/pin');
      expect(pinInit.method).toBe('POST');
      expect(pinInit.credentials).toBe('include');
      expect(JSON.parse(pinInit.body as string)).toEqual({ pin: '4242' });

      fetchMock.mockResolvedValueOnce(
        jsonResponse(200, {
          title: 'Friday party',
          status: 'live',
          photoCount: 3,
          downloadsEnabled: true,
          createdAt: '2026-08-14T20:00:00.000Z',
        }),
      );
      const roll = await api.getRoll('abc123');
      expect(roll.title).toBe('Friday party');
      expect(roll.photoCount).toBe(3);
    });

    it('submitPin rejects with the API error on a wrong PIN', async () => {
      const api = createRollApi();
      fetchMock.mockResolvedValueOnce(
        jsonResponse(401, { code: 'INVALID_PIN', message: 'that PIN does not open this roll' }),
      );

      const failure = api.submitPin('abc123', '0000');
      await expect(failure).rejects.toBeInstanceOf(ApiError);
      await expect(failure).rejects.toMatchObject({ code: 'INVALID_PIN', status: 401 });
    });

    it('getRoll surfaces a non-PIN 401 as a plain ApiError, not PinRequiredError', async () => {
      const api = createRollApi();
      fetchMock.mockResolvedValueOnce(
        jsonResponse(401, { code: 'SOMETHING_ELSE', message: 'nope' }),
      );

      const failure = api.getRoll('abc123');
      await expect(failure).rejects.toBeInstanceOf(ApiError);
      await expect(failure).rejects.not.toBeInstanceOf(PinRequiredError);
    });

    // `guestRollAccess` gates every guest read, not just `GET /api/rolls/:slug`
    // — a PIN rotated mid-visit has to surface the same way everywhere, or
    // Task 30's `instanceof PinRequiredError` routing only catches it on the
    // very first load.
    it('listCaptures throws PinRequiredError on a 401 PIN_REQUIRED', async () => {
      const api = createRollApi();
      fetchMock.mockResolvedValueOnce(
        jsonResponse(401, { code: 'PIN_REQUIRED', message: 'this roll is PIN protected' }),
      );

      await expect(api.listCaptures('abc123')).rejects.toBeInstanceOf(PinRequiredError);
    });

    it('getCapture throws PinRequiredError on a 401 PIN_REQUIRED', async () => {
      const api = createRollApi();
      fetchMock.mockResolvedValueOnce(
        jsonResponse(401, { code: 'PIN_REQUIRED', message: 'this roll is PIN protected' }),
      );

      await expect(api.getCapture('abc123', 'cap_01')).rejects.toBeInstanceOf(PinRequiredError);
    });
  });

  describe('render requests', () => {
    it('reads 200 as a file that already exists and 202 as queued', async () => {
      const api = createRollApi();
      fetchMock.mockResolvedValueOnce(jsonResponse(200, { role: 'wiggle-mp4', job: 'render-wiggle-mp4' }));
      await expect(api.requestRender('abc123', 'cap_1', 'wiggle-mp4')).resolves.toBe('ready');
      fetchMock.mockResolvedValueOnce(jsonResponse(202, { role: 'wiggle-mp4', job: 'render-wiggle-mp4' }));
      await expect(api.requestRender('abc123', 'cap_1', 'wiggle-mp4')).resolves.toBe('queued');
    });
  });

  describe('requestJson body handling', () => {
    it('treats a 2xx with an empty body as success rather than a JSON parse failure', async () => {
      const api = createRollApi();
      fetchMock.mockResolvedValueOnce(emptyResponse(204));
      await expect(api.submitPin('abc123', '4242')).resolves.toBeUndefined();
    });
  });

  describe('payload validation', () => {
    const good = (captureId: string) => ({
      captureId,
      mode: 'wiggle',
      look: null,
      capturedAt: '2026-08-14T20:00:00.000Z',
      createdAt: '2026-08-14T20:00:01.000Z',
      frameCount: 4,
      resolution: '1600x1200',
      status: 'ready',
      playback: { fps: 10, loop: 'bounce', direction: 'ltr' },
      assets: [
        { role: 'thumb', assetId: 'ast_t', frameIndex: null, width: 480, height: 360 },
        { role: 'original-frame', assetId: 'ast_1', frameIndex: 1, width: 1600, height: 1200 },
      ],
    });

    it('drops a malformed capture from a feed page, keeps the rest, and warns once', async () => {
      const warn = vi.spyOn(console, 'warn').mockImplementation(() => undefined);
      fetchMock.mockResolvedValueOnce(
        jsonResponse(200, {
          items: [
            good('cap_1'),
            // No captureId at all and `assets` is not an array: unrenderable.
            { mode: 'wiggle', capturedAt: 'x', status: 'ready', frameCount: 4, assets: 'nope' },
            good('cap_3'),
          ],
          nextCursor: null,
          hasMore: false,
        }),
      );

      const page = await createRollApi().listCaptures('abc123');
      expect(page.items.map((item) => item.captureId)).toEqual(['cap_1', 'cap_3']);
      expect(page.hasMore).toBe(false);
      expect(warn).toHaveBeenCalledTimes(1);
      expect(warn.mock.calls[0]?.[0]).toContain('dropped 1 malformed capture');
    });

    it('keeps a capture but drops an asset whose role this app does not know', async () => {
      const item = good('cap_1');
      item.assets.push({ role: 'hologram', assetId: 'ast_h', frameIndex: null, width: null, height: null } as never);
      fetchMock.mockResolvedValueOnce(jsonResponse(200, { items: [item], nextCursor: null, hasMore: false }));

      const page = await createRollApi().listCaptures('abc123');
      expect(page.items[0]?.assets.map((asset) => asset.role)).toEqual(['thumb', 'original-frame']);
    });

    it('rejects a feed page that is not a page at all', async () => {
      fetchMock.mockResolvedValueOnce(jsonResponse(200, { captures: [] }));
      await expect(createRollApi().listCaptures('abc123')).rejects.toBeInstanceOf(MalformedPayloadError);
    });

    it('getCapture rejects a malformed detail instead of handing the page a shape it cannot render', async () => {
      fetchMock.mockResolvedValueOnce(jsonResponse(200, { captureId: 'cap_1' }));
      await expect(createRollApi().getCapture('abc123', 'cap_1')).rejects.toBeInstanceOf(MalformedPayloadError);
    });

    it('getCapture accepts a well-formed detail and carries mime and bytes', async () => {
      const detail = {
        ...good('cap_1'),
        reactionCount: 2,
        reacted: true,
        assets: [{ role: 'original-frame', assetId: 'ast_1', frameIndex: 1, width: 1600, height: 1200, mime: 'image/jpeg', bytes: 100 }],
      };
      fetchMock.mockResolvedValueOnce(jsonResponse(200, detail));
      const capture = await createRollApi().getCapture('abc123', 'cap_1');
      expect(capture.assets[0]).toMatchObject({ mime: 'image/jpeg', bytes: 100, frameIndex: 1 });
      expect(capture.reacted).toBe(true);
    });
  });

  describe('cursor passthrough', () => {
    it('sends no cursor on the first page and passes the returned cursor back verbatim', async () => {
      const opaqueCursor = 'MjAyNi0wOC0xNCAyMDowMDowMC4xMjM0NTYrMDB8Y2FwXzAx';

      fetchMock.mockResolvedValueOnce(
        jsonResponse(200, { items: [], nextCursor: opaqueCursor, hasMore: true }),
      );
      const api = createRollApi();
      const first = await api.listCaptures('abc123');

      const [firstUrl] = fetchMock.mock.calls[0] as [string];
      expect(firstUrl).toBe('/api/rolls/abc123/captures');
      expect(first.nextCursor).toBe(opaqueCursor);

      fetchMock.mockResolvedValueOnce(
        jsonResponse(200, { items: [], nextCursor: null, hasMore: false }),
      );
      const second = await api.listCaptures('abc123', first.nextCursor);

      const [secondUrl] = fetchMock.mock.calls[1] as [string];
      // The cursor travels exactly as received — never re-encoded, never
      // parsed. A `?` join and one `cursor=<value>` is the whole contract.
      expect(secondUrl).toBe(`/api/rolls/abc123/captures?cursor=${opaqueCursor}`);
      // `null` travels as `null`. The API always sends the key and sends it
      // null on the last page, so the client type is `string | null` rather
      // than an optional that never arrives absent — the shape a caller has
      // to handle is the one the wire actually has.
      expect(second.nextCursor).toBeNull();
      expect(second.hasMore).toBe(false);
    });
  });

  describe('assetUrl', () => {
    it('returns the API content path, not a presigned URL', () => {
      const api = createRollApi();
      expect(api.assetUrl('ast_01HXYZ')).toBe('/api/assets/ast_01HXYZ/content');
    });

    it('appends ?download=1 when asked for an attachment', () => {
      const api = createRollApi();
      expect(api.assetUrl('ast_01HXYZ', { download: true })).toBe(
        '/api/assets/ast_01HXYZ/content?download=1',
      );
    });

    it('omits the query string when download is explicitly false', () => {
      const api = createRollApi();
      expect(api.assetUrl('ast_01HXYZ', { download: false })).toBe(
        '/api/assets/ast_01HXYZ/content',
      );
    });

    it('never calls fetch — the browser follows the redirect itself', () => {
      const api = createRollApi();
      api.assetUrl('ast_01HXYZ');
      expect(fetchMock).not.toHaveBeenCalled();
    });
  });

  describe('react', () => {
    it('posts the anonymous reaction toggle with cookies included', async () => {
      const api = createRollApi();
      fetchMock.mockResolvedValueOnce(jsonResponse(200, { reactionCount: 1, reacted: true }));

      await api.react('abc123', 'cap_01');

      const [url, init] = fetchMock.mock.calls[0] as [string, RequestInit];
      expect(url).toBe('/api/rolls/abc123/captures/cap_01/react');
      expect(init.method).toBe('POST');
      expect(init.credentials).toBe('include');
    });
  });

  describe('events', () => {
    let originalEventSource: typeof EventSource | undefined;

    beforeEach(() => {
      originalEventSource = globalThis.EventSource;
      vi.stubGlobal('EventSource', FakeEventSource);
    });

    afterEach(() => {
      vi.stubGlobal('EventSource', originalEventSource);
    });

    it('opens with credentials and wires a listener per named event type, never onmessage', () => {
      const api = createRollApi();
      const source = api.events('abc123') as unknown as FakeEventSource;

      expect(source.withCredentials).toBe(true);
      expect(source.url).toContain('/api/rolls/abc123/events');

      const namedTypes = [
        'roll.opened',
        'roll.closed',
        'capture.created',
        'capture.updated',
        'capture.hidden',
        'capture.deleted',
        'processing.completed',
      ];
      for (const type of namedTypes) {
        expect(source.listeners.get(type)?.length).toBeGreaterThan(0);
      }

      // `onmessage` never fires for a named SSE event, so the client must not
      // depend on it — proven here by never assigning it at all.
      expect(source.onmessage).toBeNull();
    });

    it('resumes from a stored lastEventId via the query string, not a header', () => {
      const api = createRollApi();
      const first = api.events('abc123') as unknown as FakeEventSource;
      first.dispatch(
        'capture.created',
        Object.assign(new Event('capture.created'), { lastEventId: '17-0' }),
      );

      const second = api.events('abc123') as unknown as FakeEventSource;
      expect(second.url).toContain('lastEventId=17-0');
    });

    it('clears the stored lastEventId when the resumed connection hard-closes (400)', () => {
      const api = createRollApi();
      const first = api.events('abc123') as unknown as FakeEventSource;
      first.dispatch(
        'capture.created',
        Object.assign(new Event('capture.created'), { lastEventId: 'not-a-real-id' }),
      );

      const second = api.events('abc123') as unknown as FakeEventSource;
      expect(second.url).toContain('lastEventId=not-a-real-id');

      // The API answers a malformed Last-Event-ID with 400 and never
      // schedules a browser retry for it, so from here the only observable
      // signal is a hard close right after a resume attempt.
      second.readyState = FakeEventSource.CLOSED;
      second.dispatch('error', new Event('error'));

      const third = api.events('abc123') as unknown as FakeEventSource;
      expect(third.url).not.toContain('lastEventId=');
    });

    it('does NOT clear a stored id on a hard close that happened after the connection opened', () => {
      const api = createRollApi();
      const first = api.events('abc123') as unknown as FakeEventSource;
      first.dispatch(
        'capture.created',
        Object.assign(new Event('capture.created'), { lastEventId: 'still-good-42' }),
      );

      const second = api.events('abc123') as unknown as FakeEventSource;
      expect(second.url).toContain('lastEventId=still-good-42');

      // Unlike a rejected `INVALID_LAST_EVENT_ID`, this connection reaches
      // OPEN first — an hour of live traffic, say — and only THEN hard-closes
      // (the host rotated the PIN, the roll got deleted, a 502 mid-deploy).
      // That says nothing about whether `still-good-42` was ever bad, and
      // must not be treated as if it did.
      second.readyState = FakeEventSource.OPEN;
      second.dispatch('open', new Event('open'));
      second.readyState = FakeEventSource.CLOSED;
      second.dispatch('error', new Event('error'));

      const third = api.events('abc123') as unknown as FakeEventSource;
      expect(third.url).toContain('lastEventId=still-good-42');
    });

    it('does not clear the stored id when the close was not tied to a resume attempt', () => {
      const api = createRollApi();
      // No prior events, so this call carries no stored id to resume from —
      // it is a live start, and a later hard close here says nothing about
      // whether a stored id is stale.
      const source = api.events('xyz789') as unknown as FakeEventSource;
      source.readyState = FakeEventSource.CLOSED;
      source.dispatch('error', new Event('error'));

      const again = api.events('xyz789') as unknown as FakeEventSource;
      expect(again.url).not.toContain('lastEventId=');
    });
  });
});
