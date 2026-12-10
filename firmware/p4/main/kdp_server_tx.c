/* The KDP server's wire: bounded response and event writes, the reply
 * helpers every handler uses, and the LOG event queue and its drain task. */
#include <string.h>

#include "kdp_server_internal.h"

#include "freertos/task.h"
#include "kdp/packet.h"
#include "klog.h"
#include "usb_link.h"

/* Events this device could not put on the wire, reported by GET_RUNTIME_STATS
 * as droppedLogEvents. Written from klog()'s caller - the UI task, the
 * capture workers, the radio supervisor - and from the log drain task, so
 * atomic: a plain ++ on this is a read-modify-write those tasks interleave. */
_Atomic uint32_t kdp_srv_log_dropped;

// ---- send helpers ----

/*
 * Every wait on this path is bounded, and that is the whole fix.
 *
 * RESPONSE_WRITE_TIMEOUT_MS is a response's budget on the wire. It used to be
 * portMAX_DELAY: a host that opened the port and stopped reading parked the KDP
 * task inside usb_link_write() forever, holding kdp_srv_tx_lock, and the log drain
 * task then blocked in xSemaphoreTake(portMAX_DELAY) - so the event path's
 * 250 ms deadline, which exists precisely so nothing waits on a dead host,
 * could not be reached. Both tasks wedged until the cable moved.
 *
 * 1500 ms, not 250: a response is what the host asked for and is worth waiting
 * for. The USB-Serial-JTAG TX ring is 4096 bytes and a reply is now up to
 * 16 KiB in 1024-byte slices, so a host reading slowly - a debugger stepping,
 * a busy event loop - must not lose its reply to an impatient deadline. A host
 * that has taken nothing for a second and a half is not reading.
 *
 * TX_LOCK_TIMEOUT_MS is the wait for the lock itself, and it is longer than one
 * write can take so that a queued sender fails only when the holder is itself
 * failing. A response charges either give-up to kdp_srv_tx_dropped; an event's
 * give-ups are counted once, by kdp_send_event(), in kdp_srv_log_dropped.
 */
#define RESPONSE_WRITE_TIMEOUT_MS 1500
#define TX_LOCK_TIMEOUT_MS 2000

/* How long an event may hold the TX lock. Long enough that a host between
 * two reads never loses one, short enough that server_task's next response
 * waits a quarter second rather than until a cable is plugged back in. */
#define EVENT_WRITE_TIMEOUT_MS 250

/* RESPONSES this device could not put on the wire: the lock was held past
 * TX_LOCK_TIMEOUT_MS, or the host did not take the whole frame in time.
 * Responses only - an event that fails either way is kdp_send_event()'s to count,
 * in kdp_srv_log_dropped. Reported beside it (GET_RUNTIME_STATS, droppedTxFrames)
 * because the two answer different questions and must not overlap: a dropped
 * log event costs a line in Studio's console, a dropped response is a command
 * the host will report as a timeout. */
_Atomic uint32_t kdp_srv_tx_dropped;

/* Requests and responses: the host asked, so this waits for the wire - but
 * with a deadline. A short write leaves a partial frame the host's decoder
 * resyncs past on the next KI magic (usb_link.h), which the host sees as the
 * command timing out. That is the same outcome as before for the host, and
 * unlike before it does not take the rest of the server with it. */
void kdp_send_raw(uint8_t type, uint8_t flags, uint32_t seq, const uint8_t *payload,
                     uint32_t len) {
  if (xSemaphoreTake(kdp_srv_tx_lock, pdMS_TO_TICKS(TX_LOCK_TIMEOUT_MS)) != pdTRUE) {
    atomic_fetch_add(&kdp_srv_tx_dropped, 1);
    return;
  }
  size_t total = kdp_encode_frame(kdp_srv_tx, KDP_MAX_FRAME, KDP_PROTOCOL_VERSION, type, flags,
                                  seq, payload, len);
  if (total > 0 &&
      usb_link_write_timeout(kdp_srv_tx, total, RESPONSE_WRITE_TIMEOUT_MS) != (int)total) {
    atomic_fetch_add(&kdp_srv_tx_dropped, 1);
  }
  xSemaphoreGive(kdp_srv_tx_lock);
}

/**
 * One event frame, with a deadline. Returns false when the host did not take
 * all of it and the event is lost.
 *
 * The lock and the wire were both blocking: kdp_send_raw() takes kdp_srv_tx_lock with
 * portMAX_DELAY and usb_link_write() waits forever on a TX FIFO nobody is
 * draining. The drain task is allowed to wait there - that is its job - but
 * it holds kdp_srv_tx_lock while it does, and server_task needs the same lock to
 * answer the next request. One unplugged cable and a full FIFO wedged the
 * whole server behind an event nobody was reading.
 */
static bool send_raw_event(uint8_t evt, uint32_t seq, const uint8_t *payload, uint32_t len) {
  /* Bounded here too. The deadline on the write is no use while the wait for
   * the lock is unbounded: a response ahead of this one owns the lock for up to
   * RESPONSE_WRITE_TIMEOUT_MS, and an event that queues behind it forever is
   * the drain task stalled again, one level up. */
  if (xSemaphoreTake(kdp_srv_tx_lock, pdMS_TO_TICKS(TX_LOCK_TIMEOUT_MS)) != pdTRUE) {
    /* Not charged to kdp_srv_tx_dropped: kdp_send_event() counts every false return in
     * kdp_srv_log_dropped, and charging both would make droppedTxFrames overlap the
     * counter it exists to be distinguished from. kdp_srv_tx_dropped is responses
     * only. */
    return false;
  }
  const size_t total = kdp_encode_frame(kdp_srv_tx, KDP_MAX_FRAME, KDP_PROTOCOL_VERSION, evt,
                                        KDP_FLAG_EVENT, seq, payload, len);
  bool sent = false;
  if (total > 0) sent = usb_link_write_timeout(kdp_srv_tx, total, EVENT_WRITE_TIMEOUT_MS) == (int)total;
  xSemaphoreGive(kdp_srv_tx_lock);
  return sent;
}

void kdp_send_json(uint8_t type, uint32_t seq, cJSON *json) {
  char *text = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (text == NULL) return;
  /* An oversized reply would be dropped by kdp_encode_frame — the client
   * would see only a timeout. A NACK is the honest failure (issue #80). */
  if (strlen(text) > KDP_MAX_PAYLOAD) {
    cJSON_free(text);
    kdp_send_nack(type, seq, "INTERNAL_ERROR", "Reply exceeds the frame payload cap");
    return;
  }
  kdp_send_raw(type, KDP_FLAG_RESPONSE, seq, (const uint8_t *)text, strlen(text));
  cJSON_free(text);
}

void kdp_send_event(uint8_t evt, cJSON *json) {
  char *text = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (text == NULL) return;
  /* Events carry no meaningful sequence — the reference device writes 0. */
  if (!send_raw_event(evt, 0, (const uint8_t *)text, strlen(text))) {
    /* Same counter and the same trade as a full log queue: the ring in
     * klog.c still has the line, GET_LOGS still serves it, and
     * GET_RUNTIME_STATS says how many went missing on the wire. */
    atomic_fetch_add(&kdp_srv_log_dropped, 1);
  }
  cJSON_free(text);
}

void kdp_send_nack(uint8_t type, uint32_t seq, const char *code, const char *message) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "code", code);
  cJSON_AddStringToObject(json, "message", message);
  char *text = cJSON_PrintUnformatted(json);
  cJSON_Delete(json);
  if (text == NULL) return;
  kdp_send_raw(type, KDP_FLAG_RESPONSE | KDP_FLAG_ERROR, seq, (const uint8_t *)text,
           strlen(text));
  cJSON_free(text);
}

/**
 * Send one kdp_net.c reply: the body on success, a NACK with its code and
 * message otherwise.
 *
 * The point of the split is that the refusals stay specific. A command that
 * needs the radio answers `NETWORK_UNAVAILABLE` naming the actual radio state
 * rather than falling through to the dispatch default's
 * `UNSUPPORTED_COMMAND` — "this firmware cannot do that" and "this body has
 * no route to its radio" send someone to different places.
 */
void kdp_send_net(uint8_t type, uint32_t seq, kdp_net_reply_t reply) {
  if (reply.ok) {
    kdp_send_json(type, seq, reply.json); /* takes ownership */
    return;
  }
  kdp_send_nack(type, seq, reply.code, reply.message);
}

/* The same idea for the feature modules (kdp_module.h): JSON, raw bytes, or
 * a NACK, decided by the module and sent here. */
void kdp_send_module(uint8_t type, uint32_t seq, kdp_module_reply_t reply) {
  if (!reply.ok) {
    kdp_send_nack(type, seq, reply.code, reply.message);
    return;
  }
  if (reply.json != NULL) {
    kdp_send_json(type, seq, reply.json); /* takes ownership */
    return;
  }
  kdp_send_raw(type, KDP_FLAG_RESPONSE | KDP_FLAG_BINARY, seq, reply.bytes, reply.bytes_len);
}

/** Live LOG events for every klog() line, contract LogEntry shape. */
/*
 * The LOG event path, and why it has a queue in it.
 *
 * klog() is called from the UI task once a second, from the capture workers,
 * from the radio supervisor - from everything. It used to hand the event
 * straight to kdp_send_raw(), which takes the TX lock with portMAX_DELAY and then
 * calls usb_serial_jtag_write_bytes() with portMAX_DELAY. When no host is
 * draining USB-Serial-JTAG the TX FIFO fills and every one of those tasks
 * stops on the wire, for as long as nobody is listening. Measured on
 * KD4-D121BC: the UI watchdog reporting STALLED from 16 s uptime, and 17-22 s
 * gaps between consecutive klog() calls on the radio supervisor that looked,
 * on the coprocessor's console, like the transport pausing between RPCs.
 *
 * So the caller now does one non-blocking queue send and returns. A drain
 * task at low priority owns the wire. When the queue is full the event is
 * dropped and counted - the local ring in klog.c still has it, GET_LOGS still
 * serves it, and GET_RUNTIME_STATS says how many external events went
 * missing. Losing an event on a link nobody is reading is the correct trade;
 * stalling the shutter is not.
 *
 * The queue alone did not finish the job. The drain task took kdp_srv_tx_lock and
 * then waited on the TX FIFO with portMAX_DELAY, so it could sit there
 * forever holding the lock server_task needs to answer a request: the tasks
 * calling klog() were free, but the one host that WAS talking to us got no
 * reply. The event write is therefore bounded at EVENT_WRITE_TIMEOUT_MS
 * (send_raw_event above) and a short write drops the event into the same
 * counter. The cost is a truncated frame on the wire, which the host decoder
 * resyncs past on the next magic.
 *
 * Responses kept the unbounded write for a while longer, on the argument that a
 * request with no answer is the one failure the contract forbids. That argument
 * was wrong by one step: an unbounded response write holds kdp_srv_tx_lock, and the
 * drain task's 250 ms deadline is unreachable behind a lock taken with
 * portMAX_DELAY - so one host that stopped reading stalled both tasks anyway,
 * and the unanswered request happened regardless. Responses are now bounded at
 * RESPONSE_WRITE_TIMEOUT_MS with the lock bounded at TX_LOCK_TIMEOUT_MS, six
 * times the event budget, so a slow-but-real host still gets its reply.
 */

QueueHandle_t kdp_srv_log_q;

void kdp_log_drain_task(void *arg) {
  (void)arg;
  kdp_log_evt_t e;
  for (;;) {
    if (xQueueReceive(kdp_srv_log_q, &e, portMAX_DELAY) != pdTRUE) continue;
    cJSON *json = cJSON_CreateObject();
    /* `t` keeps its contract meaning: epoch milliseconds, wall clock. `us` is
     * additive - monotonic microseconds since boot, for ordering events that
     * land inside the same millisecond. See klog.h on why there are two. */
    cJSON_AddNumberToObject(json, "t", (double)e.t_ms);
    cJSON_AddNumberToObject(json, "us", (double)e.t_us);
    cJSON_AddStringToObject(json, "src", e.src);
    cJSON_AddStringToObject(json, "msg", e.msg);
    kdp_send_event(KDP_EVT_LOG, json);
  }
}

void kdp_log_emitter(int64_t t_ms, int64_t t_us, const char *src, const char *msg) {
  if (kdp_srv_log_q == NULL) return;
  kdp_log_evt_t e = {.t_ms = t_ms, .t_us = t_us};
  strlcpy(e.src, src, sizeof e.src);
  strlcpy(e.msg, msg, sizeof e.msg);
  if (xQueueSend(kdp_srv_log_q, &e, 0) != pdTRUE) {
    atomic_fetch_add(&kdp_srv_log_dropped, 1);
  }
}
