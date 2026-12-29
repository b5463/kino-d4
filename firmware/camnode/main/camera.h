// Sensor abstraction for the camera node. Identity comes from the detected
// SCCB PID — never from a compile-time assumption (OV3660 today, OV5640_AF
// planned).
#ifndef CAMNODE_CAMERA_H
#define CAMNODE_CAMERA_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_camera.h"
#include "esp_err.h"

esp_err_t camsensor_init(void);

/** Detected sensor name ("OV3660", "OV5640", ...) or NULL when no sensor
 * answered the bus. */
const char *camsensor_name(void);
bool camsensor_detected(void);

/** Detected SCCB product id (e.g. 0x3660, 0x5640), 0 when none. */
uint16_t camsensor_pid(void);

/** True when the detected sensor model supports VCM autofocus (OV5640).
 * Says nothing about the module's AFVDD wiring — that is bench work. */
bool camsensor_autofocus_capable(void);

/** JPEG quality, esp32-camera scale (lower is better). Clamped to 5..63. */
esp_err_t camsensor_set_quality(int quality);

/** "WIDTHxHEIGHT" for the sensor's maximum JPEG frame, NULL when unknown. */
const char *camsensor_max_resolution(void);

/**
 * The capture knobs NL_CMD_SENSOR carries, one `has_` flag per field.
 *
 * A flag is what separates "leave this alone" from a real value, and every
 * one of these has a meaningful zero: aeLevel 0 is the metering target the
 * sensor boots at, denoise 0 is denoise off, sharpness 0 is neutral. Without
 * the flags a request that only wants to change the gain ceiling would drag
 * three other knobs to zero with it.
 *
 * `gain_ceiling` is an X-FACTOR (2, 4, 8, 16, 32, 64, 128), not the
 * gainceiling_t ordinal the driver takes — the wire carries the number a
 * person can reason about and camsensor_apply() does the conversion.
 *
 * `quality` is the esp32-camera scale, 5..63, LOWER is better.
 */
typedef struct {
  bool has_ae_level;
  int ae_level;      /* -2..2 */
  bool has_gain_ceiling;
  int gain_ceiling;  /* x-factor 2..128 */
  bool has_denoise;
  int denoise;       /* 0 off, 1 the sensor's automatic denoise, 2..8 stronger */
  bool has_sharpness;
  int sharpness;     /* -3..3 */
  bool has_quality;
  int quality;       /* 5..63, lower is better */
  bool has_shutter_max;
  int shutter_max_ms; /* 20..200, 0 for the frame's own limit; OV5640 only */
} camsensor_settings_t;

/**
 * Write the requested knobs into the sensor, clamped to what the detected
 * part actually accepts (ov3660.c is the reference for every range).
 *
 * Only the fields `in` flags are touched. camsensor_applied() gives the
 * node's whole last-applied set afterwards, which is what the SENSOR reply
 * and NL_CMD_STATUS both report.
 *
 * A field the driver refuses, or that the detected sensor has no setter for,
 * is left out of the last-applied set rather than recorded as a success. The
 * P4 stores this in META.JSON, so claiming a value that never reached a
 * register would put a wrong exposure in the photograph's own record.
 *
 * ESP_ERR_INVALID_STATE when no sensor answered the bus.
 */
esp_err_t camsensor_apply(const camsensor_settings_t *in);

/**
 * The sensor's two loops as registers: what the AEC/AGC and the AWB have
 * settled on, and the values a lock writes back (#263).
 *
 * OV3660: exposure is the 20-bit value in 0x3500..0x3502 (1/16 line steps,
 * carried raw), gain the 10-bit value in 0x350A..0x350B (x16), the AWB gains
 * the 12-bit values in 0x3400..0x3405 (R, G, B, 0x400 = 1.0). None of them
 * are converted: the body copies one node's registers into the other
 * three, so the units only have to agree between four of the same part.
 */
typedef struct {
  uint32_t exposure;
  uint32_t gain;
  uint32_t awb_r, awb_g, awb_b;
  bool locked;       /* the loops are frozen on written values */
} camsensor_loop_t;

/** Read the loops' current registers. ESP_FAIL when a read did not answer. */
esp_err_t camsensor_read_loop(camsensor_loop_t *out);
/** Freeze both loops on these values: AEC and AGC manual, AWB manual gains.
 * Takes effect on the next frame; camsensor_loop_changed_us() moves. ESP_FAIL
 * when a write did not answer, with both loops put back on automatic. */
esp_err_t camsensor_lock_loop(const camsensor_loop_t *in);
/** Both loops back to automatic. */
esp_err_t camsensor_unlock_loop(void);
/** esp_timer time of the last lock or unlock, 0 when never: a capture waits
 * one frame period past it, the way it does for an encoding change. */
int64_t camsensor_loop_changed_us(void);

/** The last-applied set, for NL_CMD_STATUS. All flags false until something
 * has actually been written since boot. */
void camsensor_applied(camsensor_settings_t *out);

/**
 * Switch frame size.
 *
 * Capture sizes are "1600x1200" and "2048x1536" — the KDP `Resolution` type.
 * Viewfinder sizes are "640x480", "320x240" and "160x120", which are
 * deliberately NOT on that type: they exist only to be small enough to cross
 * the node UART several times a second, and a capture must never be stored at
 * one of them.
 */
esp_err_t camsensor_set_resolution(const char *resolution);
/** Puts the sensor on the last photograph size if it is on a finder size.
 * The OV5640's focus search does not run on a finder size (focus.c). */
esp_err_t camsensor_ensure_photo_size(void);
/**
 * The sensor clock for preview frames: `mul` is the PLL multiplier, 0 for
 * the driver's own. Call after camsensor_set_resolution(), which puts the
 * driver's clock back whenever the size changes. See camera.c.
 */
esp_err_t camsensor_set_preview_pll(int mul);

/** True for the sizes that exist only to feed the viewfinder. */
bool camsensor_is_preview_resolution(const char *resolution);

/**
 * What one camsensor_capture_by() call did, in the node's own esp_timer domain.
 *
 * This exists for the stale-frame question firmware/docs/history/SYNC_FEASIBILITY.md
 * raises. With fb_count=1 the driver captures one frame after the buffer is
 * released and then stalls, so a later fb_get() can return that already-queued
 * frame immediately - a photograph of the moment after the PREVIOUS readout
 * rather than of the shutter.
 *
 * The signature is `fb_get_us` near zero with `frame_start_us` far behind the
 * request. Both are recorded here so M1 can see it on the first session
 * instead of inferring it.
 */
typedef struct {
  uint32_t duration_ms;   /* wall time inside the fetch */
  int64_t fb_get_start_us;/* node esp_timer before the call */
  int64_t fb_get_end_us;  /* node esp_timer after it returned */
  int64_t fb_get_us;      /* end - start, microseconds */
  /* camera_fb_t.timestamp: "Timestamp since boot of the first DMA buffer of
   * the frame", written by cam_start_frame() when DMA is armed. This is FRAME
   * START, not exposure start and not exposure centre - a rolling shutter
   * integrates per row. Named for what the driver documents. */
  int64_t frame_start_us;
} camsensor_timing_t;

/**
 * Fetch one JPEG frame, giving up at `deadline_us` instead of at the driver's
 * own timeout. The caller owns the buffer until camsensor_release(). `timing`
 * may be NULL.
 *
 * esp_camera_fb_get() blocks for up to 4000 ms, which is the entire budget the
 * P4 allows for a whole CAPTURE (capture.c, NODE_CAPTURE_TIMEOUT_MS). One
 * fetch could therefore use all of it and a retry could use it again, so the
 * node went on working on a photograph the body had already failed - and then
 * answered into a request nobody was listening to (#205).
 *
 * Sleeps in the driver until a frame lands, and watches the queue for the
 * last 200 ms so a frame the driver discarded can be told from no frame at
 * all (camsensor_fetch_discards()). With `watch_queue` the whole wait is
 * watched, one tick a look, so every cut frame is counted: photographs pass
 * true. Returns NULL when the deadline passes
 * first; the timing fields are still filled, so the reply can say how long
 * it waited.
 */
camera_fb_t *camsensor_capture_by(int64_t deadline_us, bool watch_queue, uint32_t *duration_ms,
                                  camsensor_timing_t *timing);

/**
 * Whether `fb` is a whole JPEG: JPEG pixel format, plausible length, SOI at
 * the front and EOI at the back.
 *
 * The node returned whatever the driver gave it and CRC'd that, so a
 * partially encoded frame arrived at the P4 "verified" - a matching checksum
 * over a truncated file. The P4 checked SOI and nobody checked EOI at all,
 * which is the marker a truncation actually removes.
 *
 * `why` is set to a short constant reason on failure and left alone on
 * success; it may be NULL.
 */
bool camsensor_jpeg_valid(const camera_fb_t *fb, const char **why);

/**
 * esp_timer time of the last register write that changes how a frame is
 * ENCODED (quality, framesize). A photograph must come from a frame armed
 * after this instant - fb->timestamp / timing.frame_start_us is in the same
 * domain - or its bottom may be quantised under two different tables. Zero
 * until the first change after boot.
 */
int64_t camsensor_encoding_changed_us(void);
void camsensor_release(camera_fb_t *fb);

/**
 * Fetch and throw away whatever frame the driver already has queued, so the
 * next camsensor_capture_by() starts a frame AFTER this call rather than
 * returning one exposed before the command arrived.
 *
 * Only fetches when the driver reports a queued frame. With the queue empty it
 * returns 0 immediately rather than blocking a whole FB_GET_TIMEOUT (4000 ms)
 * waiting for one, which would double the worst-case cost of a capture on the
 * node's single task. Returns the milliseconds it cost, so a caller can report
 * what the discard, rather than the exposure, paid for. See
 * SYNC_FEASIBILITY.md, "Stale frames". */
uint32_t camsensor_discard_queued(void);

/** Take photographs `steps` coarser than the quality asked for, in the
 * sensor's units; 0 for as asked. The finder's sizes are not affected and
 * the applied block goes on reporting what was asked (#274). */
esp_err_t camsensor_set_quality_coarser(int steps);

/** Fetches that found a frame queued and came back with none: the driver
 * discarded it, which for a JPEG means it outgrew the buffer (#274). A
 * running count; compare it across a capture. */
uint32_t camsensor_fetch_discards(void);

#endif
