// The photograph's quality step and freshness bound, with no ESP-IDF in them.
// node_capture.c fetches the frames and asks here;
// firmware/camnode/host_tests/test_node_photo_rules.c holds every answer.
#ifndef KINO_NODE_PHOTO_RULES_H
#define KINO_NODE_PHOTO_RULES_H

#include <stdbool.h>
#include <stdint.h>

/*
 * How much coarser than asked a photograph is taken, in the sensor's quality
 * units (larger is coarser), and the steps it moves in (#274).
 *
 * The sizes: on the bench (2026-12-08, 2048x1536, sensor quality 10, a dim
 * room) the largest frame that ever arrived was 636,645 B, with a 1 MiB
 * buffer, and captures failed while frames sat at 580 to 636 KB. A lit room
 * gives about 350 KB. So a photograph over 512 KB is one noisy frame away
 * from not arriving, and 384 KB is back in ordinary territory.
 */
#define NPH_BYTES_HIGH (512u * 1024u)
#define NPH_BYTES_LOW (384u * 1024u)
#define NPH_STEP_NEAR 2
#define NPH_STEP_OVERFLOW 6
#define NPH_STEP_MAX 20

/* A photograph must start this long after the last encoding change: one
 * frame period at the slowest photograph size, with margin. */
#define NPH_ENCODE_SETTLE_US 130000

/** The step after a fetch slice that saw frames and no whole one: six
 *  coarser, up to NPH_STEP_MAX. */
int nph_step_after_cut(int step);

/** The step after a whole photograph of `len` bytes: two coarser over
 *  NPH_BYTES_HIGH, one finer under NPH_BYTES_LOW, else unchanged. */
int nph_step_after_photo(int step, uint32_t len);

/**
 * The time a photograph's frame must start after: the command, or one settle
 * period after the last encoding or loop change, whichever is later. Asked
 * again after every fetch, because a fetch can itself change the encoding
 * (the quality step).
 */
int64_t nph_must_start_after(int64_t cmd_us, int64_t encoding_us, int64_t loop_us);

#endif
