// Upload-worker decisions that are not about one job's steps (those are
// roll_queue.h): when the worker runs at all, how long a job waits before its
// next try, which parked job leaves the RAM window, what a step says about
// the server. No ESP-IDF; upload_queue.c asks, host_tests/test_upload_rules.c
// holds every answer.
#ifndef KINO_UPLOAD_RULES_H
#define KINO_UPLOAD_RULES_H

#include <stdbool.h>
#include <stdint.h>

#include "roll_queue.h"

typedef enum {
  UQ_RUN_PAUSED = 0, /* a capture or maintenance has the machine: touch nothing */
  UQ_RUN_IDLE,       /* no route to the server, or halted on a credential fault */
  UQ_RUN_WORK,       /* take the next step */
} uq_run_t;

/** What the worker does this pass. A capture or maintenance wins over
 *  everything, the network included. */
uq_run_t uq_worker_gate(bool capture_active, bool maint, bool net_ready, bool halted);

/**
 * `base` spread over 75 %..125 % by `rnd` (any 32-bit value). Every job
 * parked by one outage would otherwise come due in the same millisecond.
 * Under 4 ms there is nothing to spread and `base` is returned.
 */
uint32_t uq_jitter(uint32_t base, uint32_t rnd);

/**
 * How long a job that just moved to RETRY_WAIT waits. REREAD and REINIT ask
 * for the same step again at once; a card yield waits the card out
 * (`card_wait_ms`); anything else is rq_backoff_ms(attempts), jittered.
 */
uint32_t uq_retry_delay_ms(rq_disposition_t disp, uint32_t attempts, uint32_t card_wait_ms,
                           uint32_t rnd);

/**
 * UPLOAD.JSON could not be written after a step. True when the job is put
 * back to RETRY_WAIT (a parked or completed job is left as it is), with
 * *delay_ms the wait: the card's when it was only busy, the backoff cap when
 * the write failed.
 */
bool uq_persist_failed(rq_state_t state, bool card_busy, uint32_t card_wait_ms,
                       uint32_t *delay_ms);

/**
 * The parked job to drop from the RAM window when more than `keep` are held:
 * the oldest by `seq`, never the one the worker is on. -1 when the window
 * holds `keep` or fewer, or only the active one could go. The record stays
 * on the card.
 */
int uq_trim_victim(const rq_job_t *jobs, const uint32_t *seq, int count, int active, int keep);

typedef enum {
  UQ_SERVER_UNKNOWN = 0, /* the values of upload_server_state_t */
  UQ_SERVER_REACHABLE,
  UQ_SERVER_UNREACHABLE,
} uq_server_t;

/**
 * The server state after a step. A step the card cut short says nothing. Any
 * HTTP status, a 500 included, is a server that answers; status 0 is one that
 * did not. *came_back is set when it answers after not being known to.
 */
uq_server_t uq_server_after(uq_server_t was, int status, bool card_yielded, bool *came_back);

/** True when `interval_ms` has passed since the last probe of a parked job
 *  (0: never probed). */
bool uq_probe_due(int64_t last_probe_ms, int64_t now_ms, int64_t interval_ms);

/** Once per boot: jobs parked on the card before the restart come back,
 *  unless a revive is already owed or the server is known to be away. */
bool uq_boot_revive(int parked_off_list, bool revive_owed, uq_server_t server, bool done);

/**
 * The 1-based camera slots whose frames reached the card, in order, for the
 * job a finished capture queues. Returns the count, at most `max`.
 */
int uq_stored_slots(const bool *cam_ok, int cams, uint8_t *slots, int max);

#endif
