/** The number behind every route limit, and why it is that number. */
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
   * `POST /api/device/pairing`, unauthenticated, keyed by address. Each call
   * writes a `device_pairings` row and deletes the serial's earlier ones, so an
   * unmetered caller could both fill the table and keep cancelling a real
   * camera's pairing. A camera starts one pairing per setup; 6 leaves room for
   * a code that expired on the screen and a few retries.
   */
  pairingStart: { max: 6, timeWindow: '1 minute', groupId: 'pairing-start' },
  /**
   * `POST /api/device/pairing/claim`, unauthenticated, keyed by address. The
   * camera polls it every 3 s while the code is on its screen: 20 a minute.
   * 40 carries two cameras pairing behind one uplink. A caller without the
   * poll token gets 404 on every one of them; the token is 256 bits, so the
   * budget bounds database reads, not guessing.
   */
  pairingClaim: { max: 40, timeWindow: '1 minute', groupId: 'pairing-claim' },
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
