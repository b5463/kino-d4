#include "camera.h"

#include <string.h>

#include "board_xiao_s3.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "node_photo_rules.h"

static const char *TAG = "camera";

static bool s_detected;
static uint16_t s_pid;
static char s_name[16];
static char s_max_res[16];

/* What the sensor is currently configured for, so a request that changes
 * nothing costs nothing. Seeded from camsensor_init's own config below. */
/* One number for the buffer count, so the drain below cannot drift from it.
 * Under GRAB_LATEST the driver's frame queue is CAMERA_FB_COUNT - 1 deep
 * (cam_hal.c: frame_buffer_queue_len = frame_cnt - 1), so one buffer is always
 * the one the DMA is filling. */
#define CAMERA_FB_COUNT 2
#define CAMERA_FB_QUEUE_DEPTH (CAMERA_FB_COUNT - 1)

/* What the framebuffers are cut for, and what the sensor sits at until the
 * first request changes it. The alloc size must be the larger of the two. */
#define CAMERA_ALLOC_FRAMESIZE FRAMESIZE_QXGA
#define CAMERA_DEFAULT_FRAMESIZE FRAMESIZE_UXGA

static framesize_t s_framesize;
static int s_preview_pll; /* camsensor_set_preview_pll(); 0 is the driver's clock */
static int s_quality;
static int s_shutter_max_ms; /* nph_shutter_lines(); 0 is the frame's limit */
static void exposure_cap_to_frame(sensor_t *s);

/* What NL_CMD_SENSOR has actually got into the sensor since this node booted.
 * Reported by the SENSOR reply and by NL_CMD_STATUS, and it is what the P4
 * writes into META.JSON - so nothing may be recorded here that a driver call
 * did not accept. Cleared by camsensor_init(): after a reset the sensor is at
 * whatever esp_camera_init() left, and the honest answer is "nothing applied"
 * rather than a set of numbers carried over from the previous boot. */
static camsensor_settings_t s_applied;

esp_err_t camsensor_init(void) {
  camera_config_t config = {
      .pin_pwdn = -1,
      .pin_reset = -1,
      .pin_xclk = BOARD_CAM_XCLK,
      .pin_sccb_sda = BOARD_CAM_SIOD,
      .pin_sccb_scl = BOARD_CAM_SIOC,
      .pin_d7 = BOARD_CAM_Y9,
      .pin_d6 = BOARD_CAM_Y8,
      .pin_d5 = BOARD_CAM_Y7,
      .pin_d4 = BOARD_CAM_Y6,
      .pin_d3 = BOARD_CAM_Y5,
      .pin_d2 = BOARD_CAM_Y4,
      .pin_d1 = BOARD_CAM_Y3,
      .pin_d0 = BOARD_CAM_Y2,
      .pin_vsync = BOARD_CAM_VSYNC,
      .pin_href = BOARD_CAM_HREF,
      .pin_pclk = BOARD_CAM_PCLK,
      .xclk_freq_hz = BOARD_CAM_XCLK_HZ,
      .ledc_timer = LEDC_TIMER_0,
      .ledc_channel = LEDC_CHANNEL_0,
      .pixel_format = PIXFORMAT_JPEG,
      /*
       * Init at the LARGEST size the node will ever be asked for, not at the
       * default one.
       *
       * esp_camera_init sizes the framebuffers once, here, and never again:
       * cam_hal.c under CONFIG_CAMERA_JPEG_MODE_FRAME_SIZE_AUTO takes
       * width*height/5. camsensor_set_resolution only calls set_framesize,
       * which writes sensor registers - the buffer keeps the size it was born
       * with. Initialising at UXGA gives 1600*1200/5 = 384000 B, and a
       * 2048x1536 JPEG that exceeds that overruns the DMA target: the driver
       * reports FB-OVF and fb_get returns NULL, so a QXGA capture fails on a
       * node that had been working at UXGA all session.
       *
       * Since #274 the size is not width*height/5 at all but a fixed 1 MiB
       * per buffer (CONFIG_CAMERA_JPEG_MODE_FRAME_SIZE, 2 MiB for the two, in
       * PSRAM on the 8 MB part): 629145 B was too small for 2048x1536 at the
       * photograph's quality in a dark scene. frame_size still has to be the
       * largest the node is asked for, because the DMA and the sensor are set
       * up from it; the drop to the configured default below is a register
       * write.
       */
      .frame_size = CAMERA_ALLOC_FRAMESIZE,
      .jpeg_quality = 12,
      /*
       * Two buffers and GRAB_LATEST, which is what esp32-camera documents for
       * streaming and what the viewfinder measurement demanded.
       *
       * With fb_count=1 and GRAB_WHEN_EMPTY the driver fills the one buffer
       * after each return and then stalls until the next fb_get. The P4's
       * preview pump free-runs against the sensor's frame clock, so a request
       * either caught a ready frame or waited a whole frame period, and the
       * bench log is bimodal on exactly that: cap was 10 ms or 62-75 ms with
       * nothing in between, making the frame interval alternate between about
       * 40 ms and 101 ms. Constant bytes, constant transfer, 2.5x jitter -
       * felt as stutter whenever the scene moved.
       *
       * With two buffers the driver captures continuously, so a request is
       * served from a frame already in hand. esp_camera.h calls GRAB_WHEN_EMPTY
       * "less resources but first 'fb_count' frames might be old"; GRAB_LATEST
       * takes the newest instead.
       *
       * The queue is one frame deep, not two. cam_hal.c sizes
       * frame_buffer_queue to fb_count - 1 under GRAB_LATEST, so with
       * fb_count=2 exactly one completed frame can be waiting while the DMA
       * fills the other buffer. While s_fb is held across readout that other
       * buffer is the only free one, so the driver has nowhere to put a second
       * frame and the queue cannot grow past one.
       *
       * This also bounds staleness for stills. HARDWARE_VALIDATION.md records
       * a frame handed back 134 s after it was exposed; the queue now holds at
       * most one frame, and camsensor_discard_queued still runs ahead of a
       * real shutter.
       */
      .fb_count = CAMERA_FB_COUNT,
      .fb_location = CAMERA_FB_IN_PSRAM,
      .grab_mode = CAMERA_GRAB_LATEST,
  };

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "sensor init failed: %s", esp_err_to_name(err));
    return err;
  }

  sensor_t *sensor = esp_camera_sensor_get();
  if (sensor == NULL) return ESP_FAIL;

  /* Seed the configured-state cache from what init actually applied, read back
   * off the sensor rather than copied out of the config. esp_camera_init
   * clamps frame_size down to the sensor's own maximum, so on a part whose
   * ceiling is below CAMERA_ALLOC_FRAMESIZE the config and the hardware
   * disagree - and the cache is what the change-only guards in
   * set_quality/set_resolution compare against, so a wrong seed turns a real
   * request into a silent no-op.
   *
   * Outside the info!=NULL block below on purpose: it has to be seeded whether
   * or not the PID is in the driver's table, because a zeroed s_framesize is
   * FRAMESIZE_96X96, a size the node never asks for. */
  s_framesize = sensor->status.framesize;
  s_quality = sensor->status.quality;

  /* Back to driver defaults: nothing has been applied on this boot. The JPEG
   * quality is the one exception and it is seeded from the read-back rather
   * than from the config literal above, for the same reason s_quality is -
   * esp_camera_init can clamp, and STATUS must report the sensor, not the
   * request. The other four have no honest seed: ov3660's status fields for
   * gainceiling and sharpness hold raw register contents, not the wire units
   * this struct is in, and converting one into the other would be an invented
   * number in a field the P4 stores in a photograph's metadata. */
  memset(&s_applied, 0, sizeof s_applied);
  s_applied.has_quality = true;
  s_applied.quality = s_quality;

  camera_sensor_info_t *info = esp_camera_sensor_get_info(&sensor->id);
  if (info != NULL) {
    strncpy(s_name, info->name, sizeof s_name - 1);
    s_pid = sensor->id.PID;
    s_detected = true;
    switch (info->max_size) {
      case FRAMESIZE_QSXGA: strcpy(s_max_res, "2592x1944"); break;
      case FRAMESIZE_QXGA: strcpy(s_max_res, "2048x1536"); break;
      case FRAMESIZE_UXGA: strcpy(s_max_res, "1600x1200"); break;
      default: s_max_res[0] = '\0'; break;
    }
    ESP_LOGI(TAG, "sensor detected: %s (PID 0x%04x)", s_name, sensor->id.PID);
  } else {
    /*
     * The sensor answered SCCB and esp_camera_init SUCCEEDED - so it is
     * present, initialised and streaming - but its PID is absent from
     * esp_camera_sensor_get_info's table, so the name, the maximum frame size
     * and the autofocus verdict are unknown.
     *
     * s_detected used to be left false here, and camsensor_detected() gates
     * handle_capture: a working camera answered every CAPTURE with
     * HARDWARE_ERROR "No sensor detected" because a lookup table did not know
     * its part number. Unknown is not absent. It is detected, with the three
     * unknown fields left unknown: s_name carries the PID so a bench line
     * names something real, s_max_res stays empty (HELLO reports null, and
     * the resolution the P4 asks for is validated by set_framesize either
     * way) and autofocus stays false, which is what an unknown sensor is
     * entitled to claim.
     */
    s_pid = sensor->id.PID;
    s_detected = true;
    snprintf(s_name, sizeof s_name, "pid-0x%04x", sensor->id.PID);
    s_max_res[0] = '\0';
    ESP_LOGW(TAG,
             "sensor PID 0x%04x not in the driver's table; reporting it as "
             "detected with name/maxSize/autofocus unknown",
             sensor->id.PID);
  }

  /*
   * What the sensor thinks its exposure loop is doing, once, at boot.
   *
   * Diagnostic for issue #156: every camera returned a near-black frame in a
   * well-lit room (measured mean luma 5.3/255 on a 1600x1200 still pulled off
   * the card), and this node has never configured auto-exposure at all - it
   * writes ae_level and gainceiling, which are trims ON TOP of a loop nobody
   * enables, and inherits whatever esp_camera_init left behind. The driver's
   * reset() loads sensor_default_regs and 0x3503 (AEC/AGC manual enable) is
   * not in that table, so AE is nominally automatic - which the black frames
   * contradict. Printing the sensor's own view is cheaper than reasoning
   * about which of the two is wrong.
   *
   * init_status() has just read these back off the part, so they are the
   * hardware's answer rather than a copy of a request. One line, at boot,
   * on a path that runs once.
   */
  ESP_LOGI(TAG,
           "AE at boot: aec=%u aec2=%u agc=%u ae_level=%d aec_value=%u agc_gain=%u "
           "gainceiling=%u awb=%u awb_gain=%u wb_mode=%u",
           sensor->status.aec, sensor->status.aec2, sensor->status.agc,
           (int)sensor->status.ae_level, sensor->status.aec_value, sensor->status.agc_gain,
           sensor->status.gainceiling, sensor->status.awb, sensor->status.awb_gain,
           sensor->status.wb_mode);

  /*
   * The mounting flip (BOARD_CAM_VFLIP, board_xiao_s3.h): the vertical axis
   * only, in the sensor, with the mirror written off explicitly so the
   * result does not depend on what the driver's reset table left. Set once
   * here, before any frame is handed out, and never touched again, so there
   * is no cache and nothing for NL_CMD_SENSOR to report. A refusal is logged
   * and the image comes out as mounted; it is not an init failure.
   *
   * The OV5640 autofocus head (#319) reads out the other way round: with the
   * OV3660's pair it came out upside down and backwards on the carrier
   * (the owner, 2026-12-29), a half turn. Both bits are the opposite there.
   */
  if (BOARD_CAM_VFLIP) {
    const bool turned = s_pid == OV5640_PID;
    const int v = sensor->set_vflip != NULL ? sensor->set_vflip(sensor, turned ? 0 : 1) : -1;
    const int h = sensor->set_hmirror != NULL ? sensor->set_hmirror(sensor, turned ? 1 : 0) : -1;
    if (v == 0 && h == 0) {
      ESP_LOGI(TAG, "sensor flipped for the carrier mount");
    } else {
      ESP_LOGW(TAG, "sensor flip refused: vflip %d hmirror %d", v, h);
    }
  }

  /*
   * The picture (0.4.67). The driver's OV3660 reset table leaves contrast
   * and saturation at their flat middle, and the first D1 frames read
   * washed out (#127). Contrast and saturation one step up, the DSP's lens
   * shading and gamma on explicitly. Measured on the D1 stack, 2026-12-01,
   * one node with this beside untouched nodes in the same captures: once
   * AE and AWB had settled (a minute after a boot), the same neutral
   * balance (g-r 0 against 0) and about 10 % more luma spread (sd 65
   * against 57 to 61). The washed-out and green first frames were the
   * loops still settling, on every node alike, not this.
   */
  {
    const int c = sensor->set_contrast != NULL ? sensor->set_contrast(sensor, 1) : -1;
    const int s = sensor->set_saturation != NULL ? sensor->set_saturation(sensor, 1) : -1;
    const int l = sensor->set_lenc != NULL ? sensor->set_lenc(sensor, 1) : -1;
    const int g = sensor->set_raw_gma != NULL ? sensor->set_raw_gma(sensor, 1) : -1;
    /* Not set_awb_gain(): in this driver it re-applies set_wb_mode() from the
     * status field, and the node that had it came out green beside two
     * untouched nodes in the same capture (experiment 1, 2026-12-01). */
    ESP_LOGI(TAG, "picture: contrast %d saturation %d lenc %d gamma %d", c, s, l, g);
  }

  /*
   * The OV5640's output pads at their lowest drive (#319). Seeed's note for
   * this module on the XIAO: the sensor runs past 70 C at the reset drive
   * and near 54 C with 0x302C[7:6] = 0. Four of them share a closed body.
   */
  if (s_pid == OV5640_PID && sensor->set_reg != NULL) {
    const int d = sensor->set_reg(sensor, 0x302C, 0xC0, 0x00);
    ESP_LOGI(TAG, "pad drive lowered: %d", d);
  }

  /* Drop from the allocation size to the working default. Registers only; the
   * buffers stay cut for whatever init allocated, which is why this is safe in
   * this direction and would not be in the other. Guarded on the read-back
   * size, so a sensor the driver already clamped below the default is left
   * where it is. framesize_t is ordered smallest to largest. */
  if (s_framesize > CAMERA_DEFAULT_FRAMESIZE) {
    if (sensor->set_framesize(sensor, CAMERA_DEFAULT_FRAMESIZE) == 0) {
      s_framesize = CAMERA_DEFAULT_FRAMESIZE;
    } else {
      ESP_LOGW(TAG, "could not set the default framesize; staying at %d", (int)s_framesize);
    }
  }
  /* The first photograph may ask for the size the node starts at, and the
   * size setter does nothing for a size already set. */
  exposure_cap_to_frame(sensor);
  return ESP_OK;
}

const char *camsensor_name(void) { return s_detected ? s_name : NULL; }
bool camsensor_detected(void) { return s_detected; }
uint16_t camsensor_pid(void) { return s_detected ? s_pid : 0; }
bool camsensor_autofocus_capable(void) { return s_detected && s_pid == OV5640_PID; }
const char *camsensor_max_resolution(void) { return s_max_res[0] ? s_max_res : NULL; }

/*
 * When a register that shapes the JPEG ENCODING last changed, esp_timer time.
 *
 * The OV3660 encodes in-sensor while it free-runs, and a quality write landing
 * mid-readout re-tables the quantiser under the frame currently being output:
 * the top of that frame is old-quality, the bottom is garbage. Bench
 * KD4-D121BC, 2026-08-31: three 320x240 previews (register at the finder's
 * quality) then a UXGA capture at the look's quality 9 stored CAP_000611/612
 * with the bottom ~15% as coloured noise - a valid EOI, a matching CRC, and a
 * ruined photograph, because the CRC covers what the sensor emitted.
 *
 * The photograph path compares this against fb->timestamp (stamped at DMA
 * arm): a frame ARMED after the write was encoded wholly under the new
 * tables; a frame armed before it may not have been. Previews do not check -
 * one soft preview frame is invisible at 3 fps, and the finder is the thing
 * writing the register in the first place.
 */
static int64_t s_encode_changed_us;

int64_t camsensor_encoding_changed_us(void) { return s_encode_changed_us; }

/* ---- The loops (#263) ----------------------------------------------------
 * Four lenses of one scene exposed 15 luma points apart settled and 40 after
 * a boot, and balanced apart with it (bench 2026-12-01), which a wiggle
 * plays as flicker. The body reads one node's loops and writes them into
 * all four for the frame, then lets them go. Raw registers both ways. */
static bool s_loop_locked;
static int64_t s_loop_changed_us;

static int rd(sensor_t *s, int reg) { return s->get_reg != NULL ? s->get_reg(s, reg, 0xff) : -1; }
static bool wr(sensor_t *s, int reg, int v) {
  return s->set_reg != NULL && s->set_reg(s, reg, 0xff, v & 0xff) == 0;
}

esp_err_t camsensor_read_loop(camsensor_loop_t *out) {
  sensor_t *s = esp_camera_sensor_get();
  if (s == NULL || out == NULL) return ESP_ERR_INVALID_STATE;
  const int e0 = rd(s, 0x3500), e1 = rd(s, 0x3501), e2 = rd(s, 0x3502);
  const int g0 = rd(s, 0x350a), g1 = rd(s, 0x350b);
  const int r0 = rd(s, 0x3400), r1 = rd(s, 0x3401), gg0 = rd(s, 0x3402), gg1 = rd(s, 0x3403);
  const int b0 = rd(s, 0x3404), b1 = rd(s, 0x3405);
  if ((e0 | e1 | e2 | g0 | g1 | r0 | r1 | gg0 | gg1 | b0 | b1) < 0) return ESP_FAIL;
  out->exposure = ((uint32_t)(e0 & 0x0f) << 16) | ((uint32_t)e1 << 8) | (uint32_t)e2;
  out->gain = ((uint32_t)(g0 & 0x03) << 8) | (uint32_t)g1;
  out->awb_r = ((uint32_t)(r0 & 0x0f) << 8) | (uint32_t)r1;
  out->awb_g = ((uint32_t)(gg0 & 0x0f) << 8) | (uint32_t)gg1;
  out->awb_b = ((uint32_t)(b0 & 0x0f) << 8) | (uint32_t)b1;
  out->locked = s_loop_locked;
  return ESP_OK;
}

static int frame_exposure_cap(sensor_t *s);

esp_err_t camsensor_lock_loop(const camsensor_loop_t *given) {
  sensor_t *s = esp_camera_sensor_get();
  if (s == NULL || given == NULL) return ESP_ERR_INVALID_STATE;
  /*
   * The loops are another lens's, and that lens may be on another frame.
   *
   * The body reads the metering lens and writes its loops here. With the
   * finder live every lens is on the finder frame and the size change that
   * follows does the trade (exposure_cap_to_frame). After the bank wakes
   * the lenses sit on a photograph's frame already, the metering lens alone
   * has been on the finder, and no size change follows: KD4-D121BC
   * 2026-12-29, the first photograph after a wake was taken at 885 lines
   * and gain 12x where 1770 at 6x fits, and at 885 lines under a 40 ms
   * limit. So the trade is made on the way in, for the frame this lens is
   * on now; a size change after it trades again.
   */
  camsensor_loop_t fitted = *given;
  const int cap = s_pid == OV5640_PID ? frame_exposure_cap(s) : 0;
  if (cap > 0) (void)nph_exposure_fit(s_framesize > FRAMESIZE_VGA, (uint32_t)cap, &fitted.exposure, &fitted.gain);
  const camsensor_loop_t *in = &fitted;
  bool ok = true;
  /* 0x3503: bit 0 AEC manual, bit 1 AGC manual. Manual first, so the loop
   * cannot overwrite the values as they land. 0x3406 bit 0: AWB manual. */
  ok &= wr(s, 0x3503, 0x03);
  ok &= wr(s, 0x3500, (in->exposure >> 16) & 0x0f);
  ok &= wr(s, 0x3501, (in->exposure >> 8) & 0xff);
  ok &= wr(s, 0x3502, in->exposure & 0xff);
  ok &= wr(s, 0x350a, (in->gain >> 8) & 0x03);
  ok &= wr(s, 0x350b, in->gain & 0xff);
  ok &= wr(s, 0x3406, 0x01);
  ok &= wr(s, 0x3400, (in->awb_r >> 8) & 0x0f);
  ok &= wr(s, 0x3401, in->awb_r & 0xff);
  ok &= wr(s, 0x3402, (in->awb_g >> 8) & 0x0f);
  ok &= wr(s, 0x3403, in->awb_g & 0xff);
  ok &= wr(s, 0x3404, (in->awb_b >> 8) & 0x0f);
  ok &= wr(s, 0x3405, in->awb_b & 0xff);
  if (!ok) {
    /* Half a lock is manual exposure on a mix of old and new values. Back to
     * automatic, which also stamps the change so the next photograph waits a
     * frame for it. */
    ESP_LOGW(TAG, "loop lock: a register write did not answer; loops back to automatic");
    (void)camsensor_unlock_loop();
    return ESP_FAIL;
  }
  s_loop_locked = true;
  s_loop_changed_us = esp_timer_get_time();
  return ESP_OK;
}

esp_err_t camsensor_unlock_loop(void) {
  sensor_t *s = esp_camera_sensor_get();
  if (s == NULL) return ESP_ERR_INVALID_STATE;
  bool ok = wr(s, 0x3503, 0x00);
  ok &= wr(s, 0x3406, 0x00);
  s_loop_locked = false;
  s_loop_changed_us = esp_timer_get_time();
  return ok ? ESP_OK : ESP_FAIL;
}

int64_t camsensor_loop_changed_us(void) { return s_loop_changed_us; }

/*
 * One fetch from the driver, bounded by the caller.
 *
 * esp_camera_fb_get() is cam_take() with a fixed 4000 ms, and cam_take() does
 * not return a queued frame that has no EOI: it hands the buffer back and
 * waits for the next frame inside that time. A node that asks "is a frame
 * queued" and then fetches therefore still blocks for the driver's 4 s when
 * the queued frame is a cut one and the next is too, which is how a capture
 * with a 3 s budget answered after the body's 4 s (#274). cam_take() is the
 * driver's own entry point; calling it puts the wait on the caller's clock.
 * The three fields esp_camera_fb_get() fills are filled here.
 */
extern camera_fb_t *cam_take(TickType_t timeout);

static camera_fb_t *fetch_within_ms(int64_t ms) {
  if (ms < 10) ms = 10;
  if (ms > 4000) ms = 4000;
  camera_fb_t *fb = cam_take(pdMS_TO_TICKS((uint32_t)ms));
  if (fb != NULL) {
    const sensor_t *sensor = esp_camera_sensor_get();
    if (sensor != NULL) {
      fb->width = resolution[sensor->status.framesize].width;
      fb->height = resolution[sensor->status.framesize].height;
      fb->format = sensor->pixformat;
    }
  }
  return fb;
}

/*
 * The quality asked for, and how much coarser a photograph is taken (#274).
 *
 * The body asks for one quality and re-sends it whenever the node reports
 * another, so the step cannot be added where the request arrives: it would
 * be written back every capture. It lives here instead. `applied` reports
 * what was asked, which keeps the body's change-only cache quiet; the sensor
 * holds asked + step while the frame size is a photograph's, and the asked
 * value alone at the finder's sizes.
 */
static int s_quality_asked = -1;
static int s_quality_coarser;

static esp_err_t apply_quality(void) {
  sensor_t *sensor = esp_camera_sensor_get();
  if (sensor == NULL) return ESP_ERR_INVALID_STATE;
  /* Nothing asked yet: what the sensor holds is the asked value. */
  if (s_quality_asked < 0) s_quality_asked = s_quality;
  int quality = s_quality_asked + (s_framesize > FRAMESIZE_VGA ? s_quality_coarser : 0);
  if (quality < 5) quality = 5;
  if (quality > 63) quality = 63;
  /* Already there: writing it again is a register transaction the viewfinder
   * would pay on every frame for no change in the picture. */
  if (quality != s_quality) {
    if (sensor->set_quality(sensor, quality) != 0) return ESP_FAIL;
    s_encode_changed_us = esp_timer_get_time();
    s_quality = quality;
  }
  /* Recorded once the register holds it, not before: a refused write leaves
   * the last applied value standing, which is the rule s_applied states. */
  s_applied.has_quality = true;
  s_applied.quality = s_quality_asked;
  return ESP_OK;
}

esp_err_t camsensor_set_quality(int quality) {
  if (quality < 5) quality = 5;
  if (quality > 63) quality = 63;
  s_quality_asked = quality;
  return apply_quality();
}

esp_err_t camsensor_set_quality_coarser(int steps) {
  s_quality_coarser = steps < 0 ? 0 : steps;
  return apply_quality();
}

/*
 * Clamping and unit conversion for NL_CMD_SENSOR, per ov3660.c.
 *
 * Every range below is read off the driver, not off a datasheet: the setters
 * return -1 for an out-of-range value and the caller cannot tell that apart
 * from an SCCB failure, so anything out of range is clamped here rather than
 * refused. The one range that is NARROWER than the driver's is ae_level -
 * ov3660 takes -5..5, node_link.h fixes the wire at -2..2 because that is the
 * span Studio's exposureBias slider covers and a wider wire would let a
 * request through that no user interface can produce or undo.
 */
#define AE_LEVEL_MIN (-2)      /* node_link.h contract; driver allows -5..5 */
#define AE_LEVEL_MAX 2
#define DENOISE_MIN 0          /* node_link.h contract: 0 off, 1..8 automatic */
#define DENOISE_MAX 8
#define SHARPNESS_MIN (-3)     /* ov3660.c set_sharpness: level > 3 || level < -3 */
#define SHARPNESS_MAX 3

static int clamp_int(int v, int lo, int hi) {
  if (v < lo) return lo;
  if (v > hi) return hi;
  return v;
}

/*
 * X-factor to gainceiling_t, snapping to the nearest legal step.
 *
 * sensor.h's gainceiling_t is an ordinal 0..6 for 2X..128X, so the wire's
 * x-factor is a log2 lookup and not an arithmetic conversion. A look's
 * `gainLimit` is an arbitrary number (the factory looks carry 12 and 16), so
 * anything between two steps is snapped; a tie goes DOWN, to the cleaner of
 * the two, because the alternative is silently granting a look more noise than
 * it asked for.
 *
 * What this does NOT claim: on the OV3660 the driver writes the ordinal
 * straight into the AEC gain-ceiling registers 0x3A18/0x3A19 rather than a
 * gain value, so how much this moves the picture is a bench question. It is
 * the only gain-ceiling API esp32-camera exposes, and `applied` reports the
 * step that was written, so the card records what the sensor was told.
 */
/*
 * The gain ceiling, in the units the SENSOR wants - which are not the units
 * the driver's prototype claims.
 *
 * esp32-camera types set_gainceiling() as taking a gainceiling_t enum
 * (GAINCEILING_2X..128X = 0..6), and for OV2640 that is what it is. The
 * OV3660 implementation ignores the enum meaning entirely and writes the
 * number straight into the AEC gain-ceiling registers:
 *
 *     write_reg(0x3A18, (l >> 8) & 3); write_reg(0x3A19, l & 0xFF);
 *
 * Those hold a 10-bit ceiling in 1/16 steps, so the value IS the gain times
 * sixteen. The part's own power-on default is 248 = 15.5x, read back on the
 * bench at boot.
 *
 * Passing the enum therefore asked for a ceiling of 3, which is 0.19x - the
 * AGC was forbidden from applying any gain at all. Measured consequence
 * (issue #156): agc_gain pinned at 2 of 30 and a mean luma of 5.3/255 in a
 * well-lit room on all four cameras, with only an emissive subject like a
 * monitor bright enough to register. Nothing wrote this register before the
 * sensor path landed in 0.4.9, so the sensors ran on their sane 15.5x default
 * until the firmware "configured" them.
 *
 * OV2640 keeps the enum: the same call means two different things depending
 * on the part, so the conversion has to know which part it is talking to.
 */
static int gainceiling_raw_for_sensor(int pid, int factor, int *snapped) {
  static const int FACTORS[] = {2, 4, 8, 16, 32, 64, 128};
  const int n = (int)(sizeof FACTORS / sizeof FACTORS[0]);
  int best = 0;
  for (int i = 1; i < n; i++) {
    const int d_best = factor > FACTORS[best] ? factor - FACTORS[best] : FACTORS[best] - factor;
    const int d_i = factor > FACTORS[i] ? factor - FACTORS[i] : FACTORS[i] - factor;
    if (d_i < d_best) best = i; /* strictly less: a tie keeps the lower step */
  }
  /* ov5640.c writes the same two registers the same way (#319). */
  if (pid == OV3660_PID || pid == OV5640_PID) {
    /* 1/16 steps, ten bits. 64x is the ceiling the registers can express
     * (1023/16); the wire allows 128x, so it snaps down rather than wrapping
     * into the two high bits of 0x3A18. */
    int raw = FACTORS[best] * 16;
    if (raw > 1023) {
      raw = 64 * 16;
      best = 5; /* 64x */
    }
    if (snapped != NULL) *snapped = FACTORS[best];
    return raw;
  }
  if (snapped != NULL) *snapped = FACTORS[best];
  return (int)(GAINCEILING_2X + best);
}

/*
 * Denoise, wire level to registers (#301).
 *
 * The driver's set_denoise() does not do what its levels say on the OV3660.
 * Level 0 clears 0x5308 bit 4 and leaves 0x5306 alone: the sensor's own
 * denoise, which follows the gain, plus whatever 0x5306 last held. Level
 * 1..8 sets the bit (manual) and writes 0x5306 = (level - 1) * 4, so level 1
 * is manual denoise with a threshold of 0: none. Every look and the config
 * default carried 1, and every photograph was taken with denoise off.
 * Measured on KD4-D121BC, one scene, gain 168 (10.5x), CAM2, noise as the
 * median block sd of luma minus its 5x5 median: driver level 1 11.6, driver
 * level 0 1.1 to 1.6, and a 2048x1536 frame went from 488 KB to 209 KB.
 *
 * So the node writes both registers itself, every time:
 *   0     off: manual, threshold 0.
 *   1..8  the sensor's automatic denoise plus an offset of (level - 1) * 4.
 * Level 1 is the automatic denoise alone. Both registers on every apply,
 * because the automatic mode adds 0x5306 and the result otherwise depends on
 * which level was written before.
 *
 * The OV5640 has the same two registers and ov5640.c the same set_denoise(),
 * line for line, so it gets the same writes (#319). Other sensors keep the
 * driver's call; nothing was measured on them.
 */
static int denoise_write(sensor_t *sensor, int level) {
  if (s_pid != OV3660_PID && s_pid != OV5640_PID) return sensor->set_denoise(sensor, level);
  if (sensor->set_reg == NULL) return -1;
  const int manual = level == 0 ? 0x10 : 0x00;
  const int offset = level == 0 ? 0 : (level - 1) * 4;
  if (sensor->set_reg(sensor, 0x5308, 0x10, manual) != 0) return -1;
  if (sensor->set_reg(sensor, 0x5306, 0xff, offset) != 0) return -1;
  return 0;
}

/* The OV5640's metering target, written here because the driver's levels
 * are not the wire's: see nph_ae_target(). The stable band is +-8 % of the
 * target and the fast zone twice and half of it, the driver's own shape. */
static int ov5640_ae_level(sensor_t *sensor, int level) {
  if (sensor->set_reg == NULL) return -1;
  const int target = nph_ae_target(level);
  const int high = target * 27 / 25, low = target * 23 / 25;
  const int fast_high = high * 2 > 255 ? 255 : high * 2, fast_low = low / 2;
  if (sensor->set_reg(sensor, 0x3a0f, 0xff, high) != 0 || sensor->set_reg(sensor, 0x3a10, 0xff, low) != 0 ||
      sensor->set_reg(sensor, 0x3a1b, 0xff, high) != 0 || sensor->set_reg(sensor, 0x3a1e, 0xff, low) != 0 ||
      sensor->set_reg(sensor, 0x3a11, 0xff, fast_high) != 0 || sensor->set_reg(sensor, 0x3a1f, 0xff, fast_low) != 0)
    return -1;
  sensor->status.ae_level = level;
  return 0;
}

esp_err_t camsensor_apply(const camsensor_settings_t *in) {
  sensor_t *sensor = esp_camera_sensor_get();
  if (sensor == NULL) return ESP_ERR_INVALID_STATE;
  if (in == NULL) return ESP_ERR_INVALID_ARG;

  /* Each knob: clamp, write, and only then record. A setter that returns
   * non-zero leaves the previous last-applied value in place - the sensor did
   * not move, so neither does the record the P4 puts in META.JSON. */
  if (in->has_ae_level && sensor->set_ae_level != NULL) {
    const int v = clamp_int(in->ae_level, AE_LEVEL_MIN, AE_LEVEL_MAX);
    if ((s_pid == OV5640_PID ? ov5640_ae_level(sensor, v) : sensor->set_ae_level(sensor, v)) == 0) {
      s_applied.has_ae_level = true;
      s_applied.ae_level = v;
    } else {
      ESP_LOGW(TAG, "sensor refused aeLevel %d", v);
    }
  }
  if (in->has_gain_ceiling && sensor->set_gainceiling != NULL) {
    int snapped = 0;
    const int raw = gainceiling_raw_for_sensor(s_pid, in->gain_ceiling, &snapped);
    if (sensor->set_gainceiling(sensor, (gainceiling_t)raw) == 0) {
      s_applied.has_gain_ceiling = true;
      s_applied.gain_ceiling = snapped;
    } else {
      ESP_LOGW(TAG, "sensor refused gainCeiling %dX", snapped);
    }
  }
  if (in->has_denoise && sensor->set_denoise != NULL) {
    const int v = clamp_int(in->denoise, DENOISE_MIN, DENOISE_MAX);
    if (denoise_write(sensor, v) == 0) {
      s_applied.has_denoise = true;
      s_applied.denoise = v;
    } else {
      ESP_LOGW(TAG, "sensor refused denoise %d", v);
    }
  }
  if (in->has_sharpness && sensor->set_sharpness != NULL) {
    const int v = clamp_int(in->sharpness, SHARPNESS_MIN, SHARPNESS_MAX);
    if (sensor->set_sharpness(sensor, v) == 0) {
      s_applied.has_sharpness = true;
      s_applied.sharpness = v;
    } else {
      ESP_LOGW(TAG, "sensor refused sharpness %d", v);
    }
  }
  /* Through camsensor_set_quality, not the setter directly: that function owns
   * the 5..63 clamp, the change-only guard the viewfinder depends on, and the
   * s_quality cache the CAPTURE path compares against. Two places writing the
   * same register with two caches is how the finder ends up paying a register
   * transaction per frame again. */
  if (in->has_quality) {
    if (camsensor_set_quality(in->quality) != ESP_OK) {
      ESP_LOGW(TAG, "sensor refused quality %d", in->quality);
    }
  }
  /* The exposure ceiling is the OV5640's registers; another sensor records
   * nothing, so META does not claim a limit that is not there. */
  if (in->has_shutter_max && s_pid == OV5640_PID) {
    const int v = nph_shutter_ms(in->shutter_max_ms);
    if (v != s_shutter_max_ms || !s_applied.has_shutter_max) {
      s_shutter_max_ms = v;
      exposure_cap_to_frame(sensor);
    }
    s_applied.has_shutter_max = true;
    s_applied.shutter_max_ms = v;
  }

  return ESP_OK;
}

void camsensor_applied(camsensor_settings_t *out) {
  if (out != NULL) *out = s_applied;
}

/**
 * Set the sensor's frame size.
 *
 * The two large sizes are the KDP `Resolution` type - what a capture is
 * stored at. The small ones are not on that type and deliberately never
 * will be: they exist for the rear-display viewfinder, where the whole point
 * is a frame small enough to cross a 921600-baud UART several times a second.
 *
 * The arithmetic is the reason they had to be added. A stored frame at
 * 1600x1200 or 2048x1536 measures 90-240 KB on this sensor
 * (SYNC_FEASIBILITY.md, "the next is 90-240 KB"; cam_link.c sizes the P4's RX
 * ring against the same figure). At 921600 baud, 8N1, that is 92160 B/s of
 * payload, so one camera costs 0.98-2.60 s of link time and a four-up
 * viewfinder would be a slideshow at well under 1 fps. The 7.7-30.4 KB figure
 * that used to be quoted here is uvc-preview's, and it is VGA in console mode
 * - a different size on a different link.
 */
/* The last photograph size asked for; what a focus search is run on. */
static const char *s_photo_resolution = "2048x1536";

/*
 * The OV5640's exposure ceiling follows the frame (#319).
 *
 * ov5640.c loads 0x3A02/0x3A14 (the most lines the exposure loop may use, at
 * 60 and 50 Hz) once, as 984, and set_framesize never writes them again. 984
 * is the length of a binned frame. A photograph's frame is 1968 lines
 * (0x380E), so the loop stopped at half of it and made the rest up in gain:
 * 885 lines at gain 15x in a lit room, KD4-D121BC 2026-12-29, where the
 * column pattern of lenses 3 and 4 showed.
 *
 * The ceiling alone moved nothing: under the flicker filter the loop works
 * in whole mains periods, and 0x3A0E/0x3A0D (the most periods, 50 and 60 Hz)
 * were loaded as 3 and 4 with the same binned frame in mind. 3 x 295 lines
 * is the 885 measured. Both are set to what fits the frame.
 */
/* The most lines an exposure may use on the frame the sensor is on now;
 * 0 when it cannot be read. */
static int frame_exposure_cap(sensor_t *s) {
  if (s->get_reg == NULL) return 0;
  const int hi = rd(s, 0x380e), lo = rd(s, 0x380f);
  if (hi < 0 || lo < 0) return 0;
  int cap = ((hi << 8) | lo) - 4;
  if (cap < 16) return 0;
  /* The owner's limit, on a photograph's frame only: the finder's frame is
   * shorter than any limit there is. */
  if (s_framesize > FRAMESIZE_VGA) cap = (int)nph_shutter_lines(s_shutter_max_ms, (uint32_t)cap);
  return cap;
}

static void exposure_cap_to_frame(sensor_t *s) {
  if (s_pid != OV5640_PID) return;
  const int cap = frame_exposure_cap(s);
  if (cap == 0) return;
  bool ok = wr(s, 0x3a02, cap >> 8) && wr(s, 0x3a03, cap & 0xff);
  ok = ok && wr(s, 0x3a14, cap >> 8) && wr(s, 0x3a15, cap & 0xff);
  const int b50 = (rd(s, 0x3a08) << 8) | rd(s, 0x3a09), b60 = (rd(s, 0x3a0a) << 8) | rd(s, 0x3a0b);
  if (b50 > 0 && b60 > 0 && cap / b50 >= 1 && cap / b60 >= 1) {
    ok = ok && wr(s, 0x3a0e, cap / b50) && wr(s, 0x3a0d, cap / b60);
  }
  ESP_LOGI(TAG, "exposure ceiling %d lines: %s", cap, ok ? "set" : "refused");
  /* The loop's work done for it, so the frame a press takes already has the
   * long exposure (nph_exposure_fit). Under a group hold: exposure and gain
   * land on the same frame. */
  const int e0 = rd(s, 0x3500), e1 = rd(s, 0x3501), e2 = rd(s, 0x3502);
  const int g0 = rd(s, 0x350a), g1 = rd(s, 0x350b);
  if ((e0 | e1 | e2 | g0 | g1) < 0) return;
  uint32_t e = ((uint32_t)(e0 & 0x0f) << 16) | ((uint32_t)e1 << 8) | (uint32_t)e2;
  uint32_t g = ((uint32_t)(g0 & 0x03) << 8) | (uint32_t)g1;
  if (!nph_exposure_fit(s_framesize > FRAMESIZE_VGA, (uint32_t)cap, &e, &g)) return;
  bool w = wr(s, 0x3212, 0x03);
  w = w && wr(s, 0x3500, (e >> 16) & 0x0f) && wr(s, 0x3501, (e >> 8) & 0xff) && wr(s, 0x3502, e & 0xff);
  w = w && wr(s, 0x350a, (g >> 8) & 0x03) && wr(s, 0x350b, g & 0xff);
  w = wr(s, 0x3212, 0x13) && w;
  w = wr(s, 0x3212, 0xa3) && w;
  s_loop_changed_us = esp_timer_get_time();
  ESP_LOGI(TAG, "exposure %lu/16 lines, gain %lu/16: %s", (unsigned long)e, (unsigned long)g, w ? "set" : "refused");
}

esp_err_t camsensor_ensure_photo_size(void) {
  if (s_framesize >= FRAMESIZE_UXGA) return ESP_OK;
  return camsensor_set_resolution(s_photo_resolution);
}

esp_err_t camsensor_set_resolution(const char *resolution) {
  sensor_t *sensor = esp_camera_sensor_get();
  if (sensor == NULL) return ESP_ERR_INVALID_STATE;
  framesize_t size;
  if (strcmp(resolution, "1600x1200") == 0) {
    size = FRAMESIZE_UXGA;
    s_photo_resolution = "1600x1200";
  } else if (strcmp(resolution, "2048x1536") == 0) {
    size = FRAMESIZE_QXGA;
    s_photo_resolution = "2048x1536";
  }
  else if (strcmp(resolution, "640x480") == 0) size = FRAMESIZE_VGA;
  else if (strcmp(resolution, "320x240") == 0) size = FRAMESIZE_QVGA;
  else if (strcmp(resolution, "160x120") == 0) size = FRAMESIZE_QQVGA;
  else return ESP_ERR_INVALID_ARG;
  /*
   * The one that matters. set_framesize rewrites a register block and the
   * sensor resyncs, dropping frames while it settles. The viewfinder asks for
   * 320x240 on every preview frame, so unconditionally writing this made the
   * finder pay a mode change per frame it showed - 0.8 fps measured on the
   * bench - and captures at UXGA/QXGA alternating with it kept the sensor
   * switching modes continuously.
   */
  if (size == s_framesize) return ESP_OK;
  if (sensor->set_framesize(sensor, size) != 0) return ESP_FAIL;
  s_encode_changed_us = esp_timer_get_time();
  s_preview_pll = 0; /* set_framesize wrote the driver's clock */
  /*
   * What the sensor ACCEPTED, read back - not what was requested.
   *
   * This recorded `size`. A driver that clamps (or returns 0 having written
   * nothing) then left s_framesize claiming a mode the sensor is not in, and
   * the change-only guard above turned the next REAL request for that mode
   * into a no-op returning ESP_OK. The viewfinder would have gone on being
   * served capture-sized frames while every call said it had switched.
   *
   * status.framesize is the driver's own record of the last accepted write.
   * If it disagrees with the request the guard now re-attempts next time,
   * which is the behaviour that recovers.
   */
  s_framesize = sensor->status.framesize;
  if (s_framesize != size) {
    ESP_LOGW(TAG, "set_framesize %d accepted as %d", (int)size, (int)s_framesize);
  }
  /* The photograph's coarser step comes on and off with the size (#274). */
  (void)apply_quality();
  exposure_cap_to_frame(sensor);

  /*
   * Throw away what is queued, because it is the previous size.
   *
   * With fb_count=2 and GRAB_LATEST the driver keeps capturing, so at the
   * moment the mode changes the queue still holds frames exposed at the old
   * framesize. The next fb_get hands one of those back and it is not the
   * picture that was asked for: a viewfinder that requested 320x240 was being
   * given a 130 KB frame left over from a 2048x1536 capture, which is larger
   * than VF_MAX_JPEG, so the finder rejected it and the pane read "no camera"
   * on a camera that was working perfectly.
   *
   * CAMERA_FB_QUEUE_DEPTH frames, because that is how many the queue can be
   * holding: fb_count - 1 under GRAB_LATEST, one buffer being the DMA target.
   * Draining fb_count would spend one extra whole frame period waiting for a
   * frame that was never queued. Costs a frame period per fetch and only on an
   * actual mode change, which the change-only guard above already makes rare.
   */
  for (int i = 0; i < CAMERA_FB_QUEUE_DEPTH; i++) {
    /*
     * Ask the driver first, the way camsensor_discard_queued() does and for
     * the same reason. A bare fb_get() on an empty queue blocks for the
     * driver's 4000 ms, and this runs before a capture's budget has even
     * started - so a mode change with nothing queued could spend the P4's
     * whole timeout before the photograph was attempted (#205). The comment
     * above says this costs a frame period per fetch, and that is only true
     * when a frame is actually coming.
     */
    if (!esp_camera_available_frames()) break;
    camera_fb_t *stale = fetch_within_ms(30); /* queued, so at once; never the driver's 4 s */
    if (stale == NULL) break;
    esp_camera_fb_return(stale);
  }
  return ESP_OK;
}

/*
 * A faster sensor clock, for preview frames only.
 *
 * The driver clocks every JPEG size from one setting at 16 MHz XCLK:
 * multiplier 24 over a divide by 3, a 32 MHz system clock. A binned frame
 * is 2300 x 783 clocks, so the sensor makes 17.8 frames a second at
 * 640x480 and below, and once the body stopped waiting on its own decode
 * that was the finder's rate (P4 0.4.73, #272).
 *
 * `mul` over a divide by 2 instead: 20 is a 40 MHz system clock and 22
 * frames a second, 25 is 50 MHz and 27.8. PCLK is held near 10 MHz. 50 MHz
 * is the setting the driver uses at 20 MHz XCLK, where board_xiao_s3.h
 * measured damaged JPEGs, so the body asks for it only where it has been
 * measured clean.
 *
 * The photograph never runs on it: camsensor_set_resolution() puts the
 * driver's clock back on every size change, and the capture handler passes
 * 0 for any size a photograph is stored at.
 */
esp_err_t camsensor_set_preview_pll(int mul) {
  sensor_t *sensor = esp_camera_sensor_get();
  if (sensor == NULL || sensor->set_pll == NULL) return ESP_ERR_INVALID_STATE;
  if (mul != 0 && (mul < 16 || mul > 25)) return ESP_ERR_INVALID_ARG;
  if (mul == s_preview_pll) return ESP_OK;
  int err;
  if (s_pid == OV5640_PID) {
    /*
     * The OV5640's PLL is another circuit and the numbers above would stop
     * it (#319). Its driver clocks every JPEG size from multiplier 160 over
     * a pre-divide of 2 and a system divide of 4 at 16 MHz XCLK, and uses
     * 200 at 20 MHz. The body's 16..25 scale maps on in eighths, so 20 is
     * the driver's own clock and 25 the driver's faster one.
     * bypass, multiplier, sys_div, root_2x, pre_div, pclk_root_div, pclk_manual, pclk_div */
    err = sensor->set_pll(sensor, 0, mul == 0 ? 160 : mul * 8, 4, 0, 2, 2, 1, 4);
  } else if (s_pid == OV3660_PID) {
    /* bypass, multiplier, sys_div, root_2x, pre_div, seld5, pclk_manual, pclk_div */
    err = mul == 0 ? sensor->set_pll(sensor, 0, 24, 1, 0, 3, 0, 1, 8)
                   : sensor->set_pll(sensor, 0, mul, 1, 0, 2, 0, 1, (mul * 2 + 2) / 5);
  } else {
    /* A part nobody measured keeps its driver's clock. */
    return mul == 0 ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
  }
  if (err != 0) return ESP_FAIL;
  s_preview_pll = mul;
  s_encode_changed_us = esp_timer_get_time();
  return ESP_OK;
}

/** True for the sizes that exist only to feed the viewfinder. */
bool camsensor_is_preview_resolution(const char *resolution) {
  return resolution != NULL &&
         (strcmp(resolution, "640x480") == 0 || strcmp(resolution, "320x240") == 0 ||
          strcmp(resolution, "160x120") == 0);
}

/*
 * The frame buffer is cut once, at init, and a JPEG that outgrows it is lost
 * in a way that costs four seconds (#274).
 *
 * cam_hal.c stops copying when the buffer is full (FB-OVF) and still queues
 * the truncated frame. esp_camera_available_frames() then says a frame is
 * waiting, the fetch finds no EOI in it, gives it back and waits for the
 * next one inside the driver's own 4000 ms, which the deadline above cannot
 * see. In a dark scene every frame is noise at the photograph's quality and
 * every one overflows, so the fetch returns NULL after 4 s and the body, which
 * allows 4 s, has already written the lens off. Measured 2026-12-07: frames
 * of 460 to 540 KB against 629,145 B (width x height / 5), 2/4 and 3/4
 * captures.
 *
 * The buffer is therefore a fixed 1 MiB (sdkconfig.defaults), which is also
 * the largest JPEG the body stores (CAPTURE_MAX_JPEG), and the capture
 * handler coarsens the quality before a frame can reach it.
 */
#if !defined(CONFIG_CAMERA_JPEG_MODE_FRAME_SIZE_CUSTOM) || CONFIG_CAMERA_JPEG_MODE_FRAME_SIZE < 1048576
#error "The JPEG frame buffer must be 1 MiB (#274): a stale sdkconfig is overriding sdkconfig.defaults. Delete firmware/camnode/sdkconfig and build again."
#endif

static uint32_t s_fetch_discards;

uint32_t camsensor_fetch_discards(void) { return s_fetch_discards; }

/*
 * How long before the deadline a preview wait stops blocking in the driver
 * and watches the queue instead. See camsensor_capture_by().
 */
#define FRAME_WATCH_MS 200

camera_fb_t *camsensor_capture_by(int64_t deadline_us, bool watch_queue, uint32_t *duration_ms,
                                  camsensor_timing_t *timing) {
  const int64_t start = esp_timer_get_time();
  camera_fb_t *fb = NULL;
  /*
   * Block in the driver while nothing is queued.
   *
   * This was a poll of esp_camera_available_frames() with vTaskDelay(
   * pdMS_TO_TICKS(5)) between looks, and at CONFIG_FREERTOS_HZ=100 that is
   * zero ticks: the poll never slept, and a sensor with no frame coming held
   * a core at priority 10 for the whole capture budget. cam_take() sleeps on
   * the frame queue and returns as the frame lands.
   *
   * It cannot have the whole wait. Its NULL does not say whether frames came
   * and were cut (it keeps those and waits on, #274) or none came at all,
   * and the capture handler needs to know which. So the last FRAME_WATCH_MS
   * before the deadline go to the queue: a frame seen queued there and then
   * not handed over is a discard, as it always was.
   *
   * A photograph watches the whole wait (watch_queue). Its slice is 450 ms,
   * and a dark frame period passes 200 ms (#274), so cut frames landed only
   * in the blocking part, were never counted, and the capture ended
   * HARDWARE_ERROR instead of going coarser. The watch costs at most one
   * tick of latency per frame.
   */
  if (!watch_queue && !esp_camera_available_frames()) {
    const int64_t block_ms = (deadline_us - start) / 1000 - FRAME_WATCH_MS;
    if (block_ms >= 10) fb = fetch_within_ms(block_ms);
  }
  if (fb == NULL) {
    /* One tick a look: a real sleep, 10 ms on this build. */
    bool queued = esp_camera_available_frames();
    while (!queued && esp_timer_get_time() < deadline_us) {
      vTaskDelay(1);
      queued = esp_camera_available_frames();
    }
    if (queued) {
      fb = fetch_within_ms((deadline_us - esp_timer_get_time()) / 1000);
      /* A frame was queued and the driver handed nothing back: it threw the
       * frame away inside the fetch. See camsensor_fetch_discards(). */
      if (fb == NULL) s_fetch_discards++;
    }
  }
  const int64_t end = esp_timer_get_time();
  if (duration_ms != NULL) *duration_ms = (uint32_t)((end - start) / 1000);
  if (timing != NULL) {
    timing->duration_ms = (uint32_t)((end - start) / 1000);
    timing->fb_get_start_us = start;
    timing->fb_get_end_us = end;
    timing->fb_get_us = end - start;
    /* fb->timestamp is a struct timeval the driver fills at DMA arm. Folded
     * to microseconds here so the wire carries one number in the node's own
     * esp_timer domain - the same domain fb_get_start_us is in, which is what
     * makes the two comparable. */
    timing->frame_start_us =
        fb != NULL ? (int64_t)fb->timestamp.tv_sec * 1000000 + fb->timestamp.tv_usec : 0;
  }
  return fb;
}

/*
 * Smallest byte count that can be a real JPEG from this sensor.
 *
 * A bare JFIF header with quantisation and Huffman tables is already about
 * 600 bytes before a single MCU, and the smallest size this node is ever
 * asked for is 160x120. 512 is comfortably below any real frame and
 * comfortably above the handful of bytes a stalled DMA leaves behind, which
 * is the case this bound is for.
 */
#define JPEG_MIN_BYTES 512

/*
 * How far back from the end EOI is looked for.
 *
 * FFD9 should be the final two bytes, but the DMA writes in fixed-size bursts
 * and drivers pad the tail, so a strict last-two-bytes test would reject good
 * frames. 64 bytes is longer than any padding observed and short enough that
 * a frame missing its whole last row still fails.
 */
#define JPEG_EOI_SEARCH 64

bool camsensor_jpeg_valid(const camera_fb_t *fb, const char **why) {
  if (fb == NULL || fb->buf == NULL) {
    if (why != NULL) *why = "no frame";
    return false;
  }
  if (fb->format != PIXFORMAT_JPEG) {
    /* The node asked for JPEG and never reconfigures the format, so this can
     * only mean the driver handed back something else - a case that used to
     * be CRC'd and shipped as a photograph. */
    if (why != NULL) *why = "not JPEG pixel format";
    return false;
  }
  if (fb->len < JPEG_MIN_BYTES) {
    if (why != NULL) *why = "implausibly short";
    return false;
  }
  if (fb->buf[0] != 0xFF || fb->buf[1] != 0xD8) {
    if (why != NULL) *why = "no SOI";
    return false;
  }
  /* EOI, which is the marker a truncated encode actually loses. The P4
   * checked SOI only, and a frame cut off at 90% keeps its SOI. */
  const size_t back = fb->len < JPEG_EOI_SEARCH ? fb->len : JPEG_EOI_SEARCH;
  for (size_t i = fb->len - back; i + 1 < fb->len; i++) {
    if (fb->buf[i] == 0xFF && fb->buf[i + 1] == 0xD9) return true;
  }
  if (why != NULL) *why = "no EOI";
  return false;
}

void camsensor_release(camera_fb_t *fb) {
  if (fb != NULL) esp_camera_fb_return(fb);
}

uint32_t camsensor_discard_queued(void) {
  /*
   * Drops the oldest queued frame so the shutter does not photograph the past.
   *
   * This was written against fb_count=1, where the driver captured one frame
   * after each return and then stalled, handing back an image exposed up to
   * 134 s before the command. The config is now fb_count=2 with GRAB_LATEST,
   * which already bounds the queue to the one most recent frame, so the
   * pathological case is gone - but a queued frame is still a frame from
   * before the command, and dropping it here keeps the photograph causally
   * after the shutter press rather than one frame period ahead of it.
   *
   * Ask the driver first. esp_camera_available_frames() is
   * uxQueueMessagesWaiting on the frame queue, so it says whether a completed
   * frame is actually sitting there. With nothing queued this used to call
   * fb_get anyway and wait for the driver to fill a buffer: FB_GET_TIMEOUT is
   * 4000 ms, so a discard plus the capture that follows it was two 4 s waits
   * back to back on the node's only task - 8 s in which STATUS, HELLO and
   * RELEASE all go unanswered, and the P4's own capture budget expires. With
   * the gate the worst case is one fb_get, so one 4 s wait.
   *
   * This bounds the photograph to a frame period of the command.
   * It does not synchronise anything between cameras; that is the sync work
   * SYNC_FEASIBILITY.md scopes. It only stops the camera photographing the
   * past.
   */
  if (!esp_camera_available_frames()) return 0;
  const int64_t t0 = esp_timer_get_time();
  camera_fb_t *stale = fetch_within_ms(30); /* queued, so at once; never the driver's 4 s */
  if (stale != NULL) esp_camera_fb_return(stale);
  return (uint32_t)((esp_timer_get_time() - t0) / 1000);
}
