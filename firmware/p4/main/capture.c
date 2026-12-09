#include "capture.h"
#include "cam_sched.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_d4v1.h"
#include "cJSON.h"
#include "clock.h"
/* storage.h already carries the card-access lock this path takes, so the
 * capture path no longer needs to know that uploads exist at all — the
 * coordination is with the *card*, not with a particular consumer of it.
 * Enqueue still arrives through capture_on_done(), the way the gallery does. */
#include "config_store.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "fw_update.h"
#include "hardware_validation.h"
#include "kdp/crc32.h"
#include "kdp_recipes.h"
#include "isr_watch.h"
#include "klog.h"
#include "meta.h"
#include "net_link.h"
#include "node_link/node_link.h"
#include "power.h"
#include "pure.h"
#include "roll_state.h"
#include "storage.h"
#include "taskmon.h"
#include "thumb.h"
#include "upload_queue.h"
#include "viewfinder.h"

static const char *TAG = "capture";

/* The trigger edge. 200 us is far longer than any receiver needs and short
 * enough to be invisible in the capture budget; it exists to be seen on a
 * scope during bring-up, not to meet a timing spec nothing implements yet. */
#define TRIGGER_PULSE_US CAPTURE_TRIGGER_PULSE_US

/* A node has to expose, encode a UXGA JPEG and answer. The bench run measured
 * 380-520 ms for that; four seconds is generous enough that a timeout means
 * something is wrong rather than merely slow. */
#define NODE_CAPTURE_TIMEOUT_MS 4000

/*
 * One chunk is 8192 B, about 89 ms of line time at 921600 baud, so this is
 * 2.8 times the cost of the thing it waits for.
 *
 * ("Eleven times" was written when this was 1000 ms and never re-derived as
 * the value came down through 400 to 250.)
 *
 * It was 4000 ms, sized on a bench run where a chunk read arrived 8075 bytes
 * of 8192 at 1528 ms and roughly every chunk needed a retry. That run has been
 * superseded: the compositor was blacking out the link ISR, and once that was
 * fixed the losses went away with it. A chunk now either arrives or is gone,
 * so a long budget only makes a doomed frame take longer to admit it - and the
 * budget is spent four times over, once per camera, on every failing capture.
 *
 * 400 ms, not 1000, since the four-camera transport bench (2026-09-02). With
 * all four channels streaming at once the RX FIFO loses the tail of a chunk
 * near the 8192-byte boundary - the historical offset-8192 loss, back under
 * concurrency: 107 of 112 READ timeouts held ~8.0-8.1 KB of the 8192 with
 * disc 0B, i.e. the node sent the chunk and the last ~120 bytes were dropped.
 * Those bytes are already gone, so the read only ever waits out the whole
 * timeout and the retry (same offset, uart flushed, node still holds the
 * frame) gets them. A chunk that does arrive does so in ~120 ms even under
 * four-way load, so 400 ms is >3x the healthy time and a lost tail now costs
 * 400 ms to retry instead of 1000 - the difference between cam2's 458 KB
 * frame finishing inside the budget and being abandoned at 98%.
 *
 * 250 since #158: a lost tail is never coming, so this timeout IS the price
 * of every retry, and the healthy chunk under four-way load measures ~120 ms
 * (latencyMaxMs 122 in CAMERA_LINK_STATS). Twice that is still a real
 * margin for a slow node; three times was paying for nothing. */
#define CHUNK_READ_TIMEOUT_MS 250

/* Attempts after the first. Two: measured captures now need zero, so this is
 * for a genuine glitch, and three attempts at CHUNK_READ_TIMEOUT_MS bounds a
 * bad chunk at 750 ms - the _Static_assert below is what holds that against
 * the frame budget. (This said "three attempts at 1000 ms bounds a bad chunk
 * at 3 s"; the timeout is 250, so the real bound is 750 ms.) */
#define CHUNK_RETRIES 2

/*
 * Total budget for one frame's transfer, and it exists for the screen.
 *
 * capture_fire holds the viewfinder for its whole duration - correctly, since
 * the node has one frame and the finder would invalidate the one being read.
 * But per-chunk retries have no collective bound: 30 chunks that each take a
 * 1000 ms timeout and two retries is 90 s, and every second of it is a
 * frozen preview and a frozen shutter. A capture that has spent this long is
 * not going to succeed; failing lets the finder and the UI have the machine
 * back, which matters more than the last attempt.
 *
 * 8 s is what a frame costs plus room to be unlucky. A 241 KB frame - the
 * largest this firmware asks for, QXGA at quality 95 - is 30 chunks, about
 * 2.7 s of line time at 921600 baud, so this is roughly 3x a full-size
 * transfer and about 15x a 50 KB one.
 *
 * It was 25 s, chosen from a run where captures took 18-35 s because roughly a
 * fifth of chunk requests lost bytes to a UART overrun; 15 s was tried then and
 * cut off captures that would have completed. That run was superseded by the
 * fix for the compositor blacking out the link ISR, which is what was causing
 * the losses. The comment there said this budget should come down once the
 * bytes stopped being lost, and it has.
 *
 * 12 s, not 8, since the four-camera transport bench (2026-09-02). 8 s was
 * sized for a single 241 KB frame; four cameras streaming at once share the
 * P4's CPU and memory bus, so one frame's own transfer runs ~4x slower in
 * wall-clock, and cam2's real scene made 458 KB frames whose healthy transfer
 * alone was ~7 s. With the tail-loss retries above that tipped three of
 * twenty sets past 8 s and cost cam2 its frame at 96-99%. 12 s is the largest
 * frame's ~7 s under four-way load plus room for a realistic run of the
 * now-cheap (400 ms) retries. A genuinely dead chunk still fails fast on
 * CHUNK_RETRIES, not on this backstop, so a doomed frame is not what waits
 * out the extra seconds. */
#define XFER_BUDGET_MS 12000

/* One bad chunk must never dominate a frame's budget: its whole worst case
 * (first try plus every retry, each bounded by the read timeout) has to stay a
 * small fraction of the per-frame budget, or a handful of bad chunks on the
 * largest frame blows it - which is exactly what the four-camera bench found
 * when the pairing was 1000 ms x 3 against 8000 ms. */
_Static_assert((CHUNK_RETRIES + 1) * CHUNK_READ_TIMEOUT_MS <= XFER_BUDGET_MS / 4,
               "a single chunk's retries must stay well inside the frame budget");

/*
 * Longest the flash is allowed to stay on.
 *
 * It is released as soon as every node reports its capture finished; this only
 * bounds the case where one never answers. At 350-500 mA the difference
 * matters to the battery.
 *
 * What the old comment did not say: this is NOT a safety bound, it is a
 * deadline. A node whose exposure and encode together exceed 900 ms has the
 * flash switched off BEFORE it exposes, and gets an underexposed frame with no
 * error anywhere - the capture succeeds and the picture is dark. Measured node
 * capture is 380-520 ms, so 900 has margin today, but NODE_CAPTURE_TIMEOUT_MS
 * allows 4000: any node that is merely slow lands in that window.
 *
 * Latent while BOARD_FLASH_EN is BOARD_GPIO_NONE - GPIO28/JP1-21 went to
 * BOARD_BTN_SHUTTER in ECN-0003, so nothing is driven. The assert below is
 * what makes it safe for the day a pin is assigned: the timeout has to cover
 * the capture the flash is lighting, or the two numbers are lying to each
 * other.
 */
#define FLASH_MAX_MS 4200

/* The flash must outlast the capture it is lighting, with margin for the
 * command's own round trip. If a future board wants a shorter flash than the
 * node's worst capture, the node timeout is what has to come down first -
 * and that needs a node-side p99, not an edit here. */
_Static_assert(FLASH_MAX_MS >= NODE_CAPTURE_TIMEOUT_MS,
               "the flash must not switch off before a slow node has exposed");

/* After switching the camera bank on, the nodes have to boot before they can
 * answer. Measured at 410 ms on the bench unit; 900 leaves margin without
 * making a first shot after an idle period feel broken. */
#define CAM_BANK_SETTLE_MS 900

#define ALL_CAMS_MASK ((1u << CAPTURE_CAMS) - 1u)

/* The largest frame a node is believed about. QXGA at quality 95 measured
 * 241 KB and a busy real scene 458 KB; 1 MiB is twice that, and a node that
 * claims more is describing a buffer it does not have (the S3 carries 8 MB of
 * PSRAM, most of it the sensor's own frame buffers). */
#define CAPTURE_MAX_JPEG (1024u * 1024u)

/* ---------------------------------------------------------------- */
/* module state                                                     */
/* ---------------------------------------------------------------- */

typedef struct {
  int cam;
  SemaphoreHandle_t go;
  uint8_t *jpeg; /* PSRAM staging for this camera's frame */
  /* Bytes staged in `jpeg`. Every worker that received a frame leaves it
   * allocated and sets this: since #158 the card is written by capture_fire
   * after the LAST transfer, not by the worker during its siblings'. */
  uint32_t jpeg_bytes;
  uint32_t transfer_crc; /* what the wire delivered, for store_frame */
  bool store_pending;    /* a staged frame capture_fire still has to write */
  /* The worker records that this camera earned its hardware-validation marks;
   * capture_fire writes them once every transfer has finished. Written by one
   * worker, read by the coordinator after the done bits, so no lock. */
  bool hwv_pending;
  /* High-water mark of this worker's stack after its last frame, bytes. */
  uint32_t stack_min;
} worker_t;

static worker_t s_worker[CAPTURE_CAMS];
/* Bit i set once cap(i+1) is actually running. See the mask check in
 * capture_fire: waiting on a worker that does not exist never returns. */
static uint32_t s_workers_ready;
/* True only once capture_init() has built the whole pipeline. See
 * capture_ready() in capture.h for what a part-built one used to do. */
static bool s_ready;
static EventGroupHandle_t s_exposed; /* bit per camera: node finished capturing */
static EventGroupHandle_t s_done;    /* bit per camera: worker is finished */
static SemaphoreHandle_t s_card;     /* one writer at a time on the card */
/*
 * One capture pipeline at a time, for EVERY kind of capture.
 *
 * Product captures (shutter, button, CAMERA_CAPTURE) and the bench captures
 * in kdp_server (CAMERA_TEST, the soak job, STORAGE_SELF_TEST, STORAGE_BENCH)
 * used to hold two different locks that never looked at each other. A node
 * holds exactly one frame and a new capture command replaces it, so a bench
 * capture landing on cam1 while a product worker was mid-transfer turned the
 * worker's next chunk read into BAD_ID. The per-channel mutex in cam_link
 * covers one request and reply, not a capture/read/release sequence.
 *
 * A binary semaphore rather than a mutex, on purpose: the soak job takes this
 * on the KDP task and gives it back from its own task when the run ends, and
 * FreeRTOS asserts when a mutex is given by a task that does not hold it.
 * Nothing here needs priority inheritance - holders are at priority 5 and 9
 * and never wait on each other. */
static SemaphoreHandle_t s_lock;
/* Who may talk to the nodes: the shutter or maintenance (cam_sched.h). The
 * struct is touched under s_sched_lock for a few instructions; a capture
 * admitted while a probe is on the wire waits on s_probe_clear, which the
 * probe's end gives exactly when the last in-flight probe returns. */
static cam_sched_t s_sched;
static SemaphoreHandle_t s_sched_lock;
static SemaphoreHandle_t s_probe_clear;
/* One in-flight probe is bounded by its own request timeout: 300 ms on an
 * absent channel, DEFAULT_TIMEOUT_MS (3000) on a present node that stopped
 * answering. Past this the capture proceeds anyway and says so; the channel
 * mutex still keeps the wire serial, so nothing can overlap. */
#define PROBE_BOUNDARY_MS 3500u
static QueueHandle_t s_requests;
static TaskHandle_t s_task;

/* Written by the coordinator before the workers are released, read by them
 * afterwards. Not locked because the release is the handoff. */
static capture_report_t *s_active;
static storage_capture_t *s_store;
static int64_t s_trigger_us;
/*
 * Sync-edge attribution bookkeeping (#165).
 *
 * s_sync_pulses counts every SYNC_OUT pulse this boot - one per grouped
 * shutter, plus any the edge bench fired. s_sync_last_seq/_pulse remember, per
 * camera, the counter it reported and the pulse count at that moment, so the
 * expected advance is the number of pulses since that camera last answered:
 * a camera that was offline for a shutter still saw that pulse. Zero until a
 * node has reported once; a node reboot re-bases it on the next shutter. */
static uint32_t s_sync_pulses;
static uint32_t s_sync_last_seq[CAPTURE_CAMS];
static uint32_t s_sync_last_pulse[CAPTURE_CAMS];
static char s_resolution[16];
static int s_sensor_quality;
/* Which camera's frame becomes THUMB.JPG. Chosen once by the coordinator
 * before any worker runs, so exactly one worker makes it and no two race for
 * the file. -1 when no camera is online, which cannot reach the workers. */
static int s_thumb_cam = -1;

static capture_report_t s_last;
static char s_device_id[20] = "kino-d4";
static volatile capture_stage_t s_stage = CAPTURE_IDLE;
/* When s_stage last moved into TRIGGERING, READING or WRITING. Written before
 * the stage, so a reader that sees the new stage sees its time. */
static volatile int64_t s_stage_us;
/* Guards s_last, and the writes of s_stage that go with it. The report is a
 * large struct copied in by the capture task and out by the UI and KDP tasks;
 * a copy that interleaves with a write is a report that never existed. */
static SemaphoreHandle_t s_last_lock;

static void last_lock(void) {
  if (s_last_lock != NULL) xSemaphoreTake(s_last_lock, portMAX_DELAY);
}

static void last_unlock(void) {
  if (s_last_lock != NULL) xSemaphoreGive(s_last_lock);
}
/* Which cameras this capture asked, and which have staged a frame so far -
 * two aligned words a UI may read from another task while the shutter is
 * open. Set once per frame by its worker, cleared at the next trigger; no
 * lock, no sequencing promise beyond "a bit set is a frame that arrived". */
static volatile uint32_t s_asked_mask;
static volatile uint32_t s_frames_in;
static volatile uint32_t s_count;
static capture_done_cb_t s_on_done[CAPTURE_MAX_LISTENERS];
static int s_listeners;

/* ---------------------------------------------------------------- */
/* small helpers                                                    */
/* ---------------------------------------------------------------- */

void capture_uuid4(char *out, size_t cap) {
  uint8_t b[16];
  esp_fill_random(b, sizeof b);
  b[6] = (b[6] & 0x0F) | 0x40;
  b[8] = (b[8] & 0x3F) | 0x80;
  snprintf(out, cap, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
           b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12],
           b[13], b[14], b[15]);
}

int capture_quality_to_sensor(int percent) { return pure_quality_to_sensor(percent); }

bool capture_parse_resolution(const char *s, uint32_t *width, uint32_t *height) {
  return pure_parse_resolution(s, width, height);
}

static uint32_t ms_since(int64_t t0) { return (uint32_t)((esp_timer_get_time() - t0) / 1000); }

/** "C1".."C4" - the contract LogSource for a per-camera log line. */
static const char *cam_tag(int cam) {
  static const char *TAGS[CAPTURE_CAMS] = {"C1", "C2", "C3", "C4"};
  return (cam >= 0 && cam < CAPTURE_CAMS) ? TAGS[cam] : "P4";
}

static void fail(capture_report_t *r, const char *code, const char *msg) {
  r->ok = false;
  r->status = "failed";
  snprintf(r->err_code, sizeof r->err_code, "%s", code);
  snprintf(r->err_msg, sizeof r->err_msg, "%s", msg);
}

/* ---------------------------------------------------------------- */
/* trigger and flash                                                */
/* ---------------------------------------------------------------- */

static bool s_gpio_ready;
/* True only when BOARD_FLASH_EN names a pin and that pin configured. With
 * BOARD_FLASH_EN == BOARD_GPIO_NONE (the pin went to the shutter, ECN-0003,
 * see board_d4v1.h) the flash request is accepted and does nothing; -1 is
 * never handed to the GPIO driver. This is the live path on D4-V1, not a
 * fallback. */
static bool s_flash_ready;

static void flash_set(int level) {
  if (s_flash_ready) gpio_set_level((gpio_num_t)BOARD_FLASH_EN, level);
}

static void gpio_setup(void) {
  if (s_gpio_ready) return;
  gpio_config_t io = {
      .pin_bit_mask = 1ULL << BOARD_SYNC_OUT,
      .mode = GPIO_MODE_OUTPUT,
      .pull_up_en = GPIO_PULLUP_DISABLE,
      .pull_down_en = GPIO_PULLDOWN_DISABLE,
      .intr_type = GPIO_INTR_DISABLE,
  };
  if (gpio_config(&io) != ESP_OK) {
    ESP_LOGE(TAG, "cannot drive sync GPIO%d", BOARD_SYNC_OUT);
    return;
  }
  gpio_set_level(BOARD_SYNC_OUT, 0);
  s_gpio_ready = true;

  /* Decided by the preprocessor, not at runtime, because the pin number is a
   * compile-time constant either way. On D4-V1 it is BOARD_GPIO_NONE (-1)
   * since ECN-0003, and `1ULL << -1` is a negative shift count: an error as a
   * constant expression and a -Wshift-count-negative warning even in a branch
   * that provably never runs. The #if keeps that expression out of the
   * translation unit entirely rather than dressing it up in a variable. */
#if BOARD_FLASH_EN == BOARD_GPIO_NONE
  ESP_LOGW(TAG, "flash unassigned: no P4 pin for FLASH_EN since ECN-0003, requests are no-ops");
#else
  io.pin_bit_mask = 1ULL << BOARD_FLASH_EN;
  if (gpio_config(&io) != ESP_OK) {
    ESP_LOGE(TAG, "cannot drive flash GPIO%d", BOARD_FLASH_EN);
    return;
  }
  gpio_set_level((gpio_num_t)BOARD_FLASH_EN, 0);
  s_flash_ready = true;
#endif
}

/** Decide whether this shot uses the flash. */
static bool flash_wanted(const char *mode) {
  const char *how = config_str("shoot.flashMode", "auto");
  if (strcmp(how, "off") == 0) return false;
  if (strcmp(how, "on") == 0) return true;
  /* "auto" has nothing to be automatic about: the D4 V1 has no ambient light
   * sensor and the viewfinder's metering is a preview average on one camera,
   * not a photometric reading. Rather than guess, auto defers to the mode's
   * own switch, which is a decision someone actually made. */
  if (strcmp(mode, "quad") == 0) return config_bool("quad.flash", false);
  return config_bool("wiggle.flash", false);
}

static void trigger_pulse(void) {
  if (!s_gpio_ready) return;
  gpio_set_level(BOARD_SYNC_OUT, 1);
  esp_rom_delay_us(TRIGGER_PULSE_US);
  gpio_set_level(BOARD_SYNC_OUT, 0);
  s_sync_pulses++;
}

esp_err_t capture_sync_pulse(void) {
  if (!s_gpio_ready) return ESP_ERR_INVALID_STATE;
  /* Never inside a capture: the pulse itself is harmless, but a bench that
   * fired one mid-shutter would put an extra generation between a camera's
   * reply and the next, which is exactly the confusion this bench exists to
   * remove. */
  if (!capture_lock(0)) return ESP_ERR_INVALID_STATE;
  trigger_pulse();
  capture_unlock();
  return ESP_OK;
}

/* ---------------------------------------------------------------- */
/* one camera's frame                                               */
/* ---------------------------------------------------------------- */

/** `v` brought inside [lo, hi]. For values that arrive from NVS or the wire. */
static int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void frame_failf(capture_frame_t *f, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(f->err, sizeof f->err, fmt, ap);
  va_end(ap);
  f->ok = false;
}

/**
 * The same, plus the KDP error code this failure IS.
 *
 * `code` must be a string literal: the report outlives every stack this is
 * called from. See capture_frame_t.fail_code - CAPTURE_FAILED used to be the
 * only name a client ever saw for four distinct faults the contract already
 * has codes for.
 */
static void frame_fail_codef(capture_frame_t *f, const char *code, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(f->err, sizeof f->err, fmt, ap);
  va_end(ap);
  f->fail_code = code;
  f->ok = false;
}

/** Write one staged frame to the card. Called by capture_fire after the last
 * transfer (#158), never while a sibling is still receiving. */
static void store_frame(int cam, capture_frame_t *f, const uint8_t *jpeg, uint32_t size,
                        uint32_t transfer_crc) {
  const int64_t t0 = esp_timer_get_time();
  /* One writer at a time: the capture folder has a single open file handle.
   * The writes are serial now anyway; the lock stays because CAMERA_TEST and
   * the bench paths reach the same folder. */
  xSemaphoreTake(s_card, portMAX_DELAY);

  esp_err_t err = storage_capture_frame_begin(s_store, cam);
  if (err == ESP_OK) {
    err = storage_capture_append(s_store, jpeg, size);
    if (err == ESP_OK) {
      err = storage_capture_frame_end(s_store);
    } else {
      /* A short fwrite, so the bytes on the card are the front of a JPEG and
       * nothing else. This used to call frame_end() here as well - which closed
       * the file cleanly, set the frame's written bit, and left the stub on the
       * card. META.JSON then listed a frame that is half a picture, and every
       * reader of the capture believed it. Abandon closes the handle, which is
       * what the old code was right to care about, and takes the file with it. */
      storage_capture_frame_abandon(s_store);
    }
  }
  xSemaphoreGive(s_card);

  if (err != ESP_OK) {
    /* SD_WRITE_FAILED, not CAPTURE_FAILED: the frames were transferred and
     * checksummed and the card is what refused them. Reporting a card fault
     * under the name used for a dead camera link sends the operator to the
     * wrong end of the machine. */
    frame_fail_codef(f, "SD_WRITE_FAILED", "card write failed");
    return;
  }
  f->write_ms = ms_since(t0);

  /*
   * No read-back CRC. This used to reopen C%d.JPG and storage_file_crc32() the
   * whole file, which cost 40-75 ms per frame - 160-300 ms across four - inside
   * the shutter, and did it as four concurrent freads against the same card
   * while sibling cameras were still writing to it.
   *
   * It proved nothing the two checks either side had not already proved: the
   * transfer CRC was compared against the node's own CRC in do_frame before
   * this function is reached, and storage_capture_frame_end() reports what
   * fwrite, fflush and fclose returned - FatFs commits the file in f_close -
   * which is what actually catches a card that dropped the write. A read-back over the same FAT driver and the same block cache that
   * just wrote the bytes is not an independent witness of them.
   *
   * f->crc keeps its meaning: on a successful write the stored bytes are the
   * transferred bytes, so it is the same 32-bit value the read-back produced.
   * crc_match is true because do_frame returns on a transfer/node mismatch
   * and on a reply with no CRC at all, and never calls this.
   */
  f->crc = transfer_crc;
  f->crc_match = true;
  f->ok = true;
}

/* True when NL_CMD_SENSOR has put a JPEG quality into this camera and owns
 * the register; defined below with the sensor cache it reads. */
static bool sensor_owns_quality(int cam);

static void do_frame(worker_t *w) {
  const int cam = w->cam;
  capture_frame_t *f = &s_active->cam[cam];

  const int64_t dispatch_us = esp_timer_get_time();
  f->dispatch_us = dispatch_us;
  f->fire_us = (int32_t)(dispatch_us - s_trigger_us);
  camlink_capture_result_t cap;
  /*
   * What this CAPTURE carries as `quality`, and what META will say it was
   * encoded at. One decision, in pure.c, because the two must not drift.
   *
   * NL_CMD_SENSOR owns the register once it has applied a quality to this
   * camera: a CAPTURE that also carried `quality` overwrote the look's value
   * with the mode default an instant before the exposure. Passing 0 makes
   * camlink_capture_ch omit the field entirely and the node's handle_capture
   * leaves the sensor alone. Before the first successful apply - or after a
   * node reset, or after the viewfinder wrote the register (see
   * apply_sensor_settings) - the CAPTURE carries the mode default exactly as
   * it always did, and then THAT is what the frame was encoded at, so it is
   * what f->sensor records rather than the standing value it just replaced.
   */
  int cap_quality = 0, record_quality = 0;
  pure_frame_quality(sensor_owns_quality(cam),
                     f->sensor.has_quality ? f->sensor.quality : 0, s_sensor_quality,
                     &cap_quality, &record_quality);
  f->sensor.has_quality = record_quality > 0;
  f->sensor.quality = record_quality;
  esp_err_t err = camlink_capture_ch(cam, s_resolution, cap_quality,
                                     NODE_CAPTURE_TIMEOUT_MS, &cap);
  /* Release the flash as soon as this node is done exposing, whatever the
   * outcome — a node that failed is not going to expose again this shot. */
  xEventGroupSetBits(s_exposed, 1u << cam);

  if (err == ESP_ERR_TIMEOUT) {
    /*
     * Release the frame, even with no id to name it by.
     *
     * This was the one exit of six that issued no camlink_release_ch(): the
     * CAPTURE never answered, so no frame_id exists. But the node is
     * single-threaded and still finishing that capture, and when it does it
     * holds the frame buffer - the state that made this camera read offline
     * on the NEXT capture, because the P4's CAPTURE arrived while a frame was
     * held and the node's implicit release raced its own encode.
     *
     * RELEASE with no frameId is what node_server.c handle_release()
     * documents as the unconditional case, kept for exactly this. It queues
     * behind whatever the node is doing and is answered when that lands.
     * Bounded at NODE_CAPTURE_TIMEOUT_MS rather than the link default: the
     * node has just proved it can be slow, and this runs on a worker after
     * the capture has already failed.
     */
    const esp_err_t rel = camlink_release_held_ch(cam, NODE_CAPTURE_TIMEOUT_MS);
    if (rel != ESP_OK) {
      klog(cam_tag(cam), "release after capture timeout failed: %s", esp_err_to_name(rel));
    }
    frame_fail_codef(f, "TRANSFER_TIMEOUT", "no answer in %d ms", NODE_CAPTURE_TIMEOUT_MS);
    return;
  }
  if (err != ESP_OK) {
    frame_failf(f, "node refused the capture");
    return;
  }
  if (cap.size < 4 || cap.size > CAPTURE_MAX_JPEG) {
    /* Both ends. The size is the node's JSON, and without the upper bound a
     * value near 4 GB wraps the 64-byte rounding below into a tiny staging
     * buffer that the chunk loop then writes past for the rest of the frame. */
    camlink_release_ch(cam, cap.frame_id);
    frame_failf(f, "node reported an implausible %lu B", (unsigned long)cap.size);
    return;
  }
  f->node_ms = cap.duration_ms;
  /* The node's own view, for the stale-frame check. Node esp_timer domain:
   * comparable only against other figures from the SAME node. */
  f->node_fb_get_us = cap.fb_get_us;
  f->node_frame_start_us = cap.frame_start_us;
  f->node_frame_age_us = cap.frame_age_us;
  /* The node's own verdict on whether this frame was armed after its shutter
   * (#7). Recorded, not corrected: the frame is a real photograph and the
   * moment is not repeatable, so the answer is to label it. Logged here too,
   * because a card read after the party is not when this should be found. */
  f->frame_fresh = cap.frame_fresh;
  f->freshness_retries = cap.freshness_retries;
  if (!cap.frame_fresh) {
    klog(cam_tag(cam), "frame NOT fresh: armed before the shutter, %lu node retries",
         (unsigned long)cap.freshness_retries);
  }
  /* This frame against the common edge (#165). Attribution is by generation,
   * never by timestamp proximity: the node's counter must have moved by
   * exactly one since its last reply to us. The rule lives in pure.c so the
   * host tests hold it. */
  /* Pulses fired since this camera last answered: 1 normally, more when it was
   * offline or silent for a shutter. It saw those pulses either way. */
  const uint32_t expected = s_sync_pulses - s_sync_last_pulse[cam];
  f->sync_class = pure_sync_classify(s_sync_last_seq[cam], cap.sync_seq, expected, cap.has_sync,
                                     cap.sync_to_cmd_us);
  f->sync_seq = cap.sync_seq;
  f->sync_edge_us = cap.has_sync ? cap.sync_edge_us : 0;
  f->sync_to_cmd_us = cap.has_sync ? cap.sync_to_cmd_us : 0;
  f->sync_to_frame_us = cap.has_sync ? cap.sync_to_frame_us : 0;
  f->frame_before_edge = cap.has_sync && cap.sync_to_frame_us < 0;
  s_sync_last_seq[cam] = cap.sync_seq;
  s_sync_last_pulse[cam] = s_sync_pulses;

  /*
   * The stale-frame signature, flagged the moment it appears rather than left
   * for someone to notice in a table. firmware/SYNC_FEASIBILITY.md predicts
   * that with fb_count=1 a capture after a release returns an ALREADY QUEUED
   * frame instantly - a photograph of the moment after the previous readout.
   *
   * Threshold: a genuinely fresh frame costs roughly one frame period, derived
   * at ~112 ms for UXGA. 20 ms is comfortably below any real capture and
   * comfortably above scheduling noise. Logged, never corrected here: M1
   * confirms the behaviour on hardware before the lifecycle is touched.
   */
  if (cap.fb_get_us > 0 && cap.fb_get_us < 20000) {
    klog(cam_tag(cam), "STALE? fb_get %lld us, frame %lld us before command",
         (long long)cap.fb_get_us, (long long)cap.frame_age_us);
  }

  /*
   * 64-byte aligned, and rounded up to a whole 64 bytes.
   *
   * This buffer is not only staging: the thumbnail camera's copy is handed
   * straight to thumb_write(), which passes it to jpeg_decoder_process() as
   * bit_stream. A plain heap_caps_malloc lands on 64 bytes about one time in
   * sixteen in PSRAM, and thumb.c records what that cost - ESP_ERR_INVALID_ARG
   * on essentially every capture this firmware ever took. The size is rounded
   * for the same reason the alignment exists: the cache-line checks are on the
   * address and the length both.
   *
   * Allocated this way for all four cameras rather than only the thumbnail
   * one: which camera that is depends on a config string, and a buffer that is
   * correct only when the setting has not changed is a defect waiting for the
   * setting to change. Paired with heap_caps_free below and at `finish`.
   */
  const size_t staged = ((size_t)cap.size + 63u) & ~(size_t)63u;
  w->jpeg = heap_caps_aligned_alloc(64, staged, MALLOC_CAP_SPIRAM);
  if (w->jpeg == NULL) {
    camlink_release_ch(cam, cap.frame_id);
    frame_failf(f, "no room to stage %lu B", (unsigned long)cap.size);
    return;
  }

  const int64_t t_xfer = esp_timer_get_time();
  uint32_t crc = kdp_crc32_begin();
  uint32_t offset = 0;
  while (offset < cap.size) {
    if (ms_since(t_xfer) > XFER_BUDGET_MS) {
      klog(cam_tag(cam), "transfer gave up at %lu of %lu B after %ums",
           (unsigned long)offset, (unsigned long)cap.size, (unsigned)ms_since(t_xfer));
      frame_fail_codef(f, "TRANSFER_TIMEOUT", "transfer over budget at %lu%% of %lu B",
                       (unsigned long)((uint64_t)offset * 100 / cap.size),
                       (unsigned long)cap.size);
      heap_caps_free(w->jpeg);
      w->jpeg = NULL;
      camlink_release_ch(cam, cap.frame_id);
      return;
    }
    size_t want = cap.size - offset;
    if (want > NL_CHUNK_MAX) want = NL_CHUNK_MAX;
    size_t got = 0;
    const int64_t t_chunk = esp_timer_get_time();
    /*
     * Retry the chunk, because a lost byte is not a lost frame.
     *
     * There is no hardware flow control on this link - RTS and CTS are not
     * wired - so at 921600 baud a long enough interrupt-disabled window
     * overflows the RX FIFO and the bytes are simply gone. cam_link now
     * reports that as a UART overrun rather than leaving it to look like a
     * silent node. It is transient and load-dependent: the same size through
     * kdp_server's loop transfers cleanly, so the wire and the node are fine.
     *
     * A READ is addressed by offset and the node holds the frame until it is
     * released, so the remedy is simply to ask again for the same range. This
     * is what makes a four-camera capture survivable: four concurrent
     * transfers is four times the exposure to a window that only has to
     * happen once to kill a whole frame.
     *
     * Deliberately NOT added to CAMERA_TEST. That path is the bench control
     * for raw link behaviour, and retrying there would hide the very faults
     * it exists to measure.
     */
    esp_err_t rerr = ESP_FAIL;
    for (int attempt = 0; attempt <= CHUNK_RETRIES; attempt++) {
      got = 0;
      rerr = camlink_read_ch(cam, cap.frame_id, offset, w->jpeg + offset, want,
                             CHUNK_READ_TIMEOUT_MS, &got);
      if (rerr == ESP_OK && got > 0) break;
      /* Counted on every failed attempt, including the last one. It used to be
       * incremented only when another attempt was going to follow, so the case
       * that matters most - a chunk that failed all three ways and killed the
       * frame - reported two failures instead of three. */
      f->chunk_retries++;
      /* The link's own counter, which was permanently 0 while this policy
       * fired: cam_link cannot see a retry because it is asked for one
       * request at a time, so the caller reports it. Without this
       * CameraLinkStats.retries published 0 and GET_RUNTIME_STATS made a link
       * needing two retries a frame look identical to a clean one. */
      camlink_note_retry_ch(cam);
      if (attempt < CHUNK_RETRIES) {
        klog(cam_tag(cam), "chunk at %lu failed (%s), retry %d of %d",
             (unsigned long)offset, esp_err_to_name(rerr), attempt + 1, CHUNK_RETRIES);
      }
    }
    if (rerr != ESP_OK || got == 0) {
      /* Where it stopped separates a dead link from a slow one. */
      klog(cam_tag(cam), "chunk FAILED at offset %lu want %u after %d attempts, %ums",
           (unsigned long)offset, (unsigned)want, CHUNK_RETRIES + 1,
           (unsigned)ms_since(t_chunk));
      frame_fail_codef(f, "TRANSFER_TIMEOUT",
                       "link died at %lu%% of %lu B after %d attempts",
                       (unsigned long)((uint64_t)offset * 100 / cap.size),
                       (unsigned long)cap.size, CHUNK_RETRIES + 1);
      heap_caps_free(w->jpeg);
      w->jpeg = NULL;
      camlink_release_ch(cam, cap.frame_id);
      return;
    }
    crc = kdp_crc32_update(crc, w->jpeg + offset, got);
    offset += got;
  }
  f->transfer_ms = ms_since(t_xfer);
  camlink_release_ch(cam, cap.frame_id);

  const uint32_t transfer_crc = kdp_crc32_final(crc);
  char transfer_hex[12];
  snprintf(transfer_hex, sizeof transfer_hex, "%08lx", (unsigned long)transfer_crc);
  /* A reply with no crc32 is a frame nothing checked. It used to pass as a
   * match and mark the transfer validated; every node firmware sends one. */
  if (cap.crc32[0] == '\0' || strcmp(transfer_hex, cap.crc32) != 0) {
    frame_fail_codef(f, "TRANSFER_CRC_MISMATCH", "link corrupted the frame (%s vs %s)",
                     transfer_hex, cap.crc32[0] != '\0' ? cap.crc32 : "no node CRC");
    heap_caps_free(w->jpeg);
    w->jpeg = NULL;
    return;
  }
  if (w->jpeg[0] != 0xFF || w->jpeg[1] != 0xD8) {
    frame_fail_codef(f, "JPEG_INVALID", "not a JPEG — no SOI marker");
    heap_caps_free(w->jpeg);
    w->jpeg = NULL;
    return;
  }
  /*
   * EOI as well as SOI, because SOI is the marker a truncation KEEPS.
   *
   * A frame cut off at 90% still starts FFD8; what it loses is the FFD9 at the
   * end. Nobody checked for it - not the node (which CRC'd whatever the driver
   * gave it) and not here - so a partially encoded frame reached the card with
   * a matching checksum on both ends. The node now validates before it CRCs;
   * this is the P4's half, and it also catches a transfer that ended early
   * with a CRC the node never reported.
   *
   * Searched over the last 64 bytes rather than pinned to the final two: the
   * sensor's DMA writes in bursts and drivers pad the tail, so the strict test
   * rejects good frames.
   */
  {
    const size_t back = cap.size < 64u ? cap.size : 64u;
    bool eoi = false;
    for (size_t i = cap.size - back; i + 1 < cap.size; i++) {
      if (w->jpeg[i] == 0xFF && w->jpeg[i + 1] == 0xD9) {
        eoi = true;
        break;
      }
    }
    if (!eoi) {
      frame_fail_codef(f, "JPEG_INVALID", "truncated JPEG — no EOI in the last %u B",
                       (unsigned)back);
      heap_caps_free(w->jpeg);
      w->jpeg = NULL;
      return;
    }
  }
  f->bytes = cap.size;

  /*
   * Staged, not stored (#158). The frame stays in PSRAM and capture_fire
   * writes it to the card once EVERY transfer has finished - see the store
   * loop past the done bits. Writing it here, while up to three siblings were
   * still receiving, was measured to cost them the tails of their chunks: the
   * 1 ms probe in isr_watch.c recorded 1.6-2.7 ms interrupt gaps under this
   * worker's card writes on every capture, and the RX FIFO cannot ride out a
   * gap that long at any interrupt threshold. The thumbnail and the
   * hardware-validation marks were already deferred for the same reason;
   * the frame write was the last thing left inside the window.
   *
   * capture_fire frees the buffer at `finish` on every path, including the
   * ones that never reach the store loop.
   */
  w->jpeg_bytes = cap.size;
  w->transfer_crc = transfer_crc;
  w->store_pending = true;
  /* Four workers at one priority set bits in this word; a plain |= can lose
   * one, and that lens's cell never shows its frame as in. */
  __atomic_fetch_or(&s_frames_in, 1u << w->cam, __ATOMIC_RELAXED);
}

static void worker_task(void *arg) {
  worker_t *w = arg;
  for (;;) {
    xSemaphoreTake(w->go, portMAX_DELAY);
    do_frame(w);
    w->stack_min = (uint32_t)uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t);
    xEventGroupSetBits(s_done, 1u << w->cam);
  }
}

/* ---------------------------------------------------------------- */
/* META.JSON                                                        */
/* ---------------------------------------------------------------- */

_Static_assert(sizeof(((capture_report_t *)0)->roll_id) == ROLL_ID_LEN,
               "capture_report_t.roll_id must hold a full roll id");

void capture_meta_json(const capture_report_t *r, void *cjson_object) {
  meta_build_capture(r, s_device_id, cjson_object);
}

/* ---------------------------------------------------------------- */
/* the capture itself                                               */
/* ---------------------------------------------------------------- */

/* When this path last watched the camera bank come up, on the P4's monotonic
 * clock. 0 means it has never seen the transition. */
static int64_t s_bank_up_us;

/* One lens, at the rate its channel listens on after a dark bank (the
 * default), lifted to the wanted rate when it answers: what the sweep's
 * ladder does, done here because the sweep's probes yield to a capture in
 * progress (cam_sched) and would wait for this very capture to end. */
static bool wake_lens(int i, uint32_t probe_ms) {
  if (camlink_hello_ch_timeout(i, probe_ms) != ESP_OK) return false;
  const uint32_t want = camlink_wanted_baud();
  if (camlink_baud_ch(i) != want) (void)camlink_set_baud_ch(i, want);
  return true;
}

/** Make sure the cameras have power and have finished booting. */
static bool cams_powered(void) {
  power_activity();
  power_state_t p;
  power_get(&p);
  /* Already up before this capture was even asked for, so the nodes booted
   * some time ago and there is nothing to settle. */
  if (p.cam_bank_on) return true;

  /* The bank comes back on because the activity above reset the idle timer,
   * but the power task only re-evaluates twice a second and the nodes then
   * have to boot. Waiting here is what makes the first press after an idle
   * period take a picture instead of reporting four dead cameras. */
  klog("P4", "waking the camera bank for a capture");
  for (int i = 0; i < 20 && !p.cam_bank_on; i++) {
    vTaskDelay(pdMS_TO_TICKS(50));
    power_get(&p);
    if (p.cam_bank_on) s_bank_up_us = esp_timer_get_time();
  }
  if (!p.cam_bank_on) return false;

  /* The rail is up; the nodes boot (about a second on the D1 stack) and
   * come up at 921600. Ask each silent channel itself, every 150 ms, until
   * all four answer, or 2 s after the first did, or 8 s have gone: a flat
   * 0.9 s settle asked before they were up, and waiting on the sweep
   * waited on a sweep that was waiting on this capture (0.4.69 bench). */
  {
    const int64_t t0 = esp_timer_get_time();
    int64_t first_us = 0;
    uint8_t up = camlink_online_mask() & 0xFu;
    while (up != 0xFu) {
      for (int i = 0; i < CAPTURE_CAMS; i++) {
        if ((up & (1u << i)) == 0 && wake_lens(i, 300)) up |= 1u << i;
      }
      const int64_t now = esp_timer_get_time();
      if (up != 0 && first_us == 0) first_us = now;
      if (up == 0xFu || now - t0 >= 8000000LL || (first_us != 0 && now - first_us >= 2000000LL)) break;
      vTaskDelay(pdMS_TO_TICKS(150));
    }
    if (up == 0) {
      klog("P4", "no lens answered within 8 s of the rail");
      return false;
    }
    klog("P4", "%d lens(es) back %lu ms after the rail", __builtin_popcount(up),
         (unsigned long)ms_since(t0));
  }

  /* Only what is left of the settle.
   *
   * s_bank_up_us is stamped in the poll above at the moment the rail was first
   * seen up, so this pays the remainder of the nodes' boot time rather than a
   * flat 900 ms on top of however long the poll already took. Stamping it here
   * instead - which an earlier version did - makes up_ms always zero and the
   * subtraction dead. */
  const uint32_t up_ms = s_bank_up_us > 0 ? ms_since(s_bank_up_us) : 0;
  if (up_ms < CAM_BANK_SETTLE_MS) vTaskDelay(pdMS_TO_TICKS(CAM_BANK_SETTLE_MS - up_ms));
  return true;
}

static void sched_take(void) {
  if (s_sched_lock != NULL) xSemaphoreTake(s_sched_lock, portMAX_DELAY);
}
static void sched_give(void) {
  if (s_sched_lock != NULL) xSemaphoreGive(s_sched_lock);
}

bool capture_lock(uint32_t timeout_ms) {
  if (s_lock == NULL) return false;
  if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) return false;
  /* s_lock is the exclusion; the scheduler is told so probes stop beginning.
   * Admission cannot fail here - s_lock guarantees no other capture is
   * active - so the answer is not consulted. */
  sched_take();
  (void)cam_sched_capture_admit(&s_sched);
  sched_give();
  return true;
}

void capture_unlock(void) {
  sched_take();
  cam_sched_capture_done(&s_sched);
  sched_give();
  if (s_lock != NULL) xSemaphoreGive(s_lock);
}

bool capture_probe_begin(int cam) {
  if (s_sched_lock == NULL) return false;
  sched_take();
  const bool go = cam_sched_probe_begin(&s_sched, cam);
  sched_give();
  return go;
}

void capture_probe_end(int cam) {
  if (s_sched_lock == NULL) return;
  sched_take();
  const bool wake = cam_sched_probe_end(&s_sched, cam);
  sched_give();
  if (wake && s_probe_clear != NULL) xSemaphoreGive(s_probe_clear);
}

void capture_sched_stats(uint32_t *probes_run, uint32_t *probes_deferred,
                         uint32_t *capture_waits) {
  sched_take();
  if (probes_run != NULL) *probes_run = s_sched.probes_run;
  if (probes_deferred != NULL) *probes_deferred = s_sched.probes_deferred;
  if (capture_waits != NULL) *capture_waits = s_sched.capture_waits;
  sched_give();
}

/* An admitted capture lets a probe already on the wire reach its boundary,
 * and waits for nothing else: no probe can begin once capture_lock() is held.
 * Returns how long it waited. */
static uint32_t wait_for_probe_boundary(void) {
  const int64_t t0 = esp_timer_get_time();
  for (;;) {
    sched_take();
    const bool ready = cam_sched_capture_ready(&s_sched);
    if (ready) cam_sched_capture_started(&s_sched);
    sched_give();
    if (ready) break;
    const uint32_t waited = ms_since(t0);
    if (waited >= PROBE_BOUNDARY_MS) {
      klog("P4", "a node probe overran its boundary (%lu ms); capturing anyway",
           (unsigned long)waited);
      sched_take();
      cam_sched_capture_started(&s_sched);
      sched_give();
      break;
    }
    /* A stale give (a probe that ended after the loop already saw ready) only
     * costs one more pass through the check above. */
    if (s_probe_clear != NULL) {
      xSemaphoreTake(s_probe_clear, pdMS_TO_TICKS(PROBE_BOUNDARY_MS - waited));
    } else {
      vTaskDelay(pdMS_TO_TICKS(10));
    }
  }
  return ms_since(t0);
}

/* ---------------------------------------------------------------- */
/* sensor settings, applied before the trigger                      */
/* ---------------------------------------------------------------- */

/*
 * What one NL_CMD_SENSOR round trip costs, and why the budget is what it is.
 *
 * The request is at most 72 bytes of JSON and the reply about 90, plus 18
 * bytes of KDP framing each way: call it 200 bytes. At 921600 baud, 8N1, ten
 * bits per byte, that is 92160 B/s - so the wire time is about 2.2 ms per
 * camera, and four cameras is under 10 ms of a capture that takes seconds.
 * The node's own work is five SCCB register blocks, sub-millisecond.
 *
 * 500 ms is therefore not a transfer budget, it is a "this node has stopped
 * answering" budget - two hundred times the cost of the thing it waits for.
 * Nothing else is on the wire at this point: the viewfinder is held and the
 * workers have not been released. Past this the capture goes ahead with the
 * sensor as it was, which is the whole failure policy for this command.
 */
#define SENSOR_APPLY_TIMEOUT_MS 500

/* What was last ASKED of each node, so a capture that changes nothing sends
 * nothing, and what the node last reported it ACCEPTED, which is what
 * META.JSON carries. The two are kept apart on purpose: the node snaps a
 * gainCeiling of 12 to 8X, and caching the snapped value would make the next
 * capture ask for 12 again on a sensor already holding it. */
static camlink_sensor_t s_sensor_sent[CAPTURE_CAMS];
static camlink_sensor_t s_sensor_state[CAPTURE_CAMS];

static bool sensor_owns_quality(int cam) {
  return cam >= 0 && cam < CAPTURE_CAMS && s_sensor_sent[cam].has_quality;
}
/* The node boot session the cache above belongs to. A node that reset has a
 * sensor back at driver defaults while the cache still says it was set, and
 * the next capture would skip the round trip and shoot at the wrong exposure.
 * The session id changes on every node boot (NL_CMD_HELLO), so comparing it is
 * how a reset invalidates the cache. */
static char s_sensor_session[CAPTURE_CAMS][sizeof(((camlink_info_t *)0)->session)];

/* viewfinder_quality_writes() as it read at this camera's last apply. The
 * finder writes the same quality register through NL_CMD_CAPTURE on every
 * preview frame (viewfinder.h), so a change here means the cache below no
 * longer describes the sensor and the quality has to be sent again. */
static uint32_t s_vf_quality_writes[CAPTURE_CAMS];

/**
 * Read one config value as a double, reporting whether it was there at all.
 *
 * Two reasons this is not config_int(). It truncates - it is
 * `(int)valuedouble` - and exposureBias is the one fractional setting in the
 * envelope: -1.5 EV would arrive as -1 and the slider's half-steps would do
 * nothing. And it cannot say "absent", which here is a distinct answer from
 * zero: a slot with no exposureBias of its own must leave the look's value
 * standing, while a slot set to exactly 0 EV must override it.
 *
 * This used to walk the live document through config_get(), on this task,
 * while SET_CONFIG relinked it on another - a freed child away from a panic
 * mid-shutter. config_store.c has the lock and now has config_num(); the walk
 * belongs behind it and not here (#206).
 */
static bool cfg_num(const char *path, double *out) { return config_num(path, out); }

/** True when `want` asks for something `sent` did not already ask for. Only
 * the flagged fields are compared: an unflagged field says nothing about the
 * sensor, so it can neither match nor differ. */
static bool sensor_differs(const camlink_sensor_t *want, const camlink_sensor_t *sent) {
  if (want->has_ae_level && (!sent->has_ae_level || sent->ae_level != want->ae_level))
    return true;
  if (want->has_gain_ceiling &&
      (!sent->has_gain_ceiling || sent->gain_ceiling != want->gain_ceiling))
    return true;
  if (want->has_denoise && (!sent->has_denoise || sent->denoise != want->denoise)) return true;
  if (want->has_sharpness && (!sent->has_sharpness || sent->sharpness != want->sharpness))
    return true;
  if (want->has_quality && (!sent->has_quality || sent->quality != want->quality)) return true;
  return false;
}

/** Strip the fields that already hold, so the request carries only the change.
 * This is what makes the steady state - four cameras, nothing touched since
 * the last shot - cost zero bytes on the wire. */
static void sensor_keep_changed(camlink_sensor_t *want, const camlink_sensor_t *sent) {
  if (want->has_ae_level && sent->has_ae_level && sent->ae_level == want->ae_level)
    want->has_ae_level = false;
  if (want->has_gain_ceiling && sent->has_gain_ceiling &&
      sent->gain_ceiling == want->gain_ceiling)
    want->has_gain_ceiling = false;
  if (want->has_denoise && sent->has_denoise && sent->denoise == want->denoise)
    want->has_denoise = false;
  if (want->has_sharpness && sent->has_sharpness && sent->sharpness == want->sharpness)
    want->has_sharpness = false;
  if (want->has_quality && sent->has_quality && sent->quality == want->quality)
    want->has_quality = false;
}

/**
 * What camera `cam` should be shooting at, merged from the three sources.
 *
 * Later wins, and the order is the product decision:
 *
 *   1. the mode's own defaults - wiggle.jpegQuality, which is what every
 *      capture has always used;
 *   2. the active look's capture block - wiggle.recipeId in WIGGLE,
 *      quad.slots.camN.recipeId in QUAD. A look is a deliberate choice made
 *      after the mode default, so it beats it;
 *   3. the QUAD slot's own exposureBias and gain, which exist for nothing else
 *      but overriding the look on one camera. QUAD only: a wiggle has no
 *      per-camera slots.
 *
 * A look's `look` block (contrast, saturation, ...) is NOT read here. There is
 * no grading on this camera and there is not going to be; the look block is
 * Studio's at import, and the LOOK screen says so.
 *
 * A look's `resolution` is also deliberately ignored, unlike its jpegQuality:
 * one capture has one resolution (wiggle.resolution) for all four sensors,
 * because the frames of a quad are the same four sensors as a wiggle. The
 * asymmetry is easy to misread as an omission; it is a decision.
 */
static void sensor_settings_for(int cam, const char *mode, camlink_sensor_t *want) {
  memset(want, 0, sizeof *want);
  const bool quad = strcmp(mode, "quad") == 0;

  /* 1. mode defaults. s_sensor_quality is already the sensor scale.
   *
   * denoise and sharpness are mode defaults too (the settings envelope
   * carries wiggle.denoise and wiggle.sharpness), and reading them here is
   * load-bearing beyond correctness: it means quality, denoise and sharpness
   * are ALWAYS present in `want`, so a look that stops naming one falls back
   * to the default instead of leaving the sensor wherever the last look put
   * it. Only aeLevel and gainCeiling can go present-to-absent, and
   * apply_sensor_settings() restores those two explicitly. */
  if (s_sensor_quality > 0) {
    want->has_quality = true;
    want->quality = s_sensor_quality;
  }
  {
    /*
     * Clamped to the ranges cam_link.h:130-141 documents - 0..8 for denoise,
     * -3..3 for sharpness - because these come out of NVS and went to the wire
     * unchecked. config_store validates nothing about a number's range, so a
     * stale or hand-set key put an out-of-range value into an SCCB register
     * write on four sensors. The node clamps, but only after this has crossed
     * a cable, and the project's own rule is that a boundary is checked where
     * the value enters the system.
     *
     * Clamped rather than refused: a look with a wrong number should still
     * take the photograph, at the nearest setting the sensor has.
     */
    double v = 0;
    want->has_denoise = true;
    want->denoise = clamp_int(cfg_num("wiggle.denoise", &v) ? (int)v : 1, 0, 8);
    want->has_sharpness = true;
    want->sharpness = clamp_int(cfg_num("wiggle.sharpness", &v) ? (int)v : 1, -3, 3);
  }

  /* 2. the look this camera is wearing. */
  char recipe_id[KDP_RECIPE_ID_MAX];
  if (quad) {
    char path[40];
    snprintf(path, sizeof path, "quad.slots.cam%d.recipeId", cam + 1);
    config_str_copy(path, recipe_id, sizeof recipe_id);
  } else {
    config_str_copy("wiggle.recipeId", recipe_id, sizeof recipe_id);
  }
  if (recipe_id[0] != '\0') {
    recipe_capture_t rc;
    if (kdp_recipes_capture_block(recipe_id, &rc)) {
      if (rc.has_jpeg_quality) {
        const int q = pure_quality_to_sensor(rc.jpeg_quality_percent);
        if (q > 0) {
          want->has_quality = true;
          want->quality = q;
        }
      }
      if (rc.has_exposure_bias) {
        want->has_ae_level = true;
        want->ae_level = pure_ev_to_ae_level(rc.exposure_bias);
      }
      if (rc.has_gain_limit) {
        /* Sent as the look wrote it; the node snaps to a real gainceiling_t
         * step and reports what it snapped to. */
        want->has_gain_ceiling = true;
        want->gain_ceiling = rc.gain_limit;
      }
      /* Clamped on this path too, for the reason stated above the config
       * defaults: `kdp_recipes.c` parses these straight out of the look's
       * JSON as `(int)v` with no range check, and `recipe_rules.c` validates
       * the key names and not the numbers - so an uploaded look could put an
       * out-of-range value into an SCCB register write on four sensors, which
       * is precisely what clamping the config path was meant to stop. Same
       * bounds, same reason, and the same choice to clamp rather than refuse:
       * a look with a wrong number still takes the photograph. */
      if (rc.has_denoise) {
        want->has_denoise = true;
        want->denoise = clamp_int(rc.denoise, 0, 8);
      }
      if (rc.has_sharpness) {
        want->has_sharpness = true;
        want->sharpness = clamp_int(rc.sharpness, -3, 3);
      }
    }
  }

  /* 3. the slot itself, QUAD only. */
  if (quad) {
    char path[40];
    snprintf(path, sizeof path, "quad.slots.cam%d.exposureBias", cam + 1);
    double ev = 0;
    /* Only when the slot actually carries the key. A slot without one leaves
     * the look's exposureBias standing; a slot set to exactly 0 EV overrides
     * it, which is the difference a presence check buys over a zero. */
    if (cfg_num(path, &ev)) {
      want->has_ae_level = true;
      want->ae_level = pure_ev_to_ae_level(ev);
    }
    snprintf(path, sizeof path, "quad.slots.cam%d.gain", cam + 1);
    char gain[12];
    config_str_copy(path, gain, sizeof gain);
    if (gain[0] != '\0') {
      const int ceiling = pure_gain_to_ceiling(gain);
      if (ceiling > 0) {
        want->has_gain_ceiling = true;
        want->gain_ceiling = ceiling;
      } else {
        /* "auto" means leave the AGC alone, and it has to be able to override
         * a look that named a gainLimit - otherwise a slot set to auto shoots
         * at the look's ceiling and the control does nothing. */
        want->has_gain_ceiling = false;
      }
    }
  }
}

/**
 * Put every online camera's settings into its sensor, before the trigger.
 *
 * Sends only what changed since this camera's last apply, so the ordinary case
 * - nothing touched since the last shot - costs no wire time at all. When
 * something did change it is one ~200-byte round trip per camera, about 2.2 ms
 * at 921600 baud (see SENSOR_APPLY_TIMEOUT_MS).
 *
 * A NACK or a timeout is one klog line and the capture proceeds: the sensor
 * keeps whatever it had, and a photograph with yesterday's exposure beats no
 * photograph. What must NOT happen is META.JSON then claiming the new values -
 * so the frame records s_sensor_state, which only ever holds what a node
 * reported it accepted. The one exception is `quality`, which do_frame()
 * overwrites when its own CAPTURE carries one: that command writes the
 * register itself, so what it sent is what the frame was encoded at.
 */
static void apply_sensor_settings(uint32_t ask, capture_report_t *r) {
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    if ((ask & (1u << i)) == 0) continue;

    /* A node that rebooted is back at driver defaults whatever the cache
     * remembers. Comparing the boot session is how that is noticed; without
     * it a node reset between two captures shoots the second one at the
     * sensor's defaults while the report claims the slot's settings. */
    camlink_info_t info;
    camlink_get_info_ch(i, &info);
    if (strcmp(info.session, s_sensor_session[i]) != 0) {
      memset(&s_sensor_sent[i], 0, sizeof s_sensor_sent[i]);
      memset(&s_sensor_state[i], 0, sizeof s_sensor_state[i]);
      snprintf(s_sensor_session[i], sizeof s_sensor_session[i], "%s", info.session);
    }

    /*
     * The viewfinder is the other writer of the quality register, and it wrote
     * it while this camera was framing the shot.
     *
     * Every preview frame is an NL_CMD_CAPTURE carrying the finder's own
     * quality, which the node applies before it exposes - so after any preview
     * the sensor holds 30, 45 or 18, not the look's value, while the cache
     * below still says the look's value was sent. sensor_differs() then found
     * nothing to send and the photograph came out at preview quality with
     * META reporting the look's (audit FW-1, contract D19).
     *
     * Forgetting only the quality, not the whole cache: aeLevel, gainCeiling,
     * denoise and sharpness are untouched by a CAPTURE, so re-sending those
     * would put wire time in the shutter for nothing. The state is cleared too,
     * because until this apply answers, nothing here knows what the register
     * holds - and do_frame() records what its own CAPTURE carried.
     *
     * Safe to read on the normal path: viewfinder_hold() has already parked
     * the finder and waited out any pump in flight (capture_fire), so the
     * count cannot move between this line and the trigger. The exception is
     * a hold TIMEOUT ("vf hold TIMED OUT ... capturing anyway"): a pump still
     * inside camlink_capture_ch has already bumped the counter — so this
     * apply fires and re-sends the look's quality — but that pump's own
     * CAPTURE can land after the apply and put the preview value back. That
     * frame is encoded at preview quality while META records the look's: the
     * FW-1 defect, surviving only behind a node that missed VF_HOLD_MS, and
     * flagged by the timeout log line when it does.
     */
    const uint32_t vf_writes = viewfinder_quality_writes(i);
    if (vf_writes != s_vf_quality_writes[i]) {
      s_vf_quality_writes[i] = vf_writes;
      if (s_sensor_sent[i].has_quality) {
        klog(cam_tag(i), "preview wrote the quality register; re-sending q%d",
             s_sensor_sent[i].quality);
      }
      s_sensor_sent[i].has_quality = false;
      s_sensor_state[i].has_quality = false;
    }

    camlink_sensor_t want;
    sensor_settings_for(i, r->mode, &want);

    /* A field that was sent before and is wanted no more must be RESTORED,
     * not skipped: the sensor still holds the old value, and an absent field
     * is sensor_differs()'s "says nothing" case, so without this a slot moved
     * from gain "low" to "auto" kept shooting at the 4x ceiling and the
     * control did nothing from its second use onward. Only these two can go
     * present-to-absent (see sensor_settings_for): aeLevel restores to 0 (the
     * AEC's own target) and gainCeiling to 16 - the OV3660's working middle,
     * chosen rather than measured, because the driver does not expose what
     * the init table set and "auto" has to mean something concrete. */
    if (!want.has_ae_level && s_sensor_sent[i].has_ae_level) {
      want.has_ae_level = true;
      want.ae_level = 0;
    }
    if (!want.has_gain_ceiling && s_sensor_sent[i].has_gain_ceiling) {
      want.has_gain_ceiling = true;
      want.gain_ceiling = 16;
    }

    if (!sensor_differs(&want, &s_sensor_sent[i])) {
      r->cam[i].sensor = s_sensor_state[i];
      continue;
    }
    const camlink_sensor_t full = want;
    sensor_keep_changed(&want, &s_sensor_sent[i]);

    camlink_sensor_t applied;
    const esp_err_t err =
        camlink_set_sensor_ch(i, &want, &applied, SENSOR_APPLY_TIMEOUT_MS);
    if (err != ESP_OK) {
      /* One line, and it names what could not be set rather than only that
       * something could not: a capture that comes out at the wrong exposure
       * has to be explainable from the log alone. The cache is NOT updated,
       * so the next capture tries again. */
      klog(cam_tag(i), "sensor settings refused (%s); shooting as-is",
           esp_err_to_name(err));
      r->cam[i].sensor = s_sensor_state[i];
      continue;
    }
    s_sensor_sent[i] = full;
    s_sensor_state[i] = applied;
    r->cam[i].sensor = applied;
  }
}

/*
 * One exposure, one white balance, four lenses (#263).
 *
 * Each node runs its own AEC/AGC and AWB, and four lenses of one scene
 * settled 15 luma points apart (40 a minute after a boot) and balanced
 * apart with it, which a wiggle plays back as flicker between lenses. So
 * before the trigger the body reads the loops of the camera the operator
 * framed with (the thumbnail camera: the viewfinder's, else the lowest
 * online) and writes them into every camera it is about to ask, the
 * metering one included so it holds still too; after the frames are in,
 * every locked camera is let go. A node that cannot be read or will not
 * take the lock shoots on its own loops and says so in the log; the
 * photograph is never withheld for it.
 *
 * Wiggle only: a quad shot gives each slot its own look, and a look's
 * exposure bias is a loop setting. `wiggle.lockLoops` is ON by default
 * since #275 (owner's decision, 2026-12-08); false turns it off.
 *
 * What it costs, measured: with the registers identical the four frames of
 * one flat scene spread 5 to 8 luma points and 7 to 9 in balance (five
 * captures, 2026-12-01), while the auto loops converge to within 1 point
 * on the same scene when they have all arrived from the same side. The
 * modules differ in sensitivity and colour and the loops hide it; a
 * per-lens trim (#263) is what removes that.
 *
 * What the auto loops cost, measured (#275, 2026-12-08): each sensor stops
 * moving once its average is inside 59..70 (0x3A0F/0x3A10, and 0x3A1B/
 * 0x3A1E the same), so a lens that arrives from below stops at 59 and one
 * from above at 70, and exposure moves a whole 50 Hz band at a time. After
 * a wake of the camera bank three lenses sat on 1568/25..30 and the fourth
 * on 3136, 4704 or 7840 from one wake to the next, 30 % apart in a scene
 * with a clipped lamp, and stayed there. The lock on the same scene: four
 * lenses on one exposure and gain, 8 % apart, 0.5 s longer per press.
 */
/*
 * Bench telemetry: each lens's own exposure and gain, in the sensor's
 * registers, before the trigger and after the frames are in (#275). Four
 * STATUS round trips a call, so it runs only with body.log.telemetry on.
 */
static void tel_loops(const char *when, uint32_t ask) {
  if (!klog_telemetry()) return;
  char line[160];
  size_t at = 0;
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    if ((ask & (1u << i)) == 0) continue;
    camlink_loop_t loop;
    bool locked = false;
    int n;
    if (camlink_read_loop_ch(i, &loop, &locked, SENSOR_APPLY_TIMEOUT_MS) == ESP_OK) {
      /* Short on purpose: a log line holds about 100 characters, and the
       * green gain is 1024 on every lens. */
      n = snprintf(line + at, sizeof line - at, " %lu/%lu %lu:%lu%s",
                   (unsigned long)loop.exposure, (unsigned long)loop.gain,
                   (unsigned long)loop.awb_r, (unsigned long)loop.awb_b, locked ? "L" : "");
    } else {
      n = snprintf(line + at, sizeof line - at, " -");
    }
    if (n < 0 || (size_t)n >= sizeof line - at) break;
    at += (size_t)n;
  }
  klog_tel("P4", "loops %s exp/gain r:b%s", when, line);
}

static bool lock_loops(uint32_t ask, int meter, capture_report_t *r) {
  if (meter < 0 || meter >= CAPTURE_CAMS || (ask & (1u << meter)) == 0) return false;
  camlink_loop_t loop;
  bool locked = false;
  const esp_err_t rd = camlink_read_loop_ch(meter, &loop, &locked, SENSOR_APPLY_TIMEOUT_MS);
  if (rd != ESP_OK) {
    klog("P4", "loops not locked: cam%d did not report its loops (%s)", meter + 1,
         esp_err_to_name(rd));
    return false;
  }
  camlink_sensor_t want;
  memset(&want, 0, sizeof want);
  want.has_loop = true;
  want.loop_lock = true;
  want.loop = loop;
  uint32_t done = 0;
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    if ((ask & (1u << i)) == 0) continue;
    const esp_err_t err = camlink_set_sensor_ch(i, &want, NULL, SENSOR_APPLY_TIMEOUT_MS);
    if (err == ESP_OK) {
      done |= 1u << i;
    } else {
      klog(cam_tag(i), "loop lock refused (%s); shooting on its own loops", esp_err_to_name(err));
    }
  }
  r->loop_from = meter;
  r->loop_locked = done;
  r->loop = loop;
  klog("P4", "loops from cam%d on %d cam(s): exposure %lu gain %lu awb %lu/%lu/%lu", meter + 1,
       __builtin_popcount(done), (unsigned long)loop.exposure, (unsigned long)loop.gain,
       (unsigned long)loop.awb_r, (unsigned long)loop.awb_g, (unsigned long)loop.awb_b);
  return done != 0;
}

static void unlock_loops(uint32_t mask) {
  camlink_sensor_t want;
  memset(&want, 0, sizeof want);
  want.has_loop = true;
  want.loop_lock = false;
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    if ((mask & (1u << i)) == 0) continue;
    if (camlink_set_sensor_ch(i, &want, NULL, SENSOR_APPLY_TIMEOUT_MS) != ESP_OK) {
      klog(cam_tag(i), "loops not released; the next lock or a reboot will");
    }
  }
}

esp_err_t capture_fire(const char *source, capture_report_t *out) {
  /* An update owns the links and the flash until its session closes (#242):
   * a node mid-update cannot take a picture, and the P4's own update is
   * erasing and writing the flash this would log to. BUSY to the host. */
  if (fw_update_busy()) return ESP_ERR_INVALID_STATE;
  if (!capture_lock(0)) return ESP_ERR_INVALID_STATE;
  /* Admitted. Photography wins from here; a probe already on a wire gets its
   * one bounded transaction and the capture starts the instant it returns. */
  const uint32_t probe_wait_ms = wait_for_probe_boundary();

  /*
   * Take the card for the whole capture, at capture priority, HERE.
   *
   * This lived in capture_task() first, wrapped around the call to this
   * function, and the same reasoning that moved the viewfinder hold (below)
   * applies: KDP's CAMERA_CAPTURE calls capture_fire() directly, so a
   * host-triggered capture never held the card and shared the SDMMC bus with
   * whatever the upload worker or a MEDIA_READ was doing. The reason to hold
   * the card is the bus and the timing - four concurrent frame writes whose
   * spread is the number this pipeline exists to keep small - not the handle
   * budget, which the audit in storage.h found comfortable.
   *
   * STORAGE_WAIT_FOREVER, deliberately. A capture is never refused the card;
   * the lower-priority holder sees storage_yield_requested() go true and lets
   * go between chunks, so the wait is bounded by one chunk rather than one
   * whole file. Released at `finish`, on this task, after the done-listeners
   * have run - upload_queue's listener writes UPLOAD.JSON through
   * storage_acquire_unless_held(), which is what lets it run inside this hold
   * from either caller. A NULL lock means storage_init() never ran, and then
   * the capture fails below on SD_NOT_MOUNTED for the right reason.
   */
  /* Gate F: what the body was doing when the shutter asked for the card, and
   * how long the card took. Snapshotted before the wait so it describes the
   * moment of the shutter, not the moment after the upload yielded. */
  net_status_t shutter_net;
  net_link_status(&shutter_net, esp_timer_get_time() / 1000);
  upload_queue_report_t shutter_q;
  upload_queue_status(&shutter_q);
  const uint32_t shutter_internal_kb = (uint32_t)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
  const uint32_t shutter_dma_kb =
      (uint32_t)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024);
  const int64_t t_lock0 = esp_timer_get_time();
  const bool card_held = storage_acquire(STORAGE_USER_CAPTURE, STORAGE_WAIT_FOREVER);
  const uint32_t sd_wait_ms = (uint32_t)((esp_timer_get_time() - t_lock0) / 1000);

  /*
   * Take the cameras off the viewfinder, HERE.
   *
   * A camera node holds exactly one frame: node_server's handle_capture
   * releases whatever it held and bumps the frame id, so a viewfinder frame
   * taken mid-transfer invalidates the frame being transferred and the next
   * chunk read comes back BAD_ID.
   *
   * This lived in capture_task() first, which was wrong and quietly so:
   * KDP's CAMERA_CAPTURE calls capture_fire() directly (kdp_server.c), so the
   * host path never went near the task and never took the hold. The symptom
   * was a product capture failing with "link died at 0%" while the bench
   * command beside it worked. capture_fire is the one function every capture
   * goes through, so the hold belongs at this lock and nowhere else.
   *
   * viewfinder_hold() also waits for a pump already in flight, which setting
   * the run flag alone does not.
   */
  (void)viewfinder_hold(VF_HOLD_MS);

  const int64_t t_start = esp_timer_get_time();
  capture_report_t r;
  memset(&r, 0, sizeof r);
  r.request_us = t_start;
  /* Start the blackout record at the request, so what is reported after the
   * transfers is this capture's window and not the idle screen before it. */
  isr_watch_take(NULL, 0, NULL);
  r.sd_wait_ms = sd_wait_ms;
  r.probe_wait_ms = probe_wait_ms;
  snprintf(r.radio_state, sizeof r.radio_state, "%s", net_state_name(shutter_net.state));
  snprintf(r.radio_detail, sizeof r.radio_detail, "%.47s", shutter_net.detail);
  r.upload_active = shutter_q.uploading > 0;
  r.upload_pending = shutter_q.pending;
  r.internal_free_kb = shutter_internal_kb;
  r.largest_dma_kb = shutter_dma_kb;
  snprintf(r.source, sizeof r.source, "%s", source != NULL ? source : "unknown");
  r.status = "failed";
  r.clock_source = clock_source_str();
  snprintf(r.mode, sizeof r.mode, "%s", config_str("mode", "wiggle"));
  /* The looks in force, snapshotted now like roll_id below: MEDIA_LIST reads
   * META's recipeIds, and until 0.4.9 nothing wrote them, so every photograph
   * listed as recipe-less whatever look took it. Quad keeps one entry per
   * slot in cam order, duplicates and all, so index i is cam i+1's look. */
  _Static_assert(sizeof r.recipe_ids[0] == KDP_RECIPE_ID_MAX,
                 "capture_report_t.recipe_ids must hold a full look id");
  if (strcmp(r.mode, "quad") == 0) {
    static const char *const SLOTS[4] = {"quad.slots.cam1.recipeId", "quad.slots.cam2.recipeId",
                                         "quad.slots.cam3.recipeId", "quad.slots.cam4.recipeId"};
    for (int i = 0; i < 4; i++) {
      config_str_copy(SLOTS[i], r.recipe_ids[i], sizeof r.recipe_ids[i]);
    }
    r.recipe_id_count = 4;
  } else {
    config_str_copy("wiggle.recipeId", r.recipe_ids[0], sizeof r.recipe_ids[0]);
    r.recipe_id_count = 1;
  }
  /* One resolution for every mode. `quad` has no resolution of its own in the
   * settings envelope - the four frames of a quad are the same four sensors
   * as a wiggle, shown differently. */
  /* The fallback is 1600x1200 because that is what config_store.c seeds into a
   * fresh settings envelope and what kdp_server.c's bench capture uses. It read
   * 2048x1536 here, so a settings file missing wiggle.resolution shot at 1.64x
   * the pixels of every other path - a 72-241 KB frame instead of a 50-150 KB
   * one, on a link that costs about 89 ms per 8192-byte chunk - and nothing in
   * the report said why the capture had got slower. */
  snprintf(r.resolution, sizeof r.resolution, "%s",
           config_str("wiggle.resolution", "1600x1200"));
  clock_iso8601(r.captured_at, sizeof r.captured_at);
  r.captured_at_ms = clock_now_ms();

  /* Everything the failure paths below jump past has to be declared up here:
   * a goto over an initialiser leaves the variable unset, and `store` in
   * particular is what the cleanup would try to abort. */
  uint32_t ask = 0;
  storage_capture_t store;
  bool folder_open = false;
  bool loops_released = false;
  bool flash = false;
  int32_t first = 0, last = 0;
  bool have_span = false;
  cJSON *meta = NULL;
  char *text = NULL;
  esp_err_t committed = ESP_FAIL;

  last_lock(); /* against publish_busy() deciding the stage is free */
  s_stage_us = esp_timer_get_time();
  s_stage = CAPTURE_TRIGGERING;
  last_unlock();
  s_asked_mask = 0;
  s_frames_in = 0;
  gpio_setup();

  if (!storage_present()) {
    fail(&r, "SD_NOT_MOUNTED", "No card. Put one in.");
    goto finish;
  }
  if (!cams_powered()) {
    fail(&r, "CAMERA_OFFLINE", "The lenses did not wake. Try a restart.");
    goto finish;
  }

  /* Which cameras are worth asking. A camera that has never answered gets no
   * command: waiting four seconds for each of three empty sockets would make
   * a one-camera bench unit feel broken. */
  const int64_t probe0 = esp_timer_get_time();
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    camlink_info_t info;
    camlink_get_info_ch(i, &info);
    if (info.online) {
      ask |= 1u << i;
      r.cam[i].attempted = true;
      r.online++;
    } else {
      snprintf(r.cam[i].err, sizeof r.cam[i].err, "no link");
    }
  }
  r.probe_ms = ms_since(probe0);

  /*
   * Never wait on a worker that was not created.
   *
   * `ask` is built from which cameras answered, and capture_init returns on
   * the first task it fails to create while main.c only logs that failure and
   * carries on. A camera in `ask` with no worker behind it means its done bit
   * is never set, and the wait for those bits below is portMAX_DELAY - so the
   * capture would hang forever holding the viewfinder hold, the capture lock
   * and the card. Cheap to make impossible, and it degrades to the ordinary
   * "no camera answered" path.
   */
  if ((ask & ~s_workers_ready) != 0) {
    klog("P4", "cam mask %#x has no worker, dropping to %#x", (unsigned)ask,
         (unsigned)(ask & s_workers_ready));
    for (int i = 0; i < CAPTURE_CAMS; i++) {
      if ((ask & (1u << i)) && !(s_workers_ready & (1u << i))) {
        snprintf(r.cam[i].err, sizeof r.cam[i].err, "no worker");
        r.cam[i].attempted = false;
        if (r.online > 0) r.online--;
      }
    }
    ask &= s_workers_ready;
  }

  if (ask == 0) {
    fail(&r, "CAMERA_OFFLINE", "No lens answered. Try a restart.");
    goto finish;
  }
  /* Published as soon as the probe and the worker check have settled it, not
   * at READING: the room check, the folder and the sensor settings below can
   * take 500 ms a node, and the strip draws a lens left out as an outline
   * from SHOOTING on. 0 until here means every lens counts as asked. */
  s_asked_mask = ask;

  /*
   * Check the card has room BEFORE creating anything.
   *
   * The order is the point. Creating the folder first and discovering the
   * shortfall at frame three leaves two frames and no metadata on the card -
   * exactly the orphan the boot sweep then has to clean up. Refusing here
   * costs a photograph that was never possible and leaves the card untouched.
   *
   * The reserve is a conservative bound, not an estimate (see
   * storage_capture_reserve_bytes). On a 32 GB card it never fires; on a card
   * with 2 MB left it always does, which is the whole intent.
   */
  {
    uint32_t rw = 0, rh = 0;
    if (!capture_parse_resolution(r.resolution, &rw, &rh)) {
      /* Unparseable resolution reserves for the largest frame this firmware
       * advertises rather than for nothing. */
      rw = 0;
      rh = 0;
    }
    uint64_t need = 0, avail = 0;
    if (!storage_capture_space_ok(r.online, rw, rh, &need, &avail)) {
      /* The numbers go to the log; the screen gets what to do about it. */
      klog("P4", "card full: needs %lu KB, %lu KB free", (unsigned long)(need / 1024),
           (unsigned long)(avail / 1024));
      fail(&r, "SD_FULL", "Card full. Delete photos or change the card.");
      goto finish;
    }
  }

  capture_uuid4(r.uuid, sizeof r.uuid);
  /* Roll provenance is decided here, at the shutter, and nowhere later. A
   * photograph taken on a Roll belongs to that Roll whatever the camera
   * joins afterwards; one taken off a Roll belongs to none, however active a
   * Roll is when the upload queue gets to it. Measured before this line
   * existed: every META.JSON on the bench card said rollId null, and boot
   * reconciliation then stamped all of them with whichever Roll was current. */
  {
    roll_state_t roll;
    if (roll_state_active() && roll_state_get(&roll) && roll.roll_id[0] != '\0') {
      snprintf(r.roll_id, sizeof r.roll_id, "%s", roll.roll_id);
    }
  }
  if (storage_capture_open(&store, r.uuid, "CAP") != ESP_OK) {
    fail(&r, "SD_WRITE_FAILED", "Card error. Photo not saved.");
    goto finish;
  }
  folder_open = true;
  snprintf(r.id, sizeof r.id, "%s", store.id);
  snprintf(r.dir, sizeof r.dir, "%s", store.dir);

  s_active = &r;
  s_store = &store;
  s_sensor_quality = capture_quality_to_sensor(config_int("wiggle.jpegQuality", 85));
  snprintf(s_resolution, sizeof s_resolution, "%s", r.resolution);

  /* The camera the thumbnail is made from: the one the operator was framing
   * with, when it is online, and otherwise the lowest camera that is. The
   * fallback is what makes a bench unit with only CAM1 fitted produce
   * thumbnails at all - the default preview camera is cam2. */
  s_thumb_cam = -1;
  {
    const char *want = config_str("shoot.viewfinder", "cam2");
    const int wanted = (want[0] == 'c' && want[1] == 'a' && want[2] == 'm')
                           ? want[3] - '1'
                           : -1;
    if (wanted >= 0 && wanted < CAPTURE_CAMS && (ask & (1u << wanted))) {
      s_thumb_cam = wanted;
    } else {
      for (int i = 0; i < CAPTURE_CAMS; i++) {
        if (ask & (1u << i)) {
          s_thumb_cam = i;
          break;
        }
      }
    }
  }

  /*
   * The sensors, before the trigger and before the flash.
   *
   * Here rather than inside do_frame() for two reasons. The workers run
   * concurrently and a settings round trip inside one would sit between the
   * trigger and that camera's capture command, widening the dispatch spread
   * this pipeline exists to keep small - and unevenly, since only the cameras
   * that changed would pay it. And the flash is not on yet: a node taking its
   * 500 ms timeout here costs nothing but time, while the same wait after
   * flash_set(1) would be 500 ms of 350-500 mA out of the battery.
   */
  apply_sensor_settings(ask, &r);

  /* The loops, after the knobs and before the flash: the lock writes land
   * on the next frame, and the node waits that frame out before it exposes
   * (ENCODE_SETTLE_US on its side), so the trigger pays at most one frame. */
  r.loop_from = -1;
  tel_loops("before", ask);
  if (strcmp(r.mode, "quad") != 0 && config_bool("wiggle.lockLoops", true)) {
    lock_loops(ask, s_thumb_cam, &r);
  }

  flash = flash_wanted(r.mode);
  xEventGroupClearBits(s_exposed, ALL_CAMS_MASK);
  xEventGroupClearBits(s_done, ALL_CAMS_MASK);
  /* All four, not just the ones in `ask`: a camera that answered last capture
   * and is unplugged now would otherwise be marked validated again from a stale
   * flag, and its stale jpeg_bytes would size a thumbnail. */
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    s_worker[i].hwv_pending = false;
    s_worker[i].jpeg_bytes = 0;
    s_worker[i].store_pending = false;
  }

  if (flash) flash_set(1);
  s_trigger_us = esp_timer_get_time();
  trigger_pulse();
  /* Major transitions are logged with the ring's microsecond stamp so bring-up
   * can order them against the per-camera lines below. Deliberately a handful
   * per capture, not per chunk: a log that perturbs the timing it measures is
   * worse than none. */
  klog("P4", "trigger +%lld us, %d cam(s), flash %s",
       (long long)(s_trigger_us - r.request_us), r.online, flash ? "on" : "off");
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    if (ask & (1u << i)) xSemaphoreGive(s_worker[i].go);
  }

  if (flash) {
    xEventGroupWaitBits(s_exposed, ask, pdFALSE, pdTRUE, pdMS_TO_TICKS(FLASH_MAX_MS));
    flash_set(0);
  }

  /* Every worker sets its bit exactly once per capture, including on every
   * failure path, so this cannot hang on a camera that misbehaves — only on
   * one whose own timeouts have not expired yet, which they always do. */
  s_stage_us = esp_timer_get_time();
  s_stage = CAPTURE_READING;
  xEventGroupWaitBits(s_done, ask, pdFALSE, pdTRUE, portMAX_DELAY);
  s_stage_us = esp_timer_get_time();
  s_stage = CAPTURE_WRITING;
  klog("P4", "all frames in at +%lld us", (long long)(esp_timer_get_time() - r.request_us));
  /*
   * Every interrupt blackout longer than the RX FIFO during this capture, with
   * the task on each core when it ended - relative to the request so it lines
   * up with the chunk retries above (#158). Nothing recorded means no window
   * this capture could have lost a byte to.
   */
  {
    isr_watch_gap_t gaps[ISR_WATCH_SLOTS];
    uint32_t dropped = 0;
    const int n = isr_watch_take(gaps, ISR_WATCH_SLOTS, &dropped);
    for (int i = 0; i < n; i++) {
      klog("P4", "isr gap %lu us at +%lld us: core0 %s, core1 %s", (unsigned long)gaps[i].gap_us,
           (long long)(gaps[i].at_us - r.request_us), gaps[i].core0, gaps[i].core1);
    }
    if (dropped != 0) klog("P4", "isr gaps: %lu more not recorded", (unsigned long)dropped);
  }

  /*
   * The frames, to the card, now that nothing is on the wire (#158).
   *
   * In camera order, one writer, from the PSRAM buffers the workers left
   * staged. This is where the interrupt gaps that used to eat chunk tails now
   * fall, and they fall on nothing: the nodes have released their frames and
   * the link is idle until the next capture. It costs the capture the writes'
   * wall-clock in series (~100-150 ms each) instead of overlapped with the
   * transfers; a single lost tail cost 400 ms, and most captures had one.
   *
   * A frame that fails to write is still a frame that was received: f->ok
   * turns false here, the hardware-validation marks below skip it, and the
   * report says which camera and why.
   */
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    worker_t *w = &s_worker[i];
    if (!w->store_pending) continue;
    w->store_pending = false;
    /* A staged frame is one whose transfer and CRC passed - do_frame stages
     * nothing else - and f->ok is what store_frame SETS on a clean write, so
     * it is not a precondition here. (It was, for one build, and every capture
     * reported "No frame was stored" with all four frames sitting in PSRAM.) */
    if (w->jpeg != NULL) {
      store_frame(i, &r.cam[i], w->jpeg, w->jpeg_bytes, w->transfer_crc);
    }
    /* hwv_mark_validated writes NVS; it runs in the loop below, still out of
     * the transfer window. */
    w->hwv_pending = r.cam[i].ok;
    /* Only the thumbnail camera's frame is still needed after this. */
    if (i != s_thumb_cam || !r.cam[i].ok || !thumb_ready()) {
      heap_caps_free(w->jpeg);
      w->jpeg = NULL;
      w->jpeg_bytes = 0;
    }
  }

  /*
   * The hardware-validation marks, here rather than in the workers.
   *
   * hwv_mark_validated writes NVS, and an ESP-IDF flash write runs
   * spi_flash_disable_interrupts_caches_and_other_cpu(): every link UART
   * interrupt on both cores is off for 0.5-0.8 ms on a page write and 30-45 ms
   * on a sector erase. The RX FIFO is 128 bytes - 1.39 ms at 921600 baud - and
   * RTS/CTS are not wired, so a mark fired from cam1's worker eats bytes out of
   * cam2's in-flight chunk. Each item only ever writes once per device, but on
   * a four-camera rig that one write lands inside a sibling's transfer. Nothing
   * is on the wire at this point.
   *
   * Per channel, not CAM1 only: the four-camera bring-up has to be able to say
   * which cameras have actually written a frame to the card.
   */
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    if (!s_worker[i].hwv_pending) continue;
    s_worker[i].hwv_pending = false;
    hwv_mark_validated(hwv_cam_item(i, HWV_CAM1_JPEG_TRANSFER),
                       "transfer CRC matched the node's");
    /* Not "read-back CRC" any more: store_frame no longer re-reads the file,
     * so what this item now attests is a write that fwrite, fflush and fclose
     * all reported OK - not a read-back. Anything stronger belongs in
     * STORAGE_SELF_TEST, which reads the card back deliberately. */
    hwv_mark_validated(hwv_cam_item(i, HWV_CAM1_SD_WRITE), "frame written and closed clean");
    if (i == 0) hwv_mark_validated(HWV_CAM1_CAPTURE, "capture stored, transfer CRC matched");
  }

  for (int i = 0; i < CAPTURE_CAMS; i++) {
    if ((ask & (1u << i)) == 0) continue;
    const int32_t at = r.cam[i].fire_us;
    if (!have_span) {
      first = last = at;
      have_span = true;
    } else {
      if (at < first) first = at;
      if (at > last) last = at;
    }
    if (r.cam[i].ok) {
      r.stored++;
      r.bytes += r.cam[i].bytes;
    }
  }
  r.spread_us = have_span ? (uint32_t)(last - first) : 0;

  if (r.stored == 0) {
    /* Name the first camera that actually failed, not cam1 - on a bench unit
     * with one camera fitted, cam1's "no link" is the least informative
     * message available and hides the real one. */
    const char *why = "No frame was stored";
    /*
     * The code the first real failure NAMES, not CAPTURE_FAILED for all of
     * them. firmware-contract/commands.md:519-520 defines TRANSFER_TIMEOUT,
     * TRANSFER_CRC_MISMATCH, JPEG_INVALID and SD_WRITE_FAILED, and this
     * collapsed all four - plus a card fault - into one string, so Studio
     * could not tell a dead cable from a full card.
     *
     * CAPTURE_FAILED remains the answer when no frame carried a specific
     * code: an offline camera, a node that refused, no room to stage. That is
     * what it means.
     */
    const char *code = "CAPTURE_FAILED";
    for (int i = 0; i < CAPTURE_CAMS; i++) {
      if (r.cam[i].attempted && r.cam[i].err[0] != '\0') {
        why = r.cam[i].err;
        if (r.cam[i].fail_code != NULL) code = r.cam[i].fail_code;
        break;
      }
    }
    fail(&r, code, why);
    goto finish;
  }

  /*
   * THUMB.JPG, out of the transfer window.
   *
   * thumb_write is a full-resolution hardware JPEG decode plus a PPA scale, and
   * the esp_cache_msync calls around those run over multi-megabyte PSRAM
   * buffers - cache maintenance that blocks interrupts in bursts. Run inside a
   * worker it did that while up to three siblings were mid-chunk, against 1.39
   * ms of FIFO slack, and it also held back that worker's done bit so every
   * other camera waited for a picture none of them needed.
   *
   * The buffer is the thumbnail camera's staging frame, which its worker left
   * allocated on purpose; `finish` frees it whichever way this capture ends.
   * Before META.JSON on purpose, so thumbnail_ms is in the document that
   * describes the capture it belongs to.
   */
  if (s_thumb_cam >= 0 && s_worker[s_thumb_cam].jpeg != NULL) {
    char thumb_path[96];
    snprintf(thumb_path, sizeof thumb_path, "%s/THUMB.JPG", store.dir);
    const int64_t th0 = esp_timer_get_time();
    const esp_err_t th =
        thumb_write(s_worker[s_thumb_cam].jpeg, s_worker[s_thumb_cam].jpeg_bytes, thumb_path);
    r.thumbnail_ms = ms_since(th0);
    if (th != ESP_OK) {
      /* Not a capture failure - the frames are on the card and readable, and a
       * gallery without a thumbnail is slower rather than wrong - but it goes
       * in the ring, not just the console. As ESP_LOGW it was invisible to
       * GET_LOGS, so a capture reporting a thumbnailMs with no THUMB.JPG on
       * the card looked like a mystery instead of a reported failure. */
      klog("P4", "no thumbnail for %s: %s", store.id, esp_err_to_name(th));
    }
  }

  /* The loops go back to the nodes' own control once every frame is on the
   * card: four short round trips, outside the window the trigger timed. */
  if (r.loop_locked != 0) unlock_loops(r.loop_locked);
  loops_released = true;

  r.ok = true;
  r.status = r.stored == r.online ? "complete" : "partial";
  r.total_ms = ms_since(t_start);
  storage_lock_stats(&r.lock_yields, &r.lock_timeouts);
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    if (!r.cam[i].attempted || s_worker[i].stack_min == 0) continue;
    if (r.worker_stack_min == 0 || s_worker[i].stack_min < r.worker_stack_min) {
      r.worker_stack_min = s_worker[i].stack_min;
    }
  }

  meta = cJSON_CreateObject();
  capture_meta_json(&r, meta);
  text = cJSON_PrintUnformatted(meta);
  cJSON_Delete(meta);
  if (text == NULL) {
    fail(&r, "OUT_OF_MEMORY", "Out of memory. Photo not saved.");
    goto finish;
  }
  const int64_t meta0 = esp_timer_get_time();
  committed = storage_capture_commit(&store, text);
  r.meta_commit_ms = ms_since(meta0);
  cJSON_free(text);
  if (committed != ESP_OK) {
    /*
     * The frames are on the card but nothing describes them. A folder of
     * unexplained JPEGs is worse than no folder: it would be imported as a
     * capture with no mode, no timestamp and no frame order. So the abort at
     * `finish:` removes it, and that is the right policy.
     *
     * The words are what changed. This said "Photo saved without its notes",
     * which told the owner their photograph was on the card seconds before
     * storage_capture_abort() deleted it. The outcome here is the same as the
     * folder-creation failure above - nothing on the card - so it says the
     * same thing, and the err_code and the log still separate the two causes
     * for anyone reading them afterwards.
     */
    fail(&r, "SD_WRITE_FAILED", "Card error. Photo not saved.");
    goto finish;
  }
  folder_open = false;

  s_count++;
  clock_persist();
  klog("P4", "%s %d/%d frames, %lu KB, %lu ms, spread %lu us", r.id, r.stored, r.online,
       (unsigned long)(r.bytes / 1024), (unsigned long)r.total_ms,
       (unsigned long)r.spread_us);
  tel_loops("after", ask);

finish:
  flash_set(0);
  /* A press that stored no frame jumps here past the unlock above. Without
   * this its lenses kept AEC/AGC/AWB frozen, and the next press copied the
   * stale meter values to all four. */
  if (!loops_released && r.loop_locked != 0) unlock_loops(r.loop_locked);
  /* The thumbnail camera's worker leaves its staged frame allocated for the
   * thumb_write above; every other worker path already freed its own and left
   * NULL. One sweep here so no goto - SD_FULL, CAPTURE_FAILED, a META.JSON
   * that would not commit - can drop a 72-241 KB PSRAM buffer on the floor.
   * Every worker is idle by the time any of them can hold a buffer: the only
   * path that releases them ends at the done bits above. */
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    heap_caps_free(s_worker[i].jpeg);
    s_worker[i].jpeg = NULL;
    s_worker[i].jpeg_bytes = 0;
  }
  /* One place that undoes a half-made capture, so no failure path can leave
   * a folder of frames nothing will ever explain. */
  if (folder_open && !r.ok) storage_capture_abort(&store);
  if (!r.ok) {
    r.total_ms = ms_since(t_start);
    klog("P4", "capture failed - %s: %s", r.err_code, r.err_msg);
    ESP_LOGE(TAG, "%s: %s", r.err_code, r.err_msg);
  }
  s_active = NULL;
  s_store = NULL;
  last_lock();
  s_last = r;
  s_stage = CAPTURE_DONE;
  last_unlock();
  if (out != NULL) *out = r;
  for (int i = 0; i < s_listeners; i++) s_on_done[i](&r);
  /* Hold the tiles on the shot just taken before live resumes, the way a
   * camera reviews a frame. They already carry the last frame before the
   * shutter, so this costs no decode.
   *
   * Only when there is something to review. A failed capture has no shot, and
   * freezing the panes for 450 ms after each attempt made a failing capture
   * path look like a failing screen. */
  if (r.ok) viewfinder_review(450);
  viewfinder_release();
  if (card_held) storage_release(STORAGE_USER_CAPTURE);
  capture_unlock();
  return r.ok ? ESP_OK : ESP_FAIL;
}

/* ---------------------------------------------------------------- */
/* async entry, for the shutter key and the physical button          */
/* ---------------------------------------------------------------- */

/*
 * Publish a report for a press that never became a capture.
 *
 * capture_fire() answers ESP_ERR_INVALID_STATE without touching s_stage or
 * s_last, which is right for the synchronous caller - kdp_server turns it into
 * a BUSY NACK on the spot. On this path there is nobody to return it to: the UI
 * queued the press, moved to its capturing screen and waits for capture_stage()
 * to reach CAPTURE_DONE, so a dropped press left the screen waiting for a
 * report that was never coming, until the next capture published one.
 *
 * capture_request() checks capture_busy() first, but that is a sample of a
 * try-lock: a bench command or a probe sweep can take the lock in the gap
 * between the check and this task's xQueueReceive.
 */
static void publish_busy(const char *source) {
  capture_report_t r;
  memset(&r, 0, sizeof r);
  r.request_us = esp_timer_get_time();
  snprintf(r.source, sizeof r.source, "%s", source != NULL ? source : "unknown");
  snprintf(r.mode, sizeof r.mode, "%s", config_str("mode", "wiggle"));
  r.clock_source = clock_source_str();
  clock_iso8601(r.captured_at, sizeof r.captured_at);
  r.captured_at_ms = clock_now_ms();
  fail(&r, "BUSY", "Camera busy. Press again.");
  klog("P4", "press dropped: %s", r.err_msg);
  /* Only over a stage nobody owns. A host-fired capture in flight owns the
   * stage and publishes its own report when it ends, which is also what ends
   * the UI's wait; writing DONE over it showed a finished press mid-capture. */
  last_lock();
  const bool free_stage = s_stage == CAPTURE_IDLE || s_stage == CAPTURE_DONE;
  if (free_stage) {
    s_last = r;
    s_stage = CAPTURE_DONE;
  }
  last_unlock();
  if (!free_stage) return;
  /* The listeners run on this task, the same as after a real capture. Both of
   * them - the gallery rescan and the upload enqueue - ignore a report that is
   * not ok, so this publishes the state without inventing any work. */
  for (int i = 0; i < s_listeners; i++) s_on_done[i](&r);
}

static void capture_task(void *arg) {
  (void)arg;
  for (;;) {
    char source[16];
    if (xQueueReceive(s_requests, source, portMAX_DELAY) != pdTRUE) continue;
    /* The card lock and the viewfinder hold both live inside capture_fire(),
     * so the host path through kdp_server gets them too. */
    if (capture_fire(source, NULL) == ESP_ERR_INVALID_STATE) publish_busy(source);
  }
}

bool capture_request(const char *source) {
  /* s_ready, not just s_requests: a part-built pipeline has the queue and no
   * task to drain it, and queuing into that is how the shutter went quiet
   * with nothing said (#210). */
  if (!s_ready || s_requests == NULL || capture_busy()) return false;
  /* Refused while an update session is open (#242); the UI asks
   * fw_update_busy() to say why. */
  if (fw_update_busy()) return false;
  char slot[16];
  snprintf(slot, sizeof slot, "%s", source != NULL ? source : "shutter");
  return xQueueSend(s_requests, slot, 0) == pdTRUE;
}

bool capture_ready(void) { return s_ready; }

uint32_t capture_ready_cams(void) { return s_workers_ready; }
uint32_t capture_asked_cams(void) { return s_asked_mask; }
uint32_t capture_frames_in(void) { return s_frames_in; }

capture_stage_t capture_stage(void) { return s_stage; }

int64_t capture_stage_since_us(void) { return s_stage_us; }

void capture_ack(void) {
  if (s_stage == CAPTURE_DONE) s_stage = CAPTURE_IDLE;
}

bool capture_busy(void) {
  if (s_lock == NULL) return false;
  /*
   * The semaphore DIRECTLY, not capture_lock(0)/capture_unlock().
   *
   * capture_lock() also calls cam_sched_capture_admit(), which increments
   * capture_waits when a probe is in flight, and capture_unlock() calls
   * cam_sched_capture_done(). The only caller of this is GET_RUNTIME_STATS
   * (kdp_server.c), so reading "is a capture running" moved the scheduler
   * counters the #132 gate is judged on: a host polling stats generated its
   * own capture_waits and probes_deferred. The header promised "exclusion for
   * exactly zero instructions" and this is what makes that true - it is now a
   * read of the semaphore and of nothing else.
   */
  if (xSemaphoreTake(s_lock, 0) != pdTRUE) return true;
  xSemaphoreGive(s_lock);
  return false;
}

void capture_last(capture_report_t *out) {
  if (out == NULL) return;
  last_lock();
  *out = s_last;
  last_unlock();
}

uint32_t capture_count(void) { return s_count; }

bool capture_has_flash(void) { return BOARD_FLASH_EN != BOARD_GPIO_NONE; }

void capture_on_done(capture_done_cb_t cb) {
  if (cb == NULL || s_listeners >= CAPTURE_MAX_LISTENERS) return;
  s_on_done[s_listeners++] = cb;
}

esp_err_t capture_init(const char *device_id) {
  if (s_lock != NULL) return ESP_OK;
#if KINO_ISR_WATCH
  /* From app_main, on CPU0 - the core camlink_init() put the link ISRs on, so
   * the watch is held off by exactly what holds them off.
   *
   * BENCH BUILDS ONLY. This was called unconditionally, in every image, and it
   * arms a gptimer at 1000 us whose handler is deliberately not IRAM-safe
   * (isr_watch.c) - ~1,000 extra interrupts per second competing for the same
   * budget #158 exists to protect, in order to measure that budget. See
   * KINO_ISR_WATCH in firmware/p4/main/CMakeLists.txt. */
  if (isr_watch_init() != ESP_OK) ESP_LOGW(TAG, "isr watch unavailable");
#endif
  if (device_id != NULL && device_id[0] != '\0') {
    snprintf(s_device_id, sizeof s_device_id, "%s", device_id);
  }

  s_lock = xSemaphoreCreateBinary();
  if (s_lock != NULL) xSemaphoreGive(s_lock); /* binary semaphores start taken */
  cam_sched_init(&s_sched);
  s_sched_lock = xSemaphoreCreateMutex();
  s_probe_clear = xSemaphoreCreateBinary(); /* starts taken: nothing to wake yet */
  s_card = xSemaphoreCreateMutex();
  s_last_lock = xSemaphoreCreateMutex();
  s_exposed = xEventGroupCreate();
  s_done = xEventGroupCreate();
  s_requests = xQueueCreate(1, 16);
  if (s_lock == NULL || s_card == NULL || s_exposed == NULL || s_done == NULL ||
      s_requests == NULL || s_sched_lock == NULL || s_probe_clear == NULL ||
      s_last_lock == NULL) {
    return ESP_ERR_NO_MEM;
  }
  memset(&s_last, 0, sizeof s_last);
  s_last.status = "none";
  s_last.clock_source = clock_source_str();

  for (int i = 0; i < CAPTURE_CAMS; i++) {
    s_worker[i].cam = i;
    s_worker[i].go = xSemaphoreCreateBinary();
    if (s_worker[i].go == NULL) return ESP_ERR_NO_MEM;
    char name[16];
    snprintf(name, sizeof name, "cap%d", i + 1);
    /* 8 KB, and it is a bring-up safety value rather than a measured fit.
     *
     * The 4 KB it replaces carried the note that the deepest thing here was
     * "chunk shuffling and a 96-byte snprintf". A bench read on 2026-08-28
     * disagreed: cap1 reported 32 bytes free of 4096, while cap2-4 - which no
     * node has ever answered on - still held ~3800. Only cap1 had walked the
     * transfer-then-SD-write path, and that path now also carries a per-chunk
     * klog, whose vsnprintf lands on this stack.
     *
     * All four, not cam1 alone: cap2-4 run the same function over the same
     * path and are shallow only because nothing has answered on them yet.
     *
     * Right-size all four after M1 / Gate A, from four live channels. Do not
     * trim this on a channel count of one. */
    /* Priority 5. Raising these to 8 was tried on 2026-08-29 on the theory
     * that the worker was being preempted for longer than the 1.39 ms the RX
     * FIFO tolerates, and it changed nothing - 0/5 either way - so the
     * difference between this path and CAMERA_TEST is not scheduling. */
    /*
     * CPU1, away from the link ISRs (#158).
     *
     * Priority never was the fault; the core is. store_frame() writes a whole
     * 100-300 KB PSRAM frame to the card while up to three siblings are still
     * mid-chunk - by design, so the card works during the transfers - and the
     * SD driver's cache writeback of that buffer runs in a critical section:
     * interrupts off on the running core for a millisecond or more, against
     * 1.39 ms of RX FIFO. camlink_init() runs from app_main on CPU0, so an
     * unpinned worker landing there took the tail off its siblings' chunks:
     * the 0.4.25 bench log shows READ timeouts holding 8055-8168 of ~8210 B
     * with nothing discarded, clustered at late offsets right where the first
     * camera finishes. Same fault and same fix as ui_task (ui.c) and the
     * viewfinder (viewfinder.c).
     */
    TaskHandle_t wh = NULL;
    if (xTaskCreatePinnedToCore(worker_task, name, TASK_STACK_CAP_WORKER, &s_worker[i], 5, &wh, 1) != pdPASS) {
      klog("P4", "no room for capture worker %d - the shutter will refuse", i + 1);
      return ESP_ERR_NO_MEM;
    }
    taskmon_register_sized(name, wh, TASK_STACK_CAP_WORKER);
    s_workers_ready |= 1u << i; /* only a task that exists can set its done bit */
  }
  /* 10 KB, not 6. The physical shutter runs the whole capture on THIS task,
   * and after the frames it runs on_capture_done(): upload_queue_enqueue_slots
   * -> upload_store_save -> cJSON_PrintUnformatted -> newlib sprintf, a chain
   * that overflowed 6 KB by 48 bytes on 2026-09-05 (coredump: mcause 0x1b
   * stack protection fault, sp 0x4ff46410 under pxStack 0x4ff46440) and
   * panicked the body on every shutter press of the evening. The bench had
   * never seen it: KDP's CAMERA_CAPTURE calls capture_fire() on the
   * kdp_server task and its 12 KB, so a hundred host-driven captures a day
   * kept this task at 5.7 KB free while the product path was 48 bytes over.
   * The margin is bought with 4 KB of internal RAM (#162 budget 93 KB free at
   * boot); the honest measurement is the physical-shutter soak in
   * HARDWARE_VALIDATION.md, not the host-driven one. */
  /* CPU1 as well: capture_fire runs thumb_write() - a full-frame hardware
   * decode with cache maintenance over megabytes - the moment the transfers
   * end, which is also the moment the viewfinder resumes pulling frames. */
  if (xTaskCreatePinnedToCore(capture_task, "capture", TASK_STACK_CAPTURE, NULL, 5, &s_task, 1) != pdPASS) {
    klog("P4", "no room for the capture task - the shutter will refuse");
    return ESP_ERR_NO_MEM;
  }
  taskmon_register_sized("capture", s_task, TASK_STACK_CAPTURE);

  gpio_setup();
  /* Last, and only here: every return above this line leaves a pipeline that
   * cannot take a photograph, and capture_request() has to be able to tell. */
  s_ready = true;
  if (s_flash_ready) {
    ESP_LOGI(TAG, "ready — %d workers, trigger on GPIO%d, flash on GPIO%d", CAPTURE_CAMS,
             BOARD_SYNC_OUT, BOARD_FLASH_EN);
  } else {
    ESP_LOGI(TAG, "ready — %d workers, trigger on GPIO%d, flash unassigned", CAPTURE_CAMS,
             BOARD_SYNC_OUT);
  }
  return ESP_OK;
}
