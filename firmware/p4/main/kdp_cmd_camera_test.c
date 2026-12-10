/* CAMERA_TEST: the measured single-camera bench capture (run_capture) and
 * its reply. The soak job (kdp_cmd_soak.c) runs the same core. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kdp_server_internal.h"

#include "cam_link.h"
#include "capture.h"
#include "clock.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "hardware_validation.h"
#include "kdp/crc32.h"
#include "klog.h"
#include "node_link/node_link.h"
#include "storage.h"
#include "viewfinder.h"

// One capture pipeline at a time: CAMERA_TEST, STORAGE_SELF_TEST, STORAGE_BENCH
// and the soak job all contend for the camera UART, the PSRAM staging buffer
// and the SD write path - and so does the product capture in capture.c. They
// share capture_lock()/capture_unlock() (capture.h), which used to be a second
// mutex here that capture_fire() never looked at. Held for a whole soak run;
// concurrent starts, including a shutter press, get BUSY.

static uint32_t elapsed_ms(int64_t since_us) {
  return (uint32_t)((esp_timer_get_time() - since_us) / 1000);
}

/* The bench camera path's per-chunk read budget. The same 250 ms the shutter
 * path uses (capture.c, CHUNK_READ_TIMEOUT_MS) and for the same measured
 * reason: a healthy chunk under four-way load is ~120 ms and a lost tail is
 * never coming, so this is the price of every failure. It was 3000 here,
 * which made one dropped tail cost twelve times what the product pays.
 * The bench path stays retry-free - see the call site. */
#define BENCH_CHUNK_READ_TIMEOUT_MS 250

// ---- capture core ----
// The measured single-camera path: ping -> node capture -> chunked transfer
// into PSRAM (verified against the node's CRC) -> SD write -> stored-file
// read-back CRC. Timing buckets are wall-clock on the P4 side; none of them
// is exposure timing and none may ever be reported as skew.

static const char *CAPTURE_RESOLUTION = "1600x1200";

static char *build_meta_json(const capture_result_t *r, const char *node_fw) {
  // kino.capture v1. Diagnostic figures ride as passthrough fields; the
  // reserved `timing` skew block stays absent — no telemetry exists yet and
  // faking keys is worse than absence (contract D6).
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "schema", "kino.capture");
  cJSON_AddNumberToObject(json, "version", 1);
  cJSON_AddStringToObject(json, "id", r->capture_id);
  cJSON_AddStringToObject(json, "captureUuid", r->capture_uuid);
  cJSON_AddStringToObject(json, "deviceId", kdp_srv_id.device_id);
  cJSON_AddStringToObject(json, "mode", "single");
  char stamp[40];
  clock_iso8601(stamp, sizeof stamp);
  cJSON_AddStringToObject(json, "capturedAt", stamp);
  cJSON_AddNumberToObject(json, "capturedAtMs", (double)clock_now_ms());
  cJSON_AddStringToObject(json, "clockSource", clock_source_str());
  cJSON_AddNumberToObject(json, "frameCount", 1);
  cJSON_AddStringToObject(json, "resolution", CAPTURE_RESOLUTION);
  cJSON_AddStringToObject(json, "status", "ready");
  cJSON_AddBoolToObject(json, "visible", true);

  cJSON_AddNumberToObject(json, "cameraCount", 1);
  cJSON_AddNumberToObject(json, "cameraIndex", 1);
  cJSON_AddNumberToObject(json, "jpegBytes", r->jpeg_bytes);
  cJSON_AddStringToObject(json, "p4Firmware", KINO_FW_VERSION);
  cJSON_AddStringToObject(json, "nodeFirmware", node_fw);

  cJSON *bench = cJSON_AddObjectToObject(json, "benchTiming");
  cJSON_AddNumberToObject(bench, "requestToNodeMs", r->t_request_to_node_ms);
  cJSON_AddNumberToObject(bench, "captureCommandToJpegReadyMs", r->t_capture_ms);
  cJSON_AddNumberToObject(bench, "jpegTransferMs", r->t_transfer_ms);
  cJSON_AddNumberToObject(bench, "sdWriteMs", r->t_sd_ms);

  cJSON *sums = cJSON_AddObjectToObject(json, "checksums");
  cJSON_AddStringToObject(sums, "nodeJpegCrc32", r->crc_node);
  cJSON_AddStringToObject(sums, "transferCrc32", r->crc_transfer);
  cJSON_AddStringToObject(sums, "storedFileCrc32", r->crc_stored);

  char *text = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  return text;
}

static void fail(capture_result_t *r, const char *code, const char *msg) {
  r->ok = false;
  r->err_code = code;
  strlcpy(r->err_msg, msg, sizeof r->err_msg);
  r->err_msg[sizeof r->err_msg - 1] = '\0';
}

/**
 * fail() with the numbers in it. A bench failure that reports only what went
 * wrong costs another run to find out how far it got; these carry the
 * measurement with them so the first run is also the diagnostic one. The
 * code stays a fixed contract string — only the human message varies.
 */
static void failf(capture_result_t *r, const char *code, const char *fmt, ...) {
  r->ok = false;
  r->err_code = code;
  va_list args;
  va_start(args, fmt);
  vsnprintf(r->err_msg, sizeof r->err_msg, fmt, args);
  va_end(args);
}

/* Caller must hold capture_lock(). */
/* The channel's klog source and wire id. CAMERA_TEST reaches all four
 * channels since the four-camera bench (2026-08-30); everything below is per
 * channel because every camlink call has been per channel since M1. */
static const char *cam_tag(int cam) {
  static const char *TAGS[4] = {"C1", "C2", "C3", "C4"};
  return (cam >= 0 && cam < 4) ? TAGS[cam] : "P4";
}
const char *kdp_cam_id_str(int cam) {
  static const char *IDS[4] = {"cam1", "cam2", "cam3", "cam4"};
  return (cam >= 0 && cam < 4) ? IDS[cam] : "cam?";
}

static void run_capture(int cam, int jpeg_quality, bool keep_files, capture_result_t *r) {
  memset(r, 0, sizeof *r);
  r->node_heap_kb = -1;
  r->node_psram_kb = -1;
  r->p4_heap_before = kdp_heap_kb();
  r->p4_psram_before = kdp_psram_kb();
  int64_t t0 = esp_timer_get_time();

  camlink_info_t info;
  camlink_get_info_ch(cam, &info);
  if (!info.online) {
    fail(r, "CAMERA_OFFLINE", "Camera node not connected");
    return;
  }
  if (!info.sensor_detected) {
    fail(r, "SENSOR_NOT_DETECTED", "Node answers but reports no sensor");
    return;
  }
  if (!storage_present()) {
    fail(r, "SD_NOT_MOUNTED", "No durable storage path");
    return;
  }

  // Link health probe — the request-to-node bucket.
  uint32_t rtt = 0;
  if (camlink_ping_ch(cam, &rtt) != ESP_OK) {
    camlink_stats_t s;
    camlink_get_stats_ch(cam, &s);
    failf(r, "NODE_BOOT_TIMEOUT", "Node stopped answering: %lu timeouts, %lu crc, last %s",
          (unsigned long)s.timeouts, (unsigned long)s.crc_errors,
          s.last_error[0] != '\0' ? s.last_error : "-");
    return;
  }
  r->t_request_to_node_ms = rtt;

  // Node capture.
  int64_t t_cap = esp_timer_get_time();
  camlink_capture_result_t cap;
  esp_err_t err = camlink_capture_ch(cam, CAPTURE_RESOLUTION, jpeg_quality,
                                     12000 /* cam_link's CAPTURE_TIMEOUT_MS */, &cap);
  if (err == ESP_ERR_TIMEOUT) {
    failf(r, "TRANSFER_TIMEOUT", "Capture command timed out after %lu ms",
          (unsigned long)elapsed_ms(t_cap));
    return;
  }
  if (err != ESP_OK) {
    fail(r, "CAPTURE_FAILED", "Node rejected or failed the capture");
    return;
  }
  r->t_capture_ms = elapsed_ms(t_cap);
  r->jpeg_bytes = cap.size;
  /* snprintf, not strncpy: at -O2 GCC proves the strncpy form can leave the
   * field unterminated and -Werror=stringop-truncation stops the build. */
  snprintf(r->crc_node, sizeof r->crc_node, "%s", cap.crc32);
  r->node_heap_kb = cap.heap_kb;
  r->node_psram_kb = cap.psram_kb;
  /* Both ends, like capture.c: a size near 4 GB is a node describing memory it
   * does not have, and the allocation below would then be sized by arithmetic
   * on a lie. 1 MiB is twice the largest real frame measured. */
  if (cap.size < 4 || cap.size > 1024u * 1024u) {
    camlink_release_ch(cam, cap.frame_id);
    failf(r, "JPEG_INVALID", "Node reported an implausible JPEG size: %lu B",
          (unsigned long)cap.size);
    return;
  }

  // Transfer into PSRAM, CRC on the fly.
  uint8_t *jpeg = heap_caps_malloc(cap.size, MALLOC_CAP_SPIRAM);
  if (jpeg == NULL) jpeg = malloc(cap.size);
  if (jpeg == NULL) {
    camlink_release_ch(cam, cap.frame_id);
    /* How short we were is the whole point: a 40 KB miss is a tuning
     * problem and a 400 KB miss is a design one. */
    failf(r, "OUT_OF_MEMORY", "JPEG staging wants %lu B, free %lu KB psram / %lu KB heap",
          (unsigned long)cap.size, (unsigned long)kdp_psram_kb(), (unsigned long)kdp_heap_kb());
    return;
  }

  int64_t t_xfer = esp_timer_get_time();
  uint32_t crc_state = kdp_crc32_begin();
  uint32_t offset = 0;
  while (offset < cap.size) {
    size_t want = cap.size - offset;
    if (want > NL_CHUNK_MAX) want = NL_CHUNK_MAX;
    size_t got = 0;
    /*
     * The SHUTTER path's chunk budget, on the shutter path's reasoning.
     *
     * This was 3000 ms - cam_link's DEFAULT_TIMEOUT_MS - while capture.c uses
     * 250. Two policies for one cable: a dropped tail cost the bench path the
     * full 3 s and then failed the frame, so the same fault measured 12x
     * longer here than in the product and looked like a different fault.
     *
     * 250 is not arbitrary, it is measured: a healthy chunk under four-way
     * load takes ~120 ms (CAMERA_LINK_STATS latencyMaxMs 122), and a lost tail
     * is never coming, so the timeout IS the price of the failure. See
     * capture.c's CHUNK_READ_TIMEOUT_MS.
     *
     * STILL RETRY-FREE, deliberately. capture.c's own note on its retry loop
     * says it is "deliberately NOT added to CAMERA_TEST. That path is the
     * bench control for raw link behaviour, and retrying there would hide the
     * very faults it exists to measure." That reasoning holds: this is the
     * control. Only the budget is unified, not the policy.
     */
    esp_err_t rerr = camlink_read_ch(cam, cap.frame_id, offset, jpeg + offset, want,
                                     BENCH_CHUNK_READ_TIMEOUT_MS, &got);
    if (rerr != ESP_OK || got == 0) {
      /* Where it died is the measurement. Failing at the first chunk is a
       * link fault; failing at 80% is a throughput or timeout budget the
       * bench can retune. */
      /* Say what the link said. This used to be hardcoded TRANSFER_TIMEOUT,
       * which is a lie when the node answered BAD_ID - and it did, because a
       * viewfinder frame had replaced the frame being transferred. An hour
       * went into timeout budgets and signal integrity before the real NACK
       * surfaced from CAMERA_LINK_STATS instead of from the error itself. */
      camlink_stats_t xs;
      camlink_get_stats_ch(cam, &xs);
      const bool timed_out = strcmp(xs.last_error, "TIMEOUT") == 0;
      failf(r, timed_out ? "TRANSFER_TIMEOUT" : "TRANSFER_FAILED",
            "Chunk read failed at %lu/%lu B (%lu%%) after %lu ms; link reports %s",
            (unsigned long)offset, (unsigned long)cap.size,
            (unsigned long)(cap.size == 0 ? 0 : (uint64_t)offset * 100 / cap.size),
            (unsigned long)elapsed_ms(t_xfer),
            xs.last_error[0] != '\0' ? xs.last_error : "nothing");
      free(jpeg);
      camlink_release_ch(cam, cap.frame_id);
      return;
    }
    crc_state = kdp_crc32_update(crc_state, jpeg + offset, got);
    offset += got;
  }
  r->t_transfer_ms = elapsed_ms(t_xfer);
  camlink_release_ch(cam, cap.frame_id);

  snprintf(r->crc_transfer, sizeof r->crc_transfer, "%08lx",
           (unsigned long)kdp_crc32_final(crc_state));
  /* No node CRC is a frame nothing checked: failed, as capture.c does. */
  if (r->crc_node[0] == '\0' || strcmp(r->crc_node, r->crc_transfer) != 0) {
    free(jpeg);
    failf(r, "TRANSFER_CRC_MISMATCH", "Checksums disagree over %lu B: node %s, transfer %s",
          (unsigned long)cap.size, r->crc_node[0] != '\0' ? r->crc_node : "no node CRC",
          r->crc_transfer);
    return;
  }
  // JPEG sanity: SOI marker.
  if (jpeg[0] != 0xFF || jpeg[1] != 0xD8) {
    free(jpeg);
    fail(r, "JPEG_INVALID", "Payload does not start with a JPEG SOI marker");
    return;
  }
  /* hwv_cam_item maps to the CAM2-4 registry rows; items without a per-cam
   * row come back HWV_COUNT and hwv_mark_validated ignores them. */
  hwv_mark_validated(hwv_cam_item(cam, HWV_CAM1_CAPTURE), "checksummed capture");
  hwv_mark_validated(hwv_cam_item(cam, HWV_CAM1_JPEG_TRANSFER), "transfer CRC matched node CRC");

  // SD write.
  capture_uuid4(r->capture_uuid, sizeof r->capture_uuid);
  int64_t t_sd = esp_timer_get_time();
  storage_capture_t capture;
  if (storage_capture_open(&capture, r->capture_uuid, "TC") != ESP_OK) {
    free(jpeg);
    fail(r, "SD_WRITE_FAILED", "Could not open the capture folder");
    return;
  }
  /* The frame keeps the channel's own name: a TC folder from cam3 holds
   * C3.JPG, the same name a product capture would give that camera's frame. */
  if (storage_capture_frame_begin(&capture, cam) != ESP_OK) {
    storage_capture_abort(&capture);
    free(jpeg);
    fail(r, "SD_WRITE_FAILED", "Could not open the frame file");
    return;
  }
  snprintf(r->capture_id, sizeof r->capture_id, "%s", capture.id);
  snprintf(r->dir, sizeof r->dir, "%s", capture.dir);
  if (storage_capture_append(&capture, jpeg, cap.size) != ESP_OK) {
    storage_capture_abort(&capture);
    free(jpeg);
    fail(r, "SD_WRITE_FAILED", "JPEG write failed");
    return;
  }
  free(jpeg);

  camlink_info_t node;
  camlink_get_info_ch(cam, &node);
  char *meta = build_meta_json(r, node.firmware);
  esp_err_t committed = meta != NULL ? storage_capture_commit(&capture, meta) : ESP_FAIL;
  if (meta != NULL) cJSON_free(meta);
  if (committed != ESP_OK) {
    storage_capture_abort(&capture);
    fail(r, "SD_WRITE_FAILED", "Commit failed");
    return;
  }
  r->t_sd_ms = elapsed_ms(t_sd);

  // Stored-file read-back — the third checksum.
  char path[80];
  snprintf(path, sizeof path, "%s/C%d.JPG", capture.dir, cam + 1);
  uint32_t stored_crc = 0, stored_bytes = 0;
  /* A capture that failed its read-back is committed and would stay on the
   * card as a finished photograph, in the gallery and in MEDIA_LIST. It is
   * known bad, so it goes. */
  if (storage_file_crc32(path, &stored_crc, &stored_bytes) != ESP_OK) {
    storage_capture_delete(capture.dir);
    r->dir[0] = '\0';
    fail(r, "SD_VERIFY_FAILED", "Stored file could not be read back");
    return;
  }
  snprintf(r->crc_stored, sizeof r->crc_stored, "%08lx", (unsigned long)stored_crc);
  if (stored_bytes != cap.size || strcmp(r->crc_stored, r->crc_transfer) != 0) {
    storage_capture_delete(capture.dir);
    r->dir[0] = '\0';
    fail(r, "SD_VERIFY_FAILED", "Stored file checksum disagrees with transfer");
    return;
  }
  hwv_mark_validated(hwv_cam_item(cam, HWV_CAM1_SD_WRITE), "stored file checksum verified");

  r->crc_match = true;
  r->ok = true;
  r->t_total_ms = elapsed_ms(t0);
  r->p4_heap_after = kdp_heap_kb();
  r->p4_psram_after = kdp_psram_kb();

  klog(cam_tag(cam), "capture %s ok — %lu KB in %lu ms, crc %s verified", r->capture_id,
       (unsigned long)(r->jpeg_bytes / 1024), (unsigned long)r->t_total_ms,
       r->crc_transfer);

  if (!keep_files) {
    storage_capture_delete(r->dir);
    r->dir[0] = '\0';
  }
}

static void capture_result_json(int cam, const capture_result_t *r, cJSON *json) {
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddStringToObject(json, "cam", kdp_cam_id_str(cam));
  cJSON_AddStringToObject(json, "captureUuid", r->capture_uuid);
  cJSON_AddStringToObject(json, "captureId", r->capture_id);
  cJSON_AddStringToObject(json, "resolution", CAPTURE_RESOLUTION);
  cJSON_AddNumberToObject(json, "jpegBytes", r->jpeg_bytes);
  cJSON_AddNumberToObject(json, "jpegKB", (double)(r->jpeg_bytes / 1024));
  cJSON_AddNumberToObject(json, "durationMs", r->t_total_ms);

  cJSON *timing = cJSON_AddObjectToObject(json, "timing");
  cJSON_AddNumberToObject(timing, "requestToNodeMs", r->t_request_to_node_ms);
  cJSON_AddNumberToObject(timing, "captureCommandToJpegReadyMs", r->t_capture_ms);
  cJSON_AddNumberToObject(timing, "jpegTransferMs", r->t_transfer_ms);
  cJSON_AddNumberToObject(timing, "sdWriteMs", r->t_sd_ms);
  cJSON_AddNumberToObject(timing, "totalMs", r->t_total_ms);

  cJSON *sums = cJSON_AddObjectToObject(json, "checksums");
  cJSON_AddStringToObject(sums, "nodeJpegCrc32", r->crc_node);
  cJSON_AddStringToObject(sums, "transferCrc32", r->crc_transfer);
  cJSON_AddStringToObject(sums, "storedFileCrc32", r->crc_stored);
  cJSON_AddBoolToObject(sums, "match", r->crc_match);

  cJSON *mem = cJSON_AddObjectToObject(json, "memory");
  cJSON_AddNumberToObject(mem, "p4HeapKBBefore", r->p4_heap_before);
  cJSON_AddNumberToObject(mem, "p4HeapKBAfter", r->p4_heap_after);
  cJSON_AddNumberToObject(mem, "p4PsramKBBefore", r->p4_psram_before);
  cJSON_AddNumberToObject(mem, "p4PsramKBAfter", r->p4_psram_after);
  if (r->node_heap_kb >= 0) cJSON_AddNumberToObject(mem, "nodeHeapKB", r->node_heap_kb);
  else cJSON_AddNullToObject(mem, "nodeHeapKB");
  if (r->node_psram_kb >= 0) cJSON_AddNumberToObject(mem, "nodePsramKB", r->node_psram_kb);
  else cJSON_AddNullToObject(mem, "nodePsramKB");
}

void kdp_handle_camera_test(uint32_t seq, cJSON *req) {
  int index = kdp_cam_index_from_request(req);
  if (index < 0) {
    kdp_send_nack(KDP_CMD_CAMERA_TEST, seq, "INVALID_ARGUMENT", "cam must be cam1..cam4");
    return;
  }
  if (!capture_lock(0)) {
    kdp_send_nack(KDP_CMD_CAMERA_TEST, seq, "BUSY", "A capture or soak run is active");
    return;
  }
  capture_result_t result;
  /* The node holds ONE frame and a new capture destroys it, so the
   * viewfinder must stop taking its own before this starts: four captures
   * in five failed with BAD_ID mid-transfer while the link reported zero
   * CRC errors. viewfinder_review() then holds the tiles briefly, which is
   * what a camera does with a shot just taken - and they already show the
   * last frame before the shutter. */
  (void)viewfinder_hold(VF_HOLD_MS);
  run_capture(index, -1, true, &result);
  viewfinder_review(450);
  viewfinder_release();
  capture_unlock();

  if (!result.ok) {
    klog(cam_tag(index), "capture FAILED — %s: %s", result.err_code, result.err_msg);
    kdp_send_nack(KDP_CMD_CAMERA_TEST, seq, result.err_code, result.err_msg);
    return;
  }
  cJSON *json = cJSON_CreateObject();
  capture_result_json(index, &result, json);
  kdp_send_json(KDP_CMD_CAMERA_TEST, seq, json);
}

/* The soak job's way in (kdp_cmd_soak.c). cam1 only, as the soak has been
 * since Milestone 1B; run_capture() stays static so the compiler still sees
 * every channel number it is called with. */
void kdp_run_capture_cam1(int jpeg_quality, bool keep_files, capture_result_t *r) {
  run_capture(0, jpeg_quality, keep_files, r);
}
