// The sync-edge witness: counts and timestamps the P4's SYNC_OUT pulse (#165).
#include "board_xiao_s3.h"
#include "cJSON.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "node_internal.h"

/*
 * The sync edge, observed - measurement only (#165).
 *
 * The P4 pulses SYNC_OUT (200 us high) at every grouped shutter, before the
 * four capture commands go out. Until 0.4.30 no node read it. Now the rising
 * edge on BOARD_SYNC_IN is timestamped in this node's esp_timer domain and
 * counted, and the CAPTURE reply reports the last edge beside the frame's own
 * DMA-arm time. (frameStartUs - syncEdgeUs) is then comparable across nodes
 * with no shared clock, because every node measures its own frame against the
 * same physical edge.
 *
 * What the edge does NOT do: it does not start an exposure, arm the sensor, or
 * change which frame the driver hands back. The OV3660 free-runs and the
 * capture below still returns the frame in flight when the command arrives.
 * This is the instrument, not the mechanism; it exists so the spread can be
 * measured before anything is tuned.
 *
 * ISR discipline: timestamp and count, nothing else. Both are read under a
 * critical section in node_handle_capture so seq and edge are one snapshot. The
 * counter is the generation id the P4 attributes replies by - each grouped
 * shutter must advance it by exactly one on every node.
 */
/*
 * Dead time after an accepted edge, in which further rising edges are counted
 * but not taken as a new pulse.
 *
 * The P4 fires one 200 us pulse per grouped shutter and shutters are seconds
 * apart, so two pulses can never legitimately be 10 ms apart - SYNC_BENCH is
 * held to >= 20 ms for the same reason. Against that, the baseline measured
 * eleven extra rising edges in 733 pulses on an unterminated 28 AWG fan-out to
 * four inputs (deltas of 2, and once 4 and once 6), and never a missed one:
 * the line rings, most visibly on cam2 and cam4. 10 ms is fifty times the
 * pulse width and five hundred times any ringing, so one pulse-event becomes
 * exactly one counted edge without a component change. The raw count is kept
 * beside the accepted one so the ringing stays visible instead of being
 * silently filtered away (#165 edge audit).
 */
#define SYNC_DEADTIME_US 10000

static volatile int64_t s_sync_edge_us;   /* last ACCEPTED edge */
static volatile uint32_t s_sync_seq;      /* accepted edges: the generation id */
static volatile uint32_t s_sync_raw;      /* every rising edge the pin produced */
static volatile uint32_t s_sync_rejected; /* raw edges inside the dead time */
static bool s_sync_input_ready;
/* The ISR can run on either core, so the snapshot below needs a spinlock and
 * not just this core's interrupt mask. */
static portMUX_TYPE s_sync_mux = portMUX_INITIALIZER_UNLOCKED;

static void IRAM_ATTR sync_isr(void *arg) {
  (void)arg;
  const int64_t now = esp_timer_get_time();
  portENTER_CRITICAL_ISR(&s_sync_mux);
  s_sync_raw++;
  if (s_sync_seq == 0 || now - s_sync_edge_us >= SYNC_DEADTIME_US) {
    s_sync_edge_us = now;
    s_sync_seq++;
  } else {
    s_sync_rejected++;
  }
  portEXIT_CRITICAL_ISR(&s_sync_mux);
}

bool node_sync_init(void) {
  const gpio_config_t io = {
      .pin_bit_mask = 1ULL << BOARD_SYNC_IN,
      .mode = GPIO_MODE_INPUT,
      /* The P4 idles the line low and pulses high; an unwired input must read
       * low too, so a node with no sync wire reports no edges instead of the
       * mains hum on a floating pin. */
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_ENABLE,
      .intr_type = GPIO_INTR_POSEDGE,
  };
  if (gpio_config(&io) != ESP_OK) return false;
  /* The camera driver does not own the GPIO ISR service; if something else
   * installed it first that is fine, only a real failure leaves the input
   * unarmed. IRAM so the edge is still seen while the cache is off. */
  esp_err_t err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
  if (gpio_isr_handler_add(BOARD_SYNC_IN, sync_isr, NULL) != ESP_OK) return false;
  s_sync_input_ready = true;
  return true;
}

/* One consistent set of counters. Taken under the ISR's own spinlock, so a
 * reply can never carry a sequence from one edge and a timestamp from the
 * next. */
void node_sync_snapshot(uint32_t *seq, int64_t *edge_us, uint32_t *raw, uint32_t *rejected) {
  portENTER_CRITICAL(&s_sync_mux);
  *seq = s_sync_seq;
  *edge_us = s_sync_edge_us;
  if (raw != NULL) *raw = s_sync_raw;
  if (rejected != NULL) *rejected = s_sync_rejected;
  portEXIT_CRITICAL(&s_sync_mux);
}

/* The sync counters on every reply that describes the node, so the P4 knows
 * the count before the first shutter, can hold the node to one accepted edge
 * per pulse it fired, and can see the raw edge rate underneath. */
void node_sync_add_json(cJSON *json) {
  uint32_t seq, raw, rejected;
  int64_t edge;
  node_sync_snapshot(&seq, &edge, &raw, &rejected);
  cJSON_AddNumberToObject(json, "syncSeq", (double)seq);
  cJSON_AddNumberToObject(json, "syncRawEdges", (double)raw);
  cJSON_AddNumberToObject(json, "syncRejected", (double)rejected);
  if (seq > 0) {
    cJSON_AddNumberToObject(json, "syncEdgeUs", (double)edge);
  } else {
    cJSON_AddNullToObject(json, "syncEdgeUs");
  }
  cJSON_AddNumberToObject(json, "syncDeadtimeUs", SYNC_DEADTIME_US);
  cJSON_AddBoolToObject(json, "syncInput", s_sync_input_ready);
}
