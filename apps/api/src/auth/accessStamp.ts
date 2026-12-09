import '@fastify/cookie';
import type { FastifyReply, FastifyRequest } from 'fastify';
import { PIN_COOKIE_MAX_AGE_SECONDS } from './pinCookie';

/* ------------------------------------------------------- the access stamp -- */

/**
 * The second cookie, and the one that makes "regenerate guest slug" mean
 * something to an **asset**.
 *
 * Rotating the slug takes the old link out of service, but `GET
 * /api/assets/:assetId/content` is addressed by asset id and derives the roll
 * from the asset — so every id the leaked link already handed out would keep
 * working. This cookie carries each roll's `access_epoch`; regenerating a slug
 * bumps that number, which invalidates every stamp issued under the old link in
 * exactly the way a new PIN invalidates every PIN cookie.
 *
 * ## ONE cookie for every roll, not one cookie per roll
 *
 * It used to be `kino_roll_<rollId>`, path `/`, thirty days — a *new cookie per
 * roll a phone had ever opened*. Each one is a 30-character name and a signed
 * 32-hex value, so around 130 bytes on the wire, and path `/` means every
 * request carries all of them: not just the API calls, but every asset tile in
 * the gallery. A phone that had been to a dozen parties sent 1.5 kB of dead
 * stamps with each of the hundreds of tile requests one gallery screen makes,
 * and a phone that had been to fifty tipped the request over the header limit
 * and got a **431** — the roll simply stopped loading, permanently, with nothing
 * a guest could do about it and nothing on the server to explain it.
 *
 * So the epochs are folded into one cookie: `<rollId>:<epoch>` pairs, newest
 * first, capped at `MAX_STAMPED_ROLLS`. The size is now bounded by that cap
 * rather than by how many parties the phone's owner has been to, and it cannot
 * grow past it however long the browser keeps the cookie.
 *
 * ## What replaced the fingerprint, and why the security property is unchanged
 *
 * The old value was a truncated sha256 of `<rollId>:<epoch>`; this one is the
 * pair itself. Nothing is lost, because the fingerprint was never what made the
 * stamp unforgeable — the **signature** is, and `@fastify/cookie` signs this
 * cookie exactly as it signed that one. An epoch is not a secret either: it is a
 * small counter a guest could guess in one try. What the guest cannot do is
 * produce a signed cookie saying so, and that is the whole of the control.
 *
 * The check is therefore still "is the stamp this request carries the epoch the
 * roll is on now", and a stale or missing stamp is refused exactly as before.
 */
const ACCESS_COOKIE = 'kino_rolls';

/** The legacy per-roll cookie name, cleared on sight. See `stampRollAccess`. */
const LEGACY_ACCESS_PREFIX = 'kino_roll_';

/**
 * How many rolls one phone's stamp remembers: sixteen.
 *
 * The cookie is around 45 bytes per entry, so sixteen is roughly 750 bytes —
 * comfortably inside every browser's 4 kB per-cookie limit with the signature
 * on top, and small enough to ride along on an asset tile without being the
 * reason a request is large.
 *
 * Sixteen rather than four because eviction has a real cost: a guest whose
 * stamp for a roll has been dropped and who then fetches an asset of that roll
 * without loading its page again is refused, and their fix is to open the roll
 * link once more. Sixteen live rolls is far past what any one phone has open at
 * a time, and the ones it forgets first are the ones it has not opened for
 * longest.
 */
const MAX_STAMPED_ROLLS = 16;

/** `<rollId>:<epoch>` pairs, `~`-separated — neither character occurs in an id. */
const ENTRY_SEPARATOR = '~';
const FIELD_SEPARATOR = ':';

/** The stamps a request carries, newest first, or empty when there are none. */
function readStamps(request: FastifyRequest): { rollId: string; epoch: number }[] {
  const raw = request.cookies[ACCESS_COOKIE];
  if (raw === undefined) return [];

  const unsigned = request.unsignCookie(raw);
  if (!unsigned.valid || unsigned.value === null) return [];

  const stamps: { rollId: string; epoch: number }[] = [];
  for (const entry of unsigned.value.split(ENTRY_SEPARATOR)) {
    const cut = entry.lastIndexOf(FIELD_SEPARATOR);
    if (cut <= 0) continue;
    const epoch = Number(entry.slice(cut + 1));
    // A malformed entry is dropped rather than failing the whole cookie: one
    // bad pair must not cost a guest the stamps beside it.
    if (!Number.isSafeInteger(epoch) || epoch < 0) continue;
    stamps.push({ rollId: entry.slice(0, cut), epoch });
  }
  return stamps;
}

/**
 * Hands the current stamp to a guest that has just resolved the roll through
 * its slug.
 *
 * Holding the current slug **is** the grant: that is the whole of guest
 * authorization for an unlisted roll (plus the PIN where there is one), and this
 * only writes down which generation of the link was used. Set on every guest
 * roll read rather than only when the epoch is non-zero, so a guest who was
 * browsing before the first revocation is holding a stale stamp afterwards
 * rather than no stamp at all.
 *
 * This roll goes to the front and its previous entry is dropped, so re-opening a
 * roll refreshes both its epoch and its place in the eviction order.
 */
export function stampRollAccess(
  request: FastifyRequest,
  reply: FastifyReply,
  roll: { id: string; accessEpoch: number },
): void {
  const kept = readStamps(request)
    .filter((stamp) => stamp.rollId !== roll.id)
    .slice(0, MAX_STAMPED_ROLLS - 1);
  const value = [{ rollId: roll.id, epoch: roll.accessEpoch }, ...kept]
    .map((stamp) => `${stamp.rollId}${FIELD_SEPARATOR}${String(stamp.epoch)}`)
    .join(ENTRY_SEPARATOR);

  reply.setCookie(ACCESS_COOKIE, value, {
    signed: true,
    httpOnly: true,
    sameSite: 'lax',
    // `/`, not `/api/rolls/`: the asset route this stamp exists for lives
    // outside the slug space, which is the whole reason it needs a cookie.
    path: '/',
    secure: 'auto',
    maxAge: PIN_COOKIE_MAX_AGE_SECONDS,
  });

  /**
   * Expire whatever per-roll cookies this phone is still carrying.
   *
   * Without this a browser that already holds forty of them keeps sending them
   * for the rest of their thirty days, so the fix would only help phones that
   * have never opened a roll — i.e. not the ones with the problem. The names are
   * read off this request, so it clears exactly what is there and nothing else,
   * and the path has to match the one they were set with or the browser ignores
   * the deletion.
   */
  for (const name of Object.keys(request.cookies)) {
    if (name.startsWith(LEGACY_ACCESS_PREFIX)) reply.clearCookie(name, { path: '/' });
  }
}

/**
 * "Has this guest been let in since the link was last revoked?"
 *
 * ### Enforced only once a roll has actually been revoked
 *
 * `accessEpoch === 0` means the host has never regenerated the slug, and such a
 * roll answers exactly as it did before this cookie existed — no stamp needed.
 * That is not laziness, it is the only way to add the control without breaking
 * every client that fetches an asset it was told about: a `<img src>` for a
 * cross-site API origin sends no `SameSite=Lax` cookie at all, so requiring the
 * stamp everywhere would blank the gallery for any deployment whose web app and
 * API are not the same site (every dev bench, where roll-web runs on its own
 * localhost port).
 *
 * The consequence is stated rather than hidden: until a host presses regenerate,
 * a leaked asset id is still readable by anyone holding it, exactly as before.
 * Once they do, both a stale stamp and a missing one are refused — which is the
 * moment the host asked for. A deployment that serves the web app and the API
 * from one site (production behind Caddy) gets a working gallery through the new
 * link; one that does not needs the roll re-opened from a first-party page, and
 * has no other way to carry the stamp.
 */
export function guestHasRollAccess(
  request: FastifyRequest,
  roll: { id: string; accessEpoch: number },
): boolean {
  if (roll.accessEpoch === 0) return true;

  // A plain equality, not a constant-time one: the cookie's signature is what
  // makes the stamp unforgeable, and an epoch is a small public counter — there
  // is no secret here for a timing difference to leak.
  return readStamps(request).some(
    (stamp) => stamp.rollId === roll.id && stamp.epoch === roll.accessEpoch,
  );
}
