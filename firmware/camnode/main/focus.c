// The lens drive of an autofocus module: program load, search, park (#319).
#include "focus.h"

#include "camera.h"
#include "esp_camera_af.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "focus";

/* The focus processor's mailbox (OV5640 firmware interface). */
#define REG_CMD 0x3022    /* command */
#define REG_ACK 0x3023    /* written 1 with a command, reads 0 once it is taken */
#define REG_STATUS 0x3029 /* 0x70 idle, 0x00 searching, 0x10 focused */
#define CMD_SEARCH 0x03
#define CMD_RELEASE 0x08
#define CMD_ZONE_CENTRE 0x80 /* the default zone: the middle fifth of the frame each way */
#define STATUS_IDLE 0x70
#define STATUS_FOCUSED 0x10
#define STATUS_SEARCHING 0x00

/*
 * The voice coil's drive: ten bits, the high six in 0x3603[5:0] and the low
 * four in 0x3602[7:4]. 0x3602[3:0] is the slew setting and 0x3603 bit 7
 * powers the coil down. Read off cam1 on KD4-D121BC, 2026-12-28: 0x13/0x92
 * (313) after a search at 0.5 m, 0x80/0x00 after a release; a sweep written
 * through these two registers was sharpest at 313 and soft at 0, 160, 480
 * and 800.
 */
#define REG_VCM_LO 0x3602
#define REG_VCM_HI 0x3603
#define VCM_SLEW 0x02 /* what the focus program leaves there */
/* A search that has not ended by now has failed. Measured with the node on
 * a desk, 2026-12-28: 3.9 to 4.0 s in a dark room (exposure and gain at
 * their limits, so the slowest frames the sensor makes): about 2 s of coarse
 * sweep and 2 s of fine. */
#define SEARCH_MAX_US 5000000
/* A status of "focused" or "idle" this soon after the command is the one
 * from before it. */
#define SEARCH_MIN_US 120000
/* While the processor searches, the sensor's bus is its own: asked every
 * 30 ms for status and drive, no search ended (0 of 6 on two lenses); asked
 * every 1.7 s, cam4 ended all four. One status read per this long, and the
 * drive registers not at all until the search is over. */
#define SEARCH_READ_US 150000

/* How long a command may sit in the mailbox. The processor takes one inside
 * a frame period; 300 ms is three of the slowest. */
#define ACK_WAIT_MS 300
/* The load: 4 KB of single register writes, measured in the log line below. */
#define LOAD_TIMEOUT_MS 5000

typedef enum { LOAD_NONE, LOAD_RUNNING, LOAD_DONE, LOAD_FAILED } load_t;
static volatile load_t s_load = LOAD_NONE;
static volatile bool s_held; /* the lens is parked on a written position */
static volatile bool s_searching, s_failed, s_saw_busy;
static volatile int s_held_position = -1;
static volatile int64_t s_moved_us;
static int64_t s_read_us;

static int rd(sensor_t *s, int reg) { return s->get_reg != NULL ? s->get_reg(s, reg, 0xff) : -1; }
static bool wr(sensor_t *s, int reg, int v) {
  return s->set_reg != NULL && s->set_reg(s, reg, 0xff, v & 0xff) == 0;
}

static void load_task(void *arg) {
  (void)arg;
  sensor_t *s = esp_camera_sensor_get();
  const int64_t t0 = esp_timer_get_time();
  const esp_camera_af_config_t cfg = {
      .mode = ESP_CAMERA_AF_MODE_MANUAL, /* loaded and waiting; nothing searches by itself */
      .timeout_ms = LOAD_TIMEOUT_MS,
  };
  const esp_err_t err = s != NULL ? esp_camera_af_init(s, &cfg) : ESP_ERR_INVALID_STATE;
  const int ms = (int)((esp_timer_get_time() - t0) / 1000);
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "focus program loaded in %d ms, status 0x%02x", ms, rd(s, REG_STATUS));
    s_load = LOAD_DONE;
  } else {
    ESP_LOGW(TAG, "focus program not loaded after %d ms: %s", ms, esp_err_to_name(err));
    s_load = LOAD_FAILED;
  }
  vTaskDelete(NULL);
}

#ifdef KINO_FOCUS_BENCH
#include <stdio.h>
#include <string.h>
#include "esp_camera.h"

static volatile bool s_grab;

static void grab_task(void *arg) {
  (void)arg;
  for (;;) {
    if (!s_grab) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    camera_fb_t *fb = esp_camera_fb_get();
    if (fb != NULL) esp_camera_fb_return(fb);
    else vTaskDelay(pdMS_TO_TICKS(10));
  }
}

static void dump(sensor_t *s, const char *tag, int64_t t0) {
  printf("FB %s %4d ms st=%02x ack=%02x cmd=%02x 3603=%02x 3602=%02x w=%02x%02x gain=%02x%02x exp=%02x%02x avg=%02x\n", tag,
         (int)((esp_timer_get_time() - t0) / 1000), rd(s, REG_STATUS), rd(s, REG_ACK), rd(s, REG_CMD),
         rd(s, REG_VCM_HI), rd(s, REG_VCM_LO), rd(s, 0x3808), rd(s, 0x3809), rd(s, 0x350A), rd(s, 0x350B),
         rd(s, 0x3501), rd(s, 0x3502), rd(s, 0x56A1));
}

/* Keys: t search and trace every 50 ms; q search and look only at 1, 2, 3 s;
 * r release; d dump; g frames pulled on/off; s small frame; l large frame;
 * 0..9 park on n x 100. */
static void bench_task(void *arg) {
  (void)arg;
  xTaskCreate(grab_task, "fb_grab", 4096, NULL, 2, NULL);
  for (;;) {
    const int c = getchar();
    if (c == EOF) {
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    sensor_t *s = esp_camera_sensor_get();
    if (s == NULL || s_load != LOAD_DONE) {
      printf("FB not ready (load %d)\n", (int)s_load);
      continue;
    }
    const int64_t t0 = esp_timer_get_time();
    if (c == 't' || c == 'q') {
      dump(s, "before", t0);
      (void)wr(s, REG_ACK, 0x01);
      (void)wr(s, REG_CMD, CMD_SEARCH);
      bool busy = false;
      const int step = c == 't' ? 50 : 1000;
      for (int i = 0; i < 6000 / step; i++) {
        vTaskDelay(pdMS_TO_TICKS(step));
        const int st = rd(s, REG_STATUS);
        if (st == STATUS_SEARCHING) busy = true;
        if (c == 'q' || i % 4 == 0 || st != STATUS_SEARCHING) dump(s, c == 't' ? "trace" : "look", t0);
        if (busy && st != STATUS_SEARCHING) break;
      }
      dump(s, "end", t0);
    } else if (c == 'T') {
      /* the node's own path: camfocus_trigger() and camfocus_status(), as the body drives them */
      dump(s, "before", t0);
      printf("FB trigger: %d\n", (int)camfocus_trigger());
      camfocus_status_t st = {0};
      for (int i = 0; i < 70; i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
        camfocus_status(&st);
        if (strcmp(st.state, "searching") != 0) break;
      }
      printf("FB state %s position %d\n", st.state, st.position);
      dump(s, "end", t0);
    } else if (c == 'r') {
      (void)wr(s, REG_ACK, 0x01);
      (void)wr(s, REG_CMD, CMD_RELEASE);
      vTaskDelay(pdMS_TO_TICKS(100));
      dump(s, "released", t0);
    } else if (c == 'd') {
      dump(s, "dump", t0);
    } else if (c == 'g') {
      s_grab = !s_grab;
      printf("FB grab %d\n", (int)s_grab);
    } else if (c == 's' || c == 'l') {
      const int e = (int)camsensor_set_resolution(c == 's' ? "320x240" : "2048x1536"); /* the node's own record moves with it */
      vTaskDelay(pdMS_TO_TICKS(300));
      printf("FB framesize %c: %d\n", c, e);
      dump(s, "size", t0);
    } else if (c >= '0' && c <= '9') {
      printf("FB park %d: %d\n", (c - '0') * 100, (int)camfocus_set_position((c - '0') * 100));
      dump(s, "parked", t0);
    }
  }
}
#endif

void camfocus_start(void) {
  if (!camsensor_autofocus_capable() || s_load != LOAD_NONE) return;
#ifdef KINO_FOCUS_BENCH
  xTaskCreate(bench_task, "focus_bench", 4096, NULL, 2, NULL);
#endif
  s_load = LOAD_RUNNING;
  /* Below the link task (10), so a request is answered while this writes. */
  if (xTaskCreate(load_task, "focus_load", 4096, NULL, 2, NULL) != pdPASS) s_load = LOAD_FAILED;
}

void camfocus_status(camfocus_status_t *out) {
  if (out == NULL) return;
  out->raw = -1;
  out->position = -1;
  switch (s_load) {
    case LOAD_NONE: out->state = "none"; return;
    case LOAD_RUNNING: out->state = "loading"; return;
    case LOAD_FAILED: out->state = "load-failed"; return;
    default: break;
  }
  sensor_t *s = esp_camera_sensor_get();
  if (s == NULL) {
    out->state = "busy";
    return;
  }
  if (s_searching) {
    const int64_t now = esp_timer_get_time();
    if (now - s_read_us < SEARCH_READ_US && now - s_moved_us < SEARCH_MAX_US) {
      out->state = "searching";
      return;
    }
    s_read_us = now;
    out->raw = rd(s, REG_STATUS);
    const int64_t age = now - s_moved_us;
    if (out->raw == STATUS_SEARCHING) s_saw_busy = true;
    const bool over = s_saw_busy || age >= SEARCH_MIN_US;
    const bool found = out->raw == STATUS_FOCUSED && over;
    const bool lost = (out->raw == STATUS_IDLE && over) || age >= SEARCH_MAX_US;
    if (!found && !lost) {
      out->state = "searching";
      return;
    }
  } else {
    out->raw = rd(s, REG_STATUS);
  }
  const int hi = rd(s, REG_VCM_HI), lo = rd(s, REG_VCM_LO);
  /* A powered-down coil is at rest whatever the drive bits say. */
  if (hi >= 0 && lo >= 0) out->position = (hi & 0x80) ? 0 : ((hi & 0x3f) << 4) | ((lo >> 4) & 0x0f);
  if (s_searching) {
    const int64_t age = esp_timer_get_time() - s_moved_us;
    if (out->raw == STATUS_SEARCHING) s_saw_busy = true;
    const bool over = s_saw_busy || age >= SEARCH_MIN_US;
    if (out->raw == STATUS_FOCUSED && over) {
      s_searching = false;
    } else if ((out->raw == STATUS_IDLE && over) || age >= SEARCH_MAX_US) {
      /* A search that has not ended is taken off the processor: measured on
       * cam1, one that hung kept the mailbox (0x3023 at 1) and the coil off
       * until a release. */
      if (out->raw != STATUS_IDLE) {
        (void)wr(s, REG_ACK, 0x01);
        (void)wr(s, REG_CMD, CMD_RELEASE);
      }
      s_searching = false;
      s_failed = true;
    } else {
      out->state = "searching";
      return;
    }
  }
  if (s_held) out->state = "held";
  else if (s_failed) out->state = "failed";
  else if (out->raw == STATUS_IDLE) out->state = "idle";
  else if (out->raw == STATUS_FOCUSED) out->state = "focused";
  else if (out->raw == STATUS_SEARCHING) out->state = "searching";
  else out->state = "busy";
}

/* One command into the mailbox, and with `wait` until it is taken. A search
 * keeps the mailbox until it ends (measured: the acknowledge was still set
 * 300 ms after a search began), so a search is not waited for here. */
static esp_err_t command(sensor_t *s, int cmd, bool wait) {
  if (!wr(s, REG_ACK, 0x01) || !wr(s, REG_CMD, cmd)) return ESP_FAIL;
  if (!wait) return ESP_OK;
  const int64_t end = esp_timer_get_time() + (int64_t)ACK_WAIT_MS * 1000;
  for (;;) {
    const int ack = rd(s, REG_ACK);
    if (ack == 0) return ESP_OK;
    if (ack < 0) return ESP_FAIL;
    if (esp_timer_get_time() >= end) return ESP_ERR_TIMEOUT;
    vTaskDelay(1);
  }
}

static sensor_t *ready_sensor(void) { return s_load == LOAD_DONE ? esp_camera_sensor_get() : NULL; }

esp_err_t camfocus_trigger(void) {
  sensor_t *s = ready_sensor();
  if (s == NULL) return ESP_ERR_INVALID_STATE;
  s_held = false;
  s_failed = false;
  s_saw_busy = false;
  s_held_position = -1;
  /*
   * On the photograph's frame size, never a finder's. Measured on a node on
   * a desk, 2026-12-28: at 320x240 the processor takes the command, reports
   * "searching" and never powers the coil, with frames pulled or not; the
   * moment the sensor is put back on 2048x1536 that same search starts to
   * sweep and ends. This is what every hung search on the carrier was: the
   * finder had left the lens on its small frame.
   */
  const esp_err_t size = camsensor_ensure_photo_size();
  if (size != ESP_OK) return size;
  /*
   * The zone, laid again on this frame. OmniVision's firmware guide (VCM AF
   * module, v1.0, 4.2): the zone configuration has to be launched again
   * after the resolution registers change, and the finder changes them
   * between every two photographs. 0x80 is the default zone, 16 x 12 of the
   * 80 x 60 grid in the centre, which the guide recommends for a subject in
   * the middle. A search still runs when this is not acknowledged: it ran
   * without it before.
   */
  const esp_err_t zone = command(s, CMD_ZONE_CENTRE, true);
  if (zone != ESP_OK) ESP_LOGW(TAG, "centre zone not acknowledged: %s", esp_err_to_name(zone));
  s_moved_us = esp_timer_get_time();
  s_read_us = s_moved_us;
  const esp_err_t err = command(s, CMD_SEARCH, false);
  s_searching = err == ESP_OK;
  return err;
}

esp_err_t camfocus_release(void) {
  sensor_t *s = ready_sensor();
  if (s == NULL) return ESP_ERR_INVALID_STATE;
  s_held = false;
  s_searching = false;
  s_failed = false;
  s_held_position = -1;
  s_moved_us = esp_timer_get_time();
  return command(s, CMD_RELEASE, true);
}

esp_err_t camfocus_set_position(int position) {
  sensor_t *s = ready_sensor();
  if (s == NULL) return ESP_ERR_INVALID_STATE;
  if (position < 0) position = 0;
  if (position > 1023) position = 1023;
  /* Already parked there: the body asks before every press, and a lens
   * that has not been told to move has nothing to settle. */
  if (s_held && s_held_position == position) return ESP_OK;
  /* The search off first, so the processor is not driving the coil while
   * the position is written under it. */
  const int raw = rd(s, REG_STATUS);
  if (raw != STATUS_IDLE) {
    const esp_err_t err = command(s, CMD_RELEASE, true);
    if (err != ESP_OK) return err;
  }
  if (!wr(s, REG_VCM_HI, (position >> 4) & 0x3f) ||
      !wr(s, REG_VCM_LO, ((position & 0x0f) << 4) | VCM_SLEW)) {
    return ESP_FAIL;
  }
  s_held = true;
  s_searching = false;
  s_failed = false;
  s_held_position = position;
  s_moved_us = esp_timer_get_time();
  return ESP_OK;
}

int64_t camfocus_moved_us(void) { return s_moved_us; }
