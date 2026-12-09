// KDP wire types: recipes. Import through ../types.

import type { CamId } from './core';

// The envelope is the wire contract; the recipe document itself is defined by
// the app (Studio's recipeTypes today), so it stays a parameter rather than a
// dependency back into an app.
export interface RecipesResponse<R = unknown> {
  factory: R[];
  custom: R[];
}

/**
 * `SET_RECIPE` selects a stored look. It writes config and nothing else — no
 * sensor register moves, and the look is applied at import.
 *
 * `cam` is optional and its absence is the original behaviour, not a default
 * to be filled in: no `cam` sets `wiggle.recipeId`. `"cam1"`..`"cam4"` set
 * `quad.slots.<cam>.recipeId`; `"all"` sets all four slots and wiggle.
 * Firmware older than 0.4.8 ignores the field, so a host that needs a
 * per-slot write on an older body must send `SET_CONFIG` instead.
 */
export interface SetRecipeRequest {
  id: string;
  cam?: CamId | 'all';
}

/** `cam` is echoed as sent, `undefined` included, so a host can tell which
 * target the device actually wrote. */
export interface SetRecipeResponse {
  ok: true;
  id: string;
  cam?: CamId | 'all';
}
