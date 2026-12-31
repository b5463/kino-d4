#include "viewfinder.h"

#include <stdatomic.h>
#include <string.h>

#include "cam_link.h"
#include "capture.h"
#include "config_store.h"
#include "driver/jpeg_decode.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "taskmon.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h" /* xTaskCreateWithCaps */
#include "freertos/semphr.h"
#include "node_link/node_link.h"
#include "freertos/task.h"
#include "klog.h"
#include "power.h"

static const char *TAG = "viewfinder";

/* 320x240 at VF_QUALITY below. Quality is looser than a capture's because these
 * bytes are crossing a UART several times a second and will never be stored -
 * a viewfinder frame exists to be looked at once and thrown away. */
#define VF_RESOLUTION "320x240"
/* 30, not 18. Sensor scale, where HIGHER is more compressed.
 *
 * The finder is throughput-bound, not sensor-bound: a capture measured 44629 B
 * transferred in 1389 ms, 32.1 KB/s against a 921600 baud line's 92.2 KB/s, so
 * 68% of a frame's cost is moving it and the preview's frame rate is very
 * nearly its file size. Compressing the preview harder is the one lever that
 * does not touch the transfer path, which has an unresolved defect on large
 * frames and is the wrong thing to build on today.
 *
 * A preview exists to judge framing and focus and is thrown away; the
 * photograph keeps its own quality setting and is unaffected. */
#define VF_QUALITY 30

/*
 * What shoot.previewQuality is, in the only unit the node understands.
 *
 * The setting was stored and never read (issue #144). These are the three
 * values it now selects, and the trade they buy is the arithmetic already
 * written above: at 921600 baud the line carries 92160 B/s, transfer is 68%
 * of a preview frame's cost, and the frame rate is very nearly the reciprocal
 * of the file size. So a frame of B bytes spends B/92160 seconds on the wire
 * whatever the sensor did to produce it, and the whole lever this setting has
 * is B.
 *
 * The resolution stays 320x240 on all three. It is not a free parameter: the
 * tiles, the staging buffers and the pane blit are all VF_W x VF_H, and a
 * 160x120 frame would decode into a quarter of a tile. Quality is the one
 * knob that changes the byte count without changing anything downstream.
 *
 * NOT MEASURED PER STEP on the bench yet. The reference point is the one
 * figure that has been measured - 44629 B in 1389 ms, 32.1 KB/s achieved -
 * and the per-frame klog line below prints bytes, transfer ms and fps for
 * every camera every 5 s, which is where the three settings get their real
 * numbers. Expect LOW to roughly halve the bytes of NORMAL and HIGH to
 * roughly double them; confirm against that line before quoting figures.
 */
#define VF_QUALITY_LOW 45
#define VF_QUALITY_NORMAL VF_QUALITY
#define VF_QUALITY_HIGH 18
/*
 * The lens the one-view finder shows (viewfinder_focus): 640x480, which the
 * node has always taken as a preview size. Quality 10 at 320x240 took the
 * blocks away (4.6 KB, 18.8 fps on the body) and left a 320 px picture on
 * an 800 px glass, which the owner called really bad, rightly.
 *
 * The quality follows the frame's size, because the node and this end both
 * refuse a preview over NL_PREVIEW_MAX_BYTES (32 KB: it is taken for the
 * photograph's stale frame), and a detailed scene at a fixed fine quality
 * goes over. Sensor scale, lower is finer. Over VF_FOCUS_BIG the next
 * frames are asked coarser, under VF_FOCUS_SMALL finer, one step at most
 * every VF_FOCUS_STEP_MS: a quality write costs the node a frame.
 *
 * Measured on the body, a ceiling in room light, 3 Mbaud: 10.8 KB a frame,
 * a period of 56 ms (18 fps): 9 ms for the node's frame, 38 on the link, 7
 * decoding. It was 100 ms until the camera tasks came off the UI's core.
 * The decode then moved to its own task and the link to 5 Mbaud, which left
 * the sensor's clock as the limit: see VF_FOCUS_PLL.
 */
#define VF_RESOLUTION_HI "640x480"
#define VF_QUALITY_FOCUS_START 16
#define VF_QUALITY_FOCUS_MIN 8
/* No coarser than the four panes' own quality. Asked to go on to 38, the
 * node sent 8.15 KB frames whose header did not parse (62867x62967) and the
 * view froze on the last good one; why is not known, so it is not asked. */
#define VF_QUALITY_FOCUS_MAX VF_QUALITY
/* The frame's size is its time on the link: 5 Mbaud moves a 9.8 KB frame
 * in 21 ms, 3 Mbaud in 34. */
#define VF_FOCUS_BIG 13000u
#define VF_FOCUS_SMALL 9500u
#define VF_FOCUS_STEP_MS 600
/* The big frame is halved into the lens's tile this often, not every frame:
 * in the one view only the measurement reads that tile, twice a second, and
 * the halving is 300 000 pixels read out of PSRAM. */
#define VF_HI_TILE_MS 250
/* While one lens is shown, the other three rest this long after a frame.
 * Nobody looks at them: the measurement reads one of them twice a second.
 * It bought 5 ms of a 100 ms period on its own; it stays because three
 * streams nobody watches are still three transfers a frame. */
#define VF_UNFOCUS_REST_MS 150

/*
 * A QVGA JPEG at this quality measures a few KB; this is generous headroom so
 * a busy frame is never truncated into a decode failure.
 *
 * The same number the node uses to decide a frame is too big to be a preview
 * at all (#208). They were 24 KB here and 32 KB there, which left a band where
 * the node kept a frame and this end dropped it - the pane blinking on a
 * camera that was working, which is what the node's guard exists to prevent.
 */
#define VF_MAX_JPEG NL_PREVIEW_MAX_BYTES

/* Older than this and a pane stops claiming to be live. */
#define VF_STALE_MS 2000

/* At most one dropped-frame line per camera per five seconds, matching the
 * timing line's cadence for the same reason. A pump runs at up to 17 Hz and
 * there are four of them, so an unthrottled line per drop is 68 a second -
 * which does not describe a fault, it destroys the ring that would have. */
/* 30 s, matching the failure throttle on the link itself. A dropped preview
 * frame is evidence and stays on the evidence channel, but four cameras at one
 * line each per 5 s is a second telemetry stream in all but name. */
#define VF_DROP_LOG_MS 30000


/* VF_CAPTURE_TIMEOUT_MS and VF_READ_TIMEOUT_MS moved to viewfinder.h: a
 * capture's viewfinder_hold() timeout is arithmetic on them (VF_HOLD_MS) and
 * has to be derived from the same numbers rather than guessed beside them. */

/* The frame on show, and the one the next decode writes. A picture is
 * published by swapping them once it is whole: with one buffer the decoder
 * wrote over a frame the UI was still drawing, and the glass showed the top
 * of one moment over the bottom of another (seen 2026-12-31). A
 * reader keeps its pointer for one draw, well inside a frame's period. */
static uint16_t *volatile s_tile[4];
static uint16_t *s_tile_next[4]; /* under s_decode_lock; NULL: decode in place */
static uint8_t *s_jpeg[4];
static jpeg_decoder_handle_t s_decoder;
static SemaphoreHandle_t s_decode_lock;
static vf_status_t s_status[4];
static int64_t s_last_frame_us[4];
static int64_t s_report_us[4]; /* throttles the per-frame timing line below */
/* Throttles the dropped-frame line, separately from s_report_us: a camera that
 * is dropping every frame never reaches the timing line at all, so sharing one
 * throttle would mean the drop line only ever appeared when the drops stopped. */
static int64_t s_drop_report_us[4];
static bool s_ready;
static volatile bool s_want_run; /* what the UI asked for */
static atomic_int s_holds;       /* outstanding viewfinder_hold() calls */
/* Pumps currently inside pump_camera(). viewfinder_hold() waits for zero.
 *
 * Atomic, not volatile. Four camera tasks increment and decrement this, and
 * they are created unpinned on a dual-core part, so two of them can execute
 * the load-add-store at the same instant; `volatile int` only stops the
 * compiler caching it. A lost increment lets hold() return while a pump is
 * still on the wire, which is the BAD_ID mid-transfer this counter exists to
 * prevent. A lost decrement leaves it stuck above zero, so every hold waits
 * out its full VF_HOLD_MS and then captures anyway - the same hazard plus a
 * 3.3 s shutter lag. */
static atomic_int s_pumping;
/* Tiles are frozen until this time; see viewfinder_review(). */
static volatile int64_t s_review_until_us;
/* The sensor quality the four pump tasks ask for. Read from the config, not a
 * constant; see vf_read_quality(). */
static volatile int s_quality = VF_QUALITY_NORMAL;
static volatile int s_focus = -1;
static uint16_t *volatile s_tile_hi; /* VF_HI_W x VF_HI_H, the focused lens's */
/* Two behind it, not one: at 28 frames a second a slow draw of the big frame
 * can outlast one period. Under s_decode_lock; NULL: decode in place. */
static uint16_t *s_tile_hi_next[2];
static volatile int s_hi_cam = -1;  /* whose frame is in it */
static volatile int64_t s_hi_us;
static int64_t s_hi_tile_us;
static volatile int s_focus_q = VF_QUALITY_FOCUS_START;
static int64_t s_focus_step_us;
/*
 * The shown lens's decode, on its own task, so the next frame is on the
 * link while this one is in the engine.
 *
 * One lens, one frame at a time: the pump reads frame N+1 into the buffer
 * the decoder is not holding. Its own staging buffer and s_jpeg_alt take
 * turns. s_alt_owner is who is writing or decoding s_jpeg_alt (cam + 1, 0
 * for nobody): the focus can move while a frame is in flight, and two
 * lenses must not both take the spare.
 *
 * A job counts in s_pumping from the hand-off to the end of the decode, so
 * viewfinder_hold() waits for it as it waits for a transfer.
 */
typedef struct {
  int cam;
  uint8_t *jpeg;
  size_t size;
  uint32_t declared;
  int64_t cap_us, xfer_us;
} vf_job_t;
static uint8_t *s_jpeg_alt;
static atomic_int s_alt_owner;
static uint8_t *volatile s_dec_buf; /* the buffer in the decoder, or NULL */
static SemaphoreHandle_t s_dec_idle;
static TaskHandle_t s_dec_task;
static vf_job_t s_job;

/*
 * The shown lens's sensor clock, as the node's PLL multiplier
 * (camsensor_set_preview_pll). With the decode on its own task the body
 * stopped being the limit and the sensor was: 17.8 frames a second on the
 * driver's clock. Measured on the D1 carrier at 5 Mbaud, 9.8 KB frames:
 *
 *    0  driver's clock, 32 MHz   56 ms   17.8 fps
 *   20  40 MHz                   45 ms   22.3 fps
 *   25  50 MHz                   36 ms   27.8 fps
 *
 * At 25 the link (21 ms) and the node (13 ms) just fit the sensor's 36 ms.
 * Fifteen screens at 25 showed no damaged column, and across thirteen
 * photographs the shown lens's exposure did not move with the clock. What
 * it costs is the longest exposure a preview frame can have, 36 ms against
 * 56: in a dim room the shown lens's preview is darker than its photograph.
 * A node older than 0.4.73 ignores the field.
 */
#define VF_FOCUS_PLL 25

void viewfinder_focus(int cam) { s_focus = (cam >= 0 && cam < 4) ? cam : -1; }

const uint16_t *viewfinder_tile_hi(int cam) {
  if (!s_ready || s_tile_hi == NULL || cam < 0 || cam != s_focus || cam != s_hi_cam) return NULL;
  if (esp_timer_get_time() - s_hi_us > (int64_t)VF_STALE_MS * 1000) return NULL;
  return s_tile_hi;
}

/* One step of the focused lens's quality, coarser (+) or finer (-). */
static void focus_quality_step(int by) {
  const int64_t now = esp_timer_get_time();
  if (now - s_focus_step_us < (int64_t)VF_FOCUS_STEP_MS * 1000) return;
  int q = s_focus_q + by;
  if (q < VF_QUALITY_FOCUS_MIN) q = VF_QUALITY_FOCUS_MIN;
  if (q > VF_QUALITY_FOCUS_MAX) q = VF_QUALITY_FOCUS_MAX;
  if (q == s_focus_q) return;
  s_focus_q = q;
  s_focus_step_us = now;
}

/* The big frame halved into the lens's tile, each pixel the mean of four. */
static void hi_to_tile(const uint16_t *hi, uint16_t *tile) {
  for (int y = 0; y < VF_H; y++) {
    const uint16_t *r0 = hi + (size_t)(2 * y) * VF_HI_W, *r1 = r0 + VF_HI_W;
    uint16_t *dst = tile + (size_t)y * VF_W;
    for (int x = 0; x < VF_W; x++) {
      uint32_t sum = ((uint32_t)r0[2 * x] | ((uint32_t)r0[2 * x] << 16)) & 0x07E0F81Fu;
      sum += ((uint32_t)r0[2 * x + 1] | ((uint32_t)r0[2 * x + 1] << 16)) & 0x07E0F81Fu;
      sum += ((uint32_t)r1[2 * x] | ((uint32_t)r1[2 * x] << 16)) & 0x07E0F81Fu;
      sum += ((uint32_t)r1[2 * x + 1] | ((uint32_t)r1[2 * x + 1] << 16)) & 0x07E0F81Fu;
      sum = (sum >> 2) & 0x07E0F81Fu;
      dst[x] = (uint16_t)(sum | (sum >> 16));
    }
  }
}
/* How many preview frames have written each camera's quality register.
 *
 * The finder passes s_quality in every NL_CMD_CAPTURE and the node's
 * handle_capture applies it, so a preview frame is a WRITE to the same sensor
 * register capture.c's NL_CMD_SENSOR cache believes it owns. This counter is
 * how capture.c notices; see viewfinder_quality_writes(). Atomic because four
 * pump tasks increment their own element while the capture task reads it. */
static atomic_uint s_quality_writes[4];

/**
 * Take shoot.previewQuality off the config.
 *
 * Called at init and on every off->on edge of viewfinder_run(), which is the
 * cheapest hook there is: the UI already calls viewfinder_run() every pass
 * with (screen == SHOOT), so the edge is exactly "the SHOOT screen just became
 * active" and costs one config read per visit rather than one per frame.
 * Changing the setting in Studio and going back to the finder therefore
 * applies it without a reboot.
 */
static void vf_read_quality(void) {
  char want[16];
  config_str_copy("shoot.previewQuality", want, sizeof want);
  int q = VF_QUALITY_NORMAL;
  if (strcmp(want, "low") == 0) q = VF_QUALITY_LOW;
  else if (strcmp(want, "high") == 0) q = VF_QUALITY_HIGH;
  if (q != s_quality) {
    klog("P4", "vf quality %d -> %d (%s)", s_quality, q, want[0] ? want : "normal");
  }
  s_quality = q;
}

bool viewfinder_ready(void) { return s_ready; }

uint32_t viewfinder_quality_writes(int cam) {
  if (cam < 0 || cam > 3) return 0;
  return (uint32_t)atomic_load(&s_quality_writes[cam]);
}

static esp_err_t grab_frame(int cam, uint8_t *buf, size_t cap, size_t *len);

esp_err_t viewfinder_grab(int cam, uint8_t *buf, size_t cap, size_t *len) {
  if (cam < 0 || cam > 3 || buf == NULL || len == NULL || cap == 0) return ESP_ERR_INVALID_ARG;
  *len = 0;
  /* Park the pumps, wait out the one on the wire, then become a pump. The
   * order is the pump tasks' own (count first, then look at the holds), so a
   * capture's hold either sees this frame counted and waits for it, or was
   * there first and this backs off before it touches the link.
   *
   * viewfinder_hold()'s wait without its log line: this runs five times a
   * second and the ring is for evidence. */
  atomic_fetch_add(&s_holds, 1);
  const int64_t deadline = esp_timer_get_time() + (int64_t)VF_HOLD_MS * 1000;
  while (atomic_load(&s_pumping) > 0 && esp_timer_get_time() < deadline) vTaskDelay(1);
  esp_err_t err = ESP_ERR_INVALID_STATE;
  if (atomic_load(&s_pumping) == 0) {
    atomic_fetch_add(&s_pumping, 1);
    if (atomic_load(&s_holds) == 1) err = grab_frame(cam, buf, cap, len);
    atomic_fetch_sub(&s_pumping, 1);
  }
  viewfinder_release();
  return err;
}

static esp_err_t grab_frame(int cam, uint8_t *buf, size_t cap, size_t *len) {
  int quality = s_quality;
  for (int attempt = 0; attempt < 3; attempt++) {
    camlink_capture_result_t res;
    /* Counted before the call, as pump_camera() does: the node writes the
     * quality register before it exposes, so a request that times out has
     * still moved it and the next photograph must send its own again. */
    atomic_fetch_add(&s_quality_writes[cam], 1u);
    if (camlink_capture_pll_ch(cam, VF_RESOLUTION, quality, 0, VF_CAPTURE_TIMEOUT_MS, &res) !=
        ESP_OK) {
      return ESP_ERR_TIMEOUT;
    }
    if (res.size == 0) {
      camlink_release_ch(cam, res.frame_id);
      return ESP_FAIL;
    }
    if (res.size > cap) {
      camlink_release_ch(cam, res.frame_id);
      /* Under four times the cap it is a preview frame with too much detail:
       * ask coarser. Larger is the photograph-sized frame a node exposes once
       * after a shot; the next one is a preview again. */
      if (res.size < 4u * cap) quality = quality + 8 > 63 ? 63 : quality + 8;
      continue;
    }
    size_t got_total = 0;
    while (got_total < res.size) {
      size_t got = 0;
      if (camlink_read_ch(cam, res.frame_id, got_total, buf + got_total, res.size - got_total,
                          VF_READ_TIMEOUT_MS, &got) != ESP_OK ||
          got == 0) {
        break;
      }
      got_total += got;
    }
    camlink_release_ch(cam, res.frame_id);
    if (got_total != res.size) return ESP_FAIL;
    *len = got_total;
    return ESP_OK;
  }
  return ESP_ERR_INVALID_SIZE;
}
/*
 * What the UI wants, which is not the same as what the finder may do.
 *
 * ui_task calls this every pass with (s_screen == SCR_SHOOT), so a hold that
 * lived in the same variable was overwritten within microseconds of being
 * taken. That is why viewfinder_hold() never demonstrably worked: a capture
 * parked the finder, the next UI pass restarted it, and the two then fought
 * over the same channel and the same node frame - the capture's chunk reads
 * interleaved with preview reads on cam1, at the finder's 600 ms timeout
 * rather than the capture's, and the transfer died.
 *
 * The wish and the veto are now separate. Only a matching release lifts a
 * hold, and viewfinder_run can be called as often as the UI likes without
 * being able to break one.
 */
/* While set, each camera rests VF_THROTTLE_MS after a frame: about 5 fps for
 * the four together instead of the link's ceiling. The conditions set it from
 * the die temperature. */
#define VF_THROTTLE_MS 200
static atomic_bool s_throttle;
void viewfinder_throttle(bool on) { atomic_store(&s_throttle, on); }

void viewfinder_run(bool on) {
  /* The rising edge only. This is called every UI pass, and re-reading the
   * config on all of them would put a mutex take and a dotted-path walk in
   * the finder's hot path for a value that can only change while the SHOOT
   * screen is not up. */
  if (on && !s_want_run) vf_read_quality();
  s_want_run = on;
}

/** The finder may pump only if the UI wants it and nothing is holding it. */
static bool vf_may_run(void) {
  return s_want_run && atomic_load(&s_holds) == 0;
}

bool viewfinder_hold(uint32_t timeout_ms) {
  const bool was = s_want_run;
  atomic_fetch_add(&s_holds, 1);
  /* Wait out any pump already talking to a node. Without this the capture
   * races the very frame it is about to invalidate. */
  const int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
  while (atomic_load(&s_pumping) > 0 && esp_timer_get_time() < deadline) {
    /* One tick, not 5 ms: at 100 Hz pdMS_TO_TICKS(5) is zero ticks and this
     * wait would spin at the caller's priority against the very pump task it
     * is waiting for. */
    vTaskDelay(1);
  }
  const uint32_t waited = (uint32_t)((esp_timer_get_time() - (deadline - (int64_t)timeout_ms * 1000)) / 1000);
  const int still = atomic_load(&s_pumping);
  if (still > 0) {
    klog("P4", "vf hold TIMED OUT after %lums, %d still pumping - capturing anyway",
         (unsigned long)waited, still);
  } else if (was) {
    klog("P4", "vf held in %lums", (unsigned long)waited);
  }
  return was;
}

void viewfinder_release(void) {
  /* The UI's wish (s_want_run) is never overwritten by a hold, so nothing to
   * put back. */
  /*
   * Decrement first, then repair, because the obvious guard is a bug.
   *
   * "if (load() > 0) fetch_sub()" is a check and an act that are separately
   * atomic and jointly are not: two releases that both observe 1 both
   * decrement and leave -1. vf_may_run() tests for exactly 0, and the guard
   * then stops any later release from bringing a negative value back up, so
   * the finder is off until the board is rebooted - which is precisely the
   * "preview got stuck" this replaced a self-healing design with.
   *
   * The old absolute assignment recovered by accident on the UI's next
   * viewfinder_run(); nothing replaced that, so the repair is explicit and
   * loud. An underflow means a release without a hold, which is a real bug
   * worth seeing rather than silently absorbing.
   */
  const int prev = atomic_fetch_sub(&s_holds, 1);
  if (prev <= 0) {
    atomic_store(&s_holds, 0);
    klog("P4", "vf release with no hold outstanding (was %d) - counter reset", prev);
  }
}

void viewfinder_review(uint32_t ms) {
  s_review_until_us = esp_timer_get_time() + (int64_t)ms * 1000;
}

const uint16_t *viewfinder_tile(int cam) {
  if (!s_ready || cam < 0 || cam > 3) return NULL;
  return s_status[cam].frames > 0 ? s_tile[cam] : NULL;
}

uint32_t viewfinder_fps_x10(int cam) {
  if (!s_ready || cam < 0 || cam > 3) return 0;
  return s_status[cam].fps_x10;
}

void viewfinder_status(int cam, vf_status_t *out) {
  if (out == NULL) return;
  if (!s_ready || cam < 0 || cam > 3) {
    memset(out, 0, sizeof *out);
    return;
  }
  *out = s_status[cam];
  if (s_status[cam].frames > 0) {
    const uint32_t age = (uint32_t)((esp_timer_get_time() - s_last_frame_us[cam]) / 1000);
    out->last_ms = age;
    if (out->state == VF_LIVE && age > VF_STALE_MS) out->state = VF_STALLED;
  }
}

const char *vf_drop_str(vf_drop_t reason) {
  switch (reason) {
    case VF_DROP_NO_LINK: return "noLink";
    case VF_DROP_EMPTY: return "empty";
    case VF_DROP_OVERSIZE: return "oversize";
    case VF_DROP_SHORT_READ: return "shortRead";
    case VF_DROP_DECODE: return "decode";
    default: return "?";
  }
}

/**
 * Count a dropped preview frame, and say so at most once every VF_DROP_LOG_MS.
 *
 * `bytes` is the frame size the NODE declared, for every reason: it is the
 * number that explains all of them. Oversize says it is too big for the
 * buffer, short read says how big the frame we lost part way through was
 * (a 24 KB frame timing out mid-transfer is contention, a 2 KB one is not),
 * and decode says how many bytes the engine refused. 0 where no frame was
 * declared.
 *
 * The counter is unconditional and costs one increment on an aligned word.
 * That is deliberate: this is the 17 Hz per camera path, and four cameras'
 * worth of snprintf is not something a preview can afford, so the FORMATTING
 * is the throttled part, not the counting. A count with no line still answers
 * the question over the wire.
 *
 * ## Why VF_DROP_NO_LINK is counted and never logged
 *
 * On a V1 body CAM2-4 are unwired, so their pumps fail every attempt. Logging
 * that would put roughly 0.6 lines a second of "the camera that was never
 * there is still not there" into a fixed-size ring - the same
 * evidence-destroying flood as the UI STALLED line this change removes, for
 * the same reason. Nothing is lost: the pane already reads NO LINK, the state
 * is already VF_NO_LINK, camera_task already logs the transition to live, and
 * the counter is on the wire for anyone who wants the number.
 *
 * The four reasons that DO log all mean the node answered and the frame still
 * failed, which is exactly the case that was indistinguishable from slow.
 *
 * Called only from that camera's own pump task, which is the only writer of
 * s_status[cam].drops.
 */
static void vf_drop(int cam, vf_drop_t reason, uint32_t bytes) {
  s_status[cam].drops[reason]++;
  if (reason == VF_DROP_NO_LINK) return;
  const int64_t now = esp_timer_get_time();
  /* The first drop always speaks. A plain elapsed test against a zero-
   * initialised stamp swallows everything in the first VF_DROP_LOG_MS of
   * uptime, and a preview failing from the moment it starts is precisely the
   * boot-window evidence this counter exists to preserve. */
  if (s_drop_report_us[cam] != 0 &&
      now - s_drop_report_us[cam] < (int64_t)VF_DROP_LOG_MS * 1000) {
    return;
  }
  s_drop_report_us[cam] = now;
  klog("P4", "cam%d vf dropped %s, %uB frame (%lu since boot)", cam + 1,
       vf_drop_str(reason), (unsigned)bytes,
       (unsigned long)s_status[cam].drops[reason]);
}

/**
 * Pull one frame from a node and decode it into that camera's tile.
 *
 * capture -> read -> release, which is the only shape the node link offers:
 * there is no streaming command, so a viewfinder is a capture loop run at a
 * frame size small enough to afford it.
 */
static bool frame_decode(int cam, uint8_t *jpeg, size_t got_total, uint32_t declared,
                         bool focus, int64_t cap_us, int64_t xfer_us);

static bool pump_camera(int cam) {
  camlink_capture_result_t res;
  /* The capture request is the sensor actually taking a picture, and the first
   * round of instrumentation left it out - which hid three quarters of the
   * frame period. It is timed here because it is the only part of a preview
   * frame whose cost depends on what the lens is pointed at. */
  const int64_t cap_start_us = esp_timer_get_time();
  /* Counted BEFORE the call, not after a success: the node applies the quality
   * as the first thing handle_capture does, so a request that then times out
   * has still moved the register. Counting only successes would let exactly
   * that frame leave a preview quality standing that no capture re-sends. */
  atomic_fetch_add(&s_quality_writes[cam], 1u);
  const bool focus = cam == s_focus && s_tile_hi != NULL;
  const int quality = focus ? s_focus_q : s_quality;
  if (camlink_capture_pll_ch(cam, focus ? VF_RESOLUTION_HI : VF_RESOLUTION, quality,
                             focus ? VF_FOCUS_PLL : 0, VF_CAPTURE_TIMEOUT_MS, &res) != ESP_OK) {
    vf_drop(cam, VF_DROP_NO_LINK, 0);
    s_status[cam].state = VF_NO_LINK;
    return false;
  }
  if (res.size == 0) {
    camlink_release_ch(cam, res.frame_id);
    /* Empty is a node that answered without exposing. */
    vf_drop(cam, VF_DROP_EMPTY, res.size);
    s_status[cam].state = VF_ERROR;
    return false;
  }
  if (res.size > VF_MAX_JPEG) {
    /*
     * Oversize is nearly always the frame the node exposed at the PHOTOGRAPH's
     * size before the mode change back to preview took: 70-130 KB, once per
     * camera after every shot. It never crosses the link - only its header
     * did - so it costs nothing to skip. It used to flip the pane to VF_ERROR
     * and return false, which put the pane into the absent-camera backoff and
     * announced "viewfinder live" again a frame later: a blink of a dead pane
     * after every photograph, on four panes. The pane keeps its last frame and
     * the next pump gets the next frame, which is the picture.
     */
    camlink_release_ch(cam, res.frame_id);
    vf_drop(cam, VF_DROP_OVERSIZE, res.size);
    /* The focused lens's own frame, too detailed at this quality. */
    if (focus && res.size < 2u * VF_MAX_JPEG) focus_quality_step(+4);
    return true;
  }

  const int64_t cap_us = esp_timer_get_time() - cap_start_us;
  /* Where this frame lands. The shown lens's last frame may still be in the
   * decoder, in this lens's own buffer: then this one goes to the spare, or,
   * if another lens has the spare, waits the few ms the decode has left. */
  uint8_t *jbuf = s_jpeg[cam];
  const bool async = focus && s_dec_task != NULL;
  if (async && s_dec_buf == s_jpeg[cam]) {
    int nobody = 0;
    if (atomic_compare_exchange_strong(&s_alt_owner, &nobody, cam + 1)) {
      jbuf = s_jpeg_alt;
    } else {
      xSemaphoreTake(s_dec_idle, portMAX_DELAY);
      xSemaphoreGive(s_dec_idle);
    }
  }
  const int64_t xfer_start_us = esp_timer_get_time();
  size_t got_total = 0;
  while (got_total < res.size) {
    size_t got = 0;
    const size_t want = res.size - got_total;
    if (camlink_read_ch(cam, res.frame_id, got_total, jbuf + got_total, want,
                        VF_READ_TIMEOUT_MS, &got) != ESP_OK ||
        got == 0) {
      break;
    }
    got_total += got;
  }
  const int64_t xfer_us = esp_timer_get_time() - xfer_start_us;
  camlink_release_ch(cam, res.frame_id);

  if (got_total != res.size) {
    if (jbuf == s_jpeg_alt) atomic_store(&s_alt_owner, 0);
    vf_drop(cam, VF_DROP_SHORT_READ, res.size);
    s_status[cam].state = VF_ERROR;
    return false;
  }
  if (async) {
    /* Hand it over and go back to the link. The wait is for the frame
     * before this one, which was given a whole transfer to decode in. */
    xSemaphoreTake(s_dec_idle, portMAX_DELAY);
    s_job = (vf_job_t){.cam = cam, .jpeg = jbuf, .size = got_total, .declared = res.size,
                       .cap_us = cap_us, .xfer_us = xfer_us};
    s_dec_buf = jbuf;
    atomic_fetch_add(&s_pumping, 1);
    xTaskNotifyGive(s_dec_task);
    return true;
  }
  return frame_decode(cam, jbuf, got_total, res.size, focus, cap_us, xfer_us);
}

static bool frame_decode(int cam, uint8_t *jpeg, size_t got_total, uint32_t declared,
                         bool focus, int64_t cap_us, int64_t xfer_us) {
  const struct { uint32_t size; } res = {declared};
  jpeg_decode_cfg_t cfg = {
      .output_format = JPEG_DECODE_OUT_FORMAT_RGB565,
        /* BGR, which in this enum means LITTLE endian, not blue-first. ESP-IDF:
   *
   *   "Enumeration for jpeg big/small endian output."
   *   JPEG_DEC_RGB_ELEMENT_ORDER_BGR  "the color component in small endian"
   *   JPEG_DEC_RGB_ELEMENT_ORDER_RGB  "the color component in big endian"
   *
   * The name reads like a channel swap and is a byte swap. With _RGB the
   * decoder wrote big-endian RGB565 into a pipeline that is little-endian
   * everywhere else - the panel is LCD_COLOR_PIXEL_FORMAT_RGB565 with
   * LCD_RGB_ELEMENT_ORDER_RGB, the PPA is PPA_SRM_COLOR_MODE_RGB565 and
   * every UI draw is a native uint16_t. Swapping the two bytes of an
   * RGB565 pixel moves the green LSBs into red and the red MSBs into
   * blue, so smooth gradients came out as hard rainbow contours over
   * correct geometry. The stored JPEG was always fine; only the screen
   * was wrong. */
      .rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
  };
  /* Which picture arrived, off its own header: the big one only for the
   * focused lens, a tile for everyone, and anything else (the frame in
   * flight when the focus moved) is skipped, the pane keeping its last. */
  jpeg_decode_picture_info_t info = {0};
  if (jpeg_decoder_get_info(jpeg, (uint32_t)got_total, &info) != ESP_OK) {
    vf_drop(cam, VF_DROP_DECODE, res.size);
    s_status[cam].state = VF_ERROR;
    return false;
  }
  const bool hi = info.width == VF_HI_W && info.height == VF_HI_H;
  if (hi ? (cam != s_focus || s_tile_hi == NULL) : (info.width != VF_W || info.height != VF_H)) {
    /* A size nobody asked for is not the frame in flight when the focus
     * moved: it is a frame that did not parse, and it is counted as one.
     * On the focused lens the quality moves off whatever made it. */
    if (!(hi || (info.width == VF_W && info.height == VF_H))) {
      vf_drop(cam, VF_DROP_DECODE, res.size);
      if (focus) focus_quality_step(-2);
    }
    return true;
  }
  uint32_t out_size = 0;
  /* One engine, four producers: the decode itself is serialised even though
   * the four transfers are not. That is the right way round - a QVGA decode
   * is a fraction of a millisecond in hardware, while a transfer is tens of
   * milliseconds, so the link is what the frame rate is made of. */
  const int64_t dec_start_us = esp_timer_get_time();
  xSemaphoreTake(s_decode_lock, portMAX_DELAY);
  uint16_t *const spare = hi ? s_tile_hi_next[0] : s_tile_next[cam];
  uint16_t *const dst = spare != NULL ? spare : hi ? s_tile_hi : s_tile[cam];
  const esp_err_t err = jpeg_decoder_process(s_decoder, &cfg, jpeg, got_total,
                                             (uint8_t *)dst,
                                             (uint32_t)(hi ? VF_HI_W * VF_HI_H * sizeof(uint16_t)
                                                           : VF_W * VF_H * sizeof(uint16_t)),
                                             &out_size);
  if (err == ESP_OK && hi) {
    /* Under the lock: the buffer is one, and a second lens given the focus
     * must not decode into it while this one is being halved. */
    const int64_t t = esp_timer_get_time();
    if (s_hi_cam != cam || t - s_hi_tile_us >= (int64_t)VF_HI_TILE_MS * 1000) {
      uint16_t *const small = s_tile_next[cam] != NULL ? s_tile_next[cam] : s_tile[cam];
      hi_to_tile(dst, small);
      if (small != s_tile[cam]) {
        s_tile_next[cam] = s_tile[cam];
        s_tile[cam] = small;
      }
      s_hi_tile_us = t;
    }
    if (spare != NULL) {
      uint16_t *const shown = s_tile_hi;
      s_tile_hi = dst;
      if (s_tile_hi_next[1] != NULL) {
        s_tile_hi_next[0] = s_tile_hi_next[1];
        s_tile_hi_next[1] = shown;
      } else {
        s_tile_hi_next[0] = shown;
      }
    }
    s_hi_cam = cam;
    s_hi_us = t;
  } else if (err == ESP_OK) {
    if (spare != NULL) {
      s_tile_next[cam] = s_tile[cam];
      s_tile[cam] = dst;
    }
    if (s_hi_cam == cam) s_hi_cam = -1;
  }
  xSemaphoreGive(s_decode_lock);
  if (err != ESP_OK) {
    vf_drop(cam, VF_DROP_DECODE, res.size);
    s_status[cam].state = VF_ERROR;
    return false;
  }
  if (hi) {
    if (res.size > VF_FOCUS_BIG) focus_quality_step(+2);
    else if (res.size < VF_FOCUS_SMALL) focus_quality_step(-1);
  }

  const int64_t now = esp_timer_get_time();
  if (hi) {
    /* Where the focused lens's period goes, on the telemetry channel. */
    static int64_t w_start, w_cap, w_xfer, w_dec, w_capmax; static int w_n, w_fast;
    if (w_start == 0) w_start = now;
    w_cap += cap_us; w_xfer += xfer_us; w_dec += now - dec_start_us; w_n++;
    if (cap_us > w_capmax) w_capmax = cap_us;
    if (cap_us < 15000) w_fast++;
    if (now - w_start > 5000000) {
      klog_tel("P4", "focus %d frames %lld ms: period %lld cap %lld (max %lld, %d ready) xfer %lld dec %lld q%d %uB",
           w_n, (now - w_start) / 1000, (now - w_start) / 1000 / w_n, w_cap / 1000 / w_n,
           w_capmax / 1000, w_fast, w_xfer / 1000 / w_n, w_dec / 1000 / w_n, s_focus_q,
           (unsigned)res.size);
      w_start = now; w_cap = w_xfer = w_dec = w_capmax = 0; w_n = w_fast = 0;
    }
  }
  if (s_status[cam].frames > 0) {
    const int64_t dt = now - s_last_frame_us[cam];
    if (dt > 0) {
      const uint32_t inst = (uint32_t)(10000000 / dt);
      /* Smoothed, because the headline number for a viewfinder is whether it
       * is usable, and a figure that jumps every frame answers nothing. */
      s_status[cam].fps_x10 = s_status[cam].fps_x10
                                  ? (s_status[cam].fps_x10 * 3 + inst) / 4
                                  : inst;
    }
  }
  s_last_frame_us[cam] = now;
  s_status[cam].frames++;
  s_status[cam].bytes = res.size;
  s_status[cam].state = VF_LIVE;

  /*
   * Where a preview frame's time actually goes, once a second per camera.
   *
   * A JPEG is as big as the scene is detailed, so moving in front of the lens
   * makes every frame bigger, and at a fixed 921600 baud - 92 KB/s once the
   * start and stop bits are paid for - a bigger frame is a slower frame. That
   * turns scene motion into a varying frame interval, which is seen as stutter
   * even when the average rate is fine. These three numbers say whether the
   * wire is the reason: bytes against xfer ms is the achieved line rate, and
   * dec ms says whether the decoder is a factor at all.
   */
  const int64_t dec_us = esp_timer_get_time() - dec_start_us;
  /* Telemetry. Four cameras at 1 Hz drowned the ring, so this was already
   * cut to one line per camera per 5 s; at 0.8 lines a second it was still
   * 77% of everything in it (#202). It is a bench number, so it lives on the
   * bench channel now and the 5 s stays for when that is switched on. */
  if (now - s_report_us[cam] >= 5000000) {
    s_report_us[cam] = now;
    klog_tel("P4", "cam%d vf %uB cap %ums xfer %ums dec %ums %u.%u fps", cam + 1,
         (unsigned)res.size, (unsigned)(cap_us / 1000), (unsigned)(xfer_us / 1000),
         (unsigned)(dec_us / 1000), (unsigned)(s_status[cam].fps_x10 / 10),
         (unsigned)(s_status[cam].fps_x10 % 10));
  }
  return true;
}

static void decode_task(void *arg) {
  (void)arg;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    const vf_job_t job = s_job;
    frame_decode(job.cam, job.jpeg, job.size, job.declared, true, job.cap_us, job.xfer_us);
    if (job.jpeg == s_jpeg_alt) atomic_store(&s_alt_owner, 0);
    s_dec_buf = NULL;
    atomic_fetch_sub(&s_pumping, 1);
    xSemaphoreGive(s_dec_idle);
  }
}

/**
 * One task per camera, and that is the entire reason this is a viewfinder.
 *
 * Pumped in a single loop, four cameras take four transfers back to back and
 * the panes update at a quarter of the rate one camera manages. Each node has
 * its own UART and its own channel mutex in cam_link, so four tasks put four
 * transfers on the wire at once and the slowest node sets the pace instead of
 * the sum of all four.
 */
/*
 * A camera that was live and has gone silent for this long gets the bank
 * cycled: the one reset the P4 has over a node, and what brings back a node
 * whose firmware has wedged or whose sensor has stopped answering. Once per
 * ten minutes at most, for the whole bank, because the other three cameras
 * pay for it with two seconds of restart.
 */
#define VF_LOST_CYCLE_MS 90000
#define VF_CYCLE_HOLDOFF_MS 600000
static int64_t s_last_bank_cycle_us;

static void camera_task(void *arg) {
  const int cam = (int)(intptr_t)arg;
  bool announced = false;
  bool was_live = false;      /* this camera has answered at least once */
  int64_t lost_since_us = 0;  /* when the current run of failures began */
  int miss = 0; /* consecutive failures, for the backoff below */
  for (;;) {
    /*
     * Claim the slot BEFORE testing whether we may run, because the reverse
     * order is a check-then-act race and it cost a bench cycle: a task that
     * had already passed the may-run test would pump AFTER hold() had seen
     * s_pumping == 0 and returned, and the capture it was protecting still
     * lost its frame. Claiming first means hold() either sees the claim and
     * waits, or clears the flag before the claim and we back out here.
     */
    atomic_fetch_add(&s_pumping, 1);
    const bool may_pump =
        vf_may_run() && esp_timer_get_time() >= s_review_until_us;
    if (!may_pump) {
      atomic_fetch_sub(&s_pumping, 1);
      /* Being held is not the camera failing. Without this the finder came
       * back from every capture already deep in the absent-camera backoff. */
      miss = 0;
      /* Idle at 100 ms when stopped, 20 ms while reviewing, so live resumes
       * promptly when the review window closes. */
      vTaskDelay(pdMS_TO_TICKS(vf_may_run() ? 20 : 100));
      continue;
    }
    const bool ok = pump_camera(cam);
    atomic_fetch_sub(&s_pumping, 1);
    if (ok && !announced) {
      announced = true;
      klog("P4", "cam%d viewfinder live", cam + 1);
    }
    /*
     * Coming back is only news if the camera was really gone.
     *
     * `announced` used to be cleared by any failed pump, and a camera dropping
     * one frame in six - the rate the bench measured on a marginal link - then
     * logged "viewfinder live" on every recovery. Across four cameras that was
     * the single largest consumer of the log ring, ahead of the timing report
     * (#202). An outage shorter than the drop throttle is a dropped frame, and
     * vf_drop() already says so.
     */
    if (!ok && announced && lost_since_us != 0 &&
        esp_timer_get_time() - lost_since_us > (int64_t)VF_DROP_LOG_MS * 1000) {
      announced = false;
    }
    if (ok) {
      was_live = true;
      lost_since_us = 0;
    } else if (was_live) {
      const int64_t now = esp_timer_get_time();
      if (lost_since_us == 0) lost_since_us = now;
      if (now - lost_since_us > (int64_t)VF_LOST_CYCLE_MS * 1000 &&
          now - s_last_bank_cycle_us > (int64_t)VF_CYCLE_HOLDOFF_MS * 1000) {
        /* This task has already dropped s_pumping, so viewfinder_hold() reads
         * the finder as idle. The cycle takes the rail off for 1.5 s and the
         * UART drivers with it: under the capture lock, so a press or a bench
         * in that time is refused as busy instead of running against a dark
         * bank. A node update does not take the capture lock; it holds the
         * finder, and vf_may_run() is what keeps the cycle off it. Busy now,
         * or held since the pump: leave the timers alone and ask again on the
         * next failed pump. */
        if (capture_lock(0)) {
          if (vf_may_run()) {
            s_last_bank_cycle_us = now;
            lost_since_us = now;
            klog("P4", "cam%d silent %d s after being live; cycling the camera bank", cam + 1,
                 VF_LOST_CYCLE_MS / 1000);
            power_cam_bank_cycle();
          }
          capture_unlock();
        }
      }
    }
    if (!ok) {
      /*
       * Back off hard on a camera that is not there, and harder the longer it
       * stays away. An absent node costs VF_CAPTURE_TIMEOUT_MS before it fails,
       * so at a flat 500 ms retry three empty channels churned the link and the
       * scheduler continuously while the one fitted camera was trying to run a
       * viewfinder - which is felt as stutter on the camera that IS there.
       *
       * Capped so that plugging a node in still feels immediate rather than
       * requiring a reboot.
       */
      if (miss < 8) miss++;
      /*
       * Retry fast the first couple of times, slowly only once the camera
       * looks genuinely absent.
       *
       * A flat 500 ms was written for a channel with nothing on it. Applied to
       * a fitted camera it is an amplifier: about one preview read in six now
       * loses bytes to a UART overrun, and each one cost 600 ms of read
       * timeout plus 500 ms of this - over a second of dead screen for a
       * single dropped frame. Measured on the bench as a rate that decayed
       * from 4.8 fps to 0.9 and recovered, over and over, while the per-frame
       * work stayed at 60 ms.
       *
       * A camera that answered moments ago is not missing, it dropped a frame.
       * Two quick retries cost almost nothing and recover it invisibly; the
       * long backoff still arrives for a channel that really is empty.
       */
      static const uint16_t backoff_ms[] = {0, 40, 120, 300, 500, 900, 1500, 2500, 2500};
      vTaskDelay(pdMS_TO_TICKS(backoff_ms[miss]));
    } else {
      miss = 0;
      /* One tick between frames. Not a rate cap - the finder is free to run as
       * fast as the link allows - just a guaranteed yield, so a fast camera can
       * never monopolise the core against the UI task that feeds the panel.
       * Throttled (the warm condition), it is a rest instead. */
      const int focus = s_focus;
      if (atomic_load(&s_throttle)) vTaskDelay(pdMS_TO_TICKS(VF_THROTTLE_MS));
      else if (focus == cam) taskYIELD();
      else if (focus >= 0) vTaskDelay(pdMS_TO_TICKS(VF_UNFOCUS_REST_MS));
      else vTaskDelay(1);
    }
  }
}

esp_err_t viewfinder_init(void) {
  if (s_ready) return ESP_OK;

  for (int i = 0; i < 4; i++) {
    s_tile[i] = heap_caps_aligned_calloc(64, 1, (size_t)VF_W * VF_H * sizeof(uint16_t),
                                         MALLOC_CAP_SPIRAM);
    if (s_tile[i] == NULL) {
      ESP_LOGE(TAG, "no room for tile %d", i);
      return ESP_ERR_NO_MEM;
    }
    s_tile_next[i] = heap_caps_aligned_calloc(64, 1, (size_t)VF_W * VF_H * sizeof(uint16_t),
                                              MALLOC_CAP_SPIRAM);
    if (s_tile_next[i] == NULL) ESP_LOGW(TAG, "no spare for tile %d: it can tear", i);
    s_status[i].state = VF_NO_LINK;
  }
  /* The focused lens's big frame. Without it the one view is the tile, as
   * it was: not a reason to have no finder. */
  s_tile_hi = heap_caps_aligned_calloc(64, 1, (size_t)VF_HI_W * VF_HI_H * sizeof(uint16_t),
                                       MALLOC_CAP_SPIRAM);
  if (s_tile_hi == NULL) ESP_LOGW(TAG, "no room for the focused lens's frame");
  for (int i = 0; i < 2 && s_tile_hi != NULL; i++) {
    s_tile_hi_next[i] = heap_caps_aligned_calloc(64, 1, (size_t)VF_HI_W * VF_HI_H * sizeof(uint16_t),
                                                 MALLOC_CAP_SPIRAM);
    if (s_tile_hi_next[i] == NULL) {
      ESP_LOGW(TAG, "no spare for the focused lens's frame: it can tear");
      break;
    }
  }
  /* A staging buffer per camera, because four transfers are in flight at
   * once and they would otherwise write over each other. The JPEG engine
   * reads these by DMA, so they want the aligned, cache-friendly allocation
   * rather than a plain malloc. */
  for (int i = 0; i < 4; i++) {
    s_jpeg[i] = heap_caps_aligned_calloc(64, 1, VF_MAX_JPEG, MALLOC_CAP_SPIRAM);
    if (s_jpeg[i] == NULL) {
      ESP_LOGE(TAG, "no room for the jpeg staging buffer %d", i);
      return ESP_ERR_NO_MEM;
    }
  }
  s_decode_lock = xSemaphoreCreateMutex();
  if (s_decode_lock == NULL) return ESP_ERR_NO_MEM;
  /* The shown lens's decoder. Without the spare buffer or the task the
   * shown lens decodes in its own pump, as the other three do. */
  if (s_tile_hi != NULL) {
    s_jpeg_alt = heap_caps_aligned_calloc(64, 1, VF_MAX_JPEG, MALLOC_CAP_SPIRAM);
    s_dec_idle = xSemaphoreCreateBinary();
  }

  /* Hardware decode. Four software JPEG streams would cost more CPU than the
   * link costs bandwidth, and the P4 has an engine for exactly this. */
  jpeg_decode_engine_cfg_t eng = {.timeout_ms = 60};
  const esp_err_t err = jpeg_new_decoder_engine(&eng, &s_decoder);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "JPEG decoder unavailable: %s", esp_err_to_name(err));
    return err;
  }

  if (s_jpeg_alt != NULL && s_dec_idle != NULL) {
    xSemaphoreGive(s_dec_idle);
    /* Its stack in PSRAM: nothing on it is read with interrupts off. */
    if (xTaskCreateWithCaps(decode_task, "vf_decode", TASK_STACK_VF_CAM, NULL, 3, &s_dec_task,
                            MALLOC_CAP_SPIRAM) != pdPASS) {
      s_dec_task = NULL;
      ESP_LOGW(TAG, "no room for the vf_decode task");
    } else {
      taskmon_register_sized("vf_decode", s_dec_task, TASK_STACK_VF_CAM);
    }
  }

  s_ready = true;
  vf_read_quality();
  ESP_LOGI(TAG, "VIEWFINDER_READY %dx%d per pane, %s q%d, hardware JPEG decode", VF_W, VF_H,
           VF_RESOLUTION, s_quality);
  for (int i = 0; i < 4; i++) {
    char name[12];
    snprintf(name, sizeof name, "vf_cam%d", i + 1);
    TaskHandle_t vh = NULL;
    /* On either core (0.4.73). They were pinned to core 1 in 0.4.28 while
     * the lost chunk tails were being chased, by a fix that commit itself
     * records as changing nothing (21 retries before, 21 after); what fixed
     * the tails was the UART's FIFO threshold. Core 1 is the UI's, at a
     * higher priority, and the one-view finder redraws 800x446 blended
     * pixels a pass: pinned beside it the shown lens's 34 ms transfer
     * measured 52 to 69 ms and its 4 ms decode 24 to 31, a 100 ms period.
     * Unpinned it is 56 ms. Twelve photographs and 1669 preview frames
     * after: every capture 4/4, no chunk retries, one short read on one
     * lens in 605 frames.
     *
     * 8 KB, not 4.
     *
     * At 4096 this overflowed and reset the board, reliably, within seconds
     * of the shoot screen appearing - reported as "going to shoot restarts
     * it". None of the big buffers are on this stack, which is what made it
     * look safe: cam_link keeps its decode storage and its transmit buffer
     * in the per-channel struct. What is on the stack is the call chain -
     * camlink_capture_ch's 768-byte response frame, the 512-byte read
     * buffer under it, the JPEG decoder's own frame - and then a log line on
     * top, because ESP_LOG formats through vsnprintf and a timeout on an
     * unwired camera is exactly when it fires. vf_cam3 went over while
     * reporting that CAM3 was not answering.
     *
     * Sized with margin rather than trimmed to fit, and registered below so
     * GET_RUNTIME_STATS reports the real high-water mark - the next change
     * to this number should come from that measurement, not from another
     * guess. */
    /*
     * Pinned to CPU1, away from the link ISRs (#158).
     *
     * camlink_init() runs from app_main on CPU0, so that core owns the four
     * UART interrupts, and the link ISR has 96 bytes of FIFO in hand - 1.04 ms at
     * 921600 baud, 0.19 ms at 5 Mbaud. jpeg_decoder_process() syncs the cache over the staging JPEG
     * and the 153 KB tile, and esp_cache_msync does that inside a critical
     * section: interrupts off on the running core for a millisecond or two.
     * With one camera that decode only ever landed on its own idle link. With
     * four, an unpinned decoder landing on CPU0 blacks out the ISR while
     * three siblings are mid-frame, and the bytes that arrive in that window
     * are gone - which is what a shortRead with crcErrors 0 is. Same fault,
     * same fix and same core as ui_task's compositor (ui.c).
     */
    /* PSRAM stack (#257): the pump reads its link and never writes flash.
     * Four of these were 32 KB of internal RAM. */
    if (xTaskCreatePinnedToCoreWithCaps(camera_task, name, TASK_STACK_VF_CAM, (void *)(intptr_t)i, 3, &vh,
                                        tskNO_AFFINITY, MALLOC_CAP_SPIRAM) != pdPASS) {
      /* Said, not swallowed: a pane whose task never started would otherwise
       * report NO LINK for a camera that is wired and answering, and the real
       * fault - no internal RAM for a stack - would be invisible. main.c logs
       * this and boots without a finder, which is a camera that still shoots. */
      ESP_LOGE(TAG, "no room for the %s task", name);
      return ESP_ERR_NO_MEM;
    }
    taskmon_register_sized(name, vh, TASK_STACK_VF_CAM);
  }
  return ESP_OK;
}
