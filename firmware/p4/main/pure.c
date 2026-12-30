#include "pure.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Capture                                                             */
/* ------------------------------------------------------------------ */

int pure_quality_to_sensor(int percent) {
  if (percent <= 0) return 0; /* "not specified" - let the node keep its own */
  if (percent > 100) percent = 100;
  const int q = 20 - ((percent - 60) * 15) / 35;
  if (q < 5) return 5;
  if (q > 40) return 40;
  return q;
}

void pure_frame_quality(bool sensor_owns, int applied_quality, int mode_quality,
                        int *cap_quality, int *record_quality) {
  int carry = 0;   /* what NL_CMD_CAPTURE sends */
  int record = 0;  /* what the register holds at exposure */

  if (sensor_owns && applied_quality > 0) {
    /* NL_CMD_SENSOR wrote it and still owns it: the CAPTURE must not carry a
     * quality, or it would overwrite the look's value an instant before the
     * exposure. What is recorded is what the node said it accepted. */
    record = applied_quality;
  } else if (mode_quality > 0) {
    /* Nothing stands in the register that we know of, so the CAPTURE carries
     * the mode default and the node writes it. Recorded after the node's own
     * clamp, because the clamp is what lands in the sensor. */
    carry = mode_quality;
    record = mode_quality;
    if (record < PURE_SENSOR_QUALITY_MIN) record = PURE_SENSOR_QUALITY_MIN;
    if (record > PURE_SENSOR_QUALITY_MAX) record = PURE_SENSOR_QUALITY_MAX;
  }
  /* Both zero: no quality was ever established for this camera. Say nothing.
   * A capture still happens - the sensor keeps whatever its driver left. */

  if (cap_quality != NULL) *cap_quality = carry;
  if (record_quality != NULL) *record_quality = record;
}

bool pure_lens_hot(bool was_hot, int temp_c, int line) {
  if (line <= 0) return false;
  if (temp_c >= line) return true;
  if (temp_c <= line - PURE_LENS_COOL_BY) return false;
  return was_hot;
}

int pure_heat_count(unsigned mask) {
  int n = 0;
  for (int i = 0; i < 4; i++)
    if (mask & (1u << i)) n++;
  return n;
}

bool pure_heat_rest_due(unsigned hot_mask) {
  return pure_heat_count(hot_mask) >= PURE_HEAT_REST_LENSES;
}

pure_heat_verdict_t pure_heat_check(const int temps[4], unsigned known, int line, int waited_s) {
  if (line <= 0) return PURE_HEAT_COOL;
  if ((known & 0xFu) != 0xFu && waited_s < PURE_HEAT_CHECK_S) return PURE_HEAT_WAIT;
  for (int i = 0; i < 4; i++)
    if ((known & (1u << i)) && temps[i] > line - PURE_LENS_COOL_BY) return PURE_HEAT_STILL_HOT;
  return PURE_HEAT_COOL;
}

int pure_lens_hot_line(bool has, double v) {
  if (!has || v != v) return PURE_LENS_HOT_C;
  if (v <= 0) return 0;
  if (v < PURE_LENS_HOT_MIN_C) return PURE_LENS_HOT_MIN_C;
  if (v > PURE_LENS_HOT_MAX_C) return PURE_LENS_HOT_MAX_C;
  return (int)v;
}

int pure_ev_to_ae_level(double ev) {
  /* NaN first, and without math.h: isnan() would drag libm into a test binary
   * the Makefile links without -lm, and every comparison below is false for a
   * NaN anyway, so it would fall through the clamps to the cast. */
  if (ev != ev) return 0;
  /* The clamps come BEFORE the cast, which is what makes the cast safe: a
   * look document can carry 1e300, and converting that to int is undefined
   * behaviour, not a large number. Both bounds are inclusive because a
   * half-step rounds away from zero - exactly -1.5 is -2. */
  if (ev >= 1.5) return 2;
  if (ev <= -1.5) return -2;
  /* Round half away from zero on a value now known to be within +/-1.5, so
   * the addition cannot leave the int range. */
  return (int)(ev + (ev >= 0.0 ? 0.5 : -0.5));
}

int pure_gain_to_ceiling(const char *gain) {
  if (gain == NULL) return 0;
  if (strcmp(gain, "low") == 0) return 4;
  if (strcmp(gain, "high") == 0) return 32;
  /* "auto" and anything unrecognised both mean "send no gainCeiling". They
   * are deliberately the same answer: a slot carrying a word this firmware
   * does not know must leave the AGC alone rather than pick a number for it. */
  return 0;
}

bool pure_parse_resolution(const char *s, uint32_t *width, uint32_t *height) {
  if (s == NULL) return false;
  const uint32_t MAX_DIM = 4096;

  uint32_t w = 0, h = 0;
  size_t i = 0;
  int digits = 0;
  for (; s[i] >= '0' && s[i] <= '9'; i++, digits++) {
    w = w * 10u + (uint32_t)(s[i] - '0');
    if (w > MAX_DIM) return false;
  }
  if (digits == 0 || s[i] != 'x') return false;
  i++;

  digits = 0;
  for (; s[i] >= '0' && s[i] <= '9'; i++, digits++) {
    h = h * 10u + (uint32_t)(s[i] - '0');
    if (h > MAX_DIM) return false;
  }
  /* Trailing characters mean we did not understand the whole string. */
  if (digits == 0 || s[i] != '\0') return false;
  if (w == 0 || h == 0) return false;

  if (width != NULL) *width = w;
  if (height != NULL) *height = h;
  return true;
}

/* ------------------------------------------------------------------ */
/* Storage                                                             */
/* ------------------------------------------------------------------ */

uint64_t pure_capture_reserve_bytes(int frames, uint32_t width, uint32_t height) {
  if (frames < 1) frames = 1;
  if (frames > 4) frames = 4;
  if (width == 0 || height == 0) {
    width = 2048;
    height = 1536;
  }
  const uint64_t per_frame = ((uint64_t)width * height) / 2u; /* 0.5 bpp bound */
  return per_frame * (uint64_t)frames + PURE_RESERVE_THUMB_BYTES + PURE_RESERVE_META_BYTES +
         PURE_RESERVE_MARGIN_BYTES;
}

bool pure_is_capture_dirname(const char *name) {
  if (name == NULL) return false;
  size_t n = 0;
  while (name[n] != '\0') {
    if (n > 36) return false; /* longer than a UUID; stop early */
    n++;
  }
  if (n != 36) return false;
  for (int i = 0; i < 36; i++) {
    const char c = name[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (c != '-') return false;
      continue;
    }
    const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!hex) return false;
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* Thumbnails                                                          */
/* ------------------------------------------------------------------ */

int pure_fill_sixteenths(int crop_w, int crop_h, int tile_w, int tile_h, int *block_w,
                         int *block_h) {
  if (crop_w <= 0 || crop_h <= 0 || tile_w <= 0 || tile_h <= 0) return 0;
  const int nw = (tile_w * 16 + crop_w - 1) / crop_w;
  const int nh = (tile_h * 16 + crop_h - 1) / crop_h;
  const int n = nw > nh ? nw : nh;
  if (n < 1 || n > 255) return 0;
  int w = (tile_w * 16 + n - 1) / n, h = (tile_h * 16 + n - 1) / n;
  if (w > crop_w) w = crop_w;
  if (h > crop_h) h = crop_h;
  while (w > 1 && (w * n) / 16 > tile_w) w--;
  while (h > 1 && (h * n) / 16 > tile_h) h--;
  if (block_w != NULL) *block_w = w;
  if (block_h != NULL) *block_h = h;
  return n;
}

int pure_scale_sixteenths(uint32_t w, uint32_t h, uint32_t box_w, uint32_t box_h) {
  if (w == 0u || h == 0u || box_w == 0u || box_h == 0u) return 0;
  const uint32_t by_w = (box_w * 16u) / w;
  const uint32_t by_h = (box_h * 16u) / h;
  uint32_t n = by_w < by_h ? by_w : by_h;
  /* Below 1/16 the picture cannot be made to fit at all. Returning 1 here -
   * which this did - hands back a ratio whose output is LARGER than the
   * destination, and the PPA then writes outside the tile it was given. The
   * host test caught it: 1600 wide at 1/16 is 100 px into a 96 px box.
   *
   * No caller is currently reducing by more than 16x (UXGA into 320x240 is
   * 2.5x, into a 208x156 gallery tile is 7.7x), so nothing overflows today.
   * That is luck, not a guarantee, and the next box size someone picks is
   * where the luck runs out. 0 means "cannot fit" and both callers already
   * treat a zero output size as a refusal. */
  if (n < 1u) return 0;
  if (n > 16u) n = 16u;
  return (int)n;
}

/* ------------------------------------------------------------------ */
/* Clock                                                              */
/* ------------------------------------------------------------------ */

bool pure_epoch_plausible(int64_t epoch_ms) {
  return epoch_ms >= PURE_EPOCH_MS_MIN && epoch_ms <= PURE_EPOCH_MS_MAX;
}

int pure_clamp_utc_offset_min(int offset_min) {
  if (offset_min < -840 || offset_min > 840) return 0;
  return offset_min;
}

pure_clock_action_t pure_clock_restore_action(bool have_saved, int64_t saved_ms,
                                             int64_t system_now_ms) {
  const bool saved_ok = have_saved && pure_epoch_plausible(saved_ms);
  const bool system_ok = pure_epoch_plausible(system_now_ms);

  if (saved_ok && system_ok) {
    /* Both are real times, so take the later one. Equal counts as keep: there
     * is nothing to gain from a settimeofday() that changes nothing. */
    return saved_ms > system_now_ms ? PURE_CLOCK_RESTORE_SAVED : PURE_CLOCK_KEEP_SYSTEM;
  }
  if (saved_ok) return PURE_CLOCK_RESTORE_SAVED;
  if (system_ok) return PURE_CLOCK_KEEP_SYSTEM;
  return PURE_CLOCK_UNSET;
}

/* a stands before b: joined more recently, or the lower slot on a tie. */
static bool wifi_saved_before(const int64_t *last, int a, int b) {
  return last[a] > last[b] || (last[a] == last[b] && a < b);
}

int pure_wifi_next_saved(const int64_t *last_connected_ms, const bool *auto_join, size_t n,
                         int current) {
  if (last_connected_ms == NULL || auto_join == NULL) return -1;
  if (current >= (int)n) current = -1;
  int first = -1;
  int after = -1;
  for (int i = 0; i < (int)n; i++) {
    if (!auto_join[i]) continue;
    if (first < 0 || wifi_saved_before(last_connected_ms, i, first)) first = i;
    if (current < 0 || i == current) continue;
    if (!wifi_saved_before(last_connected_ms, current, i)) continue;
    if (after < 0 || wifi_saved_before(last_connected_ms, i, after)) after = i;
  }
  return after >= 0 ? after : first;
}

pure_clock_adopt_t pure_clock_adopt_action(int current_rank, int64_t current_ms,
                                           int incoming_rank, int64_t incoming_ms) {
  if (!pure_epoch_plausible(incoming_ms)) return PURE_CLOCK_REJECT_IMPLAUSIBLE;
  if (incoming_rank < current_rank) return PURE_CLOCK_REJECT_RANK;
  if (incoming_rank > current_rank) {
    /* A better source is allowed to move the clock backwards. Refusing here
     * would leave a unit that once had a wrong time permanently unable to be
     * corrected, which is worse than one backwards step. */
    return PURE_CLOCK_ADOPT;
  }
  if (incoming_rank == PURE_CLOCK_RANK_HOST) {
    /* A host at the same rank is a person typing a time in, which is what
     * SET_TIME has always been and what the bench uses to fix a clock that is
     * wrong the other way. The backwards guard is for automatic sources. */
    return PURE_CLOCK_ADOPT;
  }
  if (incoming_ms < current_ms) return PURE_CLOCK_REJECT_BACKWARDS;
  return PURE_CLOCK_ADOPT;
}

/*
 * Days-from-civil / civil-from-days, after Howard Hinnant's public-domain
 * chrono algorithms. Used instead of gmtime_r so the device and the host test
 * run identical arithmetic with no libc or timezone involvement — a formatter
 * that agreed with the test only because both called the same libc would be
 * testing libc.
 *
 * Era-based: shifts the year so March is month 1, which makes the leap day the
 * last day of the year and removes every special case from the month-length
 * table.
 */
static void civil_from_days(int64_t z, int *y_out, unsigned *m_out, unsigned *d_out) {
  z += 719468; /* shift epoch from 1970-01-01 to 0000-03-01 */
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);                    /* 0..146096 */
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; /* 0..399 */
  const int64_t y = (int64_t)yoe + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);         /* 0..365 */
  const unsigned mp = (5 * doy + 2) / 153;                              /* 0..11 */
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;                      /* 1..31 */
  const unsigned m = mp < 10 ? mp + 3 : mp - 9;                         /* 1..12 */

  *y_out = (int)(y + (m <= 2 ? 1 : 0));
  *m_out = m;
  *d_out = d;
}

void pure_format_iso8601(int64_t epoch_ms, int offset_min, char *out, size_t cap) {
  if (out == NULL || cap == 0) return;

  const int64_t local_ms = epoch_ms + (int64_t)offset_min * 60000;
  /* Floor division, so instants before the epoch still land on the right day
   * rather than rounding toward zero into the wrong one. */
  int64_t secs = local_ms / 1000;
  if (local_ms % 1000 != 0 && local_ms < 0) secs -= 1;

  int64_t days = secs / 86400;
  int64_t rem = secs % 86400;
  if (rem < 0) {
    rem += 86400;
    days -= 1;
  }

  int year = 0;
  unsigned month = 0, day = 0;
  civil_from_days(days, &year, &month, &day);

  const unsigned hh = (unsigned)(rem / 3600);
  const unsigned mm = (unsigned)((rem % 3600) / 60);
  const unsigned ss = (unsigned)(rem % 60);

  const int off = offset_min;
  const int abs_off = off < 0 ? -off : off;
  snprintf(out, cap, "%04d-%02u-%02uT%02u:%02u:%02u%c%02d:%02d", year, month, day, hh, mm, ss,
           off < 0 ? '-' : '+', abs_off / 60, abs_off % 60);
}

/* ------------------------------------------------------------------ */
/* Wi-Fi credentials                                                  */
/* ------------------------------------------------------------------ */

bool pure_wifi_ssid_valid(const char *ssid) {
  if (ssid == NULL) return false;
  size_t n = strlen(ssid);
  if (n == 0 || n > PURE_SSID_MAX) return false;
  for (size_t i = 0; i < n; i++) {
    const unsigned char c = (unsigned char)ssid[i];
    /* Reject C0 controls and DEL. Everything above 0x7f is left alone: an AP
     * named in UTF-8 is an AP the camera has to be able to join, and this
     * value is also an NVS key suffix, so rewriting it would save a network
     * that can never match the scan result it came from. */
    if (c < 0x20 || c == 0x7f) return false;
  }
  return true;
}

bool pure_wifi_passphrase_ok(const char *passphrase, bool is_open, bool keeps_stored) {
  const size_t n = passphrase == NULL ? 0 : strlen(passphrase);

  if (is_open) {
    /* An open network takes no passphrase. Accepting one and then not using
     * it would store a secret the radio never presents, which is worse than
     * refusing: it reads on the display as a protected network. */
    return n == 0;
  }

  /* The keep-what-is-stored case, checked BEFORE the length rule. Reversing
   * these two makes editing a saved network's autoJoin impossible, because
   * the host has only ever been given the mask. */
  if (n == 0) return keeps_stored;

  return n >= PURE_WPA_PASSPHRASE_MIN && n <= PURE_WPA_PASSPHRASE_MAX;
}

bool pure_api_base_ok(const char *url) {
  if (url == NULL) return false;
  const char *host;
  if (strncmp(url, "https://", 8) == 0) {
    host = url + 8;
  } else if (strncmp(url, "http://", 7) == 0) {
    host = url + 7;
  } else {
    return false;
  }
  if (*host == '\0') return false;
  size_t n = 0;
  for (const char *c = url; *c != '\0'; c++) {
    if (++n > PURE_API_BASE_MAX) return false;
    if ((unsigned char)*c <= 0x20 || (unsigned char)*c >= 0x7f) return false;
    if (*c == '@' || *c == '?' || *c == '#') return false;
  }
  /* Nothing after host[:port]: no path, no trailing slash. */
  for (const char *c = host; *c != '\0'; c++) {
    if (*c == '/') return false;
  }
  /* A port, if present, is digits only. */
  const char *colon = strchr(host, ':');
  if (colon != NULL) {
    if (colon == host || colon[1] == '\0') return false;
    for (const char *c = colon + 1; *c != '\0'; c++) {
      if (*c < '0' || *c > '9') return false;
    }
  }
  return true;
}


ui_health_report_t ui_health_step(ui_health_t *h, bool present_due, bool frames_advanced,
                                  bool input_latched) {
  if (h == NULL) return UI_HEALTH_QUIET;

  if (input_latched) {
    /* Saturating: at one tick a second this is 18 hours, and a wrap would let
     * a permanently stuck latch look briefly un-stuck. */
    if (h->latch_ticks < UINT16_MAX) h->latch_ticks++;
  } else {
    h->latch_ticks = 0;
  }

  /* The cause before the symptom - see the header note. */
  if (!h->latch_stuck && h->latch_ticks >= PURE_UI_LATCH_TICKS) {
    h->latch_stuck = true;
    return UI_HEALTH_LATCH_STUCK;
  }
  if (h->latch_stuck && h->latch_ticks == 0) {
    h->latch_stuck = false;
    return UI_HEALTH_LATCH_CLEARED;
  }

  if (!h->stalled) {
    if (present_due && !frames_advanced) {
      h->stalled = true;
      return UI_HEALTH_STALLED;
    }
    return UI_HEALTH_QUIET;
  }

  /* Two ways out, and they are not the same news. A frame arriving means the
   * compositor recovered. Work draining without one means the screen stopped
   * needing a frame it never drew - the episode is over and something was
   * dropped - and saying "presenting again" there would be a fresh lie of
   * exactly the kind this function exists to remove. */
  if (frames_advanced) {
    h->stalled = false;
    return UI_HEALTH_PRESENTING;
  }
  if (!present_due) {
    h->stalled = false;
    return UI_HEALTH_STALL_ENDED;
  }
  return UI_HEALTH_QUIET;
}

const char *capture_unavailable_reason(bool card_mounted, bool any_camera_ready) {
  /* capture_fire()'s own order. The first blocking fact is the useful one. */
  if (!card_mounted) return "No card to write the capture to";
  if (!any_camera_ready) return "No camera node answered";
  return NULL;
}

/* ------------------------------------------------------------------ */
/* Wigglegram playback                                                 */
/* ------------------------------------------------------------------ */

pure_wiggle_loop_t pure_wiggle_loop(const char *word) {
  if (word == NULL) return PURE_WIGGLE_BOUNCE;
  if (strcmp(word, "continuous") == 0) return PURE_WIGGLE_CONTINUOUS;
  if (strcmp(word, "sweep") == 0) return PURE_WIGGLE_SWEEP;
  /* Including "bounce" itself, and including anything this firmware has never
   * heard of. See the header: an envelope that has been through a host this
   * camera does not know still gets a wiggle. */
  return PURE_WIGGLE_BOUNCE;
}

bool pure_wiggle_direction_rtl(const char *word) {
  return word != NULL && strcmp(word, "rtl") == 0;
}

int pure_wiggle_sequence(pure_wiggle_loop_t loop, bool rtl, unsigned present, uint8_t *seq,
                         int cap, bool *repeats) {
  if (repeats != NULL) *repeats = loop != PURE_WIGGLE_SWEEP;

  /* The present frames in camera order. `have[p]` is the frame index at
   * position p, so everything below reasons in positions and only the final
   * write turns a position back into a frame - which is what makes the
   * missing-frame case fall out rather than needing its own arm. */
  uint8_t have[PURE_WIGGLE_FRAMES_MAX];
  int n = 0;
  for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
    if (present & (1u << i)) have[n++] = (uint8_t)i;
  }
  if (n == 0 || seq == NULL || cap <= 0) return 0;

  const int len = (loop == PURE_WIGGLE_BOUNCE && n > 2) ? 2 * n - 2 : n;
  /* Refuse rather than truncate. A short order is not a shorter wiggle, it is
   * a swing that stops somewhere arbitrary and jumps back, and the caller's
   * still is a better picture than that. */
  if (len > cap) return 0;

  int k = 0;
  for (int p = 0; p < n; p++) seq[k++] = have[rtl ? n - 1 - p : p];
  if (loop == PURE_WIGGLE_BOUNCE) {
    /* The way back, ends excluded. Empty at one and two frames, which is why
     * the length above collapses to n there: the interior of a two-frame
     * bounce is empty and out-and-back is just the two frames, which still
     * loops correctly. */
    for (int p = n - 2; p > 0; p--) seq[k++] = have[rtl ? n - 1 - p : p];
  }
  return k;
}

int pure_wiggle_period_ms(int fps) {
  if (fps <= 0) fps = PURE_WIGGLE_FPS_DEFAULT;
  if (fps < PURE_WIGGLE_FPS_MIN) fps = PURE_WIGGLE_FPS_MIN;
  if (fps > PURE_WIGGLE_FPS_MAX) fps = PURE_WIGGLE_FPS_MAX;
  return 1000 / fps;
}

/* ------------------------------------------------------------------ */
/* Wigglegram alignment geometry                                       */
/* ------------------------------------------------------------------ */

/* sin and sqrt without math.h, because this file links on the host without
 * libm (see pure_format_iso8601's note - same rule). Accuracy only has to be
 * good enough for a crop inset that is then ceil()'d to a whole pixel, and the
 * rotation term is zero on every capture this firmware writes. Kept local so
 * the crop the panel computes and the crop the worker computes agree to the
 * pixel for the offsets a real calibration produces (a degree or two); the
 * worker's Math.sin and this Taylor series diverge only past the tens of
 * degrees no lens mount reaches. */
static double align_sqrt(double v) {
  if (v <= 0.0) return 0.0;
  double g = v > 1.0 ? v : 1.0; /* a seed at or above the root, so Newton descends */
  for (int i = 0; i < 40; i++) g = 0.5 * (g + v / g);
  return g;
}

static double align_sin(double rad) {
  /* Range-reduce into -PI..PI so the series stays accurate; the input is a
   * small positive angle in practice, but the absurd-offset guard test feeds
   * 45 degrees and the reduction costs nothing. */
  const double TWO_PI = 6.283185307179586;
  const double PI = 3.141592653589793;
  /* The reduction below takes one turn off per pass: an angle of 1e30 or
   * infinity never gets there, and NaN is no angle. The caller bounds what it
   * passes; this is what keeps the loops finite if one does not. */
  if (!(rad >= -TWO_PI && rad <= TWO_PI)) return 0.0;
  while (rad > PI) rad -= TWO_PI;
  while (rad < -PI) rad += TWO_PI;
  const double x2 = rad * rad;
  /* Taylor to x^9: within 1e-6 across the whole reduced range. */
  return rad * (1.0 - x2 / 6.0 * (1.0 - x2 / 20.0 * (1.0 - x2 / 42.0 * (1.0 - x2 / 72.0))));
}

static double align_abs(double v) { return v < 0.0 ? -v : v; }

static int align_ceil_i(double v) {
  int i = (int)v;
  return ((double)i < v) ? i + 1 : i;
}

static int align_floor_i(double v) {
  int i = (int)v;
  return ((double)i > v) ? i - 1 : i;
}

/* NaN fails both comparisons, so the question is asked as "inside". */
static bool align_within(double v, double lim) { return v >= -lim && v <= lim; }

bool pure_cam_offset_ok(const pure_cam_offset_t *o) {
  return o != NULL && align_within(o->x, PURE_ALIGN_MAX_SHIFT_PX) &&
         align_within(o->y, PURE_ALIGN_MAX_SHIFT_PX) &&
         align_within(o->rot, PURE_ALIGN_MAX_ROT_DEG);
}

/* What the plan uses for a value the reader should have refused: NaN is no
 * move, anything else stops at the limit. Every result is later cast to int,
 * and a double outside int's range converts to nothing defined. */
static double align_bound(double v, double lim) {
  if (v != v) return 0.0;
  return v > lim ? lim : (v < -lim ? -lim : v);
}

bool pure_align_has_offset(const pure_cam_offset_t *offsets, int n) {
  if (offsets == NULL) return false;
  for (int i = 0; i < n; i++) {
    if (offsets[i].x != 0.0 || offsets[i].y != 0.0 || offsets[i].rot != 0.0) return true;
  }
  return false;
}

pure_crop_t pure_align_overlap_crop(int w, int h, const pure_cam_offset_t *offsets, int n,
                                    double scale) {
  double max_x = 0.0, max_y = 0.0, max_rot = 0.0;
  for (int i = 0; offsets != NULL && i < n; i++) {
    const double ax = align_abs(align_bound(offsets[i].x, PURE_ALIGN_MAX_SHIFT_PX)) * scale;
    const double ay = align_abs(align_bound(offsets[i].y, PURE_ALIGN_MAX_SHIFT_PX)) * scale;
    const double ar = align_abs(align_bound(offsets[i].rot, PURE_ALIGN_MAX_ROT_DEG));
    if (ax > max_x) max_x = ax;
    if (ay > max_y) max_y = ay;
    if (ar > max_rot) max_rot = ar;
  }
  /* Rotation sweeps corners by ~sin(rot) x half-diagonal. */
  const double half_diag = align_sqrt((double)w * w + (double)h * h) / 2.0;
  const double slack = align_sin(max_rot * 3.141592653589793 / 180.0) * half_diag;
  const int inset_x = align_ceil_i(max_x + slack) + 2;
  const int inset_y = align_ceil_i(max_y + slack) + 2;
  int cw = w - 2 * inset_x;
  int ch = h - 2 * inset_y;
  if (cw < 16) cw = 16;
  if (ch < 16) ch = 16;
  cw &= ~1;
  ch &= ~1;
  pure_crop_t crop = {align_floor_i((double)(w - cw) / 2.0), align_floor_i((double)(h - ch) / 2.0),
                      cw, ch};
  return crop;
}

pure_crop_t pure_align_plan(int src_w, int src_h, const pure_cam_offset_t *offsets, int n,
                            pure_frame_xform_t *out) {
  const double scale = (double)src_w / (double)PURE_ALIGN_SENSOR_BASE_W;
  if (out != NULL) {
    for (int i = 0; i < n; i++) {
      if (offsets == NULL) {
        out[i].dx = out[i].dy = out[i].rot_deg = 0.0;
        continue;
      }
      out[i].dx = align_bound(offsets[i].x, PURE_ALIGN_MAX_SHIFT_PX) * scale;
      out[i].dy = align_bound(offsets[i].y, PURE_ALIGN_MAX_SHIFT_PX) * scale;
      out[i].rot_deg = align_bound(offsets[i].rot, PURE_ALIGN_MAX_ROT_DEG);
    }
  }
  return pure_align_overlap_crop(src_w, src_h, offsets, n, scale);
}

/* ------------------------------------------------------------------ */
/* Translation match (#230)                                            */
/* ------------------------------------------------------------------ */

/* Mean absolute difference of `a` and `b` shifted by (dx, dy) over the
 * window, `bias` taken off `a` first. The window is clipped to where the
 * shifted `b` exists; -1 when that leaves under 8 px on a side. */
static double match_mad(const uint8_t *a, const uint8_t *b, int w, int h,
                        const pure_match_params_t *p, int dx, int dy, int bias) {
  int x0 = p->x0, y0 = p->y0, x1 = p->x1, y1 = p->y1;
  if (x0 + dx < 0) x0 = -dx;
  if (y0 + dy < 0) y0 = -dy;
  if (x1 + dx > w) x1 = w - dx;
  if (y1 + dy > h) y1 = h - dy;
  if (x1 - x0 < 8 || y1 - y0 < 8) return -1.0;
  uint32_t sum = 0, n = 0;
  for (int y = y0; y < y1; y += p->step) {
    const uint8_t *ra = a + y * w;
    const uint8_t *rb = b + (y + dy) * w + dx;
    for (int x = x0; x < x1; x += p->step) {
      const int d = (int)ra[x] - bias - (int)rb[x];
      sum += (uint32_t)(d < 0 ? -d : d);
      n++;
    }
  }
  return n > 0 ? (double)sum / (double)n : -1.0;
}

/* The mean of the window, read the way match_mad reads it. */
static int match_mean(const uint8_t *px, int w, const pure_match_params_t *p) {
  uint32_t sum = 0, n = 0;
  for (int y = p->y0; y < p->y1; y += p->step)
    for (int x = p->x0; x < p->x1; x += p->step) {
      sum += px[y * w + x];
      n++;
    }
  return n > 0 ? (int)((sum + n / 2) / n) : 0;
}

/* The vertex of the parabola through (-1, lo), (0, mid), (1, hi), clamped to
 * +-0.5; 0 when the three do not make a trough. */
static double match_vertex(double lo, double mid, double hi) {
  if (lo < 0.0 || hi < 0.0) return 0.0;
  const double den = lo - 2.0 * mid + hi;
  if (den <= 0.0) return 0.0;
  double f = 0.5 * (lo - hi) / den;
  if (f > 0.5) f = 0.5;
  if (f < -0.5) f = -0.5;
  return f;
}

bool pure_match_search(const uint8_t *a, const uint8_t *b, int w, int h,
                       const pure_match_params_t *p, pure_match_t *out) {
  if (out != NULL) out->dx = out->dy = out->conf = 0.0;
  if (a == NULL || b == NULL || p == NULL || out == NULL) return false;
  if (w < 16 || h < 16 || p->step < 1 || p->coarse < 1 || p->range < 1) return false;
  if (p->x0 < 0 || p->y0 < 0 || p->x1 > w || p->y1 > h || p->x1 - p->x0 < 8 ||
      p->y1 - p->y0 < 8) {
    return false;
  }
  /* A guess or a reach beyond the plane is nothing to sweep: every position
   * would leave it, and the sums below are sized for positions inside it. */
  if (p->range > w || p->range > h || p->guess_dx > w || p->guess_dx < -w || p->guess_dy > h ||
      p->guess_dy < -h) {
    return false;
  }
  const int bias = match_mean(a, w, p) - match_mean(b, w, p);

  /* The coarse sweep: the whole reach around the guess. */
  double best = -1.0, sum = 0.0;
  int bx = p->guess_dx, by = p->guess_dy, n = 0;
  for (int dy = p->guess_dy - p->range; dy <= p->guess_dy + p->range; dy += p->coarse)
    for (int dx = p->guess_dx - p->range; dx <= p->guess_dx + p->range; dx += p->coarse) {
      const double s = match_mad(a, b, w, h, p, dx, dy, bias);
      if (s < 0.0) continue;
      sum += s;
      n++;
      if (best < 0.0 || s < best) {
        best = s;
        bx = dx;
        by = dy;
      }
    }
  if (n == 0 || best < 0.0) return false;
  const double mean = sum / (double)n;
  out->conf = mean > 0.0 ? (mean - best) / mean : 0.0;

  /* Then every position around it that the stride skipped. */
  const int cx = bx, cy = by;
  for (int dy = cy - p->coarse + 1; dy <= cy + p->coarse - 1; dy++)
    for (int dx = cx - p->coarse + 1; dx <= cx + p->coarse - 1; dx++) {
      if (dx == cx && dy == cy) continue;
      const double s = match_mad(a, b, w, h, p, dx, dy, bias);
      if (s >= 0.0 && s < best) {
        best = s;
        bx = dx;
        by = dy;
      }
    }

  /* The fraction of a pixel, from the trough's shape on each axis. */
  const double fx = match_vertex(match_mad(a, b, w, h, p, bx - 1, by, bias), best,
                                 match_mad(a, b, w, h, p, bx + 1, by, bias));
  const double fy = match_vertex(match_mad(a, b, w, h, p, bx, by - 1, bias), best,
                                 match_mad(a, b, w, h, p, bx, by + 1, bias));
  out->dx = (double)bx + fx;
  out->dy = (double)by + fy;
  return true;
}

/* ------------------------------------------------------------------ */
/* JSON nesting depth                                                  */
/* ------------------------------------------------------------------ */

bool pure_json_depth_ok_n(const char *text, size_t len, int max_depth) {
  if (text == NULL || max_depth < 0) return false;
  int depth = 0;
  bool in_string = false;
  for (size_t i = 0; i < len && text[i] != '\0'; i++) {
    const char c = text[i];
    if (in_string) {
      if (c == '\\') {
        i++; /* the escaped character, whatever it is, is not a quote */
      } else if (c == '"') {
        in_string = false;
      }
      continue;
    }
    if (c == '"') {
      in_string = true;
    } else if (c == '{' || c == '[') {
      if (++depth > max_depth) return false;
    } else if (c == '}' || c == ']') {
      if (depth > 0) depth--;
    }
  }
  return true;
}

bool pure_json_depth_ok(const char *text, int max_depth) {
  if (text == NULL) return false;
  return pure_json_depth_ok_n(text, strlen(text), max_depth);
}

/* ------------------------------------------------------------------ */
/* Sync-edge attribution (#165)                                        */
/* ------------------------------------------------------------------ */

int pure_sync_classify(uint32_t last_seq, uint32_t seq, uint32_t expected, bool has_edge,
                       int64_t sync_to_cmd_us) {
  if (!has_edge || seq == 0) return PURE_SYNC_NONE;
  /* The edge must be before the command, and not by more than the window. */
  const bool in_window = sync_to_cmd_us >= 0 && sync_to_cmd_us <= PURE_SYNC_EDGE_WINDOW_US;
  if (!in_window) return PURE_SYNC_STALE_GENERATION;
  if (last_seq == 0 || expected == 0) return PURE_SYNC_UNVERIFIED; /* no baseline to hold it to */
  if (seq == last_seq + expected) return PURE_SYNC_OK;
  /* Counter went backwards (node rebooted, count re-based below ours) or moved
   * by the wrong amount - an edge this node counted that no pulse of ours
   * produced, or one it missed. Either way not provably this shutter's edge. */
  return PURE_SYNC_STALE_GENERATION;
}

const char *pure_sync_class_name(int cls) {
  switch (cls) {
    case PURE_SYNC_OK: return "ok";
    case PURE_SYNC_UNVERIFIED: return "unverified";
    case PURE_SYNC_STALE_GENERATION: return "stale-generation";
    default: return "none";
  }
}

/* ------------------------------------------------------------------ */
/* Lens cover                                                          */
/* ------------------------------------------------------------------ */

int pure_lid_update(pure_lid_t *st, const int *means, int n, uint32_t dt_ms) {
  if (st == NULL) return PURE_LID_UNKNOWN;
  if (means == NULL || n <= 0) {
    st->candidate = PURE_LID_UNKNOWN;
    st->held_ms = 0;
    st->answered = 0;
    st->agreed = 0;
    return st->state;
  }

  int answered = 0, dark = 0, lit = 0;
  for (int i = 0; i < n; i++) {
    if (means[i] < 0) continue; /* that camera did not answer */
    answered++;
    if (means[i] <= PURE_LID_DARK) {
      dark++;
    } else if (means[i] >= PURE_LID_LIT) {
      lit++;
    }
    /* Between the two thresholds a camera has no opinion, and because the
     * rules below want unanimity it withholds the whole decision. That is the
     * hysteresis: the state cannot chatter across one threshold. */
  }

  int candidate = PURE_LID_UNKNOWN;
  int agreed = 0;
  if (answered >= PURE_LID_MIN_CAMS) {
    if (dark == answered) {
      candidate = PURE_LID_CLOSED;
      agreed = dark;
    } else if (lit == answered) {
      candidate = PURE_LID_OPEN;
      agreed = lit;
    }
  }
  st->answered = answered;
  st->agreed = agreed;

  if (candidate == PURE_LID_UNKNOWN) {
    /* No opinion this round. Drop any part-built case rather than letting it
     * bridge a gap: evidence for "the cover just closed" has to be continuous
     * or it is not evidence of an event. */
    st->candidate = PURE_LID_UNKNOWN;
    st->held_ms = 0;
    return st->state;
  }

  if (candidate == st->state) {
    /* Already there. Nothing to prove, and held_ms cannot run away. */
    st->candidate = candidate;
    st->held_ms = 0;
    return st->state;
  }

  if (candidate != st->candidate) {
    st->candidate = candidate;
    st->held_ms = 0; /* first sample of a new case carries no elapsed time */
  } else {
    st->held_ms += dt_ms;
  }

  const uint32_t need = (candidate == PURE_LID_CLOSED) ? PURE_LID_CLOSE_MS : PURE_LID_OPEN_MS;
  if (st->held_ms >= need) {
    st->state = candidate;
    st->held_ms = 0;
  }
  return st->state;
}

const char *pure_lid_state_name(int state) {
  switch (state) {
    case PURE_LID_OPEN: return "open";
    case PURE_LID_CLOSED: return "closed";
    default: return "unknown";
  }
}

bool pure_shoot_dim_due(uint32_t idle_s, int dim_s, int sleep_s) {
  if (dim_s <= 0 || sleep_s <= 0) return false;
  int from = sleep_s - PURE_SHOOT_DIM_LEAD_S;
  if (from < dim_s) from = dim_s;
  return idle_s >= (uint32_t)from;
}

pure_tap_t pure_tap_check(int dx, int dy, int drift_px, int64_t held_ms) {
  if (dx * dx + dy * dy > drift_px * drift_px) return PURE_TAP_DRIFTED;
  if (held_ms > PURE_TAP_MAX_MS) return PURE_TAP_HELD;
  return PURE_TAP_OPEN;
}

int pure_swipe_dir(int dx, int dy, int travel_px, int off_axis_px) {
  if (dy <= -off_axis_px || dy >= off_axis_px) return 0;
  if (dx <= -travel_px) return -1;
  if (dx >= travel_px) return 1;
  return 0;
}

pure_contact_t pure_still_step(pure_still_t *st, bool down, uint16_t x, uint16_t y, int64_t now_us,
                               bool rest_counts) {
  if (st == NULL) return down ? PURE_CONTACT_ACTIVE : PURE_CONTACT_UP;
  if (!down) {
    memset(st, 0, sizeof *st);
    return PURE_CONTACT_UP;
  }
  /* Measured from where it last moved, not from the previous poll, so a
   * slow creep still adds up to a move. */
  const int dx = (int)x - (int)st->x, dy = (int)y - (int)st->y;
  if (!st->down || dx * dx + dy * dy > PURE_STILL_CONTACT_PX * PURE_STILL_CONTACT_PX) {
    st->down = true;
    st->x = x;
    st->y = y;
    st->since_us = now_us;
    st->still = false;
  }
  const int64_t limit_s = rest_counts ? PURE_REST_CONTACT_S : PURE_STILL_CONTACT_S;
  if (now_us - st->since_us < limit_s * 1000000) {
    return PURE_CONTACT_ACTIVE;
  }
  if (st->still) return PURE_CONTACT_STILL;
  st->still = true;
  return PURE_CONTACT_WENT_STILL;
}

bool pure_fw_session_idle(bool open, int64_t last_us, int64_t now_us) {
  if (!open || now_us < last_us) return false;
  return (now_us - last_us) / 1000 >= PURE_FW_IDLE_MS;
}

int pure_fw_percent(uint32_t received, uint32_t size) {
  if (size == 0) return 0;
  if (received >= size) return 100;
  return (int)(((uint64_t)received * 100u) / size);
}

int64_t pure_maint_deadline(int64_t now_us) { return now_us + (int64_t)PURE_MAINT_HOLD_MS * 1000; }

bool pure_maint_expired(bool active, int64_t deadline_us, int64_t now_us) {
  return active && now_us >= deadline_us;
}

bool pure_restart_refused(bool capturing, int64_t stage_us, int64_t now_us, bool force) {
  if (!capturing || force) return false;
  return now_us - stage_us < (int64_t)PURE_RESTART_STAGE_HOLD_MS * 1000;
}

pure_restart_gate_t pure_restart_gate(bool capturing, int64_t stage_us, int64_t now_us,
                                      bool updating, bool maint, bool force) {
  if (updating) return PURE_RESTART_UPDATE;
  if (maint) return PURE_RESTART_MAINT;
  if (pure_restart_refused(capturing, stage_us, now_us, force)) return PURE_RESTART_CAPTURE;
  return PURE_RESTART_OK;
}

pure_screen_page_t pure_screen_page(uint32_t shot, uint32_t held, uint32_t total, int64_t offset,
                                    int64_t length, uint32_t *start, uint32_t *len) {
  if (start != NULL) *start = 0;
  if (len != NULL) *len = 0;
  if (shot == 0 || held != shot) return PURE_SCREEN_PAGE_STALE;
  if (offset < 0 || offset > (int64_t)total) return PURE_SCREEN_PAGE_RANGE;
  int64_t n = length <= 0 || length > PURE_SCREEN_CHUNK_MAX ? PURE_SCREEN_CHUNK_MAX : length;
  if (n > (int64_t)total - offset) n = (int64_t)total - offset;
  if (start != NULL) *start = (uint32_t)offset;
  if (len != NULL) *len = (uint32_t)n;
  return PURE_SCREEN_PAGE_OK;
}

/* A whole number in [lo, hi]. `v == v` is false for NaN. */
static bool whole_in(double v, double lo, double hi) {
  return v == v && v >= lo && v <= hi && v == (double)(int64_t)v;
}

bool pure_screen_tap_ok(double x, double y, double hold_ms, int w, int h) {
  return whole_in(x, 0, (double)w - 1) && whole_in(y, 0, (double)h - 1) &&
         whole_in(hold_ms, PURE_SCREEN_TAP_HOLD_MIN_MS, PURE_SCREEN_TAP_HOLD_MAX_MS);
}

bool pure_fw_confirm_due(int64_t uptime_ms, bool hello, bool display_up, uint32_t frames) {
  if (hello) return true;
  if (uptime_ms < PURE_FW_CONFIRM_MS) return false;
  return !display_up || frames > 0;
}

int pure_cam_idle_s(int configured) {
  if (configured <= 0) return 0;
  return configured < PURE_CAM_IDLE_MIN_S ? PURE_CAM_IDLE_MIN_S : configured;
}

pure_file_state_t pure_file_state(bool ok, int err) {
  if (ok) return PURE_FILE_PRESENT;
  return err == ENOENT ? PURE_FILE_ABSENT : PURE_FILE_UNKNOWN;
}

pure_sweep_act_t pure_sweep_decide(pure_file_state_t meta_json, pure_meta_tmp_t meta_tmp) {
  if (meta_json == PURE_FILE_PRESENT) return PURE_SWEEP_KEEP;
  if (meta_json != PURE_FILE_ABSENT) return PURE_SWEEP_STOP;
  switch (meta_tmp) {
    case PURE_META_TMP_WHOLE: return PURE_SWEEP_RESTORE;
    case PURE_META_TMP_ABSENT:
    case PURE_META_TMP_TORN: return PURE_SWEEP_REMOVE;
    default: return PURE_SWEEP_STOP;
  }
}

bool pure_api_origin(const char *base, char *out, size_t cap) {
  if (out == NULL || cap == 0) return false;
  out[0] = '\0';
  if (!pure_api_base_ok(base)) return false;
  const bool tls = strncmp(base, "https://", 8) == 0;
  const char *host = base + (tls ? 8 : 7);
  const char *colon = strchr(host, ':');
  const size_t host_len = colon != NULL ? (size_t)(colon - host) : strlen(host);
  unsigned long port = tls ? 443 : 80;
  if (colon != NULL) {
    port = 0;
    for (const char *c = colon + 1; *c != '\0'; c++) {
      port = port * 10 + (unsigned long)(*c - '0');
      if (port > 65535) return false;
    }
    if (port == 0) return false;
  }
  const int head = snprintf(out, cap, "%s", tls ? "https://" : "http://");
  if (head < 0 || (size_t)head + host_len >= cap) {
    out[0] = '\0';
    return false;
  }
  for (size_t i = 0; i < host_len; i++) {
    const char c = host[i];
    out[head + i] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
  }
  const size_t at = (size_t)head + host_len;
  const int tail = snprintf(out + at, cap - at, ":%lu", port);
  if (tail < 0 || (size_t)tail >= cap - at) {
    out[0] = '\0';
    return false;
  }
  return true;
}

bool pure_api_same_origin(const char *a, const char *b) {
  char oa[PURE_API_ORIGIN_MAX], ob[PURE_API_ORIGIN_MAX];
  return pure_api_origin(a, oa, sizeof oa) && pure_api_origin(b, ob, sizeof ob) &&
         strcmp(oa, ob) == 0;
}

bool pure_api_origin_keeps(const char *issued, const char *now) {
  if (issued == NULL || now == NULL || issued[0] == '\0') return false;
  return strcmp(issued, now) == 0;
}
