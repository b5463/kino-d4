// Node-link server: answers the P4 over UART using KDP framing with the
// node_link command namespace. Single-threaded — one request at a time is
// the link's design; the P4 correlates by sequence id.
#include "node_server.h"

#include <stdio.h>
#include <string.h>

#include "board_xiao_s3.h"
#include "camera.h"
#include "cJSON.h"
#include "driver/temperature_sensor.h"
#include "driver/uart.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "focus.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kdp/decoder.h"
#include "kdp/packet.h"
#include "kdp/protocol.h"
#include "node_internal.h"
#include "node_link/node_link.h"

static const char *TAG = "node_server";

#define LINK_RX_BUF 4096
#define LINK_TX_BUF 0 /* blocking writes */
/*
 * The RX FIFO interrupt, at 32 of 128 bytes; the driver's default is 120.
 *
 * A request fits the FIFO and never reached 120, but a firmware chunk is
 * about 2070 B and the body keeps the link at its working rate during an
 * update. At 120 the ISR has 8 byte times to empty the FIFO: 87 us at 921600,
 * 16 us at 5 Mbaud, and one overrun loses the chunk and with it the session.
 * 32 leaves 96 bytes, and is what the body runs (cam_link.c).
 */
#define LINK_RX_FULL_THRESHOLD 32

/*
 * Largest offset or length a READ may name.
 *
 * The node holds exactly one JPEG in PSRAM, in a 1 MiB buffer, and the
 * largest measured is 636,645 B (2048x1536, a dim room), so 16 MiB is far
 * above any legitimate value.
 * It exists so a garbled or negative number is rejected as an argument
 * instead of becoming a size_t by an undefined conversion.
 */
#define READ_ARG_MAX (16 * 1024 * 1024)

static char s_session_id[16];
static const char *s_state = NL_STATE_BOOTING;

// The held frame: one capture lives in PSRAM until the P4 releases it or
// requests the next capture.
static camera_fb_t *s_fb;
/*
 * Frame ids, scoped to this boot.
 *
 * This started at 0 on every boot, so after a node reset the ids ALIASED: a
 * P4 that had reached frame 7, and a node that rebooted and reached 7 again,
 * agree on an id that names two different frames. A READ for the P4's frame 7
 * would then be answered out of the new one, and handle_release's BAD_ID
 * check - the whole point of which is that a late RELEASE must not free a
 * later frame - passes.
 *
 * The seed is the session id the P4 gets in HELLO, so the two ends are talking
 * about the same generation, and the low bits are cleared so an id is still
 * short in a log. A reboot mid-session therefore produces ids the P4 cannot
 * mistake for the ones it already holds.
 */
static uint32_t s_frame_id;

/* The CAPTURE request that made the held frame, the frame's CRC and its
 * freshness verdict. STATUS repeats them so a body that lost the CAPTURE
 * reply can tell this frame is the one it asked for (0.4.79). */
static uint32_t s_frame_seq;
static char s_frame_crc[12];
static bool s_frame_fresh;

/*
 * Inbound frames only, and they are small.
 *
 * KDP_MAX_FRAME is 16402 bytes because the KDP payload cap is 16 KB, but the
 * P4 never sends the node anything of that shape. The largest request on this
 * link is READ - {"frameId":N,"offset":N,"length":N} - which cam_link.c builds
 * in a 96-byte buffer; CAPTURE with a resolution and a quality is about 50
 * bytes. 256 bytes of payload is four times the largest request and leaves
 * room for a field being added without a resize. The decoder contract
 * (decoder.h, kdp_decoder_init) is explicit that the storage may be smaller
 * than KDP_MAX_FRAME: "a smaller buffer still runs, but any frame whose total
 * size exceeds cap is resynced past like a corrupt length", and a resync shows
 * up in the STATUS counters rather than running off the end of this array.
 */
/* Plus a firmware chunk: NL_CMD_FW_CHUNK is the one request that carries
 * data, 4 bytes of offset and up to NL_FW_CHUNK_MAX of image. */
#define LINK_DECODE_PAYLOAD_MAX (NL_FW_CHUNK_MAX + 4 + 256)
static uint8_t s_decode_buf[KDP_HEADER_LEN + LINK_DECODE_PAYLOAD_MAX + KDP_CRC_LEN];
static kdp_decoder_t s_decoder;

// Reply frames: header + chunk + CRC is the largest we ever send.
static uint8_t s_tx_buf[KDP_HEADER_LEN + NL_CHUNK_MAX + KDP_CRC_LEN];

void node_server_set_state(const char *state) { s_state = state; }

bool node_frame_held(void) { return s_fb != NULL; }

/* Give the held frame back to the driver, if one is held. */
void node_frame_drop(void) {
  if (s_fb == NULL) return;
  camsensor_release(s_fb);
  s_fb = NULL;
}

/* Hold `fb` as the frame READ serves. Returns its id. */
uint32_t node_frame_hold(camera_fb_t *fb) {
  s_fb = fb;
  s_frame_crc[0] = '\0';
  return ++s_frame_id;
}

void node_frame_describe(uint32_t seq, const char *crc_hex, bool fresh) {
  s_frame_seq = seq;
  snprintf(s_frame_crc, sizeof s_frame_crc, "%s", crc_hex);
  s_frame_fresh = fresh;
}

static const char *reset_reason_str(void) {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_EXT: return "external";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int-wdt";
    case ESP_RST_TASK_WDT: return "task-wdt";
    case ESP_RST_WDT: return "wdt";
    case ESP_RST_DEEPSLEEP: return "deep-sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "sdio";
    case ESP_RST_USB: return "usb";
    case ESP_RST_JTAG: return "jtag";
    default: return "unknown";
  }
}

/* Internal SRAM only. esp_get_free_heap_size() counts PSRAM too under
 * CONFIG_SPIRAM_USE_MALLOC, so heapKB tracked psramKB and an exhausted
 * internal pool could not be seen from the body (#211). */
uint32_t node_heap_kb(void) {
  return (uint32_t)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
}
uint32_t node_psram_kb(void) {
  return (uint32_t)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
}

static temperature_sensor_handle_t s_tsens;

/** Adds "tempC" as a real reading or null — never a fabricated number. */
static void add_temp(cJSON *json) {
  float celsius = 0;
  if (s_tsens != NULL && temperature_sensor_get_celsius(s_tsens, &celsius) == ESP_OK) {
    cJSON_AddNumberToObject(json, "tempC", (double)((int)(celsius + 0.5f)));
  } else {
    cJSON_AddNullToObject(json, "tempC");
  }
}

/* Replies the UART would not take. A short or failed write is why the P4 sees
 * a timeout, so it has to be visible as something other than the node being
 * slow; STATUS publishes it. */
static uint32_t s_tx_write_errors;

/* Inbound frames dropped for carrying RESPONSE/ERROR framing on a link that
 * only ever receives requests. */
static uint32_t s_rx_bad_framing;

static void send_frame(uint8_t type, uint8_t flags, uint32_t seq, const uint8_t *payload,
                       uint32_t len) {
  size_t total = kdp_encode_frame(s_tx_buf, sizeof s_tx_buf, NL_PROTOCOL_VERSION, type,
                                  flags, seq, payload, len);
  if (total == 0) {
    ESP_LOGE(TAG, "encode failed (len %lu)", (unsigned long)len);
    return;
  }
  /* The return was discarded. LINK_TX_BUF is 0, so writes are blocking and a
   * short return means the driver refused - the P4 then waits out its whole
   * budget and charges the silence to this node, with nothing on either end
   * recording that the reply was never sent. */
  const int written = uart_write_bytes(BOARD_LINK_UART_NUM, s_tx_buf, total);
  if (written < 0 || (size_t)written != total) {
    s_tx_write_errors++;
    ESP_LOGE(TAG, "uart write %d of %u B for type 0x%02x", written, (unsigned)total, type);
  }
}

/* What goes out when a reply could not be built: cJSON had no memory for the
 * object or for its text. A constant, so it needs none, and the body gets a
 * refusal inside its timeout where it used to get silence. */
static const char OOM_NACK[] = "{\"code\":\"INTERNAL_ERROR\",\"message\":\"Out of memory\"}";

/* Print, send, free. Owns `json`. NULL is the out-of-memory case; cJSON_Add*
 * on a NULL object does nothing, so a handler needs no check of its own. */
static void send_reply(uint8_t type, uint8_t flags, uint32_t seq, cJSON *json) {
  char *text = json != NULL ? cJSON_PrintUnformatted(json) : NULL;
  cJSON_Delete(json);
  if (text == NULL) {
    send_frame(type, KDP_FLAG_RESPONSE | KDP_FLAG_ERROR, seq, (const uint8_t *)OOM_NACK,
               sizeof OOM_NACK - 1);
    return;
  }
  send_frame(type, flags, seq, (const uint8_t *)text, strlen(text));
  cJSON_free(text);
}

void node_send_json(uint8_t type, uint32_t seq, cJSON *json) {
  send_reply(type, KDP_FLAG_RESPONSE, seq, json);
}

void node_send_nack(uint8_t type, uint32_t seq, const char *code, const char *message) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "code", code);
  cJSON_AddStringToObject(json, "message", message);
  send_reply(type, KDP_FLAG_RESPONSE | KDP_FLAG_ERROR, seq, json);
}

static void handle_hello(uint32_t seq) {
  node_fw_confirm_running();
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "product", "KINO-CAMNODE");
  cJSON_AddNumberToObject(json, "protocol", NL_PROTOCOL_VERSION);
  cJSON_AddStringToObject(json, "firmware", KINO_FW_VERSION);
  /* Which OTA slot is running, for the P4's FW_QUERY and the bench. */
  {
    const esp_partition_t *run = esp_ota_get_running_partition();
    cJSON_AddStringToObject(json, "slot", run != NULL ? run->label : "");
  }
  cJSON_AddStringToObject(json, "sessionId", s_session_id);
  cJSON_AddStringToObject(json, "resetReason", reset_reason_str());
  esp_chip_info_t chip;
  esp_chip_info(&chip);
  cJSON_AddNumberToObject(json, "chipRevision", chip.revision);
  cJSON_AddNumberToObject(json, "heapKB", node_heap_kb());
  cJSON_AddNumberToObject(json, "psramKB", node_psram_kb());
  /* The least this task's stack has had free since boot, in bytes (#211). Every
   * request is served on this task, so this is the node's deepest call. */
  cJSON_AddNumberToObject(json, "stackFreeB", (double)uxTaskGetStackHighWaterMark(NULL));
  /* The rate this reply is leaving at, not the power-on default. */
  cJSON_AddNumberToObject(json, "baud", (double)node_baud());
  node_sync_add_json(json);
  if (camsensor_detected()) {
    char pid[8];
    snprintf(pid, sizeof pid, "0x%04x", camsensor_pid());
    cJSON_AddStringToObject(json, "sensor", camsensor_name());
    cJSON_AddStringToObject(json, "sensorPid", pid);
  } else {
    cJSON_AddNullToObject(json, "sensor");
    cJSON_AddNullToObject(json, "sensorPid");
  }
  cJSON_AddBoolToObject(json, "sensorDetected", camsensor_detected());
  // Sensor-model AF support only; whether the module's VCM is powered
  // (AFVDD) is a bench fact this node cannot know.
  cJSON_AddBoolToObject(json, "autofocus", camsensor_autofocus_capable());
  if (camsensor_max_resolution() != NULL) {
    cJSON_AddStringToObject(json, "maxResolution", camsensor_max_resolution());
  } else {
    cJSON_AddNullToObject(json, "maxResolution");
  }
  node_send_json(NL_CMD_HELLO, seq, json);
}

/**
 * Add `sensor` / `applied` to a reply: the fields the node has actually
 * written, and only those.
 *
 * The object is omitted entirely rather than filled with zeros, because every
 * field here has a meaningful zero - aeLevel 0 is the sensor's own metering
 * target, denoise 0 is denoise off - so a zeroed object would read as a set of
 * deliberate settings and end up in a photograph's META.JSON as one.
 */
static void add_sensor_object(cJSON *parent, const char *key) {
  camsensor_settings_t s;
  camsensor_applied(&s);
  if (!s.has_ae_level && !s.has_gain_ceiling && !s.has_denoise && !s.has_sharpness &&
      !s.has_quality && !s.has_shutter_max) {
    return;
  }
  cJSON *o = cJSON_AddObjectToObject(parent, key);
  if (o == NULL) return;
  if (s.has_ae_level) cJSON_AddNumberToObject(o, "aeLevel", s.ae_level);
  if (s.has_gain_ceiling) cJSON_AddNumberToObject(o, "gainCeiling", s.gain_ceiling);
  if (s.has_denoise) cJSON_AddNumberToObject(o, "denoise", s.denoise);
  if (s.has_sharpness) cJSON_AddNumberToObject(o, "sharpness", s.sharpness);
  if (s.has_quality) cJSON_AddNumberToObject(o, "quality", s.quality);
  if (s.has_shutter_max) cJSON_AddNumberToObject(o, "shutterMaxMs", s.shutter_max_ms);
}

/** The loops' registers, for the body to copy across the four (#263). Left
 * out when the bus did not answer, so the body locks nothing on a guess. */
static void add_loop_object(cJSON *parent) {
  camsensor_loop_t l;
  if (camsensor_read_loop(&l) != ESP_OK) return;
  cJSON *o = cJSON_AddObjectToObject(parent, "loop");
  if (o == NULL) return;
  cJSON_AddNumberToObject(o, "exposure", (double)l.exposure);
  cJSON_AddNumberToObject(o, "gain", (double)l.gain);
  cJSON_AddNumberToObject(o, "awbR", (double)l.awb_r);
  cJSON_AddNumberToObject(o, "awbG", (double)l.awb_g);
  cJSON_AddNumberToObject(o, "awbB", (double)l.awb_b);
  cJSON_AddBoolToObject(o, "locked", l.locked);
}

/** The lens drive, on STATUS and on every FOCUS reply. Left out on a sensor
 * with no focus processor, so an OV3660 node's replies do not change. */
static void add_focus_object(cJSON *parent) {
  camfocus_status_t f;
  camfocus_status(&f);
  if (strcmp(f.state, "none") == 0) return;
  cJSON *o = cJSON_AddObjectToObject(parent, "focus");
  if (o == NULL) return;
  cJSON_AddStringToObject(o, "state", f.state);
  if (f.raw >= 0) cJSON_AddNumberToObject(o, "raw", f.raw);
  if (f.position >= 0) cJSON_AddNumberToObject(o, "position", f.position);
}

static void handle_status(uint32_t seq) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "state", s_state);
  if (s_fb != NULL) {
    cJSON_AddNumberToObject(json, "frameId", s_frame_id);
    cJSON_AddNumberToObject(json, "frameSize", (double)s_fb->len);
    if (s_frame_crc[0] != '\0') {
      cJSON_AddNumberToObject(json, "frameSeq", (double)s_frame_seq);
      cJSON_AddStringToObject(json, "frameCrc", s_frame_crc);
      cJSON_AddBoolToObject(json, "frameFresh", s_frame_fresh);
    }
  } else {
    cJSON_AddNullToObject(json, "frameId");
  }
  cJSON_AddNumberToObject(json, "heapKB", node_heap_kb());
  cJSON_AddNumberToObject(json, "psramKB", node_psram_kb());
  /* The least this task's stack has had free since boot, in bytes (#211). Every
   * request is served on this task, so this is the node's deepest call. */
  cJSON_AddNumberToObject(json, "stackFreeB", (double)uxTaskGetStackHighWaterMark(NULL));
  add_temp(json);
  cJSON_AddNumberToObject(json, "crcFailures", s_decoder.stats.crc_failures);
  cJSON_AddNumberToObject(json, "resyncs", s_decoder.stats.resyncs);
  /* Replies the UART refused, and inbound frames dropped for carrying reply
   * framing. Both used to be invisible: the P4 saw a timeout either way and
   * charged it to a slow node. */
  cJSON_AddNumberToObject(json, "txWriteErrors", (double)s_tx_write_errors);
  cJSON_AddNumberToObject(json, "rxBadFraming", (double)s_rx_bad_framing);
  node_sync_add_json(json);
  /* What NL_CMD_SENSOR has got into the sensor since this node booted. For a
   * person at a terminal: the P4 does not parse it, and tells a node reset by
   * HELLO's sessionId (node_link.h). */
  add_sensor_object(json, "sensor");
  add_loop_object(json);
  add_focus_object(json);
  node_send_json(NL_CMD_STATUS, seq, json);
}

/*
 * A whole number off the wire, 0..max. False for anything else: casting a
 * negative, huge or fractional double to uint32_t is undefined, and on a link
 * where corruption is routine a wrong frame-id match frees a frame the body
 * still needs (#211). READ's offset and length are guarded the same way.
 */
static bool wire_u32(const cJSON *item, uint32_t max, uint32_t *out) {
  if (!cJSON_IsNumber(item)) return false;
  const double v = item->valuedouble;
  if (!(v >= 0.0 && v <= (double)max)) return false;
  const uint32_t n = (uint32_t)v;
  if ((double)n != v) return false;
  *out = n;
  return true;
}

/* One optional knob of NL_CMD_SENSOR: absent, or not a number, leaves it
 * alone. camsensor_apply() does the clamping. */
static void opt_int(const cJSON *req, const char *key, bool *has, int *out) {
  const cJSON *v = cJSON_GetObjectItem(req, key);
  if (!cJSON_IsNumber(v)) return;
  *has = true;
  *out = v->valueint;
}

static void handle_sensor(uint32_t seq, cJSON *req) {
  if (!camsensor_detected()) {
    node_send_nack(NL_CMD_SENSOR, seq, "HARDWARE_ERROR", "No sensor detected");
    return;
  }
  /* Every field optional: an absent one leaves that knob alone. That is what
   * lets the P4 send only what changed since its last apply, so a capture with
   * nothing new to say costs no round trip at all. */
  camsensor_settings_t want;
  memset(&want, 0, sizeof want);
  opt_int(req, "aeLevel", &want.has_ae_level, &want.ae_level);
  opt_int(req, "gainCeiling", &want.has_gain_ceiling, &want.gain_ceiling);
  opt_int(req, "denoise", &want.has_denoise, &want.denoise);
  opt_int(req, "sharpness", &want.has_sharpness, &want.sharpness);
  opt_int(req, "quality", &want.has_quality, &want.quality);
  opt_int(req, "shutterMaxMs", &want.has_shutter_max, &want.shutter_max_ms);

  if (camsensor_apply(&want) != ESP_OK) {
    node_send_nack(NL_CMD_SENSOR, seq, "HARDWARE_ERROR", "Sensor did not answer");
    return;
  }
  /* `loop`: an object freezes both loops on its registers, null lets them
   * go, absent leaves them. The body sends one node's loops to all four
   * before the trigger (#263). */
  const cJSON *v = cJSON_GetObjectItem(req, "loop");
  if (cJSON_IsObject(v)) {
    /* Checked against the registers' widths (camera.h) before the cast, the
     * way a frame id is. Exposure and gain are required and not zero; an AWB
     * gain that is absent is 1.0. */
    camsensor_loop_t l = {.awb_r = 0x400, .awb_g = 0x400, .awb_b = 0x400};
    const cJSON *r = cJSON_GetObjectItem(v, "awbR");
    const cJSON *g = cJSON_GetObjectItem(v, "awbG");
    const cJSON *b = cJSON_GetObjectItem(v, "awbB");
    if (!wire_u32(cJSON_GetObjectItem(v, "exposure"), 0xFFFFF, &l.exposure) || l.exposure == 0 ||
        !wire_u32(cJSON_GetObjectItem(v, "gain"), 0x3FF, &l.gain) || l.gain == 0 ||
        (cJSON_IsNumber(r) && !wire_u32(r, 0xFFF, &l.awb_r)) ||
        (cJSON_IsNumber(g) && !wire_u32(g, 0xFFF, &l.awb_g)) ||
        (cJSON_IsNumber(b) && !wire_u32(b, 0xFFF, &l.awb_b))) {
      node_send_nack(NL_CMD_SENSOR, seq, "INVALID_ARGUMENT", "loop needs exposure and gain in range");
      return;
    }
    /* The request was good and the bus was not: say which. camsensor_lock_loop
     * has put the loops back on automatic. */
    if (camsensor_lock_loop(&l) != ESP_OK) {
      node_send_nack(NL_CMD_SENSOR, seq, "HARDWARE_ERROR", "Sensor did not take the loop");
      return;
    }
  } else if (cJSON_IsNull(v)) {
    (void)camsensor_unlock_loop();
  }

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  /* The node's whole last-applied set, after clamping and snapping - not an
   * echo of the request. The P4 writes this into META.JSON, so a photograph
   * says what the sensor was told rather than what someone asked for. */
  add_sensor_object(json, "applied");
  add_loop_object(json);
  node_send_json(NL_CMD_SENSOR, seq, json);
}

static void handle_focus(uint32_t seq, cJSON *req) {
  camfocus_status_t f;
  camfocus_status(&f);
  if (strcmp(f.state, "none") == 0) {
    node_send_nack(NL_CMD_FOCUS, seq, "UNSUPPORTED_COMMAND", "No focus drive on this sensor");
    return;
  }
  const cJSON *action = cJSON_GetObjectItem(req, "action");
  const char *a = cJSON_IsString(action) ? action->valuestring : "status";
  esp_err_t err = ESP_OK;
  if (strcmp(a, "trigger") == 0) {
    err = camfocus_trigger();
  } else if (strcmp(a, "release") == 0) {
    err = camfocus_release();
  } else if (strcmp(a, "set") == 0) {
    uint32_t position = 0;
    if (!wire_u32(cJSON_GetObjectItem(req, "position"), 1023, &position)) {
      node_send_nack(NL_CMD_FOCUS, seq, "INVALID_ARGUMENT", "position must be 0..1023");
      return;
    }
    err = camfocus_set_position((int)position);
  } else if (strcmp(a, "status") != 0) {
    node_send_nack(NL_CMD_FOCUS, seq, "INVALID_ARGUMENT", "Unknown focus action");
    return;
  }
  if (err == ESP_ERR_INVALID_STATE) {
    node_send_nack(NL_CMD_FOCUS, seq, "NOT_READY", "The focus program is not loaded");
    return;
  }
  if (err != ESP_OK) {
    node_send_nack(NL_CMD_FOCUS, seq, "HARDWARE_ERROR", "The focus processor did not answer");
    return;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  add_focus_object(json);
  node_send_json(NL_CMD_FOCUS, seq, json);
}

static void handle_read(uint32_t seq, cJSON *req) {
  const cJSON *frame_id = cJSON_GetObjectItem(req, "frameId");
  const cJSON *offset = cJSON_GetObjectItem(req, "offset");
  const cJSON *length = cJSON_GetObjectItem(req, "length");
  if (!cJSON_IsNumber(frame_id) || !cJSON_IsNumber(offset) || !cJSON_IsNumber(length)) {
    node_send_nack(NL_CMD_READ, seq, "INVALID_ARGUMENT", "frameId, offset, length required");
    return;
  }
  uint32_t read_id = 0;
  if (s_fb == NULL || !wire_u32(frame_id, UINT32_MAX, &read_id) || read_id != s_frame_id) {
    node_send_nack(NL_CMD_READ, seq, "BAD_ID", "No such frame held");
    return;
  }
  /*
   * Range-checked BEFORE the cast.
   *
   * These were cast straight from valuedouble. A negative offset - or a NaN,
   * which cJSON accepts nothing of, but a garbled digit run can produce a
   * value beyond 2^32 - converts to size_t by wrapping, so `-1` became
   * 0xFFFFFFFF (or 2^64-1) and `off >= s_fb->len` then took the len=0 branch
   * by luck rather than by check. Undefined conversion is not a bounds test.
   */
  const double off_raw = offset->valuedouble;
  const double len_raw = length->valuedouble;
  if (off_raw < 0 || off_raw > (double)READ_ARG_MAX || len_raw < 0 ||
      len_raw > (double)READ_ARG_MAX) {
    node_send_nack(NL_CMD_READ, seq, "INVALID_ARGUMENT", "offset and length must be in range");
    return;
  }
  size_t off = (size_t)off_raw;
  size_t len = (size_t)len_raw;
  if (len > NL_CHUNK_MAX) len = NL_CHUNK_MAX;
  /* Past EOF reads return short, not an error - that zero-length reply is how
   * the P4 learns the transfer is done. Send the base pointer for it: s_fb->buf
   * + off with off past the end is a pointer outside the object, which is
   * undefined even though nothing is read through it at len 0. */
  const uint8_t *src = s_fb->buf;
  if (off >= s_fb->len) {
    len = 0;
  } else {
    if (off + len > s_fb->len) len = s_fb->len - off;
    src += off;
  }

  s_state = NL_STATE_TRANSFERRING;
  send_frame(NL_CMD_READ, KDP_FLAG_RESPONSE | KDP_FLAG_BINARY, seq, src, (uint32_t)len);
  /* Back to holding a frame. TRANSFERRING describes a chunk in flight, and
   * uart_write_bytes has returned, so leaving it set made STATUS report a
   * transfer that had finished - the last chunk of every capture left the node
   * looking busy until the next command changed the state. */
  s_state = NL_STATE_JPEG_READY;
}

static void handle_release(uint32_t seq, cJSON *req) {
  /* RELEASE carries frameId (node_link.h) and it has to be checked, the same
   * way handle_read checks it. A late RELEASE for frame N - a retry, or a
   * reply the P4 had already given up waiting for - arriving after capture
   * N+1 would otherwise free N+1, and the READ that follows answers BAD_ID on
   * a transfer that was healthy.
   *
   * Compared against s_frame_id, not against s_fb: a repeat RELEASE for the
   * frame just released names the current id with nothing held, and that is
   * the idempotent case, not an error. A request that names no frameId at all
   * keeps the old unconditional behaviour. */
  const cJSON *frame_id = cJSON_GetObjectItem(req, "frameId");
  uint32_t release_id = 0;
  if (cJSON_IsNumber(frame_id) &&
      (!wire_u32(frame_id, UINT32_MAX, &release_id) || release_id != s_frame_id)) {
    node_send_nack(NL_CMD_RELEASE, seq, "BAD_ID", "No such frame held");
    return;
  }
  node_frame_drop();
  s_state = camsensor_detected() ? NL_STATE_READY : NL_STATE_ERROR;
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  node_send_json(NL_CMD_RELEASE, seq, json);
}

/*
 * Bytes from before a rate change are noise at the new rate. Out of the
 * driver here; out of the decoder when server_task is next outside a push,
 * because this can run inside the decoder's own callback. Without the second
 * half a partial frame from the old rate sat in the decoder and swallowed the
 * first requests at the new one.
 */
static bool s_rx_drop;

void node_link_drop_rx(void) {
  uart_flush_input(BOARD_LINK_UART_NUM);
  s_rx_drop = true;
}

static void on_frame(const kdp_frame_t *frame, void *ctx) {
  (void)ctx;
  /*
   * Requests only. The P4 is the only initiator on this link and the node
   * sends no events, so a frame arriving with RESPONSE or ERROR set is either
   * this node's own reply looped back on a miswired harness or a stray from
   * another channel. Dispatching it ran a real command - a looped-back
   * RELEASE reply would free the held frame mid-transfer.
   *
   * Silently dropped, not NACKed: answering a response with a response is how
   * a loop becomes a storm. kdp_server.c rejects the mirror case on the host
   * link for the same reason.
   */
  if ((frame->flags & (KDP_FLAG_RESPONSE | KDP_FLAG_ERROR)) != 0) {
    s_rx_bad_framing++;
    return;
  }
  /* After the guard above, so a stray reply with another version byte is
   * dropped like any other reply and not answered. */
  if (frame->version != NL_PROTOCOL_VERSION) {
    node_send_nack(frame->type, frame->seq, "BAD_VERSION", "Unsupported link version");
    return;
  }

  /*
   * A real request, of the right version, with a CRC that checked: the only
   * confirmation a baud switch can have on a link with two wires. Taken here
   * rather than in any one handler, so a STATUS confirms as well as a HELLO
   * does - and taken after the guards above, so a looped-back reply or a
   * frame from another protocol version cannot vouch for a rate.
   */
  node_baud_confirm();

  cJSON *req = NULL;
  if (frame->payload_len > 0 && (frame->flags & KDP_FLAG_BINARY) == 0) {
    req = cJSON_ParseWithLength((const char *)frame->payload, frame->payload_len);
  }

  switch (frame->type) {
    case NL_CMD_HELLO: handle_hello(frame->seq); break;
    case NL_CMD_FW_BEGIN: node_handle_fw_begin(frame->seq, req); break;
    case NL_CMD_FW_CHUNK: node_handle_fw_chunk(frame->seq, frame->payload, frame->payload_len); break;
    case NL_CMD_FW_END: node_handle_fw_end(frame->seq); break;
    case NL_CMD_FW_ABORT: node_handle_fw_abort(frame->seq); break;
    case NL_CMD_STATUS: handle_status(frame->seq); break;
    case NL_CMD_CAPTURE: node_handle_capture(frame->seq, req); break;
    case NL_CMD_READ: handle_read(frame->seq, req); break;
    case NL_CMD_RELEASE: handle_release(frame->seq, req); break;
    case NL_CMD_SENSOR: handle_sensor(frame->seq, req); break;
    case NL_CMD_FOCUS: handle_focus(frame->seq, req); break;
    case NL_CMD_SET_BAUD: node_handle_set_baud(frame->seq, req); break;
    case NL_CMD_REBOOT: {
      cJSON *json = cJSON_CreateObject();
      cJSON_AddBoolToObject(json, "ok", true);
      node_send_json(NL_CMD_REBOOT, frame->seq, json);
      uart_wait_tx_done(BOARD_LINK_UART_NUM, pdMS_TO_TICKS(500));
      esp_restart();
      break;
    }
    default:
      node_send_nack(frame->type, frame->seq, "UNSUPPORTED_COMMAND", "Unknown node command");
      break;
  }

  cJSON_Delete(req);
}

/*
 * How long a partial frame may wait for its next byte.
 *
 * A header whose length field was corrupted to something the buffer could
 * hold made the decoder wait for that many bytes, and every request after it
 * went into the phantom frame: the node was deaf until enough had arrived.
 * The body sends a frame in one write, so a gap inside one is ISR latency;
 * the longest frame, a firmware chunk, is 22 ms end to end at 921600. The
 * body resets its own decoder per request for the same reason.
 */
#define LINK_FRAME_GAP_US 50000

static void server_task(void *arg) {
  (void)arg;
  uint8_t rx[512];
  int64_t last_rx_us = 0;
  for (;;) {
    /*
     * Block in the UART driver for ONE byte, then take the rest with no wait.
     *
     * Asking for a full buffer is what this replaced: uart_read_bytes blocks
     * until `length` bytes are read or the timeout expires, so a 60-byte
     * request against a 512-byte read cost this task the whole timeout before
     * it was even seen.
     *
     * The obvious "poll what is buffered, sleep 1 ms otherwise" is a busy-wait
     * on this build: CONFIG_FREERTOS_HZ is 100, so a tick is 10 ms and
     * pdMS_TO_TICKS(1) rounds to ZERO ticks. vTaskDelay(0) does not block, so
     * the loop span at task priority for the whole timeout. Three unfitted
     * cameras spinning out a 900 ms viewfinder timeout starved IDLE0 into a
     * task watchdog and starved the UI task that feeds the panel - felt on the
     * bench as stutter and a flat blue flash on the one camera that IS there.
     *
     * Asking for 1 byte returns the instant a byte lands, so this keeps the
     * zero-latency behaviour the poll was written for, and an idle channel
     * genuinely sleeps instead of burning the core.
     */
    node_baud_poll();
    node_fw_idle_poll();
    if (s_rx_drop) {
      kdp_decoder_reset(&s_decoder);
      s_rx_drop = false;
    }
    int n = uart_read_bytes(BOARD_LINK_UART_NUM, rx, 1, pdMS_TO_TICKS(10));
    if (n > 0) {
      size_t avail = 0;
      uart_get_buffered_data_len(BOARD_LINK_UART_NUM, &avail);
      if (avail > sizeof rx - 1) avail = sizeof rx - 1;
      if (avail > 0) {
        const int more = uart_read_bytes(BOARD_LINK_UART_NUM, rx + 1, avail, 0);
        if (more > 0) n += more;
      }
      last_rx_us = esp_timer_get_time();
      kdp_decoder_push(&s_decoder, rx, (size_t)n, on_frame, NULL);
    } else if (s_decoder.len > 0 && esp_timer_get_time() - last_rx_us >= LINK_FRAME_GAP_US) {
      /* Counted as a resync when a header was waiting on its payload, so
       * STATUS shows it; a lone leftover byte goes quietly. */
      if (s_decoder.len >= KDP_HEADER_LEN) {
        s_decoder.stats.resyncs++;
        s_decoder.stats.discarded_bytes += (uint32_t)s_decoder.len;
        ESP_LOGW(TAG, "partial frame of %u B dropped after %d ms of silence",
                 (unsigned)s_decoder.len, LINK_FRAME_GAP_US / 1000);
      }
      kdp_decoder_reset(&s_decoder);
    }
  }
}

esp_err_t node_server_start(const char *session_id) {
  strncpy(s_session_id, session_id, sizeof s_session_id - 1);
  /* Session-scoped frame ids: see s_frame_id. The session id is a boot count
   * with random bits behind it (main.c), so hashing it gives a per-boot base
   * a previous boot's ids are unlikely to share. The top bits are left clear so
   * s_frame_id++ can run for the life of a session without wrapping into
   * another session's range. */
  uint32_t seed = 0x811C9DC5u;
  for (const char *p = s_session_id; *p != '\0'; p++) {
    seed = (seed ^ (uint32_t)(unsigned char)*p) * 16777619u;
  }
  s_frame_id = (seed & 0x00FFFF00u) | 0x00000100u;

  const uart_config_t config = {
      .baud_rate = NL_DEFAULT_BAUD,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };
  ESP_ERROR_CHECK(uart_driver_install(BOARD_LINK_UART_NUM, LINK_RX_BUF, LINK_TX_BUF, 0,
                                      NULL, 0));
  ESP_ERROR_CHECK(uart_param_config(BOARD_LINK_UART_NUM, &config));
  ESP_ERROR_CHECK(uart_set_rx_full_threshold(BOARD_LINK_UART_NUM, LINK_RX_FULL_THRESHOLD));
  ESP_ERROR_CHECK(uart_set_pin(BOARD_LINK_UART_NUM, BOARD_LINK_TX, BOARD_LINK_RX,
                               UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

  temperature_sensor_config_t tsens_config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
  if (temperature_sensor_install(&tsens_config, &s_tsens) == ESP_OK) {
    if (temperature_sensor_enable(s_tsens) != ESP_OK) s_tsens = NULL;
  } else {
    s_tsens = NULL; /* STATUS then reports tempC null, never a guess */
  }

  /* The sync-edge witness (#165): measurement only, never in the capture path. */
  if (!node_sync_init()) ESP_LOGW(TAG, "sync input GPIO%d not armed", BOARD_SYNC_IN);

  kdp_decoder_init(&s_decoder, s_decode_buf, sizeof s_decode_buf);
  s_state = camsensor_detected() ? NL_STATE_READY : NL_STATE_ERROR;

  BaseType_t ok = xTaskCreate(server_task, "node_server", 6144, NULL, 10, NULL);
  return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
