// Studio-facing KDP server, Milestone 1B surface. Contract rules honored
// here: never silently time out (every request gets a response or a NACK);
// capability flags and the dispatcher agree; REBOOT answers before
// restarting; HELLO tolerates a payload carrying only {nonce}; job events
// carry sequence 0 and are batched (~10%), never per unit of work.
#include "kdp_server.h"

#include <string.h>

#include "kdp_server_internal.h"

#include "capture.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "fw_update.h"
#include "hardware_validation.h"
#include "kdp_recipes.h"
#include "kdp_sounds.h"
#include "kdp_ui.h"
#include "klog.h"
#include "maint.h"
#include "pure.h"
#include "taskmon.h"
#include "usb_link.h"

static const char *TAG = "kdp_server";

kdp_identity_t kdp_srv_id;
kdp_decoder_t kdp_srv_decoder;
/* The two KDP frame buffers, KDP_MAX_FRAME (16 KiB) each. In PSRAM, not
 * internal RAM: nothing here needs DMA-capable memory (the USB-Serial-JTAG
 * driver copies into its own ring), and internal RAM is what the P4 is short
 * of - ESP-Hosted's SDIO buffers can only live there, and a radio recovery
 * has to find 16 KiB of it twice (net_hosted.c, the recovery reserve). Kept
 * static until 0.4.6, which cost 32 KiB of the scarcest memory on the board. */
static uint8_t *s_decode_buf;
uint8_t *kdp_srv_tx;
SemaphoreHandle_t kdp_srv_tx_lock;
static bool s_usb_seen; /* first decoded host frame marks USB validated */

// ---- small helpers ----

uint32_t kdp_heap_kb(void) { return (uint32_t)(esp_get_free_heap_size() / 1024); }
uint32_t kdp_psram_kb(void) {
  return (uint32_t)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
}

/**
 * One numeric request argument, clamped to [lo, hi] before it becomes an
 * integer. `dflt` is the answer when the field is absent or not a number.
 *
 * The clamp used to run after the cast - `(long)j->valuedouble`, then a range
 * check on the long. cJSON hands back a double, and a host is free to write
 * 1e400, which parses to infinity; casting that to long is undefined, not
 * saturating. NaN takes the same path here as a value below lo.
 */
long kdp_clamp_num(const cJSON *n, double lo, double hi, long dflt) {
  if (!cJSON_IsNumber(n)) return dflt;
  const double v = n->valuedouble;
  if (!(v >= lo)) return (long)lo; /* negated so NaN lands here too */
  if (v > hi) return (long)hi;
  return (long)v;
}

// ---- dispatch ----

static void on_frame(const kdp_frame_t *frame, void *ctx) {
  (void)ctx;
  if (frame->flags & (KDP_FLAG_RESPONSE | KDP_FLAG_EVENT)) return; /* host requests only */
  if (!s_usb_seen) {
    s_usb_seen = true;
    hwv_mark_validated(HWV_USB_SERIAL_JTAG, "host frame decoded over USB-Serial-JTAG");
  }
  if (frame->version != KDP_PROTOCOL_VERSION) {
    kdp_send_nack(frame->type, frame->seq, "BAD_VERSION", "Unsupported protocol version");
    return;
  }

  cJSON *req = NULL;
  if (frame->payload_len > 0 && (frame->flags & KDP_FLAG_BINARY) == 0) {
    /* Refused before cJSON recurses into it: SET_CONFIG would otherwise
     * duplicate and merge the document, save it, and every boot after would
     * parse it on app_main's 3.5 KB stack. Length-bounded, no copy - the
     * payload is followed in the decoder's buffer by the CRC, not a NUL. */
    if (!pure_json_depth_ok_n((const char *)frame->payload, frame->payload_len,
                              PURE_JSON_MAX_DEPTH)) {
      kdp_send_nack(frame->type, frame->seq, "BAD_REQUEST", "JSON nests too deep");
      return;
    }
    req = cJSON_ParseWithLength((const char *)frame->payload, frame->payload_len);
    /* A payload that is not JSON used to leave req NULL and the command ran
     * on its defaults: CAMERA_CAPTURE fired, STORAGE_BENCH wrote 1 MiB. The
     * two chunk commands read the raw bytes and are let through, for a host
     * that sends them without the binary flag. */
    if (req == NULL && frame->type != KDP_CMD_FW_CHUNK && frame->type != KDP_CMD_SOUND_CHUNK) {
      /* NULL is also an allocation that failed, so not "is not JSON". */
      kdp_send_nack(frame->type, frame->seq, "BAD_REQUEST", "Payload could not be parsed");
      return;
    }
  }

  /* Every FW_* command holds maintenance open another 600 s: an update in
   * progress, or a host polling a node back after FW_END, is not abandoned. */
  if (frame->type >= KDP_CMD_FW_QUERY && frame->type <= KDP_CMD_FW_STATUS) maint_touch();

  switch (frame->type) {
    case KDP_CMD_HELLO: kdp_handle_hello(frame->seq, req); break;
    case KDP_CMD_GET_DEVICE_INFO: kdp_handle_device_info(frame->seq); break;
    case KDP_CMD_GET_CAPABILITIES: kdp_handle_capabilities(frame->seq); break;
    case KDP_CMD_GET_STORAGE_STATUS: kdp_handle_storage_status(frame->seq); break;
    case KDP_CMD_GET_POWER_STATUS: kdp_handle_power_status(frame->seq); break;
    case KDP_CMD_GET_MODES: kdp_handle_get_modes(frame->seq); break;
    case KDP_CMD_CAMERA_CAPTURE: kdp_handle_camera_capture(frame->seq, req); break;
    case KDP_CMD_MEDIA_LIST: kdp_with_card(frame->type, frame->seq, req, kdp_handle_media_list); break;
    case KDP_CMD_MEDIA_READ: kdp_with_card(frame->type, frame->seq, req, kdp_handle_media_read); break;
    case KDP_CMD_MEDIA_THUMB: kdp_with_card(frame->type, frame->seq, req, kdp_handle_media_thumb); break;
    case KDP_CMD_MEDIA_INFO: kdp_with_card(frame->type, frame->seq, req, kdp_handle_media_info); break;
    case KDP_CMD_MEDIA_DELETE: kdp_with_card(frame->type, frame->seq, req, kdp_handle_media_delete); break;
    case KDP_CMD_MEDIA_FAVORITE:
      kdp_with_card(frame->type, frame->seq, req, kdp_handle_media_favorite);
      break;
    case KDP_CMD_MEDIA_PIVOT: kdp_with_card(frame->type, frame->seq, req, kdp_handle_media_pivot); break;
    case KDP_CMD_GET_RECIPES:
    case KDP_CMD_SET_RECIPE:
    case KDP_CMD_UPLOAD_RECIPE:
    case KDP_CMD_DELETE_RECIPE:
      kdp_send_module(frame->type, frame->seq, kdp_recipes_handle(frame->type, req));
      break;
    case KDP_CMD_GET_SOUNDS:
    case KDP_CMD_SOUND_BEGIN:
    case KDP_CMD_SOUND_CHUNK:
    case KDP_CMD_SOUND_END:
    case KDP_CMD_SOUND_READ:
    case KDP_CMD_SOUND_DELETE:
      kdp_send_module(frame->type, frame->seq,
                  kdp_sounds_handle(frame->type, req, frame->payload, frame->payload_len));
      break;
    /* The body's own screen (#246): kdp_ui.c asks the UI task and answers. */
    case KDP_CMD_GET_SCREEN:
    case KDP_CMD_SCREEN_PLATE:
    case KDP_CMD_UI_TAP:
    case KDP_CMD_UI_KEY:
      kdp_send_module(frame->type, frame->seq, kdp_ui_handle(frame->type, req));
      break;
    case KDP_CMD_SET_MODE: kdp_handle_set_mode(frame->seq, req); break;
    case KDP_CMD_GET_CONFIG: kdp_handle_get_config(frame->seq); break;
    case KDP_CMD_SET_CONFIG: kdp_handle_set_config(frame->seq, req); break;
    case KDP_CMD_SAVE_CONFIG: kdp_handle_save_config(frame->seq); break;
    case KDP_CMD_RESET_CONFIG: kdp_handle_reset_config(frame->seq); break;
    case KDP_CMD_GET_CAMERA_INFO: kdp_handle_camera_info(frame->seq); break;
    case KDP_CMD_CAMERA_STATUS: kdp_handle_camera_status(frame->seq, req); break;
    case KDP_CMD_CAMERA_TEST: kdp_handle_camera_test(frame->seq, req); break;
    case KDP_CMD_CAMERA_PREVIEW: kdp_handle_camera_preview(frame->seq, req); break;
    case KDP_CMD_CAMERA_FOCUS: kdp_handle_camera_focus(frame->seq, req); break;
    case KDP_CMD_SET_LINK_BAUD: kdp_handle_set_link_baud(frame->seq, req); break;
    case KDP_CMD_STORAGE_SELF_TEST: kdp_handle_storage_self_test(frame->seq); break;
    case KDP_CMD_STORAGE_BENCH: kdp_handle_storage_bench(frame->seq, req); break;
    case KDP_CMD_CAMERA_LINK_STATS: kdp_handle_link_stats(frame->seq, req); break;
    case KDP_CMD_CAMERA_LINK_STATS_RESET: kdp_handle_link_stats_reset(frame->seq, req); break;
    case KDP_CMD_CAMERA_SOAK_TEST: kdp_handle_soak_test(frame->seq, req); break;
    case KDP_CMD_GET_HW_VALIDATION: kdp_handle_hw_validation(frame->seq); break;
    case KDP_CMD_GET_RUNTIME_STATS: kdp_handle_runtime_stats(frame->seq); break;
    case KDP_CMD_GET_LOGS: kdp_handle_get_logs(frame->seq); break;
    case KDP_CMD_CLEAR_LOGS: kdp_handle_clear_logs(frame->seq); break;
    case KDP_CMD_SELF_TEST: kdp_handle_self_test(frame->seq); break;
    case KDP_CMD_REBOOT: kdp_handle_reboot(frame->seq, req); break;
    case KDP_CMD_ENTER_MAINTENANCE: kdp_handle_enter_maintenance(frame->seq); break;
    case KDP_CMD_EXIT_MAINTENANCE: kdp_handle_exit_maintenance(frame->seq); break;
    case KDP_CMD_FACTORY_RESET: kdp_handle_factory_reset(frame->seq); break;
    case KDP_CMD_C6_RESET_BENCH: kdp_handle_c6_reset_bench(frame->seq); break;
    case KDP_CMD_SYNC_BENCH: kdp_handle_sync_bench(frame->seq, req); break;
    case KDP_CMD_FW_QUERY: kdp_handle_fw_query(frame->seq); break;
    case KDP_CMD_FW_BEGIN: kdp_handle_fw_begin(frame->seq, req); break;
    case KDP_CMD_FW_CHUNK: kdp_handle_fw_chunk(frame->seq, frame->payload, frame->payload_len); break;
    case KDP_CMD_FW_END: kdp_handle_fw_end(frame->seq); break;
    case KDP_CMD_FW_ABORT: kdp_handle_fw_abort(frame->seq); break;
    case KDP_CMD_FW_STATUS: kdp_handle_fw_status(frame->seq, req); break;

    /* Network / Roll / upload queue. kdp_net.c builds the reply and this
     * sends it — see kdp_net.h for which of these answer for real on a body
     * with no radio route and which refuse with a reason. */
    case KDP_CMD_NETWORK_LIST: kdp_send_net(frame->type, frame->seq, kdp_net_list(req)); break;
    case KDP_CMD_NETWORK_SET: kdp_send_net(frame->type, frame->seq, kdp_net_set(req)); break;
    case KDP_CMD_NETWORK_DELETE: kdp_send_net(frame->type, frame->seq, kdp_net_delete(req)); break;
    /* These three reach the network - a DNS lookup plus a TLS exchange, up to
     * HTTP_TIMEOUT_MS 15000 - so they are handed to kdp_net_task instead of run
     * here. See kdp_net_job_submit(). */
    case KDP_CMD_NETWORK_STATUS:
    case KDP_CMD_ROLL_CREATE:
    case KDP_CMD_ROLL_JOIN:
      kdp_net_job_submit(frame->type, frame->seq, req);
      break;
    case KDP_CMD_ROLL_STATUS: kdp_send_net(frame->type, frame->seq, kdp_net_roll_status()); break;
    case KDP_CMD_ROLL_LEAVE: kdp_send_net(frame->type, frame->seq, kdp_net_roll_leave()); break;
    case KDP_CMD_UPLOAD_QUEUE_STATUS:
      kdp_send_net(frame->type, frame->seq, kdp_net_upload_status());
      break;
    case KDP_CMD_UPLOAD_QUEUE_RETRY:
      kdp_send_net(frame->type, frame->seq, kdp_net_upload_retry());
      break;
    case KDP_CMD_UPLOAD_ENQUEUE:
      kdp_send_net(frame->type, frame->seq, kdp_net_upload_enqueue(req));
      break;

    default: {
      // Never silently time out (contract §NACK).
      char message[64];
      snprintf(message, sizeof message, "Command 0x%02x not implemented in firmware %s",
               frame->type, KINO_FW_VERSION);
      kdp_send_nack(frame->type, frame->seq, "UNSUPPORTED_COMMAND", message);
      break;
    }
  }

  cJSON_Delete(req);
}

static void server_task(void *arg) {
  (void)arg;
  uint8_t rx[512];
  int quiet = 0; /* consecutive 100 ms reads that returned nothing */
  for (;;) {
    int n = usb_link_read(rx, sizeof rx, 100);
    if (n <= 0) kdp_media_idle();
    if (n > 0) {
      quiet = 0;
      kdp_decoder_push(&kdp_srv_decoder, rx, (size_t)n, on_frame, NULL);
    } else if (kdp_srv_decoder.len > 0 && ++quiet >= 5) {
      /* Half a second of silence inside a frame: the rest is not coming. A
       * host writes a frame in one piece, so this is a cut frame or a stray
       * magic, and held any longer it takes every later request as its
       * payload - the camera stops answering until it is restarted. */
      quiet = 0;
      (void)kdp_decoder_drop_partial(&kdp_srv_decoder);
    }
    /* The hardware-validation marks reach NVS from here and only here: this
     * task's 12 KB stack is created before anything can push it into TCM, and
     * it turns over every 100 ms whether or not a host is connected. */
    hwv_persist();
    /* An update session the host walked away from ends here, on this loop
     * and not on an esp_timer: the teardown takes the session lock and may
     * talk to a node (#242). */
    fw_update_poll();
    /* Maintenance's deadline, here as well as on the UI task, so a body
     * whose panel or UI task is gone still leaves maintenance. */
    maint_poll();
  }
}

/* A read of a buffer written once, before the UI task exists. No lock: nothing
 * ever writes kdp_srv_id again, so there is no torn state to protect against. */
const char *kdp_device_serial(void) { return kdp_srv_id.serial; }

esp_err_t kdp_server_start(const kdp_identity_t *identity) {
  /* Feature modules first: their capability flags are read by GET_CAPABILITIES
   * and their card directories must exist before the first request. Both log
   * and degrade; neither can stop the server. */
  if (kdp_recipes_init() != ESP_OK) ESP_LOGW(TAG, "looks unavailable");
  if (kdp_sounds_init() != ESP_OK) ESP_LOGW(TAG, "custom sounds unavailable");
  kdp_srv_id = *identity;
  kdp_srv_tx_lock = xSemaphoreCreateMutex();
  if (kdp_srv_tx_lock == NULL) return ESP_ERR_NO_MEM;
  if (s_decode_buf == NULL) s_decode_buf = heap_caps_malloc(KDP_MAX_FRAME, MALLOC_CAP_SPIRAM);
  if (kdp_srv_tx == NULL) kdp_srv_tx = heap_caps_malloc(KDP_MAX_FRAME, MALLOC_CAP_SPIRAM);
  if (s_decode_buf == NULL || kdp_srv_tx == NULL) return ESP_ERR_NO_MEM;

  esp_err_t err = usb_link_init();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "USB_TRANSPORT init FAILED: %s — Studio link unavailable this boot",
             esp_err_to_name(err));
    return err;
  }
  ESP_LOGI(TAG, "USB_TRANSPORT_READY: KDP on USB-Serial-JTAG, session %s",
           kdp_srv_id.session_id);
  /* After the last step that can fail. Registered first, an early return
   * above left the hook installed with no kdp_srv_tx_lock and no kdp_srv_tx, and the
   * next capture took a NULL semaphore. */
  capture_on_done(kdp_on_capture_done);
  /* The queue and its drain task exist before the emitter is registered, so
   * no klog() call can ever find the emitter without somewhere to put the
   * event. Priority 1: below every product task, because this is the one
   * path that is allowed to wait on a host that is not there. */
  kdp_srv_log_q = xQueueCreate(LOG_EVT_QUEUE_LEN, sizeof(kdp_log_evt_t));
  TaskHandle_t drain = NULL;
  if (kdp_srv_log_q != NULL &&
      xTaskCreate(kdp_log_drain_task, "log_drain", 4096, NULL, 1, &drain) == pdPASS) {
    taskmon_register_sized("log_drain", drain, 4096);
    klog_set_emitter(kdp_log_emitter);
  } else {
    ESP_LOGE(TAG, "log drain not started; LOG events will not be emitted");
  }

  temperature_sensor_config_t tsens_config = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
  kdp_srv_tsens = NULL;
  temperature_sensor_handle_t tsens = NULL;
  if (temperature_sensor_install(&tsens_config, &tsens) == ESP_OK &&
      temperature_sensor_enable(tsens) == ESP_OK) {
    kdp_srv_tsens = tsens; /* otherwise GET_RUNTIME_STATS reports tempC.p4 null */
  }

  /* The network worker, before the server that feeds it. 8 KB: ROLL_CREATE
   * nests two 1 KB HTTP response buffers under cJSON parsing, which is the
   * measurement that took server_task from 8 KB to 12 KB - it is that frame
   * that moves here, not an extra one. Priority 4, below every product task:
   * a host asking about the network must never outrank the shutter. */
  kdp_srv_net_jobs = xQueueCreate(NET_JOB_QUEUE_LEN, sizeof(kdp_net_job_t));
  TaskHandle_t net = NULL;
  if (kdp_srv_net_jobs == NULL || xTaskCreate(kdp_net_task, "kdp_net", TASK_STACK_KDP_NET, NULL, 4, &net) != pdPASS) {
    /* Not fatal: every other command still works, and the three that need
     * this answer INTERNAL_ERROR rather than blocking the transport. */
    ESP_LOGE(TAG, "network worker not started; NETWORK_STATUS/ROLL_CREATE/ROLL_JOIN refused");
    if (kdp_srv_net_jobs != NULL) {
      vQueueDelete(kdp_srv_net_jobs);
      kdp_srv_net_jobs = NULL;
    }
  } else {
    taskmon_register_sized("kdp_net", net, TASK_STACK_KDP_NET);
  }

  kdp_decoder_init(&kdp_srv_decoder, s_decode_buf, KDP_MAX_FRAME);
  TaskHandle_t srv = NULL;
  /* 12 KB, from 8. It was ROLL_CREATE that needed it - two 1 KB HTTP response
   * buffers nested under cJSON parsing, measured on KD4-D121BC at 580 bytes
   * free after one such call - and that frame now runs on kdp_net instead. It
   * stays at 12 KB for the OTHER measurement: a large GET_LOGS reply had
   * already taken this task to ~1.1 KB free, which is not a place to be one
   * snprintf from the guard page. Do not trim it back without re-measuring
   * GET_LOGS. */
  BaseType_t ok = xTaskCreate(server_task, "kdp_server", TASK_STACK_KDP_SERVER, NULL, 9, &srv);
  if (ok != pdPASS) return ESP_ERR_NO_MEM; /* no handle to register */
  taskmon_register_sized("kdp_server", srv, TASK_STACK_KDP_SERVER);
  return ESP_OK;
}
