/*
 * The Roll device procedures: the capture document, the three upload steps, and
 * Roll association. See roll_api.h for what this module deliberately does not
 * decide, and docs/roll/ROLL_DEVICE_CONTRACT.md for the procedure it follows
 * step for step.
 *
 * The authenticated client underneath — request/parse plumbing and the device
 * credential — is roll_client.c. The split is by concern: what is here changes
 * when the contract changes, what is there changes when the transport or the
 * credential model does.
 *
 * Nothing here has been run on hardware. No capture has ever reached a Roll
 * from a camera.
 */
#include "roll_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The launch shade this start wears, for the heartbeat (#335). -1: not set,
 * and the key is left out. Written once at start by main.c, before the upload
 * task exists; read by that task. */
static int s_launch_row = -1;

void roll_api_set_launch_row(int row) {
  s_launch_row = row;
}

#ifndef KINO_RADIO

/* ------------------------------------------------------------------ */
/* The default build                                                  */
/* ------------------------------------------------------------------ */

/*
 * No radio is linked, so there is nothing to attempt. Status 0 rather than an
 * invented HTTP code: rq_classify_status(0) is "transient", which keeps the
 * job on the card and the queue idle instead of parking a photograph for a
 * reason the user could fix by flashing a different build.
 *
 * The rest of the queue — reconciliation, resume after reboot, bounded retry,
 * persistence before every network operation — runs exactly as it does in the
 * radio build, which is what makes the host tests worth having.
 */
void roll_api_step(const rq_job_t *job, rq_step_t step, roll_step_result_t *out) {
  (void)job;
  (void)step;
  memset(out, 0, sizeof *out);
  rq_redact(out->detail, sizeof out->detail, "no radio in this build");
}

bool roll_api_create(const char *title, roll_api_assoc_t *out) {
  (void)title;
  memset(out, 0, sizeof *out);
  rq_redact(out->detail, sizeof out->detail, "no radio in this build");
  return false;
}

bool roll_api_join(const char *slug, roll_api_assoc_t *out) {
  (void)slug;
  memset(out, 0, sizeof *out);
  rq_redact(out->detail, sizeof out->detail, "no radio in this build");
  return false;
}

/* Nothing to tell and nothing to tell it over. Status 0 rather than an
 * invented code: the caller's only decision is whether to log, and there is
 * nothing here worth a log line at all. */
bool roll_api_heartbeat(const char *roll_id, const roll_heartbeat_t *hb, int *out_status) {
  (void)roll_id;
  (void)hb;
  if (out_status != NULL) *out_status = 0;
  return false;
}

#else /* KINO_RADIO */

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "pure.h"
#include "roll_client.h"
#include "roll_http.h"
#include "storage.h"
#include "upload_store.h"

static const char *TAG = "rollapi";

/** Same value and the same reason as upload_queue.c's. */
#define CARD_WAIT_MS 200

/** The contract's part ceiling. The server reports its own `partSize` and this
 * is only the clamp: a server that asked for 64 MiB parts would otherwise ask
 * this device to hold one. */
#define PART_SIZE_MAX (5 * 1024 * 1024)

/* ------------------------------------------------------------------ */
/* The capture document                                               */
/* ------------------------------------------------------------------ */

/** Read a file off the card into a NUL-terminated buffer the caller frees. */
/* `card_busy`, when given, says whether NULL meant "a capture holds the card"
 * rather than "no such file or unreadable". Gate F bench 2026-08-30, second
 * image: CAP_000253 parked with its record still saying QUEUED, attempts 0 -
 * every META.JSON read during a burst of shutters was refused, each refusal was
 * booked as a transient failure, and the persist that followed was refused by
 * the same capture, so the 200 ms retry burned an attempt every 200 ms. */
static char *read_card_file_ex(const char *path, size_t cap, bool *card_busy) {
  if (card_busy != NULL) *card_busy = false;
  if (!storage_acquire(STORAGE_USER_UPLOAD, CARD_WAIT_MS)) {
    if (card_busy != NULL) *card_busy = true;
    return NULL;
  }
  char *buf = NULL;
  FILE *f = fopen(path, "rb");
  if (f != NULL) {
    /* PSRAM first (#244): 4 KB of META.JSON, read on the upload task while the
     * part buffers are live, has no business in internal SRAM. free() takes it. */
    buf = heap_caps_malloc(cap + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) buf = malloc(cap + 1);
    if (buf != NULL) {
      const size_t n = fread(buf, 1, cap, f);
      buf[n] = '\0';
      if (n == 0) {
        free(buf);
        buf = NULL;
      }
    }
    fclose(f);
  }
  storage_release(STORAGE_USER_UPLOAD);
  return buf;
}

/**
 * The `kino.capture` document to register, from META.JSON on the card.
 *
 * The card is the truth, so the document is the one written at commit time
 * rather than one rebuilt here — a second builder would be a second answer to
 * "what was this photograph". Three fields are patched, and only three:
 *
 *   - `rollId`, which META.JSON writes as null because the capture did not
 *     know where it would go;
 *   - `deviceId`, which is empty at commit time on a camera that had not yet
 *     registered;
 *   - `frameCount`, the number of frames the queue is actually going to
 *     upload - the job's list, which came from this document's own `frames`.
 *     A document claiming a frame that is not on the card would promise one
 *     that never arrives.
 *
 * `mode` is forced to "single" for a one-frame capture, because Roll renders
 * Wiggle controls from that field and a single frame with Wiggle controls is a
 * broken page on a guest's phone.
 */
static char *capture_document(const rq_job_t *job, bool *card_busy) {
  char path[200];
  upload_store_path(job->uuid, "META.JSON", path, sizeof path);
  char *text = read_card_file_ex(path, 4096, card_busy);
  if (text == NULL) return NULL;

  cJSON *doc = cJSON_Parse(text);
  free(text);
  if (doc == NULL) return NULL;

  char device_id[ROLL_DEVICE_ID_LEN] = {0};
  (void)roll_state_device_id(device_id, sizeof device_id);

  cJSON_DeleteItemFromObject(doc, "rollId");
  cJSON_AddStringToObject(doc, "rollId", job->roll_id);
  cJSON_DeleteItemFromObject(doc, "deviceId");
  cJSON_AddStringToObject(doc, "deviceId", device_id);
  cJSON_DeleteItemFromObject(doc, "frameCount");
  cJSON_AddNumberToObject(doc, "frameCount", job->frame_count);
  if (job->frame_count == 1) {
    cJSON_DeleteItemFromObject(doc, "mode");
    cJSON_AddStringToObject(doc, "mode", "single");
  }

  char *out = cJSON_PrintUnformatted(doc);
  cJSON_Delete(doc);
  return out;
}

/* ------------------------------------------------------------------ */
/* Steps                                                              */
/* ------------------------------------------------------------------ */

/* The wire's answer into the step's — status, detail and code together.
 * Copying detail without the code beside it is how a 409 loses the one field
 * that says which 409 it is, and that cost twelve attempts on a step that
 * could never land. */
static void take_http(roll_step_result_t *res, const roll_http_out_t *http) {
  res->status = http->status;
  memcpy(res->detail, http->detail, sizeof res->detail);
  memcpy(res->code, http->code, sizeof res->code);
}

static void step_register(const rq_job_t *job, roll_step_result_t *res) {
  roll_http_out_t http;
  memset(&http, 0, sizeof http);
  if (!roll_client_ensure_registered(&http)) {
    take_http(res, &http);
    return;
  }

  bool busy = false;
  char *doc = capture_document(job, &busy);
  if (doc == NULL) {
    res->status = 0;
    if (busy) {
      /* A capture has the card. The step did not run, so it is not judged:
       * RQ_DISP_YIELD costs no attempt. */
      res->card_yielded = true;
      rq_redact(res->detail, sizeof res->detail, ROLL_HTTP_CARD_YIELD_DETAIL);
      return;
    }
    /* No META.JSON, or it will not parse. The photograph is still on the card
     * and this is not a network fault, so it is reported as one the queue can
     * re-read: rq_classify_status(0) keeps the job. */
    rq_redact(res->detail, sizeof res->detail, "META.JSON unreadable on the card");
    return;
  }

  char path[128];
  snprintf(path, sizeof path, "/api/device/rolls/%s/captures", job->roll_id);
  cJSON *reply = roll_client_call("POST", path, doc, &http);
  cJSON_free(doc);

  take_http(res, &http);
  if (reply != NULL) {
    /* 201 created and 200 replay both carry the same captureId for the same
     * captureUuid, which is what makes a reboot mid-upload safe. */
    roll_client_copy(res->capture_id, sizeof res->capture_id, reply, "captureId");
    cJSON_Delete(reply);
  }
  if (res->capture_id[0] == '\0' && res->status >= 200 && res->status < 300) {
    res->status = 0;
    rq_redact(res->detail, sizeof res->detail, "the capture reply had no captureId");
  }
}

/**
 * One asset: init, then parts, then complete.
 *
 * `alreadyComplete` is the resume path and it is the cheap one: a reboot in
 * the middle of frame three re-inits every asset and the server says three of
 * them are done.
 */
static void step_asset(const rq_job_t *job, const char *role, int frame_index,
                       const char *filename, roll_step_result_t *res) {
  char file_path[200];
  upload_store_path(job->uuid, filename, file_path, sizeof file_path);

  bool busy = false;
  const size_t bytes = roll_http_file_size_ex(file_path, &busy);
  if (bytes == 0) {
    res->status = 0;
    if (busy) {
      /* A capture has the card. Not a missing file and not a failure: the
       * queue comes back in a moment and does not count this. */
      res->card_yielded = true;
      rq_redact(res->detail, sizeof res->detail, ROLL_HTTP_CARD_YIELD_DETAIL);
    } else {
      rq_redact(res->detail, sizeof res->detail, "the asset is not on the card");
    }
    return;
  }

  char sha[65];
  if (!roll_http_sha256_file_ex(file_path, 0, bytes, sha, sizeof sha, &busy)) {
    res->status = 0;
    if (busy) {
      res->card_yielded = true;
      rq_redact(res->detail, sizeof res->detail, ROLL_HTTP_CARD_YIELD_DETAIL);
    } else {
      rq_redact(res->detail, sizeof res->detail, "could not hash the asset");
    }
    return;
  }

  cJSON *body = cJSON_CreateObject();
  if (body == NULL) {
    res->status = 0;
    rq_redact(res->detail, sizeof res->detail, "no memory for the asset init");
    return;
  }
  cJSON_AddStringToObject(body, "role", role);
  if (frame_index > 0) cJSON_AddNumberToObject(body, "frameIndex", frame_index);
  cJSON_AddStringToObject(body, "mime", "image/jpeg");
  cJSON_AddNumberToObject(body, "bytes", (double)bytes);
  cJSON_AddStringToObject(body, "sha256", sha);
  char *text = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);
  if (text == NULL) {
    res->status = 0;
    rq_redact(res->detail, sizeof res->detail, "no memory for the asset init");
    return;
  }

  char path[160];
  snprintf(path, sizeof path, "/api/device/captures/%s/assets/init", job->capture_id);
  roll_http_out_t http;
  cJSON *reply = roll_client_call("POST", path, text, &http);
  cJSON_free(text);

  take_http(res, &http);
  if (reply == NULL) return;

  char upload_id[64];
  roll_client_copy(upload_id, sizeof upload_id, reply, "uploadId");
  const cJSON *jsize = cJSON_GetObjectItem(reply, "partSize");
  /* Clamped before the cast: a server reply can carry any number. 0 and
   * anything past the cap become the cap below. */
  size_t part_size = cJSON_IsNumber(jsize)
                         ? (size_t)pure_num_i64(jsize->valuedouble, 0, PART_SIZE_MAX)
                         : PART_SIZE_MAX;
  const bool done = cJSON_IsTrue(cJSON_GetObjectItem(reply, "alreadyComplete"));
  cJSON_Delete(reply);

  if (done) {
    res->status = 200;
    return;
  }
  if (upload_id[0] == '\0') {
    res->status = 0;
    rq_redact(res->detail, sizeof res->detail, "the asset init returned no uploadId");
    return;
  }
  if (part_size == 0 || part_size > PART_SIZE_MAX) part_size = PART_SIZE_MAX;

  int part_no = 1;
  for (size_t offset = 0; offset < bytes; offset += part_size, part_no++) {
    const size_t len = bytes - offset < part_size ? bytes - offset : part_size;
    snprintf(path, sizeof path, "/api/device/uploads/%s/parts/%d", upload_id, part_no);
    roll_http_put_file(path, file_path, offset, len, &http);
    take_http(res, &http);
    /* ROLL_HTTP_CARD_YIELD_DETAIL, not a literal. This compared against
     * "card busy" while roll_http.c's mid-part yield emitted "yielded the
     * card to a capture", so the deliberate yield was NOT recognised: it fell
     * through as an ordinary failure and spent an attempt, and twelve of them
     * parked the photograph. */
    if (http.status == 0 && strcmp(http.detail, ROLL_HTTP_CARD_YIELD_DETAIL) == 0) {
      res->card_yielded = true;
    }
    if (http.status < 200 || http.status >= 300) return;
  }

  snprintf(path, sizeof path, "/api/device/uploads/%s/complete", upload_id);
  cJSON *fin = roll_client_call("POST", path, NULL, &http);
  if (fin != NULL) cJSON_Delete(fin);
  take_http(res, &http);
}

static void step_complete(const rq_job_t *job, roll_step_result_t *res) {
  char path[160];
  snprintf(path, sizeof path, "/api/device/captures/%s/complete", job->capture_id);
  roll_http_out_t http;
  cJSON *reply = roll_client_call("POST", path, NULL, &http);
  if (reply != NULL) cJSON_Delete(reply);
  take_http(res, &http);
}

void roll_api_step(const rq_job_t *job, rq_step_t step, roll_step_result_t *out) {
  memset(out, 0, sizeof *out);

  char why[RQ_ERROR_LEN];
  if (!roll_http_ready(why, sizeof why)) {
    rq_redact(out->detail, sizeof out->detail, why);
    return; /* status stays 0: transient, keep the job */
  }

  switch (step.kind) {
    case RQ_STEP_REGISTER:
      step_register(job, out);
      break;
    case RQ_STEP_UPLOAD_THUMB:
      step_asset(job, "thumb", 0, "THUMB.JPG", out);
      break;
    case RQ_STEP_UPLOAD_FRAME: {
      /* frame_index is the camera slot (roll_queue.h): the file is that
       * camera's, and so is the wire frameIndex. Never a position - the third
       * frame of a C1/C3/C4 set is camera 4 (#164). */
      char filename[12];
      snprintf(filename, sizeof filename, "C%d.JPG", step.frame_index);
      step_asset(job, "original-frame", step.frame_index, filename, out);
      break;
    }
    case RQ_STEP_COMPLETE_CAPTURE:
      step_complete(job, out);
      break;
    default:
      /* rq_next_step() does not hand out NOTHING or WAIT_BACKOFF to a worker
       * that is about to make a call, so this is a caller bug rather than a
       * network event. Reported as transient, which costs one backoff. */
      rq_redact(out->detail, sizeof out->detail, "nothing to do for this step");
      break;
  }
  ESP_LOGI(TAG, "step %d for %.8s -> %d", (int)step.kind, job->uuid, out->status);
}

/* ------------------------------------------------------------------ */
/* Heartbeat                                                          */
/* ------------------------------------------------------------------ */

#ifndef KINO_FW_VERSION
/* main/CMakeLists.txt reads firmware/VERSION and defines this for the
 * component. The fallback keeps a translation unit built outside that
 * definition compiling; a dashboard told "unknown" is better than a build that
 * does not happen. */
#define KINO_FW_VERSION "unknown"
#endif

/* The API takes 0..100000 for each count and answers 400 outside it. Clamping
 * rather than refusing: a heartbeat is the least important thing this firmware
 * does and must not turn into a 400 anyone has to explain. */
static int hb_count(int v) {
  if (v < 0) return 0;
  return v > 100000 ? 100000 : v;
}

/* The API's enum, and only the API's enum. A serverState it does not know is a
 * 400 for the whole body, so an unrecognised string becomes "unknown" - which
 * is exactly what the camera would be saying anyway. */
static const char *hb_server_state(const char *s) {
  if (s == NULL) return "unknown";
  if (strcmp(s, "reachable") == 0) return "reachable";
  if (strcmp(s, "unreachable") == 0) return "unreachable";
  return "unknown";
}

bool roll_api_heartbeat(const char *roll_id, const roll_heartbeat_t *hb, int *out_status) {
  if (out_status != NULL) *out_status = 0;
  if (roll_id == NULL || roll_id[0] == '\0' || hb == NULL) return false;

  char why[RQ_ERROR_LEN];
  if (!roll_http_ready(why, sizeof why)) return false;
  /*
   * No credential, no call. Deliberately NOT roll_client_ensure_registered():
   * that would let a heartbeat trigger a self-registration, and this camera
   * does not mint its own credential - Studio provisions it (#146). A camera
   * with no credential is one nobody has provisioned yet, and it has nothing
   * to say to a dashboard.
   */
  if (!roll_state_has_credential()) return false;

  cJSON *body = cJSON_CreateObject();
  if (body == NULL) return false;
  cJSON_AddNumberToObject(body, "pending", hb_count(hb->pending));
  cJSON_AddNumberToObject(body, "uploading", hb_count(hb->uploading));
  cJSON_AddNumberToObject(body, "failed", hb_count(hb->failed));
  cJSON_AddStringToObject(body, "serverState", hb_server_state(hb->server_state));
  /* Always sent, never omitted: `false` is a real answer ("the queue is
   * running") and the API stores the absence of the key as NULL to mean "this
   * firmware does not report it". Sending it unconditionally is what keeps this
   * camera out of that third bucket. */
  cJSON_AddBoolToObject(body, "uploadPaused", hb->upload_paused);
  /* Which build is reporting. The dashboard reads a fleet, and "the stuck ones
   * are all on 0.4.42" is the sentence this field exists to make possible. */
  cJSON_AddStringToObject(body, "firmware", KINO_FW_VERSION);
  /* The row of K_LAUNCH on the glass, so the roll's pages can wear it (#335).
   * The API takes 0 to 15; anything else would be a 400 for the whole body,
   * so it is left out. */
  if (s_launch_row >= 0 && s_launch_row <= 15) cJSON_AddNumberToObject(body, "launch", s_launch_row);
  char *text = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);
  if (text == NULL) return false;

  char path[128];
  snprintf(path, sizeof path, "/api/device/rolls/%s/heartbeat", roll_id);
  roll_http_out_t http;
  cJSON *reply = roll_client_call("POST", path, text, &http);
  cJSON_free(text);
  if (reply != NULL) cJSON_Delete(reply);

  if (out_status != NULL) *out_status = http.status;
  /* No klog, no ESP_LOGW: a heartbeat that failed is not news at this level,
   * and the caller is the one holding the once-a-minute budget for saying so.
   * Nothing here touches a job, the queue's halt flag, or the card. */
  return http.status == 200;
}

/* ------------------------------------------------------------------ */
/* Roll association                                                   */
/* ------------------------------------------------------------------ */

static bool association(const char *path, cJSON *body, const char *slug_fallback,
                        roll_api_assoc_t *out) {
  memset(out, 0, sizeof *out);

  roll_http_out_t http;
  memset(&http, 0, sizeof http);
  if (!roll_client_ensure_registered(&http)) {
    out->status = http.status;
    memcpy(out->detail, http.detail, sizeof out->detail);
    cJSON_Delete(body);
    return false;
  }

  char *text = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);
  if (text == NULL) {
    rq_redact(out->detail, sizeof out->detail, "no memory for the roll request");
    return false;
  }

  cJSON *reply = roll_client_call("POST", path, text, &http);
  cJSON_free(text);
  out->status = http.status;
  memcpy(out->detail, http.detail, sizeof out->detail);
  if (reply == NULL) {
    if (out->detail[0] == '\0') {
      rq_redact(out->detail, sizeof out->detail, "the roll reply would not parse");
    }
    return false;
  }

  roll_client_copy(out->roll_id, sizeof out->roll_id, reply, "rollId");
  roll_client_copy(out->slug, sizeof out->slug, reply, "slug");
  roll_client_copy(out->guest_url, sizeof out->guest_url, reply, "guestUrl");
  roll_client_copy(out->name, sizeof out->name, reply, "title");
  if (out->name[0] == '\0') roll_client_copy(out->name, sizeof out->name, reply, "name");
  cJSON_Delete(reply);

  /* The join reply does not always name the slug it resolved, and the camera
   * stores slugs verbatim (roll_state.h explains why upper-casing here would
   * be wrong), so the one the user typed is the fallback. */
  if (out->slug[0] == '\0' && slug_fallback != NULL) {
    snprintf(out->slug, sizeof out->slug, "%s", slug_fallback);
  }

  if (out->roll_id[0] == '\0') {
    rq_redact(out->detail, sizeof out->detail, "the roll reply had no rollId");
    return false;
  }
  return true;
}

bool roll_api_create(const char *title, roll_api_assoc_t *out) {
  cJSON *body = cJSON_CreateObject();
  if (body == NULL) {
    memset(out, 0, sizeof *out);
    rq_redact(out->detail, sizeof out->detail, "no memory for the roll request");
    return false;
  }
  cJSON_AddStringToObject(body, "title", title != NULL ? title : "");
  return association("/api/device/rolls", body, NULL, out);
}

bool roll_api_join(const char *slug, roll_api_assoc_t *out) {
  cJSON *body = cJSON_CreateObject();
  if (body == NULL) {
    memset(out, 0, sizeof *out);
    rq_redact(out->detail, sizeof out->detail, "no memory for the roll request");
    return false;
  }
  cJSON_AddStringToObject(body, "slug", slug != NULL ? slug : "");
  return association("/api/device/rolls/join", body, slug, out);
}

#endif /* KINO_RADIO */
