import { ApiError, type CaptureAssetSummary } from './client';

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
  /** The operator stopped this camera in Studio: the server refuses its token on every roll. */
  tokenRevoked?: boolean;
  /** The host removed this camera from this roll. Other rolls are unaffected. */
  removed?: boolean;
}

/** One export job as the API describes it. `url` only once the ZIP is stored. */
export interface HostExportView {
  jobId: string;
  status: string;
  createdAt?: string;
  finishedAt?: string | null;
  /** A link the browser can follow with no header. Valid ten minutes. */
  url?: string;
}

/** The dashboard payload plus what the server says about this browser's session. */
export interface HostSessionView extends HostRollView {
  session?: { cookie: boolean; keepSignedIn: boolean };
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
  resolveSession(): Promise<HostSessionView>;
  /** Keeps the session past the browser closing (thirty days), or not. */
  setKeepSignedIn(keepSignedIn: boolean): Promise<HostSessionView>;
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
   * Answers a `ModerationView`, like hide/unhide/delete, not a whole capture.
   */
  restore(captureId: string): Promise<ModerationView>;
  /** Trashes every capture of the roll; answers how many moved. */
  clearRoll(rollId: string): Promise<{ cleared: number }>;
  regenerateSlug(rollId: string): Promise<{ slug: string; guestUrl: string }>;
  /**
   * Replaces the host link. The old link is dead when this answers; this
   * browser's session moves to the new one. The token is in this answer only.
   */
  replaceHostLink(rollId: string): Promise<{ hostToken: string; hostUrl: string }>;
  /** Removes one camera from this roll only. Answers the roll as it now is. */
  removeCamera(rollId: string, deviceId: string): Promise<HostRollView>;
  /** Lets a camera removed from this roll upload to it again. Answers the roll as it now is. */
  allowCamera(rollId: string, deviceId: string): Promise<HostRollView>;
  /**
   * Asks for the ZIP. The server hands back a finished one when nothing on the
   * roll changed since (`reused`), unless `fresh` asks for a new build.
   */
  startExport(rollId: string, fresh?: boolean): Promise<{ jobId: string; reused?: boolean }>;
  /** The roll's newest export job, or null when there has never been one. */
  latestExport(rollId: string): Promise<HostExportView | null>;
  getExport(rollId: string, jobId: string): Promise<HostExportView>;
  /** Size of the ZIP the host is about to ask for, before they ask for it. */
  exportEstimate(rollId: string): Promise<HostExportEstimate>;
  /**
   * One asset's bytes, fetched by the page.
   *
   * Not an `<img src>`: a hidden or trashed capture's picture is host-only, and
   * the service worker caches `/api/assets/*` by URL. A fetch whose result is
   * held as an object URL keeps those pictures out of what a guest on the same
   * device could be served. The caller owns the object URL and must revoke it;
   * see `components/host/HostImage.tsx`.
   */
  assetBlob(assetId: string, signal?: AbortSignal): Promise<Blob>;
  /**
   * The roll's event stream, reopened with backoff until the returned stop is
   * called. `onLink(true)` fires each time a stream answers, `onLink(false)`
   * each time one fails to open or drops with an error.
   */
  events(
    rollId: string,
    onEvent: (event: HostRollEvent) => void,
    onLink?: (up: boolean) => void,
  ): () => void;
}

interface ApiErrorBody {
  code?: unknown;
  message?: unknown;
}

/**
 * The header every request from this page carries.
 *
 * The host session is a cookie, and a cookie is sent by the browser whoever
 * wrote the request. The API therefore refuses a cookie-authenticated write
 * that lacks this header: a form on another site cannot add one.
 */
export const HOST_REQUEST_HEADERS: Readonly<Record<string, string>> = { 'x-kino-host': '1' };

/** One JSON call to the API. Throws `ApiError` with the server's code and words. */
export async function hostRequest<T>(url: string, init?: RequestInit): Promise<T> {
  const res = await fetch(url, {
    credentials: 'same-origin',
    ...init,
    headers: { ...HOST_REQUEST_HEADERS, ...init?.headers },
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

/**
 * Starts a download by pointing the browser at the file.
 *
 * The ZIP used to be fetched into memory and saved from a blob: a 17 GB roll
 * does not fit in a tab. The export link is signed and answers with
 * `content-disposition: attachment`, so following it streams the file to disk
 * and leaves this page where it is.
 */
export function startDownload(url: string): void {
  const anchor = document.createElement('a');
  anchor.href = url;
  anchor.rel = 'noopener';
  // `download` keeps the router (and the browser) from treating it as a page.
  anchor.download = '';
  document.body.append(anchor);
  anchor.click();
  anchor.remove();
}

/**
 * The host API as this page calls it. No token: the session is the `kino_host`
 * cookie, which script cannot read. See `hostSession.ts` for how it is set.
 */
export function createHostApi(baseUrl = ''): HostApi {
  const request = <T,>(path: string, init?: RequestInit): Promise<T> =>
    hostRequest<T>(`${baseUrl}${path}`, init);
  const send = (method: string, body?: unknown): RequestInit =>
    body === undefined
      ? { method }
      : { method, headers: { 'content-type': 'application/json' }, body: JSON.stringify(body) };
  const rollPath = (rollId: string): string => `/api/host/rolls/${encodeURIComponent(rollId)}`;
  const capturePath = (captureId: string): string =>
    `/api/host/captures/${encodeURIComponent(captureId)}`;

  return {
    resolveSession: () => request('/api/host/session'),
    setKeepSignedIn: (keepSignedIn) => request('/api/host/session', send('POST', { keepSignedIn })),
    getRoll: (rollId) => request(rollPath(rollId)),
    updateRoll: (rollId, patch) => request(rollPath(rollId), send('PATCH', patch)),
    async listCaptures(rollId, cursor) {
      const params = new URLSearchParams();
      if (cursor !== undefined) params.set('cursor', cursor);
      const suffix = params.size === 0 ? '' : `?${params.toString()}`;
      const page = await request<{
        items: HostCaptureView[];
        nextCursor: string | null;
        hasMore: boolean;
      }>(`${rollPath(rollId)}/captures${suffix}`);
      return { ...page, nextCursor: page.nextCursor ?? undefined };
    },
    getCapture: (captureId) => request(capturePath(captureId)),
    restore: (captureId) => request(`${capturePath(captureId)}/restore`, send('POST')),
    hide: (captureId) => request(`${capturePath(captureId)}/hide`, send('POST')),
    unhide: (captureId) => request(`${capturePath(captureId)}/unhide`, send('POST')),
    deleteCapture: (captureId) => request(capturePath(captureId), send('DELETE')),
    clearRoll: (rollId) => request(`${rollPath(rollId)}/clear`, send('POST')),
    regenerateSlug: (rollId) => request(`${rollPath(rollId)}/regenerate-slug`, send('POST')),
    replaceHostLink: (rollId) => request(`${rollPath(rollId)}/host-link`, send('POST')),
    removeCamera: (rollId, deviceId) =>
      request(`${rollPath(rollId)}/cameras/${encodeURIComponent(deviceId)}/remove`, send('POST')),
    allowCamera: (rollId, deviceId) =>
      request(`${rollPath(rollId)}/cameras/${encodeURIComponent(deviceId)}/allow`, send('POST')),
    startExport: (rollId, fresh = false) =>
      request(`${rollPath(rollId)}/export`, fresh ? send('POST', { fresh: true }) : send('POST')),
    async latestExport(rollId) {
      try {
        return await request<HostExportView>(`${rollPath(rollId)}/export`);
      } catch (caught) {
        // 404 is the answer "no export yet", not a failure.
        if (caught instanceof ApiError && caught.status === 404) return null;
        throw caught;
      }
    },
    exportEstimate: (rollId) => request(`${rollPath(rollId)}/export/estimate`),
    getExport: (rollId, jobId) => request(`${rollPath(rollId)}/export/${encodeURIComponent(jobId)}`),
    async assetBlob(assetId, signal) {
      const res = await fetch(`${baseUrl}/api/assets/${encodeURIComponent(assetId)}/content`, {
        credentials: 'same-origin',
        headers: { ...HOST_REQUEST_HEADERS },
        signal,
      });
      if (!res.ok) {
        throw new ApiError(res.status, 'ASSET_FETCH_FAILED', `the asset came back ${String(res.status)}`);
      }
      return res.blob();
    },
    events(rollId, onEvent, onLink) {
      const controller = new AbortController();
      void keepEventStreamOpen(
        `${baseUrl}${rollPath(rollId)}/events`,
        { ...HOST_REQUEST_HEADERS },
        controller.signal,
        onEvent,
        onLink,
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
  onLink?: (up: boolean) => void,
): Promise<void> {
  let lastEventId: string | undefined;
  let attempt = 0;
  while (!signal.aborted) {
    try {
      lastEventId = await readEventStream(url, headers, signal, onEvent, lastEventId, () =>
        onLink?.(true),
      );
      // The stream ran and then ended on its own (a server-side idle close),
      // which is not a failure — the next attempt starts from the short delay.
      attempt = 0;
    } catch {
      // A deploy or sleeping laptop closes the stream. The durable event id is
      // sent back on reconnect so moderation changes during the gap replay.
      attempt += 1;
      if (!signal.aborted) onLink?.(false);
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
  onOpen?: () => void,
): Promise<string | undefined> {
  const endpoint = new URL(url, typeof window === 'undefined' ? 'http://localhost' : window.location.href);
  if (resumeFrom !== undefined) endpoint.searchParams.set('lastEventId', resumeFrom);
  const res = await fetch(endpoint.toString(), { credentials: 'same-origin', headers, signal });
  if (!res.ok || res.body === null) throw new Error(`host event stream failed (${String(res.status)})`);
  onOpen?.();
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
