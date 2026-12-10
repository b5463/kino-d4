/**
 * Token hashes a lookup did not find, remembered for a short time.
 *
 * The rate limiter resolves a bearer before authentication. Without this, a
 * bogus token repeated in a loop costs one database lookup per request, 429 or
 * not. A token is minted by the server and unknown to everyone until then, so
 * a hash that missed cannot become valid inside the TTL.
 *
 * Bounded: at `maxEntries` the oldest entry goes. This does not help against a
 * new random token on every request; each of those is still one lookup.
 */
export class TokenMissCache {
  /** Hash -> expiry (ms). Insertion order is age order: entries are re-inserted on refresh. */
  private readonly until = new Map<string, number>();

  constructor(
    private readonly ttlMs = 30_000,
    private readonly maxEntries = 10_000,
  ) {}

  get size(): number {
    return this.until.size;
  }

  has(tokenHash: string, now = Date.now()): boolean {
    const until = this.until.get(tokenHash);
    if (until === undefined) return false;
    if (until > now) return true;
    this.until.delete(tokenHash);
    return false;
  }

  add(tokenHash: string, now = Date.now()): void {
    this.until.delete(tokenHash);
    if (this.until.size >= this.maxEntries) {
      const oldest = this.until.keys().next();
      if (oldest.done !== true) this.until.delete(oldest.value);
    }
    this.until.set(tokenHash, now + this.ttlMs);
  }
}
