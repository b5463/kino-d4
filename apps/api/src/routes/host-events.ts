import { PassThrough } from 'node:stream';
import { hostReadRateLimit } from '../plugins/rateLimits';
import type { FastifyPluginAsync } from 'fastify';
import { rollOf } from '../auth/plugins';
import { openRollEventFeed } from '../events/feed';
import { readRollHistory } from '../events/publish';
import { frameOf, requestedLastEventId } from '../events/streams';
import { fail } from './errors';
import { boundedWrite, SSE_HEARTBEAT_MS, SSE_RETRY_MS } from './guest-events';

/**
 * A bearer-authenticated copy of the Roll event stream for the host dashboard.
 *
 * The guest stream cannot be used here: once a host enables a PIN, it requires
 * a guest cookie the host dashboard neither owns nor should synthesize. This
 * route resolves the same durable Redis stream through the host token, without
 * registering the dashboard as a guest viewer.
 *
 * Everything else about the transport is the guest route's, imported rather than
 * restated: the retry interval, the heartbeat period, and — since it was missing
 * here — `boundedWrite`, which caps how much unread data one connection may
 * accumulate. A dashboard left open on a socket that has stopped draining was
 * otherwise an unbounded buffer in this process, with no `Last-Event-ID` recovery
 * ever firing because nothing ended the response.
 */
export const hostEventRoutes: FastifyPluginAsync = async (app) => {
  const openConnections = new Set<() => void>();
  const endAll = (): void => {
    for (const close of [...openConnections]) close();
  };

  const stopWatchingConnection = app.rollEvents.onConnectionLost(endAll);
  app.addHook('onClose', async () => {
    stopWatchingConnection();
    endAll();
  });

  app.get(
    '/api/host/rolls/:rollId/events',
    { preHandler: app.requireHost('rollId'), config: hostReadRateLimit },
    async (request, reply) => {
      const roll = rollOf(request);
      const lastEventId = requestedLastEventId(request);
      if (lastEventId === 'invalid') {
        return fail(
          reply,
          400,
          'INVALID_LAST_EVENT_ID',
          'Last-Event-ID must be a Redis stream entry id (<ms>-<seq>)',
        );
      }

      const stream = new PassThrough();
      let release: (() => Promise<void>) | null = null;
      let heartbeat: NodeJS.Timeout | null = null;
      let closed = false;
      let releaseSlot: (() => void) | null = null;

      /** Ends this connection. Named before `write` so the cap can call it. */
      const cleanup = (): void => {
        if (closed) return;
        closed = true;
        openConnections.delete(cleanup);
        releaseSlot?.();
        releaseSlot = null;
        if (heartbeat !== null) clearInterval(heartbeat);
        const stop = release;
        release = null;
        if (stop !== null) void stop().catch(() => {});
        stream.end();
      };

      const write = (chunk: string): void => {
        if (closed) return;
        boundedWrite(stream, chunk, () => {
          app.log.warn({ rollId: roll.id }, 'dropping a host SSE client that stopped reading');
          cleanup();
          // See guest-events.ts: the socket has to go too.
          reply.raw.destroy();
        });
      };

      releaseSlot = app.sseStreams.admit({
        ip: request.ip,
        rollId: roll.id,
        audience: 'host',
        close: cleanup,
      });
      if (releaseSlot === null) {
        reply.header('retry-after', '30');
        return fail(reply, 429, 'TOO_MANY_STREAMS', 'too many open event streams; retry later');
      }

      openConnections.add(cleanup);
      reply.raw.on('close', cleanup);
      stream.on('error', cleanup);

      try {
        release = await openRollEventFeed({
          bus: app.rollEvents,
          rollId: roll.id,
          lastEventId,
          readHistory: (afterId) => readRollHistory(app.redis, roll.id, afterId),
          deliver: (delivery) => write(frameOf(delivery)),
        });
        if (closed) await release();
      } catch (err) {
        cleanup();
        throw err;
      }

      if (!closed) heartbeat = setInterval(() => write(': heartbeat\n\n'), SSE_HEARTBEAT_MS);
      write(`retry: ${SSE_RETRY_MS}\n\n`);

      reply.header('content-type', 'text/event-stream; charset=utf-8');
      reply.header('cache-control', 'no-cache, no-store, no-transform');
      reply.header('connection', 'keep-alive');
      reply.header('x-accel-buffering', 'no');
      return reply.send(stream);
    },
  );
};
