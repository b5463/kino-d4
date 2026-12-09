import {
  RollServerError,
  type CredentialledRollServerClient,
} from './RollServerClient';

interface ErrorBody {
  code?: unknown;
  message?: unknown;
}

export const INSECURE_SERVER_URL = 'INSECURE_SERVER_URL';
export const INSECURE_SERVER_MESSAGE =
  'The Roll server address must start with https://. Only localhost may use http://.';
export const SERVER_UNREACHABLE_MESSAGE =
  "Can't reach the Roll server. Check the address and this computer's internet.";

/**
 * True when `baseUrl` may not be sent a credential. The provisioning token
 * mints device tokens for the whole fleet and the device token publishes as
 * this camera, so neither goes out in clear text: https only, with http
 * allowed for a server on this machine. A relative address means the origin
 * Studio was served from and is judged as that.
 */
export function insecureRollServerUrl(
  baseUrl: string,
  pageHref: string | undefined = typeof window === 'undefined' ? undefined : window.location.href,
): boolean {
  let url: URL;
  try {
    url = new URL(baseUrl === '' ? '/' : baseUrl, pageHref);
  } catch {
    return true;
  }
  if (url.protocol === 'https:') return false;
  const local = url.hostname === 'localhost' || url.hostname === '127.0.0.1' || url.hostname === '[::1]';
  return !(url.protocol === 'http:' && local);
}

/** Browser HTTP implementation of Studio's one Roll-server seam. */
export class HttpRollServerClient implements CredentialledRollServerClient {
  readonly baseUrl: string;
  private deviceId: string | null = null;
  private deviceToken: string | null = null;
  /** Bearer for the one-time register call (issue #146); never sent elsewhere. */
  private readonly provisioningToken: string | null;

  constructor(baseUrl: string, provisioningToken?: string) {
    this.baseUrl = baseUrl.replace(/\/+$/, '');
    this.provisioningToken = provisioningToken?.trim() ? provisioningToken.trim() : null;
  }

  useDeviceCredential(deviceId: string, deviceToken: string): void {
    this.deviceId = deviceId;
    this.deviceToken = deviceToken;
  }

  async testConnection(): Promise<{ ok: boolean; latencyMs?: number; error?: string }> {
    // Refused before the first byte: REGISTER KINO is only offered after a
    // passing test, so a refused address never gets the token.
    if (insecureRollServerUrl(this.baseUrl)) return { ok: false, error: INSECURE_SERVER_MESSAGE };
    const started = performance.now();
    try {
      const response = await fetch(`${this.baseUrl}/api/healthz`, {
        headers: { accept: 'application/json' },
        // A host that accepts and never answers left TEST SERVER spinning
        // until reload (issue #86).
        signal: AbortSignal.timeout(5000),
      });
      if (!response.ok) return { ok: false, error: `Server answered ${String(response.status)}.` };
      const body = (await response.json()) as { ok?: unknown };
      return body.ok === true
        ? { ok: true, latencyMs: Math.max(0, Math.round(performance.now() - started)) }
        : { ok: false, error: 'Server dependencies are not ready.' };
    } catch {
      // The browser's own text here is "Failed to fetch", which names nothing.
      return { ok: false, error: SERVER_UNREACHABLE_MESSAGE };
    }
  }

  async registerDevice(
    serial: string,
    product: string,
    hardwareRevision: string,
  ): Promise<{ deviceId: string; deviceToken: string }> {
    const registered = await this.request<{ deviceId: string; deviceToken: string }>(
      '/api/studio/devices/register',
      {
        method: 'POST',
        headers: {
          'content-type': 'application/json',
          // Registration is gated behind the server's provisioning secret.
          // Without one the server answers 401 PROVISIONING_TOKEN_REQUIRED,
          // which surfaces verbatim in the panel — better than guessing.
          ...(this.provisioningToken === null
            ? {}
            : { authorization: `Bearer ${this.provisioningToken}` }),
        },
        body: JSON.stringify({ serial, product, hardwareRevision }),
      },
    );
    this.useDeviceCredential(registered.deviceId, registered.deviceToken);
    return registered;
  }

  async createRoll(opts: {
    title: string;
    pin?: string;
    downloadsEnabled: boolean;
  }): Promise<{ rollId: string; slug: string; guestUrl: string; hostUrl: string }> {
    if (this.deviceToken === null || this.deviceId === null) {
      throw new RollServerError('DEVICE_NOT_REGISTERED', 'Register this KINO with the Roll server first.');
    }
    return this.request('/api/device/rolls', {
      method: 'POST',
      headers: {
        authorization: `Bearer ${this.deviceToken}`,
        'content-type': 'application/json',
      },
      body: JSON.stringify(opts),
    });
  }

  private async request<T>(path: string, init: RequestInit): Promise<T> {
    // Every call through here carries a bearer token. The guard sits at the
    // one place they all pass, not in the page that happens to call it.
    if (insecureRollServerUrl(this.baseUrl)) {
      throw new RollServerError(INSECURE_SERVER_URL, INSECURE_SERVER_MESSAGE);
    }
    let response: Response;
    try {
      response = await fetch(`${this.baseUrl}${path}`, { signal: AbortSignal.timeout(10000), ...init });
    } catch {
      throw new RollServerError('SERVER_UNREACHABLE', SERVER_UNREACHABLE_MESSAGE);
    }
    if (!response.ok) {
      let body: ErrorBody | null = null;
      try {
        body = (await response.json()) as ErrorBody;
      } catch {
        // Preserve the HTTP status when a proxy returns a non-JSON body.
      }
      throw new RollServerError(
        typeof body?.code === 'string' ? body.code : `HTTP_${String(response.status)}`,
        typeof body?.message === 'string' ? body.message : response.statusText,
      );
    }
    return (await response.json()) as T;
  }
}
