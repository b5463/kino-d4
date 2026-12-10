/**
 * The host credential: where a request carries it, and the one comparison that
 * grants host access.
 *
 * Two carriers. `Authorization: Bearer hrt_...` is what Studio, scripts and the
 * first request after opening a host link send. The `kino_host` cookie is what
 * the host dashboard uses after that: httpOnly, so page script cannot read the
 * token, and SameSite=Strict, so another site cannot make the browser send it.
 */
import '@fastify/cookie';
import type { FastifyReply, FastifyRequest } from 'fastify';
import { bearerToken, hashToken, timingSafeHexEqual, tokenScope } from './tokens';
import { fail } from './shared';

export const HOST_COOKIE = 'kino_host';

/** Thirty days when the host keeps the session; a session cookie otherwise. */
export const HOST_COOKIE_MAX_AGE_SECONDS = 30 * 24 * 60 * 60;

/**
 * A request authenticated by the cookie must carry this header on every method
 * that changes something. A form or an image tag on another site cannot set a
 * custom header, and a cross-origin `fetch` that tries needs a CORS preflight
 * this API answers only for its own origin. SameSite=Strict already stops the
 * cookie leaving the site; this is the second lock.
 */
export const HOST_CSRF_HEADER = 'x-kino-host';

const SAFE_METHODS = new Set(['GET', 'HEAD', 'OPTIONS']);

/** `p.<token>` kept for thirty days, `s.<token>` until the browser closes. */
function encodeCookie(token: string, keepSignedIn: boolean): string {
  return `${keepSignedIn ? 'p' : 's'}.${token}`;
}

export interface HostCookie {
  token: string;
  keepSignedIn: boolean;
}

/** The host cookie on this request, or null when absent, unsigned or malformed. */
export function hostCookieOf(request: FastifyRequest): HostCookie | null {
  // `@fastify/cookie` fills `cookies` in its own onRequest hook; null before it.
  const raw = (request.cookies as Record<string, string | undefined> | null)?.[HOST_COOKIE];
  if (raw === undefined) return null;
  const unsigned = request.unsignCookie(raw);
  if (!unsigned.valid || unsigned.value === null) return null;
  const mode = unsigned.value.slice(0, 2);
  const token = unsigned.value.slice(2);
  if ((mode !== 'p.' && mode !== 's.') || tokenScope(token) !== 'hrt') return null;
  return { token, keepSignedIn: mode === 'p.' };
}

export function setHostCookie(reply: FastifyReply, token: string, keepSignedIn: boolean): void {
  reply.setCookie(HOST_COOKIE, encodeCookie(token, keepSignedIn), {
    signed: true,
    httpOnly: true,
    sameSite: 'strict',
    // `/api`: every route that reads it is under it, and the pages are not.
    path: '/api',
    // Secure whenever the request arrived over https; see the PIN cookie.
    secure: 'auto',
    ...(keepSignedIn ? { maxAge: HOST_COOKIE_MAX_AGE_SECONDS } : {}),
  });
}

export function clearHostCookie(reply: FastifyReply): void {
  reply.clearCookie(HOST_COOKIE, { path: '/api' });
}

/**
 * The host token a request presents and how it arrived, or null for none.
 * The header wins: a caller that sends one has said which roll it means.
 */
export function presentedHostToken(
  request: FastifyRequest,
): { token: string; via: 'bearer' | 'cookie' } | null {
  const bearer = bearerToken(request.headers.authorization);
  if (bearer !== null) return { token: bearer, via: 'bearer' };
  const cookie = hostCookieOf(request);
  return cookie === null ? null : { token: cookie.token, via: 'cookie' };
}

/**
 * The credential half of host authentication: is there a host token at all, is
 * it the right kind, and may this carrier be used for this method?
 *
 * Shared by every host guard, so the 401/403 distinction (07 §25) has one
 * definition. Returns null once it has already answered the request.
 */
export function hostBearer(request: FastifyRequest, reply: FastifyReply): string | null {
  const presented = presentedHostToken(request);
  if (presented === null) {
    fail(reply, 401, 'HOST_TOKEN_REQUIRED', 'expected Authorization: Bearer hrt_...');
    return null;
  }

  const scope = tokenScope(presented.token);
  if (scope !== 'hrt') {
    // A real credential for the wrong scope is a permission failure; anything
    // else is simply not a credential.
    if (scope === 'kdt') {
      fail(reply, 403, 'WRONG_TOKEN_SCOPE', 'a device token cannot act as host');
    } else {
      fail(reply, 401, 'INVALID_HOST_TOKEN', 'not a host token');
    }
    return null;
  }

  if (
    presented.via === 'cookie' &&
    !SAFE_METHODS.has(request.method) &&
    request.headers[HOST_CSRF_HEADER] === undefined
  ) {
    fail(reply, 403, 'HOST_HEADER_REQUIRED', `a cookie session must send the ${HOST_CSRF_HEADER} header`);
    return null;
  }
  return presented.token;
}

/**
 * The one comparison that grants host access, in one place.
 *
 * Constant-time: the indexed lookup that found the row only selected a
 * candidate, and the equality that decides must not run through the
 * database's own byte comparison.
 */
export function hostTokenOpens(token: string, hostTokenHash: string): boolean {
  return timingSafeHexEqual(hashToken(token), hostTokenHash);
}

/**
 * Whether this request carries the host token of the roll whose hash is passed.
 *
 * A predicate: it answers nothing and sends nothing, so a route whose primary
 * audience is a guest can ask "is this the host?" and carry on. `deliverAsset`
 * is the caller. Asset reads are GETs, so the cookie needs no header here.
 */
export function hostTokenPresented(request: FastifyRequest, hostTokenHash: string): boolean {
  const presented = presentedHostToken(request);
  if (presented === null || tokenScope(presented.token) !== 'hrt') return false;
  return hostTokenOpens(presented.token, hostTokenHash);
}
