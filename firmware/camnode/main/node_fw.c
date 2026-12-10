// Firmware update over the link: NL_CMD_FW_*, the idle abandon and the
// confirm-on-HELLO that keeps a new image from being rolled back.
#include <stdio.h>
#include <string.h>

#include "board_xiao_s3.h"
#include "cJSON.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kdp/crc32.h"
#include "mbedtls/sha256.h"
#include "node_fw_rules.h"
#include "node_internal.h"
#include "node_link/node_link.h"

static const char *TAG = "node_fw";

static struct {
  bool open;
  esp_ota_handle_t handle;
  const esp_partition_t *part;
  uint32_t size;
  uint32_t received;
  uint32_t last_len; /* the last chunk written, to know it when it comes again */
  uint32_t last_crc;
  uint8_t want[32];
  mbedtls_sha256_context sha;
} s_fw;

static void fw_drop(void) {
  if (!s_fw.open) return;
  esp_ota_abort(s_fw.handle);
  mbedtls_sha256_free(&s_fw.sha);
  s_fw.open = false;
}

/*
 * An update the body walked away from ends here (#211).
 *
 * The body drops its side of a session on the first chunk that fails and
 * does not always get an FW_ABORT through, so after a link glitch this node
 * held an open OTA handle and a live SHA context until it restarted. The
 * figure is NFW_IDLE_ABANDON_US (node_fw_rules.h).
 */
static int64_t s_fw_touch_us;

void node_fw_idle_poll(void) {
  if (!nfw_idle(s_fw.open, s_fw_touch_us, esp_timer_get_time())) return;
  ESP_LOGW(TAG, "update abandoned: no chunk for 60 s at %lu of %lu B",
           (unsigned long)s_fw.received, (unsigned long)s_fw.size);
  fw_drop();
}

/*
 * The running image is good once the P4 has spoken to it. With rollback on,
 * a new image boots in PENDING_VERIFY and is rolled back on the next reset
 * unless something confirms it; the first HELLO answered is that something,
 * because a node the P4 can talk to is a node that works.
 */
void node_fw_confirm_running(void) {
  static bool done;
  if (done) return;
  const esp_partition_t *run = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  if (run == NULL || esp_ota_get_state_partition(run, &st) != ESP_OK ||
      st != ESP_OTA_IMG_PENDING_VERIFY) {
    done = true; /* nothing to confirm */
    return;
  }
  /* Done only once the mark is written. A failed one is tried again on the
   * next HELLO; logged as confirmed, the image rolled back on the next
   * reset with nothing to say why. */
  const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "could not confirm the image in %s: %s", run->label, esp_err_to_name(err));
    return;
  }
  done = true;
  ESP_LOGI(TAG, "new image in %s confirmed on first HELLO", run->label);
}

void node_handle_fw_begin(uint32_t seq, cJSON *req) {
  const cJSON *size = cJSON_GetObjectItem(req, "size");
  const cJSON *sha = cJSON_GetObjectItem(req, "sha256");
  uint8_t want[32];
  switch (nfw_begin_check(cJSON_IsNumber(size), cJSON_IsNumber(size) ? size->valuedouble : 0,
                          cJSON_IsString(sha) ? sha->valuestring : NULL, node_frame_held(),
                          want)) {
    case NFW_BEGIN_BAD_SIZE:
      node_send_nack(NL_CMD_FW_BEGIN, seq, "BAD_SIZE", "Image size must be 1 byte to 4 MB");
      return;
    case NFW_BEGIN_BAD_SHA:
      node_send_nack(NL_CMD_FW_BEGIN, seq, "INVALID_ARGUMENT", "sha256 must be 64 hex characters");
      return;
    case NFW_BEGIN_BUSY:
      node_send_nack(NL_CMD_FW_BEGIN, seq, "BUSY", "A frame is held; release it first");
      return;
    case NFW_BEGIN_OK:
    default:
      break;
  }
  fw_drop(); /* a new BEGIN supersedes a stale session */
  const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
  if (next == NULL) {
    node_send_nack(NL_CMD_FW_BEGIN, seq, "HARDWARE_ERROR",
                   "No OTA slot: this node is on the single-app partition table");
    return;
  }
  const uint32_t bytes = (uint32_t)size->valuedouble;
  if (bytes > next->size) {
    node_send_nack(NL_CMD_FW_BEGIN, seq, "BAD_SIZE", "Image is larger than the OTA slot");
    return;
  }
  const esp_err_t err = esp_ota_begin(next, bytes, &s_fw.handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_begin: %s", esp_err_to_name(err));
    node_send_nack(NL_CMD_FW_BEGIN, seq, "FLASH_WRITE", "Could not open the OTA slot");
    return;
  }
  s_fw.open = true;
  s_fw.part = next;
  s_fw.size = bytes;
  s_fw.received = 0;
  s_fw.last_len = 0;
  s_fw_touch_us = esp_timer_get_time();
  memcpy(s_fw.want, want, sizeof want);
  mbedtls_sha256_init(&s_fw.sha);
  mbedtls_sha256_starts(&s_fw.sha, 0);
  ESP_LOGI(TAG, "firmware update: %lu B into %s", (unsigned long)bytes, next->label);

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddNumberToObject(json, "chunkSize", NL_FW_CHUNK_MAX);
  cJSON_AddStringToObject(json, "slot", next->label);
  node_send_json(NL_CMD_FW_BEGIN, seq, json);
}

static void fw_chunk_ack(uint32_t seq, size_t n) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddNumberToObject(json, "received", (double)n);
  node_send_json(NL_CMD_FW_CHUNK, seq, json);
}

void node_handle_fw_chunk(uint32_t seq, const uint8_t *payload, size_t len) {
  const bool whole = len >= 5;
  const uint32_t offset = whole ? nfw_chunk_offset(payload) : 0;
  const uint8_t *data = whole ? payload + 4 : payload;
  const size_t n = whole ? len - 4 : 0;
  const uint32_t crc = whole ? kdp_crc32(data, n) : 0;
  switch (nfw_chunk_check(s_fw.open, len, offset, s_fw.received, s_fw.size, n, crc,
                          s_fw.last_len, s_fw.last_crc)) {
    case NFW_CHUNK_NO_SESSION:
      node_send_nack(NL_CMD_FW_CHUNK, seq, "NO_SESSION", "No update session is open");
      return;
    case NFW_CHUNK_TOO_SHORT:
      node_send_nack(NL_CMD_FW_CHUNK, seq, "INVALID_ARGUMENT",
                     "A chunk is 4 bytes of offset and data");
      return;
    case NFW_CHUNK_REPEAT:
      /* The last chunk again, its ACK lost on the way to the body. It is in
       * the slot already: acknowledged again, not written twice. */
      s_fw_touch_us = esp_timer_get_time();
      fw_chunk_ack(seq, n);
      return;
    case NFW_CHUNK_BAD_OFFSET: {
      char msg[64];
      snprintf(msg, sizeof msg, "Chunks must arrive in order; next offset is %lu",
               (unsigned long)s_fw.received);
      node_send_nack(NL_CMD_FW_CHUNK, seq, "BAD_OFFSET", msg);
      return;
    }
    case NFW_CHUNK_BAD_SIZE:
      node_send_nack(NL_CMD_FW_CHUNK, seq, "BAD_SIZE", "Chunk runs past the image size");
      return;
    case NFW_CHUNK_WRITE:
    default:
      break;
  }
  const esp_err_t err = esp_ota_write(s_fw.handle, data, n);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_write at %lu: %s", (unsigned long)offset, esp_err_to_name(err));
    fw_drop();
    node_send_nack(NL_CMD_FW_CHUNK, seq, "FLASH_WRITE", "Flash write failed");
    return;
  }
  mbedtls_sha256_update(&s_fw.sha, data, n);
  s_fw.received += (uint32_t)n;
  s_fw.last_len = (uint32_t)n;
  s_fw.last_crc = crc;
  s_fw_touch_us = esp_timer_get_time();
  fw_chunk_ack(seq, n);
}

void node_handle_fw_end(uint32_t seq) {
  const nfw_end_t ready = nfw_end_ready(s_fw.open, s_fw.received, s_fw.size);
  if (ready == NFW_END_NO_SESSION) {
    node_send_nack(NL_CMD_FW_END, seq, "NO_SESSION", "No update session is open");
    return;
  }
  if (ready == NFW_END_SHORT) {
    fw_drop();
    node_send_nack(NL_CMD_FW_END, seq, "SHORT_IMAGE", "Not every byte of the image arrived");
    return;
  }
  uint8_t got[32];
  mbedtls_sha256_finish(&s_fw.sha, got);
  if (memcmp(got, s_fw.want, sizeof got) != 0) {
    fw_drop();
    node_send_nack(NL_CMD_FW_END, seq, "CHECKSUM_FAILED", "SHA-256 of the received image does not match");
    return;
  }
  mbedtls_sha256_free(&s_fw.sha);
  s_fw.open = false;
  esp_err_t err = esp_ota_end(s_fw.handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_ota_end: %s", esp_err_to_name(err));
    node_send_nack(NL_CMD_FW_END, seq,
                   err == ESP_ERR_OTA_VALIDATE_FAILED ? "CHECKSUM_FAILED" : "FLASH_WRITE",
                   err == ESP_ERR_OTA_VALIDATE_FAILED ? "Image failed validation"
                                                      : "Could not finish the OTA write");
    return;
  }
  err = esp_ota_set_boot_partition(s_fw.part);
  if (err != ESP_OK) {
    node_send_nack(NL_CMD_FW_END, seq, "FLASH_WRITE", "Could not select the new slot");
    return;
  }
  ESP_LOGI(TAG, "firmware verified into %s; restarting", s_fw.part->label);
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddBoolToObject(json, "verified", true);
  node_send_json(NL_CMD_FW_END, seq, json);
  uart_wait_tx_done(BOARD_LINK_UART_NUM, pdMS_TO_TICKS(500));
  vTaskDelay(pdMS_TO_TICKS(50));
  esp_restart();
}

void node_handle_fw_abort(uint32_t seq) {
  fw_drop();
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  node_send_json(NL_CMD_FW_ABORT, seq, json);
}
