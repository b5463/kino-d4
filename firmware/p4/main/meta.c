#include "meta.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "pure.h"

/* ------------------------------------------------------------------ */
/* META.JSON generation                                                */
/* ------------------------------------------------------------------ */

void meta_build_capture(const capture_report_t *r, const char *device_id, void *meta) {
  cJSON *m = meta;
  if (r == NULL || m == NULL) return;

  cJSON_AddStringToObject(m, "schema", "kino.capture");
  cJSON_AddNumberToObject(m, "version", 1);
  cJSON_AddStringToObject(m, "id", r->id);
  cJSON_AddStringToObject(m, "captureUuid", r->uuid);
  /* The Roll snapshotted at the shutter (capture.c), or null when there was
   * none. Never the Roll active at write or upload time. */
  if (r->roll_id[0] != '\0') {
    cJSON_AddStringToObject(m, "rollId", r->roll_id);
  } else {
    cJSON_AddNullToObject(m, "rollId");
  }
  cJSON_AddStringToObject(m, "deviceId", device_id != NULL ? device_id : "");
  cJSON_AddStringToObject(m, "mode", r->mode);
  cJSON_AddStringToObject(m, "capturedAt", r->captured_at);
  /* The same instant as an epoch, because MEDIA_LIST reports `ts` in epoch
   * milliseconds and parsing ISO 8601 on the device to answer a listing would
   * be work done thousands of times to undo work done once. */
  cJSON_AddNumberToObject(m, "capturedAtMs", (double)r->captured_at_ms);
  cJSON_AddNumberToObject(m, "frameCount", r->stored);
  cJSON_AddStringToObject(m, "resolution", r->resolution);
  /* The looks in force at the shutter (capture.c snapshots them like rollId).
   * Until firmware 0.4.9 nothing filled this and MEDIA_LIST showed every
   * photograph as recipe-less; meta_capture_summary already read the key. */
  cJSON *recipes = cJSON_AddArrayToObject(m, "recipeIds");
  const char *look = NULL;
  bool look_mixed = false;
  for (int i = 0; i < r->recipe_id_count && i < 4; i++) {
    if (r->recipe_ids[i][0] == '\0') continue;
    cJSON_AddItemToArray(recipes, cJSON_CreateString(r->recipe_ids[i]));
    if (look == NULL) {
      look = r->recipe_ids[i];
    } else if (strcmp(look, r->recipe_ids[i]) != 0) {
      look_mixed = true;
    }
  }
  /*
   * `look` - the PORTABLE name - written alongside `recipeIds`, the wire name.
   *
   * firmware-contract/README.md:94-117 (D1): KDP wire payloads carry `recipe*`
   * field names, a kino.capture document carries `look`. Crossing them fails
   * silently. kino.capture is .passthrough() and `look` is optional, so a
   * document holding only `recipeIds` validates clean, while
   * apps/api/src/routes/device-captures.ts:430 stores `doc.look ?? null`.
   * captures.look was therefore NULL for every photograph this camera has
   * ever taken, and the guest app printed "KINO standard" over a frame shot
   * on party-neg. No error, no warning - the unknown key was just preserved.
   *
   * BOTH keys stay. meta_capture_summary() below reads `recipeIds` to answer
   * MEDIA_LIST, so dropping it would blind the device's own gallery, and
   * .passthrough() means the extra key costs nothing but its bytes.
   *
   * One string out of four ids: the four cameras normally carry the same look,
   * so the common case is unambiguous. When a quad gives slots different looks
   * `look` takes the FIRST populated id in cam order and `looksMixed: true`
   * marks the single field as a lossy summary; `recipeIds` remains the full
   * truth. Writing nothing for a mixed capture would put it straight back in
   * the NULL case this fix exists to remove.
   *
   * Absent, not "", when no look was in force. `look` is optional in the
   * schema, and "" is a look id that resolves to nothing.
   */
  if (look != NULL) {
    cJSON_AddStringToObject(m, "look", look);
    if (look_mixed) cJSON_AddBoolToObject(m, "looksMixed", true);
  }
  cJSON_AddStringToObject(m, "status", r->status);
  cJSON_AddBoolToObject(m, "visible", true);

  /* Beyond the schema, and deliberately: a consumer that ignores these still
   * gets a valid kino.capture, and one that reads them knows what the
   * timestamp is worth. */
  cJSON_AddStringToObject(m, "clockSource", r->clock_source);
  cJSON_AddStringToObject(m, "triggeredBy", r->source);

  /* The three skews stay null. See the header: a GPIO edge the nodes ignore
   * measures nothing about exposure, and dispatch spread is not exposure
   * skew. `dispatchSpreadUs` is reported under its own name so the number is
   * available without being mistaken for one of the three. */
  cJSON *t = cJSON_AddObjectToObject(m, "timing");
  cJSON_AddNullToObject(t, "gpioTriggerSkewUs");
  cJSON_AddNullToObject(t, "vsyncPhaseSkewUs");
  cJSON_AddNullToObject(t, "effectiveExposureSkewUs");
  cJSON_AddStringToObject(t, "unavailableReason",
                          "Nodes capture on command arrival, not on the trigger edge; "
                          "rolling shutters free-run, so exposure alignment is unmeasured");
  cJSON_AddNumberToObject(t, "dispatchSpreadUs", r->spread_us);
  /* Phase durations, for first-day diagnosis. Named for the phase they
   * measure; none of them is exposure timing. */
  cJSON_AddNumberToObject(t, "probeMs", r->probe_ms);
  cJSON_AddNumberToObject(t, "thumbnailMs", r->thumbnail_ms);
  cJSON_AddNumberToObject(t, "metaCommitMs", r->meta_commit_ms);
  cJSON_AddNumberToObject(t, "totalMs", r->total_ms);

  cJSON *frames = cJSON_AddArrayToObject(m, "frames");
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    const capture_frame_t *f = &r->cam[i];
    if (!f->attempted) continue;
    cJSON *e = cJSON_CreateObject();
    char cam[8];
    snprintf(cam, sizeof cam, "cam%d", i + 1);
    cJSON_AddStringToObject(e, "cam", cam);
    if (f->ok) {
      char file[12];
      snprintf(file, sizeof file, "C%d.JPG", i + 1);
      cJSON_AddStringToObject(e, "file", file);
      cJSON_AddNumberToObject(e, "bytes", f->bytes);
      char hex[12];
      snprintf(hex, sizeof hex, "%08lx", (unsigned long)f->crc);
      cJSON_AddStringToObject(e, "crc32", hex);
      cJSON_AddNumberToObject(e, "nodeMs", f->node_ms);
      cJSON_AddNumberToObject(e, "transferMs", f->transfer_ms);
      cJSON_AddNumberToObject(e, "writeMs", f->write_ms);
      cJSON_AddNumberToObject(e, "fireOffsetUs", f->fire_us);
      /* The node's own view of its capture, in the NODE's esp_timer domain -
       * comparable only against other figures from the same node. Present so
       * the stale-frame check in the M1 runbook can be done from the card
       * alone, without a live KDP session.
       *
       * frameStartUs is the driver's DMA-arm timestamp. It is frame start, not
       * exposure start or centre, and is never reported as exposure timing. */
      cJSON_AddNumberToObject(e, "nodeFbGetUs", (double)f->node_fb_get_us);
      cJSON_AddNumberToObject(e, "nodeFrameStartUs", (double)f->node_frame_start_us);
      cJSON_AddNumberToObject(e, "nodeFrameAgeUs", (double)f->node_frame_age_us);
      /*
       * Whether the node's freshness guarantee actually held for this frame
       * (#7). false = the frame's DMA began before the command that asked for
       * it and the node's bounded retry could not get a later one: a
       * photograph of the instant before the shutter press. The node answers
       * ok:true either way - the frame is real and the moment is not
       * repeatable - so this is the only place the difference is recorded.
       *
       * Written on every frame, not only the false ones: absent would be
       * indistinguishable from a node too old to report it, and that is the
       * ambiguity this field exists to close.
       */
      cJSON_AddBoolToObject(e, "frameFresh", f->frame_fresh);
      cJSON_AddNumberToObject(e, "freshnessRetries", (double)f->freshness_retries);
      /*
       * The frame against the common SYNC_OUT edge, node-measured (#165).
       * syncClass: "ok" = attributable to this shutter's pulse (node counter
       * advanced by exactly one, edge before the command within the window);
       * "unverified" = first reply from this node since the P4 booted, edge
       * plausible but the +1 rule had no baseline; "stale-generation" = the
       * counter did not advance by one or the edge is too old, so the node did
       * not see THIS pulse; "none" = the node reported no edge (older node
       * firmware or no sync wire). The three microsecond fields are null
       * unless the node reported an edge. syncToFrameUs is DMA arm minus
       * edge: negative means the frame was already in flight at the pulse,
       * which frameBeforeEdge states outright. None of this is exposure time;
       * the three skews above stay null.
       */
      cJSON_AddStringToObject(e, "syncClass", pure_sync_class_name(f->sync_class));
      /* pure.h is included at the top of this file for exactly this call. */
      cJSON_AddNumberToObject(e, "syncSeq", (double)f->sync_seq);
      if (f->sync_class != PURE_SYNC_NONE) {
        cJSON_AddNumberToObject(e, "syncEdgeUs", (double)f->sync_edge_us);
        cJSON_AddNumberToObject(e, "syncToCmdUs", (double)f->sync_to_cmd_us);
        cJSON_AddNumberToObject(e, "syncToFrameUs", (double)f->sync_to_frame_us);
        cJSON_AddBoolToObject(e, "frameBeforeEdge", f->frame_before_edge);
      } else {
        cJSON_AddNullToObject(e, "syncEdgeUs");
        cJSON_AddNullToObject(e, "syncToCmdUs");
        cJSON_AddNullToObject(e, "syncToFrameUs");
        cJSON_AddNullToObject(e, "frameBeforeEdge");
      }
    } else {
      cJSON_AddNullToObject(e, "file");
      cJSON_AddStringToObject(e, "error", f->err);
    }
    /*
     * What the sensor was actually set to for this frame, from the node's
     * NL_CMD_SENSOR reply - what it ACCEPTED, never what was asked for. The
     * node clamps and snaps (a look's gainLimit of 12 becomes 8X), so the two
     * differ, and a photograph whose metadata described the request rather
     * than the sensor would be worse than one that said nothing.
     *
     * Written on failed frames as well as successful ones: a frame that never
     * arrived was still exposed at these settings, and on a partial capture
     * that is exactly what someone is trying to work out.
     *
     * Absent, not zeroed, when no setting has ever reached this node's sensor.
     * Every field here has a real zero - aeLevel 0 is the sensor's own
     * metering target, denoise 0 is denoise off - so an all-zero object would
     * read as five deliberate settings.
     */
    const camlink_sensor_t *s = &f->sensor;
    if (s->has_ae_level || s->has_gain_ceiling || s->has_denoise || s->has_sharpness ||
        s->has_quality) {
      cJSON *sensor = cJSON_AddObjectToObject(e, "sensor");
      if (s->has_ae_level) cJSON_AddNumberToObject(sensor, "aeLevel", s->ae_level);
      if (s->has_gain_ceiling) cJSON_AddNumberToObject(sensor, "gainCeiling", s->gain_ceiling);
      if (s->has_denoise) cJSON_AddNumberToObject(sensor, "denoise", s->denoise);
      if (s->has_sharpness) cJSON_AddNumberToObject(sensor, "sharpness", s->sharpness);
      /* The SENSOR scale, 5..63, lower is better - not the 60..95 percentage
       * the look and Studio carry. Named `quality` because that is what the
       * node reported it wrote. */
      if (s->has_quality) cJSON_AddNumberToObject(sensor, "quality", s->quality);
    }
    cJSON_AddItemToArray(frames, e);
  }
}

/* ------------------------------------------------------------------ */
/* META.JSON -> CaptureSummary                                         */
/* ------------------------------------------------------------------ */

void meta_capture_summary(const void *meta_in, void *out_in) {
  const cJSON *meta = meta_in;
  cJSON *item = out_in;
  if (item == NULL) return;

  /*
   * `mode` and `capturedAtMs`, NOT `kind` and `ts`.
   *
   * This read `kind` and `ts`, which META.JSON has never contained - it is a
   * kino.capture document and always was. Every listing therefore reported
   * every capture as a wiggle taken at the epoch, from fallbacks that looked
   * like deliberate defaults. The WIRE names stay as CaptureSummary has them;
   * only the keys read from the file change.
   */
  const cJSON *kind = meta ? cJSON_GetObjectItem(meta, "mode") : NULL;
  cJSON_AddStringToObject(item, "kind",
                          (cJSON_IsString(kind) && kind->valuestring) ? kind->valuestring
                                                                      : "wiggle");
  const cJSON *ts = meta ? cJSON_GetObjectItem(meta, "capturedAtMs") : NULL;
  cJSON_AddNumberToObject(item, "ts", cJSON_IsNumber(ts) ? ts->valuedouble : 0);

  cJSON *recipes = cJSON_AddArrayToObject(item, "recipeIds");
  const cJSON *src = meta ? cJSON_GetObjectItem(meta, "recipeIds") : NULL;
  if (cJSON_IsArray(src)) {
    const cJSON *r = NULL;
    cJSON_ArrayForEach(r, src) {
      if (cJSON_IsString(r)) cJSON_AddItemToArray(recipes, cJSON_CreateString(r->valuestring));
    }
  }

  const cJSON *fav = meta ? cJSON_GetObjectItem(meta, "favorite") : NULL;
  cJSON_AddBoolToObject(item, "favorite", cJSON_IsTrue(fav));
  const cJSON *res = meta ? cJSON_GetObjectItem(meta, "resolution") : NULL;
  cJSON_AddStringToObject(item, "resolution",
                          (cJSON_IsString(res) && res->valuestring) ? res->valuestring
                                                                    : "1600x1200");
  /* Additive: the frame count and status the document already carries, so a
   * listing can show a partial capture as partial rather than a client
   * discovering it on download. */
  const cJSON *fc = meta ? cJSON_GetObjectItem(meta, "frameCount") : NULL;
  cJSON_AddNumberToObject(item, "frameCount", cJSON_IsNumber(fc) ? fc->valuedouble : 0);
  const cJSON *st = meta ? cJSON_GetObjectItem(meta, "status") : NULL;
  cJSON_AddStringToObject(item, "status",
                          (cJSON_IsString(st) && st->valuestring) ? st->valuestring : "unknown");
}

long meta_frames_bytes(const void *meta_in) {
  const cJSON *meta = meta_in;
  const cJSON *frames = meta ? cJSON_GetObjectItem(meta, "frames") : NULL;
  if (!cJSON_IsArray(frames)) return -1;
  long total = 0;
  bool any = false;
  const cJSON *f;
  cJSON_ArrayForEach(f, frames) {
    const cJSON *b = cJSON_GetObjectItem(f, "bytes");
    if (!cJSON_IsNumber(b) || b->valuedouble < 0) continue;
    total += (long)b->valuedouble;
    any = true;
  }
  return any ? total : -1;
}

void meta_add_roll_calibration(void *meta_in, const char *version, const pure_cam_offset_t *cams,
                               int count) {
  cJSON *m = meta_in;
  if (m == NULL || version == NULL || version[0] == '\0' || cams == NULL || count < 1) return;
  if (count > PURE_WIGGLE_FRAMES_MAX) count = PURE_WIGGLE_FRAMES_MAX;
  for (int i = 0; i < count; i++) {
    if (!pure_cam_offset_ok(&cams[i])) return;
  }
  cJSON *meta = cJSON_AddObjectToObject(m, "meta");
  cJSON *cal = meta ? cJSON_AddObjectToObject(meta, "calibration") : NULL;
  cJSON *out = cal ? cJSON_AddObjectToObject(cal, "cams") : NULL;
  if (out == NULL) return;
  cJSON_AddStringToObject(cal, "version", version);
  for (int i = 0; i < count; i++) {
    char name[8];
    snprintf(name, sizeof name, "cam%d", i + 1);
    cJSON *c = cJSON_AddObjectToObject(out, name);
    if (c == NULL) continue;
    cJSON_AddNumberToObject(c, "x", cams[i].x);
    cJSON_AddNumberToObject(c, "y", cams[i].y);
    cJSON_AddNumberToObject(c, "rot", cams[i].rot);
  }
}

bool meta_read_calibration(const void *meta_in, pure_cam_offset_t *out) {
  if (out == NULL) return false;
  for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
    out[i].x = 0.0;
    out[i].y = 0.0;
    out[i].rot = 0.0;
  }
  const cJSON *meta = meta_in;
  const cJSON *cal = meta ? cJSON_GetObjectItem(meta, "calibration") : NULL;
  const cJSON *cams = cal ? cJSON_GetObjectItem(cal, "cams") : NULL;
  if (!cJSON_IsObject(cams)) return false;

  /* cam1..cam4, the CamId names the protocol uses (types.ts CAM_IDS), read in
   * camera order so out[0] is CAM1 - the same order the frames and the wiggle
   * sequence are in. A camera the block omits keeps its zero. */
  static const char *const NAMES[PURE_WIGGLE_FRAMES_MAX] = {"cam1", "cam2", "cam3", "cam4"};
  for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
    const cJSON *c = cJSON_GetObjectItem(cams, NAMES[i]);
    if (!cJSON_IsObject(c)) continue;
    const cJSON *x = cJSON_GetObjectItem(c, "x");
    const cJSON *y = cJSON_GetObjectItem(c, "y");
    const cJSON *rot = cJSON_GetObjectItem(c, "rot");
    if (cJSON_IsNumber(x)) out[i].x = x->valuedouble;
    if (cJSON_IsNumber(y)) out[i].y = y->valuedouble;
    if (cJSON_IsNumber(rot)) out[i].rot = rot->valuedouble;
  }
  /* The block comes off the card. One value that is not a number or is past
   * what a lens mount can be off by (1e999 parses to infinity) and the whole
   * block is refused: the photograph plays unaligned, as one with no block. */
  for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
    if (pure_cam_offset_ok(&out[i])) continue;
    for (int k = 0; k < PURE_WIGGLE_FRAMES_MAX; k++) {
      out[k].x = 0.0;
      out[k].y = 0.0;
      out[k].rot = 0.0;
    }
    return false;
  }
  return true;
}

bool meta_read_pivot(const void *meta_in, double *x, double *y) {
  const cJSON *meta = meta_in;
  const cJSON *p = meta ? cJSON_GetObjectItem(meta, "pivot") : NULL;
  if (!cJSON_IsObject(p)) return false;
  const cJSON *jx = cJSON_GetObjectItem(p, "x");
  const cJSON *jy = cJSON_GetObjectItem(p, "y");
  if (!cJSON_IsNumber(jx) || !cJSON_IsNumber(jy)) return false;
  const double fx = jx->valuedouble, fy = jy->valuedouble;
  /* A pin outside the frame is a document someone edited; NaN fails both. */
  if (!(fx >= 0.0 && fx <= 1.0 && fy >= 0.0 && fy <= 1.0)) return false;
  if (x != NULL) *x = fx;
  if (y != NULL) *y = fy;
  return true;
}

/* ------------------------------------------------------------------ */
/* Config envelope: deep merge and migration                           */
/* ------------------------------------------------------------------ */

void *meta_patch_path(const char *dotted, void *leaf_in) {
  cJSON *leaf = (cJSON *)leaf_in;
  if (leaf == NULL) return NULL;
  if (dotted == NULL || dotted[0] == '\0') {
    cJSON_Delete(leaf);
    return NULL;
  }

  /* Split by hand rather than with strtok_r: this file is compiled by the
   * host tests as strict C99, where strtok_r is not declared, and reaching
   * for a feature-test macro to get one function is worse than a pointer
   * walk. It also leaves `dotted` const, which strtok would not. */
  char buf[96];
  /* A path that does not fit is refused, not cut: a cut path names a
   * different setting, and the patch would be written there. */
  if (strlen(dotted) >= sizeof buf) {
    cJSON_Delete(leaf);
    return NULL;
  }
  snprintf(buf, sizeof buf, "%s", dotted);

  size_t n = strlen(buf);
  while (n > 0 && buf[n - 1] == '.') buf[--n] = '\0';
  const char *p = buf;
  while (*p == '.') p++;
  if (*p == '\0') {
    cJSON_Delete(leaf);
    return NULL;
  }

  cJSON *root = cJSON_CreateObject();
  if (root == NULL) {
    cJSON_Delete(leaf);
    return NULL;
  }

  cJSON *cur = root;
  for (;;) {
    const char *dot = strchr(p, '.');
    const size_t len = dot ? (size_t)(dot - p) : strlen(p);
    char key[48];
    if (len == 0 || len >= sizeof key) {
      cJSON_Delete(root);
      cJSON_Delete(leaf);
      return NULL;
    }
    memcpy(key, p, len);
    key[len] = '\0';

    if (dot == NULL) {
      cJSON_AddItemToObject(cur, key, leaf);
      return root;
    }

    cJSON *obj = cJSON_CreateObject();
    if (obj == NULL) {
      cJSON_Delete(root);
      cJSON_Delete(leaf);
      return NULL;
    }
    cJSON_AddItemToObject(cur, key, obj);
    cur = obj;

    p = dot + 1;
    while (*p == '.') p++; /* collapse a run of separators */
  }
}

void meta_merge_into(void *dst_in, const void *patch_in) {
  cJSON *dst = dst_in;
  const cJSON *patch = patch_in;
  if (dst == NULL || patch == NULL) return;
  const cJSON *item = NULL;
  cJSON_ArrayForEach(item, patch) {
    if (item->string == NULL) continue;
    cJSON *existing = cJSON_GetObjectItem(dst, item->string);
    if (cJSON_IsObject(item) && cJSON_IsObject(existing)) {
      meta_merge_into(existing, item);
      continue;
    }
    cJSON *copy = cJSON_Duplicate(item, true);
    if (copy == NULL) continue;
    if (existing != NULL) cJSON_ReplaceItemInObject(dst, item->string, copy);
    else cJSON_AddItemToObject(dst, item->string, copy);
  }
}

meta_credential_t meta_take_roll_credential(void *patch_in, char *device_id, size_t id_cap,
                                            char *token, size_t token_cap) {
  cJSON *patch = patch_in;
  if (patch == NULL || device_id == NULL || token == NULL || id_cap == 0 || token_cap == 0) {
    return META_CRED_NONE;
  }
  cJSON *roll = cJSON_GetObjectItem(patch, "roll");
  cJSON *creds = cJSON_IsObject(roll) ? cJSON_GetObjectItem(roll, "credentials") : NULL;
  if (!cJSON_IsObject(creds)) return META_CRED_NONE;
  cJSON *tok = cJSON_GetObjectItem(creds, "deviceToken");
  /* An empty token is an edit to the other fields, not a credential. */
  if (!cJSON_IsString(tok) || tok->valuestring == NULL || tok->valuestring[0] == '\0') {
    return META_CRED_NONE;
  }
  const cJSON *id = cJSON_GetObjectItem(creds, "deviceId");
  const bool id_ok = cJSON_IsString(id) && id->valuestring != NULL && id->valuestring[0] != '\0' &&
                     strlen(id->valuestring) < id_cap;
  const bool tok_ok = strlen(tok->valuestring) < token_cap;
  if (id_ok && tok_ok) {
    snprintf(device_id, id_cap, "%s", id->valuestring);
    snprintf(token, token_cap, "%s", tok->valuestring);
  }
  /* Wipe the bytes, then replace the item: the secret leaves the heap as well
   * as the document. Blank rather than delete so the object keeps its shape. */
  memset(tok->valuestring, 0, strlen(tok->valuestring));
  cJSON_ReplaceItemInObject(creds, "deviceToken", cJSON_CreateString(""));
  return (id_ok && tok_ok) ? META_CRED_OK : META_CRED_INVALID;
}

meta_migrate_result_t meta_migrate_config(void *root_in, void *defaults_in, int target_version) {
  cJSON *root = root_in;
  cJSON *defaults = defaults_in;
  if (root == NULL || defaults == NULL) return META_MIGRATE_UNSUPPORTED;

  const cJSON *ver = cJSON_GetObjectItem(root, "schemaVersion");
  /* Absent means pre-versioning. Treated as v1 rather than as corrupt: the
   * only firmware that ever wrote an unversioned envelope wrote a v1 one. */
  int from = cJSON_IsNumber(ver) ? (int)pure_num_i64(ver->valuedouble, 1, INT32_MAX) : 1;
  if (from < 1) from = 1;

  if (from > target_version) return META_MIGRATE_FROM_FUTURE;

  while (from < target_version) {
    switch (from) {
      /* case 1: migrate_v1_to_v2(root); break;   <- the shape future steps take */
      default:
        return META_MIGRATE_UNSUPPORTED;
    }
    from++;
  }

  /* Backfill: defaults are the destination, stored values are the patch, so a
   * setting the user changed always wins over its default. */
  cJSON *stored = cJSON_GetObjectItem(root, "config");
  if (cJSON_IsObject(stored)) meta_merge_into(defaults, stored);

  /* Ownership transfers here; the caller must not delete `defaults` after a
   * success. cJSON_ReplaceItemInObject frees the old child. */
  if (stored != NULL) cJSON_ReplaceItemInObject(root, "config", defaults);
  else cJSON_AddItemToObject(root, "config", defaults);

  cJSON *v = cJSON_GetObjectItem(root, "schemaVersion");
  if (cJSON_IsNumber(v)) cJSON_SetNumberValue(v, (double)target_version);
  else cJSON_AddNumberToObject(root, "schemaVersion", target_version);
  return META_MIGRATE_OK;
}
