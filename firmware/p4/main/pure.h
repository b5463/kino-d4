/**
 * The parts of the P4 firmware that are arithmetic and string handling, with
 * no ESP-IDF dependency — so they can be compiled and tested on a workstation.
 *
 * Everything here was previously inline in `capture.c`, `storage.c`,
 * `thumb.c` or `clock.c`, where it could not be reached by a test: those files
 * pull in FreeRTOS, the JPEG codec, the PPA, SDMMC and NVS, and compiling any
 * of them on a host means shimming a driver stack to test a division.
 *
 * The two worst defects this firmware has shipped both lived in functions of
 * exactly this shape:
 *
 *   - `capture_quality_to_sensor()` mapped a 60..95 percentage onto a sensor
 *     scale where lower is better, and for a while did not: asking for the
 *     best quality produced the worst JPEG the sensor can make. Both numbers
 *     were in range for the other scale, so nothing could detect it.
 *   - `media_summary()` read META.JSON keys that had never existed, so every
 *     gallery listing reported every capture as a wiggle taken at the epoch,
 *     from fallbacks that looked like deliberate defaults.
 *
 * Neither is a hardware problem, neither needs a camera, and neither was
 * catchable by any test the repository had. That is what this module is for.
 * The callers keep their public APIs and delegate here, so there is exactly
 * one implementation of each rule.
 *
 * Rules for this file: C99, no ESP-IDF headers, no allocation, no I/O, no
 * globals. If something here needs any of those, it belongs in its own module.
 */
#ifndef P4_PURE_H
#define P4_PURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ------------------------------------------------------------------ */
/* Capture                                                             */
/* ------------------------------------------------------------------ */

/**
 * Convert the host-facing quality percentage to the OV3660's scale.
 *
 * `jpegQuality` is documented 60..95 across the KDP contract and Studio's
 * sliders, where **higher is better**. `esp32-camera`'s `set_quality()` takes
 * **5..63, where lower is better**, and the camera node clamps to that.
 *
 * 60..95 maps onto 20..5. Both ends are deliberate: 5 is the best the driver
 * accepts, and quality numerically above 20 on this sensor produces visible
 * blocking on skin — the one subject this camera exists for.
 *
 * Returns 0 for "not specified", which the node reads as "keep your own".
 */
int pure_quality_to_sensor(int percent);

/* The node's own clamp on the JPEG-quality register (esp32-camera
 * set_quality(), mirrored in camnode/main/camera.c). Repeated here because the
 * value META records has to be the value the node wrote, clamp included. */
#define PURE_SENSOR_QUALITY_MIN 5
#define PURE_SENSOR_QUALITY_MAX 63

/**
 * One decision for both halves of a frame's JPEG quality: what the CAPTURE
 * command carries, and what META.JSON must record.
 *
 * There are two writers of the sensor's quality register and they are not the
 * same command. NL_CMD_SENSOR writes it before the trigger from the look's
 * value; NL_CMD_CAPTURE writes it as a side effect when the request carries a
 * `quality` field - and so does the viewfinder, which is a capture loop
 * (viewfinder.c). So the register at exposure is whichever of the two wrote it
 * last, and META has to say what the frame was ENCODED at rather than what
 * anyone asked for. Keeping the two answers in one function is the point:
 * capture #2 was encoded at preview quality while META reported the look's,
 * because the two lived in different places and drifted (audit FW-1).
 *
 *   `sensor_owns`      - NL_CMD_SENSOR has a quality standing in this camera
 *                        and nothing has overwritten it since.
 *   `applied_quality`  - what the node reported it accepted for that apply,
 *                        sensor scale; 0 when there is none.
 *   `mode_quality`     - the mode default the CAPTURE would carry, sensor
 *                        scale, already through pure_quality_to_sensor(); 0
 *                        means the settings envelope names no quality.
 *
 * `*cap_quality` 0 means OMIT the field, which is how the node is told to
 * leave the register alone. `*record_quality` 0 means nothing is known about
 * the register, and META must then write no `quality` at all rather than a
 * plausible number - see the absent-not-zeroed rule in meta.c.
 *
 * Either out pointer may be NULL.
 */
void pure_frame_quality(bool sensor_owns, int applied_quality, int mode_quality,
                        int *cap_quality, int *record_quality);

/**
 * Exposure bias in EV to the OV3660's `ae_level`.
 *
 * Studio and the QUAD slots carry `exposureBias` as -2.0..2.0 in 0.1 steps.
 * The sensor's AEC target offset is an integer, and node_link.h fixes the wire
 * at -2..2, so this is a round-to-nearest with a clamp and nothing more.
 *
 * Half-steps round AWAY from zero: -1.5 EV is -2, +1.5 EV is +2. The
 * alternative (toward zero) makes the two extremes of the slider unreachable
 * from the half-step the UI can actually produce.
 *
 * The clamp is not decoration. A look document is a file on the card and an
 * upload from Studio, so a value outside the slider's range does arrive, and
 * ov3660's set_ae_level REFUSES anything past its own limits rather than
 * clamping - a refused write leaves the previous exposure in place and the
 * photograph is silently taken at the last camera's setting.
 *
 * A NaN returns 0: it is not an exposure, and 0 is the sensor's own metering
 * target rather than a guess in either direction. Written as `ev != ev`
 * because this file may not include math.h - the host test links without libm.
 */
int pure_ev_to_ae_level(double ev);

/* The hot-lens warning (#323, conditions.h). */
#define PURE_LENS_HOT_C 65
#define PURE_LENS_HOT_MIN_C 30
#define PURE_LENS_HOT_MAX_C 80
#define PURE_LENS_COOL_BY 5

/** One lens against the line: hot at or over it, cool PURE_LENS_COOL_BY
 * under it, and in between whatever it was. `line` 0 is the warning off. */
bool pure_lens_hot(bool was_hot, int temp_c, int line);

/** `body.lensHotC` as the scan uses it: absent is the default, 0 or less is
 * off, anything else is held to PURE_LENS_HOT_MIN_C..PURE_LENS_HOT_MAX_C. */
int pure_lens_hot_line(bool has, double v);

/* The cool-down (#323, ui_task.inc.c heat_pass). One hot lens is a warning.
 * PURE_HEAT_REST_LENSES or more and the camera stops: the lens bank's power
 * is cut for PURE_HEAT_REST_S, then the lenses are woken and read. The bank
 * has to be off to cool and on to be read, so the rest is in rounds. */
#define PURE_HEAT_REST_LENSES 2
#define PURE_HEAT_REST_S 60
#define PURE_HEAT_CHECK_S 10

/** How many of the four mask bits are set. */
int pure_heat_count(unsigned mask);

/** True when the hot-lens mask stops the camera. */
bool pure_heat_rest_due(unsigned hot_mask);

typedef enum { PURE_HEAT_WAIT = 0, PURE_HEAT_COOL, PURE_HEAT_STILL_HOT } pure_heat_verdict_t;

/** The reading after a rest. `known` has bit i set when lens i answered with
 * a temperature. COOL needs every known lens at or under the line less
 * PURE_LENS_COOL_BY, the same figure the warning clears at, so the camera
 * does not come back to a warning. WAIT while a lens has not answered and
 * `waited_s` is under PURE_HEAT_CHECK_S; after that the lenses that answered
 * decide, and none answering is COOL: a camera is not held on no reading. */
pure_heat_verdict_t pure_heat_check(const int temps[4], unsigned known, int line, int waited_s);

/**
 * A JSON number as an integer inside lo..hi.
 *
 * cJSON hands back a double, and the wire, the card and NVS can all carry
 * 1e300 or a value that parsed to infinity. Casting that to an integer is
 * undefined, not saturating, so the clamp comes before the cast. NaN lands on
 * `lo`. In the header so a file outside pure.c's link set can use it.
 */
static inline int64_t pure_num_i64(double v, int64_t lo, int64_t hi) {
  if (!(v > (double)lo)) return lo; /* negated so NaN lands here too */
  if (v >= (double)hi) return hi;
  return (int64_t)v;
}

/**
 * A QUAD slot's `gain` word to a gain-ceiling X-FACTOR for NL_CMD_SENSOR.
 *
 * Three words and one non-value:
 *
 *   "auto" -> 0, meaning DO NOT SEND the field at all. The slot is saying
 *             "leave the AGC where it is", which on this link is an absent
 *             field, not a number. 0 is not a legal gainceiling_t x-factor
 *             (the ladder starts at 2X), so it cannot be confused for one.
 *   "low"  -> 4  (GAINCEILING_4X)
 *   "high" -> 32 (GAINCEILING_32X)
 *
 * Anything else, including NULL and an empty string, is 0. A slot carrying a
 * word this firmware does not know must not silently become a gain setting.
 *
 * Why 4X and 32X out of sensor.h's 2X..128X ladder. The use case is a party in
 * a dark room, and the two words mean opposite things about what to sacrifice.
 * "low" is the clean one: 4X caps the AEC's gain so it lengthens exposure
 * instead of amplifying, which is the right trade on a static subject and the
 * only way this sensor produces skin without chroma noise. 2X was rejected as
 * the "low" step because it starves the AEC badly enough indoors that faces go
 * to black, which is not a cleaner photograph, it is no photograph. "high" is
 * bright-at-any-cost: 32X gets an exposure out of a room lit by one lamp and
 * accepts the noise. 64X and 128X were left off the top for the same reason 2X
 * was left off the bottom - past 32X the OV3660's output is grain with a face
 * somewhere in it, and a control that produces an unusable picture at one end
 * is a control nobody trusts at the other.
 */
int pure_gain_to_ceiling(const char *gain);

/**
 * Parse a "WIDTHxHEIGHT" resolution string.
 *
 * Strict: the whole string must be consumed, both dimensions must be present
 * and non-zero, and neither may exceed 4096. Returns false and leaves the
 * outputs untouched otherwise, so a caller can distinguish "did not
 * understand" from "understood as zero" — a zero would size a space
 * reservation to nothing, which is the one wrong answer here.
 */
bool pure_parse_resolution(const char *s, uint32_t *width, uint32_t *height);

/* ------------------------------------------------------------------ */
/* Storage                                                             */
/* ------------------------------------------------------------------ */

/** Fixed costs a capture folder carries beyond its frames. */
#define PURE_RESERVE_THUMB_BYTES (64u * 1024u)
#define PURE_RESERVE_META_BYTES (8u * 1024u)
#define PURE_RESERVE_MARGIN_BYTES (1024u * 1024u)

/**
 * A conservative upper BOUND on what one capture will occupy — not an
 * estimate.
 *
 * An estimate that is usually right still lets a capture start that cannot
 * finish, and a capture that dies at frame three has already written frames
 * one and two. The bound is struck at 0.5 bytes per pixel per frame: observed
 * VGA q12 frames were 0.025-0.1 bpp, so this is several times the expected
 * size. It only ever matters on a nearly-full card, where being generous costs
 * nothing.
 *
 * `frames` is clamped to 1..4. A zero width or height reserves for the largest
 * frame the firmware advertises (2048x1536) rather than for nothing.
 */
uint64_t pure_capture_reserve_bytes(int frames, uint32_t width, uint32_t height);

/**
 * True when `name` is unmistakably a KINO capture directory name: an RFC 4122
 * v4 UUID in lowercase hex — 36 characters, dashes at 8/13/18/23.
 *
 * The orphan sweep deletes things, so this is a shape match on the entire
 * string rather than anything looser. A folder someone put on the card by hand
 * will not match, which is the intent.
 */
bool pure_is_capture_dirname(const char *name);

/* ------------------------------------------------------------------ */
/* Thumbnails                                                          */
/* ------------------------------------------------------------------ */

/**
 * The largest sixteenth that keeps a `w` x `h` picture inside `box_w` x
 * `box_h`.
 *
 * The PPA scales by n/16, so a 1600-wide frame reduces into a 320-wide box by
 * 3/16 and not by the 0.2 that would land on exactly 320 — it comes out 300
 * wide. Always rounds DOWN: rounding to nearest would overflow the box by a
 * few pixels, and the PPA would then write outside the destination.
 *
 * Returns 0 when the picture cannot fit even at 1/16, and when any dimension
 * is zero. 0 means "refuse" — it is NOT a ratio. Returning 1 in that case
 * (which an earlier version did) yields an output larger than the
 * destination, and the PPA writes outside the buffer it was handed.
 * Callers must treat 0 as "no thumbnail", which both current callers already
 * do by rejecting a zero output size.
 */
int pure_scale_sixteenths(uint32_t w, uint32_t h, uint32_t box_w, uint32_t box_h);

/**
 * The block of a crop that FILLS a tile at one whole number of sixteenths.
 *
 * The PPA scales in sixteenths. Asked for tile/crop on each axis it rounds
 * each down on its own: the picture comes out short of the tile on both
 * axes, by different amounts, so it sits in the top left corner, stretched,
 * with pad down two sides (seen on the body, 0.4.72: 490x446 in a 600x450
 * well). This picks the smallest sixteenths that covers the tile on both
 * axes and the block, no larger than the crop, that those sixteenths turn
 * into the tile. The caller centres the block in the crop.
 *
 * Returns the sixteenths and the block; 0 refuses (a zero size, or more
 * than 255/16, which the engine cannot do). block * n / 16 never exceeds
 * the tile.
 */
int pure_fill_sixteenths(int crop_w, int crop_h, int tile_w, int tile_h, int *block_w,
                         int *block_h);

/* ------------------------------------------------------------------ */
/* Clock                                                              */
/* ------------------------------------------------------------------ */

/** The window a host-supplied epoch must fall in: 2020-01-01 .. 2100-01-01,
 * in milliseconds. Outside it, the value is a unit mix-up — seconds sent where
 * milliseconds were meant is the classic — and taking it would date every
 * later capture wrongly and persist that across boots. */
#define PURE_EPOCH_MS_MIN 1577836800000LL
#define PURE_EPOCH_MS_MAX 4102444800000LL

/** True when a host-supplied epoch is plausible enough to adopt. */
bool pure_epoch_plausible(int64_t epoch_ms);

/** Clamp a UTC offset to +/- 14 h, returning 0 for anything outside — the
 * device writes "+00:00" rather than guessing a timezone. */
int pure_clamp_utc_offset_min(int offset_min);

/** What clock_init() should do with the time it found. */
typedef enum {
  /** Neither source is usable. Captures are dated from boot until a host says
   * otherwise, and `clockSource` says `unset` so nothing downstream trusts it. */
  PURE_CLOCK_UNSET = 0,
  /** The system clock already holds the better time — leave it alone. */
  PURE_CLOCK_KEEP_SYSTEM,
  /** Push the persisted value into the system clock. */
  PURE_CLOCK_RESTORE_SAVED,
} pure_clock_action_t;

/**
 * Decide between a persisted time and whatever the system clock already reads.
 *
 * Split out here because it is the part worth testing and the only part with no
 * ESP-IDF in it. Two rules, and the second is the one that costs a bench cycle
 * if it is missing:
 *
 *   - A value outside 2020..2100 is not a time. It is a unit mix-up or a stale
 *     key, and adopting one now writes it into the *system* clock, where FAT
 *     timestamps and every capturedAt read it.
 *   - The system clock must never be moved backwards by a persisted value that
 *     is older than what it already reads. The RTC keeps running across a soft
 *     reset, so after a host has set the time, the system clock is the fresher
 *     of the two and NVS holds a snapshot from before the reboot.
 */
pure_clock_action_t pure_clock_restore_action(bool have_saved, int64_t saved_ms,
                                             int64_t system_now_ms);

/**
 * How much a time source is worth, as a number this file can compare without
 * including clock.h.
 *
 * There are four sources and the order is the whole policy:
 * a host at the bench beats the network, the network beats a value carried
 * across a power cycle, and anything beats uptime-since-1970.
 *
 * The numbers are a comparison key, not a stored value — nothing writes them
 * to NVS — so they may be renumbered. clock.c maps its enum onto them.
 */
#define PURE_CLOCK_RANK_UNSET 0
#define PURE_CLOCK_RANK_PERSISTED 1
#define PURE_CLOCK_RANK_NETWORK 2
#define PURE_CLOCK_RANK_HOST 3

/** What clock.c should do with a time some source has just offered. */
typedef enum {
  /** Take it. */
  PURE_CLOCK_ADOPT = 0,
  /** Outside 2020..2100, so it is not a time at all. */
  PURE_CLOCK_REJECT_IMPLAUSIBLE,
  /** A better-sourced time already holds. An SNTP answer must not quietly
   * overwrite a wall clock a bench operator has just set by hand. */
  PURE_CLOCK_REJECT_RANK,
  /** Same rank or lower, and taking it would move the clock backwards. */
  PURE_CLOCK_REJECT_BACKWARDS,
} pure_clock_adopt_t;

/**
 * Decide whether to adopt `incoming_ms` from a source of `incoming_rank` when
 * the clock currently reads `current_ms` from a source of `current_rank`.
 *
 * Two rules, and they are not the same rule:
 *
 *   - A HIGHER-ranked source may move the clock in either direction. That is
 *     what a correction is, and it is what clock_set() has always done for a
 *     host: a persisted time that is wrong by a year has to be fixable.
 *   - An EQUAL-ranked AUTOMATIC source may never move the clock backwards. A
 *     second SNTP sync reading 200 ms earlier is noise, and adopting it would
 *     let one capture be dated before an earlier one — the property the
 *     gallery actually depends on. A host at the same rank is exempt: that is
 *     a person typing a time in, and it is how a clock that is wrong the
 *     other way gets fixed.
 *
 * Same discipline as pure_clock_restore_action(), which is the boot-time case
 * of the second rule; this is the running case and covers all four sources.
 */
pure_clock_adopt_t pure_clock_adopt_action(int current_rank, int64_t current_ms,
                                           int incoming_rank, int64_t incoming_ms);

/**
 * Which saved network to try after `current` turned out not to be there.
 *
 * The saved networks marked for auto-join stand in one order: the most
 * recently joined first, the lower slot first on a tie. That is the order
 * wifi_creds_auto_join_target() takes its first pick from. The answer is the
 * one after `current` in that order, and the first one again after the last,
 * so a camera carried from the house to a party works down the list and
 * comes back round.
 *
 * `current` is an index into the arrays, or -1 when the network being tried
 * is not a saved one; then the answer is the first. Returns -1 only when no
 * entry is marked for auto-join. With one such entry the answer is that
 * entry: there is nothing else to try.
 */
int pure_wifi_next_saved(const int64_t *last_connected_ms, const bool *auto_join, size_t n,
                         int current);

/**
 * Format an instant as ISO 8601 with an explicit offset, e.g.
 * "2026-08-27T14:02:11+02:00".
 *
 * `epoch_ms` is UTC; `offset_min` is added before formatting so the printed
 * wall time is local, and the offset is appended so the instant stays
 * unambiguous. Always writes a syntactically valid timestamp — whether it
 * means anything is what `clockSource` is for.
 *
 * Self-contained civil-time arithmetic rather than gmtime_r, so the same code
 * runs on the host test and the device with no libc or timezone dependence.
 */
/**
 * Bounded string copy that always terminates. Returns the length of `src`, so
 * a return >= `cap` means the result was truncated.
 *
 * This exists because `strlcpy` is not C99. ESP-IDF's newlib provides it, so
 * the firmware links fine and the host tests do not: compiling a shared source
 * with `-std=c99` on glibc gives an implicit-declaration error, which under
 * `-Werror` stops the build. `roll_queue.c` is compiled both ways, and that is
 * exactly what broke `test-queue` and `test-store`.
 *
 * `strncpy` is not the answer either, and that is why the `strlcpy` calls were
 * introduced in the first place: it does not terminate on truncation, and at
 * -O2 GCC proves the truncation is possible and refuses the build under
 * `-Werror=stringop-truncation`. So the two obvious options each fail on one
 * side of the same source file.
 *
 * Deliberately not a `#define strlcpy` shim or a `-D_GNU_SOURCE`: the first
 * hides which implementation is in use, and the second buys one function by
 * changing the dialect of every file that includes this header.
 *
 * NULL-safe on both sides, and `cap` of 0 writes nothing.
 */
static inline size_t pure_strcopy(char *dst, size_t cap, const char *src) {
  const char *s = (src != NULL) ? src : "";
  size_t len = 0;
  while (s[len] != '\0') len++;
  if (dst == NULL || cap == 0) return len;
  const size_t n = (len < cap - 1) ? len : cap - 1;
  for (size_t i = 0; i < n; i++) dst[i] = s[i];
  dst[n] = '\0';
  return len;
}

void pure_format_iso8601(int64_t epoch_ms, int offset_min, char *out, size_t cap);

/* ------------------------------------------------------------------ */
/* Wi-Fi credentials                                                  */
/* ------------------------------------------------------------------ */

/** 802.11 caps an SSID at 32 octets. */
#define PURE_SSID_MAX 32
/** WPA-PSK's own floor. Shorter is not a weak passphrase, it is not a
 * passphrase — wpa_supplicant will refuse it. */
#define PURE_WPA_PASSPHRASE_MIN 8
/** WPA-PSK's ceiling for the ASCII form. */
#define PURE_WPA_PASSPHRASE_MAX 63

/**
 * True when `ssid` is a usable SSID: 1..32 octets, no control characters.
 *
 * Control characters are rejected rather than sanitised. An SSID is compared
 * byte-for-byte against scan results and used as an NVS key suffix; silently
 * rewriting one produces a saved network that can never match the AP it was
 * saved for. Anything else — including invalid UTF-8 and emoji — is accepted,
 * because APs really are named that and the camera's job is to join them, not
 * to have opinions.
 */
bool pure_wifi_ssid_valid(const char *ssid);

/**
 * Whether a `NETWORK_SET` may be accepted, given what the host sent and what
 * is already stored.
 *
 * `keeps_stored` is the case that matters and the one an obvious
 * implementation gets wrong. `NETWORK_LIST` only ever hands the host a mask,
 * never the passphrase, so a host editing a saved network's `autoJoin` has
 * nothing to send back in `password`. An empty passphrase against a network
 * that already has one therefore means "keep it", not "set it to empty" —
 * and checking the length rule before that case makes the keep path
 * unreachable. The reference device has the same ordering, deliberately
 * (packages/test-fixtures/src/MockKinoDevice.ts, NETWORK_SET).
 *
 * `open` networks take no passphrase at all.
 */
bool pure_wifi_passphrase_ok(const char *passphrase, bool is_open, bool keeps_stored);

/** Longest API base URL the firmware will store or use. */
#define PURE_API_BASE_MAX 96

/**
 * Whether `url` may serve as the Roll API base.
 *
 * Accepts `http://host[:port]` or `https://host[:port]` with a non-empty host
 * and nothing after it: the firmware appends `/api/...` paths itself, so a
 * trailing slash or a path here would produce `//api` or a nested path. No
 * `@` - credentials never travel in the URL, whatever the scheme. No spaces or
 * control characters. At most PURE_API_BASE_MAX characters.
 *
 * `http` is accepted here because this validates a stored development
 * override; the compiled production default is https and never passes through
 * a stored value. Whether an http base may be used at all is the caller's
 * policy, not this function's.
 */
bool pure_api_base_ok(const char *url);

/* ------------------------------------------------------------------ */
/* UI health watch                                                     */
/* ------------------------------------------------------------------ */

/**
 * Consecutive one-second ticks a press may stay latched before the watch says
 * so.
 *
 * A finger on a tile is a few hundred milliseconds, and the longest deliberate
 * gesture this UI has is the wake press, which ui_task() already ceilings at
 * 1200 ms. Three seconds is past both, so a latch that survives it is a touch
 * controller that stopped reporting the lift rather than a person pressing.
 */
#define PURE_UI_LATCH_TICKS 3

/** What one tick of the UI health watch found worth saying. At most one. */
typedef enum {
  UI_HEALTH_QUIET = 0,     /* nothing changed that a reader needs */
  UI_HEALTH_STALLED,       /* a frame was due this tick and none came out */
  UI_HEALTH_PRESENTING,    /* the compositor moved again after a stall */
  UI_HEALTH_STALL_ENDED,   /* nothing is due any more; it never did present */
  UI_HEALTH_LATCH_STUCK,   /* a press has outlived any plausible finger */
  UI_HEALTH_LATCH_CLEARED, /* ...and has now let go */
} ui_health_report_t;

/** The watch's carried state. Zero-initialise; the caller owns it. */
typedef struct {
  bool stalled;
  bool latch_stuck;
  uint16_t latch_ticks;
} ui_health_t;

/**
 * One tick of the UI health watch: edges only, never a heartbeat.
 *
 * ## What was wrong (issue #140)
 *
 * The old test was `frames == last_frames`, klogged every second. The UI only
 * presents when something changes, so a settled screen legitimately draws no
 * frames and the line fired forever. Two costs, measured at the bench: it read
 * as a wedged UI task and sent a session chasing a phantom deadlock, and - the
 * real damage - a line a second into a fixed-size klog ring evicted the boot
 * lines someone was about to ask for. A diagnostic that destroys evidence is
 * worse than no diagnostic.
 *
 * ## The rule
 *
 * A stall is "a frame was DUE and none came out", not "no frame came out".
 * `present_due` is the caller's answer to whether this pass was going to
 * present, so an idle screen is idle rather than stalled. And it is reported on
 * the EDGE - once on entry, once when it ends - so a stall that lasts a minute
 * costs two lines instead of sixty.
 *
 * Rejected alternatives, both weaker:
 *   - keep the every-second line and only add the due-a-frame gate: still one
 *     line a second for the whole of any real stall, which is the flood again
 *     exactly when the ring matters most.
 *   - count ticks since the last input or state change: says "idle", which is
 *     true and useless - it cannot tell an idle screen from a UI that stopped
 *     presenting while work was pending, and that is the whole question.
 *
 * ## The latch, and why it is reported first
 *
 * A press held down skips the SHOOT repaint, so on that screen a stuck latch
 * CAUSES the missing present. Reporting the symptom first sends a reader to
 * the compositor; reporting the cause first sends them to the touch driver.
 * The old code logged the latch every second while a finger rested on a
 * button - three lines for a slow tap - so this fires only past
 * PURE_UI_LATCH_TICKS, which no finger reaches.
 *
 * A tick that reports a latch edge does not also evaluate the stall; the next
 * tick does. Two edges in one tick would need two lines, and the stall is
 * still there a second later.
 *
 * ## What this deliberately cannot do
 *
 * Detect a wedged UI task. This runs ON that task, so a task blocked in a draw
 * never reaches it and the only symptom is SILENCE, which is not evidence.
 * That job belongs to a reader outside the task - see `ui_liveness()` and the
 * `ui` object in GET_RUNTIME_STATS.
 */
ui_health_report_t ui_health_step(ui_health_t *h, bool present_due, bool frames_advanced,
                                  bool input_latched);

/* ------------------------------------------------------------------ */
/* Shooting modes                                                      */
/* ------------------------------------------------------------------ */

/**
 * Why this body cannot take a photograph, or NULL when it can.
 *
 * ## What was wrong
 *
 * `GET_MODES` hardcoded `available: false` and "No capture pipeline in this
 * build" for both modes. That was true in Milestone 1B and stopped being true
 * when capture landed in 0.3.0; nobody changed it. Measured on KD4-D121BC
 * running 0.4.17: GET_MODES reported both modes unavailable for want of a
 * capture pipeline, and eleven cases later in the same conformance run
 * CAMERA_CAPTURE stored CAP_000629, one frame, complete, 2980 ms. Every host
 * that asked that camera what it could do was told it could not shoot.
 *
 * ## The predicate, taken from capture_fire() rather than invented
 *
 * capture_fire() refuses a shutter for exactly two reasons that are knowable
 * before the shutter, and it checks them in this order:
 *
 *   1. no card mounted            -> SD_NOT_MOUNTED
 *   2. no online camera with a
 *      capture worker behind it   -> CAMERA_OFFLINE, "No camera answered"
 *
 * So this returns them in the same order, and the reason names the FIRST thing
 * that would stop the shutter - which is what a host needs, because fixing the
 * second while the first stands changes nothing.
 *
 * Two of capture_fire()'s gates are deliberately NOT here. SD_FULL is
 * arithmetic on the frame count and resolution of a capture that has not been
 * requested yet (storage_capture_reserve_bytes), so answering it here would be
 * a bound that is stale by the time anyone shoots. BUSY is a sample of a state
 * that changes between the answer and the shutter, and capture_request()
 * already re-checks it; reporting a mode as unavailable because a capture is
 * in flight would make GET_MODES flicker.
 *
 * ## Why the modes cannot differ
 *
 * capture.c never consults the mode when deciding whether it MAY shoot - only
 * when deciding which look and exposure to put in each sensor. `quad` has no
 * resolution of its own and no camera count of its own: "the four frames of a
 * quad are the same four sensors as a wiggle, shown differently"
 * (capture.c, capture_settings). So the availability of a mode is not a
 * property of the mode at all, it is a property of the body, and reporting the
 * two identically is the truth rather than a shortcut.
 *
 * Rejected: the stricter reading that `quad` needs four online cameras. Nothing
 * in capture.c enforces it - a quad with one camera stores one frame and
 * commits as complete - and advertising a rule the shutter does not apply is
 * the same class of lie as this function exists to remove, pointing the other
 * way. A host that wants to know how many panes it will get reads
 * GET_CAMERA_INFO, which answers per camera.
 *
 * The returned string is a literal and outlives any caller.
 */
const char *capture_unavailable_reason(bool card_mounted, bool any_camera_ready);

/* ------------------------------------------------------------------ */
/* Wigglegram playback                                                 */
/* ------------------------------------------------------------------ */

/** Four lenses, so four frames. */
#define PURE_WIGGLE_FRAMES_MAX 4
/** The longest order any mode produces: a bounce over n frames is 2n-2. */
#define PURE_WIGGLE_SEQ_MAX (2 * PURE_WIGGLE_FRAMES_MAX - 2)

/** 02 §9's speed range, the same numbers packages/media/src/sequence.ts
 * clamps to. The camera's own envelope defaults to 10 (config_store.c), which
 * is what an unreadable or absent value falls back to here. It was 8 until
 * 0.4.23, when a reference wigglegram reel was measured at a frame every
 * 100 ms; 10 is also what MockKinoDevice and packages/media had all along. */
#define PURE_WIGGLE_FPS_MIN 5
#define PURE_WIGGLE_FPS_MAX 15
#define PURE_WIGGLE_FPS_DEFAULT 10

/**
 * KDP's loop vocabulary (WiggleLoop in packages/kdp/src/protocol/types.ts).
 *
 * These are the KDP words, not the media package's. The two vocabularies
 * collide on two of three values - KDP `continuous` is media `sweep`, KDP
 * `sweep` is media `once` (packages/media/src/playback.ts) - and the camera
 * stores the KDP words, so this enum speaks KDP and the mapping is done once,
 * here, rather than being re-derived at every call site.
 */
typedef enum {
  PURE_WIGGLE_BOUNCE = 0, /* out and back, repeating: 0 1 2 3 2 1 */
  PURE_WIGGLE_CONTINUOUS, /* one way, repeating, snapping back: 0 1 2 3 */
  PURE_WIGGLE_SWEEP,      /* one way, ONCE, then hold the last frame */
} pure_wiggle_loop_t;

/** `wiggle.loop` as a word to the enum. Anything unrecognised, including NULL,
 * is BOUNCE: the value comes out of a stored JSON envelope, and a mangled one
 * still deserves the default wiggle rather than a still. */
pure_wiggle_loop_t pure_wiggle_loop(const char *word);

/** True for `wiggle.direction` == "rtl". Anything else, including NULL, is
 * left-to-right, which is CAM1 first. */
bool pure_wiggle_direction_rtl(const char *word);

/**
 * True when `text` nests no deeper than `max_depth` levels of `{`/`[`.
 *
 * cJSON parses by recursion and its own nesting limit is 1000 levels - far
 * more stack than the 3-4 KB tasks this firmware parses on (the gallery's
 * META.JSON, the recipes on the card, the saved config on app_main, a KDP
 * request). A document that fails this is refused before cJSON sees it, so a
 * card edited on a PC or a hostile host cannot overflow a task stack into a
 * reboot loop - and, for the config, cannot be SAVED into a document every
 * boot then fails on. Strings are skipped with their escapes honoured, so a
 * brace inside a value does not count. A NULL text is not ok.
 */
bool pure_json_depth_ok(const char *text, int max_depth);

/** The same over a byte range that need not be NUL-terminated - a KDP payload
 * sits in the decoder's frame buffer with the CRC after it. */
bool pure_json_depth_ok_n(const char *text, size_t len, int max_depth);

/** The depth every untrusted parse in this firmware allows. A kino.capture is
 * three levels; a config envelope with calibration is five. */
#define PURE_JSON_MAX_DEPTH 12

/**
 * The order the frames are shown in, as frame indices 0..3 (C1..C4).
 *
 * This is the device's copy of packages/media/src/sequence.ts, and it must
 * give the same answer: the baked WebP a Roll shows and the picture moving on
 * the camera's own panel are the same photograph, and two orders would make
 * them two. The rules are taken from there rather than re-invented:
 *
 *   - BOUNCE is out and back with neither end repeated - `0 1 2 3 2 1`, length
 *     2n-2. Repeating an end (`0 1 2 3 3 2 1 0`) stalls the swing for two
 *     frame periods at each turn, and the D4's parallax reads as a head
 *     movement; a head that pauses at both extremes looks mechanical.
 *   - CONTINUOUS is one pass, repeating. The snap back from the far frame to
 *     the near one IS the effect.
 *   - SWEEP is the same order as CONTINUOUS. The two differ in whether
 *     playback repeats, not in which frames are shown - which is why the
 *     repeat is a separate output and not a shape in the array.
 *   - `rtl` mirrors the frame POSITIONS (p -> n-1-p) rather than reversing the
 *     array. For the one-way modes the two are the same. For a bounce they are
 *     not: mirroring gives `3 2 1 0 1 2`, which starts the swing at the far
 *     camera and keeps its shape, while reversing gives `1 2 3 2 1 0` - the
 *     same cyclic loop entered half way through a swing, so the frame it
 *     rests on is a middle rather than an end.
 *
 * `present` is a bit mask of the frames that actually decoded, bit i for
 * C(i+1). It is not `frameCount`: a partial capture with three frames may be
 * missing any one of the four, and META records only how many were stored.
 * The frames that are there are wiggled as an n-frame wiggle in camera order,
 * so a capture missing C2 swings C1 -> C3 -> C4 -> C3 rather than holding a
 * gap. That is a shorter swing, which is what it is - the parallax that was
 * not photographed cannot be shown.
 *
 * Returns the length written, or 0 when nothing can be played - no frames
 * present, or `cap` smaller than the order needs. 0 means REFUSE, and the
 * caller shows the still. A single present frame returns 1, which is also a
 * still: the caller treats a length below 2 as nothing to play.
 *
 * `repeats` may be NULL; it is false only for SWEEP.
 */
int pure_wiggle_sequence(pure_wiggle_loop_t loop, bool rtl, unsigned present, uint8_t *seq,
                         int cap, bool *repeats);

/** Milliseconds one frame is held, from `wiggle.fps`. Clamped to 5..15 fps
 * rather than rejected, for the same reason media's clampWiggleFps() clamps:
 * the number comes from a slider or a stored preference, and one a little out
 * of range is a stale client, not a reason to refuse to play. */
int pure_wiggle_period_ms(int fps);

/* ------------------------------------------------------------------ */
/* Wigglegram alignment geometry                                       */
/* ------------------------------------------------------------------ */

/**
 * A port of packages/media/src/alignment.ts - the calibration geometry, as
 * numbers with no pixels in them.
 *
 * The panel plays the four frames straight off the card, at the four physical
 * camera positions ~19 mm apart, so the subject lurches between them. The
 * WORKER that bakes the WebP and MP4 a Roll guest sees does not: it moves each
 * frame by that camera's stored x/y/rotation correction and crops to the
 * overlap they all still cover, so the subject sits still and only the parallax
 * moves. Those two have to be the SAME photograph, so the geometry lives in one
 * place the TS side and this side both mirror rather than each inventing it.
 *
 * This module is the numbers only. Applying them is a PPA source crop + block
 * offset in thumb.c, exactly the engine the thumbnail scaler already uses.
 *
 * Where the offsets come from is the caller's job, and the rule is strict: the
 * capture's own META.JSON if it recorded a `calibration` block, else the live
 * device calibration, else - which is every capture this firmware has written,
 * because it records neither - all zeros, and then every function here is a
 * clean no-op. Never a guessed offset (types.ts, MEDIA_INFO `meta.calibration`).
 */

/** The sensor width the stored x/y offsets are measured against
 * (packages/media/src/alignment.ts SENSOR_BASE_W). */
#define PURE_ALIGN_SENSOR_BASE_W 1600

/** One camera's correction, in sensor pixels at the 1600-wide base; `rot` in
 * degrees. `double` because a scaled offset is fractional (-6 px at a 0.5 scale
 * is -3, but 7 px at 0.375 is 2.625) and the crop rounds it deliberately. */
typedef struct {
  double x;
  double y;
  double rot;
} pure_cam_offset_t;

/* The largest move a stored offset may claim. No lens mount is off by more
 * than the sensor is wide or turned past 45 degrees; a value beyond that, or
 * one that is not a number, comes from a damaged or hand-edited document. */
#define PURE_ALIGN_MAX_SHIFT_PX 4096.0
#define PURE_ALIGN_MAX_ROT_DEG 45.0

/** True when x, y and rot are numbers inside the limits above. The reader of
 * a stored calibration refuses the block on false; the plan below clamps
 * regardless, so it ends on any input. */
bool pure_cam_offset_ok(const pure_cam_offset_t *o);

/** A rectangle in source pixels. */
typedef struct {
  int x;
  int y;
  int w;
  int h;
} pure_crop_t;

/** One frame's move, in source pixels at whatever resolution the plan was asked
 * for: translate by (dx, dy), rotate `rot_deg` about the centre. */
typedef struct {
  double dx;
  double dy;
  double rot_deg;
} pure_frame_xform_t;

/** True when any of the `n` offsets moves a frame at all. False is the answer on
 * every capture today, and it is what lets the caller take the untouched
 * #160 path rather than a crop of the whole frame. */
bool pure_align_has_offset(const pure_cam_offset_t *offsets, int n);

/**
 * The common crop, in source pixels, that every moved frame still covers.
 * Mirrors computeOverlapCrop(): inset each side by the largest offset on that
 * axis (scaled), plus a rotation slack of sin(maxRot) x half-diagonal, plus a
 * 2 px pad; floor to an even size no smaller than 16, centred.
 *
 * `scale` is the source width over PURE_ALIGN_SENSOR_BASE_W - the same number
 * the TS side passes - because the offsets are stored at the sensor base and
 * the crop is wanted at the source's real resolution.
 */
pure_crop_t pure_align_overlap_crop(int w, int h, const pure_cam_offset_t *offsets, int n,
                                    double scale);

/**
 * The whole plan at one source resolution, mirroring alignmentPlan(): scale the
 * stored offsets into per-frame (dx, dy) at this resolution, pass rotation
 * through unscaled, and return the crop those moves leave. `out` receives `n`
 * transforms in offset order and may be NULL to ask for the crop alone.
 *
 * Computed against the ACTUAL decoded frame size at apply time, not a nominal
 * one, so the crop is inside the pixels that really exist - a frame stored at a
 * size other than the look's configured resolution still crops correctly.
 */
pure_crop_t pure_align_plan(int src_w, int src_h, const pure_cam_offset_t *offsets, int n,
                            pure_frame_xform_t *out);

/* ------------------------------------------------------------------ */
/* Translation match (#230)                                            */
/* ------------------------------------------------------------------ */

/*
 * Where one luma plane best matches another, by sum of absolute differences.
 * The arithmetic under both the body's one-time calibration (calibrate.h)
 * and the per-photograph measurement the player takes before a wigglegram
 * plays. Here, with no ESP-IDF in it, so the host tests can feed it planes
 * with a known shift and read the answer.
 *
 * The lenses sit in a row, so the parallax that IS the photograph is
 * horizontal; any vertical difference between two frames is the mount, and
 * the reference this camera is judged against holds it under a pixel. The
 * search measures both axes the same way and the caller corrects both.
 */

typedef struct {
  /** The window of `a` to match on: [x0, x1) x [y0, y1). The middle of the
   *  frame, or a face's; the edges of lenses 19 mm apart see different
   *  things. */
  int x0;
  int y0;
  int x1;
  int y1;
  /** Read every `step`th pixel on both axes, 1 or 2. */
  int step;
  /** How far from the guess the sweep reaches, px. */
  int range;
  /** The sweep's stride; then +-(coarse - 1) around its best. */
  int coarse;
  /** Where to look first: a calibration, scaled. Zero when there is none. */
  int guess_dx;
  int guess_dy;
} pure_match_params_t;

typedef struct {
  /** `b` sampled at (x + dx, y + dy) matches `a` at (x, y). A parabola
   *  through the three best positions on each axis gives the fraction. */
  double dx;
  double dy;
  /** How far the best stood out from the coarse sweep's mean, 0..1. A room
   *  gives 0.3 and up; a wall or a lens cap gives nothing to stand out from
   *  and a position that is noise with a number on it. */
  double conf;
} pure_match_t;

/**
 * Search `b` against `a`, both `w` x `h` 8-bit luma. The exposure difference
 * between the two (independent auto-exposure on every lens) is taken out
 * first as the difference of the window means; it is not a misalignment.
 * False on a plane too small or a window that leaves it, and `out` is zero.
 */
bool pure_match_search(const uint8_t *a, const uint8_t *b, int w, int h,
                       const pure_match_params_t *p, pure_match_t *out);

/* ------------------------------------------------------------------ */
/* Sync-edge attribution (#165)                                        */
/* ------------------------------------------------------------------ */

/**
 * Whether a node's CAPTURE reply can be attributed to THIS shutter's SYNC_OUT
 * pulse. By generation, never by timestamp proximity: the node counts accepted
 * rising edges since its boot and reports the count with every reply, and the
 * P4 knows how many pulses it has fired since that node last answered. The
 * node's counter must have advanced by exactly that many - `expected`.
 *
 * `expected` is 1 for a camera that answered the previous shutter and n for a
 * camera that was offline or silent for n-1 shutters in between: it still saw
 * those pulses, it just had no reply to book them against. Requiring a bare +1
 * called four such frames stale in the 2026-09-03 baseline when nothing was
 * wrong with the wire (#165 edge audit).
 *
 * The edge must also precede the command (a negative sync_to_cmd_us is a pulse
 * that arrived after the command was already being acted on) and precede it
 * recently - PURE_SYNC_EDGE_WINDOW_US - or it is an old pulse the node is
 * still reporting.
 *
 *   PURE_SYNC_NONE              no edge reported (older node, no sync wire)
 *   PURE_SYNC_OK                counter +1, edge in window: this shutter's edge
 *   PURE_SYNC_UNVERIFIED        edge in window but the P4 has no previous count
 *                               for this node (first reply since P4 boot, or
 *                               after a node reboot re-based the count)
 *   PURE_SYNC_STALE_GENERATION  the counter did not move by `expected`, or the
 *                               edge is too old or after the command: not a
 *                               measurement of this shutter's pulse
 *
 * A bench averages OK only. UNVERIFIED is real data with an unproven
 * generation; STALE_GENERATION is a wiring or pulse fault to report.
 */
typedef enum {
  PURE_SYNC_NONE = 0,
  PURE_SYNC_OK = 1,
  PURE_SYNC_UNVERIFIED = 2,
  PURE_SYNC_STALE_GENERATION = 3,
} pure_sync_class_t;

/** Oldest an edge may be, relative to the node acting on the command, and still
 * be this shutter's: dispatch is ~1-3 ms, a probe ahead of the command on the
 * same channel up to 300 ms, a sensor apply a few hundred more. Two seconds. */
#define PURE_SYNC_EDGE_WINDOW_US 2000000LL

int pure_sync_classify(uint32_t last_seq, uint32_t seq, uint32_t expected, bool has_edge,
                       int64_t sync_to_cmd_us);

/** "none" | "ok" | "unverified" | "stale-generation". */
const char *pure_sync_class_name(int cls);

/* ------------------------------------------------------------------ */
/* Lens cover, read from what the cameras see                          */
/* ------------------------------------------------------------------ */

/*
 * The field body's lens cover sits 0.2 mm in front of four opaque cells, so
 * with it closed every camera sees the same nothing and with it open every
 * camera sees the room. That is a usable signal without the Hall switch the
 * shell is drilled for - and it is only usable if it is read carefully, which
 * is what this state machine is for.
 *
 * Three rules, and each exists because the naive version is wrong:
 *
 *   - ALL the cameras that answered must agree. One dark camera is a thumb, a
 *     dead node, or a sensor that failed to probe. Four dark together is the
 *     cover.
 *   - There is a band between dark and lit where nobody has an opinion. A
 *     single threshold makes the state chatter at dusk, and this state puts
 *     the camera to sleep.
 *   - A candidate has to HOLD before it wins, and closing holds longer than
 *     opening. Sleeping by mistake costs the shot; waking by mistake costs a
 *     little battery.
 *
 * What it cannot tell you: a dark room reads exactly like a closed cover. That
 * failure is benign - if all four lenses see nothing there is nothing to
 * photograph - but it is the reason this drives idle behaviour and not, say,
 * a shutter interlock.
 */
#define PURE_LID_CAMS 4

/*
 * Luminance thresholds, 0..255 on the decoded mean.
 *
 * MEASURE_REQUIRED. These are placeholders until somebody sits at the bench
 * with the cover on and the cover off and reads the numbers off the log; they
 * cannot be derived, because the node runs auto-exposure and a covered sensor
 * does not produce zero, it produces amplified noise, and how much depends on
 * the part. Until they are measured the watcher runs in observe-only mode.
 */
#define PURE_LID_DARK 10 /* at or below: this camera sees nothing */
#define PURE_LID_LIT 40  /* at or above: this camera sees the room */

/** Fewest cameras that must answer before any decision is made. Three, so one
 * dead node does not freeze the signal, and so no decision ever rests on a
 * single sensor. */
#define PURE_LID_MIN_CAMS 3

/** How long a candidate must hold. Closing is slower on purpose: it is the
 * direction that costs a photograph if it fires by mistake. */
#define PURE_LID_CLOSE_MS 1500u
#define PURE_LID_OPEN_MS 300u

typedef enum {
  PURE_LID_UNKNOWN = 0, /* no agreement, too few cameras, or nothing seen yet */
  PURE_LID_OPEN = 1,
  PURE_LID_CLOSED = 2,
} pure_lid_state_t;

typedef struct {
  int state;         /* pure_lid_state_t, the settled answer */
  int candidate;     /* what the last sample argued for */
  uint32_t held_ms;  /* how long the candidate has argued it */
  int answered;      /* cameras that gave a reading last sample */
  int agreed;        /* how many of those were on the candidate's side */
} pure_lid_t;

/**
 * Fold one round of readings into the state.
 *
 * `means` is one mean luminance per camera, 0..255, or NEGATIVE for a camera
 * that did not answer. `dt_ms` is the time since the previous call.
 *
 * Returns the settled state, which changes only when a candidate has held for
 * its dwell. Zeroing the struct is a valid starting point.
 */
int pure_lid_update(pure_lid_t *st, const int *means, int n, uint32_t dt_ms);

/** "unknown" | "open" | "closed". */
const char *pure_lid_state_name(int state);

/* ------------------------------------------------------------------ */
/* The drawn dim on SHOOT                                              */
/* ------------------------------------------------------------------ */

/*
 * The dim is a scrim the UI draws. The backlight is a GPIO with no PWM, so
 * the dim saves no current; on SHOOT it only costs the finder its contrast
 * while someone waits for the moment. There it arrives this long before the
 * sleep, as the warning that the sleep is coming.
 */
#define PURE_SHOOT_DIM_LEAD_S 10

/**
 * Whether SHOOT draws the dim scrim after `idle_s` seconds idle, with
 * `body.autoDimS` = `dim_s` and `body.sleepS` = `sleep_s`.
 *
 * True from max(dim_s, sleep_s - PURE_SHOOT_DIM_LEAD_S). Never with sleep off
 * (sleep_s <= 0): nothing is coming to warn about. Never with dim off
 * (dim_s <= 0). power.c still reports the DIM stage at dim_s; only the drawing
 * waits.
 */
bool pure_shoot_dim_due(uint32_t idle_s, int dim_s, int sleep_s);

/* ------------------------------------------------------------------ */
/* Touch: what is a tap                                                */
/* ------------------------------------------------------------------ */

/*
 * A press held longer than this is not a tap: a resting thumb, a water bead
 * or a sleeve. It is released with nothing fired, the way a drift is. 2.5 s,
 * not less: a slow, deliberate press from an older hand runs to 2 s and must
 * still fire.
 */
#define PURE_TAP_MAX_MS 2500

typedef enum {
  PURE_TAP_OPEN = 0, /* still a tap: it fires on the lift */
  PURE_TAP_DRIFTED,  /* travelled further than the drift radius */
  PURE_TAP_HELD,     /* down longer than PURE_TAP_MAX_MS */
} pure_tap_t;

/**
 * Whether a contact on a control is still a tap: `dx`, `dy` from where it
 * landed, in px, against `drift_px`, and `held_ms` since it landed. Drift is
 * judged first. Both limits are exclusive: exactly `drift_px` away, or
 * exactly PURE_TAP_MAX_MS down, is still a tap.
 */
pure_tap_t pure_tap_check(int dx, int dy, int drift_px, int64_t held_ms);

/*
 * A horizontal swipe on PHOTO's well steps the photograph (#247). Judged once,
 * on the lift, from where the contact landed to where it was last seen: at
 * least PURE_SWIPE_TRAVEL_PX across, and under PURE_SWIPE_OFF_AXIS_PX up or
 * down. 120 px is 14 mm on this glass, past any tap's rock; 60 px keeps a
 * diagonal drag from reading as a step.
 */
#define PURE_SWIPE_TRAVEL_PX 120
#define PURE_SWIPE_OFF_AXIS_PX 60

/**
 * Which way a contact swiped: -1 when it travelled left, +1 right, 0 when it
 * is not a swipe. `dx`, `dy` in px from where it landed. The travel limit is
 * inclusive (exactly `travel_px` swipes); the off-axis limit is exclusive
 * (exactly `off_axis_px` does not).
 */
int pure_swipe_dir(int dx, int dy, int travel_px, int off_axis_px);

/* ------------------------------------------------------------------ */
/* Touch: what is activity                                             */
/* ------------------------------------------------------------------ */

/*
 * A contact that stays within PURE_STILL_CONTACT_PX of where it last moved
 * for PURE_STILL_CONTACT_S stops counting as activity until it moves or
 * lifts. A water bead, a sleeve or a pocket must not hold the panel awake.
 * Panel px: the GT911 reports in the panel's native space, the same scale
 * both ways.
 */
#define PURE_STILL_CONTACT_S 10
#define PURE_STILL_CONTACT_PX 40
/* Where a resting contact is someone framing (SHOOT) it counts this long
 * before it stops, so a camera left on SHOOT in a pocket still dims and
 * sleeps: two minutes of a thumb that has not moved 40 px is not framing. */
#define PURE_REST_CONTACT_S 120

typedef enum {
  PURE_CONTACT_UP = 0,     /* nothing on the glass */
  PURE_CONTACT_ACTIVE,     /* a finger working the screen: counts as activity */
  PURE_CONTACT_STILL,      /* a resting contact: does not count */
  PURE_CONTACT_WENT_STILL, /* the sample it stopped counting; log it, once */
} pure_contact_t;

typedef struct {
  int64_t since_us; /* when the contact last moved past PURE_STILL_CONTACT_PX */
  uint16_t x, y;    /* where, panel px */
  bool down;
  bool still; /* already reported PURE_CONTACT_WENT_STILL */
} pure_still_t;

/**
 * Fold one touch poll into the still-contact state. `down` with the point at
 * (`x`, `y`), at `now_us`. `rest_counts` is true where a resting contact is
 * someone at work (SHOOT, framing): it then counts for PURE_REST_CONTACT_S
 * instead of PURE_STILL_CONTACT_S, and the clock still runs, so leaving SHOOT
 * under a thumb that has rested 10 s stops it counting on the next poll. Zeroing the struct is a valid starting point; a NULL state
 * counts every contact, as the camera did before the rule.
 */
pure_contact_t pure_still_step(pure_still_t *st, bool down, uint16_t x, uint16_t y, int64_t now_us,
                               bool rest_counts);

/*
 * An update session no chunk has reached for this long is abandoned: the host
 * crashed, the cable came out, or Studio was closed mid-update (#242). Before
 * this only an explicit FW_ABORT ended a session, and an open session refuses
 * the shutter. 60 s is far past one 8 KB chunk on USB (milliseconds) and past
 * a node chunk (8 KB at 921600 baud is under 0.1 s per hop).
 */
#define PURE_FW_IDLE_MS 60000

/** True when an open session has had no chunk for PURE_FW_IDLE_MS. `last_us`
 * is when the session opened or last took a chunk. A clock that reads earlier
 * than `last_us` is not idle. */
bool pure_fw_session_idle(bool open, int64_t last_us, int64_t now_us);

/** Whole percent of an image received, 0..100, rounded down: 100 only when
 * every byte is in. 0 for an empty image. */
int pure_fw_percent(uint32_t received, uint32_t size);

/*
 * Maintenance ends on its own this long after the last ENTER_MAINTENANCE or
 * FW_* command (#242). Studio closed mid-update must not leave a body that
 * refuses the shutter until someone power-cycles it. 600 s covers the
 * longest quiet stretch of a real update: a node's 95 s give-up after FW_END,
 * with the host polling FW_STATUS (which refreshes it) the whole time.
 */
#define PURE_MAINT_HOLD_MS 600000

/** The deadline for maintenance entered or refreshed at `now_us`. */
int64_t pure_maint_deadline(int64_t now_us);

/** True when maintenance is held and `now_us` has reached its deadline. */
bool pure_maint_expired(bool active, int64_t deadline_us, int64_t now_us);

/*
 * REBOOT and FACTORY_RESET are refused BUSY while a photograph is between its
 * trigger and its META.JSON, but only for this long after the stage was
 * entered. Each node has 4 s and the card write a few seconds, so a stage
 * older than 30 s is a hang, and refusing forever left a power cycle as the
 * only way out.
 */
#define PURE_RESTART_STAGE_HOLD_MS 30000

/**
 * True when a restart must be refused for the capture: `capturing` is a
 * TRIGGERING/READING/WRITING stage entered at `stage_us`. `force` (REBOOT
 * {"force":true}) never refuses. A stage time in the future counts as fresh.
 */
bool pure_restart_refused(bool capturing, int64_t stage_us, int64_t now_us, bool force);

/** Why a restart is refused, most specific first. */
typedef enum {
  PURE_RESTART_OK = 0,
  PURE_RESTART_UPDATE,  /* an update session is open, or its restart is pending */
  PURE_RESTART_MAINT,   /* the body is in maintenance for an update */
  PURE_RESTART_CAPTURE, /* a photograph is between its trigger and META.JSON */
} pure_restart_gate_t;

/**
 * The one restart rule, for REBOOT, FACTORY_RESET and the glass
 * (restart_gate in fw_update.c). `force` lifts the capture refusal only: a
 * hung capture has no other way out, while an update ends with FW_ABORT or
 * its 60 s idle and maintenance with EXIT_MAINTENANCE or its 600 s hold.
 */
pure_restart_gate_t pure_restart_gate(bool capturing, int64_t stage_us, int64_t now_us,
                                      bool updating, bool maint, bool force);

/* ------------------------------------------------------------------ */
/* The screen over KDP (#246)                                          */
/* ------------------------------------------------------------------ */

/*
 * GET_SCREEN reads one render of the screen out of the canvas a page at a
 * time. The host names the render by `shot`, the canvas generation the render
 * left behind (gfx_canvas_gen()); a page is answered only while the canvas
 * still holds that generation. 3072 bytes a page keeps every reply under the
 * 3.5 KB the USB link carries without a stall (a 4 KiB frame timed out on the
 * bench), and makes a 800x480 RGB565 screen exactly 250 pages.
 */
#define PURE_SCREEN_CHUNK_MAX 3072

typedef enum {
  PURE_SCREEN_PAGE_OK = 0,
  PURE_SCREEN_PAGE_STALE, /* no render, or the canvas was drawn again after it */
  PURE_SCREEN_PAGE_RANGE, /* offset outside 0..total */
} pure_screen_page_t;

/**
 * The bytes of render `shot` a page request gets.
 *
 * `held` is the canvas generation now, 0 before the first render; `shot` 0
 * names no render. `length` <= 0 asks for a full page. On PURE_SCREEN_PAGE_OK,
 * `*start` and `*len` say what to send: `len` is short at the end of the
 * render and 0 at exactly `total`, which is how the host knows it has the
 * whole picture and that the canvas did not change while it read it.
 */
pure_screen_page_t pure_screen_page(uint32_t shot, uint32_t held, uint32_t total, int64_t offset,
                                    int64_t length, uint32_t *start, uint32_t *len);

/** A finger's longest hold a host may ask UI_TAP for, and its default. */
#define PURE_SCREEN_TAP_HOLD_MIN_MS 20
#define PURE_SCREEN_TAP_HOLD_MAX_MS 4000
#define PURE_SCREEN_TAP_HOLD_MS 80

/**
 * True when a UI_TAP asks for a point on the logical w x h screen and a hold
 * a finger could make. The values arrive as JSON numbers: a fraction, a
 * negative, NaN or anything past the edge is refused, not rounded.
 */
bool pure_screen_tap_ok(double x, double y, double hold_ms, int w, int h);

/* ------------------------------------------------------------------ */
/* Running-image confirmation                                          */
/* ------------------------------------------------------------------ */

/* A new P4 image is confirmed (rollback cancelled) this long after boot at
 * the earliest, unless a host has said HELLO first. */
#define PURE_FW_CONFIRM_MS 45000

/**
 * True when the running image has shown enough to cancel rollback. Asked from
 * the KDP server's loop, so that task being alive is the caller's own proof.
 * `hello`: a host HELLO was answered. Otherwise PURE_FW_CONFIRM_MS of uptime
 * and at least one frame on the panel; a body whose panel never came up
 * (`display_up` false) confirms on uptime alone, or it would roll back for ever.
 */
bool pure_fw_confirm_due(int64_t uptime_ms, bool hello, bool display_up, uint32_t frames);

/* ------------------------------------------------------------------ */
/* Camera bank idle cut                                                */
/* ------------------------------------------------------------------ */

/* The shortest idle time the camera bank is cut after. A shorter one cuts
 * the rail between two frames of the same sitting. */
#define PURE_CAM_IDLE_MIN_S 30

/** body.camIdleTimeoutS as power.c uses it: 0 or less is "never" and stays 0,
 *  anything else is at least PURE_CAM_IDLE_MIN_S. */
int pure_cam_idle_s(int configured);

/* ------------------------------------------------------------------ */
/* Boot orphan sweep                                                   */
/* ------------------------------------------------------------------ */

/* What a stat() or fopen() proved about a file. Only ENOENT proves absence:
 * EIO, ENOMEM or a card that stopped answering prove nothing. */
typedef enum {
  PURE_FILE_PRESENT = 0,
  PURE_FILE_ABSENT,
  PURE_FILE_UNKNOWN,
} pure_file_state_t;

/** `ok`: the call succeeded. `err`: errno when it did not. */
pure_file_state_t pure_file_state(bool ok, int err);

typedef enum {
  PURE_META_TMP_ABSENT = 0, /* ENOENT */
  PURE_META_TMP_WHOLE,      /* read in full and parses as a JSON object */
  PURE_META_TMP_TORN,       /* read in full and does not: an interrupted write */
  PURE_META_TMP_UNKNOWN,    /* could not be opened, read or judged */
} pure_meta_tmp_t;

typedef enum {
  PURE_SWEEP_KEEP = 0, /* META.JSON is there: a finished capture */
  PURE_SWEEP_RESTORE,  /* rename the whole META.TMP to META.JSON */
  PURE_SWEEP_REMOVE,   /* provably no document: an interrupted capture */
  PURE_SWEEP_STOP,     /* nothing proved: leave the folder, end the sweep */
} pure_sweep_act_t;

/**
 * What the boot sweep does with one capture folder. It removes only when
 * META.JSON is proved absent and META.TMP is proved absent or torn; anything
 * it could not read stops the sweep with the folder untouched.
 */
pure_sweep_act_t pure_sweep_decide(pure_file_state_t meta_json, pure_meta_tmp_t meta_tmp);

/* ------------------------------------------------------------------ */
/* API origin                                                          */
/* ------------------------------------------------------------------ */

/** Room for any origin of a valid API base: the base plus a written-out port. */
#define PURE_API_ORIGIN_MAX (PURE_API_BASE_MAX + 8)

/**
 * The origin of an API base as `scheme://host:port`: host in lower case, the
 * default port (443, 80) written out, leading zeros dropped. False when `base`
 * fails pure_api_base_ok(), its port is not 1..65535, or `out` is too small.
 * The device token is bound to this string (roll_http.h).
 */
bool pure_api_origin(const char *base, char *out, size_t cap);

/** True when both are valid API bases with the same origin. */
bool pure_api_same_origin(const char *a, const char *b);

/**
 * Whether a token just issued is kept. `issued` is the origin the register
 * request was built from, `now` the origin of the base in effect when the
 * reply is stored (NULL or "" when there is none); both in pure_api_origin
 * form. Kept only when they are the same non-empty string: a base that moved
 * while the request was in flight must not inherit the token.
 */
bool pure_api_origin_keeps(const char *issued, const char *now);

#endif
