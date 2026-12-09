// NL_CMD_SET_BAUD and the revert that follows a switch nothing confirmed.
#include "board_xiao_s3.h"
#include "cJSON.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "node_internal.h"
#include "node_link/node_link.h"

static const char *TAG = "node_server";

/*
 * The link's speed, and the deadline a provisional one lives under.
 *
 * s_baud is what the UART is set to now. s_baud_revert_us is non-zero while a
 * switch is unconfirmed: the first frame that decodes at the new rate clears
 * it, and the loop putting the baud back is what happens if none does. See
 * NL_CMD_SET_BAUD in node_link.h for why a link with two wires has to be able
 * to change its mind alone.
 */
static uint32_t s_baud = NL_DEFAULT_BAUD;
static int64_t s_baud_revert_us;

uint32_t node_baud(void) { return s_baud; }

void node_baud_confirm(void) { s_baud_revert_us = 0; }

void node_handle_set_baud(uint32_t seq, const cJSON *req) {
  static const uint32_t supported[NL_BAUD_SUPPORTED_N] = NL_BAUD_SUPPORTED_LIST;
  const cJSON *want = cJSON_GetObjectItem(req, "baud");
  if (!cJSON_IsNumber(want)) {
    node_send_nack(NL_CMD_SET_BAUD, seq, "INVALID_ARGUMENT", "baud must be a number");
    return;
  }
  const double asked = want->valuedouble;
  uint32_t baud = 0;
  for (int i = 0; i < NL_BAUD_SUPPORTED_N; i++) {
    if (asked == (double)supported[i]) baud = supported[i];
  }
  if (baud == 0) {
    node_send_nack(NL_CMD_SET_BAUD, seq, "INVALID_ARGUMENT", "Unsupported baud");
    return;
  }
  /* Not while a photograph is being read out of this node: the body would be
   * mid-transfer and a rate change under it loses the frame. */
  if (node_frame_held()) {
    node_send_nack(NL_CMD_SET_BAUD, seq, "BUSY", "A frame is held; release it first");
    return;
  }

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddNumberToObject(json, "baud", (double)baud);
  cJSON_AddNumberToObject(json, "revertMs", (double)NL_BAUD_PROBE_MS);
  node_send_json(NL_CMD_SET_BAUD, seq, json);

  if (baud == s_baud) return;

  /*
   * The reply leaves at the OLD rate, and the switch waits for it.
   *
   * uart_wait_tx_done returns when the last bit has left the shift register,
   * not when the driver has accepted the bytes. Switching before that would
   * corrupt the tail of the one message that tells the body what is about to
   * happen.
   */
  uart_wait_tx_done(BOARD_LINK_UART_NUM, pdMS_TO_TICKS(500));
  if (uart_set_baudrate(BOARD_LINK_UART_NUM, baud) != ESP_OK) {
    /* The reply has already said ok; it has to leave before the switch. The
     * node stays at the old rate and s_baud says so. The body hears nothing
     * at the new one and comes back on its own revert. */
    ESP_LOGE(TAG, "baud %lu refused by the driver; still at %lu", (unsigned long)baud,
             (unsigned long)s_baud);
    return;
  }
  /* Whatever was mid-flight at the old rate is now noise. */
  node_link_drop_rx();
  s_baud = baud;
  s_baud_revert_us = esp_timer_get_time() + (int64_t)NL_BAUD_PROBE_MS * 1000;
  ESP_LOGI(TAG, "link at %lu baud, reverting in %d ms unless something arrives",
           (unsigned long)baud, NL_BAUD_PROBE_MS);
}

/** Put the link back on the default after a switch nothing confirmed. */
void node_baud_poll(void) {
  if (s_baud_revert_us == 0) return;
  if (esp_timer_get_time() < s_baud_revert_us) return;
  if (s_baud == NL_DEFAULT_BAUD) {
    s_baud_revert_us = 0;
    return;
  }
  uart_wait_tx_done(BOARD_LINK_UART_NUM, pdMS_TO_TICKS(100));
  if (uart_set_baudrate(BOARD_LINK_UART_NUM, NL_DEFAULT_BAUD) != ESP_OK) {
    /* Still at the old rate, and s_baud goes on saying so. Again in 100 ms. */
    ESP_LOGE(TAG, "revert to %d refused by the driver; still at %lu baud", NL_DEFAULT_BAUD,
             (unsigned long)s_baud);
    s_baud_revert_us = esp_timer_get_time() + 100000;
    return;
  }
  s_baud_revert_us = 0;
  node_link_drop_rx();
  ESP_LOGW(TAG, "nothing arrived at %lu baud; back to %d", (unsigned long)s_baud,
           NL_DEFAULT_BAUD);
  s_baud = NL_DEFAULT_BAUD;
}
