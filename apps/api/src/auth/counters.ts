import type { Redis } from 'ioredis';

/**
 * INCR with a TTL, in one script.
 *
 * INCR then EXPIRE as two commands leaves a counter with no TTL when the
 * process dies or Redis errors between them, and every lock built on such a
 * counter then never opens again. The script also re-arms a key that already
 * lost its TTL that way (TTL -1), so a stuck counter heals on its next hit.
 *
 * The window is fixed from the first increment, not sliding.
 */
const INCR_WITH_TTL = `
local n = redis.call('INCR', KEYS[1])
if n == 1 or redis.call('TTL', KEYS[1]) == -1 then
  redis.call('EXPIRE', KEYS[1], ARGV[1])
end
return n`;

export async function incrWithTtl(redis: Redis, key: string, ttlSeconds: number): Promise<number> {
  return Number(await redis.eval(INCR_WITH_TTL, 1, key, String(ttlSeconds)));
}
