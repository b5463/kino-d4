#include "cam_link.h"

#include <string.h>

#include "board_d4v1.h"
#include "board_d4v1_checks.h"
#include "cJSON.h"
#include "driver/uart.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hardware_validation.h"
#include "kdp/decoder.h"
#include "kdp/packet.h"
#include "kdp/protocol.h"
#include "klog.h"
#include "link_rules.h"
#include "node_link/node_link.h"
#include "pure.h"

/* Four chunks deep, not two.
 *
 * The ESP-IDF UART driver DROPS bytes when this ring overflows, and it is
 * installed with a NULL event queue so the overflow is silent. At the
 * sensor's ceiling - QXGA q95, a 90-240 KB frame in 8 KB chunks - the bench
 * saw a chunk arrive 8120 bytes of the 8210 it needed and stop: raising the
 * read timeout from 1500 ms to 4000 ms bought 45 more bytes and never
 * completed a frame, which is what a dropped tail looks like rather than a
 * slow one. crcErrors stayed 0 throughout because the frame never finished to
 * be checked.
 *
 * Eight was tried and made no difference to the overrun rate, which is what
 * rules out "the reader is being outrun" and leaves the ISR being held off as
 * the explanation.
 */
#define LINK_RX_BUF (4 * (NL_CHUNK_MAX + 64))

/* Defined below camlink_init's comment block; used by every request. */
struct channel_s;
static void drain_rx(struct channel_s *ch);
static void channel_heal_if_deaf(struct channel_s *ch);

/*
 * One rate probe, when looking for a node whose rate we do not know (#221).
 *
 * Short on purpose. A node at the rate being tried answers a HELLO in single
 * milliseconds; one at any other rate hears noise and answers nothing, and
 * there is nothing to wait for. Four of these is the worst case for a channel
 * whose node moved, and it happens once per boot.
 */
#define BAUD_PROBE_TIMEOUT_MS 250
/* The largest request the P4 sends a node is a firmware chunk. In PSRAM:
 * four of these in internal SRAM is 9 KB the recovery reserve cannot spare,
 * and the UART driver copies from wherever the bytes are. */
#define LINK_TX_BUF (KDP_HEADER_LEN + 4 + NL_FW_CHUNK_MAX + KDP_CRC_LEN + 64)

/*
 * Decoder storage per channel.
 *
 * KDP_MAX_FRAME is 16402 bytes because the KDP payload cap is 16 KB, but this
 * is the NODE link, not the host link, and NL_CHUNK_MAX is 8192 - a node
 * cannot send a larger frame than that. Four channels at KDP_MAX_FRAME was
 * 66 KB of .bss to hold frames that cannot arrive; sized to what the node
 * link actually permits it is half that. The header and CRC are added back
 * because a full chunk still has to fit with its framing.
 *
 * Plus 64 bytes of slack. Sized exactly to one frame, a single stray byte
 * ahead of a full-size chunk - node boot spew, the tail of a resync - leaves
 * no room for the frame behind it to be assembled. The slack costs nothing and
 * removes a cliff that only appears at the maximum chunk size.
 */
#define LINK_DECODE_BUF (KDP_HEADER_LEN + NL_CHUNK_MAX + KDP_CRC_LEN + 64)

/* The arithmetic above, stated so a change to either constant fails the build
 * rather than the link. A frame whose total exceeds the decoder's cap is
 * resynced past like a corrupt length (decoder.h), so getting this wrong does
 * not crash - it silently discards every full-size chunk, which is far worse
 * to diagnose. */
_Static_assert(NL_CHUNK_MAX + KDP_HEADER_LEN + KDP_CRC_LEN <= LINK_DECODE_BUF,
               "a full NL_CHUNK_MAX chunk plus framing must fit LINK_DECODE_BUF");

#define DEFAULT_TIMEOUT_MS 3000

/*
 * A capture is the node's worst case plus its own work, and the budget has to
 * cover it or the P4 gives up on a frame that was on its way.
 *
 * esp32-camera's FB_GET_TIMEOUT is 4000 ms, and this was sized as two of
 * them - the stale-frame discard, then the fresh frame - plus margin for the
 * node's CRC over 240 KB and its cJSON print, a few hundred milliseconds at
 * -O2. 8000 ms was exactly the two fb_gets with nothing left for the reply,
 * so a node doing precisely what it was asked to do timed out here.
 *
 * That arithmetic predated the node's freshness retry. node_capture.c
 * node_handle_capture() will discard a frame armed before its own command and
 * fetch again, so "two fb_gets" was never the node's worst case once that
 * landed: at 4000 ms each, five of them is 20 s against this 12 s. The node
 * now bounds the whole sequence on ITS side with a wall-clock deadline
 * (node_capture.c, CAPTURE_BUDGET_MS 3000) rather than a retry count, so its
 * worst answer is that plus the CRC and the reply - inside the product path's
 * NODE_CAPTURE_TIMEOUT_MS 4000 (capture.c) and well inside this.
 *
 * This value is unchanged, and stays 12000 until a node-side p99 says
 * otherwise: it is only reached by camlink_capture(), the bench default. The
 * product path passes its own budget.
 */
#define CAPTURE_TIMEOUT_MS 12000

typedef struct channel_s channel_t;

typedef struct {
  uint32_t seq;
  uint8_t cmd; /* what was asked, so a reply's TYPE can be made to echo it */
  bool got;
  bool nack;
  bool truncated; /* the payload did not fit dst_cap and was cut short */
  uint8_t *dst;
  size_t dst_cap;
  size_t len;
  char err_code[24];
  channel_t *ch; /* so the frame callback can reach its own counters */
} pending_t;

/* One camera's entire link. Nothing here is shared with another channel -
 * that separation is what allows two transfers to be in flight at once. */
struct channel_s {
  uart_port_t uart;
  uint32_t baud; /* what this channel runs at now; NL_DEFAULT_BAUD at init */
  int tx_pin;
  int rx_pin;
  const char *tag; /* "C1".."C4", the klog source for this node */
  SemaphoreHandle_t lock;
  uint32_t seq;
  camlink_info_t info;
  camlink_stats_t stats;
  uint8_t decode_storage[LINK_DECODE_BUF];
  kdp_decoder_t decoder;
  uint8_t *tx; /* LINK_TX_BUF, PSRAM */
  pending_t pending;
  /* The seq of the last CAPTURE sent on this channel. Written in request()
   * under the lock; a frame the node reports for this seq (STATUS frameSeq)
   * is the one that CAPTURE made, even if its reply was lost. */
  uint32_t capture_seq;
  /* Timeout log throttling. An absent node is a permanent condition, and the
   * viewfinder asks each camera for a frame several times a second - so an
   * unwired channel produced three log lines a second forever, filling the
   * ring and burying everything that mattered. The first failure keeps its
   * full detail because that is the one that diagnoses the fault; the
   * repeats are counted instead of printed. */
  uint32_t timeout_run;
  int64_t timeout_logged_us;
  /* The UART driver's life on this channel. It is torn down for a camera
   * bank power cycle and put back after it, and put back on its own after
   * a long run of silence (see channel_install). */
  bool installed;
  int64_t installed_us;   /* when the driver was last installed */
  uint32_t reinstalls;    /* how many times since boot, for the stats */
};

/* 36 KB in PSRAM: touched only from tasks with the cache on, never from an
 * ISR and never while a flash write has the cache off. Internal SRAM is what
 * ESP-Hosted's SDIO buffers, the UART rings and every task stack need (#162). */
static EXT_RAM_BSS_ATTR channel_t s_ch[CAMLINK_CAMS];

static bool valid_cam(int cam) { return cam >= 0 && cam < CAMLINK_CAMS && s_ch[cam].lock != NULL; }

/* `online` of all four, bit i for CAM(i+1), for camlink_online_mask(). One
 * byte of internal SRAM; the channel structs are in PSRAM. */
static uint8_t s_online;

/* A channel's `online`, and its bit in s_online. Called with the lock held. */
static void set_online(int cam, bool on) {
  s_ch[cam].info.online = on;
  const uint8_t bit = (uint8_t)(1u << cam);
  if (on) __atomic_fetch_or(&s_online, bit, __ATOMIC_RELEASE);
  else __atomic_fetch_and(&s_online, (uint8_t)~bit, __ATOMIC_RELEASE);
}

uint8_t camlink_online_mask(void) { return __atomic_load_n(&s_online, __ATOMIC_ACQUIRE); }

static void set_last_error(channel_t *ch, const char *code) {
  strlcpy(ch->stats.last_error, code, sizeof ch->stats.last_error);
  ch->stats.last_error[sizeof ch->stats.last_error - 1] = '\0';
}

static void on_frame(const kdp_frame_t *frame, void *ctx) {
  pending_t *p = (pending_t *)ctx;
  channel_t *ch = p->ch;
  ch->stats.rx_frames++;
  /*
   * VERSION, then TYPE, before anything is copied.
   *
   * Neither was checked on this side of the link. node_server.c NACKs
   * BAD_VERSION on a bad inbound version and kdp-framing.md:236-240 says the
   * device should - so the node held the P4 to a rule the P4 did not hold the
   * node to. And TYPE was ignored entirely: any RESPONSE with a matching
   * sequence satisfied the pending request, so a reply to a different command
   * that happened to reuse the sequence handed its JSON to whatever buffer
   * was waiting - the chunk buffer, on a READ.
   *
   * Counted and dropped rather than NACKed: this is the response direction,
   * and a NACK to a reply is not a thing the link has.
   */
  switch (lr_reply_classify(frame->version, NL_PROTOCOL_VERSION,
                            (frame->flags & KDP_FLAG_RESPONSE) != 0, frame->type, p->cmd,
                            frame->seq, p->seq, p->got)) {
    case LR_FRAME_BAD_VERSION:
      ch->stats.bad_version++;
      return;
    case LR_FRAME_BAD_TYPE:
      /* The node sends no events and no requests, and a reply to another
       * command must not land in this request's buffer. */
      ch->stats.bad_type++;
      return;
    case LR_FRAME_DUPLICATE:
      /* A late reply to a timed-out request, or a repeat. Never delivered. */
      ch->stats.duplicates++;
      return;
    case LR_FRAME_DELIVER:
    default:
      break;
  }

  /* A reply that does not fit is cut and counted, and the request fails
   * REPLY_TRUNCATED: half a JSON document read as "camera offline". */
  p->len = lr_reply_take(frame->payload_len, p->dst_cap, &p->truncated);
  if (p->truncated) ch->stats.truncated++;
  memcpy(p->dst, frame->payload, p->len);
  p->nack = (frame->flags & KDP_FLAG_ERROR) != 0;
  if (p->nack) {
    cJSON *err = cJSON_ParseWithLength((const char *)p->dst, p->len);
    const cJSON *code = err != NULL ? cJSON_GetObjectItem(err, "code") : NULL;
    if (cJSON_IsString(code)) strlcpy(p->err_code, code->valuestring, sizeof p->err_code);
    cJSON_Delete(err);
  }
  p->got = true;
}

/* Serialized request/response. Returns ESP_OK on a positive response,
 * ESP_ERR_INVALID_RESPONSE on a NACK, ESP_ERR_TIMEOUT on silence. */
static esp_err_t request_coded(int cam, uint8_t cmd, uint8_t flags, const uint8_t *payload,
                               size_t payload_len, uint8_t *resp, size_t resp_cap,
                               size_t *resp_len, uint32_t timeout_ms, char *code,
                               size_t code_cap);

static esp_err_t request_raw(int cam, uint8_t cmd, uint8_t flags, const uint8_t *payload,
                             size_t payload_len, uint8_t *resp, size_t resp_cap,
                             size_t *resp_len, uint32_t timeout_ms) {
  return request_coded(cam, cmd, flags, payload, payload_len, resp, resp_cap, resp_len,
                       timeout_ms, NULL, 0);
}

/* A JSON request: the shape every command but a firmware chunk has. */
static esp_err_t request(int cam, uint8_t cmd, const char *json, uint8_t *resp,
                         size_t resp_cap, size_t *resp_len, uint32_t timeout_ms) {
  const char *payload = json != NULL ? json : "{}";
  return request_raw(cam, cmd, KDP_FLAG_NONE, (const uint8_t *)payload, strlen(payload), resp,
                     resp_cap, resp_len, timeout_ms);
}

/* `code`, when given, receives the node's NACK reason, or "" when there was
 * none. Filled under the channel lock: read from ch->pending after the
 * return, another task's request had already blanked it. */
static esp_err_t request_coded(int cam, uint8_t cmd, uint8_t flags, const uint8_t *payload,
                               size_t payload_len, uint8_t *resp, size_t resp_cap,
                               size_t *resp_len, uint32_t timeout_ms, char *code,
                               size_t code_cap) {
  /* Before any early return. camlink_read_ch passes the caller's `got`
   * straight through and does not check the channel itself, so on an invalid
   * cam or an encode failure the caller would read an uninitialised size_t and
   * treat that many bytes of its chunk buffer as received JPEG. */
  if (resp_len != NULL) *resp_len = 0;
  if (code != NULL && code_cap > 0) code[0] = '\0';
  if (!valid_cam(cam)) return ESP_ERR_INVALID_ARG;
  channel_t *ch = &s_ch[cam];
  xSemaphoreTake(ch->lock, portMAX_DELAY);
  channel_heal_if_deaf(ch);
  if (!ch->installed) {
    /* No driver: the bank is off, or the port would not come back. The
     * next request tries again; this one is not charged to the node. */
    xSemaphoreGive(ch->lock);
    return ESP_ERR_INVALID_STATE;
  }

  memset(&ch->pending, 0, sizeof ch->pending);
  ch->pending.ch = ch;
  ch->pending.cmd = cmd;
  ch->seq = kdp_next_seq(ch->seq);
  ch->pending.seq = ch->seq;
  if (cmd == NL_CMD_CAPTURE) ch->capture_seq = ch->seq;
  ch->pending.dst = resp;
  ch->pending.dst_cap = resp_cap;
  ch->stats.last_sequence = ch->seq;

  size_t total = kdp_encode_frame(ch->tx, LINK_TX_BUF, NL_PROTOCOL_VERSION, cmd, flags,
                                  ch->pending.seq, payload, payload_len);
  if (total == 0) {
    xSemaphoreGive(ch->lock);
    return ESP_ERR_INVALID_ARG;
  }

  /* Counter snapshot so a timeout can report what arrived during THIS
   * request. Without it a stalled 400 KB transfer and a dead cable produce
   * the same log line, and the first bench run cannot tell them apart. */
  const uint32_t rx_bytes_before = ch->stats.rx_bytes;
  const uint32_t rx_frames_before = ch->stats.rx_frames;
  const uint32_t dups_before = ch->stats.duplicates;
  const uint32_t crc_before = ch->stats.crc_errors + ch->decoder.stats.crc_failures;
  const uint32_t disc_before = ch->decoder.stats.discarded_bytes;

  int64_t start = esp_timer_get_time();
  drain_rx(ch);
  kdp_decoder_reset(&ch->decoder);
  /* The return was discarded. A short or failed write means the node never saw
   * the request, and the only evidence was a peer timeout 250-12000 ms later,
   * charged to the node. Counted, and the request is abandoned immediately -
   * waiting out a budget for an answer to a question that was never asked
   * costs the capture that time for nothing. */
  const int written = uart_write_bytes(ch->uart, ch->tx, total);
  if (written < 0 || (size_t)written != total) {
    ch->stats.write_errors++;
    set_last_error(ch, "TX_SHORT");
    klog(ch->tag, "uart write %d of %u B for cmd 0x%02x", written, (unsigned)total, cmd);
    xSemaphoreGive(ch->lock);
    return ESP_ERR_INVALID_STATE;
  }
  ch->stats.tx_frames++;
  ch->stats.tx_bytes += (uint32_t)total;

  uint8_t rx[512];
  while (!ch->pending.got) {
    int64_t elapsed_ms = (esp_timer_get_time() - start) / 1000;
    if (elapsed_ms >= timeout_ms) break;
    /*
     * Block in the UART driver for ONE byte, then take the rest with no wait.
     *
     * The obvious "poll what is buffered, sleep 1 ms otherwise" is a busy-wait
     * on this build: CONFIG_FREERTOS_HZ is 100, so a tick is 10 ms and
     * pdMS_TO_TICKS(1) rounds to ZERO ticks. vTaskDelay(0) does not block, so
     * the loop span at task priority for the whole timeout. Three unfitted
     * cameras spinning out a 900 ms viewfinder timeout starved IDLE0 into a
     * task watchdog and starved the UI task that feeds the panel - felt on the
     * bench as stutter and a flat blue flash on the one camera that IS there.
     *
     * Asking for 1 byte returns the instant a byte lands, so this keeps the
     * zero-latency behaviour the poll was written for, and an idle channel
     * genuinely sleeps instead of burning the core.
     */
    int n = uart_read_bytes(ch->uart, rx, 1, pdMS_TO_TICKS(10));
    if (n > 0) {
      /* Drain whatever else arrived with it, without waiting for more. */
      size_t avail = 0;
      uart_get_buffered_data_len(ch->uart, &avail);
      if (avail > sizeof rx - 1) avail = sizeof rx - 1;
      if (avail > 0) {
        const int more = uart_read_bytes(ch->uart, rx + 1, avail, 0);
        if (more > 0) n += more;
      }
      ch->stats.rx_bytes += (uint32_t)n;
      kdp_decoder_push(&ch->decoder, rx, (size_t)n, on_frame, &ch->pending);
    }
  }

  esp_err_t result;
  const lr_result_t outcome =
      lr_request_result(ch->pending.got, ch->pending.truncated, ch->pending.nack);
  if (outcome == LR_RESULT_TIMEOUT) {
    /* A timeout that prints only "TIMEOUT" wastes the run it happened on.
     * Silence, a partial transfer and a reply to a request we already gave
     * up on all need different fixes, and these four counters separate
     * them. The budget is here too because it is a guess made before any
     * hardware existed: the interesting case is elapsed at the budget with
     * bytes still arriving. */
    uint32_t ms = (uint32_t)((esp_timer_get_time() - start) / 1000);
    ch->stats.timeouts++;
    set_last_error(ch, "TIMEOUT");
    const int64_t now_us = esp_timer_get_time();
    ch->timeout_run++;
    if (lr_timeout_log_due(ch->timeout_run, now_us, ch->timeout_logged_us)) {
      /* The counters are per-request on purpose: silence, a stalled transfer
       * and a reply to a request already given up on all look the same
       * without them. `run` says how many failed since the last line, so a
       * throttled channel still reports its rate. */
      /*
       * `held` and `disc` are the two numbers this line was missing.
       *
       * Bytes-received alone cannot tell a lost header from a lost tail, and
       * those have different causes: discarded bytes mean the magic was
       * missed and the decoder resynced past a frame boundary, while a large
       * held length with nothing discarded means the header arrived and the
       * tail did not. A whole session was spent bisecting a fault that these
       * two would have named on the first run - it was a tail loss, from the
       * compositor blacking out this ISR's core.
       */
      klog(ch->tag,
           "TIMEOUT cmd 0x%02x seq %lu %lu/%lums %luB %luf %lud %luc held %luB disc %luB run %lu",
           cmd,
           (unsigned long)ch->pending.seq, (unsigned long)ms, (unsigned long)timeout_ms,
           (unsigned long)(ch->stats.rx_bytes - rx_bytes_before),
           (unsigned long)(ch->stats.rx_frames - rx_frames_before),
           (unsigned long)(ch->stats.duplicates - dups_before),
           (unsigned long)(ch->stats.crc_errors + ch->decoder.stats.crc_failures - crc_before),
           (unsigned long)ch->decoder.len,
           (unsigned long)(ch->decoder.stats.discarded_bytes - disc_before),
           (unsigned long)ch->timeout_run);
      ch->timeout_logged_us = now_us;
    }
    result = ESP_ERR_TIMEOUT;
  } else if (outcome == LR_RESULT_TRUNCATED) {
    /* Distinct from a timeout and from a NACK, so the camera is not reported
     * offline for a reply that arrived intact and merely did not fit. */
    set_last_error(ch, "REPLY_TRUNCATED");
    klog(ch->tag, "reply to cmd 0x%02x did not fit %uB, cut short",
         cmd, (unsigned)resp_cap);
    result = ESP_ERR_INVALID_SIZE;
  } else if (outcome == LR_RESULT_NACK) {
    set_last_error(ch, ch->pending.err_code[0] != '\0' ? ch->pending.err_code : "NACK");
    if (code != NULL && code_cap > 0) strlcpy(code, ch->pending.err_code, code_cap);
    result = ESP_ERR_INVALID_RESPONSE;
  } else {
    ch->info.latency_ms = (uint32_t)((esp_timer_get_time() - start) / 1000);
    if (ch->info.latency_ms > ch->stats.latency_max_ms)
      ch->stats.latency_max_ms = ch->info.latency_ms;
    if (ch->timeout_run > 0) {
      /*
       * Recovery is worth a line: a node that came back after a run of
       * failures is the interesting half of an intermittent link. A run of
       * one is not a run - the failure side is throttled to 30 s and this side
       * was not, so a channel losing the odd frame wrote a recovery line for
       * every one of them (#202).
       */
      if (ch->timeout_run > 1) {
        klog(ch->tag, "recovered after %lu timeouts", (unsigned long)ch->timeout_run);
      }
      ch->timeout_run = 0;
    }
    result = ESP_OK;
  }
  ch->stats.crc_errors += ch->decoder.stats.crc_failures;
  ch->stats.resyncs += ch->decoder.stats.resyncs;
  ch->decoder.stats.crc_failures = 0;
  ch->decoder.stats.resyncs = 0;
  if (resp_len != NULL) *resp_len = ch->pending.len;

  xSemaphoreGive(ch->lock);
  return result;
}

/*
 * Empty the port's receive ring by reading it, never by uart_flush_input().
 *
 * Every request began with uart_flush_input(). The driver's flush walks the
 * ring buffer while its ISR may be filling it, and when bytes land during
 * the walk the ring's accounting is left wrong: from then on
 * uart_read_bytes() returns nothing on that port, for ever, with no error.
 * The bytes that land at exactly that moment are a node's boot spew: the
 * ROM bootloader prints its banner on the node's D6 at 115200 at every
 * reset, which arrives here as a burst of framing errors and junk at the
 * instant the P4 is polling the node that just rebooted. First stacked
 * bench, 2026-12-01: a node that rebooted after its update never answered
 * again (zero bytes, not even its banner), the recovery pulse rebooted the
 * other three and took one or three of them down the same way, and a P4
 * restart, which reinstalls the drivers, brought every node back without
 * any node rebooting. Which channel died was timing, not the socket.
 *
 * Reading the ring out with a zero wait is the ISR's own path and cannot
 * corrupt it. The junk is counted as discarded, as it was.
 */
static void drain_rx(channel_t *ch) {
  uint8_t junk[128];
  for (int rounds = 0; rounds < 512; rounds++) {
    size_t avail = 0;
    if (uart_get_buffered_data_len(ch->uart, &avail) != ESP_OK || avail == 0) break;
    const int got = uart_read_bytes(ch->uart, junk, avail < sizeof junk ? avail : sizeof junk, 0);
    if (got <= 0) break;
    ch->decoder.stats.discarded_bytes += (uint32_t)got;
  }
}

/*
 * Install this channel's UART driver, or put it back.
 *
 * The driver is installed once at boot and, since the first stacked bench
 * (2026-12-01), again whenever the camera bank has been power-cycled and
 * whenever a channel has gone a long time without an answer. A node's
 * power cycle holds its TX line, this port's RX, at 0 V for the 1500 ms
 * the bank is off: a continuous break, the receive FIFO
 * overflowing for a second and a half, and when the node came back and
 * answered, the port read nothing, for ever. Every node answered the
 * moment the P4 restarted, which reinstalls the drivers; no node had
 * rebooted for it. Reinstalling the driver resets the peripheral the way
 * a boot does, and costs the channel's 33 KB ring for the duration of the
 * call. Caller holds ch->lock, or is camlink_init.
 *
 * The RX interrupt fires at 32 of the 128 FIFO bytes (#158), not the
 * driver's default 120. That leaves the ISR 96 bytes before an overflow:
 * 1.04 ms at 921600 baud, 0.32 ms at 3 Mbaud (NL_BAUD_PREFERRED). Longer
 * stalls come from cache writebacks on either core, so capture.c keeps card
 * writes and decodes out of the transfer window. Costs ~2,900 interrupts/s
 * per channel under a full transfer at 921600. No event queue and no IRAM
 * interrupt flag: both measured worse (sdkconfig.defaults).
 */
static esp_err_t channel_install(channel_t *ch) {
  const uart_config_t config = {
      .baud_rate = (int)ch->baud,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };
  if (ch->installed) {
    uart_driver_delete(ch->uart);
    ch->installed = false;
  }
  esp_err_t err = uart_driver_install(ch->uart, LINK_RX_BUF, 0, 0, NULL, 0);
  if (err == ESP_OK) err = uart_param_config(ch->uart, &config);
  if (err == ESP_OK) err = uart_set_rx_full_threshold(ch->uart, 32);
  if (err == ESP_OK)
    err = uart_set_pin(ch->uart, ch->tx_pin, ch->rx_pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  if (err != ESP_OK) {
    if (uart_is_driver_installed(ch->uart)) uart_driver_delete(ch->uart);
    return err;
  }
  ch->installed = true;
  ch->installed_us = esp_timer_get_time();
  kdp_decoder_reset(&ch->decoder);
  return ESP_OK;
}

static void channel_uninstall(channel_t *ch) {
  if (!ch->installed) return;
  uart_driver_delete(ch->uart);
  ch->installed = false;
}

/* A channel silent for LR_SELF_HEAL_TIMEOUTS requests in a row gets its
 * driver put back before the next one, at most once a minute (link_rules.h). */

/* Caller holds ch->lock. */
/* The bank is dark on purpose (power.c's idle cut or the recovery cycle):
 * the drivers are down because the rail is, and a request is refused at once
 * rather than timed out. Set by camlink_bank_off(), cleared by camlink_bank_on(). */
static bool s_bank_dark;

static void channel_heal_if_deaf(channel_t *ch) {
  /* A driver taken down for a dark bank is not deaf. The heal put one back
   * "after 0 silent requests" the moment the sweep knocked, and the knock then
   * waited its whole timeout on a node with no power (0.4.69 bench). */
  if (!lr_heal_due(s_bank_dark, ch->installed, ch->timeout_run, esp_timer_get_time(),
                   ch->installed_us)) {
    return;
  }
  const esp_err_t err = channel_install(ch);
  ch->reinstalls++;
  klog(ch->tag, "uart%d driver put back after %lu silent requests: %s", (int)ch->uart,
       (unsigned long)ch->timeout_run, err == ESP_OK ? "ok" : esp_err_to_name(err));
}

void camlink_bank_off(void) {
  s_bank_dark = true;
  for (int i = 0; i < CAMLINK_CAMS; i++) {
    channel_t *ch = &s_ch[i];
    if (ch->lock == NULL) continue;
    /* Bounded: a transfer in flight on a dead node is what the cycle is
     * for, and it holds the lock for its whole timeout. */
    if (xSemaphoreTake(ch->lock, pdMS_TO_TICKS(4000)) != pdTRUE) continue;
    channel_uninstall(ch);
    /* Every node comes back from a power cycle at the default rate; the
     * channel listens there when the driver returns, and the sweep lifts
     * the node to the wanted rate once it answers (camlink_recover_ch). */
    ch->baud = NL_DEFAULT_BAUD;
    /* A lens with no power has no temperature. The last reading stayed in
     * the struct across the off time, and the cool-down (#323) would have
     * read the heat from before the rest as the heat after it. */
    ch->info.temp_c = CAMLINK_TEMP_UNKNOWN;
    xSemaphoreGive(ch->lock);
  }
}

void camlink_bank_on(void) {
  s_bank_dark = false;
  /* The nodes' ROM bootloaders print their banners on these lines at 115200
   * for the first ~300 ms after power; let that pass before listening. */
  vTaskDelay(pdMS_TO_TICKS(400));
  for (int i = 0; i < CAMLINK_CAMS; i++) {
    channel_t *ch = &s_ch[i];
    if (ch->lock == NULL) continue;
    if (xSemaphoreTake(ch->lock, pdMS_TO_TICKS(4000)) != pdTRUE) continue;
    /* Every node is back at the default rate. A channel camlink_bank_off()
     * could not take in its 4 s (a node update holds the lock 10-15 s) still
     * has its old rate; channel_install() replaces a driver that is still in. */
    ch->baud = NL_DEFAULT_BAUD;
    const esp_err_t err = channel_install(ch);
    ch->timeout_run = 0;
    if (err != ESP_OK) klog(ch->tag, "uart%d did not come back after the bank cycle: %s", (int)ch->uart, esp_err_to_name(err));
    xSemaphoreGive(ch->lock);
  }
}

esp_err_t camlink_init(void) {
  static const struct {
    uart_port_t uart;
    int tx;
    int rx;
    const char *tag;
  } WIRING[CAMLINK_CAMS] = {
      {BOARD_CAM1_UART_NUM, BOARD_CAM1_TX, BOARD_CAM1_RX, "C1"},
      {BOARD_CAM2_UART_NUM, BOARD_CAM2_TX, BOARD_CAM2_RX, "C2"},
      {BOARD_CAM3_UART_NUM, BOARD_CAM3_TX, BOARD_CAM3_RX, "C3"},
      {BOARD_CAM4_UART_NUM, BOARD_CAM4_TX, BOARD_CAM4_RX, "C4"},
  };

  /* Channel i is lens position i+1, left to right as the shooter holds the
   * body; the socket that sits there is the board's business (#255). The
   * tag stays the position, because that is the name the owner reads in
   * the UI and on the card; the boot line below says which socket it is. */
  static const int AT_POSITION[CAMLINK_CAMS] = BOARD_CAM_AT_POSITION;

  for (int i = 0; i < CAMLINK_CAMS; i++) {
    channel_t *ch = &s_ch[i];
    const int socket = AT_POSITION[i] - 1;
    ch->uart = WIRING[socket].uart;
    ch->baud = NL_DEFAULT_BAUD;
    ch->tx_pin = WIRING[socket].tx;
    ch->rx_pin = WIRING[socket].rx;
    ch->tag = WIRING[i].tag;
    if (socket != i) {
      klog(ch->tag, "lens %d is carrier socket CAM %d on UART%d", i + 1, socket + 1, (int)ch->uart);
    }
    ch->info.chip_revision = -1;
    ch->info.heap_kb = -1;
    ch->info.psram_kb = -1;
    ch->info.stack_free_b = -1;
    ch->info.temp_c = CAMLINK_TEMP_UNKNOWN;
    if (ch->tx == NULL) {
      ch->tx = heap_caps_malloc(LINK_TX_BUF, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (ch->tx == NULL) return ESP_ERR_NO_MEM;
    }

    /* A port that will not install is a channel that stays absent, not a
     * boot failure: three unwired nodes must never stop the one that is
     * wired from working. */
    esp_err_t err = channel_install(ch);
    if (err != ESP_OK) {
      klog(ch->tag, "uart%d unavailable: %s", (int)ch->uart, esp_err_to_name(err));
      continue;
    }

    ch->lock = xSemaphoreCreateMutex();
    if (ch->lock == NULL) return ESP_ERR_NO_MEM;
    kdp_decoder_init(&ch->decoder, ch->decode_storage, sizeof ch->decode_storage);
  }
  return ESP_OK;
}

void camlink_get_info_ch(int cam, camlink_info_t *out) {
  if (out == NULL) return;
  if (!valid_cam(cam)) {
    /* An unwired channel is reported as an offline node rather than as an
     * error: to everything upstream those are the same situation. */
    memset(out, 0, sizeof *out);
    out->chip_revision = -1;
    out->heap_kb = -1;
    out->psram_kb = -1;
    out->temp_c = CAMLINK_TEMP_UNKNOWN;
    return;
  }
  channel_t *ch = &s_ch[cam];
  /*
   * Bounded, because this reads a cached struct and the lock it shares is
   * held across whole round trips. request() keeps ch->lock for its entire
   * timeout - 3000 ms on a channel with no node - so waiting forever here
   * turned "which cameras are online" into a multi-second stall on the
   * shutter path. The copy is one struct; a stale answer is the same answer,
   * and it is what upstream already treats as advisory.
   */
  if (xSemaphoreTake(ch->lock, pdMS_TO_TICKS(20)) == pdTRUE) {
    *out = ch->info;
    xSemaphoreGive(ch->lock);
  } else {
    *out = ch->info; /* unlocked read of a struct only ever written under the
                      * lock by the same core's driver task; worst case is the
                      * previous poll's values, which is what "cached" means */
  }
}

void camlink_get_info(camlink_info_t *out) { camlink_get_info_ch(0, out); }

void camlink_get_stats_ch(int cam, camlink_stats_t *out) {
  if (out == NULL) return;
  if (!valid_cam(cam)) {
    memset(out, 0, sizeof *out);
    return;
  }
  channel_t *ch = &s_ch[cam];
  /* Bounded, for the reason camlink_get_info_ch is bounded: request() holds
   * this mutex for a whole round trip - up to 12 s on a capture READ, 3 s on a
   * channel with no node - and this is a counter read for a stats command. A
   * portMAX_DELAY here made GET_RUNTIME_STATS stall behind a live capture. */
  if (xSemaphoreTake(ch->lock, pdMS_TO_TICKS(20)) == pdTRUE) {
    *out = ch->stats;
    xSemaphoreGive(ch->lock);
  } else {
    /* Unlocked copy of a struct of independent counters, all written under the
     * lock by the channel's own caller. Worst case is one counter a request
     * ahead of another, which is what "sampled" means for a stats snapshot. */
    *out = ch->stats;
  }
}

void camlink_get_stats(camlink_stats_t *out) { camlink_get_stats_ch(0, out); }

void camlink_reset_stats_ch(int cam) {
  if (!valid_cam(cam)) return;
  channel_t *ch = &s_ch[cam];
  /* Bounded like the read above. A reset that cannot get the lock does
   * nothing rather than blocking the host command behind a capture's
   * transfers; 200 ms rides out a chunk read, and CAMERA_LINK_STATS_RESET is
   * a deliberate operator action that can be repeated. */
  if (xSemaphoreTake(ch->lock, pdMS_TO_TICKS(200)) != pdTRUE) return;
  uint32_t keep_seq = ch->stats.last_sequence;
  memset(&ch->stats, 0, sizeof ch->stats);
  ch->stats.last_sequence = keep_seq;
  xSemaphoreGive(ch->lock);
}

void camlink_note_retry_ch(int cam) {
  if (!valid_cam(cam)) return;
  /* A single uint32_t increment, no lock. Taking the channel mutex here would
   * mean waiting on the very request that just failed, from inside the retry
   * loop; a lost increment on a counter is cheaper than that by any measure. */
  s_ch[cam].stats.retries++;
}

static void copy_str(char *dst, size_t cap, const cJSON *item) {
  dst[0] = '\0';
  if (cJSON_IsString(item)) strlcpy(dst, item->valuestring, cap);
}

esp_err_t camlink_hello_ch(int cam) { return camlink_hello_ch_timeout(cam, DEFAULT_TIMEOUT_MS); }

esp_err_t camlink_hello_ch_timeout(int cam, uint32_t timeout_ms) {
  if (!valid_cam(cam)) return ESP_ERR_INVALID_ARG;
  channel_t *ch = &s_ch[cam];
  uint8_t resp[768];
  size_t len = 0;
  esp_err_t err = request(cam, NL_CMD_HELLO, NULL, resp, sizeof resp - 1, &len, timeout_ms);

  xSemaphoreTake(ch->lock, portMAX_DELAY);
  if (err != ESP_OK) {
    set_online(cam, false);
    xSemaphoreGive(ch->lock);
    return err;
  }
  resp[len] = '\0';
  cJSON *json = cJSON_Parse((const char *)resp);
  if (json == NULL) {
    set_online(cam, false);
    xSemaphoreGive(ch->lock);
    return ESP_ERR_INVALID_RESPONSE;
  }
  set_online(cam, true);
  copy_str(ch->info.firmware, sizeof ch->info.firmware, cJSON_GetObjectItem(json, "firmware"));
  copy_str(ch->info.sensor, sizeof ch->info.sensor, cJSON_GetObjectItem(json, "sensor"));
  copy_str(ch->info.sensor_pid, sizeof ch->info.sensor_pid, cJSON_GetObjectItem(json, "sensorPid"));
  copy_str(ch->info.session, sizeof ch->info.session, cJSON_GetObjectItem(json, "sessionId"));
  copy_str(ch->info.reset_reason, sizeof ch->info.reset_reason,
           cJSON_GetObjectItem(json, "resetReason"));
  ch->info.sensor_detected = cJSON_IsTrue(cJSON_GetObjectItem(json, "sensorDetected"));
  ch->info.autofocus = cJSON_IsTrue(cJSON_GetObjectItem(json, "autofocus"));
  const cJSON *rev = cJSON_GetObjectItem(json, "chipRevision");
  ch->info.chip_revision = cJSON_IsNumber(rev) ? rev->valueint : -1;
  const cJSON *heap = cJSON_GetObjectItem(json, "heapKB");
  ch->info.heap_kb = cJSON_IsNumber(heap) ? (int32_t)heap->valuedouble : -1;
  const cJSON *psram = cJSON_GetObjectItem(json, "psramKB");
  ch->info.psram_kb = cJSON_IsNumber(psram) ? (int32_t)psram->valuedouble : -1;
  const cJSON *stack = cJSON_GetObjectItem(json, "stackFreeB");
  ch->info.stack_free_b = cJSON_IsNumber(stack) ? (int32_t)stack->valuedouble : -1;
  cJSON_Delete(json);
  const bool sensor_seen = ch->info.sensor_detected;
  char sensor_name[sizeof ch->info.sensor];
  memcpy(sensor_name, ch->info.sensor, sizeof sensor_name);
  xSemaphoreGive(ch->lock);

  /* A decoded node HELLO on this unit proves the harness pins and the baud.
   * Every channel now has registry rows, not just CAM1. They were CAM1-only
   * while one node was all the harness had; the four-camera bring-up needs
   * somewhere to record channels 2-4, and an UNVALIDATED row is the honest
   * state for a channel nobody has jumpered rather than clutter. */
  {
    hwv_mark_validated(hwv_cam_item(cam, HWV_CAM1_TX_GPIO52), "node HELLO answered");
    hwv_mark_validated(hwv_cam_item(cam, HWV_CAM1_RX_GPIO51), "node HELLO answered");
    hwv_mark_validated(hwv_cam_item(cam, HWV_CAM1_BAUD_921600), "node HELLO at 921600");
    hwv_mark_validated(hwv_cam_item(cam, HWV_CAM1_NODE_LINK), "node HELLO answered");
    if (sensor_seen) hwv_mark_validated(hwv_cam_item(cam, HWV_CAM1_SENSOR_DETECT), sensor_name);
  }
  return ESP_OK;
}

esp_err_t camlink_hello(void) { return camlink_hello_ch(0); }

esp_err_t camlink_ping_ch(int cam, uint32_t *rtt_ms) {
  if (!valid_cam(cam)) return ESP_ERR_INVALID_ARG;
  channel_t *ch = &s_ch[cam];
  uint8_t resp[512];
  size_t len = 0;
  int64_t start = esp_timer_get_time();
  esp_err_t err = request(cam, NL_CMD_STATUS, NULL, resp, sizeof resp - 1, &len,
                          DEFAULT_TIMEOUT_MS);
  if (rtt_ms != NULL) *rtt_ms = (uint32_t)((esp_timer_get_time() - start) / 1000);
  if (err != ESP_OK) return err;

  resp[len] = '\0';
  cJSON *json = cJSON_Parse((const char *)resp);
  if (json != NULL) {
    /* Bounded like camlink_get_info_ch: this writes the cached info struct and
     * shares its mutex with whole round trips. A poll that cannot get the lock
     * within 200 ms leaves the previous sample standing, which is what
     * "cached" already means upstream - it does not block the prober behind
     * another task's capture READ. */
    const bool locked = xSemaphoreTake(ch->lock, pdMS_TO_TICKS(200)) == pdTRUE;
    /* Only under the lock. The writes ran whether or not the take succeeded
     * (only the give was guarded), which is the opposite of what the note
     * above promises (#210); a poll that lost the race wrote into a struct
     * another task was reading. */
    if (locked) {
      copy_str(ch->info.state, sizeof ch->info.state, cJSON_GetObjectItem(json, "state"));
      const cJSON *heap = cJSON_GetObjectItem(json, "heapKB");
      if (cJSON_IsNumber(heap)) ch->info.heap_kb = (int32_t)heap->valuedouble;
      const cJSON *psram = cJSON_GetObjectItem(json, "psramKB");
      if (cJSON_IsNumber(psram)) ch->info.psram_kb = (int32_t)psram->valuedouble;
      const cJSON *stack = cJSON_GetObjectItem(json, "stackFreeB");
      if (cJSON_IsNumber(stack)) ch->info.stack_free_b = (int32_t)stack->valuedouble;
      const cJSON *temp = cJSON_GetObjectItem(json, "tempC");
      ch->info.temp_c = cJSON_IsNumber(temp) ? (int32_t)temp->valuedouble : CAMLINK_TEMP_UNKNOWN;
      xSemaphoreGive(ch->lock);
    }
    cJSON_Delete(json);
  }
  return ESP_OK;
}

esp_err_t camlink_sync_ch(int cam, camlink_sync_t *out) {
  if (out == NULL) return ESP_ERR_INVALID_ARG;
  memset(out, 0, sizeof *out);
  if (!valid_cam(cam)) return ESP_ERR_INVALID_ARG;
  uint8_t resp[512];
  size_t len = 0;
  esp_err_t err = request(cam, NL_CMD_STATUS, NULL, resp, sizeof resp - 1, &len,
                          DEFAULT_TIMEOUT_MS);
  if (err != ESP_OK) return err;
  resp[len] = '\0';
  cJSON *json = cJSON_Parse((const char *)resp);
  if (json == NULL) return ESP_ERR_INVALID_RESPONSE;
  const cJSON *seq = cJSON_GetObjectItem(json, "syncSeq");
  const cJSON *raw = cJSON_GetObjectItem(json, "syncRawEdges");
  if (cJSON_IsNumber(seq) && cJSON_IsNumber(raw)) {
    out->present = true;
    out->seq = (uint32_t)seq->valuedouble;
    out->raw = (uint32_t)raw->valuedouble;
    const cJSON *rej = cJSON_GetObjectItem(json, "syncRejected");
    if (cJSON_IsNumber(rej)) out->rejected = (uint32_t)rej->valuedouble;
    const cJSON *dt = cJSON_GetObjectItem(json, "syncDeadtimeUs");
    if (cJSON_IsNumber(dt)) out->deadtime_us = (uint32_t)dt->valuedouble;
    const cJSON *edge = cJSON_GetObjectItem(json, "syncEdgeUs");
    if (cJSON_IsNumber(edge)) out->edge_us = (int64_t)edge->valuedouble;
    out->input_ready = cJSON_IsTrue(cJSON_GetObjectItem(json, "syncInput"));
  }
  cJSON_Delete(json);
  return ESP_OK;
}

esp_err_t camlink_capture_ch(int cam, const char *resolution, int jpeg_quality,
                             uint32_t timeout_ms, camlink_capture_result_t *out) {
  return camlink_capture_pll_ch(cam, resolution, jpeg_quality, 0, timeout_ms, out);
}

esp_err_t camlink_capture_pll_ch(int cam, const char *resolution, int jpeg_quality, int pll,
                                 uint32_t timeout_ms, camlink_capture_result_t *out) {
  if (!valid_cam(cam)) return ESP_ERR_INVALID_ARG;
  char req_json[96];
  int n = 2;
  if (resolution != NULL && jpeg_quality > 0 && pll > 0) {
    n = snprintf(req_json, sizeof req_json, "{\"resolution\":\"%s\",\"quality\":%d,\"pll\":%d}",
                 resolution, jpeg_quality, pll);
  } else if (resolution != NULL && jpeg_quality > 0) {
    n = snprintf(req_json, sizeof req_json, "{\"resolution\":\"%s\",\"quality\":%d}",
                 resolution, jpeg_quality);
  } else if (resolution != NULL) {
    n = snprintf(req_json, sizeof req_json, "{\"resolution\":\"%s\"}", resolution);
  } else {
    strcpy(req_json, "{}");
  }
  /* A resolution name long enough to cut the request would send the node
   * half a JSON object. */
  if (n < 0 || (size_t)n >= sizeof req_json) return ESP_ERR_INVALID_SIZE;

  uint8_t resp[512];
  size_t len = 0;
  esp_err_t err = request(cam, NL_CMD_CAPTURE, req_json, resp, sizeof resp - 1, &len,
                          timeout_ms);
  if (err != ESP_OK) return err;

  resp[len] = '\0';
  cJSON *json = cJSON_Parse((const char *)resp);
  if (json == NULL) return ESP_ERR_INVALID_RESPONSE;
  const cJSON *id = cJSON_GetObjectItem(json, "frameId");
  const cJSON *size = cJSON_GetObjectItem(json, "size");
  if (!cJSON_IsNumber(id) || !cJSON_IsNumber(size)) {
    cJSON_Delete(json);
    return ESP_ERR_INVALID_RESPONSE;
  }
  memset(out, 0, sizeof *out);
  out->frame_id = (uint32_t)id->valuedouble;
  /* Optional: a node built before these fields existed simply omits them and
   * they stay zero, which reads as "not reported" rather than as a real zero. */
  const cJSON *fb_us = cJSON_GetObjectItem(json, "fbGetUs");
  if (cJSON_IsNumber(fb_us)) out->fb_get_us = (int64_t)fb_us->valuedouble;
  const cJSON *fstart = cJSON_GetObjectItem(json, "frameStartUs");
  if (cJSON_IsNumber(fstart)) out->frame_start_us = (int64_t)fstart->valuedouble;
  const cJSON *fage = cJSON_GetObjectItem(json, "frameAgeUs");
  if (cJSON_IsNumber(fage)) out->frame_age_us = (int64_t)fage->valuedouble;
  /* The sync edge (#165): syncSeq always numeric on a 0.4.30+ node, the three
   * relative values null until the first edge. Absent altogether on older
   * nodes, which leaves has_sync false and sync_seq 0. */
  const cJSON *sseq = cJSON_GetObjectItem(json, "syncSeq");
  if (cJSON_IsNumber(sseq)) out->sync_seq = (uint32_t)sseq->valuedouble;
  const cJSON *sedge = cJSON_GetObjectItem(json, "syncEdgeUs");
  const cJSON *scmd = cJSON_GetObjectItem(json, "syncToCmdUs");
  const cJSON *sframe = cJSON_GetObjectItem(json, "syncToFrameUs");
  if (cJSON_IsNumber(sedge) && cJSON_IsNumber(scmd) && cJSON_IsNumber(sframe)) {
    out->has_sync = true;
    out->sync_edge_us = (int64_t)sedge->valuedouble;
    out->sync_to_cmd_us = (int64_t)scmd->valuedouble;
    out->sync_to_frame_us = (int64_t)sframe->valuedouble;
  }
  /* The node's freshness verdict (#7). Absent on a node older than the field:
   * true/0 then, deliberately - those nodes ran the same bounded loop, and
   * defaulting to "suspect" would mark every frame from every older node. */
  const cJSON *fresh = cJSON_GetObjectItem(json, "frameFresh");
  out->frame_fresh = cJSON_IsBool(fresh) ? cJSON_IsTrue(fresh) : true;
  const cJSON *fretry = cJSON_GetObjectItem(json, "freshnessRetries");
  out->freshness_retries = cJSON_IsNumber(fretry) ? (uint32_t)fretry->valuedouble : 0;
  out->size = (uint32_t)size->valuedouble;
  const cJSON *dur = cJSON_GetObjectItem(json, "durationMs");
  out->duration_ms = cJSON_IsNumber(dur) ? (uint32_t)dur->valuedouble : 0;
  copy_str(out->crc32, sizeof out->crc32, cJSON_GetObjectItem(json, "crc32"));
  const cJSON *heap = cJSON_GetObjectItem(json, "heapKB");
  out->heap_kb = cJSON_IsNumber(heap) ? (int32_t)heap->valuedouble : -1;
  const cJSON *psram = cJSON_GetObjectItem(json, "psramKB");
  out->psram_kb = cJSON_IsNumber(psram) ? (int32_t)psram->valuedouble : -1;
  cJSON_Delete(json);
  return ESP_OK;
}

esp_err_t camlink_capture(const char *resolution, int jpeg_quality,
                          camlink_capture_result_t *out) {
  return camlink_capture_ch(0, resolution, jpeg_quality, CAPTURE_TIMEOUT_MS, out);
}

/**
 * Append `"key":value` (with a separator) and keep `*n` truthful.
 *
 * snprintf returns the length it WOULD have written, so the old
 * `n += snprintf(buf + n, sizeof buf - (size_t)n, ...)` chain let one
 * truncation push n past the buffer, wrap the unsigned subtraction, and hand
 * the next call a size argument of ~2^64. Returns false on truncation so the
 * caller refuses the request instead of sending a half-built object.
 */
static bool append_field(char *buf, size_t cap, int *n, const char **sep, const char *key,
                         int value) {
  if (*n < 0 || (size_t)*n >= cap) return false;
  const size_t room = cap - (size_t)*n;
  const int wrote = snprintf(buf + *n, room, "%s\"%s\":%d", *sep, key, value);
  if (wrote < 0 || (size_t)wrote >= room) return false;
  *n += wrote;
  *sep = ",";
  return true;
}

/** Read one integer field out of the node's `applied` object. */
static void copy_applied(const cJSON *applied, const char *key, bool *has, int *value) {
  const cJSON *v = cJSON_GetObjectItem(applied, key);
  if (!cJSON_IsNumber(v)) return; /* absent = the node never wrote that knob */
  *has = true;
  *value = (int)v->valuedouble;
}

esp_err_t camlink_read_loop_ch(int cam, camlink_loop_t *out, bool *locked, uint32_t timeout_ms) {
  if (!valid_cam(cam) || out == NULL) return ESP_ERR_INVALID_ARG;
  uint8_t resp[512];
  size_t len = 0;
  const esp_err_t err = request(cam, NL_CMD_STATUS, NULL, resp, sizeof resp - 1, &len, timeout_ms);
  if (err != ESP_OK) return err;
  resp[len] = '\0';
  cJSON *json = cJSON_Parse((const char *)resp);
  if (json == NULL) return ESP_ERR_INVALID_RESPONSE;
  const cJSON *l = cJSON_GetObjectItem(json, "loop");
  if (!cJSON_IsObject(l)) {
    cJSON_Delete(json);
    return ESP_ERR_NOT_SUPPORTED;
  }
  const cJSON *f;
  f = cJSON_GetObjectItem(l, "exposure"); out->exposure = cJSON_IsNumber(f) ? (uint32_t)f->valuedouble : 0;
  f = cJSON_GetObjectItem(l, "gain"); out->gain = cJSON_IsNumber(f) ? (uint32_t)f->valuedouble : 0;
  f = cJSON_GetObjectItem(l, "awbR"); out->awb_r = cJSON_IsNumber(f) ? (uint32_t)f->valuedouble : 0;
  f = cJSON_GetObjectItem(l, "awbG"); out->awb_g = cJSON_IsNumber(f) ? (uint32_t)f->valuedouble : 0;
  f = cJSON_GetObjectItem(l, "awbB"); out->awb_b = cJSON_IsNumber(f) ? (uint32_t)f->valuedouble : 0;
  if (locked != NULL) *locked = cJSON_IsTrue(cJSON_GetObjectItem(l, "locked"));
  cJSON_Delete(json);
  return out->exposure != 0 && out->gain != 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t camlink_focus_ch(int cam, const char *req_json, char *resp, size_t resp_cap,
                           uint32_t timeout_ms, char *code, size_t code_cap) {
  if (!valid_cam(cam) || resp == NULL || resp_cap < 2) return ESP_ERR_INVALID_ARG;
  const char *payload = req_json != NULL ? req_json : "{}";
  size_t len = 0;
  const esp_err_t err = request_coded(cam, NL_CMD_FOCUS, KDP_FLAG_NONE, (const uint8_t *)payload,
                                      strlen(payload), (uint8_t *)resp, resp_cap - 1, &len,
                                      timeout_ms, code, code_cap);
  resp[err == ESP_OK ? len : 0] = '\0';
  return err;
}

esp_err_t camlink_set_sensor_ch(int cam, const camlink_sensor_t *want,
                                camlink_sensor_t *applied, uint32_t timeout_ms) {
  if (!valid_cam(cam) || want == NULL) return ESP_ERR_INVALID_ARG;
  if (applied != NULL) memset(applied, 0, sizeof *applied);

  /*
   * Built one field at a time, and only the flagged ones - an absent field is
   * how the node is told to leave a knob alone.
   *
   * 160 bytes: five fields at their longest are
   * {"aeLevel":-2,"gainCeiling":128,"denoise":8,"sharpness":-3,"quality":63}
   * which is 72, so this is over twice the largest request that can be built.
   * It stays well inside the node's decode payload cap
   * (node_server.c, LINK_DECODE_PAYLOAD_MAX = NL_FW_CHUNK_MAX + 260).
   */
  /*
   * `n` is clamped after every append, and the buffer is asserted big enough.
   *
   * snprintf returns the length it WOULD have written. Five unclamped `n +=`
   * against `sizeof req_json - (size_t)n` meant one truncation made n exceed
   * 160, the subtraction wrapped, and the size argument became ~2^64 - an
   * unbounded write from a size_t underflow. Unreachable today at ~117 of
   * 160 bytes, and guarded only by a comment saying so; a sixth field or a
   * wider value is all it takes.
   */
  char req_json[240];
  /* The longest request that can be built, counted out:
   *   {"aeLevel":-2,"gainCeiling":128,"denoise":8,"sharpness":-3,"quality":63}
   * is 73 bytes with both braces, and the loop lock (#263) adds at most
   *   ,"loop":{"exposure":1048575,"gain":1023,"awbR":4095,"awbG":4095,"awbB":4095}
   * which is 75: 148 all told. 240 leaves room. The node's decode payload
   * cap is NL_FW_CHUNK_MAX + 260 (node_server.c, LINK_DECODE_PAYLOAD_MAX);
   * 256 is the share of it a request without a firmware chunk may use, and
   * a request past the cap makes the node resync past it. */
  _Static_assert(sizeof req_json <= 256,
                 "an NL_CMD_SENSOR request must fit the 256 bytes node_server allows a plain request");
  int n = snprintf(req_json, sizeof req_json, "{");
  const char *sep = "";
  bool built = n > 0 && (size_t)n < sizeof req_json;
  if (built && want->has_ae_level)
    built = append_field(req_json, sizeof req_json, &n, &sep, "aeLevel", want->ae_level);
  if (built && want->has_gain_ceiling)
    built = append_field(req_json, sizeof req_json, &n, &sep, "gainCeiling",
                         want->gain_ceiling);
  if (built && want->has_denoise)
    built = append_field(req_json, sizeof req_json, &n, &sep, "denoise", want->denoise);
  if (built && want->has_sharpness)
    built = append_field(req_json, sizeof req_json, &n, &sep, "sharpness", want->sharpness);
  if (built && want->has_quality)
    built = append_field(req_json, sizeof req_json, &n, &sep, "quality", want->quality);
  if (built && want->has_shutter_max)
    built = append_field(req_json, sizeof req_json, &n, &sep, "shutterMaxMs", want->shutter_max_ms);
  if (built && want->has_loop) {
    const int w = want->loop_lock
        ? snprintf(req_json + n, sizeof req_json - (size_t)n,
                   "%s\"loop\":{\"exposure\":%lu,\"gain\":%lu,\"awbR\":%lu,\"awbG\":%lu,\"awbB\":%lu}",
                   sep, (unsigned long)want->loop.exposure, (unsigned long)want->loop.gain,
                   (unsigned long)want->loop.awb_r, (unsigned long)want->loop.awb_g,
                   (unsigned long)want->loop.awb_b)
        : snprintf(req_json + n, sizeof req_json - (size_t)n, "%s\"loop\":null", sep);
    if (w < 0 || (size_t)n + (size_t)w >= sizeof req_json) {
      built = false;
    } else {
      n += w;
      sep = ",";
    }
  }
  /* +2: the closing brace and its NUL. Refuse rather than send half a JSON
   * object, which the node answers INVALID_ARGUMENT with no reason a log
   * could name. */
  if (!built || (size_t)n + 2 > sizeof req_json) return ESP_ERR_INVALID_SIZE;
  snprintf(req_json + n, sizeof req_json - (size_t)n, "}");

  uint8_t resp[256];
  size_t len = 0;
  esp_err_t err = request(cam, NL_CMD_SENSOR, req_json, resp, sizeof resp - 1, &len,
                          timeout_ms);
  if (err != ESP_OK) return err;

  resp[len] = '\0';
  cJSON *json = cJSON_Parse((const char *)resp);
  if (json == NULL) return ESP_ERR_INVALID_RESPONSE;
  esp_err_t result = ESP_OK;
  if (!cJSON_IsTrue(cJSON_GetObjectItem(json, "ok"))) {
    result = ESP_ERR_INVALID_RESPONSE;
  } else if (applied != NULL) {
    /* `applied` is absent when the node has never written a knob, which is a
     * legitimate answer to a request that flagged nothing - not a bad reply. */
    const cJSON *a = cJSON_GetObjectItem(json, "applied");
    if (cJSON_IsObject(a)) {
      copy_applied(a, "aeLevel", &applied->has_ae_level, &applied->ae_level);
      copy_applied(a, "gainCeiling", &applied->has_gain_ceiling, &applied->gain_ceiling);
      copy_applied(a, "denoise", &applied->has_denoise, &applied->denoise);
      copy_applied(a, "sharpness", &applied->has_sharpness, &applied->sharpness);
      copy_applied(a, "quality", &applied->has_quality, &applied->quality);
      copy_applied(a, "shutterMaxMs", &applied->has_shutter_max, &applied->shutter_max_ms);
    }
  }
  cJSON_Delete(json);
  return result;
}

esp_err_t camlink_read_ch(int cam, uint32_t frame_id, uint32_t offset, uint8_t *buf,
                          size_t want, uint32_t timeout_ms, size_t *got) {
  /*
   * Clamped HERE, not only on the node.
   *
   * The caller's `want` went out verbatim - viewfinder.c asks for up to
   * 24 KB - and this worked only because node_server.c's handle_read clamps
   * to NL_CHUNK_MAX before it replies. That is one bounds check, on the far
   * end of a cable, in a different image, with its own version. A node that
   * honoured the request would send a frame larger than LINK_DECODE_BUF, and
   * the decoder would resync past every one of them: no crash, no CRC error,
   * just a channel that never completes a transfer.
   *
   * Clamping is right rather than refusing: a short READ is already the
   * protocol's normal answer, and every caller loops on `got`.
   */
  if (want > NL_CHUNK_MAX) want = NL_CHUNK_MAX;
  char req_json[96];
  snprintf(req_json, sizeof req_json,
           "{\"frameId\":%lu,\"offset\":%lu,\"length\":%lu}", (unsigned long)frame_id,
           (unsigned long)offset, (unsigned long)want);
  return request(cam, NL_CMD_READ, req_json, buf, want, got, timeout_ms);
}

esp_err_t camlink_release_ch(int cam, uint32_t frame_id) {
  char req_json[48];
  snprintf(req_json, sizeof req_json, "{\"frameId\":%lu}", (unsigned long)frame_id);
  uint8_t resp[128];
  return request(cam, NL_CMD_RELEASE, req_json, resp, sizeof resp - 1, NULL, DEFAULT_TIMEOUT_MS);
}

uint32_t camlink_baud_ch(int cam) { return valid_cam(cam) ? s_ch[cam].baud : 0; }

/*
 * Reprogram one channel's UART, with the channel to ourselves while we do it.
 *
 * uart_flush_input() and uart_set_baudrate() are not safe against another task
 * sitting in uart_read_bytes() on the same port: the flush walks the driver's
 * ring while the reader is taking from it. Every other entry point in this
 * file goes through request(), which holds ch->lock for one transaction, so
 * the rate change has to take the same lock or it is the one operation here
 * that can land in the middle of somebody else's.
 *
 * The lock is held only for the reconfiguration. The HELLO that follows takes
 * it again through request(), which is what keeps this a plain mutex.
 */
static esp_err_t baud_set_locked(channel_t *ch, uint32_t baud) {
  xSemaphoreTake(ch->lock, portMAX_DELAY);
  uart_wait_tx_done(ch->uart, pdMS_TO_TICKS(100));
  const esp_err_t err = uart_set_baudrate(ch->uart, baud);
  if (err == ESP_OK) {
    drain_rx(ch);
    ch->baud = baud;
  }
  xSemaphoreGive(ch->lock);
  return err;
}

/* One channel's UART back on the default, said out loud. Every path out of a
 * failed switch goes through here, so there is one definition of "home". */
static esp_err_t baud_home(channel_t *ch, const char *why) {
  const esp_err_t err = baud_set_locked(ch, NL_DEFAULT_BAUD);
  klog(ch->tag, "link back to %d baud: %s", NL_DEFAULT_BAUD, why);
  return err;
}

/* One probe at one rate: set the local end, ask, and say whether anybody was
 * there. Deliberately short - a node at the right rate answers immediately,
 * and the whole point is to get through four of these quickly. */
static bool baud_probe(channel_t *ch, int cam, uint32_t baud) {
  if (baud_set_locked(ch, baud) != ESP_OK) return false;
  return camlink_hello_ch_timeout(cam, BAUD_PROBE_TIMEOUT_MS) == ESP_OK;
}

/*
 * The rate the body settled on at boot (main.c settle_link_baud): what a
 * node is lifted to whenever it is found at another rate. NL_DEFAULT_BAUD
 * until the sweep has settled it.
 */
static uint32_t s_wanted_baud = NL_DEFAULT_BAUD;

void camlink_set_wanted_baud(uint32_t baud) { s_wanted_baud = baud; }
uint32_t camlink_wanted_baud(void) { return s_wanted_baud; }

static volatile bool s_boot_ready;
bool camlink_boot_ready(void) { return s_boot_ready; }
void camlink_set_boot_ready(void) { s_boot_ready = true; }

/*
 * Find a node wherever it is and bring it to the wanted rate.
 *
 * This is the whole of the first stacked bench's "node never came back"
 * (2026-12-01). At boot the body finds every node at 921600 and lifts it
 * to 3 Mbaud, and the link runs there. A node that reboots - after its own
 * update, or when the recovery pulse cuts the bank - comes up at 921600
 * again, while this end keeps its channel at 3 Mbaud and hears nothing;
 * every HELLO, probe and update knock went out at the wrong rate for ever,
 * and CAMERA_LINK_STATS reported the default rate as a constant, so the
 * mismatch was invisible. A P4 restart ran the ladder again, found the
 * nodes at 921600 and lifted them, which is why a restart always revived
 * every node without any node rebooting. Bounded: up to four probes of
 * BAUD_PROBE_TIMEOUT_MS and one SET_BAUD exchange.
 */
esp_err_t camlink_recover_ch(int cam) { return camlink_resync_baud_ch(cam, s_wanted_baud); }

esp_err_t camlink_resync_baud_ch(int cam, uint32_t baud) {
  if (!valid_cam(cam)) return ESP_ERR_INVALID_ARG;
  channel_t *ch = &s_ch[cam];
  static const uint32_t supported[NL_BAUD_SUPPORTED_N] = NL_BAUD_SUPPORTED_LIST;

  /* The intended rate first: a body and node that already agree - every boot
   * where nothing moved - pay exactly one HELLO for this whole function. */
  if (baud_probe(ch, cam, baud)) return ESP_OK;

  for (int step = 1;; step++) {
    const uint32_t rate = lr_resync_rate(supported, NL_BAUD_SUPPORTED_N, baud, step);
    if (rate == 0) break;
    if (!baud_probe(ch, cam, rate)) continue;
    klog(ch->tag, "node found at %lu baud, moving it to %lu", (unsigned long)rate,
         (unsigned long)baud);
    const esp_err_t moved = camlink_set_baud_ch(cam, baud);
    if (moved != ESP_OK) {
      klog(ch->tag, "could not move it: %s", esp_err_to_name(moved));
    }
    return moved;
  }

  /* Nobody answered anywhere. Leave the channel on the default, which is
   * where a node that reboots will come up, so the next probe finds it. */
  baud_set_locked(ch, NL_DEFAULT_BAUD);
  return ESP_ERR_NOT_FOUND;
}

esp_err_t camlink_set_baud_ch(int cam, uint32_t baud) {
  if (!valid_cam(cam)) return ESP_ERR_INVALID_ARG;
  channel_t *ch = &s_ch[cam];
  if (baud == ch->baud) return ESP_OK;

  char req_json[40];
  snprintf(req_json, sizeof req_json, "{\"baud\":%lu}", (unsigned long)baud);
  uint8_t resp[160];
  /* The node answers at the OLD rate and switches only once its reply has left
   * the wire, so this exchange is ordinary. Everything after it is not. */
  const esp_err_t asked =
      request(cam, NL_CMD_SET_BAUD, req_json, resp, sizeof resp - 1, NULL, DEFAULT_TIMEOUT_MS);
  if (asked != ESP_OK) {
    klog(ch->tag, "baud %lu refused: %s", (unsigned long)baud, esp_err_to_name(asked));
    return asked;
  }

  /* Its reply is in; it is switching now. Follow it. */
  const esp_err_t set = baud_set_locked(ch, baud);
  if (set != ESP_OK) {
    /* We never left and the node did. Wait out its revert rather than talk
     * into a rate this end cannot produce. */
    vTaskDelay(pdMS_TO_TICKS(NL_BAUD_PROBE_MS + 200));
    /* Still on the old rate - the set failed - so this only discards what the
     * node said while it was switching. Under the lock like every other touch
     * of this port. */
    baud_set_locked(ch, ch->baud);
    klog(ch->tag, "this end cannot do %lu baud; waited out the node's revert",
         (unsigned long)baud);
    return set;
  }

  /*
   * A HELLO decides it, inside the node's own deadline - and it gets more
   * than one go at it.
   *
   * Any frame that decodes at the new rate clears the node's revert, so a
   * successful HELLO both proves the link and confirms the switch. A single
   * attempt is not enough: both ends have just reprogrammed a divider and
   * flushed, and the first frame after that can be lost to the settling
   * rather than to the rate being wrong. Measured on the bench, the switch
   * back down from 3 Mbaud dropped one channel's first HELLO while the link
   * was in fact healthy - the node answered everything afterwards.
   *
   * Two attempts inside the node's deadline, which is what the halved
   * timeout leaves room for. If neither gets through, the node goes home on
   * its own and so do we.
   */
  esp_err_t hello = ESP_FAIL;
  for (int attempt = 0; attempt < 2 && hello != ESP_OK; attempt++) {
    hello = camlink_hello_ch_timeout(cam, NL_BAUD_PROBE_MS / 4);
  }
  if (hello == ESP_OK) {
    klog(ch->tag, "link at %lu baud", (unsigned long)baud);
    return ESP_OK;
  }

  /* Longer than the node's deadline, so we are not talking while it reverts. */
  vTaskDelay(pdMS_TO_TICKS(NL_BAUD_PROBE_MS + 200));
  baud_home(ch, "the node did not answer at the new rate");
  esp_err_t back = ESP_FAIL;
  for (int attempt = 0; attempt < 2 && back != ESP_OK; attempt++) {
    back = camlink_hello_ch_timeout(cam, DEFAULT_TIMEOUT_MS);
  }
  if (back != ESP_OK) {
    klog(ch->tag, "the node is not answering at %d baud either: %s", NL_DEFAULT_BAUD,
         esp_err_to_name(back));
    return back;
  }
  return hello;
}

esp_err_t camlink_fw_begin_ch(int cam, uint32_t size, const char *sha256_hex,
                              const char *version, uint32_t *chunk_max, char *code,
                              size_t code_cap) {
  if (!valid_cam(cam) || sha256_hex == NULL) return ESP_ERR_INVALID_ARG;
  if (code != NULL && code_cap > 0) code[0] = '\0';
  char req_json[160];
  const int n = snprintf(req_json, sizeof req_json,
                         "{\"size\":%lu,\"sha256\":\"%s\",\"version\":\"%s\"}",
                         (unsigned long)size, sha256_hex, version != NULL ? version : "");
  /* A cut request is not JSON; the node would NACK it with no useful reason. */
  if (n < 0 || (size_t)n >= sizeof req_json) return ESP_ERR_INVALID_SIZE;
  uint8_t resp[192];
  size_t len = 0;
  /* Erasing a 3 MB slot takes the node a few seconds. */
  const esp_err_t err =
      request_coded(cam, NL_CMD_FW_BEGIN, KDP_FLAG_NONE, (const uint8_t *)req_json, (size_t)n,
                    resp, sizeof resp - 1, &len, 10000, code, code_cap);
  if (err != ESP_OK) return err;
  resp[len] = '\0';
  cJSON *json = cJSON_Parse((const char *)resp);
  if (json == NULL) return ESP_ERR_INVALID_RESPONSE;
  const cJSON *cs = cJSON_GetObjectItem(json, "chunkSize");
  /* 1..NL_FW_CHUNK_MAX: a zero or negative size from the node reached the
   * caller as 0 or as four gigabytes. */
  if (chunk_max != NULL) {
    *chunk_max = cJSON_IsNumber(cs)
                     ? (uint32_t)pure_num_i64(cs->valuedouble, 1, NL_FW_CHUNK_MAX)
                     : NL_FW_CHUNK_MAX;
  }
  const bool ok = cJSON_IsTrue(cJSON_GetObjectItem(json, "ok"));
  cJSON_Delete(json);
  return ok ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

esp_err_t camlink_fw_chunk_ch(int cam, uint32_t offset, const uint8_t *data, size_t len,
                              char *code, size_t code_cap) {
  if (!valid_cam(cam) || data == NULL || len == 0 || len > NL_FW_CHUNK_MAX) {
    return ESP_ERR_INVALID_ARG;
  }
  /* Built in the channel's own PSRAM transmit buffer's shadow: 4 bytes of
   * offset, then the data. The frame itself is encoded from this by
   * request_raw. */
  static uint8_t *s_chunk;
  if (s_chunk == NULL) {
    s_chunk = heap_caps_malloc(4 + NL_FW_CHUNK_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_chunk == NULL) return ESP_ERR_NO_MEM;
  }
  s_chunk[0] = (uint8_t)offset;
  s_chunk[1] = (uint8_t)(offset >> 8);
  s_chunk[2] = (uint8_t)(offset >> 16);
  s_chunk[3] = (uint8_t)(offset >> 24);
  memcpy(s_chunk + 4, data, len);
  uint8_t resp[128];
  return request_coded(cam, NL_CMD_FW_CHUNK, KDP_FLAG_BINARY, s_chunk, 4 + len, resp,
                       sizeof resp - 1, NULL, 4000, code, code_cap);
}

esp_err_t camlink_fw_end_ch(int cam, bool *verified, char *code, size_t code_cap) {
  if (verified != NULL) *verified = false;
  if (!valid_cam(cam)) return ESP_ERR_INVALID_ARG;
  uint8_t resp[128];
  size_t len = 0;
  const esp_err_t err = request_coded(cam, NL_CMD_FW_END, KDP_FLAG_NONE, (const uint8_t *)"{}", 2,
                                      resp, sizeof resp - 1, &len, 15000, code, code_cap);
  if (err != ESP_OK) return err;
  resp[len] = '\0';
  cJSON *json = cJSON_Parse((const char *)resp);
  if (json == NULL) return ESP_ERR_INVALID_RESPONSE;
  if (verified != NULL) *verified = cJSON_IsTrue(cJSON_GetObjectItem(json, "verified"));
  cJSON_Delete(json);
  /* The node restarts as soon as this reply has left it; what the channel
   * knew about it is stale from here. */
  xSemaphoreTake(s_ch[cam].lock, portMAX_DELAY);
  set_online(cam, false);
  xSemaphoreGive(s_ch[cam].lock);
  return ESP_OK;
}

esp_err_t camlink_fw_abort_ch(int cam) {
  if (!valid_cam(cam)) return ESP_ERR_INVALID_ARG;
  uint8_t resp[128];
  return request(cam, NL_CMD_FW_ABORT, "{}", resp, sizeof resp - 1, NULL, DEFAULT_TIMEOUT_MS);
}

esp_err_t camlink_held_frame_ch(int cam, uint32_t timeout_ms, int attempts, camlink_held_t *out) {
  if (!valid_cam(cam) || out == NULL || attempts < 1) return ESP_ERR_INVALID_ARG;
  channel_t *ch = &s_ch[cam];
  memset(out, 0, sizeof *out);
  /* Taken before the STATUS goes out: request() moves ch->seq, and only a
   * CAPTURE moves capture_seq. The capture worker is the only task sending
   * CAPTURE on this channel while the finder is held. */
  if (xSemaphoreTake(ch->lock, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return ESP_ERR_TIMEOUT;
  out->want_seq = ch->capture_seq;
  xSemaphoreGive(ch->lock);

  uint8_t resp[512];
  size_t len = 0;
  esp_err_t err = ESP_ERR_TIMEOUT;
  /* A STATUS reply is small, but it crosses the same link that just lost a
   * reply, so it gets more than one go. */
  for (int a = 0; a < attempts && err != ESP_OK; a++) {
    err = request(cam, NL_CMD_STATUS, NULL, resp, sizeof resp - 1, &len, timeout_ms);
  }
  if (err != ESP_OK) return err;
  resp[len] = '\0';
  cJSON *json = cJSON_Parse((const char *)resp);
  if (json == NULL) return ESP_ERR_INVALID_RESPONSE;
  const cJSON *id = cJSON_GetObjectItem(json, "frameId");
  const cJSON *size = cJSON_GetObjectItem(json, "frameSize");
  if (cJSON_IsNumber(id) && cJSON_IsNumber(size)) {
    out->held = true;
    out->frame_id = (uint32_t)id->valuedouble;
    out->size = (uint32_t)size->valuedouble;
  }
  const cJSON *fseq = cJSON_GetObjectItem(json, "frameSeq");
  if (cJSON_IsNumber(fseq)) {
    out->has_seq = true;
    out->frame_seq = (uint32_t)fseq->valuedouble;
  }
  copy_str(out->crc32, sizeof out->crc32, cJSON_GetObjectItem(json, "frameCrc"));
  const cJSON *fresh = cJSON_GetObjectItem(json, "frameFresh");
  out->frame_fresh = cJSON_IsBool(fresh) ? cJSON_IsTrue(fresh) : false;
  cJSON_Delete(json);
  return ESP_OK;
}

esp_err_t camlink_release_held_ch(int cam, uint32_t timeout_ms) {
  /* An empty object, so handle_release() takes its unconditional branch. The
   * one caller is a CAPTURE that timed out: no frame id was ever returned, so
   * there is nothing to name, and without this the node kept the frame buffer
   * held mid-encode - which is the state that made a camera read offline on
   * the NEXT capture. */
  uint8_t resp[128];
  return request(cam, NL_CMD_RELEASE, "{}", resp, sizeof resp - 1, NULL, timeout_ms);
}
