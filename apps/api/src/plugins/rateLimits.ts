import rateLimit from '@fastify/rate-limit';
import fp from 'fastify-plugin';
import type { FastifyRequest } from 'fastify';
import { randomUUID } from 'node:crypto';
import { eq } from 'drizzle-orm';
import { bearerToken, hashToken, timingSafeHexEqual, tokenScope } from '../auth/tokens';
import { TokenMissCache } from '../auth/tokenMissCache';
import { guestIdOf } from '../captures/reactions';
import { devices, rolls } from '../db/schema';
import { addressKey } from '../net/addressKey';

export const RATE_LIMITS = {
  /**
   * What a *registered* camera gets on the five upload routes: 120 requests a
   * minute per device credential, per route.
   *
   * It was 60, and 60 throttled a real camera at a real party. The counter is
   * per method-and-route-pattern (`RedisStore.child` prefixes the Redis key
   * with the method and the route URL), so each of the five routes carries its
   * own budget, and what one grouped four-camera capture spends on each of them
   * is:
   *
   * ```text
   *   POST /api/device/rolls/:rollId/captures            1   (the capture row)
   *   POST /api/device/captures/:captureId/assets/init   5   (thumb + 4 frames)
   *   PUT  /api/device/uploads/:uploadId/parts/:partNo   5   (one part each)
   *   POST /api/device/uploads/:uploadId/complete        5
   *   POST /api/device/captures/:captureId/complete      1
   * ```
   *
   * Five assets, not four: `firmware/p4/main/roll_api.c` uploads a THUMB.JPG
   * before the frames (`RQ_STEP_UPLOAD_THUMB`, then one
   * `RQ_STEP_UPLOAD_FRAME` per camera). One part each, not more: `PART_SIZE` is
   * 5 MiB and a bench-measured D4 frame is 92–159 kB with a 7.6 kB thumb
   * (`firmware/HARDWARE_VALIDATION.md`), so every asset is a single part with
   * three orders of magnitude to spare.
   *
   * So the binding route is whichever of the three per-asset ones is busiest —
   * all three at 5 — and the sustained ceiling is `max / 5` captures a minute.
   * At 60 that was 12 a minute, one every 5.0 s. The camera shoots about 20 a
   * minute, and a run at 3 s pacing took 429s on `assets/init` from the 16th
   * capture on. At 120 the ceiling is 24 a minute, one every 2.5 s: faster than
   * the hardware can shoot, and 20 % of headroom over the 3 s target for the
   * firmware's own retries.
   *
   * Not larger, because the ceiling is what stops a leaked device token turning
   * the upload path into free object storage: `MAX_ASSET_BYTES` is 32 MiB and
   * this route budget is the only thing bounding how many of those arrive.
   *
   * The trusted number is handed out only to a credential the `devices` table
   * actually knows — see `deviceUploadMax` and `UNTRUSTED_DEVICE_UPLOAD_MAX`.
   */
  deviceUpload: { max: 120, timeWindow: '1 minute', groupId: 'device-upload' },
  guestRead: { max: 300, timeWindow: '1 minute', groupId: 'guest-read' },
  /**
   * The guest's one **write** that costs server work: `POST
   * /api/rolls/:slug/captures/:captureId/renders`.
   *
   * It carried the 300/min read budget, which is the wrong shape for it entirely.
   * That number is sized for scrolling — a gallery screen is a feed request and a
   * tile per capture — while this route enqueues a render: `render-wiggle-mp4` is
   * the heaviest job in the platform, and `render-social-formats` produces three
   * crops. The `jobKey` dedupe collapses repeats of the *same* capture and role,
   * so it is not a way to run one job a thousand times; walking a roll's captures
   * is, and 300 a minute is 300 MP4 encodes queued by one phone.
   *
   * 20 a minute is sized for the gesture it actually serves: a guest looking at a
   * photograph and tapping Save. Four renderable roles per capture (mp4 plus
   * three social crops) means five captures a minute fully rendered from one
   * phone, which is faster than anyone taps and slower than anyone can walk a
   * roll with. Keyed like the reads, so a phone is metered as itself where it has
   * a guest cookie and as its address otherwise.
   */
  guestRender: { max: 20, timeWindow: '1 minute', groupId: 'guest-render' },
  /**
   * Media, on its own budget.
   *
   * One gallery screen is one feed request and a tile per capture, and opening a
   * capture is another handful — so a guest who scrolls a 300-photo roll spends
   * hundreds of *media* fetches against a couple of dozen API calls. Sharing one
   * bucket meant the cheap JSON reads were rationed by the expensive image
   * traffic, and a household or a venue behind one NAT address hit 429 on its
   * own photos. Media gets its own, much larger allowance; the JSON reads keep
   * theirs, so exhausting one no longer closes the other.
   *
   * Large, not unlimited: this route signs a URL (or proxies bytes) after three
   * joined rows, so it is not free, and the ceiling is what stops one client
   * turning the bucket into an egress tap.
   */
  assetContent: { max: 3_000, timeWindow: '1 minute', groupId: 'asset-content' },
  /**
   * PIN attempts, keyed by address (see `pinAttemptKey` below; the roll left
   * the key when it turned out to hand an enumerator a bucket per slug).
   *
   * It was five a minute per address, and behind the relay every guest at a
   * venue is one address: thirty phones typing the right PIN at the doors is
   * thirty requests a minute from one key, and twenty-five of them got a 429 on
   * a PIN they had typed correctly. Meanwhile a distributed attacker still had
   * five guesses per address per minute against a four-digit PIN, because
   * nothing counted attempts against the roll.
   *
   * So the two halves are now split between two mechanisms. This one is a
   * *request* limit, sized for a crowd: 120 a minute per address, shared across
   * every roll that address tries. 120 rather than 60 because the bucket no
   * longer splits by roll, and a venue uplink may carry two parties. The
   * brute-force limits are in `auth/pinLockout.ts`: five wrong PINs per
   * address per roll in fifteen minutes, and fifty per roll from all addresses
   * as the backstop.
   */
  pinAttempt: { max: 120, timeWindow: '1 minute', groupId: 'pin-attempt' },
  registration: { max: 10, timeWindow: '1 minute', groupId: 'device-registration' },
  /**
   * Roll join, keyed by device token rather than by address (`groupId` renamed
   * from `device-join-ip` to match). Four cameras on one venue uplink share an
   * address but not a credential, and this route is behind `requireDevice`, so
   * there is always a credential to charge it to.
   */
  deviceJoin: { max: 30, timeWindow: '1 minute', groupId: 'device-join' },
  /**
   * `POST /api/host/rolls`, unauthenticated, keyed by address. It was 60, and
   * each call with a `pin` takes a scrypt slot from the pool the guest PIN
   * route waits on. A person creates a roll once an event; 6 leaves room for
   * a retry. `HOST_CREATE_PER_MINUTE` overrides the number (the test suites
   * create rolls in loops and raise it in tests/setup-env.ts).
   */
  hostCreate: { max: 6, timeWindow: '1 minute', groupId: 'host-create' },
  /**
   * Roll creation from a camera, keyed by credential rather than by address:
   * four cameras on one venue uplink share an address but not a token.
   *
   * Deliberately 60 rather than the tighter ~10 a rig
   * needs in practice (a roll is started once an event, and a firmware retry that
   * lost its answer will try a handful of times). Two reasons. The property that
   * matters is that the endpoint is *bounded and charged to a credential* — it
   * had no limit at all, which made it the cheapest way to fill the `rolls`
   * table — and past that, the number is a guess about clients that also includes
   * a bench: the acceptance suite creates thirty rolls on one token in a few
   * seconds, and a limit that turns a legitimate test rig into 429s is a limit
   * somebody will disable rather than tune. 60 is still four orders of magnitude
   * below what an abuser wants from an unmetered endpoint.
   */
  deviceCreate: { max: 60, timeWindow: '1 minute', groupId: 'device-create' },
  /**
   * The camera's two reads — a capture's status and its roll list — keyed by
   * credential like every other device route. They were the last unmetered
   * device endpoints, and a status poll is exactly what firmware loops on.
   *
   * A budget of their own rather than `deviceUpload`'s: a capture is seventeen
   * upload calls, and a status poll sharing that budget would ration the uploads
   * by the polling. 120 is one poll every half second. (The counter is per route —
   * `@fastify/rate-limit` keys its Redis store by method and URL — so each of
   * the two reads gets the full 120; `groupId` names the budget, it does not
   * pool it.)
   */
  deviceRead: { max: 120, timeWindow: '1 minute', groupId: 'device-read' },
  /**
   * Clearing a roll, keyed by the host token. One UPDATE over every capture of
   * the roll plus an audit row per capture; a host does it once, maybe twice
   * when the first answer was lost. Five a minute is generous for a person and
   * a hard stop for a script holding a leaked token.
   */
  hostClear: { max: 5, timeWindow: '1 minute', groupId: 'host-clear' },
  /**
   * `PATCH /api/host/rolls/:rollId`, keyed by the host token.
   *
   * Metered because of one field. `pin` re-hashes with scrypt on **every** PATCH
   * that names it — deliberately, so a rotated PIN invalidates every cookie
   * issued under the old salt — and scrypt is priced to be expensive. The
   * verifier pool in `auth/pins.ts` bounds how many run at once, which means an
   * unmetered PATCH loop does not burn the box: it fills that pool, and the queue
   * behind it is shared with `POST /api/rolls/:slug/pin`, so a leaked host token
   * could stall every guest at the door of every roll on the instance.
   *
   * 30 a minute against a host who edits a title, sets a PIN and closes the roll
   * — three or four PATCHes an event, a handful more if they are fiddling. It is
   * two orders of magnitude below what makes the verifier pool a bottleneck.
   */
  hostPatch: { max: 30, timeWindow: '1 minute', groupId: 'host-patch' },
  /**
   * `POST /api/host/rolls/:rollId/regenerate-slug`, keyed by the host token.
   *
   * `hostClear`'s number, for `hostClear`'s reason: it is destructive to
   * everybody else. One call bumps `access_epoch`, which 404s every copy of the
   * old link and refuses every stamp issued under it — so a host who taps it
   * three times has cut their guests off three times and has three links to
   * re-share. A person does this once, twice if the first answer was lost. Five a
   * minute is generous for that and a hard stop for a loop.
   */
  hostRotateSlug: { max: 5, timeWindow: '1 minute', groupId: 'host-rotate-slug' },
  /**
   * `GET /api/host/rolls/:rollId/export/:jobId/content`, keyed by the host token.
   *
   * This is the only route in the API that streams gigabytes: a 300-capture
   * party is roughly four. It holds a socket to storage and a socket to the
   * client for the whole transfer, and nothing about a second concurrent request
   * for the same ZIP is useful — a browser's download manager fetches it once.
   *
   * Six a minute leaves room for the real retry story (a download that failed at
   * 80 % and is started again, a host who moved to a laptop) while making
   * "stream the same 4 GB two hundred times" impossible on one token. Note that
   * the budget bounds *requests*, not bytes: a single stream still runs to
   * completion, which is what a host asked for.
   */
  hostExportDownload: { max: 6, timeWindow: '1 minute', groupId: 'host-export-download' },
  /**
   * `GET /api/host/rolls/:rollId/export/estimate`, keyed by the host token.
   *
   * An aggregate over every ready asset of every live capture of the roll — a
   * scan that grows with the party, on a table that is being written to while it
   * runs. It is deliberately not part of the dashboard payload for exactly that
   * reason, and leaving it unmetered gave back the cost the separation avoided.
   *
   * 30 a minute: the dashboard shows "≈17 GB, 9,400 files" next to a button, so
   * it is read on load and on a manual refresh, not polled.
   */
  hostExportEstimate: { max: 30, timeWindow: '1 minute', groupId: 'host-export-estimate' },
  /**
   * Host reads and moderation taps. These routes had no limit at all, and each
   * costs at least one roll lookup before the token is even compared.
   */
  hostRead: { max: 240, timeWindow: '1 minute', groupId: 'host-read' },
  hostModerate: { max: 120, timeWindow: '1 minute', groupId: 'host-moderate' },
  /** Every accepted call re-queues a WebP and an MP4 render. */
  hostPlayback: { max: 20, timeWindow: '1 minute', groupId: 'host-playback' },
  /** Starts a ZIP of the whole roll. */
  hostExport: { max: 6, timeWindow: '1 minute', groupId: 'host-export' },
  /**
   * Three backend probes per call. By address; the container healthcheck and
   * an uptime monitor together stay far below this.
   */
  health: { max: 120, timeWindow: '1 minute', groupId: 'health' },
} as const;

/**
 * Host token hashes this process has already found in `rolls`. Saves the lookup
 * on every later request of a host session; a revoked token keeps its own
 * bucket for a minute, which buys it nothing.
 */
const KNOWN_HOST_TTL_MS = 60_000;
const KNOWN_HOST_MAX = 2_000;
const knownHostTokens = new Map<string, number>();

/**
 * Host and device token hashes the lookups below did not find: 30 s, 10 000
 * entries. Read by the limiter only; `requireDevice` and `requireHostToken`
 * still do their own lookup, so this never decides authentication.
 */
const unknownTokens = new TokenMissCache();

async function hostTokenKnown(request: FastifyRequest, tokenHash: string): Promise<boolean> {
  const now = Date.now();
  const until = knownHostTokens.get(tokenHash);
  if (until !== undefined && until > now) return true;
  if (unknownTokens.has(tokenHash, now)) return false;

  const [row] = await request.server.db
    .select({ id: rolls.id })
    .from(rolls)
    .where(eq(rolls.hostTokenHash, tokenHash))
    .limit(1);
  if (row === undefined) {
    unknownTokens.add(tokenHash, now);
    return false;
  }

  if (knownHostTokens.size >= KNOWN_HOST_MAX) knownHostTokens.clear();
  knownHostTokens.set(tokenHash, now + KNOWN_HOST_TTL_MS);
  return true;
}

/** Whether `devices` holds this token hash. A miss is remembered in `unknownTokens`. */
async function deviceTokenKnown(request: FastifyRequest, tokenHash: string): Promise<boolean> {
  if (unknownTokens.has(tokenHash)) return false;
  const row = await deviceRowFor(request, tokenHash);
  // Always true for a row selected by this hash; a cheap second check.
  if (row !== null && timingSafeHexEqual(row.tokenHash, tokenHash)) return true;
  unknownTokens.add(tokenHash);
  return false;
}

/** The bucket key for a request charged to its address: IPv4, or the IPv6 /64. */
function addressBucket(request: FastifyRequest): string {
  return `ip:${addressKey(request.ip)}`;
}

/**
 * Redis keys never contain a bearer credential, even though the limit is per
 * token.
 *
 * Per credential and not per address on purpose: behind a tunnel or a venue
 * uplink many clients share one egress address, and four cameras on one uplink
 * share an address but not a token.
 *
 * Only a token that exists gets its own bucket. This runs before
 * authentication, and it used to hash whatever bearer was presented: a caller
 * sending a random token per request never shared a bucket, so every limit
 * keyed here was a no-op for exactly the traffic it should stop. An unknown,
 * malformed or wrong-scope token is charged to the address instead.
 *
 * The device row is cached on the request (`deviceRowFor`), so `requireDevice`
 * does not look it up a second time.
 */
async function deviceKey(request: FastifyRequest): Promise<string> {
  const token = bearerToken(request.headers.authorization);
  if (token === null) return addressBucket(request);

  const presented = hashToken(token);
  const scope = tokenScope(token);
  if (scope === 'kdt') {
    if (await deviceTokenKnown(request, presented)) return `token:${presented}`;
  } else if (scope === 'hrt' && (await hostTokenKnown(request, presented))) {
    return `token:${presented}`;
  }
  return addressBucket(request);
}

/**
 * How many distinct guest ids one address may hold a private bucket for inside
 * a minute. The id past this number shares the address bucket.
 *
 * Ids are minted on demand, so without a ceiling each one was a fresh
 * allowance: N ids from one address multiplied every guest budget by N. A venue
 * with more phones than this behind one address degrades to sharing, which is
 * where it was before guest buckets existed.
 */
export const GUEST_BUCKETS_PER_IP = 128;

/** Keyed on `addressKey(ip)`: IPv4 as it is, IPv6 as its /64. */
export function guestBucketKey(ip: string): string {
  return `guest-buckets:${addressKey(ip)}`;
}

/** 1 when the id may use its own bucket this minute, 0 when the address is full. */
const ADMIT_GUEST_BUCKET = `
if redis.call('SISMEMBER', KEYS[1], ARGV[1]) == 1 then return 1 end
if redis.call('SCARD', KEYS[1]) >= tonumber(ARGV[2]) then return 0 end
redis.call('SADD', KEYS[1], ARGV[1])
if redis.call('TTL', KEYS[1]) < 0 then redis.call('EXPIRE', KEYS[1], 60) end
return 1`;

/**
 * The guest's own budget where there is one, the source address otherwise.
 *
 * The cookie id is the better key when it exists: it survives a phone moving
 * from Wi-Fi to cellular mid-gallery, and it stops one visitor on a shared
 * address spending everyone else's allowance. It is signed, so it cannot be
 * invented to buy a fresh bucket — an unsigned or forged value fails
 * `guestIdOf` and falls back to the address, which is the honest fallback:
 * a guest with no cookie has offered nothing to meter but where it came from.
 *
 * Deliberately does NOT mint an id. `ensureGuestId` writes a cookie, and a rate
 * limiter is not a thing that should be handing out browser state — most guests
 * therefore key on their address until they react to something, which is the
 * same behaviour as before this existed.
 */
async function guestKey(request: FastifyRequest): Promise<string> {
  // `@fastify/cookie` decorates `cookies` with null and fills it from its own
  // onRequest hook, so this reads null rather than a jar if the plugin order in
  // `buildServer` ever puts the limiter's hook first. Falling back to the
  // address is the right answer to that, and a great deal better than a
  // TypeError inside a rate limiter — which would 500 every metered route.
  const guestId = request.cookies === null ? null : guestIdOf(request);
  if (guestId === null) return addressBucket(request);

  const admitted = await request.server.redis.eval(
    ADMIT_GUEST_BUCKET,
    1,
    guestBucketKey(request.ip),
    guestId,
    String(GUEST_BUCKETS_PER_IP),
  );
  return Number(admitted) === 1 ? `guest:${guestId}` : addressBucket(request);
}

/**
 * What a bearer that is *not* a registered device gets on the upload routes:
 * the old 60 a minute, unchanged.
 *
 * The raised allowance belongs to a valid KINO camera, so it cannot be handed
 * out before the credential has been checked. `deviceKey` keys on the token
 * hash, which is the right key — but it hashes whatever bearer is presented,
 * including a made-up one, so on its own it would give every invented token a
 * fresh 120. Every request metered here is about to be refused by
 * `requireDevice` anyway; 60 is only what bounds the cost of refusing it.
 */
export const UNTRUSTED_DEVICE_UPLOAD_MAX = 60;

/**
 * The upload allowance for this request: 120 for a camera the `devices` table
 * knows, 60 for anything else.
 *
 * Decided here rather than after authentication because the limiter runs on
 * `onRequest`, before the body is parsed — which is the whole point of it on the
 * part route, where a body is 5 MiB. Moving the limiter to `preHandler` so it
 * could read `request.device` would mean buffering those 5 MiB for a request
 * that is about to be refused.
 *
 * The cost is one indexed single-row lookup on `devices.token_hash`, the same
 * one `requireDevice` is about to do; on a table with one row per camera that is
 * cheaper than the Redis round trip beside it. Tokens whose prefix is not `kdt`
 * are answered without touching the database at all, and so is a hash that
 * missed in the last 30 s (`unknownTokens`).
 */
async function deviceUploadMax(request: FastifyRequest): Promise<number> {
  const token = bearerToken(request.headers.authorization);
  if (token === null || tokenScope(token) !== 'kdt') return UNTRUSTED_DEVICE_UPLOAD_MAX;

  return (await deviceTokenKnown(request, hashToken(token)))
    ? RATE_LIMITS.deviceUpload.max
    : UNTRUSTED_DEVICE_UPLOAD_MAX;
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
    })
    .from(devices)
    .where(eq(devices.tokenHash, tokenHash))
    .limit(1);

  request.deviceRow = row ?? null;
  return request.deviceRow;
}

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
