import { eq } from 'drizzle-orm';
import type { FastifyInstance } from 'fastify';
import type { PublicRollRow } from '../auth/plugins';
import { devices } from '../db/schema';
import { countRollViewers } from '../events/viewers';
import { convergeWarning } from '../routes/errors';
import { rollCaptureCounts } from '../uploads/uploads';
import { hostRollView, readRollCameras, type HostRollView } from './rolls';

/**
 * The dashboard payload: the roll, its capture counts, its live guest count and
 * the cameras on it.
 *
 * One function for both routes so the GET and the PATCH cannot answer with
 * different shapes — a host UI that re-renders from a PATCH response would
 * otherwise lose whichever number the PATCH forgot.
 *
 * The reads run concurrently: they hit different servers, or at worst different
 * tables, and none depends on another — serialising them would make every
 * dashboard render cost the sum of four round trips instead of the largest one.
 *
 * A Redis failure reports **0 guests** rather than failing the dashboard, and
 * that is an honest degradation rather than a convenient one: the viewer set is
 * maintained only by live SSE connections, which need the same Redis, so if it
 * is unreachable there are no guests connected to count. `/api/healthz` is where
 * the outage itself is visible.
 */
export async function dashboard(app: FastifyInstance, roll: PublicRollRow): Promise<HostRollView> {
  const [counts, guests, deviceSerial, cameras] = await Promise.all([
    rollCaptureCounts(app.db, roll.id, convergeWarning(app)),
    countRollViewers(app.redis, roll.id).catch((err: unknown) => {
      app.log.warn({ err, rollId: roll.id }, 'guest count unavailable; reporting zero');
      return 0;
    }),
    roll.createdByDeviceId === null
      ? Promise.resolve(null)
      : app.db
          .select({ serial: devices.serial })
          .from(devices)
          .where(eq(devices.id, roll.createdByDeviceId))
          .limit(1)
          .then(([device]) => device?.serial ?? null),
    readRollCameras(app.db, roll.id),
  ]);
  return hostRollView(app.config, roll, counts, guests, deviceSerial, cameras);
}
