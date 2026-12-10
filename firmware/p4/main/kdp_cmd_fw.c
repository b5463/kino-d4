/* FW_QUERY..FW_STATUS, ENTER/EXIT_MAINTENANCE, REBOOT and FACTORY_RESET. */
#include "kdp_server_internal.h"

#include "cam_link.h"
#include "capture.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "factory_reset.h"
#include "freertos/task.h"
#include "fw_update.h"
#include "klog.h"
#include "maint.h"
#include "net_link.h"
#include "pure.h"

/**
 * What every image on this body is running.
 *
 * The versions are read here; the update itself is FW_BEGIN..FW_STATUS below
 * (fw_update.c), now that both the P4 and the nodes carry two OTA slots.
 * `state` is live: a target mid-update says so.
 *
 * It exists now because the D4 gained a sixth image. Issue #133 requires the
 * C6 slave version to be reportable alongside the P4 and the nodes: a C6
 * running a stale hosted image is a second thing that can be out of date in
 * the field, and a version model that cannot name it cannot diagnose it.
 *
 * An empty `version` means "could not read one", never version zero — a node
 * that has never answered, or a C6 with no transport to it. `state` describes
 * an update in progress, so an unreachable target is `idle`: nothing failed,
 * nothing was attempted. Reporting `error` there would send someone to
 * re-flash a chip that is merely unwired.
 */
void kdp_handle_fw_query(uint32_t seq) {
  cJSON *json = cJSON_CreateObject();
  cJSON *targets = cJSON_AddObjectToObject(json, "targets");

  cJSON *p4 = cJSON_AddObjectToObject(targets, "p4");
  cJSON_AddStringToObject(p4, "version", KINO_FW_VERSION);
  cJSON_AddStringToObject(p4, "state", fw_update_state(FW_T_P4));

  for (int cam = 1; cam <= 4; cam++) {
    camlink_info_t info;
    /* Channels are 0-based and this loop is 1-based for the key; it passed
     * `cam` straight through and reported cam2's node as cam1's. */
    camlink_get_info_ch(cam - 1, &info);
    char key[8];
    snprintf(key, sizeof key, "cam%d", cam);
    cJSON *t = cJSON_AddObjectToObject(targets, key);
    /* A node that has never answered reports "", not a guess. No camera node
     * has ever been connected to a P4 (HARDWARE_VALIDATION.md), so this is
     * the ordinary case rather than the exceptional one. */
    cJSON_AddStringToObject(t, "version", info.online ? info.firmware : "");
    cJSON_AddStringToObject(t, "state", fw_update_state((fw_target_t)(FW_T_CAM1 + cam - 1)));
  }

  net_status_t net;
  net_link_status(&net, esp_timer_get_time() / 1000);
  cJSON *c6 = cJSON_AddObjectToObject(targets, "c6");
  cJSON_AddStringToObject(c6, "version", net.c6_version);
  cJSON_AddStringToObject(c6, "state", "idle");
  /* Additive, and the field that makes the empty version above readable: the
   * chip is fitted and this firmware has no route to it, which is neither
   * "absent" nor "broken". Without this a host sees an empty version and
   * cannot tell which. */
  cJSON_AddBoolToObject(c6, "fitted", net.radio_fitted);
  cJSON_AddBoolToObject(c6, "reachable", net.radio_routed);
  /* Additive: true only on a build that carries a release public key and
   * refuses an FW_BEGIN without a valid `signature` (docs/RELEASE_TRUST.md). */
  cJSON_AddBoolToObject(json, "signed", fw_update_signed());

  kdp_send_json(KDP_CMD_FW_QUERY, seq, json);
}

/*
 * The update path (contract FW_* 0x61..0x65; fw_update.c does the work).
 *
 * FW_BEGIN names the target, the size and the SHA-256; FW_CHUNK carries an
 * 8-byte little-endian header - sessionId, offset - then data; FW_END
 * verifies and applies. Studio's updater (apps/studio/src/firmware/updater.ts)
 * is the client this matches: it expects the P4 to answer FW_END and then
 * drop the link as it restarts, and it polls FW_STATUS for a camera target
 * until "ready".
 */
void kdp_handle_fw_begin(uint32_t seq, cJSON *req) {
  const cJSON *target = cJSON_GetObjectItem(req, "target");
  const cJSON *size = cJSON_GetObjectItem(req, "size");
  const cJSON *sha = cJSON_GetObjectItem(req, "sha256");
  const cJSON *version = cJSON_GetObjectItem(req, "version");
  const cJSON *signature = cJSON_GetObjectItem(req, "signature");
  fw_target_t t;
  if (!cJSON_IsString(target) || !fw_update_target_parse(target->valuestring, &t)) {
    kdp_send_nack(KDP_CMD_FW_BEGIN, seq, "INVALID_ARGUMENT", "target must be p4 or cam1..cam4");
    return;
  }
  if (!cJSON_IsNumber(size) || size->valuedouble < 0 || size->valuedouble > 4294967295.0) {
    kdp_send_nack(KDP_CMD_FW_BEGIN, seq, "BAD_SIZE", "size must be a byte count");
    return;
  }
  uint32_t sid = 0, chunk = 0;
  fw_refusal_t why = {"ERROR", "Update could not start"};
  const esp_err_t err = fw_update_begin(t, (uint32_t)size->valuedouble,
                                        cJSON_IsString(sha) ? sha->valuestring : NULL,
                                        cJSON_IsString(version) ? version->valuestring : "",
                                        cJSON_IsString(signature) ? signature->valuestring : NULL,
                                        &sid, &chunk, &why);
  if (err != ESP_OK) {
    kdp_send_nack(KDP_CMD_FW_BEGIN, seq, why.code, why.message);
    return;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "sessionId", (double)sid);
  cJSON_AddNumberToObject(json, "chunkSize", (double)chunk);
  kdp_send_json(KDP_CMD_FW_BEGIN, seq, json);
}

void kdp_handle_fw_chunk(uint32_t seq, const uint8_t *payload, uint32_t len) {
  if (payload == NULL || len < 9) {
    kdp_send_nack(KDP_CMD_FW_CHUNK, seq, "INVALID_ARGUMENT",
              "A chunk is an 8-byte sessionId/offset header and data");
    return;
  }
  const uint32_t sid = (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) |
                       ((uint32_t)payload[2] << 16) | ((uint32_t)payload[3] << 24);
  const uint32_t offset = (uint32_t)payload[4] | ((uint32_t)payload[5] << 8) |
                          ((uint32_t)payload[6] << 16) | ((uint32_t)payload[7] << 24);
  fw_refusal_t why = {"ERROR", "Chunk refused"};
  const esp_err_t err = fw_update_chunk(sid, offset, payload + 8, len - 8, &why);
  if (err != ESP_OK) {
    kdp_send_nack(KDP_CMD_FW_CHUNK, seq, why.code, why.message);
    return;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddNumberToObject(json, "received", (double)(len - 8));
  kdp_send_json(KDP_CMD_FW_CHUNK, seq, json);
}

void kdp_handle_fw_end(uint32_t seq) {
  bool verified = false;
  fw_refusal_t why = {"ERROR", "Update could not finish"};
  const esp_err_t err = fw_update_end(&verified, &why);
  if (err != ESP_OK) {
    kdp_send_nack(KDP_CMD_FW_END, seq, why.code, why.message);
    return;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddBoolToObject(json, "verified", verified);
  kdp_send_json(KDP_CMD_FW_END, seq, json);
}

void kdp_handle_fw_abort(uint32_t seq) {
  fw_update_abort();
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  kdp_send_json(KDP_CMD_FW_ABORT, seq, json);
}

/*
 * Maintenance (contract 0x50/0x51; maint.c does the work, #242). ENTER takes
 * the capture lock and keeps it, so the shutter and CAMERA_CAPTURE answer
 * BUSY until EXIT, a restart, or 600 s without an ENTER or FW_* command.
 * Entering while a capture or a bench command holds the lock past 2 s is
 * INVALID_STATE. ENTER while already in refreshes the deadline. EXIT while
 * out is still ok. FW_BEGIN outside maintenance still works this release
 * (firmware-contract/README.md, the FW_* deviations); MAINT_REQUIRED comes
 * after.
 */
void kdp_handle_enter_maintenance(uint32_t seq) {
  if (maint_enter() != ESP_OK) {
    kdp_send_nack(KDP_CMD_ENTER_MAINTENANCE, seq, "INVALID_STATE", "A capture is running");
    return;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  kdp_send_json(KDP_CMD_ENTER_MAINTENANCE, seq, json);
}

void kdp_handle_exit_maintenance(uint32_t seq) {
  maint_exit("EXIT_MAINTENANCE from the host");
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  kdp_send_json(KDP_CMD_EXIT_MAINTENANCE, seq, json);
}

void kdp_handle_fw_status(uint32_t seq, cJSON *req) {
  const cJSON *target = cJSON_GetObjectItem(req, "target");
  fw_target_t t = FW_T_P4;
  if (cJSON_IsString(target) && !fw_update_target_parse(target->valuestring, &t)) {
    kdp_send_nack(KDP_CMD_FW_STATUS, seq, "INVALID_ARGUMENT", "target must be p4 or cam1..cam4");
    return;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "target", fw_update_target_name(t));
  cJSON_AddStringToObject(json, "state", fw_update_state(t));
  if (t == FW_T_P4) {
    cJSON_AddStringToObject(json, "version", KINO_FW_VERSION);
  } else {
    camlink_info_t info;
    camlink_get_info_ch((int)t - FW_T_CAM1, &info);
    cJSON_AddStringToObject(json, "version", info.online ? info.firmware : "");
  }
  const char *error = fw_update_error(t);
  if (error[0] != '\0') cJSON_AddStringToObject(json, "error", error);
  kdp_send_json(KDP_CMD_FW_STATUS, seq, json);
}

/* REBOOT and FACTORY_RESET restart the body 200 ms after the reply. Refused
 * BUSY while a firmware update session is open, the body is in maintenance,
 * or a photograph is between its trigger and its META.JSON: the restart would
 * cut it (restart_gate, the rule the glass uses). A bench capture and a soak
 * run are not refused, so REBOOT still ends a bench that hangs. A capture
 * stage older than 30 s is a hang and is not refused, and REBOOT
 * {"force":true} skips the capture check. It does not skip the other two:
 * FW_ABORT and EXIT_MAINTENANCE end those. */
static bool restart_refused(uint8_t cmd, uint32_t seq, bool force) {
  switch (restart_gate(force)) {
    case PURE_RESTART_UPDATE:
      kdp_send_nack(cmd, seq, "BUSY", "A firmware update is running. Send FW_ABORT first");
      return true;
    case PURE_RESTART_MAINT:
      kdp_send_nack(cmd, seq, "BUSY", "In maintenance. Send EXIT_MAINTENANCE first");
      return true;
    case PURE_RESTART_CAPTURE:
      kdp_send_nack(cmd, seq, "BUSY", "A capture is running");
      return true;
    case PURE_RESTART_OK:
    default:
      return false;
  }
}

void kdp_handle_reboot(uint32_t seq, const cJSON *req) {
  const bool force = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "force"));
  if (force) klog("P4", "REBOOT forced: capture stage %d", (int)capture_stage());
  if (restart_refused(KDP_CMD_REBOOT, seq, force)) return;
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  kdp_send_json(KDP_CMD_REBOOT, seq, json); /* answer first, reboot after */
  vTaskDelay(pdMS_TO_TICKS(200));
  esp_restart();
}

/* The POWER screen's factory reset, for a host: the same erase
 * (factory_reset.h), then the reboot. Photographs stay on the card. */
void kdp_handle_factory_reset(uint32_t seq) {
  if (restart_refused(KDP_CMD_FACTORY_RESET, seq, false)) return;
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  kdp_send_json(KDP_CMD_FACTORY_RESET, seq, json);
  factory_reset_erase();
  vTaskDelay(pdMS_TO_TICKS(200));
  esp_restart();
}
