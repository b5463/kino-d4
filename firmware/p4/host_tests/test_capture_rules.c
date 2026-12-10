/*
 * Host tests for capture_rules.c - which frame is believed and what a set of
 * frames adds up to.
 *
 *   make -C firmware/p4/host_tests test-capture
 *
 * capture.c needs four lenses and a card. The rules it applies to what they
 * give it do not: the size bound, the chunk retry, the CRC/SOI/EOI check and
 * the partial-capture rule are held here.
 */
#include "capture_rules.h"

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

static void test_size_and_chunks(void) {
  CHECK(!cr_size_plausible(0), "an empty frame is refused");
  CHECK(!cr_size_plausible(3), "three bytes cannot hold SOI and EOI");
  CHECK(cr_size_plausible(4), "four bytes is the least");
  CHECK(cr_size_plausible(CR_MAX_JPEG), "the largest believed frame is accepted");
  CHECK(!cr_size_plausible(CR_MAX_JPEG + 1), "one byte more is refused");
  CHECK(!cr_size_plausible(0xFFFFFFC1u), "a size that would wrap the 64-byte rounding is refused");

  CHECK(cr_staged_size(1) == 64, "1 B stages in 64");
  CHECK(cr_staged_size(64) == 64, "64 B stages in 64");
  CHECK(cr_staged_size(65) == 128, "65 B stages in 128");
  CHECK(cr_staged_size(CR_MAX_JPEG) >= CR_MAX_JPEG && cr_staged_size(CR_MAX_JPEG) % 64 == 0,
        "the largest frame fits its staging");

  CHECK(cr_chunk_want(20000, 0, 8192) == 8192, "a full chunk at the start");
  CHECK(cr_chunk_want(20000, 16384, 8192) == 3616, "the tail is what is left");
  CHECK(cr_chunk_want(20000, 20000, 8192) == 0, "nothing at the end");
  CHECK(cr_chunk_want(20000, 30000, 8192) == 0, "nothing past the end");

  CHECK(cr_chunk_ok(true, 1), "bytes with an OK is a chunk");
  CHECK(!cr_chunk_ok(true, 0), "an OK with no bytes is not");
  CHECK(!cr_chunk_ok(false, 8192), "bytes with an error are not");

  /* The retry rule against whatever the figures are: attempt 0 is the first
   * try, and exactly CR_CHUNK_RETRIES more may follow. */
  int tries = 1;
  for (int attempt = 0; cr_chunk_retry(attempt); attempt++) tries++;
  CHECK(tries == CR_CHUNK_RETRIES + 1, "a chunk is tried %d times, got %d", CR_CHUNK_RETRIES + 1, tries);
  CHECK(!cr_chunk_retry(CR_CHUNK_RETRIES), "the last attempt is not followed by another");
  CHECK(!cr_chunk_retry(-1), "a negative attempt is not retried");
  CHECK((CR_CHUNK_RETRIES + 1) * CR_CHUNK_READ_TIMEOUT_MS <= CR_XFER_BUDGET_MS / 4,
        "one chunk's worst case is at most a quarter of the frame budget");

  /* A frame found held after a lost CAPTURE reply. */
  CHECK(cr_adopt_held(true, 300000, true, 41, 41, true), "the frame this CAPTURE made is adopted");
  CHECK(!cr_adopt_held(true, 300000, true, 40, 41, true), "a frame an earlier CAPTURE made is refused");
  CHECK(!cr_adopt_held(true, 300000, false, 0, 41, true), "a node that names no seq is refused");
  CHECK(!cr_adopt_held(true, 300000, true, 41, 41, false), "a frame with no node CRC is refused");
  CHECK(!cr_adopt_held(false, 300000, true, 41, 41, true), "nothing held, nothing adopted");
  CHECK(!cr_adopt_held(true, 0, true, 41, 41, true), "an empty frame is not adopted");
  CHECK(!cr_adopt_held(true, CR_MAX_JPEG + 1, true, 41, 41, true), "an implausible size is not adopted");

  CHECK(!cr_xfer_over_budget(0), "a fresh transfer is in budget");
  CHECK(!cr_xfer_over_budget(CR_XFER_BUDGET_MS), "exactly the budget is in budget");
  CHECK(cr_xfer_over_budget(CR_XFER_BUDGET_MS + 1), "one ms over is over");
}

static void test_frame_accept(void) {
  uint8_t jpeg[200];
  memset(jpeg, 0x11, sizeof jpeg);
  jpeg[0] = 0xFF;
  jpeg[1] = 0xD8;
  jpeg[198] = 0xFF;
  jpeg[199] = 0xD9;
  CHECK(cr_frame_accept(jpeg, 200, 0x0000beefu, "0000beef") == CR_FRAME_OK,
        "a whole frame with a matching CRC is stored");
  CHECK(cr_frame_accept(jpeg, 200, 0x0000beefu, "0000beee") == CR_FRAME_CRC, "a CRC that differs is refused");
  CHECK(cr_frame_accept(jpeg, 200, 0x0000beefu, "") == CR_FRAME_CRC, "a node that sent no CRC is refused");
  CHECK(cr_frame_accept(jpeg, 200, 0x0000beefu, NULL) == CR_FRAME_CRC, "a NULL CRC is refused");
  CHECK(cr_frame_accept(jpeg, 200, 0x0000beefu, "0000BEEF") == CR_FRAME_CRC,
        "the node's CRC is lowercase hex; uppercase is not a match");
  CHECK(cr_frame_accept(jpeg, 200, 0xbeefu, "beef") == CR_FRAME_CRC, "the CRC is eight digits, zero padded");

  jpeg[1] = 0xD9;
  CHECK(cr_frame_accept(jpeg, 200, 1, "00000001") == CR_FRAME_NO_SOI, "no SOI is not a JPEG");
  jpeg[1] = 0xD8;

  /* Truncated: SOI is the marker a truncation keeps. */
  jpeg[199] = 0x00;
  CHECK(cr_frame_accept(jpeg, 200, 1, "00000001") == CR_FRAME_NO_EOI, "a frame with no EOI is refused");
  /* EOI anywhere in the last CR_EOI_WINDOW bytes counts: drivers pad the tail. */
  const size_t edge = 200 - CR_EOI_WINDOW;
  jpeg[edge] = 0xFF;
  jpeg[edge + 1] = 0xD9;
  CHECK(cr_frame_accept(jpeg, 200, 1, "00000001") == CR_FRAME_OK, "EOI at the start of the window is accepted");
  jpeg[edge] = 0x11;
  jpeg[edge + 1] = 0x11;
  jpeg[edge - 2] = 0xFF;
  jpeg[edge - 1] = 0xD9;
  CHECK(cr_frame_accept(jpeg, 200, 1, "00000001") == CR_FRAME_NO_EOI, "EOI before the window is not");
  /* A marker split across the window edge is not inside it. */
  jpeg[edge - 2] = 0x11;
  jpeg[edge - 1] = 0xFF;
  jpeg[edge] = 0xD9;
  CHECK(cr_frame_accept(jpeg, 200, 1, "00000001") == CR_FRAME_NO_EOI, "EOI straddling the window edge is not");

  const uint8_t least[4] = {0xFF, 0xD8, 0xFF, 0xD9};
  CHECK(cr_frame_accept(least, 4, 2, "00000002") == CR_FRAME_OK, "the four-byte frame is SOI and EOI");
  const uint8_t soi_only[4] = {0xFF, 0xD8, 0x00, 0x00};
  CHECK(cr_frame_accept(soi_only, 4, 2, "00000002") == CR_FRAME_NO_EOI, "SOI alone is not a frame");
  /* The CRC is asked first: a corrupted frame is a link fault, not a JPEG fault. */
  CHECK(cr_frame_accept(soi_only, 4, 2, "00000003") == CR_FRAME_CRC, "a CRC mismatch is named before a JPEG fault");
}

static void test_shot(void) {
  CHECK(cr_ask_mask(0xF, 0xF) == 0xF, "four online, four workers: four asked");
  CHECK(cr_ask_mask(0xF, 0x7) == 0x7, "a lens with no worker is not asked");
  CHECK(cr_ask_mask(0x5, 0xF) == 0x5, "an offline lens is not asked");
  CHECK(cr_ask_mask(0x8, 0x7) == 0, "nothing left to ask");

  CHECK(cr_thumb_cam("cam2", 0xF, 4) == 1, "the finder's lens makes the thumbnail");
  CHECK(cr_thumb_cam("cam4", 0xF, 4) == 3, "cam4 is index 3");
  CHECK(cr_thumb_cam("cam2", 0x1, 4) == 0, "with only lens 1 fitted the thumbnail still has a source");
  CHECK(cr_thumb_cam("cam2", 0xC, 4) == 2, "the lowest asked lens stands in");
  CHECK(cr_thumb_cam("cam5", 0xF, 4) == 0, "a lens that does not exist falls back");
  CHECK(cr_thumb_cam("cam0", 0xF, 4) == 0, "cam0 falls back");
  CHECK(cr_thumb_cam("", 0x2, 4) == 1, "an empty setting falls back");
  CHECK(cr_thumb_cam(NULL, 0x2, 4) == 1, "a missing setting falls back");
  CHECK(cr_thumb_cam("cam2", 0, 4) == -1, "no lens asked, no thumbnail");

  /* The partial-capture rule. */
  CHECK(cr_shot_outcome(0, 4) == CR_SHOT_FAILED, "no frame stored: nothing is kept");
  CHECK(cr_shot_outcome(1, 4) == CR_SHOT_PARTIAL, "one of four: kept, partial");
  CHECK(cr_shot_outcome(3, 4) == CR_SHOT_PARTIAL, "three of four: partial");
  CHECK(cr_shot_outcome(4, 4) == CR_SHOT_COMPLETE, "four of four: complete");
  CHECK(cr_shot_outcome(1, 1) == CR_SHOT_COMPLETE, "one lens fitted and stored: complete");
  CHECK(cr_shot_outcome(0, 0) == CR_SHOT_FAILED, "nothing asked: failed");
  CHECK(cr_shot_outcome(-1, 4) == CR_SHOT_FAILED, "a negative count is a failure");
  CHECK(strcmp(cr_shot_status(CR_SHOT_COMPLETE), "complete") == 0, "META says complete");
  CHECK(strcmp(cr_shot_status(CR_SHOT_PARTIAL), "partial") == 0, "META says partial");
  CHECK(strcmp(cr_shot_status(CR_SHOT_FAILED), "failed") == 0, "a failure says failed");

  const bool tried_a[4] = {false, true, true, false};
  const bool why_a[4] = {true, false, true, false};
  CHECK(cr_failure_cam(tried_a, why_a, 4) == 2,
        "lens 1's 'no link' is passed over for the lens that was asked and failed");
  const bool tried_b[4] = {true, true, false, false};
  const bool why_b[4] = {true, true, false, false};
  CHECK(cr_failure_cam(tried_b, why_b, 4) == 0, "the first asked lens with a reason is named");
  const bool none[4] = {false, false, false, false};
  CHECK(cr_failure_cam(tried_a, none, 4) == -1, "no reason, no lens named");
  CHECK(cr_failure_cam(none, why_a, 4) == -1, "a lens that was not asked is never named");

  const int32_t fire[4] = {120, 90, 300, -5000};
  CHECK(cr_fire_spread(fire, 0x7, 4) == 210, "latest minus earliest among the asked lenses");
  CHECK(cr_fire_spread(fire, 0xF, 4) == 5300, "a negative dispatch time counts");
  CHECK(cr_fire_spread(fire, 0x4, 4) == 0, "one lens has no spread");
  CHECK(cr_fire_spread(fire, 0, 4) == 0, "no lens has no spread");
}

static void test_whole_for(void) {
  CHECK(!cr_size_whole_for(8374, "2048x1536"), "the 8 KB short frame of CAP_002468 is refused");
  CHECK(!cr_size_whole_for(39320, "2048x1536"), "one byte under the floor is refused");
  CHECK(cr_size_whole_for(39321, "2048x1536"), "the floor is accepted");
  CHECK(cr_size_whole_for(348000, "2048x1536"), "the smallest bench photograph is accepted");
  CHECK(!cr_size_whole_for(20000, "1600x1200"), "1600x1200 needs 24,000 B");
  CHECK(cr_size_whole_for(24000, "1600x1200"), "and takes it");
  CHECK(cr_size_whole_for(10, ""), "no resolution refuses nothing");
  CHECK(cr_size_whole_for(10, NULL), "NULL refuses nothing");
  CHECK(cr_size_whole_for(10, "2048x1536p"), "a resolution with a tail refuses nothing");
  CHECK(cr_size_whole_for(10, "abc"), "garbage refuses nothing");
}

int main(void) {
  test_size_and_chunks();
  test_whole_for();
  test_frame_accept();
  test_shot();
  if (fails == 0) {
    printf("p4 capture-rules tests: %d checks passed\n", checks);
    return 0;
  }
  printf("p4 capture-rules tests: %d of %d checks FAILED\n", fails, checks);
  return 1;
}
