/** Helpers the three guard modules and the PIN route share. */
import type { FastifyReply, FastifyRequest, preHandlerHookHandler } from 'fastify';
import type { z } from 'zod';
import { normalizeSlug } from '../rolls/slug';

/** Error body shape, mirroring the device protocol's own errors (04 §18). */
export function fail(
  reply: FastifyReply,
  status: number,
  code: string,
  message: string,
): FastifyReply {
  return reply.code(status).send({ code, message });
}

export function paramOf(request: FastifyRequest, name: string): string | null {
  const params: unknown = request.params;
  if (typeof params !== 'object' || params === null) return null;
  const value = (params as Record<string, unknown>)[name];
  return typeof value === 'string' && value.length > 0 ? value : null;
}

/**
 * The `:slug` path parameter, canonicalised.
 *
 * The guest gate and the PIN exchange both go through this one function, so
 * they cannot drift apart on case. A roll that is readable at one casing but
 * not unlockable at it would be a dead end for the guest.
 */
export function slugParam(request: FastifyRequest): string | null {
  const raw = paramOf(request, 'slug');
  return raw === null ? null : normalizeSlug(raw);
}

/** Reports only the offending field NAMES, never the submitted values. */
export function issuePaths(error: z.ZodError): string {
  return error.issues.map((issue) => issue.path.join('.') || '(root)').join(', ');
}

/** The two scopes that own a slice of the URL space; guest routes own none. */
export type AuthScope = 'device' | 'host';

export const SCOPE_PREFIX: Record<AuthScope, string> = {
  device: '/api/device/',
  host: '/api/host/',
};

/**
 * Which scope a preHandler belongs to, for the boot-time URL check in
 * `authPlugin`. A WeakMap rather than a property on the function, so the mark
 * cannot be forged or cleared by assigning to the handler.
 */
const scopeOf = new WeakMap<object, AuthScope>();

export function scoped(scope: AuthScope, handler: preHandlerHookHandler): preHandlerHookHandler {
  scopeOf.set(handler, scope);
  return handler;
}

export function scopeOfHandler(handler: object): AuthScope | undefined {
  return scopeOf.get(handler);
}
