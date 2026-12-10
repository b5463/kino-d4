/*
 * Host tests for upload_rules.c - the upload worker's own decisions.
 *
 *   make -C firmware/p4/host_tests test-upload
 *
 * roll_queue.c (test-queue) holds what one job does next. This holds the
 * rest: when the worker runs, how long a retry waits, which parked job leaves
 * the RAM window, what a step says about the server.
 */
#include "upload_rules.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;
static int checks = 0;

#define CHECK(cond, ...)                          \
  do {                                            \
    checks++;                                     \
    if (!(cond)) {                                \
      fails++;                                    \
      printf("FAIL %s:%d: ", __FILE__, __LINE__); \
      printf(__VA_ARGS__);                        \
      printf("\n");                               \
    }                                             \
  } while (0)

static void test_gate(void) {
  CHECK(uq_worker_gate(false, false, true, false) == UQ_RUN_WORK, "a free camera on a network works the queue");
  CHECK(uq_worker_gate(true, false, true, false) == UQ_RUN_PAUSED, "a capture pauses it");
  CHECK(uq_worker_gate(false, true, true, false) == UQ_RUN_PAUSED, "maintenance pauses it");
  CHECK(uq_worker_gate(true, false, false, true) == UQ_RUN_PAUSED, "a capture wins over every other reason");
  CHECK(uq_worker_gate(false, false, false, false) == UQ_RUN_IDLE, "no network: idle");
  CHECK(uq_worker_gate(false, false, true, true) == UQ_RUN_IDLE, "halted on a credential fault: idle");
}

static void test_delay(void) {
  CHECK(uq_jitter(0, 12345) == 0, "nothing to spread in 0 ms");
  CHECK(uq_jitter(3, 12345) == 3, "nor in 3 ms");
  CHECK(uq_jitter(1000, 0) == 750, "the floor is three quarters");
  CHECK(uq_jitter(1000, 500) == 1250, "the ceiling is five quarters");
  CHECK(uq_jitter(1000, 501) == 750, "and it wraps inside the window");
  uint32_t lo = 0xFFFFFFFFu, hi = 0;
  for (uint32_t r = 0; r < 5000; r++) {
    const uint32_t v = uq_jitter(RQ_BACKOFF_CAP_MS, r * 2654435761u);
    if (v < lo) lo = v;
    if (v > hi) hi = v;
  }
  CHECK(lo >= RQ_BACKOFF_CAP_MS * 3 / 4 && hi <= RQ_BACKOFF_CAP_MS * 5 / 4,
        "the capped backoff stays between three and five quarters, got %lu..%lu", (unsigned long)lo,
        (unsigned long)hi);
  CHECK(hi - lo > RQ_BACKOFF_CAP_MS / 4, "and is really spread");

  CHECK(uq_retry_delay_ms(RQ_DISP_REREAD, 5, 2000, 99) == 0, "a re-read runs at once");
  CHECK(uq_retry_delay_ms(RQ_DISP_REINIT, 5, 2000, 99) == 0, "a re-init runs at once");
  CHECK(uq_retry_delay_ms(RQ_DISP_YIELD, 5, 2000, 99) == 2000, "a card yield waits the card out, unjittered");
  const uint32_t base = rq_backoff_ms(3);
  const uint32_t d = uq_retry_delay_ms(RQ_DISP_RETRY, 3, 2000, 7);
  CHECK(d >= base * 3 / 4 && d <= base * 5 / 4, "a transient failure waits the backoff, jittered: %lu of %lu",
        (unsigned long)d, (unsigned long)base);
  CHECK(d == uq_jitter(base, 7), "the same jitter the worker would roll");

  uint32_t wait = 0;
  CHECK(uq_persist_failed(RQ_RETRY_WAIT, true, 2000, &wait) && wait == 2000,
        "a busy card: try the write again after the card");
  CHECK(uq_persist_failed(RQ_RETRY_WAIT, false, 2000, &wait) && wait == RQ_BACKOFF_CAP_MS,
        "a failed write: wait the cap");
  wait = 7;
  CHECK(!uq_persist_failed(RQ_FAILED, false, 2000, &wait) && wait == 7,
        "a parked job is not re-stepped for a lost write");
  CHECK(!uq_persist_failed(RQ_COMPLETE, true, 2000, &wait), "nor a completed one");
  CHECK(uq_persist_failed(RQ_RETRY_WAIT, true, 2000, NULL), "the wait is optional");
}

static void test_trim(void) {
  rq_job_t jobs[6];
  memset(jobs, 0, sizeof jobs);
  uint32_t seq[6] = {10, 3, 7, 5, 9, 4};
  for (int i = 0; i < 6; i++) jobs[i].state = RQ_FAILED;
  CHECK(uq_trim_victim(jobs, seq, 6, -1, 4) == 1, "the oldest parked job goes first");
  CHECK(uq_trim_victim(jobs, seq, 6, 1, 4) == 5, "never the one the worker is on");
  CHECK(uq_trim_victim(jobs, seq, 4, -1, 4) == -1, "four parked of four allowed: nothing goes");
  CHECK(uq_trim_victim(jobs, seq, 5, -1, 4) == 1, "five of four: one goes");
  jobs[1].state = RQ_RETRY_WAIT;
  jobs[5].state = RQ_RETRY_WAIT;
  CHECK(uq_trim_victim(jobs, seq, 6, -1, 4) == -1, "jobs still in play do not count as parked");
  CHECK(uq_trim_victim(jobs, seq, 6, -1, 3) == 3, "and are never the victim");
  CHECK(uq_trim_victim(jobs, seq, 0, -1, 4) == -1, "an empty window");
  jobs[0].state = RQ_FAILED;
  CHECK(uq_trim_victim(jobs, seq, 1, 0, 0) == -1, "only the active job could go: nothing does");
  /* Driven to rest the way the worker loops it. */
  for (int i = 0; i < 6; i++) jobs[i].state = RQ_FAILED;
  int count = 6, dropped = 0;
  for (int v; (v = uq_trim_victim(jobs, seq, count, -1, 4)) >= 0; dropped++) {
    jobs[v] = jobs[count - 1];
    seq[v] = seq[count - 1];
    count--;
  }
  CHECK(dropped == 2 && count == 4, "six parked trim to four, dropped %d", dropped);
  bool kept_newest = false;
  for (int i = 0; i < count; i++) kept_newest |= seq[i] == 10;
  CHECK(kept_newest, "the job that just failed is one of those kept");
}

static void test_server(void) {
  bool back = false;
  CHECK(uq_server_after(UQ_SERVER_UNKNOWN, 200, false, &back) == UQ_SERVER_REACHABLE && back,
        "the first answer is a server that came back");
  CHECK(uq_server_after(UQ_SERVER_REACHABLE, 201, false, &back) == UQ_SERVER_REACHABLE && !back,
        "a second answer is not news");
  CHECK(uq_server_after(UQ_SERVER_UNREACHABLE, 500, false, &back) == UQ_SERVER_REACHABLE && back,
        "a 500 is a server that answers");
  CHECK(uq_server_after(UQ_SERVER_REACHABLE, 0, false, &back) == UQ_SERVER_UNREACHABLE && !back,
        "no status is no server");
  CHECK(uq_server_after(UQ_SERVER_UNREACHABLE, 200, true, &back) == UQ_SERVER_UNREACHABLE && !back,
        "a step the card cut short says nothing");
  CHECK(uq_server_after(UQ_SERVER_REACHABLE, 0, true, &back) == UQ_SERVER_REACHABLE && !back, "in either direction");
  CHECK(uq_server_after(UQ_SERVER_UNKNOWN, 200, false, NULL) == UQ_SERVER_REACHABLE, "the flag is optional");

  CHECK(uq_probe_due(0, 5, 600000), "never probed: due");
  CHECK(!uq_probe_due(1000, 600999, 600000), "not inside ten minutes");
  CHECK(uq_probe_due(1000, 601000, 600000), "due at ten minutes");

  CHECK(uq_boot_revive(3, false, UQ_SERVER_UNKNOWN, false), "jobs parked before boot come back once");
  CHECK(uq_boot_revive(3, false, UQ_SERVER_REACHABLE, false), "with a server that answers too");
  CHECK(!uq_boot_revive(0, false, UQ_SERVER_UNKNOWN, false), "nothing parked, nothing to do");
  CHECK(!uq_boot_revive(3, true, UQ_SERVER_UNKNOWN, false), "not when a revive is already owed");
  CHECK(!uq_boot_revive(3, false, UQ_SERVER_UNREACHABLE, false), "not into a server known to be away");
  CHECK(!uq_boot_revive(3, false, UQ_SERVER_UNKNOWN, true), "and only once a boot");

  uint8_t slots[4] = {0};
  const bool dark2[4] = {true, false, true, true};
  CHECK(uq_stored_slots(dark2, 4, slots, 4) == 3 && slots[0] == 1 && slots[1] == 3 && slots[2] == 4,
        "lens 2 dark is slots 1,3,4");
  const bool all[4] = {true, true, true, true};
  CHECK(uq_stored_slots(all, 4, slots, 2) == 2 && slots[1] == 2, "never more than the job holds");
  const bool none[4] = {false, false, false, false};
  CHECK(uq_stored_slots(none, 4, slots, 4) == 0, "no frame, no slot");
}

int main(void) {
  test_gate();
  test_delay();
  test_trim();
  test_server();
  if (fails == 0) {
    printf("p4 upload-rules tests: %d checks passed\n", checks);
    return 0;
  }
  printf("p4 upload-rules tests: %d of %d checks FAILED\n", fails, checks);
  return 1;
}
