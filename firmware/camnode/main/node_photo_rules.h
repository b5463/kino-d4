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

/*
 * Exposure against gain when the frame changes length (#319).
 *
 * The finder keeps the OV5640 on a binned frame of 984 lines, and the
 * sensor's own loop needs several frames to find the longer exposure a
 * photograph's 1968 lines allow. A press does not wait for it: CAP_002958,
 * a dim room, was taken at 885 lines and gain 16x, the finder's values.
 * So the node does the loop's work at the size change: for a photograph,
 * exposure doubles and gain halves while the exposure still fits the frame
 * and the gain stays at 1x or more; back on a finder frame, the other way
 * while the exposure is longer than the frame.
 *
 * `exposure16` is the sensor's unit, sixteenths of a line (0x3500..2);
 * `gain` is 0x350A/B, 16 a unit. True when either moved.
 */
#define NPH_GAIN_UNIT 16u
#define NPH_GAIN_MAX 1023u
static inline bool nph_exposure_fit(bool photo, uint32_t cap_lines, uint32_t *exposure16, uint32_t *gain) {
  uint32_t e = *exposure16, g = *gain;
  if (cap_lines == 0 || e == 0) return false;
  if (photo) {
    /* A ceiling lowered under the exposure in use (nph_shutter_lines): the
     * same trade the other way, so the next frame already obeys it. */
    while (e > cap_lines * 16 && g * 2 <= NPH_GAIN_MAX) {
      e /= 2;
      g *= 2;
    }
    while (e * 2 <= cap_lines * 16 && g >= 2 * NPH_GAIN_UNIT) {
      e *= 2;
      g /= 2;
    }
  } else {
    while (e > cap_lines * 16 && g * 2 <= NPH_GAIN_MAX) {
      e /= 2;
      g *= 2;
    }
  }
  const bool moved = e != *exposure16 || g != *gain;
  *exposure16 = e;
  *gain = g;
  return moved;
}

/*
 * The longest exposure a photograph may use, as a line count (#332).
 *
 * A whole photo frame is 1770 lines of exposure, about 157 ms: the least
 * noise the sensor gives, and anything that moves is smeared. `max_ms` is
 * the owner's limit, 20..200, 0 for none. The answer is never more than
 * `frame_lines` and never less than two mains half-periods, which the
 * flicker filter needs to have a step to work in.
 *
 * A photo frame's line is 88.9 us: HTS 2844 at a 32 MHz pixel clock,
 * checked against the 1968-line frame's measured rate (#319).
 */
#define NPH_SHUTTER_MS_MIN 20
#define NPH_SHUTTER_MS_MAX 200
#define NPH_PHOTO_LINE_NS 88900u
static inline int nph_shutter_ms(int max_ms) {
  if (max_ms <= 0) return 0;
  if (max_ms < NPH_SHUTTER_MS_MIN) return NPH_SHUTTER_MS_MIN;
  return max_ms > NPH_SHUTTER_MS_MAX ? NPH_SHUTTER_MS_MAX : max_ms;
}
static inline uint32_t nph_shutter_lines(int max_ms, uint32_t frame_lines) {
  const int ms = nph_shutter_ms(max_ms);
  if (ms == 0) return frame_lines;
  const uint32_t lines = (uint32_t)ms * 1000000u / NPH_PHOTO_LINE_NS;
  return lines < frame_lines ? lines : frame_lines;
}

/*
 * The OV5640's metering target for a wire aeLevel of -2..2.
 *
 * The driver's own set_ae_level puts level 0 at 55, a quarter above the 44
 * the sensor's defaults meter to, and steps it by a flat 10. Level 0 is the
 * sensor's default again and a level is half a stop: the body rounds a
 * look's exposureBias to a whole level, so +0.7 EV lands on +0.5.
 *
 * The 17 to 37 % of clipped picture measured on KD4-D121BC (2026-12-29) was a
 * monitor in the frame, which clips at any target that exposes the desk in
 * front of it; this is not a cure for that.
 */
static inline int nph_ae_target(int level) {
  static const unsigned char target[5] = {22, 31, 44, 62, 88};
  if (level < -2) level = -2;
  if (level > 2) level = 2;
  return target[level + 2];
}

#endif
