/* GET_CONFIG, SET_CONFIG, SAVE_CONFIG and RESET_CONFIG, and the one-time
 * move of a device token out of the config document. */
#include <string.h>

#include "kdp_server_internal.h"

#include "config_store.h"
#include "klog.h"
#include "lid.h"
#include "meta.h"
#include "roll_http.h"
#include "roll_state.h"

/* The envelope, minus anything that is write-only. */
static cJSON *config_envelope(void) {
  /* A locked copy, and the revision it was taken at, so the pair agrees. The
   * live document is written from the UI task too (#242). */
  uint32_t rev = 0;
  cJSON *copy = config_snapshot(&rev);
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "schemaVersion", 1);
  cJSON_AddStringToObject(json, "device", kdp_srv_id.device_id);
  cJSON_AddNumberToObject(json, "configRevision", rev);

  if (copy != NULL) {
    /* deviceToken is write-only by contract: it may be set, never read back,
     * and never lands in a Studio backup. What is safe to report is whether
     * one exists. */
    cJSON *roll = cJSON_GetObjectItem(copy, "roll");
    cJSON *creds = roll ? cJSON_GetObjectItem(roll, "credentials") : NULL;
    if (creds != NULL) {
      /* Since 0.4.23 the token lives in roll_state, never in this document
       * (the document keeps a blank deviceToken so its shape is stable), so
       * the store is what answers "is there one". */
      cJSON_DeleteItemFromObject(creds, "deviceToken");
      cJSON_AddBoolToObject(creds, "hasDeviceToken", roll_state_has_credential());
    }
    cJSON_AddItemToObject(json, "config", copy);
  }
  return json;
}

void kdp_handle_get_config(uint32_t seq) {
  kdp_send_json(KDP_CMD_GET_CONFIG, seq, config_envelope());
}

/**
 * Merge a patch into the live config.
 *
 * A merge, not a replace: Studio sends the branch it changed, and replacing
 * would make writing one field clear every other. Not persisted here -
 * SAVE_CONFIG does that, which is what lets a client try a setting and walk
 * away without it surviving a power cycle.
 */
void kdp_handle_set_config(uint32_t seq, const cJSON *req) {
  const cJSON *patch = cJSON_GetObjectItem(req, "config");
  if (!cJSON_IsObject(patch)) patch = req; /* a bare config object is fine too */
  if (!cJSON_IsObject(patch)) {
    kdp_send_nack(KDP_CMD_SET_CONFIG, seq, "BAD_REQUEST", "Expected a config object");
    return;
  }
  /*
   * body.name is 0..24 characters, and that limit is enforced here because
   * this is the only place it is ever written - config_merge() takes whatever
   * document it is handed by design.
   *
   * Refused rather than truncated. A camera that silently shortens the name
   * someone just typed shows a different name from the one that was saved and
   * gives the host nothing to explain it with; a NACK naming the limit is a
   * thing Studio can put next to the field.
   */
  const cJSON *body = cJSON_GetObjectItem(patch, "body");
  const cJSON *name = body ? cJSON_GetObjectItem(body, "name") : NULL;
  if (name != NULL &&
      (!cJSON_IsString(name) || name->valuestring == NULL || strlen(name->valuestring) > 24)) {
    kdp_send_nack(KDP_CMD_SET_CONFIG, seq, "BAD_REQUEST",
              "body.name is a string of at most 24 characters");
    return;
  }
  /*
   * roll.credentials.deviceToken is write-only and never lands in the config
   * document. Studio provisions through this command (rollOps.ts
   * registerRollDevice -> applyConfig), and until 0.4.23 the pair was merged
   * into config where nothing read it - roll_http takes its bearer token from
   * roll_state's record, which only the dev-only self-registration wrote - so
   * a Studio-provisioned camera reported hasDeviceToken true and tokenStatus
   * no-credential side by side (bench 2026-09-02, KD4-D121BC after an NVS
   * wipe). The pair goes to roll_state here; the copy that is merged and saved
   * carries a blank token.
   */
  cJSON *scrubbed = cJSON_Duplicate(patch, true);
  if (scrubbed == NULL) {
    kdp_send_nack(KDP_CMD_SET_CONFIG, seq, "OUT_OF_MEMORY", "No memory to apply the config");
    return;
  }
  /* network.apiBase may be in this patch, and the device token must not
   * follow it to another server (roll_http.h). */
  roll_http_base_mark_t base_mark;
  roll_http_base_mark(&base_mark);
  char cred_id[ROLL_DEVICE_ID_LEN];
  char cred_tok[ROLL_DEVICE_TOKEN_LEN];
  const meta_credential_t cred =
      meta_take_roll_credential(scrubbed, cred_id, sizeof cred_id, cred_tok, sizeof cred_tok);
  if (cred == META_CRED_INVALID) {
    cJSON_Delete(scrubbed);
    kdp_send_nack(KDP_CMD_SET_CONFIG, seq, "BAD_REQUEST",
              "roll.credentials needs a deviceId and a deviceToken that fits");
    return;
  }
  if (cred == META_CRED_OK) {
    const esp_err_t cerr = roll_state_set_credential(cred_id, cred_tok);
    memset(cred_tok, 0, sizeof cred_tok);
    if (cerr != ESP_OK) {
      cJSON_Delete(scrubbed);
      kdp_send_nack(KDP_CMD_SET_CONFIG, seq, "STORAGE_ERROR", "The device credential would not store");
      return;
    }
    klog("P4", "device credential stored for %s", cred_id);
  }
  const esp_err_t merr = config_merge(scrubbed);
  cJSON_Delete(scrubbed);
  /* Whatever the merge said: a token stored above needs its origin. */
  roll_http_base_changed(&base_mark, cred == META_CRED_OK);
  if (merr != ESP_OK) {
    kdp_send_nack(KDP_CMD_SET_CONFIG, seq, "BAD_REQUEST", "Config could not be merged");
    return;
  }
  /* Studio can turn these on and off without a reflash. */
  klog_set_telemetry(config_bool("body.log.telemetry", false));
  lid_set_acting(config_bool("body.coverWatch", false));
  klog("P4", "config set rev %lu", (unsigned long)config_revision());
  kdp_send_json(KDP_CMD_SET_CONFIG, seq, config_envelope());
}

void kdp_server_import_roll_credential(void) {
  /* A token a firmware up to 0.4.22 saved into the config document on Studio's
   * behalf. Moved into roll_state once, then blanked and the document saved,
   * so the secret leaves the NVS config envelope. Runs after roll_state_init. */
  cJSON *copy = config_snapshot(NULL);
  if (copy == NULL) return;
  char id[ROLL_DEVICE_ID_LEN];
  char tok[ROLL_DEVICE_TOKEN_LEN];
  const meta_credential_t cred = meta_take_roll_credential(copy, id, sizeof id, tok, sizeof tok);
  cJSON_Delete(copy);
  if (cred == META_CRED_NONE) return;
  if (cred == META_CRED_OK && !roll_state_has_credential()) {
    if (roll_state_set_credential(id, tok) == ESP_OK) {
      klog("P4", "device credential imported from config for %s", id);
    }
  }
  memset(tok, 0, sizeof tok);
  /* Blanked whatever happened above: a token the store refused is still a
   * secret in the wrong place. */
  cJSON *blank = cJSON_Parse("{\"roll\":{\"credentials\":{\"deviceToken\":\"\"}}}");
  if (blank != NULL) {
    if (config_merge(blank) == ESP_OK) (void)config_save();
    cJSON_Delete(blank);
  }
}

void kdp_handle_save_config(uint32_t seq) {
  const esp_err_t err = config_save();
  if (err == ESP_ERR_INVALID_SIZE) {
    /* The merged document no longer fits nvs_set_str's 4000-byte ceiling
     * (config_store.h). The merge is already live in RAM, so the host must
     * hear that it will not survive a reboot rather than a generic failure. */
    kdp_send_nack(KDP_CMD_SAVE_CONFIG, seq, "STORAGE_ERROR",
              "config document exceeds the 4000-byte NVS limit; not persisted");
    return;
  }
  if (err != ESP_OK) {
    kdp_send_nack(KDP_CMD_SAVE_CONFIG, seq, "STORAGE_ERROR", "NVS write failed");
    return;
  }
  kdp_send_json(KDP_CMD_SAVE_CONFIG, seq, config_envelope());
}

void kdp_handle_reset_config(uint32_t seq) {
  roll_http_base_mark_t base_mark;
  roll_http_base_mark(&base_mark);
  const esp_err_t err = config_reset();
  /* network.apiBase went back to the default: the token stays only if that
   * is the server it came from. */
  roll_http_base_changed(&base_mark, false);
  if (err != ESP_OK) {
    kdp_send_nack(KDP_CMD_RESET_CONFIG, seq, "STORAGE_ERROR", "NVS write failed");
    return;
  }
  kdp_send_json(KDP_CMD_RESET_CONFIG, seq, config_envelope());
}
