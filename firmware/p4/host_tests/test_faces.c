/*
 * Host tests for firmware/p4/main/faces.c - the face detector the wigglegram
 * player pins its subject with (#230).
 *
 * The detector itself was checked against OpenCV's Haar cascade on the
 * K4MERA reel frames (2026-12-04): the same faces within 2 px of centre at
 * 560 wide, none where Haar finds none, and the same answers as
 * packages/media/src/faces.ts to the pixel. Those frames are not ours to
 * commit, so this file tests the cascade's unpacking, the window, and that a
 * plane with no face in it says so.
 *
 *   make -C firmware/p4/host_tests test-faces
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "faces.h"

static int checks = 0;
static int failures = 0;

#define CHECK(cond, ...)                          \
  do {                                            \
    checks++;                                     \
    if (!(cond)) {                                \
      failures++;                                 \
      printf("FAIL %s:%d: ", __FILE__, __LINE__); \
      printf(__VA_ARGS__);                        \
      printf("\n");                               \
    }                                             \
  } while (0)

/* The one cascade, shared with Studio. */
#define CASCADE "../../../packages/media/assets/facefinder"

static uint8_t *read_file(const char *path, size_t *len) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) return NULL;
  fseek(f, 0, SEEK_END);
  const long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc((size_t)n);
  if (b == NULL || fread(b, 1, (size_t)n, f) != (size_t)n) {
    free(b);
    fclose(f);
    return NULL;
  }
  fclose(f);
  *len = (size_t)n;
  return b;
}

static float fabs_(float v) { return v < 0 ? -v : v; }

int main(void) {
  size_t len = 0;
  uint8_t *bytes = read_file(CASCADE, &len);
  CHECK(bytes != NULL, "the cascade file is at " CASCADE);
  if (bytes == NULL) return 1;

  /* The shipped cascade: depth 6, 468 trees, and its length agrees. */
  const size_t need = faces_cascade_bytes(bytes, len);
  CHECK(need == 468u * 64 * 4 + 468u * 4 + 468u * 4 * 64, "unpacked size %zu", need);
  CHECK(faces_cascade_bytes(bytes, len - 1) == 0, "a file one byte short is refused");
  CHECK(faces_cascade_bytes(bytes, 8) == 0, "a header alone is refused");
  void *buf = malloc(need);
  faces_cascade_t k;
  CHECK(faces_cascade_unpack(bytes, len, buf, need, &k), "unpacks");
  CHECK(k.depth == 6 && k.trees == 468, "depth %d trees %d", k.depth, k.trees);
  CHECK(k.codes[0] == 0 && k.codes[1] == 0 && k.codes[2] == 0 && k.codes[3] == 0,
        "the root node's four codes are the unused zeros");
  CHECK(k.codes[4 * 64] == 0 && k.codes[4 * 64 + 3] == 0, "and the second tree's");
  CHECK(k.thresh[0] == k.thresh[0] && k.thresh[467] == k.thresh[467], "thresholds are numbers");
  CHECK(!faces_cascade_unpack(bytes, len, buf, need - 1, &k), "a buffer too small is refused");

  /* The window: the faces grown by the pad, at least the minimum fraction of
   * the plane, inside it. The same numbers packages/media/tests/faces.test.ts
   * asserts, because the camera and Studio must pin the same window. */
  int x0, y0, x1, y1;
  CHECK(!faces_window(NULL, 0, 400, 500, 0.6f, 0.4f, &x0, &y0, &x1, &y1), "no faces, no window");
  const faces_face_t corner = {20, 20, 30, 20};
  CHECK(faces_window(&corner, 1, 400, 500, 0.6f, 0.4f, &x0, &y0, &x1, &y1), "a corner face");
  CHECK(x0 == 0 && x1 == 160 && y0 == 0 && y1 == 200, "slid inside: %d,%d..%d,%d", x0, y0, x1,
        y1);
  const faces_face_t two[3] = {{150, 200, 80, 40}, {290, 210, 70, 25}, {380, 60, 20, 12}};
  CHECK(faces_window(two, 3, 400, 500, 0.6f, 0.4f, &x0, &y0, &x1, &y1), "two people");
  CHECK(x0 == 62 && y0 == 103 && x1 == 373 && y1 == 303, "spans them, not the poster: %d,%d..%d,%d",
        x0, y0, x1, y1);

  /* A plane with no face in it: a gradient under noise. */
  {
    const int w = 200, h = 150;
    uint8_t *px = malloc((size_t)w * h);
    uint32_t seed = 7;
    for (int i = 0; i < w * h; i++) {
      seed = (seed * 1103515245u + 12345u) & 0x7fffffffu;
      px[i] = (uint8_t)(((i % w) * 255) / w + ((seed >> 16) % 32));
    }
    faces_params_t p = faces_params_default();
    p.min_score = 3.0f;
    const size_t sl = faces_scratch_bytes(512);
    void *scratch = malloc(sl);
    faces_face_t out[8];
    const int n = faces_find(px, w, h, &k, &p, scratch, sl, out, 8);
    CHECK(n == 0, "found %d faces in noise", n);
    free(scratch);
    free(px);
  }
  (void)fabs_;

  free(buf);
  free(bytes);
  if (failures != 0) {
    printf("faces host tests: %d of %d checks FAILED\n", failures, checks);
    return 1;
  }
  printf("faces host tests: %d checks passed\n", checks);
  return 0;
}
