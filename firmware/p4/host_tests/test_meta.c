/*
 * Host tests for firmware/p4/main/meta.c — META.JSON generation, the
 * META.JSON -> CaptureSummary mapping, and config-envelope migration.
 *
 * These exercise the REAL production functions against the REAL cJSON the
 * firmware links (ESP-IDF's copy, supplied by the Makefile). Nothing here
 * reimplements the mapping: a test that duplicated the algorithm would agree
 * with a wrong algorithm.
 *
 *   make -C firmware/p4/host_tests test-meta      # needs cJSON
 *
 * Two of the three mappings below have already shipped a defect. Those two
 * defects are the reason this file exists, and each has a test named for it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "meta.h"

static int checks = 0;
static int failures = 0;

#define CHECK(cond, ...)                          \
  do {                                            \
    checks++;                                     \
    if (!(cond)) {                                \
      failures++;                                 \
      printf("FAIL %s:%d: ", __FILE__, __LINE__); \
      printf(__VA_ARGS__);                        \
      printf("\n");                               \
    }                                             \
  } while (0)

/* ---- small readers, so the assertions stay about meaning ---- */

static const char *str_of(const cJSON *o, const char *key) {
  const cJSON *v = cJSON_GetObjectItem(o, key);
  return (cJSON_IsString(v) && v->valuestring) ? v->valuestring : NULL;
}
static double num_of(const cJSON *o, const char *key) {
  const cJSON *v = cJSON_GetObjectItem(o, key);
  return cJSON_IsNumber(v) ? v->valuedouble : -1.0;
}
static bool is_null(const cJSON *o, const char *key) {
  return cJSON_IsNull(cJSON_GetObjectItem(o, key));
}
static bool has(const cJSON *o, const char *key) {
  return cJSON_GetObjectItem(o, key) != NULL;
}

/* ------------------------------------------------------------------ */
/* meta_build_capture                                                  */
/* ------------------------------------------------------------------ */

static capture_report_t sample_report(void) {
  capture_report_t r;
  memset(&r, 0, sizeof r);
  r.ok = true;
  snprintf(r.id, sizeof r.id, "CAP_000042");
  snprintf(r.uuid, sizeof r.uuid, "3f2b9c11-4d8e-4a71-9f02-77c1de40ab55");
  snprintf(r.dir, sizeof r.dir, "/sdcard/KINO/CAPTURES/3f2b9c11-4d8e-4a71-9f02-77c1de40ab55");
  snprintf(r.mode, sizeof r.mode, "wiggle");
  snprintf(r.resolution, sizeof r.resolution, "1600x1200");
  snprintf(r.captured_at, sizeof r.captured_at, "2026-08-27T14:02:11+02:00");
  r.captured_at_ms = 1787839331000LL;
  r.clock_source = "host";
  r.status = "complete";
  snprintf(r.source, sizeof r.source, "shutter");
  snprintf(r.recipe_ids[0], sizeof r.recipe_ids[0], "party-neg");
  snprintf(r.recipe_ids[1], sizeof r.recipe_ids[1], "mono");
  r.recipe_id_count = 2;
  r.online = 4;
  r.stored = 4;
  r.bytes = 1043 * 1024;
  r.total_ms = 3120;
  r.spread_us = 812;
  r.request_us = 5000000;
  r.probe_ms = 4;
  r.thumbnail_ms = 11;
  r.meta_commit_ms = 7;
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    r.cam[i].attempted = true;
    r.cam[i].ok = true;
    r.cam[i].bytes = 260000 + i * 1000;
    r.cam[i].node_ms = 430 + i;
    r.cam[i].transfer_ms = 2800 + i * 10;
    r.cam[i].write_ms = 40 + i;
    r.cam[i].fire_us = 100 + i * 200;
    r.cam[i].crc = 0xdeadbeefu + (uint32_t)i;
    r.cam[i].crc_match = true;
    r.cam[i].dispatch_us = 5000100 + i * 200;
    r.cam[i].node_fb_get_us = 445000 + i;
    r.cam[i].node_frame_start_us = 990000 + i;
    r.cam[i].node_frame_age_us = 1200 + i;
    /*
     * The sync fields, POPULATED.
     *
     * sync_class was left at PURE_SYNC_NONE by memset, so meta_build_capture
     * took its four-null branch on every frame and the document-size test
     * below - the one whose comment claims "every field populated" - was
     * measuring the narrowest sync case, not the widest. The four numbers it
     * skipped are about 100 bytes across four frames.
     *
     * PURE_SYNC_OK is the case that writes all four, which is also the normal
     * case on a wired unit.
     */
    r.cam[i].sync_class = PURE_SYNC_OK;
    r.cam[i].sync_seq = 1200u + (uint32_t)i;
    r.cam[i].sync_edge_us = 988000 + i;
    r.cam[i].sync_to_cmd_us = 1500 + i;
    r.cam[i].sync_to_frame_us = 2000 + i;
    r.cam[i].frame_before_edge = false;
    /* The node's freshness verdict (#7), written on every frame. */
    r.cam[i].frame_fresh = true;
    r.cam[i].freshness_retries = 0;
    /* What the node reported it accepted. Different per camera, because the
     * whole point of a QUAD slot is that the four sensors are set apart. */
    r.cam[i].sensor.has_ae_level = true;
    r.cam[i].sensor.ae_level = i - 2; /* -2, -1, 0, 1 */
    r.cam[i].sensor.has_gain_ceiling = true;
    r.cam[i].sensor.gain_ceiling = 4 << i;
    r.cam[i].sensor.has_denoise = true;
    r.cam[i].sensor.denoise = 1;
    r.cam[i].sensor.has_sharpness = true;
    r.cam[i].sensor.sharpness = 1;
    r.cam[i].sensor.has_quality = true;
    r.cam[i].sensor.quality = 10;
  }
  return r;
}

static void test_meta_schema(void) {
  capture_report_t r = sample_report();
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "kino-d121bc", m);

  /* kino.capture v1 required fields (packages/schemas/src/media.ts). */
  CHECK(strcmp(str_of(m, "schema") ? str_of(m, "schema") : "", "kino.capture") == 0,
        "schema -> '%s'", str_of(m, "schema"));
  CHECK(num_of(m, "version") == 1, "version -> %g", num_of(m, "version"));
  CHECK(strcmp(str_of(m, "id") ? str_of(m, "id") : "", "CAP_000042") == 0, "id -> '%s'",
        str_of(m, "id"));
  CHECK(strcmp(str_of(m, "captureUuid") ? str_of(m, "captureUuid") : "",
               "3f2b9c11-4d8e-4a71-9f02-77c1de40ab55") == 0,
        "captureUuid -> '%s'", str_of(m, "captureUuid"));
  CHECK(strcmp(str_of(m, "deviceId") ? str_of(m, "deviceId") : "", "kino-d121bc") == 0,
        "deviceId -> '%s'", str_of(m, "deviceId"));
  CHECK(strcmp(str_of(m, "mode") ? str_of(m, "mode") : "", "wiggle") == 0, "mode -> '%s'",
        str_of(m, "mode"));
  CHECK(strcmp(str_of(m, "capturedAt") ? str_of(m, "capturedAt") : "",
               "2026-08-27T14:02:11+02:00") == 0,
        "capturedAt -> '%s'", str_of(m, "capturedAt"));
  CHECK(num_of(m, "frameCount") == 4, "frameCount -> %g", num_of(m, "frameCount"));
  CHECK(strcmp(str_of(m, "resolution") ? str_of(m, "resolution") : "", "1600x1200") == 0,
        "resolution -> '%s'", str_of(m, "resolution"));
  CHECK(strcmp(str_of(m, "status") ? str_of(m, "status") : "", "complete") == 0,
        "status -> '%s'", str_of(m, "status"));
  CHECK(cJSON_IsTrue(cJSON_GetObjectItem(m, "visible")), "visible should be true");
  /* rollId is null until the capture is filed into a roll - null, not absent. */
  CHECK(is_null(m, "rollId"), "rollId should be null, not absent");

  /* The two fields that make a timestamp trustworthy. capturedAtMs is what
   * MEDIA_LIST sorts on and its absence was half of the historical bug. */
  CHECK(num_of(m, "capturedAtMs") == 1787839331000.0, "capturedAtMs -> %.0f",
        num_of(m, "capturedAtMs"));
  CHECK(strcmp(str_of(m, "clockSource") ? str_of(m, "clockSource") : "", "host") == 0,
        "clockSource -> '%s'", str_of(m, "clockSource"));
  CHECK(strcmp(str_of(m, "triggeredBy") ? str_of(m, "triggeredBy") : "", "shutter") == 0,
        "triggeredBy -> '%s'", str_of(m, "triggeredBy"));

  cJSON_Delete(m);
}

static void test_meta_timing_honesty(void) {
  capture_report_t r = sample_report();
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "kino-d121bc", m);

  const cJSON *t = cJSON_GetObjectItem(m, "timing");
  CHECK(cJSON_IsObject(t), "timing must be an object");

  /*
   * THE assertion this file exists for.
   *
   * All three contract skews must be null. This firmware cannot observe
   * exposure alignment at all: the nodes expose when their command arrives
   * rather than on the trigger edge, and their rolling shutters free-run
   * (firmware/docs/history/SYNC_FEASIBILITY.md). A number in any of these fields means
   * either new hardware appeared or somebody wrote a dispatch figure into a
   * synchronization field - and only one of those may happen quietly.
   */
  CHECK(is_null(t, "gpioTriggerSkewUs"), "gpioTriggerSkewUs MUST be null");
  CHECK(is_null(t, "vsyncPhaseSkewUs"), "vsyncPhaseSkewUs MUST be null");
  CHECK(is_null(t, "effectiveExposureSkewUs"), "effectiveExposureSkewUs MUST be null");

  /* Null without a reason is indistinguishable from "this build has no such
   * concept", which is the wrong message: it was measured-and-unavailable. */
  const char *why = str_of(t, "unavailableReason");
  CHECK(why != NULL && strlen(why) > 20, "unavailableReason must explain, got '%s'",
        why ? why : "(absent)");

  /* Dispatch spread is reported, under its own name, as a real number - and
   * must not have leaked into any of the three above. */
  CHECK(num_of(t, "dispatchSpreadUs") == 812, "dispatchSpreadUs -> %g",
        num_of(t, "dispatchSpreadUs"));
  CHECK(!has(t, "skewUs"), "there must be no bare 'skewUs' field");
  CHECK(!has(t, "exposureSkewUs"), "there must be no 'exposureSkewUs' field");

  /* Phase durations for bring-up. */
  CHECK(num_of(t, "probeMs") == 4, "probeMs -> %g", num_of(t, "probeMs"));
  CHECK(num_of(t, "thumbnailMs") == 11, "thumbnailMs -> %g", num_of(t, "thumbnailMs"));
  CHECK(num_of(t, "metaCommitMs") == 7, "metaCommitMs -> %g", num_of(t, "metaCommitMs"));
  CHECK(num_of(t, "totalMs") == 3120, "totalMs -> %g", num_of(t, "totalMs"));

  cJSON_Delete(m);
}

static void test_meta_frames(void) {
  capture_report_t r = sample_report();
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "dev", m);

  const cJSON *frames = cJSON_GetObjectItem(m, "frames");
  CHECK(cJSON_IsArray(frames), "frames must be an array");
  CHECK(cJSON_GetArraySize(frames) == 4, "frames -> %d entries", cJSON_GetArraySize(frames));

  const cJSON *f0 = cJSON_GetArrayItem(frames, 0);
  CHECK(strcmp(str_of(f0, "cam") ? str_of(f0, "cam") : "", "cam1") == 0, "frames[0].cam -> '%s'",
        str_of(f0, "cam"));
  CHECK(strcmp(str_of(f0, "file") ? str_of(f0, "file") : "", "C1.JPG") == 0,
        "frames[0].file -> '%s'", str_of(f0, "file"));
  CHECK(num_of(f0, "bytes") == 260000, "frames[0].bytes -> %g", num_of(f0, "bytes"));
  /* CRC as lowercase 8-hex, the same convention the capture path uses. */
  const char *crc = str_of(f0, "crc32");
  CHECK(crc != NULL && strlen(crc) == 8, "frames[0].crc32 -> '%s' (want 8 hex chars)",
        crc ? crc : "(absent)");
  CHECK(crc != NULL && strcmp(crc, "deadbeef") == 0, "frames[0].crc32 -> '%s'", crc ? crc : "");
  /* Node timing, present so the stale-frame check can be done from the card
   * alone with no live KDP session. */
  CHECK(num_of(f0, "nodeFbGetUs") == 445000, "frames[0].nodeFbGetUs -> %g",
        num_of(f0, "nodeFbGetUs"));
  CHECK(num_of(f0, "nodeFrameStartUs") == 990000, "frames[0].nodeFrameStartUs -> %g",
        num_of(f0, "nodeFrameStartUs"));
  CHECK(num_of(f0, "nodeFrameAgeUs") == 1200, "frames[0].nodeFrameAgeUs -> %g",
        num_of(f0, "nodeFrameAgeUs"));
  /* Node timing must not be named as exposure anything. */
  CHECK(!has(f0, "exposureUs"), "frames[0] must not claim an exposure time");

  cJSON_Delete(m);
}

/*
 * The `sensor` object: what the node reported it ACCEPTED, per frame.
 *
 * This is the record that makes a photograph say what its sensor was told.
 * Two properties matter and neither is obvious from reading meta.c: the
 * cameras must not share one object (a QUAD slot exists to set them apart),
 * and a camera that was never set must have NO object rather than an object
 * full of zeros - aeLevel 0 and denoise 0 are both real settings.
 */
static void test_meta_sensor(void) {
  capture_report_t r = sample_report();
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "dev", m);

  const cJSON *frames = cJSON_GetObjectItem(m, "frames");
  const cJSON *f0 = cJSON_GetArrayItem(frames, 0);
  const cJSON *s0 = cJSON_GetObjectItem(f0, "sensor");
  CHECK(cJSON_IsObject(s0), "frames[0].sensor must be an object");
  CHECK(num_of(s0, "aeLevel") == -2, "frames[0].sensor.aeLevel -> %g", num_of(s0, "aeLevel"));
  CHECK(num_of(s0, "gainCeiling") == 4, "frames[0].sensor.gainCeiling -> %g",
        num_of(s0, "gainCeiling"));
  CHECK(num_of(s0, "denoise") == 1, "frames[0].sensor.denoise -> %g", num_of(s0, "denoise"));
  CHECK(num_of(s0, "sharpness") == 1, "frames[0].sensor.sharpness -> %g",
        num_of(s0, "sharpness"));
  /* The SENSOR scale, 5..63 where lower is better - not a 60..95 percentage.
   * A value in 60..95 here would mean the conversion was skipped somewhere. */
  CHECK(num_of(s0, "quality") == 10, "frames[0].sensor.quality -> %g", num_of(s0, "quality"));

  /* Per camera, not per capture. */
  const cJSON *s2 = cJSON_GetObjectItem(cJSON_GetArrayItem(frames, 2), "sensor");
  CHECK(num_of(s2, "aeLevel") == 0, "frames[2].sensor.aeLevel -> %g", num_of(s2, "aeLevel"));
  CHECK(num_of(s2, "gainCeiling") == 16, "frames[2].sensor.gainCeiling -> %g",
        num_of(s2, "gainCeiling"));

  /* aeLevel 0 on cam3 is a real setting and must be written, not dropped as
   * a falsy value - the flag is what decides, never the number. */
  CHECK(has(s2, "aeLevel"), "an applied aeLevel of 0 must still be recorded");

  cJSON_Delete(m);
}

static void test_meta_sensor_omitted(void) {
  /* A node that has never been given a setting. The object must be absent
   * rather than zeroed: five zeros read as five deliberate settings, and this
   * document is the only description of the photograph that leaves the card. */
  capture_report_t r = sample_report();
  memset(&r.cam[1].sensor, 0, sizeof r.cam[1].sensor);
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "dev", m);
  const cJSON *f1 = cJSON_GetArrayItem(cJSON_GetObjectItem(m, "frames"), 1);
  CHECK(!has(f1, "sensor"), "no applied setting means no sensor object");
  /* The siblings still have theirs - one camera being unset must not blank
   * the rest. */
  const cJSON *f0 = cJSON_GetArrayItem(cJSON_GetObjectItem(m, "frames"), 0);
  CHECK(has(f0, "sensor"), "cam1 keeps its sensor object");
  cJSON_Delete(m);
}

static void test_meta_sensor_partial_fields(void) {
  /* Only some knobs were ever applied - a node whose driver has no denoise
   * setter, or a P4 that has only ever sent a quality. The fields that were
   * not applied must be absent, not zero. */
  capture_report_t r = sample_report();
  memset(&r.cam[0].sensor, 0, sizeof r.cam[0].sensor);
  r.cam[0].sensor.has_quality = true;
  r.cam[0].sensor.quality = 12;
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "dev", m);
  const cJSON *s0 = cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(m, "frames"), 0),
                                        "sensor");
  CHECK(cJSON_IsObject(s0), "a single applied field still writes the object");
  CHECK(num_of(s0, "quality") == 12, "sensor.quality -> %g", num_of(s0, "quality"));
  CHECK(!has(s0, "aeLevel"), "an unapplied aeLevel must be absent, not 0");
  CHECK(!has(s0, "denoise"), "an unapplied denoise must be absent, not 0");
  CHECK(!has(s0, "gainCeiling"), "an unapplied gainCeiling must be absent, not 0");
  CHECK(!has(s0, "sharpness"), "an unapplied sharpness must be absent, not 0");
  cJSON_Delete(m);
}

static void test_meta_sensor_on_failed_frame(void) {
  /* A frame that never arrived was still exposed at these settings, and on a
   * partial capture that is exactly what someone is trying to work out. */
  capture_report_t r = sample_report();
  r.stored = 3;
  r.status = "partial";
  r.cam[2].ok = false;
  snprintf(r.cam[2].err, sizeof r.cam[2].err, "link died at 41%% of 260000 B");
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "dev", m);
  const cJSON *f2 = cJSON_GetArrayItem(cJSON_GetObjectItem(m, "frames"), 2);
  CHECK(is_null(f2, "file"), "the frame still failed");
  CHECK(has(f2, "sensor"), "a failed frame still records what its sensor was set to");
  cJSON_Delete(m);
}

static void test_meta_partial(void) {
  /* A partial capture: cam3 failed. The frame must be present with a null
   * file and a reason, not omitted - a consumer that sees three entries and
   * no fourth cannot tell "not fitted" from "failed". */
  capture_report_t r = sample_report();
  r.stored = 3;
  r.status = "partial";
  r.cam[2].ok = false;
  r.cam[2].crc_match = false;
  snprintf(r.cam[2].err, sizeof r.cam[2].err, "link died at 41%% of 260000 B");

  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "dev", m);

  CHECK(num_of(m, "frameCount") == 3, "partial frameCount -> %g", num_of(m, "frameCount"));
  CHECK(strcmp(str_of(m, "status") ? str_of(m, "status") : "", "partial") == 0,
        "partial status -> '%s'", str_of(m, "status"));

  const cJSON *frames = cJSON_GetObjectItem(m, "frames");
  CHECK(cJSON_GetArraySize(frames) == 4, "a partial capture still lists 4 attempted frames");
  const cJSON *f2 = cJSON_GetArrayItem(frames, 2);
  CHECK(is_null(f2, "file"), "failed frame's file must be null");
  const char *err = str_of(f2, "error");
  CHECK(err != NULL && strlen(err) > 0, "failed frame must carry a reason");
  CHECK(!has(f2, "crc32"), "failed frame must not report a checksum it does not have");

  cJSON_Delete(m);
}

static void test_meta_not_attempted(void) {
  /* Cameras that were never asked are omitted entirely: an unfitted socket is
   * not a failure and listing it as one would make every bench capture look
   * broken. */
  capture_report_t r = sample_report();
  r.online = 1;
  r.stored = 1;
  for (int i = 1; i < CAPTURE_CAMS; i++) {
    r.cam[i].attempted = false;
    r.cam[i].ok = false;
  }
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "dev", m);
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(m, "frames")) == 1,
        "only attempted cameras appear -> %d",
        cJSON_GetArraySize(cJSON_GetObjectItem(m, "frames")));
  cJSON_Delete(m);
}

static void test_meta_unset_clock(void) {
  capture_report_t r = sample_report();
  r.clock_source = "unset";
  r.captured_at_ms = 12345000;
  snprintf(r.captured_at, sizeof r.captured_at, "1970-01-01T03:25:45+00:00");
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "dev", m);
  /* An unset clock still writes a syntactically valid timestamp AND says it is
   * unset. Both halves matter: the schema requires capturedAt, and a consumer
   * needs to know not to trust it. */
  CHECK(strcmp(str_of(m, "clockSource") ? str_of(m, "clockSource") : "", "unset") == 0,
        "clockSource -> '%s'", str_of(m, "clockSource"));
  CHECK(str_of(m, "capturedAt") != NULL && strlen(str_of(m, "capturedAt")) == 25,
        "capturedAt must still be a valid 25-char timestamp");
  cJSON_Delete(m);
}

static void test_meta_survives_null(void) {
  /* Defensive: neither argument may crash the builder. */
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(NULL, "dev", m);
  CHECK(cJSON_GetArraySize(m) == 0, "NULL report should write nothing");
  cJSON_Delete(m);
  capture_report_t r = sample_report();
  meta_build_capture(&r, "dev", NULL); /* must not crash */
  meta_build_capture(&r, NULL, NULL);  /* must not crash */

  /* A post-condition rather than CHECK(true): surviving the NULL calls means
   * the builder still builds afterwards, not merely that the process is still
   * running. A crash would not have reached either line. */
  cJSON *after = cJSON_CreateObject();
  meta_build_capture(&r, "dev", after);
  CHECK(str_of(after, "schema") != NULL &&
            strcmp(str_of(after, "schema"), "kino.capture") == 0,
        "the builder still works after the NULL calls -> '%s'",
        str_of(after, "schema") ? str_of(after, "schema") : "(absent)");
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(after, "frames")) == CAPTURE_CAMS,
        "and still writes every frame -> %d",
        cJSON_GetArraySize(cJSON_GetObjectItem(after, "frames")));
  cJSON_Delete(after);
}

/*
 * How big the document the gallery has to read actually is.
 *
 * gallery.c reads META.JSON into a fixed buffer and, for the sort, strstr's a
 * 512-byte head of it. Both bounds were guesses and one of them was wrong: at
 * 1024 bytes every capture with more than one frame was truncated, cJSON_Parse
 * returned NULL, and the tile lost its label, its mode and its frame count.
 * The sizes belong in a test rather than in a comment, because the document
 * grows whenever a field is added to meta.c and nothing else would notice.
 *
 * Where it stands today, measured rather than estimated: a four-frame document
 * with every field populated is 2477 bytes, so 1619 bytes of the 4096 are
 * still free. The test prints the figure on every run.
 *
 * That figure was 1787 and it was wrong twice over. sample_report() left
 * sync_class at PURE_SYNC_NONE, so every frame took meta_build_capture's
 * four-null sync branch and the "every field populated" claim measured the
 * NARROWEST sync case - about 100 bytes light across four frames. And the
 * document has since gained `look` / `looksMixed` (the portable look name,
 * firmware-contract D1) at the top and `frameFresh` / `freshnessRetries` per
 * frame. Both are now populated here, so the number is the real widest.
 *
 * The `sensor` object is the largest per-frame addition so far. At its widest -
 * `,"sensor":{"aeLevel":-2,"gainCeiling":128,"denoise":8,"sharpness":-3,"quality":63}`
 * - it is 83 bytes, so four frames cost at most 332. Against 1619 free that
 * is 21 per cent of the remaining headroom for ONE object, which is the
 * number to remember before the next per-frame field: about four more of this
 * size reach the buffer, not seven. gallery.c's buffer is not this file's to
 * change.
 */
static void test_meta_document_size(void) {
  capture_report_t r = sample_report(); /* four frames, every field populated */
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "kino-d121bc", m);
  char *text = cJSON_PrintUnformatted(m);
  CHECK(text != NULL, "a four-frame document serialises");
  const size_t len = text != NULL ? strlen(text) : 0;

  /* Printed on every run, not only on failure. The figure in the comment
   * above went stale twice because nothing made it visible. */
  printf("meta: four frames, every field populated = %u B (%u free of 4096)\n",
         (unsigned)len, (unsigned)(4096 - len));
  CHECK(len < 4096, "four frames must fit gallery.c's 4096-byte buffer -> %u B",
        (unsigned)len);
  /* The lower bound is the defect, kept as an assertion: a four-frame document
   * does NOT fit 1024 bytes, which is why the old buffer failed. If this ever
   * passes, the document shrank and the reason for 4096 needs re-reading. */
  CHECK(len > 1024, "four frames must NOT fit the old 1024-byte buffer -> %u B",
        (unsigned)len);

  /* capture_taken_ms() strstr's the first 512 bytes for the sort key. Past
   * that and a capture sorts at time 0, which puts the newest picture on the
   * card at the end of the list. */
  const char *k = text != NULL ? strstr(text, "capturedAtMs") : NULL;
  CHECK(k != NULL, "capturedAtMs is present in the document");
  CHECK(k != NULL && (size_t)(k - text) < 512,
        "capturedAtMs must land in the first 512 bytes -> offset %u",
        k != NULL ? (unsigned)(k - text) : 0u);

  if (text != NULL) cJSON_free(text);
  cJSON_Delete(m);
}

/* ------------------------------------------------------------------ */
/* meta_capture_summary — the historical bug                           */
/* ------------------------------------------------------------------ */

static void test_summary_reads_real_keys(void) {
  /*
   * THE regression test for the shipped defect.
   *
   * The reader looked for `kind` and `ts`. META.JSON has never contained
   * either - it is a kino.capture document carrying `mode` and `capturedAtMs`.
   * Every listing therefore reported every capture as a wiggle taken at the
   * epoch, and the fallbacks made it look deliberate.
   *
   * A document with the RIGHT keys must produce the right summary...
   */
  cJSON *meta = cJSON_Parse(
      "{\"schema\":\"kino.capture\",\"version\":1,\"mode\":\"quad\","
      "\"capturedAtMs\":1787839331000,\"resolution\":\"2048x1536\","
      "\"frameCount\":4,\"status\":\"complete\",\"favorite\":true}");
  CHECK(meta != NULL, "fixture should parse");
  cJSON *out = cJSON_CreateObject();
  meta_capture_summary(meta, out);

  CHECK(strcmp(str_of(out, "kind") ? str_of(out, "kind") : "", "quad") == 0,
        "kind must come from `mode` -> '%s'", str_of(out, "kind"));
  CHECK(num_of(out, "ts") == 1787839331000.0, "ts must come from `capturedAtMs` -> %.0f",
        num_of(out, "ts"));
  CHECK(strcmp(str_of(out, "resolution") ? str_of(out, "resolution") : "", "2048x1536") == 0,
        "resolution -> '%s'", str_of(out, "resolution"));
  CHECK(cJSON_IsTrue(cJSON_GetObjectItem(out, "favorite")), "favorite -> true");
  CHECK(num_of(out, "frameCount") == 4, "frameCount -> %g", num_of(out, "frameCount"));
  CHECK(strcmp(str_of(out, "status") ? str_of(out, "status") : "", "complete") == 0,
        "status -> '%s'", str_of(out, "status"));
  cJSON_Delete(out);
  cJSON_Delete(meta);
}

static void test_summary_ignores_wrong_keys(void) {
  /* ...and a document carrying ONLY the old wrong keys must NOT be believed.
   * If the reader ever regresses to `kind`/`ts` this fails, which is the
   * point: the previous bug was invisible precisely because the fallbacks
   * looked like intended defaults. */
  cJSON *meta = cJSON_Parse("{\"kind\":\"quad\",\"ts\":1787839331000}");
  CHECK(meta != NULL, "fixture should parse");
  cJSON *out = cJSON_CreateObject();
  meta_capture_summary(meta, out);
  CHECK(strcmp(str_of(out, "kind") ? str_of(out, "kind") : "", "wiggle") == 0,
        "a doc with only the OLD keys must fall back, not be trusted -> '%s'",
        str_of(out, "kind"));
  CHECK(num_of(out, "ts") == 0, "ts from the old key must not be believed -> %g",
        num_of(out, "ts"));
  cJSON_Delete(out);
  cJSON_Delete(meta);
}

static void test_summary_degrades(void) {
  /* A capture whose metadata is gone is still listed, with less to say. */
  cJSON *out = cJSON_CreateObject();
  meta_capture_summary(NULL, out);
  CHECK(strcmp(str_of(out, "kind") ? str_of(out, "kind") : "", "wiggle") == 0,
        "NULL meta -> default kind");
  CHECK(num_of(out, "ts") == 0, "NULL meta -> ts 0");
  CHECK(cJSON_IsArray(cJSON_GetObjectItem(out, "recipeIds")),
        "recipeIds must be an array even with no metadata");
  CHECK(cJSON_IsFalse(cJSON_GetObjectItem(out, "favorite")), "NULL meta -> favorite false");
  CHECK(str_of(out, "resolution") != NULL, "NULL meta -> a resolution string, not absent");
  cJSON_Delete(out);

  /* Wrong TYPES must not be trusted either - a string where a number belongs
   * is a corrupt file, not a value. */
  cJSON *bad = cJSON_Parse("{\"mode\":42,\"capturedAtMs\":\"nope\",\"favorite\":\"yes\"}");
  CHECK(bad != NULL, "fixture should parse");
  cJSON *out2 = cJSON_CreateObject();
  meta_capture_summary(bad, out2);
  CHECK(strcmp(str_of(out2, "kind") ? str_of(out2, "kind") : "", "wiggle") == 0,
        "numeric mode must not be used as a string");
  CHECK(num_of(out2, "ts") == 0, "string capturedAtMs must not be used as a number");
  CHECK(cJSON_IsFalse(cJSON_GetObjectItem(out2, "favorite")),
        "string favorite must not be truthy");
  cJSON_Delete(out2);
  cJSON_Delete(bad);

  /* Empty object: every field present with its default. */
  cJSON *empty = cJSON_Parse("{}");
  cJSON *out3 = cJSON_CreateObject();
  meta_capture_summary(empty, out3);
  CHECK(has(out3, "kind") && has(out3, "ts") && has(out3, "resolution") &&
            has(out3, "favorite") && has(out3, "recipeIds"),
        "an empty document still yields a complete summary");
  cJSON_Delete(out3);
  cJSON_Delete(empty);
}

static void test_frames_bytes(void) {
  /* A failed lens has no `bytes`; the three that stored still count. */
  cJSON *meta = cJSON_Parse(
      "{\"frames\":[{\"cam\":\"cam1\",\"bytes\":201000},{\"cam\":\"cam2\",\"bytes\":198500},"
      "{\"cam\":\"cam3\"},{\"cam\":\"cam4\",\"bytes\":\"big\"}]}");
  CHECK(meta != NULL, "fixture should parse");
  CHECK(meta_frames_bytes(meta) == 399500, "sum of numeric bytes -> %ld", meta_frames_bytes(meta));
  cJSON_Delete(meta);

  /* No sizes to read: -1, so MEDIA_LIST asks the card. */
  CHECK(meta_frames_bytes(NULL) == -1, "NULL meta -> -1");
  cJSON *bench = cJSON_Parse("{\"jpegBytes\":120000}");
  CHECK(meta_frames_bytes(bench) == -1, "no frames array -> -1");
  cJSON_Delete(bench);
  cJSON *none = cJSON_Parse("{\"frames\":[{\"cam\":\"cam1\"}]}");
  CHECK(meta_frames_bytes(none) == -1, "frames without bytes -> -1");
  cJSON_Delete(none);
}

static void test_summary_recipes(void) {
  cJSON *meta = cJSON_Parse("{\"recipeIds\":[\"a\",\"b\",7,null,\"c\"]}");
  cJSON *out = cJSON_CreateObject();
  meta_capture_summary(meta, out);
  const cJSON *ids = cJSON_GetObjectItem(out, "recipeIds");
  /* Non-strings are dropped rather than coerced: a recipe id is a string and
   * a 7 in that array is a corrupt file. */
  CHECK(cJSON_GetArraySize(ids) == 3, "only string recipe ids survive -> %d",
        cJSON_GetArraySize(ids));
  cJSON_Delete(out);
  cJSON_Delete(meta);
}

/* ------------------------------------------------------------------ */
/* meta_merge_into                                                     */
/* ------------------------------------------------------------------ */

/**
 * meta_patch_path: how every control on the device writes its setting.
 *
 * The regression these guard is specific. The first version of the nesting
 * dropped the FIRST path segment, so "body.sounds.ui" built
 * {"sounds":{"ui":...}} - which merges into the config root without error and
 * writes a key nothing reads. The screen would have looked correct, the
 * toggle would have moved, and the setting would have done nothing.
 */
static void test_patch_path(void) {
  /* 95 characters fit the path buffer, 96 do not. The longer one used to be
   * cut to 95 and written to the setting that prefix names. */
  char longpath[98];
  memset(longpath, 'a', sizeof longpath);
  /* Segments under the 47-character key limit, so only the total length is
   * under test. */
  longpath[1] = '.';
  longpath[41] = '.';
  longpath[81] = '.';
  longpath[95] = '\0';
  cJSON *fit = meta_patch_path(longpath, cJSON_CreateNumber(1));
  CHECK(fit != NULL, "a 95-character path builds");
  cJSON_Delete(fit);
  longpath[95] = 'a';
  longpath[96] = '\0';
  CHECK(meta_patch_path(longpath, cJSON_CreateNumber(1)) == NULL,
        "a path longer than the buffer is refused, not truncated");

  /* One segment: the whole patch is the leaf under its own key. */
  cJSON *p1 = meta_patch_path("mode", cJSON_CreateString("quad"));
  CHECK(p1 != NULL, "single-segment path builds");
  CHECK(str_of(p1, "mode") != NULL && strcmp(str_of(p1, "mode"), "quad") == 0,
        "single segment lands at the root -> %s", str_of(p1, "mode") ? str_of(p1, "mode") : "(null)");
  cJSON_Delete(p1);

  /* Three segments, and the first one is the one that used to vanish. */
  cJSON *p3 = meta_patch_path("body.sounds.ui", cJSON_CreateBool(false));
  CHECK(p3 != NULL, "three-segment path builds");
  const cJSON *body = cJSON_GetObjectItem(p3, "body");
  CHECK(cJSON_IsObject(body), "first segment 'body' is present");
  const cJSON *sounds = cJSON_GetObjectItem(body, "sounds");
  CHECK(cJSON_IsObject(sounds), "middle segment 'sounds' is present");
  const cJSON *ui = cJSON_GetObjectItem(sounds, "ui");
  CHECK(cJSON_IsBool(ui) && !cJSON_IsTrue(ui), "leaf value at the bottom");
  CHECK(cJSON_GetObjectItem(p3, "sounds") == NULL,
        "the leaf is NOT hoisted to the root - the bug this test exists for");
  cJSON_Delete(p3);

  /* A four-segment path, which is what the LOOK screen writes per slot. */
  cJSON *p4 = meta_patch_path("quad.slots.cam3.colorMode", cJSON_CreateString("mono"));
  const cJSON *slot = cJSON_GetObjectItem(
      cJSON_GetObjectItem(cJSON_GetObjectItem(p4, "quad"), "slots"), "cam3");
  CHECK(slot != NULL && str_of(slot, "colorMode") != NULL &&
            strcmp(str_of(slot, "colorMode"), "mono") == 0,
        "four segments nest in order");
  cJSON_Delete(p4);

  /* Merging a patch must leave every sibling alone - that is the whole point
   * of patching rather than replacing the object. */
  cJSON *cfg = cJSON_Parse("{\"body\":{\"sounds\":{\"ui\":true,\"save\":true},\"sleepS\":120}}");
  cJSON *patch = meta_patch_path("body.sounds.ui", cJSON_CreateBool(false));
  meta_merge_into(cfg, patch);
  const cJSON *cb = cJSON_GetObjectItem(cfg, "body");
  const cJSON *cs = cJSON_GetObjectItem(cb, "sounds");
  CHECK(!cJSON_IsTrue(cJSON_GetObjectItem(cs, "ui")), "target setting changed");
  CHECK(cJSON_IsTrue(cJSON_GetObjectItem(cs, "save")), "sibling setting untouched");
  CHECK(num_of(cb, "sleepS") == 120, "unrelated branch untouched -> %g", num_of(cb, "sleepS"));
  cJSON_Delete(cfg);
  cJSON_Delete(patch);

  /* Degenerate paths return NULL rather than an empty object, so a caller
   * cannot merge "nothing" and believe it wrote something. */
  CHECK(meta_patch_path("", cJSON_CreateBool(true)) == NULL, "empty path refused");
  CHECK(meta_patch_path("...", cJSON_CreateBool(true)) == NULL, "separators-only path refused");
  CHECK(meta_patch_path("a.b", NULL) == NULL, "null leaf refused");
}

static void test_take_roll_credential(void) {
  /* Bench 2026-09-02: Studio's SET_CONFIG roll.credentials merged into config
   * where nothing read it, and the token sat in the NVS envelope. */
  char id[64], tok[48];
  cJSON *p0 = cJSON_Parse("{\"network\":{\"apiBase\":\"http://h\"}}");
  CHECK(meta_take_roll_credential(p0, id, sizeof id, tok, sizeof tok) == META_CRED_NONE,
        "no roll branch: nothing taken");
  cJSON_Delete(p0);

  cJSON *p1 = cJSON_Parse("{\"roll\":{\"credentials\":{\"deviceId\":\"dev_x\",\"deviceToken\":\"kdt_secret\",\"serverUrl\":\"http://h\"}}}");
  CHECK(meta_take_roll_credential(p1, id, sizeof id, tok, sizeof tok) == META_CRED_OK, "credential taken");
  CHECK(strcmp(id, "dev_x") == 0, "device id copied: %s", id);
  CHECK(strcmp(tok, "kdt_secret") == 0, "token copied");
  const cJSON *c1 = cJSON_GetObjectItem(cJSON_GetObjectItem(p1, "roll"), "credentials");
  CHECK(str_of(c1, "deviceToken") != NULL && strcmp(str_of(c1, "deviceToken"), "") == 0,
        "token blanked in the patch");
  CHECK(strcmp(str_of(c1, "deviceId"), "dev_x") == 0, "id stays in the patch");
  CHECK(strcmp(str_of(c1, "serverUrl"), "http://h") == 0, "siblings untouched");
  char *printed = cJSON_PrintUnformatted(p1);
  CHECK(printed != NULL && strstr(printed, "kdt_secret") == NULL, "the secret is gone from the document");
  free(printed);
  cJSON_Delete(p1);

  cJSON *p2 = cJSON_Parse("{\"roll\":{\"credentials\":{\"deviceToken\":\"kdt_only\"}}}");
  CHECK(meta_take_roll_credential(p2, id, sizeof id, tok, sizeof tok) == META_CRED_INVALID,
        "a token without an id is invalid");
  const cJSON *c2 = cJSON_GetObjectItem(cJSON_GetObjectItem(p2, "roll"), "credentials");
  CHECK(strcmp(str_of(c2, "deviceToken"), "") == 0, "and is blanked anyway");
  cJSON_Delete(p2);

  char big[600];
  memset(big, 'a', sizeof big - 1);
  big[sizeof big - 1] = '\0';
  char doc[720];
  snprintf(doc, sizeof doc, "{\"roll\":{\"credentials\":{\"deviceId\":\"dev_x\",\"deviceToken\":\"%s\"}}}", big);
  cJSON *p3 = cJSON_Parse(doc);
  CHECK(meta_take_roll_credential(p3, id, sizeof id, tok, sizeof tok) == META_CRED_INVALID,
        "an oversized token is refused");
  const cJSON *c3 = cJSON_GetObjectItem(cJSON_GetObjectItem(p3, "roll"), "credentials");
  CHECK(strcmp(str_of(c3, "deviceToken"), "") == 0, "and blanked");
  cJSON_Delete(p3);

  cJSON *p4 = cJSON_Parse("{\"roll\":{\"credentials\":{\"deviceId\":\"dev_x\",\"deviceToken\":\"\"}}}");
  CHECK(meta_take_roll_credential(p4, id, sizeof id, tok, sizeof tok) == META_CRED_NONE,
        "an empty token is an edit, not a credential");
  cJSON_Delete(p4);
}

static void test_merge(void) {
  /* Deep merge: nested objects recurse, scalars replace. */
  cJSON *dst = cJSON_Parse("{\"a\":1,\"n\":{\"x\":1,\"y\":2},\"keep\":\"me\"}");
  cJSON *patch = cJSON_Parse("{\"a\":2,\"n\":{\"y\":9,\"z\":3}}");
  meta_merge_into(dst, patch);
  CHECK(num_of(dst, "a") == 2, "scalar replaced -> %g", num_of(dst, "a"));
  const cJSON *n = cJSON_GetObjectItem(dst, "n");
  CHECK(num_of(n, "x") == 1, "sibling preserved through a nested merge -> %g", num_of(n, "x"));
  CHECK(num_of(n, "y") == 9, "nested scalar replaced -> %g", num_of(n, "y"));
  CHECK(num_of(n, "z") == 3, "nested key added -> %g", num_of(n, "z"));
  CHECK(str_of(dst, "keep") != NULL, "untouched key preserved");
  cJSON_Delete(dst);
  cJSON_Delete(patch);

  /* Arrays replace whole - there is no key to match elements on, and a
   * half-merged array is worse than either outcome. */
  cJSON *d2 = cJSON_Parse("{\"arr\":[1,2,3]}");
  cJSON *p2 = cJSON_Parse("{\"arr\":[9]}");
  meta_merge_into(d2, p2);
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(d2, "arr")) == 1,
        "array replaced whole -> %d", cJSON_GetArraySize(cJSON_GetObjectItem(d2, "arr")));
  cJSON_Delete(d2);
  cJSON_Delete(p2);

  /* An object replacing a scalar, and vice versa - type changes must not
   * silently merge into nonsense. */
  cJSON *d3 = cJSON_Parse("{\"v\":1}");
  cJSON *p3 = cJSON_Parse("{\"v\":{\"deep\":1}}");
  meta_merge_into(d3, p3);
  CHECK(cJSON_IsObject(cJSON_GetObjectItem(d3, "v")), "scalar becomes object");
  cJSON_Delete(d3);
  cJSON_Delete(p3);

  /* A NULL patch must leave the target exactly as it was. Emptying it, or
   * dropping a branch, would look identical to a merge that "worked" at the
   * call site - config_store writes the envelope back either way. */
  cJSON *d4 = cJSON_Parse("{\"a\":1,\"n\":{\"x\":2},\"s\":\"keep\"}");
  meta_merge_into(d4, NULL);
  CHECK(num_of(d4, "a") == 1, "NULL patch leaves a scalar -> %g", num_of(d4, "a"));
  CHECK(num_of(cJSON_GetObjectItem(d4, "n"), "x") == 2, "NULL patch leaves a nested key -> %g",
        num_of(cJSON_GetObjectItem(d4, "n"), "x"));
  CHECK(str_of(d4, "s") != NULL && strcmp(str_of(d4, "s"), "keep") == 0,
        "NULL patch leaves a string -> '%s'", str_of(d4, "s") ? str_of(d4, "s") : "(absent)");
  CHECK(cJSON_GetArraySize(d4) == 3, "NULL patch adds and removes nothing -> %d keys",
        cJSON_GetArraySize(d4));
  cJSON_Delete(d4);

  meta_merge_into(NULL, NULL); /* must not crash */
}

/* ------------------------------------------------------------------ */
/* meta_migrate_config                                                 */
/* ------------------------------------------------------------------ */

static cJSON *defaults_v1(void) {
  return cJSON_Parse(
      "{\"mode\":\"wiggle\",\"wiggle\":{\"resolution\":\"1600x1200\",\"jpegQuality\":85},"
      "\"body\":{\"sleepS\":120,\"autoDimS\":30}}");
}

static void test_migrate_current(void) {
  /* Current schema loads unchanged, and user values survive. */
  cJSON *root = cJSON_Parse(
      "{\"schemaVersion\":1,\"device\":\"kino-x\",\"configRevision\":7,"
      "\"config\":{\"mode\":\"quad\",\"body\":{\"sleepS\":300}}}");
  const meta_migrate_result_t res = meta_migrate_config(root, defaults_v1(), 1);
  CHECK(res == META_MIGRATE_OK, "current schema -> %d", res);

  const cJSON *cfg = cJSON_GetObjectItem(root, "config");
  CHECK(strcmp(str_of(cfg, "mode") ? str_of(cfg, "mode") : "", "quad") == 0,
        "the USER's mode must win over the default -> '%s'", str_of(cfg, "mode"));
  const cJSON *body = cJSON_GetObjectItem(cfg, "body");
  CHECK(num_of(body, "sleepS") == 300, "the user's sleepS must win -> %g",
        num_of(body, "sleepS"));
  /* Backfill: a key the stored envelope never had appears from defaults. */
  CHECK(num_of(body, "autoDimS") == 30, "missing key backfilled -> %g",
        num_of(body, "autoDimS"));
  const cJSON *wig = cJSON_GetObjectItem(cfg, "wiggle");
  CHECK(wig != NULL && num_of(wig, "jpegQuality") == 85,
        "a whole missing subtree is backfilled");
  CHECK(num_of(root, "schemaVersion") == 1, "schemaVersion stamped -> %g",
        num_of(root, "schemaVersion"));
  cJSON_Delete(root);
}

static void test_migrate_unversioned(void) {
  /* No schemaVersion means pre-versioning, which only ever meant v1. Treated
   * as v1 rather than as corrupt, so an early unit keeps its settings. */
  cJSON *root = cJSON_Parse("{\"config\":{\"mode\":\"single\"}}");
  const meta_migrate_result_t res = meta_migrate_config(root, defaults_v1(), 1);
  CHECK(res == META_MIGRATE_OK, "unversioned -> %d", res);
  const cJSON *cfg = cJSON_GetObjectItem(root, "config");
  CHECK(strcmp(str_of(cfg, "mode") ? str_of(cfg, "mode") : "", "single") == 0,
        "unversioned user value preserved -> '%s'", str_of(cfg, "mode"));
  CHECK(num_of(root, "schemaVersion") == 1, "schemaVersion added -> %g",
        num_of(root, "schemaVersion"));
  cJSON_Delete(root);
}

static void test_migrate_from_future(void) {
  /* A newer firmware's envelope is neither downgraded nor discarded: it is
   * likelier to be recovered by reflashing forward than by being overwritten.
   * Caller still owns `defaults` on this path. */
  cJSON *root = cJSON_Parse("{\"schemaVersion\":9,\"config\":{\"mode\":\"future\"}}");
  cJSON *d = defaults_v1();
  const meta_migrate_result_t res = meta_migrate_config(root, d, 1);
  CHECK(res == META_MIGRATE_FROM_FUTURE, "future schema -> %d", res);
  const cJSON *cfg = cJSON_GetObjectItem(root, "config");
  CHECK(strcmp(str_of(cfg, "mode") ? str_of(cfg, "mode") : "", "future") == 0,
        "future envelope must be left untouched -> '%s'", str_of(cfg, "mode"));
  CHECK(num_of(root, "schemaVersion") == 9, "future version must NOT be rewritten -> %g",
        num_of(root, "schemaVersion"));
  cJSON_Delete(d); /* caller still owns it on this path */
  cJSON_Delete(root);
}

static void test_migrate_unsupported(void) {
  /* A version below the target with no step defined must refuse rather than
   * silently serving a half-migrated envelope. Simulated by asking to migrate
   * v1 -> v2 while no v1->v2 step exists. */
  cJSON *root = cJSON_Parse("{\"schemaVersion\":1,\"config\":{\"mode\":\"wiggle\"}}");
  cJSON *d = defaults_v1();
  const meta_migrate_result_t res = meta_migrate_config(root, d, 2);
  CHECK(res == META_MIGRATE_UNSUPPORTED, "no path to v2 -> %d", res);
  CHECK(num_of(root, "schemaVersion") == 1,
        "a refused migration must not stamp the new version -> %g",
        num_of(root, "schemaVersion"));
  /* And it must not have half-applied the backfill. */
  const cJSON *cfg = cJSON_GetObjectItem(root, "config");
  CHECK(!has(cfg, "body"), "a refused migration must not backfill");
  cJSON_Delete(d);
  cJSON_Delete(root);
}

static void test_migrate_malformed(void) {
  /* No config member at all: the migration adds one from defaults rather than
   * failing, because an envelope with a version and no settings is still
   * recoverable. */
  cJSON *root = cJSON_Parse("{\"schemaVersion\":1}");
  const meta_migrate_result_t res = meta_migrate_config(root, defaults_v1(), 1);
  CHECK(res == META_MIGRATE_OK, "versioned but config-less -> %d", res);
  const cJSON *cfg = cJSON_GetObjectItem(root, "config");
  CHECK(cfg != NULL && str_of(cfg, "mode") != NULL, "config built from defaults");
  cJSON_Delete(root);

  /* NULL arguments refuse rather than crash. */
  CHECK(meta_migrate_config(NULL, NULL, 1) == META_MIGRATE_UNSUPPORTED,
        "NULL args must refuse");
  cJSON *d = defaults_v1();
  CHECK(meta_migrate_config(NULL, d, 1) == META_MIGRATE_UNSUPPORTED, "NULL root must refuse");
  cJSON_Delete(d);
  cJSON *r2 = cJSON_Parse("{\"schemaVersion\":1}");
  CHECK(meta_migrate_config(r2, NULL, 1) == META_MIGRATE_UNSUPPORTED,
        "NULL defaults must refuse");
  cJSON_Delete(r2);
}

/*
 * Roll provenance. The rollId in META.JSON is the Roll snapshotted at the
 * shutter by capture.c, or null. Measured before the snapshot existed: every
 * META.JSON on the bench card said null, and boot reconciliation stamped all
 * of them with whichever Roll was current - so 34 photographs taken on no Roll
 * were queued into one.
 */
static void test_meta_roll_snapshot(void) {
  capture_report_t r = sample_report();
  snprintf(r.roll_id, sizeof r.roll_id, "roll__Mg6PTKzfodtJ7zxCjBoNA");
  cJSON *m = cJSON_CreateObject();
  meta_build_capture(&r, "kino-d121bc", m);
  const cJSON *v = cJSON_GetObjectItem(m, "rollId");
  CHECK(cJSON_IsString(v), "on a Roll: rollId is a string");
  CHECK(v && v->valuestring && strcmp(v->valuestring, "roll__Mg6PTKzfodtJ7zxCjBoNA") == 0,
        "and it is the backend rollId, verbatim");
  cJSON_Delete(m);

  capture_report_t off = sample_report();
  off.roll_id[0] = '\0';
  m = cJSON_CreateObject();
  meta_build_capture(&off, "kino-d121bc", m);
  CHECK(cJSON_IsNull(cJSON_GetObjectItem(m, "rollId")), "off a Roll: rollId is null");
  cJSON_Delete(m);

  /* Roll A at the shutter, Roll B by upload time: the report is what META
   * records, and the report does not change. */
  capture_report_t a = sample_report();
  snprintf(a.roll_id, sizeof a.roll_id, "roll_A");
  m = cJSON_CreateObject();
  meta_build_capture(&a, "kino-d121bc", m);
  const cJSON *va = cJSON_GetObjectItem(m, "rollId");
  CHECK(va && cJSON_IsString(va) && strcmp(va->valuestring, "roll_A") == 0,
        "the capture stays on the Roll it was taken on");
  cJSON_Delete(m);
}

/* ------------------------------------------------------------------ */
/* meta_read_calibration                                               */
/* ------------------------------------------------------------------ */

static void test_calibration_present(void) {
  /* The shape types.ts gives: calibration.cams.camN.{x,y,rot}, with a camera
   * (cam4) deliberately omitted and cam2 missing its rot - both must read as
   * zeros for the fields they lack, never a guess. */
  const char *doc =
      "{\"calibration\":{\"version\":\"cal-3\",\"cams\":{"
      "\"cam1\":{\"x\":0,\"y\":0,\"rot\":0},"
      "\"cam2\":{\"x\":-6,\"y\":3},"
      "\"cam3\":{\"x\":4,\"y\":-2,\"rot\":1.5}}}}";
  cJSON *m = cJSON_Parse(doc);
  CHECK(m != NULL, "calibration doc parses");
  pure_cam_offset_t off[PURE_WIGGLE_FRAMES_MAX];
  const bool present = meta_read_calibration(m, off);
  CHECK(present, "a calibration block is reported present");
  CHECK(off[0].x == 0 && off[0].y == 0 && off[0].rot == 0, "cam1 is neutral");
  CHECK(off[1].x == -6 && off[1].y == 3 && off[1].rot == 0, "cam2 x/y read, absent rot -> 0");
  CHECK(off[2].x == 4 && off[2].y == -2 && off[2].rot == 1.5, "cam3 reads all three");
  CHECK(off[3].x == 0 && off[3].y == 0 && off[3].rot == 0, "an omitted cam4 stays zero");
  cJSON_Delete(m);
}

static void test_pivot(void) {
  /* The block the photograph screen and MEDIA_PIVOT write: two fractions. */
  cJSON *m = cJSON_Parse("{\"mode\":\"wiggle\",\"pivot\":{\"x\":0.52,\"y\":0.41}}");
  double x = -1, y = -1;
  CHECK(meta_read_pivot(m, &x, &y), "a pivot block reads");
  CHECK(x == 0.52 && y == 0.41, "pivot x/y read (%.2f, %.2f)", x, y);
  cJSON_Delete(m);
  /* Outside the frame, half a block, no block, no document: all absent, and
   * the caller's numbers are left alone. */
  x = y = 7;
  m = cJSON_Parse("{\"pivot\":{\"x\":1.5,\"y\":0.2}}");
  CHECK(!meta_read_pivot(m, &x, &y) && x == 7 && y == 7, "a pivot beyond the frame is absent");
  cJSON_Delete(m);
  m = cJSON_Parse("{\"pivot\":{\"x\":0.5}}");
  CHECK(!meta_read_pivot(m, &x, &y), "a pivot missing y is absent");
  cJSON_Delete(m);
  m = cJSON_Parse("{\"pivot\":null}");
  CHECK(!meta_read_pivot(m, &x, &y), "a null pivot is absent");
  cJSON_Delete(m);
  m = cJSON_Parse("{\"mode\":\"wiggle\"}");
  CHECK(!meta_read_pivot(m, &x, &y), "no pivot block -> absent");
  cJSON_Delete(m);
  CHECK(!meta_read_pivot(NULL, &x, &y), "NULL meta -> absent");
}

static void test_roll_calibration_written(void) {
  /* What the Roll's worker reads: meta.calibration.{version,cams.camN}. The
   * top-level `calibration` block stays absent, so the player on the camera
   * keeps using the live calibration. */
  cJSON *m = cJSON_CreateObject();
  const pure_cam_offset_t cams[PURE_WIGGLE_FRAMES_MAX] = {
      {-20, -17, 0}, {0, 0, 0}, {20, 5, -0.6}, {28, 31, 0}};
  meta_add_roll_calibration(m, "CAP_003123", cams, 4);
  const cJSON *cal = cJSON_GetObjectItem(cJSON_GetObjectItem(m, "meta"), "calibration");
  CHECK(cJSON_IsObject(cal), "meta.calibration is written");
  CHECK(strcmp(cJSON_GetObjectItem(cal, "version")->valuestring, "CAP_003123") == 0, "version names the source photograph");
  const cJSON *c3 = cJSON_GetObjectItem(cJSON_GetObjectItem(cal, "cams"), "cam3");
  CHECK(cJSON_GetObjectItem(c3, "x")->valuedouble == 20 && cJSON_GetObjectItem(c3, "y")->valuedouble == 5, "cam3 offsets carried");
  CHECK(cJSON_GetObjectItem(c3, "rot")->valuedouble == -0.6, "cam3 turn carried");
  CHECK(cJSON_GetObjectItem(m, "calibration") == NULL, "the player's own block is not written");
  pure_cam_offset_t off[PURE_WIGGLE_FRAMES_MAX];
  CHECK(!meta_read_calibration(m, off), "the player still reads no per-photograph calibration");
  char *text = cJSON_PrintUnformatted(m);
  CHECK(text != NULL && strlen(text) < 260, "the block costs under 260 bytes of META.JSON");
  cJSON_free(text);
  cJSON_Delete(m);

  /* No version, no cameras, or a value no mount can be off by: nothing. */
  m = cJSON_CreateObject();
  meta_add_roll_calibration(m, "", cams, 4);
  meta_add_roll_calibration(m, NULL, cams, 4);
  meta_add_roll_calibration(m, "x", cams, 0);
  const pure_cam_offset_t bad[PURE_WIGGLE_FRAMES_MAX] = {{1e9, 0, 0}, {0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
  meta_add_roll_calibration(m, "x", bad, 4);
  CHECK(cJSON_GetObjectItem(m, "meta") == NULL, "a refused calibration writes nothing");
  cJSON_Delete(m);
}

static void test_calibration_absent(void) {
  /* Every capture this firmware has written: no calibration block at all, so
   * the reader says absent and leaves four zeroed offsets - the no-op the
   * playback path takes. */
  cJSON *m = cJSON_Parse("{\"mode\":\"wiggle\",\"frameCount\":4}");
  pure_cam_offset_t off[PURE_WIGGLE_FRAMES_MAX];
  for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) off[i].x = 99; /* poison, must be cleared */
  CHECK(!meta_read_calibration(m, off), "no calibration block -> absent");
  CHECK(off[0].x == 0 && off[3].x == 0, "absent leaves the offsets zeroed");
  cJSON_Delete(m);
  /* A NULL document is the lost-power/hand-assembled case - absent, not a crash. */
  CHECK(!meta_read_calibration(NULL, off), "NULL meta -> absent");
}

static void test_calibration_absurd(void) {
  /* A damaged or hand-edited META.JSON. rot 1e30 hung the gallery in
   * align_sin; 1e999 parses to infinity. Each refuses the whole block and
   * leaves zeroed offsets, so the photograph plays unaligned. */
  static const char *const DOCS[] = {
      "{\"calibration\":{\"cams\":{\"cam2\":{\"x\":1,\"y\":1,\"rot\":1e30}}}}",
      "{\"calibration\":{\"cams\":{\"cam2\":{\"x\":1,\"y\":1,\"rot\":-1e999}}}}",
      "{\"calibration\":{\"cams\":{\"cam1\":{\"x\":2,\"y\":0,\"rot\":0},"
      "\"cam3\":{\"x\":1e999,\"y\":0,\"rot\":0}}}}",
      "{\"calibration\":{\"cams\":{\"cam4\":{\"x\":0,\"y\":-5000,\"rot\":0}}}}",
      "{\"calibration\":{\"cams\":{\"cam4\":{\"x\":0,\"y\":0,\"rot\":46}}}}",
  };
  for (size_t d = 0; d < sizeof DOCS / sizeof DOCS[0]; d++) {
    cJSON *m = cJSON_Parse(DOCS[d]);
    CHECK(m != NULL, "absurd calibration doc %d parses", (int)d);
    pure_cam_offset_t off[PURE_WIGGLE_FRAMES_MAX];
    CHECK(!meta_read_calibration(m, off), "absurd calibration %d is refused", (int)d);
    bool zero = true;
    for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++)
      if (off[i].x != 0 || off[i].y != 0 || off[i].rot != 0) zero = false;
    CHECK(zero, "a refused calibration %d leaves every offset zero", (int)d);
    /* And the plan a caller would run on what it was handed returns. */
    pure_crop_t c = pure_align_plan(1600, 1200, off, PURE_WIGGLE_FRAMES_MAX, NULL);
    CHECK(c.w >= 16 && c.h >= 16, "plan on a refused calibration %d returns", (int)d);
    cJSON_Delete(m);
  }
  /* The limits themselves are a real calibration and stay accepted. */
  cJSON *ok = cJSON_Parse("{\"calibration\":{\"cams\":{\"cam2\":{\"x\":-4096,\"y\":4096,\"rot\":45}}}}");
  pure_cam_offset_t off[PURE_WIGGLE_FRAMES_MAX];
  CHECK(meta_read_calibration(ok, off), "a calibration at the limits is read");
  CHECK(off[1].x == -4096 && off[1].y == 4096 && off[1].rot == 45, "and its values are kept");
  cJSON_Delete(ok);
}

int main(void) {
  test_meta_schema();
  test_meta_timing_honesty();
  test_meta_frames();
  test_meta_sensor();
  test_meta_sensor_omitted();
  test_meta_sensor_partial_fields();
  test_meta_sensor_on_failed_frame();
  test_meta_partial();
  test_meta_not_attempted();
  test_meta_unset_clock();
  test_meta_survives_null();
  test_meta_document_size();
  test_meta_roll_snapshot();

  test_calibration_present();
  test_calibration_absent();
  test_roll_calibration_written();
  test_calibration_absurd();
  test_pivot();

  test_summary_reads_real_keys();
  test_summary_ignores_wrong_keys();
  test_summary_degrades();
  test_summary_recipes();
  test_frames_bytes();

  test_patch_path();
  test_merge();
  test_take_roll_credential();

  test_migrate_current();
  test_migrate_unversioned();
  test_migrate_from_future();
  test_migrate_unsupported();
  test_migrate_malformed();

  if (failures != 0) {
    printf("p4 meta tests: %d of %d checks FAILED\n", failures, checks);
    return 1;
  }
  printf("p4 meta tests: %d checks passed\n", checks);
  return 0;
}
