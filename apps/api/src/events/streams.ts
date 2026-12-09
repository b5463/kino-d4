import type { FastifyRequest } from 'fastify';
import { isStreamId, type RollEventDelivery } from './publish';
import { addressKey } from '../net/addressKey';

/**
 * What the guest and host SSE routes share: the wire frame, the resume id, and
 * the count of streams this process is holding.
 */

/** One event as an SSE frame. */
export function frameOf(delivery: RollEventDelivery): string {
  return [
    `id: ${delivery.id}`,
    `event: ${delivery.event.type}`,
    `data: ${JSON.stringify(delivery.event)}`,
    '',
    '',
  ].join('\n');
}

/** `Last-Event-ID`, or `?lastEventId=` for a client that cannot set the header. */
export function requestedLastEventId(request: FastifyRequest): string | null | 'invalid' {
  const header = request.headers['last-event-id'];
  const query: unknown = request.query;
  const fromQuery =
    typeof query === 'object' && query !== null
      ? (query as Record<string, unknown>)['lastEventId']
      : undefined;

  const raw =
    typeof header === 'string'
      ? header
      : Array.isArray(header)
        ? header[0]
        : typeof fromQuery === 'string'
          ? fromQuery
          : undefined;

  if (raw === undefined || raw.trim() === '') return null;
  return isStreamId(raw) ? raw : 'invalid';
}

/**
 * Open guest streams per address (IPv4 address or IPv6 /64, see `addressKey`).
 *
 * It was 200, and twenty addresses could then fill the process cap for
 * everyone; at 40 it takes a hundred. A venue is one address: a 60-guest party
 * behind one NAT gets 40 live streams and the other 20 get 429
 * TOO_MANY_STREAMS. roll-web then retries with a backoff of up to 30 s and
 * refetches the head of the feed on every retry (`useRollEvents`), so those
 * guests poll and miss nothing.
 */
export const MAX_STREAMS_PER_IP = 40;
/**
 * Open host streams per address, counted apart from guests: a host is one
 * person with a few tabs, and a guest crowd must not use up the host's slots.
 */
export const MAX_HOST_STREAMS_PER_IP = 20;
/** Open streams in this process. Each holds a socket, a PassThrough and a timer. */
export const MAX_STREAMS_PER_PROCESS = 4_000;
/** One roll may hold at most this fraction of the process cap: 1 / 4. */
export const ROLL_SHARE_OF_PROCESS = 4;
/** Open streams on one roll, guests and hosts together. */
export const MAX_STREAMS_PER_ROLL = MAX_STREAMS_PER_PROCESS / ROLL_SHARE_OF_PROCESS;

export interface StreamLimits {
  /** Guest streams per address. */
  perIp: number;
  /** Host streams per address. Defaults to `MAX_HOST_STREAMS_PER_IP`. */
  perHostIp?: number;
  /** Clamped to a quarter of `perProcess`, so no roll can crowd out the others. */
  perRoll: number;
  perProcess: number;
}

interface OpenStream {
  ip: string;
  rollId: string;
  audience: 'guest' | 'host';
  close: () => void;
}

/**
 * Counts open SSE streams and refuses one past a ceiling.
 *
 * The rate limit meters how fast streams are *opened* (300 a minute per guest
 * key) and nothing bounded how many stay open, so one address could hold
 * thousands. In-process on purpose: a stream is a socket in this process, and
 * the count that matters is the one this process pays for.
 */
export class StreamRegistry {
  private readonly streams = new Set<OpenStream>();
  /** Keyed `<audience>:<addressKey(ip)>`, so guests and hosts have separate per-address caps. */
  private readonly byIp = new Map<string, number>();
  private readonly byRoll = new Map<string, number>();
  private readonly perRoll: number;

  constructor(
    private readonly limits: StreamLimits = {
      perIp: MAX_STREAMS_PER_IP,
      perHostIp: MAX_HOST_STREAMS_PER_IP,
      perRoll: MAX_STREAMS_PER_ROLL,
      perProcess: MAX_STREAMS_PER_PROCESS,
    },
  ) {
    this.perRoll = Math.min(limits.perRoll, Math.floor(limits.perProcess / ROLL_SHARE_OF_PROCESS));
  }

  get size(): number {
    return this.streams.size;
  }

  /**
   * Registers a stream, or returns null when a ceiling is reached. The returned
   * function releases the slot; calling it twice is harmless.
   */
  admit(stream: OpenStream): (() => void) | null {
    const ipKey = `${stream.audience}:${addressKey(stream.ip)}`;
    const perIp =
      stream.audience === 'host'
        ? (this.limits.perHostIp ?? MAX_HOST_STREAMS_PER_IP)
        : this.limits.perIp;
    if (
      this.streams.size >= this.limits.perProcess ||
      (this.byIp.get(ipKey) ?? 0) >= perIp ||
      (this.byRoll.get(stream.rollId) ?? 0) >= this.perRoll
    ) {
      return null;
    }

    this.streams.add(stream);
    bump(this.byIp, ipKey, 1);
    bump(this.byRoll, stream.rollId, 1);
    return () => {
      if (!this.streams.delete(stream)) return;
      bump(this.byIp, ipKey, -1);
      bump(this.byRoll, stream.rollId, -1);
    };
  }

  /**
   * Ends every guest stream of a roll. Called when the host regenerates the
   * slug or changes the PIN: a stream opened under the old link must not keep
   * delivering the roll's events to someone the host just cut off. The client
   * reconnects and meets the gate again.
   */
  closeGuestStreams(rollId: string): number {
    return this.closeStreams(rollId, 'guest');
  }

  /** Ends every host stream of a roll. Called when the host link is replaced. */
  closeHostStreams(rollId: string): number {
    return this.closeStreams(rollId, 'host');
  }

  private closeStreams(rollId: string, audience: OpenStream['audience']): number {
    let ended = 0;
    for (const stream of [...this.streams]) {
      if (stream.rollId !== rollId || stream.audience !== audience) continue;
      stream.close();
      ended += 1;
    }
    return ended;
  }
}

function bump(counts: Map<string, number>, key: string, by: number): void {
  const next = (counts.get(key) ?? 0) + by;
  if (next <= 0) counts.delete(key);
  else counts.set(key, next);
}
