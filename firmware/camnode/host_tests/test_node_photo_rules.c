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

static void test_whole(void) {
  CHECK(nph_min_whole_bytes(2048, 1536) == 39321, "2048x1536 needs 39,321 B");
  CHECK(nph_min_whole_bytes(1600, 1200) == 24000, "1600x1200 needs 24,000 B");
  CHECK(!nph_whole_enough(8374, 2048, 1536), "the 8 KB short frame of CAP_002468 is refused");
  CHECK(!nph_whole_enough(7700, 2048, 1536), "a 7 KB one too");
  /* A flat 2048x1536 frame cannot be under 61,440 B of scan (4:2:2), nor
   * 49,152 B (4:2:0): the floor must never refuse a whole frame. */
  CHECK(nph_whole_enough(49152, 2048, 1536), "the 4:2:0 minimum passes");
  CHECK(nph_whole_enough(61440, 2048, 1536), "the 4:2:2 minimum passes");
  CHECK(nph_whole_enough(348000, 2048, 1536), "the smallest bench photograph passes");
  CHECK(nph_whole_enough(3000, 320, 240), "a finder frame passes at its own size");
  CHECK(nph_whole_enough(1, 0, 0), "an unknown size refuses nothing");
  CHECK(nph_min_whole_bytes(65535, 65535) > 0, "no 32-bit overflow");
}

static void test_exposure_fit(void) {
  uint32_t e = 14160, g = 256;
  CHECK(nph_exposure_fit(true, 1964, &e, &g) && e == 28320 && g == 128,
        "a dim photograph: 885 lines at 16x becomes 1770 at 8x");
  CHECK(!nph_exposure_fit(true, 1964, &e, &g), "and stops there: 3540 lines do not fit");
  CHECK(nph_exposure_fit(false, 980, &e, &g) && e == 14160 && g == 256, "back on the finder frame it is undone");
  e = 14160, g = 24;
  CHECK(!nph_exposure_fit(true, 1964, &e, &g) && g == 24, "bright: gain under 2x is left alone");
  e = 3000, g = 256;
  CHECK(nph_exposure_fit(true, 1964, &e, &g) && e == 24000 && g == 32, "a short exposure takes as many steps as fit");
  e = 28320, g = 1000;
  CHECK(!nph_exposure_fit(false, 980, &e, &g) && e == 28320, "no gain left to give: the exposure stays");
  e = 0, g = 256;
  CHECK(!nph_exposure_fit(true, 1964, &e, &g), "no exposure read: nothing");
  /* #332: a ceiling under the exposure in use. */
  e = 28320, g = 128;
  CHECK(nph_exposure_fit(true, 899, &e, &g) && e == 14160 && g == 256,
        "an 80 ms limit: 1770 lines at 8x goes back to 885 at 16x");
  CHECK(!nph_exposure_fit(true, 899, &e, &g), "and stays: 1770 does not fit 899");
  e = 28320, g = 128;
  CHECK(nph_exposure_fit(true, 224, &e, &g) && e == 7080 && g == 512,
        "a 20 ms limit: two halvings, then the gain has run out");
  e = 28320, g = 900;
  CHECK(!nph_exposure_fit(true, 899, &e, &g) && e == 28320, "no gain left: the exposure stays over the limit");
}

static void test_shutter(void) {
  CHECK(nph_shutter_lines(0, 1964) == 1964, "0 is the frame's own limit");
  CHECK(nph_shutter_lines(-5, 1964) == 1964, "so is a negative");
  CHECK(nph_shutter_lines(80, 1964) == 899, "80 ms is 899 lines");
  CHECK(nph_shutter_lines(100, 1964) == 1124, "100 ms is 1124");
  CHECK(nph_shutter_lines(200, 1964) == 1964, "200 ms is more than the frame: the frame");
  CHECK(nph_shutter_lines(5, 1964) == 224, "under 20 ms is 20 ms, 224 lines");
  CHECK(nph_shutter_lines(999, 1964) == 1964, "over 200 is held to 200");
  CHECK(nph_shutter_ms(0) == 0 && nph_shutter_ms(7) == 20 && nph_shutter_ms(80) == 80 && nph_shutter_ms(999) == 200,
        "the value the node reports back");
}

int main(void) {
  test_exposure_fit();
  test_shutter();
  CHECK(nph_ae_target(0) == 44, "aeLevel 0 meters to the sensor's default");
  CHECK(nph_ae_target(-2) == 22 && nph_ae_target(2) == 88, "two levels are one stop each way");
  CHECK(nph_ae_target(-9) == 22 && nph_ae_target(9) == 88, "out of range clamps");
  test_cut();
  test_photo();
  test_fresh();
  test_whole();
  if (fails == 0) {
    printf("camnode photo-rules tests: %d checks passed\n", checks);
    return 0;
  }
  printf("camnode photo-rules tests: %d of %d checks FAILED\n", fails, checks);
  return 1;
}
