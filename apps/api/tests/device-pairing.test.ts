import { randomBytes } from "node:crypto";
import { afterAll, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { and, eq, inArray } from "drizzle-orm";
import type { FastifyInstance, LightMyRequestResponse } from "fastify";
import { buildServer } from "../src/server";
import { loadConfig } from "../src/config";
import { hashToken } from "../src/auth/tokens";
import * as schema from "../src/db/schema";

/**
 * Pairing a camera with a code (#312): start, approve, claim. Real database
 * and Redis, like auth.test.ts; needs migration 0018.
 *
 * Everything written is namespaced by a per-run id and removed in `afterAll`.
 */
const RUN = randomBytes(4).toString("hex");
const serialOf = (tag: string): string => `KD4-PAIR-${RUN}-${tag}`;
const TAGS = [
  "A",
  "B",
  "C",
  "D",
  "E",
  "F",
  "G",
  "H",
  "I",
  "J",
  "K",
  "M",
  "N",
] as const;
const SERIALS = TAGS.map(serialOf);

const app: FastifyInstance = buildServer({
  ...loadConfig(),
  LOG_LEVEL: "silent",
});
/** Production's registration mode, and a base URL with a trailing slash. */
const strictApp: FastifyInstance = buildServer({
  ...loadConfig(),
  DEVICE_REGISTRATION_MODE: "first-write-wins",
  PUBLIC_BASE_URL: "https://roll.example.test/",
  LOG_LEVEL: "silent",
});

interface Started {
  pairingId: string;
  code: string;
  pollToken: string;
  verifyUrl: string;
  expiresInS: number;
  intervalS: number;
}
interface Claimed {
  deviceId: string;
  deviceToken: string;
}

const bearer = (token: string): Record<string, string> => ({
  authorization: `Bearer ${token}`,
});
const provisioning = (instance: FastifyInstance): Record<string, string> =>
  bearer(instance.config.PROVISIONING_TOKEN);
const fields = (serial: string): Record<string, string> => ({
  serial,
  product: "KINO D4",
  hardwareRevision: "v1",
});

async function start(
  instance: FastifyInstance,
  serial: string,
): Promise<Started> {
  const res = await instance.inject({
    method: "POST",
    url: "/api/device/pairing",
    payload: fields(serial),
  });
  expect(res.statusCode).toBe(200);
  return res.json<Started>();
}

const approve = (
  instance: FastifyInstance,
  code: string,
  /** `null` sends no Authorization header at all. */
  headers: Record<string, string> | null = provisioning(instance),
): Promise<LightMyRequestResponse> =>
  instance.inject({
    method: "POST",
    url: "/api/studio/devices/pairing/approve",
    ...(headers === null ? {} : { headers }),
    payload: { code },
  });

const claim = (
  instance: FastifyInstance,
  pairingId: string,
  pollToken: string,
): Promise<LightMyRequestResponse> =>
  instance.inject({
    method: "POST",
    url: "/api/device/pairing/claim",
    payload: { pairingId, pollToken },
  });

const registerDirect = (
  instance: FastifyInstance,
  serial: string,
): Promise<LightMyRequestResponse> =>
  instance.inject({
    method: "POST",
    url: "/api/studio/devices/register",
    headers: provisioning(instance),
    payload: fields(serial),
  });

/** A device route that needs nothing but a live token. */
const deviceCall = (
  instance: FastifyInstance,
  token: string,
): Promise<LightMyRequestResponse> =>
  instance.inject({
    method: "GET",
    url: "/api/device/rolls/current",
    headers: bearer(token),
  });

async function pairingRow(id: string) {
  const [row] = await app.db
    .select()
    .from(schema.devicePairings)
    .where(eq(schema.devicePairings.id, id));
  return row;
}

async function deviceRow(serial: string) {
  const [row] = await app.db
    .select()
    .from(schema.devices)
    .where(eq(schema.devices.serial, serial));
  return row;
}

const expire = (id: string): Promise<unknown> =>
  app.db
    .update(schema.devicePairings)
    .set({ expiresAt: new Date(Date.now() - 1_000) })
    .where(eq(schema.devicePairings.id, id));

/**
 * Start is 6 a minute per address and every test here is 127.0.0.1. The
 * namespace carries this server's own uuid, so the wildcard reaches no other
 * suite's counters.
 */
async function resetLimits(instance: FastifyInstance): Promise<void> {
  const keys = await instance.redis.keys(`${instance.rateLimitNameSpace}*`);
  if (keys.length > 0) await instance.redis.del(...keys);
}

beforeAll(async () => {
  await Promise.all([app.ready(), strictApp.ready()]);
}, 60_000);

beforeEach(async () => {
  await Promise.all([resetLimits(app), resetLimits(strictApp)]);
});

afterAll(async () => {
  await app.db
    .delete(schema.devicePairings)
    .where(inArray(schema.devicePairings.serial, SERIALS));
  await app.db
    .delete(schema.auditEvents)
    .where(
      and(
        eq(schema.auditEvents.action, "device.pairing-approved"),
        inArray(schema.auditEvents.target, SERIALS),
      ),
    );
  await app.db
    .delete(schema.devices)
    .where(inArray(schema.devices.serial, SERIALS));
  await Promise.all([app.close(), strictApp.close()]);
}, 60_000);

describe("POST /api/device/pairing", () => {
  it("answers a code, a poll token and a verify URL, and registers nothing", async () => {
    const serial = serialOf("A");
    const started = await start(app, serial);

    expect(Object.keys(started).sort()).toEqual(
      [
        "code",
        "expiresInS",
        "intervalS",
        "pairingId",
        "pollToken",
        "verifyUrl",
      ].sort(),
    );
    expect(started.pairingId).toMatch(/^pair_/);
    expect(started.code).toMatch(/^[ABCDEFGHJKLMNPQRSTUVWXYZ23456789]{6}$/);
    expect(started.pollToken).toMatch(/^kpt_[A-Za-z0-9_-]{43}$/);
    expect(started.expiresInS).toBe(600);
    expect(started.intervalS).toBe(3);

    const base = app.config.PUBLIC_BASE_URL.replace(/\/+$/, "");
    expect(started.verifyUrl).toBe(`${base}/pair?code=${started.code}`);
    expect(started.verifyUrl.length).toBeLessThanOrEqual(160);

    // No device credential exists for the serial, and the pairing row holds
    // the poll token's hash, never the token.
    expect(await deviceRow(serial)).toBeUndefined();
    const row = await pairingRow(started.pairingId);
    expect(row?.pollTokenHash).toBe(hashToken(started.pollToken));
    expect(JSON.stringify(row)).not.toContain(started.pollToken);
    expect(row?.approvedAt).toBeNull();
    expect(row?.claimedAt).toBeNull();
    expect(row?.deviceId).toBeNull();
  });

  it("joins the verify URL without a double slash", async () => {
    const started = await start(strictApp, serialOf("B"));
    expect(started.verifyUrl).toBe(
      `https://roll.example.test/pair?code=${started.code}`,
    );
  });

  it("answers the same shape for a registered and an unregistered serial", async () => {
    const known = serialOf("C");
    expect((await registerDirect(app, known)).statusCode).toBe(200);
    const before = await deviceRow(known);

    const forKnown = await start(app, known);
    const forUnknown = await start(app, serialOf("D"));

    expect(Object.keys(forKnown).sort()).toEqual(
      Object.keys(forUnknown).sort(),
    );
    expect(forKnown.expiresInS).toBe(forUnknown.expiresInS);
    expect(forKnown.intervalS).toBe(forUnknown.intervalS);
    // Starting changed nothing on the registered device.
    expect(await deviceRow(known)).toEqual(before);
  });

  it("refuses an unknown field and a missing one", async () => {
    for (const payload of [
      { ...fields(serialOf("A")), extra: 1 },
      { serial: serialOf("A") },
    ]) {
      const res = await app.inject({
        method: "POST",
        url: "/api/device/pairing",
        payload,
      });
      expect(res.statusCode).toBe(400);
      expect(res.json()).toMatchObject({ code: "INVALID_BODY" });
    }
  });

  it("kills the serial's earlier pairing when it starts another", async () => {
    const serial = serialOf("E");
    const first = await start(app, serial);
    const second = await start(app, serial);

    expect(await pairingRow(first.pairingId)).toBeUndefined();
    expect((await approve(app, first.code)).statusCode).toBe(404);
    const stale = await claim(app, first.pairingId, first.pollToken);
    expect(stale.statusCode).toBe(404);
    expect(stale.json()).toMatchObject({ code: "PAIRING_NOT_FOUND" });

    expect(
      (await claim(app, second.pairingId, second.pollToken)).statusCode,
    ).toBe(202);
  });
});

describe("POST /api/studio/devices/pairing/approve", () => {
  it("answers 401 without the provisioning bearer and leaves the pairing pending", async () => {
    const started = await start(app, serialOf("F"));

    for (const headers of [
      null,
      { authorization: "Bearer not-the-provisioning-secret" },
      { authorization: `Bearer ${app.config.PROVISIONING_TOKEN}x` },
      // The poll token is not a provisioning credential.
      bearer(started.pollToken),
    ]) {
      const res = await approve(app, started.code, headers);
      expect(res.statusCode).toBe(401);
      expect(res.json()).toMatchObject({ code: "PROVISIONING_TOKEN_REQUIRED" });
    }

    expect((await pairingRow(started.pairingId))?.approvedAt).toBeNull();
    const poll = await claim(app, started.pairingId, started.pollToken);
    expect(poll.statusCode).toBe(202);
    expect(poll.json()).toEqual({ status: "pending" });
  });

  it("answers 404 for a code nobody was given", async () => {
    const res = await approve(app, "222222");
    // 2^30 codes; a collision with a live one would need this run to have minted it.
    expect(res.statusCode).toBe(404);
    expect(res.json()).toMatchObject({ code: "PAIRING_NOT_FOUND" });
  });
});

describe("POST /api/device/pairing/claim", () => {
  it("answers 404 for a wrong poll token and for an unknown pairing", async () => {
    const started = await start(app, serialOf("G"));
    expect((await approve(app, started.code)).statusCode).toBe(200);

    const last = started.pollToken.slice(-1);
    const tampered =
      started.pollToken.slice(0, -1) + (last === "A" ? "B" : "A");
    for (const [id, token] of [
      [started.pairingId, tampered],
      [started.pairingId, "kpt_nope"],
      ["pair_does_not_exist", started.pollToken],
    ] as const) {
      const res = await claim(app, id, token);
      expect(res.statusCode).toBe(404);
      expect(res.json()).toMatchObject({ code: "PAIRING_NOT_FOUND" });
    }

    // An approved pairing, and still nothing registered: the code alone, or a
    // guess at the token, collects no credential.
    expect(await deviceRow(serialOf("G"))).toBeUndefined();
    expect((await pairingRow(started.pairingId))?.claimedAt).toBeNull();
  });

  it("pairs: approve, then claim a kdt_ token that opens a device route", async () => {
    const serial = serialOf("H");
    const started = await start(app, serial);

    // Typed the way a person types it.
    const typed =
      `${started.code.slice(0, 3)}-${started.code.slice(3)}`.toLowerCase();
    const approved = await approve(app, typed);
    expect(approved.statusCode).toBe(200);
    expect(approved.json()).toEqual({
      serial,
      product: "KINO D4",
      hardwareRevision: "v1",
      approved: true,
    });
    // Approving again is not an error.
    expect((await approve(app, started.code)).statusCode).toBe(200);

    const res = await claim(app, started.pairingId, started.pollToken);
    expect(res.statusCode).toBe(200);
    const first = res.json<Claimed>();
    expect(Object.keys(first).sort()).toEqual(["deviceId", "deviceToken"]);
    expect(first.deviceId).toMatch(/^dev_/);
    expect(first.deviceToken).toMatch(/^kdt_[A-Za-z0-9_-]{43}$/);

    const device = await deviceRow(serial);
    expect(device?.id).toBe(first.deviceId);
    expect(device?.tokenHash).toBe(hashToken(first.deviceToken));
    const row = await pairingRow(started.pairingId);
    expect(row?.claimedAt).not.toBeNull();
    expect(row?.deviceId).toBe(first.deviceId);
    expect(JSON.stringify(row)).not.toContain(first.deviceToken);
    expect((await deviceCall(app, first.deviceToken)).statusCode).toBe(200);

    // A claimed code cannot be approved again.
    expect((await approve(app, started.code)).statusCode).toBe(404);

    // The camera lost the answer and asks again inside the window: the same
    // device, a new token, and the first token is finished.
    const repeat = await claim(app, started.pairingId, started.pollToken);
    expect(repeat.statusCode).toBe(200);
    const second = repeat.json<Claimed>();
    expect(second.deviceId).toBe(first.deviceId);
    expect(second.deviceToken).toMatch(/^kdt_[A-Za-z0-9_-]{43}$/);
    expect(second.deviceToken).not.toBe(first.deviceToken);
    expect((await deviceRow(serial))?.tokenHash).toBe(
      hashToken(second.deviceToken),
    );
    expect((await deviceCall(app, first.deviceToken)).statusCode).toBe(401);
    expect((await deviceCall(app, second.deviceToken)).statusCode).toBe(200);

    // Past the window the pairing mints nothing more.
    await expire(started.pairingId);
    const late = await claim(app, started.pairingId, started.pollToken);
    expect(late.statusCode).toBe(410);
    expect(late.json()).toMatchObject({ code: "PAIRING_EXPIRED" });
    expect((await deviceCall(app, second.deviceToken)).statusCode).toBe(200);
  });

  it("answers approve 404 and claim 410 once the pairing has expired", async () => {
    const serial = serialOf("I");
    const started = await start(app, serial);
    await expire(started.pairingId);

    const approved = await approve(app, started.code);
    expect(approved.statusCode).toBe(404);
    expect(approved.json()).toMatchObject({ code: "PAIRING_NOT_FOUND" });

    const res = await claim(app, started.pairingId, started.pollToken);
    expect(res.statusCode).toBe(410);
    expect(res.json()).toMatchObject({ code: "PAIRING_EXPIRED" });
    expect(await deviceRow(serial)).toBeUndefined();
  });
});

describe("a claimed pairing after a later registration", () => {
  it("cannot replace a token Studio minted after it", async () => {
    const serial = serialOf("M");
    const started = await start(app, serial);
    expect((await approve(app, started.code)).statusCode).toBe(200);
    expect(
      (await claim(app, started.pairingId, started.pollToken)).statusCode,
    ).toBe(200);

    const rotated = (await registerDirect(app, serial)).json<Claimed>();
    expect(await pairingRow(started.pairingId)).toBeUndefined();

    const stale = await claim(app, started.pairingId, started.pollToken);
    expect(stale.statusCode).toBe(404);
    expect((await deviceRow(serial))?.tokenHash).toBe(
      hashToken(rotated.deviceToken),
    );
    expect((await deviceCall(app, rotated.deviceToken)).statusCode).toBe(200);
  });

  it("cannot replace a token a later pairing minted", async () => {
    const serial = serialOf("N");
    const older = await start(app, serial);
    expect((await approve(app, older.code)).statusCode).toBe(200);
    expect(
      (await claim(app, older.pairingId, older.pollToken)).statusCode,
    ).toBe(200);

    const newer = await start(app, serial);
    expect((await approve(app, newer.code)).statusCode).toBe(200);
    const current = (
      await claim(app, newer.pairingId, newer.pollToken)
    ).json<Claimed>();

    expect(
      (await claim(app, older.pairingId, older.pollToken)).statusCode,
    ).toBe(404);
    expect((await deviceCall(app, current.deviceToken)).statusCode).toBe(200);
    // The newer pairing keeps its own repeat.
    expect(
      (await claim(app, newer.pairingId, newer.pollToken)).statusCode,
    ).toBe(200);
  });
});

describe("pairing under first-write-wins", () => {
  it("refuses to approve a serial that holds a live token", async () => {
    const serial = serialOf("J");
    const registered = await registerDirect(strictApp, serial);
    expect(registered.statusCode).toBe(200);
    const original = registered.json<Claimed>();

    const started = await start(strictApp, serial);
    const res = await approve(strictApp, started.code);
    expect(res.statusCode).toBe(409);
    expect(res.json()).toMatchObject({ code: "DEVICE_ALREADY_REGISTERED" });

    expect((await pairingRow(started.pairingId))?.approvedAt).toBeNull();
    expect(
      (await claim(strictApp, started.pairingId, started.pollToken)).statusCode,
    ).toBe(202);
    expect((await deviceCall(strictApp, original.deviceToken)).statusCode).toBe(
      200,
    );
  });

  it("refuses the claim when the serial was registered after approval, and the pairing is dead", async () => {
    const serial = serialOf("K");
    const started = await start(strictApp, serial);
    expect((await approve(strictApp, started.code)).statusCode).toBe(200);

    const registered = await registerDirect(strictApp, serial);
    expect(registered.statusCode).toBe(200);
    const original = registered.json<Claimed>();

    const res = await claim(strictApp, started.pairingId, started.pollToken);
    expect(res.statusCode).toBe(409);
    expect(res.json()).toMatchObject({ code: "DEVICE_ALREADY_REGISTERED" });
    const row = await pairingRow(started.pairingId);
    expect(row?.claimedAt).not.toBeNull();
    expect(row?.deviceId).toBeNull();

    const again = await claim(strictApp, started.pairingId, started.pollToken);
    expect(again.statusCode).toBe(410);
    expect((await deviceRow(serial))?.tokenHash).toBe(
      hashToken(original.deviceToken),
    );
  });

  it("pairs a new serial, and a repeat claim mints again", async () => {
    const serial = serialOf("B");
    const started = await start(strictApp, serial);
    expect((await approve(strictApp, started.code)).statusCode).toBe(200);

    const first = (
      await claim(strictApp, started.pairingId, started.pollToken)
    ).json<Claimed>();
    const repeat = await claim(strictApp, started.pairingId, started.pollToken);
    expect(repeat.statusCode).toBe(200);
    const second = repeat.json<Claimed>();
    expect(second.deviceId).toBe(first.deviceId);
    expect((await deviceCall(strictApp, first.deviceToken)).statusCode).toBe(
      401,
    );
    expect((await deviceCall(strictApp, second.deviceToken)).statusCode).toBe(
      200,
    );
  });
});

describe("POST /api/studio/devices/register, unchanged", () => {
  it("still answers 401 without the provisioning bearer", async () => {
    for (const instance of [app, strictApp]) {
      const res = await instance.inject({
        method: "POST",
        url: "/api/studio/devices/register",
        payload: fields(serialOf("A")),
      });
      expect(res.statusCode).toBe(401);
      expect(res.json()).toMatchObject({ code: "PROVISIONING_TOKEN_REQUIRED" });
    }
    expect(await deviceRow(serialOf("A"))).toBeUndefined();
  });
});
