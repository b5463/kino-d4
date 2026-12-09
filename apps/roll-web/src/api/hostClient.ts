import { ApiError, type CaptureAssetSummary } from './client';

export const HOST_TOKEN_STORAGE_KEY = 'kino.hostToken';

/**
 * One camera's own account of itself, from its heartbeat on the roll.
 *
 * Every COUNTER is nullable and stays null for a camera that joined and never
 * sent a heartbeat — firmware older than the heartbeat does not send one at
 * all. "Never heard from" is not "0 pending at the epoch", and the dashboard
 * has to be able to say which of the two it is looking at.
 *
 * `serial` and `uploadPaused` are not counters and were typed as if they were.
 * `devices.serial` is a non-null column and `readRollCameras` selects it
 * straight (`apps/api/src/rolls/rolls.ts`), so the `?? camera.deviceId`
 * fallbacks around this app were guarding against a value the API cannot send.
 * `uploadPaused` is always present and `boolean | null`, where the null means
 * "this camera has not said" — a real third state the panel renders, and not
 * the same thing as an absent key.
 */
export interface HostCameraView {
  deviceId: string;
  serial: string;
  lastSeenAt: string | null;
  pending: number | null;
  uploading: number | null;
  failed: number | null;
  /** What the camera thinks of this server: unknown | reachable | unreachable. */
  serverState: string | null;
  /** Null for a camera that has not reported one. */
  firmware: string | null;
  /** True halted, false running, null the camera has not said. */
  uploadPaused: boolean | null;
}

/** What a full-roll ZIP would cost, before the host asks for one. */
export interface HostExportEstimate {
  files: number;
  bytes: number;
}

export interface HostRollView {
  rollId: string;
  slug: string;
  title: string;
  status: string;
  privacy: string;
  hasPin: boolean;
  downloadsEnabled: boolean;
  reactionsEnabled: boolean;
  deviceSerial: string | null;
  guestUrl: string;
  createdAt: string;
  closedAt: string | null;
  counts: { captures: number; pending: number; hidden: number };
  guests: number;
  /** Absent on an API that predates the camera panel; never invented here. */
  cameras?: HostCameraView[];
}

export interface HostCaptureView {
  captureId: string;
  mode: string;
  look: string | null;
  capturedAt: string;
  createdAt: string;
  frameCount: number;
  resolution: string;
  status: string;
  assets: CaptureAssetSummary[];
  visible: boolean;
  deletedAt: string | null;
  purgeAfter: string | null;
}

export interface HostCapturePage {
  items: HostCaptureView[];
  nextCursor?: string;
  hasMore: boolean;
}

export interface ModerationView {
  captureId: string;
  visible: boolean;
  deletedAt: string | null;
  purgeAfter: string | null;
}

export type HostRollEvent =
  | { type: 'roll.opened' | 'roll.closed' | 'roll.cleared' }
  | {
      type: 'capture.created' | 'capture.updated' | 'capture.hidden' | 'capture.deleted';
      captureId: string;
    }
  | { type: 'processing.completed'; captureId: string; role: string };

export interface HostApi {
  resolveSession(): Promise<HostRollView>;
  getRoll(rollId: string): Promise<HostRollView>;
  updateRoll(
    rollId: string,
    patch: Partial<Pick<HostRollView, 'title' | 'downloadsEnabled' | 'status'>> & {
      pin?: string | null;
    },
  ): Promise<HostRollView>;
  listCaptures(rollId: string, cursor?: string): Promise<HostCapturePage>;
  /** One capture, read straight. Replaces paging the feed until it turns up. */
  getCapture(captureId: string): Promise<HostCaptureView>;
  hide(captureId: string): Promise<ModerationView>;
  unhide(captureId: string): Promise<ModerationView>;
  deleteCapture(captureId: string): Promise<ModerationView>;
  /**
   * Takes a capture back out of the trash. Idempotent; leaves `visible` alone.
   *
   * Answers a `ModerationView` — `captureId`, `visible`, `deletedAt`,
   * `purgeAfter` — and NOT a whole capture, the same as hide/unhide/delete.
   * This was typed as `HostCaptureView`, and the dashboard duly assigned the
   * reply over the row: restoring a capture replaced its `mode`, `capturedAt`,
   * `status` and `assets` with nothing. Verified against the running API,
   * which is the only way to catch it — the shape is right there in the
   * response body and nowhere in the types.
   */
  restore(captureId: string): Promise<ModerationView>;
  /** Trashes every capture of the roll; answers how many moved. */
  clearRoll(rollId: string): Promise<{ cleared: number }>;
  regenerateSlug(rollId: string): Promise<{ slug: string; guestUrl: string }>;
  startExport(rollId: string): Promise<{ jobId: string }>;
  getExport(rollId: string, jobId: string): Promise<{ status: string; url?: string }>;
  /** Size of the ZIP the host is about to ask for, before they ask for it. */
  exportEstimate(rollId: string): Promise<HostExportEstimate>;
  /**
   * The finished ZIP, as bytes this tab can save.
   *
   * Not an `<a href>`, because in production it cannot be one. The API runs
   * `OBJECT_DELIVERY: proxy` (`infra/docker-compose.prod.yml`), so the URL the
   * poll route hands back is `/api/host/rolls/:id/export/:jobId/content` —
   * behind `requireHost`, which reads `Authorization: Bearer hrt_…` and
   * nothing else. A browser following a plain link sends no such header, so
   * the download the host pressed answered 401 and the page said nothing.
   * Verified against the running dev API: the same URL is 200 with the header
   * and 401 without it.
   *
   * A presigned URL (the `presigned` delivery mode, and dev's default) needs
   * no header and must not be given one — signing covers the exact set of
   * headers, and an extra `authorization` is how a signed S3 GET turns into a
   * 403. `sameOrigin` decides, so one method covers both deployments.
   */
  exportBlob(url: string): Promise<Blob>;
  /**
   * One asset's bytes, with the host token on the request.
   *
   * Not a URL, which is what this was. `GET /api/assets/:id/content` is behind
   * `requireHost` for a capture the guest wire will not serve — a hidden one, a
   * trashed one, any capture at all on a PIN roll — and it reads
   * `Authorization: Bearer hrt_…` and nothing else. A bare URL in an `<img
   * src>` sends no such header, so exactly the tiles a host opens the
   * dashboard to look at answered 404 or 401 and drew the missing-image block.
   * The same reason `exportBlob` immediately above is a fetch and not a link.
   *
   * The caller owns the object URL this becomes and must revoke it — see
   * `components/host/HostImage.tsx`, which is the only caller.
   */
  assetBlob(assetId: string, signal?: AbortSignal): Promise<Blob>;
  events(rollId: string, onEvent: (event: HostRollEvent) => void): () => void;
}

const HOST_TOKEN_PATTERN = /^hrt_[A-Za-z0-9_-]+$/;

type ReadWriteStorage = Pick<Storage, 'getItem' | 'setItem' | 'removeItem'>;

/** Storage that is missing (a locked-down browser) must not take the page down. */
function safeStorage(pick: () => Storage): ReadWriteStorage {
  try {
    return pick();
  } catch {
    return { getItem: () => null, setItem: () => undefined, removeItem: () => undefined };
  }
}

/**
 * Accepts a deep-link token exactly once, moves it to storage, and strips it
 * from browser history before any other request or render can leak it.
 *
 * Two stores, on purpose. `sessionStorage` is the default and dies with the
 * tab, which is right for a borrowed laptop. `localStorage` is only ever
 * written when the host ticks "keep me signed in on this device" — but it is
 * always *read*, because a host who ticked it last night and closed the tab
 * has no other copy of the token: there is no re-issue route, and losing it
 * loses moderation, close and export for that roll for good.
 */
export function consumeHostToken(
  location: Pick<Location, 'hash' | 'pathname' | 'search'> = window.location,
  history: Pick<History, 'replaceState'> = window.history,
  session: ReadWriteStorage = safeStorage(() => window.sessionStorage),
  local: ReadWriteStorage = safeStorage(() => window.localStorage),
): string | null {
  const params = new URLSearchParams(location.hash.startsWith('#') ? location.hash.slice(1) : '');
  const fromHash = params.get('token');
  if (fromHash !== null && HOST_TOKEN_PATTERN.test(fromHash)) {
    session.setItem(HOST_TOKEN_STORAGE_KEY, fromHash);
    // A token arriving fresh replaces a remembered one rather than fighting it.
    if (local.getItem(HOST_TOKEN_STORAGE_KEY) !== null) {
      local.setItem(HOST_TOKEN_STORAGE_KEY, fromHash);
    }
    history.replaceState(null, '', `${location.pathname}${location.search}`);
    return fromHash;
  }
  return session.getItem(HOST_TOKEN_STORAGE_KEY) ?? local.getItem(HOST_TOKEN_STORAGE_KEY);
}

export function storeHostToken(
  token: string,
  session: ReadWriteStorage = safeStorage(() => window.sessionStorage),
): boolean {
  if (!HOST_TOKEN_PATTERN.test(token.trim())) return false;
  session.setItem(HOST_TOKEN_STORAGE_KEY, token.trim());
  return true;
}

/**
 * The token out of what a host pasted: the bare token, or the whole host link
 * (`https://site/host#token=hrt_…`). A host has the link, not the token.
 */
export function hostTokenFromInput(input: string): string | null {
  const text = input.trim();
  if (HOST_TOKEN_PATTERN.test(text)) return text;
  const hash = text.indexOf('#');
  if (hash === -1) return null;
  const token = new URLSearchParams(text.slice(hash + 1)).get('token');
  return token !== null && HOST_TOKEN_PATTERN.test(token) ? token : null;
}

/** Whether this device is holding the token past the tab closing. */
export function isHostTokenRemembered(
  local: ReadWriteStorage = safeStorage(() => window.localStorage),
): boolean {
  return local.getItem(HOST_TOKEN_STORAGE_KEY) !== null;
}

/** Turns "keep me signed in on this device" on or off for the token in hand. */
export function rememberHostToken(
  token: string,
  remember: boolean,
  local: ReadWriteStorage = safeStorage(() => window.localStorage),
): void {
  if (remember && HOST_TOKEN_PATTERN.test(token.trim())) {
    local.setItem(HOST_TOKEN_STORAGE_KEY, token.trim());
    return;
  }
  local.removeItem(HOST_TOKEN_STORAGE_KEY);
}

/** Sign out: forget the token in both stores, on this device only. */
export function clearHostToken(
  session: ReadWriteStorage = safeStorage(() => window.sessionStorage),
  local: ReadWriteStorage = safeStorage(() => window.localStorage),
): void {
  session.removeItem(HOST_TOKEN_STORAGE_KEY);
  local.removeItem(HOST_TOKEN_STORAGE_KEY);
}

/**
 * Rebuilds the full host link from the token the tab is holding.
 *
 * The token is minted once and stripped from the URL on arrival, so the only
 * place the whole link still exists is here. This is what the "Copy host link"
 * control hands back to the host so they can put it somewhere durable.
 */
export function hostLinkUrl(token: string, origin: string = window.location.origin): string {
  return `${origin}/host#token=${token}`;
}

interface ApiErrorBody {
  code?: unknown;
  message?: unknown;
}

/**
 * Whether a URL is this API, and so whether the host token belongs on it.
 *
 * A relative URL always is. An absolute one is only when its origin matches
 * the page's — a presigned storage URL points somewhere else entirely, and
 * sending a bearer token to a third party is how a credential leaks.
 */
function sameOrigin(url: string, origin: string = window.location.origin): boolean {
  try {
    return new URL(url, origin).origin === origin;
  } catch {
    return false;
  }
}

/**
 * Hands a blob to the browser as a file.
 *
 * `<a download>` on a blob URL, clicked once, then revoked on the next frame:
 * revoking synchronously races the download in Chromium and produces a file
 * of zero bytes.
 */
export function saveBlob(blob: Blob, filename: string): void {
  const url = URL.createObjectURL(blob);
  const anchor = document.createElement('a');
  anchor.href = url;
  anchor.download = filename;
  document.body.append(anchor);
  anchor.click();
  anchor.remove();
  setTimeout(() => URL.revokeObjectURL(url), 60_000);
}

export function createHostApi(token: string, baseUrl = ''): HostApi {
  const headers = (): HeadersInit => ({ authorization: `Bearer ${token}` });

  async function request<T>(path: string, init?: RequestInit): Promise<T> {
    const res = await fetch(`${baseUrl}${path}`, {
      ...init,
      headers: { ...headers(), ...init?.headers },
    });
    if (!res.ok) {
      let body: ApiErrorBody | null = null;
      try {
        body = (await res.json()) as ApiErrorBody;
      } catch {
        // A proxy may answer HTML; the status still remains useful.
      }
      throw new ApiError(
        res.status,
        typeof body?.code === 'string' ? body.code : 'UNKNOWN_ERROR',
        typeof body?.message === 'string' ? body.message : res.statusText,
      );
    }
    const text = await res.text();
    return (text === '' ? undefined : JSON.parse(text)) as T;
  }

  const json = (body: unknown): RequestInit => ({
    method: 'PATCH',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify(body),
  });

  return {
    resolveSession: () => request('/api/host/session'),
    getRoll: (rollId) => request(`/api/host/rolls/${encodeURIComponent(rollId)}`),
    updateRoll: (rollId, patch) =>
      request(`/api/host/rolls/${encodeURIComponent(rollId)}`, json(patch)),
    async listCaptures(rollId, cursor) {
      const params = new URLSearchParams();
      if (cursor !== undefined) params.set('cursor', cursor);
      const suffix = params.size === 0 ? '' : `?${params.toString()}`;
      const page = await request<{
        items: HostCaptureView[];
        nextCursor: string | null;
        hasMore: boolean;
      }>(`/api/host/rolls/${encodeURIComponent(rollId)}/captures${suffix}`);
      return { ...page, nextCursor: page.nextCursor ?? undefined };
    },
    getCapture: (captureId) => request(`/api/host/captures/${encodeURIComponent(captureId)}`),
    restore: (captureId) =>
      request(`/api/host/captures/${encodeURIComponent(captureId)}/restore`, { method: 'POST' }),
    hide: (captureId) =>
      request(`/api/host/captures/${encodeURIComponent(captureId)}/hide`, { method: 'POST' }),
    unhide: (captureId) =>
      request(`/api/host/captures/${encodeURIComponent(captureId)}/unhide`, { method: 'POST' }),
    deleteCapture: (captureId) =>
      request(`/api/host/captures/${encodeURIComponent(captureId)}`, { method: 'DELETE' }),
    clearRoll: (rollId) =>
      request(`/api/host/rolls/${encodeURIComponent(rollId)}/clear`, { method: 'POST' }),
    regenerateSlug: (rollId) =>
      request(`/api/host/rolls/${encodeURIComponent(rollId)}/regenerate-slug`, { method: 'POST' }),
    startExport: (rollId) =>
      request(`/api/host/rolls/${encodeURIComponent(rollId)}/export`, { method: 'POST' }),
    exportEstimate: (rollId) =>
      request(`/api/host/rolls/${encodeURIComponent(rollId)}/export/estimate`),
    getExport: (rollId, jobId) =>
      request(
        `/api/host/rolls/${encodeURIComponent(rollId)}/export/${encodeURIComponent(jobId)}`,
      ),
    async exportBlob(url) {
      const res = await fetch(url, sameOrigin(url) ? { headers: headers() } : {});
      if (!res.ok) {
        throw new ApiError(res.status, 'EXPORT_DOWNLOAD_FAILED', `the ZIP came back ${String(res.status)}`);
      }
      return res.blob();
    },
    async assetBlob(assetId, signal) {
      const res = await fetch(`${baseUrl}/api/assets/${encodeURIComponent(assetId)}/content`, {
        headers: headers(),
        signal,
      });
      if (!res.ok) {
        throw new ApiError(res.status, 'ASSET_FETCH_FAILED', `the asset came back ${String(res.status)}`);
      }
      return res.blob();
    },
    events(rollId, onEvent) {
      const controller = new AbortController();
      void keepEventStreamOpen(
        `${baseUrl}/api/host/rolls/${encodeURIComponent(rollId)}/events`,
        headers(),
        controller.signal,
        onEvent,
      );
      return () => controller.abort();
    },
  };
}

/**
 * Reconnect bounds, the same ones `hooks/useRollEvents.ts` uses for the guest
 * stream. A fixed 3 s retry hammered a down API twenty times a minute per open
 * dashboard and never backed off; a deploy or an API restart is exactly when
 * that matters.
 */
const HOST_EVENT_RECONNECT_MIN_MS = 1_000;
const HOST_EVENT_RECONNECT_MAX_MS = 30_000;

/**
 * The delay before the next attempt: exponential, capped, and jittered.
 *
 * The jitter is not decoration. Every host dashboard open on a roll reconnects
 * off the same event — the API going away — so without it they all come back in
 * the same instant, repeatedly.
 */
function hostReconnectDelayMs(
  attempt: number,
  random: () => number = Math.random,
): number {
  const backoff = Math.min(
    HOST_EVENT_RECONNECT_MIN_MS * 2 ** Math.max(0, attempt),
    HOST_EVENT_RECONNECT_MAX_MS,
  );
  // Full jitter over the window: anywhere in [backoff/2, backoff).
  return Math.round(backoff / 2 + random() * (backoff / 2));
}

async function keepEventStreamOpen(
  url: string,
  headers: HeadersInit,
  signal: AbortSignal,
  onEvent: (event: HostRollEvent) => void,
): Promise<void> {
  let lastEventId: string | undefined;
  let attempt = 0;
  while (!signal.aborted) {
    try {
      lastEventId = await readEventStream(url, headers, signal, onEvent, lastEventId);
      // The stream ran and then ended on its own (a server-side idle close),
      // which is not a failure — the next attempt starts from the short delay.
      attempt = 0;
    } catch {
      // A deploy or sleeping laptop closes the stream. The durable event id is
      // sent back on reconnect so moderation changes during the gap replay.
      attempt += 1;
    }
    if (!signal.aborted) await abortableDelay(hostReconnectDelayMs(attempt), signal);
  }
}

async function readEventStream(
  url: string,
  headers: HeadersInit,
  signal: AbortSignal,
  onEvent: (event: HostRollEvent) => void,
  resumeFrom?: string,
): Promise<string | undefined> {
  const endpoint = new URL(url, typeof window === 'undefined' ? 'http://localhost' : window.location.href);
  if (resumeFrom !== undefined) endpoint.searchParams.set('lastEventId', resumeFrom);
  const res = await fetch(endpoint.toString(), { headers, signal });
  if (!res.ok || res.body === null) throw new Error(`host event stream failed (${String(res.status)})`);
  const reader = res.body.pipeThrough(new TextDecoderStream()).getReader();
  let buffer = '';
  let lastEventId = resumeFrom;
  while (!signal.aborted) {
    const { done, value } = await reader.read();
    if (done) return lastEventId;
    buffer += value;
    let boundary = buffer.indexOf('\n\n');
    while (boundary >= 0) {
      const frame = buffer.slice(0, boundary);
      buffer = buffer.slice(boundary + 2);
      const data = frame
        .split('\n')
        .find((line) => line.startsWith('data: '))
        ?.slice(6);
      const id = frame
        .split('\n')
        .find((line) => line.startsWith('id: '))
        ?.slice(4);
      if (id !== undefined) lastEventId = id;
      if (data !== undefined) onEvent(JSON.parse(data) as HostRollEvent);
      boundary = buffer.indexOf('\n\n');
    }
  }
  return lastEventId;
}

function abortableDelay(ms: number, signal: AbortSignal): Promise<void> {
  return new Promise((resolve) => {
    const timer = setTimeout(resolve, ms);
    signal.addEventListener('abort', () => {
      clearTimeout(timer);
      resolve();
    }, { once: true });
  });
}
