// CAMERA_FOCUS: search, hold, park, mode and the stored positions (#319).
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "cam_link.h"
#include "capture.h"
#include "config_store.h"
#include "kdp/protocol.h"
#include "kdp_server_internal.h"
#include "klog.h"
#include "lens_focus.h"
#include "lens_focus_rules.h"
#include "pure.h"

static const char *const CAM_IDS[LENSFOCUS_CAMS] = {"cam1", "cam2", "cam3", "cam4"};

/* One lens as the contract's CameraFocus. */
cJSON *kdp_focus_object(int cam) {
  lensfocus_cam_t c;
  lensfocus_cam(cam, &c);
  if (!c.fitted) return NULL;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "mode", lensfocus_mode());
  cJSON_AddStringToObject(o, "state", c.state);
  if (c.position >= 0) cJSON_AddNumberToObject(o, "vcmPosition", c.position);
  else cJSON_AddNullToObject(o, "vcmPosition");
  /* The lens drive is a current, not a distance, and nobody has measured
   * one against the other on this module. */
  cJSON_AddNullToObject(o, "estimatedDistanceM");
  cJSON_AddBoolToObject(o, "locked", c.locked);
  return o;
}

void kdp_handle_camera_focus(uint32_t seq, cJSON *req) {
  if (!lensfocus_fitted()) {
    kdp_send_nack(KDP_CMD_CAMERA_FOCUS, seq, "UNSUPPORTED_COMMAND", "No autofocus camera is fitted");
    return;
  }
  const cJSON *action = cJSON_GetObjectItem(req, "action");
  const char *a = cJSON_IsString(action) ? action->valuestring : "";

  if (strcmp(a, "mode") == 0) {
    const cJSON *mode = cJSON_GetObjectItem(req, "mode");
    if (!cJSON_IsString(mode) || !lfr_mode_valid(mode->valuestring)) {
      kdp_send_nack(KDP_CMD_CAMERA_FOCUS, seq, "INVALID_ARGUMENT",
                    "mode must be party-auto | party-fixed | manual");
      return;
    }
    cJSON *patch = cJSON_CreateObject();
    cJSON_AddStringToObject(cJSON_AddObjectToObject(patch, "wiggle"), "focusMode", mode->valuestring);
    /* Saved: a mode chosen for the camera is still chosen after it restarts
     * (the first build merged without saving, and a restart put party-fixed
     * back). */
    esp_err_t err = config_merge(patch);
    cJSON_Delete(patch);
    if (err == ESP_OK) err = config_save();
    if (err != ESP_OK) {
      kdp_send_nack(KDP_CMD_CAMERA_FOCUS, seq, "INTERNAL_ERROR", "The mode was not taken");
      return;
    }
    /* A new mode starts from its own rule, not from a host's old hold. */
    lensfocus_hold(false);
    cJSON *json = cJSON_CreateObject();
    cJSON_AddBoolToObject(json, "ok", true);
    cJSON_AddStringToObject(json, "mode", lensfocus_mode());
    kdp_send_json(KDP_CMD_CAMERA_FOCUS, seq, json);
    return;
  }

  if (strcmp(a, "lock") == 0) {
    const bool locked = !cJSON_IsFalse(cJSON_GetObjectItem(req, "locked"));
    lensfocus_hold(locked);
    cJSON *json = cJSON_CreateObject();
    cJSON_AddBoolToObject(json, "ok", true);
    cJSON_AddBoolToObject(json, "locked", locked);
    kdp_send_json(KDP_CMD_CAMERA_FOCUS, seq, json);
    return;
  }

  if (strcmp(a, "store-fixed") == 0) {
    const uint32_t stored = lensfocus_store_fixed();
    if (stored == 0) {
      kdp_send_nack(KDP_CMD_CAMERA_FOCUS, seq, "NOT_LOCKED", "No camera holds a locked focus to store");
      return;
    }
    cJSON *json = cJSON_CreateObject();
    cJSON_AddBoolToObject(json, "ok", true);
    cJSON *list = cJSON_AddArrayToObject(json, "stored");
    for (int i = 0; i < LENSFOCUS_CAMS; i++) {
      if ((stored & (1u << i)) != 0) cJSON_AddItemToArray(list, cJSON_CreateString(CAM_IDS[i]));
    }
    klog("P4", "party-fixed positions stored for %d lens(es)", __builtin_popcount(stored));
    kdp_send_json(KDP_CMD_CAMERA_FOCUS, seq, json);
    return;
  }

  if (strcmp(a, "trigger") != 0 && strcmp(a, "set") != 0) {
    kdp_send_nack(KDP_CMD_CAMERA_FOCUS, seq, "INVALID_ARGUMENT", "Unknown focus action");
    return;
  }
  /* The lens moves from here on: not under a shutter. */
  if (!capture_lock(2000)) {
    kdp_send_nack(KDP_CMD_CAMERA_FOCUS, seq, "BUSY", "A capture is running");
    return;
  }

  if (strcmp(a, "trigger") == 0) {
    lensfocus_report_t r;
    const esp_err_t err = lensfocus_search_all(&r);
    capture_unlock();
    if (err != ESP_OK) {
      kdp_send_nack(KDP_CMD_CAMERA_FOCUS, seq, "CAM_UNREACHABLE", "No reachable autofocus camera");
      return;
    }
    cJSON *json = cJSON_CreateObject();
    cJSON *cams = cJSON_AddObjectToObject(json, "cams");
    for (int i = 0; i < LENSFOCUS_CAMS; i++) {
      cJSON *o = (r.searched & (1u << i)) != 0 ? kdp_focus_object(i) : NULL;
      if (o == NULL) continue;
      /* Parked on the others' median, not found by its own search: the
       * lens is where it should be and its search still failed. */
      if ((r.focused & (1u << i)) == 0) cJSON_ReplaceItemInObject(o, "state", cJSON_CreateString("failed"));
      /* Where this lens's own search stopped, before the bank was parked on
       * the median: how far the four lenses disagree. */
      else cJSON_AddNumberToObject(o, "foundAt", r.found_at[i]);
      cJSON_AddItemToObject(cams, CAM_IDS[i], o);
    }
    cJSON_AddNumberToObject(json, "ms", r.ms);
    kdp_send_json(KDP_CMD_CAMERA_FOCUS, seq, json);
    return;
  }

  const int cam = kdp_cam_index_from_request(req);
  if (cam < 0) {
    capture_unlock();
    kdp_send_nack(KDP_CMD_CAMERA_FOCUS, seq, "INVALID_ARGUMENT", "set requires a cam");
    return;
  }

  const cJSON *position = cJSON_GetObjectItem(req, "position");
  const int want = cJSON_IsNumber(position) ? (int)pure_num_i64(position->valuedouble, 0, 255) : 0;
  const char *code = "";
  const esp_err_t err = lensfocus_set(cam, want, &code);
  capture_unlock();
  if (err != ESP_OK) {
    char msg[48];
    snprintf(msg, sizeof msg, "%s lens was not moved", CAM_IDS[cam]);
    kdp_send_nack(KDP_CMD_CAMERA_FOCUS, seq, code, msg);
    return;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddStringToObject(json, "cam", CAM_IDS[cam]);
  cJSON_AddNumberToObject(json, "position", want);
  kdp_send_json(KDP_CMD_CAMERA_FOCUS, seq, json);
}
