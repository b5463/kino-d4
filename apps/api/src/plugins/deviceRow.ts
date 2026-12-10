/** The `devices` row behind a request's bearer token, read once per request. */
import type { FastifyRequest } from 'fastify';
import { eq } from 'drizzle-orm';
import { devices } from '../db/schema';

/**
 * The columns of a `devices` row anything on the request path needs: the two
 * that identify the camera, the two that go into a capture's provenance, and the
 * hash that says which credential the row was found by.
 */
export interface DeviceCredentialRow {
  id: string;
  serial: string;
  product: string | null;
  hardwareRevision: string | null;
  tokenHash: string;
  /** Set when the token was revoked; `requireDevice` then answers 401. */
  tokenRevokedAt: Date | null;
}

/**
 * The `devices` row for the bearer this request presented, read **once**.
 *
 * The upload path looked it up twice per request. The limiter reads it in
 * `onRequest` to decide the bucket size, `requireDevice` reads it again in
 * `preHandler` to authenticate — the same index, the same row, the same
 * `token_hash` — and capture-create read it a third time by primary key for the
 * hardware revision it stamps into provenance. On the hottest route in the
 * platform (five inits, five parts and five completes per grouped capture, from
 * four cameras) that is fifteen wasted round trips a photograph on a pool of ten
 * connections.
 *
 * Cached on the request rather than in a process-wide map, deliberately: a
 * cache with a lifetime longer than one request is a cache that can serve a
 * revoked token, and a revoked token must stop working on the next request
 * rather than when something expires. The key is the *presented* hash, so a
 * request cannot be handed a row that belongs to a different credential.
 */
export async function deviceRowFor(
  request: FastifyRequest,
  tokenHash: string,
): Promise<DeviceCredentialRow | null> {
  const cached = request.deviceRow;
  if (cached !== null && cached.tokenHash === tokenHash) return cached;

  const [row] = await request.server.db
    .select({
      id: devices.id,
      serial: devices.serial,
      product: devices.product,
      hardwareRevision: devices.hardwareRevision,
      tokenHash: devices.tokenHash,
      tokenRevokedAt: devices.tokenRevokedAt,
    })
    .from(devices)
    .where(eq(devices.tokenHash, tokenHash))
    .limit(1);

  request.deviceRow = row ?? null;
  return request.deviceRow;
}

declare module 'fastify' {
  interface FastifyRequest {
    /**
     * The `devices` row for the bearer on this request, or null before anything
     * has looked one up. Read through `deviceRowFor`, never directly — the cache
     * is only sound because that function keys it on the presented hash.
     */
    deviceRow: DeviceCredentialRow | null;
  }
}
