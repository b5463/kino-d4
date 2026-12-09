import fp from 'fastify-plugin';
import { createProcessingQueue, type ProcessingQueue } from '../queue/producer';

declare module 'fastify' {
  interface FastifyInstance {
    /**
     * The process's one BullMQ producer, opened on first use. Five route
     * plugins and the metrics scrape each used to open their own, so one API
     * process held five producer connections to Redis.
     */
    processingQueue(): ProcessingQueue;
  }
}

/**
 * Lazy on purpose: most of this API never queues anything, and `new Queue`
 * connects the moment it is built. Building the server, which every test suite
 * does, must not cost a connection to a service that suite may not need.
 */
export const queuePlugin = fp(
  async (app) => {
    let queue: ProcessingQueue | null = null;
    app.decorate('processingQueue', (): ProcessingQueue => {
      queue ??= createProcessingQueue(app.config);
      return queue;
    });
    app.addHook('onClose', async () => {
      if (queue !== null) await queue.close();
    });
  },
  { name: 'kino-queue' },
);
