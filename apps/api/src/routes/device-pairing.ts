import { randomInt } from "node:crypto";
import type { FastifyPluginAsync } from "fastify";
import { z } from "zod";
import { and, eq, gt, isNull, lt, or } from "drizzle-orm";
import { provisioned } from "../auth/provisioning";
import { hashToken, newToken, timingSafeHexEqual } from "../auth/tokens";
import { isUniqueViolation } from "../db/errors";
import { auditEvents, devicePairings, devices } from "../db/schema";
import { registerDevice } from "../devices/register";
import { newId } from "../ids";
import {
  pairingClaimRateLimit,
  pairingStartRateLimit,
  registrationRateLimit,
} from "../plugins/rateLimits";
import { pairUrlFor } from "../rolls/rolls";
import { InternalError, fail, invalidBody } from "./errors";

/**
 * Pairing a camera with a code (issue #312), after RFC 8628's device flow.
 *
 * A camera in the field has no provisioning secret and must never hold one.
 * So it asks for a pairing, shows a short code, and polls. A person who does
 * hold the provisioning token types the code into Studio; the camera's next
 * poll performs the registration and carries the device token back.
 *
 * Three calls:
 *
 * 1. `POST /api/device/pairing`: the camera, no credential. Mints a code and
 *    a poll token. Registers nothing.
 * 2. `POST /api/studio/devices/pairing/approve`: Studio, provisioning bearer.
 * 3. `POST /api/device/pairing/claim`: the camera, with the poll token.
 *
 * What each secret is worth. The code is 6 characters of a 32-letter alphabet
 * (2^30) and is shown on a screen; it is useless without the provisioning
 * token, so it needs no more entropy than keeps two live pairings apart. The
 * poll token is 256 bits and is what collects the device token, so only the
 * camera that started the pairing can claim it: reading the code off the
 * screen is not enough.
 *
 * `POST /api/studio/devices/register` is untouched by any of this and still
 * answers 401 without the provisioning bearer.
 */

/** How long a code stays valid, and how often the camera polls. */
const PAIRING_TTL_S = 600;
const POLL_INTERVAL_S = 3;

/** No I, O, 0 or 1: the code is read off a small screen and typed by hand. */
const CODE_ALPHABET = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
const CODE_LENGTH = 6;
const CODE_ATTEMPTS = 5;
const CODE_CONSTRAINT = "device_pairings_code_unique";

/** The camera encodes `verifyUrl` as a QR code and sizes its buffer for this. */
const VERIFY_URL_MAX = 160;

function newCode(): string {
  let code = "";
  for (let i = 0; i < CODE_LENGTH; i += 1)
    code += CODE_ALPHABET[randomInt(CODE_ALPHABET.length)];
  return code;
}

/** Same limits as `registerBody` in studio-devices.ts. */
const startBody = z
  .object({
    serial: z.string().min(1).max(64),
    product: z.string().min(1).max(64),
    hardwareRevision: z.string().min(1).max(64),
    name: z.string().min(1).max(64).optional(),
  })
  .strict();

/** `k7m-2xq`, `K7M 2XQ` and `K7M2XQ` are one code. */
const approveBody = z
  .object({
    code: z
      .string()
      .min(1)
      .max(16)
      .transform((typed) => typed.replace(/[\s-]/g, "").toUpperCase()),
  })
  .strict();

const claimBody = z
  .object({
    pairingId: z.string().min(1).max(64),
    pollToken: z.string().min(1).max(128),
  })
  .strict();

export const devicePairingRoutes: FastifyPluginAsync = async (app) => {
  const notFound = (reply: Parameters<typeof fail>[0]) =>
    fail(reply, 404, "PAIRING_NOT_FOUND", "no pairing matches");
  const expired = (reply: Parameters<typeof fail>[0]) =>
    fail(
      reply,
      410,
      "PAIRING_EXPIRED",
      "this pairing is over; start a new one",
    );
  const alreadyRegistered = (reply: Parameters<typeof fail>[0]) =>
    fail(
      reply,
      409,
      "DEVICE_ALREADY_REGISTERED",
      "this device is already registered; use the recovery procedure",
    );

  /**
   * Start. The answer has one shape for every serial, registered or not: the
   * `devices` table is never read here, so this cannot be used to ask which
   * serials exist.
   */
  app.post(
    "/api/device/pairing",
    { config: pairingStartRateLimit },
    async (request, reply) => {
      const parsed = startBody.safeParse(request.body);
      if (!parsed.success) return invalidBody(reply, parsed.error);
      const { serial, product, hardwareRevision, name } = parsed.data;

      // One live pairing per serial, and no expired rows: this is what bounds the
      // table. A claimed row of this serial stays until it expires, so a camera
      // that already collected its token is not affected by a later start.
      const now = new Date();
      await app.db
        .delete(devicePairings)
        .where(
          or(
            and(
              eq(devicePairings.serial, serial),
              isNull(devicePairings.claimedAt),
            ),
            lt(devicePairings.expiresAt, now),
          ),
        );

      const id = newId("pair");
      const poll = newToken("kpt");
      const expiresAt = new Date(now.getTime() + PAIRING_TTL_S * 1000);

      // Not in a transaction: PostgreSQL aborts one on any error, and the retry
      // has to survive a code collision.
      let code: string | undefined;
      for (
        let attempt = 0;
        attempt < CODE_ATTEMPTS && code === undefined;
        attempt += 1
      ) {
        const candidate = newCode();
        try {
          await app.db.insert(devicePairings).values({
            id,
            serial,
            product,
            hardwareRevision,
            name: name ?? null,
            code: candidate,
            pollTokenHash: poll.hash,
            expiresAt,
          });
          code = candidate;
        } catch (err) {
          if (!isUniqueViolation(err, CODE_CONSTRAINT)) throw err;
        }
      }
      if (code === undefined) {
        throw new InternalError("no free pairing code", {
          attempts: CODE_ATTEMPTS,
        });
      }

      const verifyUrl = pairUrlFor(app.config, code);
      if (verifyUrl.length > VERIFY_URL_MAX) {
        // PUBLIC_BASE_URL is too long for the camera's QR buffer. A deployment
        // fault, not the caller's: the row is removed and the log names the cause.
        await app.db.delete(devicePairings).where(eq(devicePairings.id, id));
        throw new InternalError("verifyUrl exceeds the camera limit", {
          length: verifyUrl.length,
          limit: VERIFY_URL_MAX,
        });
      }

      // The poll token is in this response and nowhere else; the row holds its hash.
      return reply.code(200).send({
        pairingId: id,
        code,
        pollToken: poll.token,
        verifyUrl,
        expiresInS: PAIRING_TTL_S,
        intervalS: POLL_INTERVAL_S,
      });
    },
  );

  /**
   * Approve. Unknown, expired and already-claimed codes get one answer, so the
   * route does not say which codes were ever live.
   */
  app.post(
    "/api/studio/devices/pairing/approve",
    { config: registrationRateLimit },
    async (request, reply) => {
      if (!provisioned(app, request, reply)) return reply;
      const parsed = approveBody.safeParse(request.body);
      if (!parsed.success) return invalidBody(reply, parsed.error);

      const now = new Date();
      const [pairing] = await app.db
        .select()
        .from(devicePairings)
        .where(eq(devicePairings.code, parsed.data.code))
        .limit(1);
      if (
        pairing === undefined ||
        pairing.claimedAt !== null ||
        pairing.expiresAt <= now
      ) {
        return notFound(reply);
      }

      // The refusal the claim would meet, told to the person at Studio now
      // rather than to a camera screen later. The claim still enforces it.
      if (app.config.DEVICE_REGISTRATION_MODE === "first-write-wins") {
        const [live] = await app.db
          .select({ id: devices.id })
          .from(devices)
          .where(
            and(
              eq(devices.serial, pairing.serial),
              isNull(devices.tokenRevokedAt),
            ),
          )
          .limit(1);
        if (live !== undefined) return alreadyRegistered(reply);
      }

      if (pairing.approvedAt === null) {
        const approved = await app.db.transaction(async (tx) => {
          const [row] = await tx
            .update(devicePairings)
            .set({ approvedAt: now })
            .where(
              and(
                eq(devicePairings.id, pairing.id),
                isNull(devicePairings.approvedAt),
                isNull(devicePairings.claimedAt),
                gt(devicePairings.expiresAt, now),
              ),
            )
            .returning({ id: devicePairings.id });
          // A second approval of the same code changes nothing and logs nothing.
          if (row === undefined) return false;
          await tx.insert(auditEvents).values({
            id: newId("aud"),
            rollId: null,
            actor: "studio",
            action: "device.pairing-approved",
            target: pairing.serial,
          });
          return true;
        });
        if (!approved) {
          // Lost to a concurrent approve, or to a start that deleted the row.
          const [still] = await app.db
            .select({ approvedAt: devicePairings.approvedAt })
            .from(devicePairings)
            .where(eq(devicePairings.id, pairing.id))
            .limit(1);
          if (still === undefined || still.approvedAt === null)
            return notFound(reply);
        }
      }

      return reply.code(200).send({
        serial: pairing.serial,
        product: pairing.product,
        hardwareRevision: pairing.hardwareRevision,
        approved: true,
      });
    },
  );

  /**
   * Claim: the camera's poll. 202 until somebody approves, then 200 with the
   * device token.
   *
   * The first claim after approval performs the registration. A claim after
   * that, inside the window and with the right poll token, mints again for the
   * same device: if the first 200 never reached the camera, the serial would
   * otherwise hold a token nobody has, and `first-write-wins` would refuse
   * every further attempt to pair it. The repeat replaces the token hash on
   * the device the first claim produced; the earlier token stops working. It
   * does not pass the `first-write-wins` check again, because the first claim
   * already did. A later registration of the serial, by Studio or by another
   * pairing, deletes this row (`registerDevice`), so the repeat can only ever
   * replace the token this pairing minted.
   */
  app.post(
    "/api/device/pairing/claim",
    { config: pairingClaimRateLimit },
    async (request, reply) => {
      const parsed = claimBody.safeParse(request.body);
      if (!parsed.success) return invalidBody(reply, parsed.error);
      const { pairingId } = parsed.data;
      const presentedHash = hashToken(parsed.data.pollToken);

      // The poll, outside any transaction: most calls end here with 202.
      const [seen] = await app.db
        .select()
        .from(devicePairings)
        .where(eq(devicePairings.id, pairingId))
        .limit(1);
      // One answer for an unknown id and a wrong token.
      if (
        seen === undefined ||
        !timingSafeHexEqual(presentedHash, seen.pollTokenHash)
      ) {
        return notFound(reply);
      }
      if (seen.expiresAt <= new Date()) return expired(reply);
      if (seen.approvedAt === null)
        return reply.code(202).send({ status: "pending" });

      type Outcome =
        | { deviceId: string; token: string }
        | "gone"
        | "expired"
        | "pending"
        | "already-registered";

      const outcome = await app.db.transaction(async (tx): Promise<Outcome> => {
        // The row lock is what keeps two concurrent claims from both registering:
        // the second waits here and then reads `claimed_at` as set.
        const [pairing] = await tx
          .select()
          .from(devicePairings)
          .where(eq(devicePairings.id, pairingId))
          .for("update")
          .limit(1);
        if (pairing === undefined) return "gone";
        if (pairing.expiresAt <= new Date()) return "expired";
        if (pairing.approvedAt === null) return "pending";

        if (pairing.claimedAt !== null) {
          // Claimed with no device: the registration was refused. Dead.
          if (pairing.deviceId === null) return "expired";
          const again = newToken("kdt");
          // Token hash only. A device revoked since the first claim stays
          // revoked, and this pairing does not bring it back.
          const [device] = await tx
            .update(devices)
            .set({ tokenHash: again.hash })
            .where(
              and(
                eq(devices.id, pairing.deviceId),
                isNull(devices.tokenRevokedAt),
              ),
            )
            .returning({ id: devices.id });
          return device === undefined
            ? "expired"
            : { deviceId: device.id, token: again.token };
        }

        await tx
          .update(devicePairings)
          .set({ claimedAt: new Date() })
          .where(
            and(
              eq(devicePairings.id, pairing.id),
              isNull(devicePairings.claimedAt),
            ),
          );
        const registered = await registerDevice(
          tx,
          app.config.DEVICE_REGISTRATION_MODE,
          {
            serial: pairing.serial,
            product: pairing.product,
            hardwareRevision: pairing.hardwareRevision,
            ...(pairing.name === null ? {} : { name: pairing.name }),
          },
          pairing.id,
        );
        // Returned, not thrown: the transaction commits and the pairing stays
        // claimed, so the refused code cannot be polled into a later success.
        if (registered === "already-registered") return "already-registered";
        if (registered === "not-stored") {
          throw new InternalError("device was not stored", {
            pairingId: pairing.id,
          });
        }
        await tx
          .update(devicePairings)
          .set({ deviceId: registered.deviceId })
          .where(eq(devicePairings.id, pairing.id));
        return registered;
      });

      if (outcome === "gone") return notFound(reply);
      if (outcome === "expired") return expired(reply);
      if (outcome === "pending")
        return reply.code(202).send({ status: "pending" });
      if (outcome === "already-registered") return alreadyRegistered(reply);

      // The token is in this response and nowhere else; the device row holds its
      // sha256 hash.
      return reply
        .code(200)
        .send({ deviceId: outcome.deviceId, deviceToken: outcome.token });
    },
  );
};
