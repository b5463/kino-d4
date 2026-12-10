#include "upload_rules.h"

#include <stddef.h>

uq_run_t uq_worker_gate(bool capture_active, bool maint, bool net_ready, bool halted) {
  if (capture_active || maint) return UQ_RUN_PAUSED;
  if (!net_ready || halted) return UQ_RUN_IDLE;
  return UQ_RUN_WORK;
}

uint32_t uq_jitter(uint32_t base, uint32_t rnd) {
  if (base < 4u) return base;
  const uint32_t span = base / 2u;
  return base - base / 4u + rnd % (span + 1u);
}

uint32_t uq_retry_delay_ms(rq_disposition_t disp, uint32_t attempts, uint32_t card_wait_ms,
                           uint32_t rnd) {
  if (disp == RQ_DISP_REREAD || disp == RQ_DISP_REINIT) return 0;
  if (disp == RQ_DISP_YIELD) return card_wait_ms;
  return uq_jitter(rq_backoff_ms(attempts), rnd);
}

bool uq_persist_failed(rq_state_t state, bool card_busy, uint32_t card_wait_ms,
                       uint32_t *delay_ms) {
  if (state == RQ_FAILED || state == RQ_COMPLETE) return false;
  if (delay_ms != NULL) *delay_ms = card_busy ? card_wait_ms : RQ_BACKOFF_CAP_MS;
  return true;
}

int uq_trim_victim(const rq_job_t *jobs, const uint32_t *seq, int count, int active, int keep) {
  int parked = 0;
  for (int i = 0; i < count; i++) {
    if (jobs[i].state == RQ_FAILED) parked++;
  }
  if (parked <= keep) return -1;
  int victim = -1;
  for (int i = 0; i < count; i++) {
    if (jobs[i].state != RQ_FAILED || i == active) continue;
    if (victim < 0 || seq[i] < seq[victim]) victim = i;
  }
  return victim;
}

uq_server_t uq_server_after(uq_server_t was, int status, bool card_yielded, bool *came_back) {
  if (came_back != NULL) *came_back = false;
  if (card_yielded) return was;
  const uq_server_t now = status > 0 ? UQ_SERVER_REACHABLE : UQ_SERVER_UNREACHABLE;
  if (came_back != NULL) *came_back = now == UQ_SERVER_REACHABLE && was != UQ_SERVER_REACHABLE;
  return now;
}

bool uq_probe_due(int64_t last_probe_ms, int64_t now_ms, int64_t interval_ms) {
  return last_probe_ms == 0 || now_ms - last_probe_ms >= interval_ms;
}

bool uq_boot_revive(int parked_off_list, bool revive_owed, uq_server_t server, bool done) {
  return parked_off_list > 0 && !revive_owed && server != UQ_SERVER_UNREACHABLE && !done;
}

int uq_stored_slots(const bool *cam_ok, int cams, uint8_t *slots, int max) {
  int n = 0;
  for (int i = 0; i < cams && n < max; i++) {
    if (cam_ok[i]) slots[n++] = (uint8_t)(i + 1);
  }
  return n;
}
