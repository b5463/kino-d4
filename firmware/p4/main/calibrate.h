/**
 * Measuring the four cameras against each other, once, on the first
 * photograph.
 *
 * ui.c has carried this comment since the wigglegram player was written:
 *
 *     2. failing that, the live device calibration - and this body HAS none:
 *        nothing in the firmware stores per-camera offsets [...] so every
 *        capture on every card today reaches step 3.
 *
 * This is step 2. The four sensors sit about 19 mm apart on their own mounts,
 * and nothing puts them on a common optical axis to better than a few sensor
 * pixels of yaw and mounting slop. Played straight off the card the subject
 * lurches between frames; corrected, only the parallax moves - which is the
 * photograph this camera exists to take.
 *
 * ## It measures. It never guesses.
 *
 * pure.h's rule is absolute and it is the reason this file is arithmetic on
 * real pixels rather than a table of plausible numbers: a guessed correction
 * moves the subject to a place it never was, and it does it silently, on
 * every photograph, forever. So the offsets come out of the first capture's
 * own four frames by translation search, or they do not exist and the player
 * takes the untouched path it takes today.
 *
 * Rotation is not measured and is stored as zero. A translation search cannot
 * see it, and writing a number this code did not measure into a field that
 * says `rot` is the same failure as inventing the offsets.
 *
 * ## Why the first photograph
 *
 * Because it is the only moment the camera is guaranteed to be pointed at
 * something with structure in it, at a distance someone chose, with the
 * exposure they wanted. A calibration screen asking the user to point at a
 * flat lit wall is a screen most people will skip and some will do wrong; the
 * first frame they actually take is better data and costs them nothing.
 */
#ifndef KINO_CALIBRATE_H
#define KINO_CALIBRATE_H

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "config_store.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "faces.h"
#include "pure.h"
#include "thumb.h"

/* The working resolution. 320x240 is a 4:3 tile the JPEG scaler reaches in
 * whole sixteenths; a full search over it is milliseconds, and one working
 * pixel is five sensor pixels at the 1600-wide base the stored offsets are
 * measured against. The parabola under the search reads to a fraction of
 * that, which is under a pixel of the 600-wide frame the player shows. It
 * was 160x120, which is 2.5 sensor pixels a step and a display pixel coarse. */
#define CAL_W 320
#define CAL_H 240
#define CAL_SCALE (PURE_ALIGN_SENSOR_BASE_W / CAL_W) /* 5 */

/* How far a camera can be out, in working pixels (120 sensor pixels), and how
 * the search gets there: a stride-4 sweep of the whole reach, then +-3 around
 * the best of it. The full reach is 2401 positions per camera and the two-stage
 * is 217, for the same answer on any surface whose SAD is not pathological. */
#define CAL_RANGE 24
#define CAL_COARSE 4

/* The measurement is taken on the middle of the frame, unless a face was
 * found and the window is the face's. The edges of four cameras 19 mm apart
 * do not see the same scene at all, so matching there is matching on content
 * only one of them has. */
#define CAL_MARGIN_X (CAL_W / 5)
#define CAL_MARGIN_Y (CAL_H / 5)
/* Every second pixel on both axes: a quarter of the reads for a SAD surface
 * that is identical at this scale. */
#define CAL_STEP 2
/* Below this the match did not stand out from the sweep: a flat scene. */
#define CAL_MIN_CONF 0.10f

/* Faces are looked for on the aiming lens's frame at this size: the
 * detector's floor is a face of about 20 px, and a face across a room (the
 * reference reel's portraits are a thirtieth of the frame's height) is 27 px
 * here and under the floor at CAL_W. The window it gives is scaled down to
 * the working tiles. Studio does the same at 800 wide (wiggleMeasure.ts). */
#define CAL_FACE_W 480
#define CAL_FACE_H 360
/* Clusters under this did not stand out. On the reference reel the smallest
 * faces score 6 to 8 and a frame with no face in it scores nothing above 3. */
#define CAL_FACE_MIN_SCORE 5.0f
#define CAL_FACE_DETS 512
#define CAL_FACES_MAX 8

/** Read the stored calibration. False when the body has never been measured,
 *  and then `out` is all zeros and the caller must take the untouched path. */
static bool calib_load(pure_cam_offset_t *out) {
  for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) out[i] = (pure_cam_offset_t){0, 0, 0};
  if (!config_bool("body.calibration.done", false)) return false;
  for (int i = 0; i < 4 && i < PURE_WIGGLE_FRAMES_MAX; i++) {
    char kx[40], ky[40];
    snprintf(kx, sizeof kx, "body.calibration.cam%d.x", i + 1);
    snprintf(ky, sizeof ky, "body.calibration.cam%d.y", i + 1);
    out[i].x = config_int(kx, 0);
    out[i].y = config_int(ky, 0);
    out[i].rot = 0;
  }
  return true;
}

/** RGB565 to 8-bit luma, `n` pixels, into `y`. */
static void cal_luma(const uint16_t *px, uint8_t *y, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const uint16_t p = px[i];
    const int r = ((p >> 11) & 31) << 3, g = ((p >> 5) & 63) << 2, b = (p & 31) << 3;
    /* 2/4/1 rather than 601's weights: this is a matching surface, not a
     * picture, and the shift is one instruction. */
    y[i] = (uint8_t)((2 * r + 4 * g + b) >> 3);
  }
}

/* A prior's move in working pixels, as a whole number the sweep can centre
 * on. The prior is read off the card (a capture's META.JSON) or the config,
 * so it is checked, not trusted: not a number, or beyond the frame, and the
 * sweep centres on zero as it would with no prior at all. A double outside
 * int's range converts to nothing defined. */
static int cal_guess(double sensor_px) {
  const double g = -sensor_px / CAL_SCALE;
  if (!(g == g) || g > CAL_W || g < -CAL_W) return 0;
  return (int)(g >= 0 ? g + 0.5 : g - 0.5);
}

/* PSRAM, which is where a tile and its luma belong; the internal pool is the
 * scarce one on this part. */
static void *cal_alloc(size_t n) {
  void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p != NULL ? p : malloc(n);
}

/**
 * The window to match on: the faces' when the aiming lens's frame has one,
 * the middle otherwise. `tile` is a buffer of at least
 * THUMB_TILE_BYTES(CAL_FACE_W, CAL_FACE_H). True when a face set it.
 */
static bool cal_face_window(const char *path, const faces_cascade_t *faces, uint16_t *tile,
                            pure_match_params_t *p) {
  if (faces == NULL) return false;
  uint8_t *luma = cal_alloc((size_t)CAL_FACE_W * CAL_FACE_H);
  void *scratch = cal_alloc(faces_scratch_bytes(CAL_FACE_DETS));
  bool face = false;
  if (luma != NULL && scratch != NULL && thumb_load(path, tile, CAL_FACE_W, CAL_FACE_H, 0) == ESP_OK) {
    cal_luma(tile, luma, (size_t)CAL_FACE_W * CAL_FACE_H);
    faces_params_t fp = faces_params_default();
    fp.min_score = CAL_FACE_MIN_SCORE;
    faces_face_t found[CAL_FACES_MAX];
    const int n = faces_find(luma, CAL_FACE_W, CAL_FACE_H, faces, &fp, scratch,
                             faces_scratch_bytes(CAL_FACE_DETS), found, CAL_FACES_MAX);
    int x0, y0, x1, y1;
    if (n > 0 && faces_window(found, n, CAL_FACE_W, CAL_FACE_H, 0.6f, 0.4f, &x0, &y0, &x1, &y1)) {
      p->x0 = x0 * CAL_W / CAL_FACE_W;
      p->y0 = y0 * CAL_H / CAL_FACE_H;
      p->x1 = x1 * CAL_W / CAL_FACE_W;
      p->y1 = y1 * CAL_H / CAL_FACE_H;
      face = true;
    }
  }
  free(luma);
  free(scratch);
  return face;
}

/* The window round a pin: this much of each axis, centred on it and kept
 * inside the frame. Two fifths is a face and its shoulders at the reference
 * reel's distances, and on a background tap it is enough wall to match on. */
#define CAL_PIN_SPAN 0.4f

/**
 * The matching window round a pin at (`fx`, `fy`), fractions of the frame,
 * in the working plane's pixels: CAL_PIN_SPAN of each axis, centred on the
 * pin and slid inside the plane rather than cut. `win` is x0, y0, x1, y1.
 */
static void cal_pin_window(float fx, float fy, int w, int h, int *win) {
  const int ww = (int)((float)w * CAL_PIN_SPAN), wh = (int)((float)h * CAL_PIN_SPAN);
  int x0 = (int)((float)w * fx) - ww / 2, y0 = (int)((float)h * fy) - wh / 2;
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x0 + ww > w) x0 = w - ww;
  if (y0 + wh > h) y0 = h - wh;
  win[0] = x0;
  win[1] = y0;
  win[2] = x0 + ww;
  win[3] = y0 + wh;
}

/**
 * Measure one capture's frames.
 *
 * `dir` is the capture folder, `ref` the camera everything is measured
 * against - the one the user aims with, so the corrected photograph sits
 * where they framed it rather than halfway between two lenses. `prior` is
 * where to look first - the stored calibration, or the capture's own - and
 * NULL to sweep around zero. `faces` is the cascade to pin a face with, or
 * NULL for the middle of the frame. The search itself is pure_match_search()
 * (pure.c, host-tested): a coarse sweep, a refinement, a parabola for the
 * fraction, the exposure difference between two lenses taken out first.
 *
 * Returns how many cameras were measured against the reference, 0 when it
 * could not be done. A frame that will not decode is skipped and left at zero
 * rather than guessed; a body with one lens fitted measures nothing and stays
 * honestly uncalibrated. `decoded`, when given, gets bit i for every C(i+1)
 * that decoded, so a caller can tell "every frame measured" from "some did":
 * a wigglegram half measured and half calibrated puts the subject in two
 * places, and the player wants all or nothing. `pinned` says whether the
 * window was a face's.
 *
 * SIGN: the search finds the (dx, dy) at which frame i sampled at (x+dx,
 * y+dy) matches the reference at (x, y) - so frame i's content sits +dx to
 * the right of where the reference has it, and the correction that brings it
 * back is -dx. Stored at the 1600-wide sensor base, which is what
 * pure_align_plan() scales from.
 */
static int calib_measure(const char *dir, int ref, const pure_cam_offset_t *prior,
                         const faces_cascade_t *faces, const int *win, pure_cam_offset_t *out,
                         uint8_t *decoded, bool *pinned) {
  for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) out[i] = (pure_cam_offset_t){0, 0, 0};
  if (decoded != NULL) *decoded = 0;
  if (pinned != NULL) *pinned = false;
  if (dir == NULL || dir[0] == '\0') return 0;
  const int rc = ref & 3;

  /* 64-byte aligned, because thumb_load() hands this tile to the PPA as the
   * scale destination and the PPA is a DMA engine: a plain heap_caps_malloc
   * gave 4-byte alignment and every scale returned ESP_ERR_INVALID_ARG, so
   * the first photograph measured nothing on every body (#179). photo_open()
   * learned the same rule earlier; this is it applied where it was missed.
   * Sized for the face tile, the larger of the two it serves. */
  uint16_t *tile = heap_caps_aligned_calloc(64, 1, THUMB_TILE_BYTES(CAL_FACE_W, CAL_FACE_H),
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  uint8_t *luma[4] = {0};
  bool have[4] = {0};
  int n = 0;
  if (tile == NULL) return 0;

  pure_match_params_t p = {CAL_MARGIN_X, CAL_MARGIN_Y, CAL_W - CAL_MARGIN_X, CAL_H - CAL_MARGIN_Y,
                           CAL_STEP, CAL_RANGE, CAL_COARSE, 0, 0};
  char path[160];
  snprintf(path, sizeof path, "%s/C%d.JPG", dir, rc + 1);
  /* A pin someone chose outranks a face the cascade found: `win` is the
   * window the tap made (cal_pin_window), in the working plane's pixels. */
  bool face = false;
  if (win != NULL) {
    p.x0 = win[0];
    p.y0 = win[1];
    p.x1 = win[2];
    p.y1 = win[3];
  } else {
    face = cal_face_window(path, faces, tile, &p);
  }
  if (pinned != NULL) *pinned = face;

  for (int i = 0; i < 4; i++) {
    snprintf(path, sizeof path, "%s/C%d.JPG", dir, i + 1);
    if (thumb_load(path, tile, CAL_W, CAL_H, 0) != ESP_OK) continue;
    luma[i] = cal_alloc((size_t)CAL_W * CAL_H);
    if (luma[i] == NULL) continue;
    cal_luma(tile, luma[i], (size_t)CAL_W * CAL_H);
    have[i] = true;
    if (decoded != NULL) *decoded |= (uint8_t)(1u << i);
  }
  free(tile);

  if (!have[rc]) {
    /* The aiming lens did not decode. Everything is measured against it, so
     * there is nothing to measure against and the body stays uncalibrated
     * rather than calibrated to whichever lens happened to answer. */
    for (int i = 0; i < 4; i++) free(luma[i]);
    return 0;
  }
  for (int i = 0; i < 4; i++) {
    if (!have[i] || i == rc) continue;
    p.guess_dx = 0;
    p.guess_dy = 0;
    if (prior != NULL) {
      /* The prior is a correction at the sensor base; the search wants the
       * move it corrects, in working pixels, relative to the reference. */
      p.guess_dx = cal_guess(prior[i].x - prior[rc].x);
      p.guess_dy = cal_guess(prior[i].y - prior[rc].y);
    }
    pure_match_t m;
    if (!pure_match_search(luma[rc], luma[i], CAL_W, CAL_H, &p, &m)) continue;
    if (m.conf < CAL_MIN_CONF) {
      ESP_LOGW("calib", "cam%d: match confidence %.2f, scene too flat; not used", i + 1, m.conf);
      continue;
    }
    out[i].x = -m.dx * CAL_SCALE;
    out[i].y = -m.dy * CAL_SCALE;
    out[i].rot = 0;
    n++;
  }
  for (int i = 0; i < 4; i++) free(luma[i]);
  return n;
}

/**
 * Write it to the config, so the next boot has it.
 *
 * Built with cJSON_CreateObject/AddItemToObject only. The Add*ToObject
 * convenience wrappers are not in the host preview's cJSON shim, and a
 * calibration that cannot be rendered by the tool the screens are judged in
 * is a calibration nobody will look at.
 */
static esp_err_t calib_store(const pure_cam_offset_t *off, const char *from) {
  cJSON *root = cJSON_CreateObject();
  cJSON *body = cJSON_CreateObject();
  cJSON *cal = cJSON_CreateObject();
  if (root == NULL || body == NULL || cal == NULL) {
    cJSON_Delete(root);
    cJSON_Delete(body);
    cJSON_Delete(cal);
    return ESP_ERR_NO_MEM;
  }
  cJSON_AddItemToObject(cal, "done", cJSON_CreateBool(true));
  /* Which capture it came from. A calibration with no provenance cannot be
   * argued with later, and the first question about a bad one is always
   * "measured off what". */
  if (from != NULL && from[0]) cJSON_AddItemToObject(cal, "from", cJSON_CreateString(from));
  for (int i = 0; i < 4; i++) {
    char key[8];
    snprintf(key, sizeof key, "cam%d", i + 1);
    cJSON *c = cJSON_CreateObject();
    if (c == NULL) continue;
    cJSON_AddItemToObject(c, "x", cJSON_CreateNumber((int)off[i].x));
    cJSON_AddItemToObject(c, "y", cJSON_CreateNumber((int)off[i].y));
    cJSON_AddItemToObject(cal, key, c);
  }
  cJSON_AddItemToObject(body, "calibration", cal);
  cJSON_AddItemToObject(root, "body", body);
  const esp_err_t err = config_merge(root);
  cJSON_Delete(root);
  if (err != ESP_OK) return err;
  return config_save();
}

#endif /* KINO_CALIBRATE_H */
