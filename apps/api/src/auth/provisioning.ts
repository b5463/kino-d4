import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import { bearerToken, timingSafeSecretEqual } from './tokens';
import { fail } from '../routes/errors';

/**
 * The provisioning gate of the Studio routes: register, revoke and pairing
 * approval. Answers the 401 itself and returns false when the provisioning
 * token is absent or wrong.
 *
 * One answer for a missing header and for a wrong secret. Call it before the
 * body is parsed, so an unauthorized caller learns nothing about which fields
 * the route wants.
 */
export function provisioned(
  app: FastifyInstance,
  request: FastifyRequest,
  reply: FastifyReply,
): boolean {
  const presented = bearerToken(request.headers.authorization);
  if (presented !== null && timingSafeSecretEqual(presented, app.config.PROVISIONING_TOKEN)) {
    return true;
  }
  fail(
    reply,
    401,
    'PROVISIONING_TOKEN_REQUIRED',
    'expected Authorization: Bearer <provisioning token>',
  );
  return false;
}
