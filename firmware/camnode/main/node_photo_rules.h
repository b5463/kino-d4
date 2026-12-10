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

/*
 * The fewest bytes a whole frame of `width` x `height` can be, whatever the
 * scene: one byte per 80 pixels.
 *
 * The OV3660's JPEG is 4:2:2 (SOF Y 2x1, one Cb, one Cr) with the standard
 * Huffman tables, so an MCU covers 16 x 8 pixels and holds two Y blocks and
 * two chroma blocks. The cheapest block there is a zero DC difference and an
 * end-of-block: 2 + 4 bits for luma, 2 + 2 for chroma, 20 bits an MCU. At
 * 2048x1536 that is 24576 MCUs and 61,440 B of scan for a perfectly flat
 * picture, a lens cap included; 4:2:0 would be 49,152. 1/80 is 39,321 B, under
 * both. A frame below it cannot hold every MCU: it is a scan the sensor closed
 * early under a valid header and EOI. Bench KD4-D121BC 2026-12-10: 7-8 KB
 * frames at 2048x1536, the top 16 rows drawn and the rest grey, stored as
 * good photographs (CAP_002468, 002481, 002482, 002488, 002489).
 */
#define NPH_PIXELS_PER_MIN_BYTE 80u

/** The floor above; 0 when the size is unknown. */
uint32_t nph_min_whole_bytes(uint32_t width, uint32_t height);

/** True when a `len`-byte frame can be a whole `width` x `height` frame. */
bool nph_whole_enough(uint32_t len, uint32_t width, uint32_t height);

#endif
