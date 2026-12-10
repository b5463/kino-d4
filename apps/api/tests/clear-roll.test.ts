import { randomBytes } from 'node:crypto';
import { afterAll, beforeAll, describe, expect, it } from 'vitest';
import { eq, sql } from 'drizzle-orm';
import type { FastifyInstance } from 'fastify';
import { buildServer } from '../src/server';
import { loadConfig } from '../src/config';
import * as schema from '../src/db/schema';

/**
 * Clearing a big roll (#283 audit finding 20). One audit row per capture went
 * into one INSERT, five binds each, and past about 13,000 captures that broke
 * PostgreSQL's 65,535-bind limit: the clear failed every time.
 */
const RUN = randomBytes(4).toString('hex');
const app: FastifyInstance = buildServer({ ...loadConfig(), LOG_LEVEL: 'silent' });
const SERIAL = `KD4-CLEAR-${RUN}`;
const CAPTURES = 14_000;

let deviceId = '';
let roll: { rollId: string; hostToken: string };

beforeAll(async () => {
  await app.ready();
  const registered = await app.inject({
    method: 'POST',
    url: '/api/studio/devices/register',
    headers: { authorization: `Bearer ${app.config.PROVISIONING_TOKEN}` },
    payload: { serial: SERIAL, product: 'KINO D4', hardwareRevision: 'v1' },
  });
  expect(registered.statusCode).toBe(200);
  const device = registered.json<{ deviceId: string; deviceToken: string }>();
  deviceId = device.deviceId;

  const created = await app.inject({
    method: 'POST',
    url: '/api/device/rolls',
    headers: { authorization: `Bearer ${device.deviceToken}` },
    payload: { title: `Clear ${RUN}` },
  });
  expect(created.statusCode).toBe(201);
  roll = created.json();

  await app.db.execute(sql`
    insert into captures (id, capture_uuid, roll_id, device_id, mode, captured_at,
                          frame_count, resolution, status, visible)
    select 'cap_clear_' || ${RUN} || '_' || n, gen_random_uuid()::text, ${roll.rollId},
           ${deviceId}, 'single', now(), 1, '1600x1200', 'ready', true
      from generate_series(1, ${CAPTURES}) as n`);
}, 120_000);

afterAll(async () => {
  await app.db.delete(schema.auditEvents).where(eq(schema.auditEvents.rollId, roll.rollId));
  await app.db.delete(schema.captures).where(eq(schema.captures.rollId, roll.rollId));
  await app.db.delete(schema.rollDevices).where(eq(schema.rollDevices.rollId, roll.rollId));
  await app.db.delete(schema.rolls).where(eq(schema.rolls.id, roll.rollId));
  await app.db.delete(schema.devices).where(eq(schema.devices.id, deviceId));
  await app.close();
}, 120_000);

describe('POST /api/host/rolls/:rollId/clear on a big roll', () => {
  it(`trashes ${CAPTURES} captures with one audit row each`, async () => {
    const res = await app.inject({
      method: 'POST',
      url: `/api/host/rolls/${roll.rollId}/clear`,
      headers: { authorization: `Bearer ${roll.hostToken}` },
    });
    expect(res.statusCode).toBe(200);
    expect(res.json()).toEqual({ cleared: CAPTURES });

    const [counted] = await app.db.execute<{ deleted: number; cleared: number }>(sql`
      select count(*) filter (where action = 'capture.deleted')::int as deleted,
             count(*) filter (where action = 'roll.cleared')::int as cleared
        from audit_events where roll_id = ${roll.rollId}`);
    expect(counted).toEqual({ deleted: CAPTURES, cleared: 1 });
  }, 120_000);
});
