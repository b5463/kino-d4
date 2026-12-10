/*
 * Host tests for node_fw_rules.c - what a camera node's firmware update
 * refuses, and the repeated chunk it acknowledges without writing.
 *
 *   make -C firmware/camnode/host_tests test
 *
 * The node firmware was build-only. node_fw.c still needs an OTA slot; its
 * decisions do not.
 */
#include "node_fw_rules.h"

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

#define SHA_A "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"

static void test_begin(void) {
  uint8_t want[32] = {0};
  CHECK(nfw_hex32(SHA_A, want) && want[1] == 0x11 && want[31] == 0xff, "64 hex characters are 32 bytes");
  CHECK(!nfw_hex32("abc", want), "a short digest is refused");
  CHECK(!nfw_hex32(NULL, want), "NULL is refused");
  CHECK(!nfw_hex32("zz112233445566778899aabbccddeeff00112233445566778899aabbccddeeff", want),
        "non-hex is refused");

  CHECK(nfw_begin_check(true, 1, SHA_A, false, want) == NFW_BEGIN_OK, "one byte is accepted");
  CHECK(nfw_begin_check(true, NFW_MAX_IMAGE, SHA_A, false, want) == NFW_BEGIN_OK, "4 MB is accepted");
  CHECK(nfw_begin_check(true, (double)NFW_MAX_IMAGE + 1, SHA_A, false, want) == NFW_BEGIN_BAD_SIZE,
        "4 MB + 1 is refused");
  CHECK(nfw_begin_check(true, 0, SHA_A, false, want) == NFW_BEGIN_BAD_SIZE, "an empty image is refused");
  CHECK(nfw_begin_check(true, 0.5, SHA_A, false, want) == NFW_BEGIN_BAD_SIZE, "half a byte is refused");
  CHECK(nfw_begin_check(true, -5, SHA_A, false, want) == NFW_BEGIN_BAD_SIZE, "a negative size is refused");
  volatile double zero = 0.0;
  CHECK(nfw_begin_check(true, zero / zero, SHA_A, false, want) == NFW_BEGIN_BAD_SIZE, "NaN is refused");
  CHECK(nfw_begin_check(false, 100, SHA_A, false, want) == NFW_BEGIN_BAD_SIZE,
        "a size that is not a number is refused");
  CHECK(nfw_begin_check(true, 100, NULL, false, want) == NFW_BEGIN_BAD_SHA, "a missing digest is refused");
  CHECK(nfw_begin_check(true, 100, "abc", false, want) == NFW_BEGIN_BAD_SHA, "a short digest is refused");
  CHECK(nfw_begin_check(true, 100, SHA_A, true, want) == NFW_BEGIN_BUSY, "a held frame is BUSY");
  CHECK(nfw_begin_check(false, 100, "abc", true, want) == NFW_BEGIN_BAD_SIZE, "the size is named first");
  CHECK(nfw_begin_check(true, 100, "abc", true, want) == NFW_BEGIN_BAD_SHA, "the digest before BUSY");
}

static void test_chunk(void) {
  const uint8_t p[8] = {0x78, 0x56, 0x34, 0x12, 1, 2, 3, 4};
  CHECK(nfw_chunk_offset(p) == 0x12345678u, "the offset is little-endian");

  /* open, payload_len, offset, received, size, n, crc, last_len, last_crc */
  CHECK(nfw_chunk_check(true, 104, 0, 0, 1000, 100, 0xAA, 0, 0) == NFW_CHUNK_WRITE, "the first chunk is written");
  CHECK(nfw_chunk_check(true, 104, 900, 900, 1000, 100, 0xAA, 100, 0xBB) == NFW_CHUNK_WRITE,
        "the chunk that ends the image is written");
  CHECK(nfw_chunk_check(false, 104, 0, 0, 1000, 100, 0xAA, 0, 0) == NFW_CHUNK_NO_SESSION, "no session, no chunk");
  CHECK(nfw_chunk_check(true, 4, 0, 0, 1000, 0, 0, 0, 0) == NFW_CHUNK_TOO_SHORT,
        "an offset with no data is refused");
  CHECK(nfw_chunk_check(true, 5, 0, 0, 1000, 1, 0xAA, 0, 0) == NFW_CHUNK_WRITE, "one data byte is a chunk");
  CHECK(nfw_chunk_check(true, 104, 950, 900, 1000, 100, 0xAA, 100, 0xBB) == NFW_CHUNK_BAD_OFFSET,
        "a skipped offset is BAD_OFFSET");
  CHECK(nfw_chunk_check(true, 105, 900, 900, 1000, 101, 0xAA, 100, 0xBB) == NFW_CHUNK_BAD_SIZE,
        "one byte past the image is refused");
  CHECK(nfw_chunk_check(true, 104, 1000, 1000, 1000, 100, 0xAA, 100, 0xBB) == NFW_CHUNK_BAD_SIZE,
        "a chunk after the last byte is refused");

  /* The lost ACK: the body sends the last chunk again. */
  CHECK(nfw_chunk_check(true, 104, 800, 900, 1000, 100, 0xBB, 100, 0xBB) == NFW_CHUNK_REPEAT,
        "the last chunk again is acknowledged, not written");
  CHECK(nfw_chunk_check(true, 104, 800, 900, 1000, 100, 0xBC, 100, 0xBB) == NFW_CHUNK_BAD_OFFSET,
        "same place, other bytes: refused");
  CHECK(nfw_chunk_check(true, 104, 700, 900, 1000, 100, 0xBB, 100, 0xBB) == NFW_CHUNK_BAD_OFFSET,
        "the chunk before last is not a repeat");
  CHECK(nfw_chunk_check(true, 54, 850, 900, 1000, 50, 0xBB, 100, 0xBB) == NFW_CHUNK_BAD_OFFSET,
        "the tail of the last chunk is not a repeat");
  CHECK(nfw_chunk_check(true, 104, 0, 0, 1000, 100, 0, 0, 0) == NFW_CHUNK_WRITE,
        "a fresh session has no chunk to repeat");
  CHECK(nfw_chunk_check(true, 104, 900, 1000, 1000, 100, 0xBB, 100, 0xBB) == NFW_CHUNK_REPEAT,
        "the final chunk again is still a repeat");
}

static void test_end_and_idle(void) {
  CHECK(nfw_end_ready(false, 0, 0) == NFW_END_NO_SESSION, "END with no session");
  CHECK(nfw_end_ready(true, 999, 1000) == NFW_END_SHORT, "END one byte short");
  CHECK(nfw_end_ready(true, 1000, 1000) == NFW_END_VERIFY, "END with every byte goes to the digest");

  const int64_t t0 = 500 * 1000000LL;
  CHECK(!nfw_idle(false, t0, t0 + 10 * NFW_IDLE_ABANDON_US), "no session is never idle");
  CHECK(!nfw_idle(true, t0, t0), "a session just touched is live");
  CHECK(!nfw_idle(true, t0, t0 + NFW_IDLE_ABANDON_US - 1), "live a microsecond inside 60 s");
  CHECK(nfw_idle(true, t0, t0 + NFW_IDLE_ABANDON_US), "abandoned at 60 s");
  CHECK(!nfw_idle(true, t0 + 5, t0), "a clock behind the touch is not idle");
  CHECK(NFW_IDLE_ABANDON_US == 60 * 1000000LL, "the node's idle figure is the body's 60 s");
}

int main(void) {
  test_begin();
  test_chunk();
  test_end_and_idle();
  if (fails == 0) {
    printf("camnode fw-rules tests: %d checks passed\n", checks);
    return 0;
  }
  printf("camnode fw-rules tests: %d of %d checks FAILED\n", fails, checks);
  return 1;
}
