/**
 * The per-route limit configs and the plugin that registers the limiter.
 * Budgets are in ./rateLimitBudgets, bucket keys in ./rateLimitKeys, the
 * per-request device row in ./deviceRow.
 */
import rateLimit from '@fastify/rate-limit';
import fp from 'fastify-plugin';
import type { FastifyRequest } from 'fastify';
import { randomUUID } from 'node:crypto';
import { addressKey } from '../net/addressKey';
import { RATE_LIMITS } from './rateLimitBudgets';
import { addressBucket, deviceKey, deviceUploadMax, guestKey } from './rateLimitKeys';

export { RATE_LIMITS } from './rateLimitBudgets';
export {
  GUEST_BUCKETS_PER_IP,
  UNTRUSTED_DEVICE_UPLOAD_MAX,
  guestBucketKey,
} from './rateLimitKeys';
export { deviceRowFor, type DeviceCredentialRow } from './deviceRow';

export const deviceUploadRateLimit = {
  rateLimit: { ...RATE_LIMITS.deviceUpload, keyGenerator: deviceKey, max: deviceUploadMax },
};

export const guestReadRateLimit = {
  rateLimit: { ...RATE_LIMITS.guestRead, keyGenerator: guestKey },
};
/** The render request's own bucket; see `RATE_LIMITS.guestRender`. */
export const guestRenderRateLimit = {
  rateLimit: { ...RATE_LIMITS.guestRender, keyGenerator: guestKey },
};
export const assetContentRateLimit = {
  rateLimit: { ...RATE_LIMITS.assetContent, keyGenerator: guestKey },
};
/**
 * The address alone.
 *
 * It used to carry the slug too, which gave a caller a fresh bucket for
 * every slug it tried: the 404 / 400 / 401 of the PIN route was an unmetered
 * slug oracle. Guessing at one roll's PIN is bounded by the wrong-PIN counters in
 * `auth/pinLockout.ts`, so nothing is lost by sharing the bucket across rolls.
 */
function pinAttemptKey(request: FastifyRequest): string {
  return addressBucket(request);
}

export const pinAttemptRateLimit = {
  rateLimit: { ...RATE_LIMITS.pinAttempt, keyGenerator: pinAttemptKey },
};
export const registrationRateLimit = { rateLimit: RATE_LIMITS.registration };
/** Both keyed by address (the plugin's default key): neither caller has a credential yet. */
export const pairingStartRateLimit = { rateLimit: RATE_LIMITS.pairingStart };
export const pairingClaimRateLimit = { rateLimit: RATE_LIMITS.pairingClaim };
/** Charged to the camera's own token; see `RATE_LIMITS.deviceJoin`. */
export const deviceJoinRateLimit = {
  rateLimit: { ...RATE_LIMITS.deviceJoin, keyGenerator: deviceKey },
};
/** Keyed by address (the plugin's default key). See `RATE_LIMITS.hostCreate`. */
export const hostCreateRateLimit = {
  rateLimit: {
    ...RATE_LIMITS.hostCreate,
    max: (request: FastifyRequest): number =>
      request.server.config.HOST_CREATE_PER_MINUTE ?? RATE_LIMITS.hostCreate.max,
  },
};
export const deviceCreateRateLimit = {
  rateLimit: { ...RATE_LIMITS.deviceCreate, keyGenerator: deviceKey },
};
export const deviceReadRateLimit = {
  rateLimit: { ...RATE_LIMITS.deviceRead, keyGenerator: deviceKey },
};
/**
 * `deviceKey` hashes whatever bearer is presented; a host token is one.
 *
 * All five host budgets below key on it for that reason: a host route always has
 * a credential, and the address is the wrong key — a venue's own uplink, or a
 * host and their guests behind one NAT, would share a bucket that belongs to a
 * token.
 */
export const hostClearRateLimit = {
  rateLimit: { ...RATE_LIMITS.hostClear, keyGenerator: deviceKey },
};
export const hostPatchRateLimit = {
  rateLimit: { ...RATE_LIMITS.hostPatch, keyGenerator: deviceKey },
};
export const hostRotateSlugRateLimit = {
  rateLimit: { ...RATE_LIMITS.hostRotateSlug, keyGenerator: deviceKey },
};
export const hostExportDownloadRateLimit = {
  rateLimit: { ...RATE_LIMITS.hostExportDownload, keyGenerator: deviceKey },
};
export const hostReadRateLimit = {
  rateLimit: { ...RATE_LIMITS.hostRead, keyGenerator: deviceKey },
};
export const hostModerateRateLimit = {
  rateLimit: { ...RATE_LIMITS.hostModerate, keyGenerator: deviceKey },
};
export const hostPlaybackRateLimit = {
  rateLimit: { ...RATE_LIMITS.hostPlayback, keyGenerator: deviceKey },
};
export const hostExportRateLimit = {
  rateLimit: { ...RATE_LIMITS.hostExport, keyGenerator: deviceKey },
};
/**
 * `skipOnError`: the counter lives in Redis, and the probe has to report a dead
 * Redis as its own 503, not fail inside the limiter with a 500.
 */
export const healthRateLimit = { rateLimit: { ...RATE_LIMITS.health, skipOnError: true } };
export const hostExportEstimateRateLimit = {
  rateLimit: { ...RATE_LIMITS.hostExportEstimate, keyGenerator: deviceKey },
};

declare module 'fastify' {
  interface FastifyInstance {
    /**
     * The Redis key prefix this instance's counters live under.
     *
     * Decorated because a test that wants to expire a window has to address
     * exactly this server's keys: in `NODE_ENV=test` the namespace carries a
     * uuid, and a test that deleted by wildcard would reach into a parallel
     * suite's buckets. The full key is
     * `<nameSpace><METHOD><route pattern>-<key><groupId>`
     * (`RedisStore.child` in `@fastify/rate-limit`).
     */
    rateLimitNameSpace: string;
  }
}

/** Shared Redis-backed limits, disabled globally and opted into by route. */
export const rateLimitsPlugin = fp(
  async (app) => {
    // Parallel Vitest servers share the development Redis instance. Give each
    // one an isolated namespace so localhost traffic in an unrelated suite
    // cannot exhaust another suite's limits. Deployed replicas deliberately
    // retain one stable namespace and therefore enforce one shared budget.
    const nameSpace =
      app.config.NODE_ENV === 'test'
        ? `kino-rate-limit-test-${process.pid}-${randomUUID()}-`
        : 'kino-rate-limit-';
    app.decorate('rateLimitNameSpace', nameSpace);
    // Declared here rather than in `authPlugin` because the limiter's
    // `onRequest` hook is the first thing to fill it, and `authPlugin` loads
    // after this one. Declared up front so every request object has the same
    // shape; Fastify deoptimises requests that grow new properties per-request.
    app.decorateRequest('deviceRow', null);
    await app.register(rateLimit, {
      global: false,
      redis: app.redis,
      nameSpace,
      // The default key for every limit that names no generator of its own.
      keyGenerator: (request) => addressKey(request.ip),
    });
  },
  { name: 'kino-rate-limits', dependencies: ['kino-redis'] },
);
