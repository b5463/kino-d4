// Camera-link decisions with no ESP-IDF in them: which received frame is the
// reply being waited for, what a finished request amounts to, when a silent
// channel's UART driver is put back, and the order rates are tried in to find
// a node. cam_link.c owns the UARTs and asks here;
// host_tests/test_link_rules.c holds every answer.
#ifndef KINO_LINK_RULES_H
#define KINO_LINK_RULES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
  LR_FRAME_DELIVER = 0,
  LR_FRAME_BAD_VERSION, /* not the node-link protocol version */
  LR_FRAME_BAD_TYPE,    /* not a response, or a response to another command */
  LR_FRAME_DUPLICATE,   /* a late reply to a request given up on, or a repeat */
} lr_frame_t;

/** What a decoded frame is to the one request in flight. Only DELIVER reaches
 *  the caller; the rest are counted. */
lr_frame_t lr_reply_classify(uint8_t version, uint8_t want_version, bool is_response,
                             uint8_t type, uint8_t want_cmd, uint32_t seq, uint32_t want_seq,
                             bool already_got);

/** Bytes of a `payload_len` reply copied into a `cap`-byte buffer; *truncated
 *  is set when it did not fit. */
size_t lr_reply_take(size_t payload_len, size_t cap, bool *truncated);

typedef enum {
  LR_RESULT_OK = 0,
  LR_RESULT_TIMEOUT,   /* ESP_ERR_TIMEOUT: no reply */
  LR_RESULT_TRUNCATED, /* ESP_ERR_INVALID_SIZE: the reply was cut to fit */
  LR_RESULT_NACK,      /* ESP_ERR_INVALID_RESPONSE: the node refused */
} lr_result_t;

/** A cut reply is an error even when the node said ok: a caller parsing half
 *  a document would act on it. */
lr_result_t lr_request_result(bool got, bool truncated, bool nack);

/* A dead channel is asked every sweep; its timeout is logged on the first of
 * a run and then once per this long. */
#define LR_TIMEOUT_LOG_QUIET_US (30 * 1000000LL)
bool lr_timeout_log_due(uint32_t timeout_run, int64_t now_us, int64_t logged_us);

/* A UART driver that has gone deaf is deleted and installed again after this
 * many requests in a row timed out, and not more often than once a minute. */
#define LR_SELF_HEAL_TIMEOUTS 10
#define LR_SELF_HEAL_MIN_AGE_US (60 * 1000000LL)

/** True when the channel's driver is to be (re)installed before this request.
 *  Never while the camera bank is dark: the pins are parked on purpose. A
 *  channel with no driver is installed at once. */
bool lr_heal_due(bool bank_dark, bool installed, uint32_t timeout_run, int64_t now_us,
                 int64_t installed_us);

/**
 * The rate to try at step `step` when looking for a node that should be at
 * `wanted`: `wanted` first, then every other supported rate in table order.
 * 0 when the steps are spent.
 */
uint32_t lr_resync_rate(const uint32_t *supported, int n, uint32_t wanted, int step);

#endif
