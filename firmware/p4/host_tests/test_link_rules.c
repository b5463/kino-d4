/*
 * Host tests for link_rules.c - the camera link's reply matching, request
 * outcome, self-heal and rate search.
 *
 *   make -C firmware/p4/host_tests test-link
 *
 * cam_link.c owns four UARTs and cannot run here. What it decides about the
 * bytes and the silences can.
 */
#include "link_rules.h"

#include <stdio.h>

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

static void test_reply(void) {
  CHECK(lr_reply_classify(1, 1, true, 0x10, 0x10, 7, 7, false) == LR_FRAME_DELIVER,
        "the reply waited for is delivered");
  CHECK(lr_reply_classify(2, 1, true, 0x10, 0x10, 7, 7, false) == LR_FRAME_BAD_VERSION,
        "another protocol version is dropped");
  CHECK(lr_reply_classify(1, 1, false, 0x10, 0x10, 7, 7, false) == LR_FRAME_BAD_TYPE,
        "a frame that is not a response is dropped");
  CHECK(lr_reply_classify(1, 1, true, 0x11, 0x10, 7, 7, false) == LR_FRAME_BAD_TYPE,
        "a reply to another command is dropped, same sequence or not");
  CHECK(lr_reply_classify(1, 1, true, 0x10, 0x10, 6, 7, false) == LR_FRAME_DUPLICATE,
        "a late reply to the request before is a duplicate");
  CHECK(lr_reply_classify(1, 1, true, 0x10, 0x10, 7, 7, true) == LR_FRAME_DUPLICATE,
        "the same reply twice is delivered once");
  /* Version is asked first, then type, then sequence. */
  CHECK(lr_reply_classify(2, 1, false, 0x11, 0x10, 6, 7, true) == LR_FRAME_BAD_VERSION,
        "version is the first check");
  CHECK(lr_reply_classify(1, 1, true, 0x11, 0x10, 6, 7, true) == LR_FRAME_BAD_TYPE,
        "type is checked before sequence");

  bool cut = true;
  CHECK(lr_reply_take(100, 256, &cut) == 100 && !cut, "a reply that fits is taken whole");
  CHECK(lr_reply_take(256, 256, &cut) == 256 && !cut, "a reply the size of the buffer fits");
  CHECK(lr_reply_take(257, 256, &cut) == 256 && cut, "a reply one byte over is cut and says so");
  CHECK(lr_reply_take(10, 0, &cut) == 0 && cut, "nothing fits no buffer");
  CHECK(lr_reply_take(10, 5, NULL) == 5, "the flag is optional");

  CHECK(lr_request_result(false, false, false) == LR_RESULT_TIMEOUT, "no reply is a timeout");
  CHECK(lr_request_result(false, true, true) == LR_RESULT_TIMEOUT, "no reply is a timeout whatever else is set");
  CHECK(lr_request_result(true, false, false) == LR_RESULT_OK, "a reply is ok");
  CHECK(lr_request_result(true, false, true) == LR_RESULT_NACK, "a refusal is a NACK");
  CHECK(lr_request_result(true, true, false) == LR_RESULT_TRUNCATED, "a cut reply is not ok");
  CHECK(lr_request_result(true, true, true) == LR_RESULT_TRUNCATED, "a cut NACK is reported as cut");
}

static void test_silence(void) {
  const int64_t t0 = 1000 * 1000000LL;
  CHECK(lr_timeout_log_due(1, t0, t0), "the first timeout of a run is logged");
  CHECK(!lr_timeout_log_due(2, t0 + 1000000, t0), "the second, a second later, is not");
  CHECK(!lr_timeout_log_due(50, t0 + LR_TIMEOUT_LOG_QUIET_US - 1, t0), "nothing inside the quiet time");
  CHECK(lr_timeout_log_due(50, t0 + LR_TIMEOUT_LOG_QUIET_US, t0), "one line when it has passed");

  const int64_t minute = LR_SELF_HEAL_MIN_AGE_US;
  CHECK(!lr_heal_due(false, true, 0, t0 + minute, t0), "an answering channel is left alone");
  CHECK(!lr_heal_due(false, true, LR_SELF_HEAL_TIMEOUTS - 1, t0 + minute, t0),
        "one timeout short of the run is not the run");
  CHECK(lr_heal_due(false, true, LR_SELF_HEAL_TIMEOUTS, t0 + minute, t0),
        "a full run on a minute-old driver: put it back");
  CHECK(!lr_heal_due(false, true, LR_SELF_HEAL_TIMEOUTS, t0 + minute - 1, t0), "not more than once a minute");
  CHECK(!lr_heal_due(false, true, 1000, t0 + 1, t0),
        "an absent node costs one reinstall a minute, however many timeouts");
  CHECK(lr_heal_due(false, false, 0, t0, t0), "a channel with no driver gets one at once");
  CHECK(!lr_heal_due(true, false, 0, t0, t0), "not while the bank is dark");
  CHECK(!lr_heal_due(true, true, 1000, t0 + 10 * minute, t0), "a dark bank is not a deaf driver");
}

static void test_resync(void) {
  const uint32_t rates[4] = {921600, 2000000, 3000000, 5000000};
  CHECK(lr_resync_rate(rates, 4, 3000000, 0) == 3000000, "the wanted rate is tried first");
  CHECK(lr_resync_rate(rates, 4, 3000000, 1) == 921600, "then the table in order");
  CHECK(lr_resync_rate(rates, 4, 3000000, 2) == 2000000, "skipping the wanted rate");
  CHECK(lr_resync_rate(rates, 4, 3000000, 3) == 5000000, "to the end of the table");
  CHECK(lr_resync_rate(rates, 4, 3000000, 4) == 0, "and then it stops");
  CHECK(lr_resync_rate(rates, 4, 3000000, -1) == 0, "a negative step is nothing");
  /* A wanted rate that is not in the table still goes first, and every table
   * rate is tried after it. */
  CHECK(lr_resync_rate(rates, 4, 1500000, 0) == 1500000, "an off-table rate is still tried first");
  CHECK(lr_resync_rate(rates, 4, 1500000, 4) == 5000000, "and the whole table follows");
  CHECK(lr_resync_rate(rates, 4, 1500000, 5) == 0, "then it stops");
  int steps = 0;
  while (lr_resync_rate(rates, 4, 921600, steps) != 0) steps++;
  CHECK(steps == 4, "a search is at most one probe per rate, got %d", steps);
}

int main(void) {
  test_reply();
  test_silence();
  test_resync();
  if (fails == 0) {
    printf("p4 link-rules tests: %d checks passed\n", checks);
    return 0;
  }
  printf("p4 link-rules tests: %d of %d checks FAILED\n", fails, checks);
  return 1;
}
