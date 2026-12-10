/*
 * Host tests for node_photo_rules.c - the photograph's quality step and the
 * freshness bound the capture handler asks after every fetch.
 *
 *   make -C firmware/camnode/host_tests test
 */
#include "node_photo_rules.h"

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

static void test_cut(void) {
  CHECK(nph_step_after_cut(0) == 6, "a fresh node goes six coarser on the first cut slice");
  CHECK(nph_step_after_cut(6) == 12, "and six more on the next");
  CHECK(nph_step_after_cut(18) == NPH_STEP_MAX, "capped at the maximum");
  CHECK(nph_step_after_cut(NPH_STEP_MAX) == NPH_STEP_MAX, "stays at the maximum");
  CHECK(nph_step_after_cut(-3) == 6, "a negative step counts from zero");
  /* Three cut slices fit in one 3000 ms budget at 450 ms a slice: a fresh
   * node in a dark scene reaches the maximum inside one press. */
  int s = 0;
  for (int i = 0; i < 4; i++) s = nph_step_after_cut(s);
  CHECK(s == NPH_STEP_MAX, "four cut slices reach the maximum (got %d)", s);
}

static void test_photo(void) {
  CHECK(nph_step_after_photo(0, NPH_BYTES_HIGH + 1) == 2, "over 512 KB: two coarser");
  CHECK(nph_step_after_photo(0, NPH_BYTES_HIGH) == 0, "512 KB exactly: unchanged");
  CHECK(nph_step_after_photo(19, 600000) == NPH_STEP_MAX, "capped at the maximum");
  CHECK(nph_step_after_photo(4, NPH_BYTES_LOW - 1) == 3, "under 384 KB: one finer");
  CHECK(nph_step_after_photo(0, 1000) == 0, "never below zero");
  CHECK(nph_step_after_photo(4, 450000) == 4, "between the two: unchanged");
}

static void test_fresh(void) {
  /* cmd at 1 s, nothing changed for a long time: the command bounds it. */
  CHECK(nph_must_start_after(1000000, 0, 0) == 1000000, "no change: the command");
  /* A size change 50 ms before the command: the settle bounds it. */
  CHECK(nph_must_start_after(1000000, 950000, 0) == 950000 + NPH_ENCODE_SETTLE_US,
        "a recent size change: one settle after it");
  /* A loop lock after the size change: the later of the two. */
  CHECK(nph_must_start_after(1000000, 950000, 990000) == 990000 + NPH_ENCODE_SETTLE_US,
        "the later change wins");
  /* A quality step taken DURING the capture moves the bound forward: the
   * frame the write landed on is not a photograph. */
  const int64_t before = nph_must_start_after(1000000, 950000, 0);
  const int64_t after = nph_must_start_after(1000000, 1500000, 0);
  CHECK(after == 1500000 + NPH_ENCODE_SETTLE_US && after > before,
        "a step inside the capture moves the bound");
}

int main(void) {
  test_cut();
  test_photo();
  test_fresh();
  if (fails == 0) {
    printf("camnode photo-rules tests: %d checks passed\n", checks);
    return 0;
  }
  printf("camnode photo-rules tests: %d of %d checks FAILED\n", fails, checks);
  return 1;
}
