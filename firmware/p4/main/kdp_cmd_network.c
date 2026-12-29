/* The network worker: NETWORK_STATUS, ROLL_CREATE and ROLL_JOIN run here,
 * off server_task. kdp_net.c builds the replies. */
#include "kdp_server_internal.h"

#include "freertos/task.h"
#include "kdp_net.h"

/* ------------------------------------------------------------------ */
/* kdp_net_task: the commands that go on the air                          */
/* ------------------------------------------------------------------ */

/*
 * NETWORK_STATUS, ROLL_CREATE and ROLL_JOIN performed OFF server_task.
 *
 * They ran inline. Each one is an address resolution plus a TLS exchange
 * bounded only by roll_http.c's HTTP_TIMEOUT_MS of 15000 ms, and server_task
 * is the sole reader of the 4096-byte USB RX ring (usb_link.c) - so for that
 * whole window nothing else was taken off the wire and every other host
 * command timed out. A host asking "are you online?" made the camera stop
 * answering, which is the opposite of the question.
 *
 * One job at a time, depth 2, and no coalescing: these are operator actions
 * seconds apart, and a queue that silently dropped one would leave a host
 * waiting for a reply that is never coming. A full queue answers BUSY, which
 * a host can retry.
 *
 * The request JSON is DUPLICATED. The cJSON the dispatcher holds is parsed
 * from the decoder's frame buffer and freed when on_frame returns; by the time
 * kdp_net_task runs, that frame is long gone.
 */

QueueHandle_t kdp_srv_net_jobs;

void kdp_net_job_submit(uint8_t cmd, uint32_t seq, const cJSON *req) {
  if (kdp_srv_net_jobs == NULL) {
    kdp_send_nack(cmd, seq, "INTERNAL_ERROR", "The network worker is not running");
    return;
  }
  kdp_net_job_t job = {.cmd = cmd, .seq = seq, .req = NULL, .fn = NULL};
  if (req != NULL) {
    job.req = cJSON_Duplicate(req, true);
    if (job.req == NULL) {
      kdp_send_nack(cmd, seq, "OUT_OF_MEMORY", "Could not copy the request");
      return;
    }
  }
  /* No wait: blocking here would put server_task back where this fix took it
   * out of. */
  if (xQueueSend(kdp_srv_net_jobs, &job, 0) != pdTRUE) {
    cJSON_Delete(job.req);
    kdp_send_nack(cmd, seq, "BUSY", "A network request is already in flight");
  }
}

/*
 * The camera's own network calls on the same worker (#312): pairing and a
 * roll started from the glass are a DNS lookup and a TLS exchange too, and
 * the UI task can wait on them no more than server_task can. One worker and
 * one queue, so the camera's call and a host's never run at once and the TLS
 * stack is not paid for twice. False when there is no worker or no room.
 */
bool kdp_net_job_run(void (*fn)(void)) {
  if (kdp_srv_net_jobs == NULL || fn == NULL) return false;
  const kdp_net_job_t job = {.cmd = 0, .seq = 0, .req = NULL, .fn = fn};
  return xQueueSend(kdp_srv_net_jobs, &job, 0) == pdTRUE;
}

void kdp_net_task(void *arg) {
  (void)arg;
  for (;;) {
    kdp_net_job_t job;
    if (xQueueReceive(kdp_srv_net_jobs, &job, portMAX_DELAY) != pdTRUE) continue;
    if (job.fn != NULL) {
      job.fn();
      continue;
    }
    switch (job.cmd) {
      case KDP_CMD_NETWORK_STATUS:
        kdp_send_net(job.cmd, job.seq, kdp_net_status(job.req));
        break;
      case KDP_CMD_ROLL_CREATE:
        kdp_send_net(job.cmd, job.seq, kdp_net_roll_create(job.req));
        break;
      case KDP_CMD_ROLL_JOIN:
        kdp_send_net(job.cmd, job.seq, kdp_net_roll_join(job.req));
        break;
      default:
        kdp_send_nack(job.cmd, job.seq, "INTERNAL_ERROR", "Not a network job");
        break;
    }
    cJSON_Delete(job.req);
  }
}
