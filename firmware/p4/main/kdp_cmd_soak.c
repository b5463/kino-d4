/* CAMERA_SOAK_TEST: hundreds of bench captures on a task of their own,
 * reported as JOB_PROGRESS and JOB_COMPLETE events. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kdp_server_internal.h"

#include "cam_link.h"
#include "capture.h"
#include "freertos/task.h"
#include "klog.h"
#include "storage.h"
#include "taskmon.h"
#include "viewfinder.h"

// ---- soak test job ----

static uint32_t s_job_counter;

typedef struct {
  char job_id[16];
  uint32_t captures;
  uint32_t delay_ms;
  int jpeg_quality;
  bool keep_all;
} soak_args_t;

typedef struct {
  uint32_t count;
  uint64_t sum;
  uint32_t min, max;
} bucket_t;

static void bucket_add(bucket_t *b, uint32_t v) {
  if (b->count == 0 || v < b->min) b->min = v;
  if (b->count == 0 || v > b->max) b->max = v;
  b->sum += v;
  b->count++;
}

static void bucket_json(cJSON *json, const char *base, const bucket_t *b) {
  char key[32];
  snprintf(key, sizeof key, "min%s", base);
  if (b->count > 0) cJSON_AddNumberToObject(json, key, b->min);
  else cJSON_AddNullToObject(json, key);
  snprintf(key, sizeof key, "max%s", base);
  if (b->count > 0) cJSON_AddNumberToObject(json, key, b->max);
  else cJSON_AddNullToObject(json, key);
  snprintf(key, sizeof key, "avg%s", base);
  if (b->count > 0) cJSON_AddNumberToObject(json, key, (double)(b->sum / b->count));
  else cJSON_AddNullToObject(json, key);
}

#define SOAK_ERROR_KINDS 8

static void soak_task(void *arg) {
  soak_args_t *args = (soak_args_t *)arg;

  uint32_t successful = 0, failed = 0, crc_errors = 0, timeouts = 0, sd_errors = 0;
  uint32_t node_resets = 0;
  bucket_t jpeg = {0}, ready = {0}, transfer = {0}, sd = {0};
  char first_uuid[40] = "", last_uuid[40] = "";
  char kept_last_dir[64] = "";
  struct { char code[28]; uint32_t count; } errors[SOAK_ERROR_KINDS] = {0};
  /* True once a distinct error code arrived with all SOAK_ERROR_KINDS slots
   * already taken. The counts that are reported stay correct; this says the
   * list is not the whole set, which is the difference between "eight kinds of
   * failure" and "at least eight kinds of failure". */
  bool errors_truncated = false;

  uint32_t heap_start = kdp_heap_kb();
  uint32_t psram_start = kdp_psram_kb();

  camlink_info_t node0;
  camlink_get_info(&node0);
  char node_session[16];
  strlcpy(node_session, node0.session, sizeof node_session);

  uint32_t batch = args->captures / 10;
  if (batch == 0) batch = 1;

  /* Held for the whole run, not per capture. A soak is hundreds of captures
   * back to back and the node holds one frame: a viewfinder taking frames of
   * its own between them would invalidate transfers at random and the run
   * would measure the race instead of the link. */
  (void)viewfinder_hold(VF_HOLD_MS);

  for (uint32_t i = 0; i < args->captures; i++) {
    capture_result_t r;
    kdp_run_capture_cam1(args->jpeg_quality, true, &r);

    if (r.ok) {
      successful++;
      bucket_add(&jpeg, r.jpeg_bytes);
      bucket_add(&ready, r.t_capture_ms);
      bucket_add(&transfer, r.t_transfer_ms);
      bucket_add(&sd, r.t_sd_ms);
      if (first_uuid[0] == '\0') {
        strlcpy(first_uuid, r.capture_uuid, sizeof first_uuid);
      } else if (!args->keep_all) {
        // Keep first and current last; drop the previous middle capture.
        if (kept_last_dir[0] != '\0') storage_capture_delete(kept_last_dir);
        strlcpy(kept_last_dir, r.dir, sizeof kept_last_dir);
      }
      strlcpy(last_uuid, r.capture_uuid, sizeof last_uuid);
    } else {
      failed++;
      if (strcmp(r.err_code, "TRANSFER_CRC_MISMATCH") == 0) crc_errors++;
      if (strcmp(r.err_code, "TRANSFER_TIMEOUT") == 0 ||
          strcmp(r.err_code, "NODE_BOOT_TIMEOUT") == 0) {
        timeouts++;
      }
      if (strncmp(r.err_code, "SD_", 3) == 0) sd_errors++;
      bool recorded = false;
      for (int e = 0; e < SOAK_ERROR_KINDS; e++) {
        if (errors[e].count == 0 || strcmp(errors[e].code, r.err_code) == 0) {
          if (errors[e].count == 0) strlcpy(errors[e].code, r.err_code, sizeof errors[e].code);
          errors[e].count++;
          recorded = true;
          break;
        }
      }
      if (!recorded) errors_truncated = true;
      // Node reset detection: did the node come back with a new session?
      if (camlink_hello() == ESP_OK) {
        camlink_info_t now;
        camlink_get_info(&now);
        if (now.session[0] != '\0' && strcmp(now.session, node_session) != 0) {
          node_resets++;
          strlcpy(node_session, now.session, sizeof node_session);
        }
      }
    }

    if ((i + 1) % batch == 0 || i + 1 == args->captures) {
      cJSON *progress = cJSON_CreateObject();
      cJSON_AddStringToObject(progress, "jobId", args->job_id);
      cJSON_AddNumberToObject(progress, "progress", (double)(i + 1) / args->captures);
      cJSON_AddStringToObject(progress, "step", "capture");
      char msg[48];
      snprintf(msg, sizeof msg, "%lu/%lu captures, %lu failed", (unsigned long)(i + 1),
               (unsigned long)args->captures, (unsigned long)failed);
      cJSON_AddStringToObject(progress, "message", msg);
      kdp_send_event(KDP_EVT_JOB_PROGRESS, progress);
    }

    if (i + 1 < args->captures) vTaskDelay(pdMS_TO_TICKS(args->delay_ms));
  }

  cJSON *result = cJSON_CreateObject();
  cJSON_AddStringToObject(result, "cam", "cam1");
  cJSON_AddNumberToObject(result, "attempted", args->captures);
  cJSON_AddNumberToObject(result, "successful", successful);
  cJSON_AddNumberToObject(result, "failed", failed);
  cJSON_AddNumberToObject(result, "crcErrors", crc_errors);
  cJSON_AddNumberToObject(result, "timeouts", timeouts);
  cJSON_AddNumberToObject(result, "nodeResets", node_resets);
  /* A completed job proves the P4 did not reset during it. */
  cJSON_AddNumberToObject(result, "p4Resets", 0);
  cJSON_AddNumberToObject(result, "sdErrors", sd_errors);
  bucket_json(result, "JpegBytes", &jpeg);
  bucket_json(result, "CaptureReadyMs", &ready);
  bucket_json(result, "TransferMs", &transfer);
  bucket_json(result, "SdWriteMs", &sd);
  cJSON_AddNumberToObject(result, "heapDeltaKB", (double)((int64_t)kdp_heap_kb() - heap_start));
  cJSON_AddNumberToObject(result, "psramDeltaKB", (double)((int64_t)kdp_psram_kb() - psram_start));
  if (first_uuid[0] != '\0') cJSON_AddStringToObject(result, "firstCaptureUuid", first_uuid);
  else cJSON_AddNullToObject(result, "firstCaptureUuid");
  if (last_uuid[0] != '\0') cJSON_AddStringToObject(result, "lastCaptureUuid", last_uuid);
  else cJSON_AddNullToObject(result, "lastCaptureUuid");
  cJSON *errs = cJSON_AddArrayToObject(result, "errors");
  for (int e = 0; e < SOAK_ERROR_KINDS; e++) {
    if (errors[e].count == 0) continue;
    cJSON *entry = cJSON_CreateObject();
    cJSON_AddStringToObject(entry, "code", errors[e].code);
    cJSON_AddNumberToObject(entry, "count", errors[e].count);
    cJSON_AddItemToArray(errs, entry);
  }
  cJSON_AddBoolToObject(result, "errorsTruncated", errors_truncated);

  cJSON *complete = cJSON_CreateObject();
  cJSON_AddStringToObject(complete, "jobId", args->job_id);
  cJSON_AddItemToObject(complete, "result", result);
  kdp_send_event(KDP_EVT_JOB_COMPLETE, complete);

  klog("P4", "soak %s done — %lu/%lu ok, %lu failed", args->job_id,
       (unsigned long)successful, (unsigned long)args->captures,
       (unsigned long)failed);

  viewfinder_release();
  capture_unlock();
  free(args);
  taskmon_task_done_sized("soak", 8192);
  vTaskDelete(NULL);
}

void kdp_handle_soak_test(uint32_t seq, cJSON *req) {
  int index = kdp_cam_index_from_request(req);
  if (index != 0) {
    kdp_send_nack(KDP_CMD_CAMERA_SOAK_TEST, seq,
              index < 0 ? "INVALID_ARGUMENT" : "CAMERA_OFFLINE",
              "Soak test runs on cam1 in Milestone 1B");
    return;
  }
  camlink_info_t info;
  camlink_get_info(&info);
  if (!info.online) {
    kdp_send_nack(KDP_CMD_CAMERA_SOAK_TEST, seq, "CAMERA_OFFLINE", "Camera node not connected");
    return;
  }
  if (!storage_present()) {
    kdp_send_nack(KDP_CMD_CAMERA_SOAK_TEST, seq, "SD_NOT_MOUNTED", "No durable storage path");
    return;
  }
  if (!capture_lock(0)) {
    kdp_send_nack(KDP_CMD_CAMERA_SOAK_TEST, seq, "BUSY", "A capture or soak run is active");
    return;
  }

  soak_args_t *args = calloc(1, sizeof *args);
  if (args == NULL) {
    capture_unlock();
    kdp_send_nack(KDP_CMD_CAMERA_SOAK_TEST, seq, "OUT_OF_MEMORY", "No memory for soak state");
    return;
  }

  const cJSON *captures = cJSON_GetObjectItem(req, "captures");
  const cJSON *delay = cJSON_GetObjectItem(req, "delayMs");
  const cJSON *quality = cJSON_GetObjectItem(req, "jpegQuality");
  const cJSON *keep = cJSON_GetObjectItem(req, "keepAll");
  args->captures = (uint32_t)kdp_clamp_num(captures, 1, 1000, 100);
  args->delay_ms = (uint32_t)kdp_clamp_num(delay, 100, 60000, 1000);
  /*
   * jpegQuality is a 60..95 percentage on the wire and 5..63 at the sensor,
   * inverted. This stored the wire value straight into the field run_capture()
   * hands to camlink_capture(), so a soak asking for 95 ran the sensor at its
   * worst setting and every byte the run measured came from a different JPEG
   * than the product path makes. Out of range is refused rather than clamped:
   * a soak reports numbers someone will compare against a spec, so it must run
   * what was asked for or nothing.
   */
  int sensor_quality = -1; /* -1: leave the node on its configured quality */
  if (quality != NULL && !cJSON_IsNull(quality)) {
    const long percent = kdp_clamp_num(quality, 0, 1000, -1);
    if (percent < 60 || percent > 95) {
      free(args);
      capture_unlock();
      kdp_send_nack(KDP_CMD_CAMERA_SOAK_TEST, seq, "INVALID_ARGUMENT",
                "jpegQuality must be 60..95");
      return;
    }
    sensor_quality = capture_quality_to_sensor((int)percent);
  }
  args->jpeg_quality = sensor_quality;
  args->keep_all = cJSON_IsTrue(keep);
  snprintf(args->job_id, sizeof args->job_id, "job_%lu", (unsigned long)++s_job_counter);

  /* soak_task owns `args` from here and free()s it when the run ends - which
   * can be before xTaskCreate() has even returned, since it runs at priority 5
   * on a core this task does not pin. The reply is built from this copy. */
  char job_id[sizeof args->job_id];
  strlcpy(job_id, args->job_id, sizeof job_id);

  if (xTaskCreate(soak_task, "soak", 8192, args, 5, NULL) != pdPASS) {
    free(args);
    capture_unlock();
    kdp_send_nack(KDP_CMD_CAMERA_SOAK_TEST, seq, "OUT_OF_MEMORY", "Could not start soak task");
    return;
  }

  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "jobId", job_id);
  cJSON_AddBoolToObject(json, "accepted", true);
  kdp_send_json(KDP_CMD_CAMERA_SOAK_TEST, seq, json);
}
