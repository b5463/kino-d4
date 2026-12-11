/* GET_LOGS, CLEAR_LOGS, GET_RUNTIME_STATS, SELF_TEST and
 * GET_HW_VALIDATION, and the P4 die temperature. */
#include <stdio.h>
#include <string.h>

#include "kdp_server_internal.h"

#include "cam_link.h"
#include "capture.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "hardware_validation.h"
#include "klog.h"
/* Unconditional, like main.c:26. net_hosted.h selects the real declarations
 * under KINO_RADIO and inline stubs otherwise, so every caller compiles in
 * every config. This include was guarded on KINO_C6_RESET_BENCH (opt-in, off
 * in both shipped configs) while kdp_handle_runtime_stats() calls
 * net_hosted_recovery_ready() unconditionally - d7413c2 (#162) failed to
 * build in both configs with an implicit declaration. */
#include "net_hosted.h"
#include "node_link/node_link.h"
#include "storage.h"
#include "taskmon.h"
#include "ui.h"

static volatile bool s_selftest_running;
temperature_sensor_handle_t kdp_srv_tsens;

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

bool kdp_p4_temp_c(float *out) {
  float c = 0.0f;
  if (kdp_srv_tsens == NULL || temperature_sensor_get_celsius(kdp_srv_tsens, &c) != ESP_OK) return false;
  if (out != NULL) *out = c;
  return true;
}

void kdp_handle_get_logs(uint32_t seq) {
  cJSON *json = cJSON_CreateObject();
  /* 64 B of headroom for the {"entries":[...]} envelope. */
  cJSON_AddItemToObject(json, "entries", klog_entries_json(KDP_MAX_PAYLOAD - 64));
  kdp_send_json(KDP_CMD_GET_LOGS, seq, json);
}

void kdp_handle_clear_logs(uint32_t seq) {
  klog_clear();
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  kdp_send_json(KDP_CMD_CLEAR_LOGS, seq, json);
}

void kdp_handle_runtime_stats(uint32_t seq) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "uptimeS", (double)(esp_timer_get_time() / 1000000));
  cJSON_AddStringToObject(json, "resetReason", reset_reason_str());
  cJSON_AddNumberToObject(json, "freeHeapKB", kdp_heap_kb());
  cJSON_AddNumberToObject(json, "freePsramKB", kdp_psram_kb());
  /* Internal RAM is the scarce one: ESP-Hosted's DMA buffers, the SDMMC
   * driver and every ISR-touched buffer live there, and on the P4 the PSRAM
   * heap carries no MALLOC_CAP_DMA. The largest DMA-capable block is what a
   * radio recovery has to find (net_hosted.c, the recovery reserve). */
  cJSON_AddNumberToObject(json, "internalFreeKB",
                          (double)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
  cJSON_AddNumberToObject(json, "internalMinFreeKB",
                          (double)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
  cJSON_AddNumberToObject(json, "largestInternalDmaKB",
                          (double)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) / 1024));
  /* Whether the C6 recovery reserve is fully held (#162). False means the radio
   * works but a C6 reset is not guaranteed to re-init without asserting;
   * additive and honest, so a boot never silently claims recoverability. */
  cJSON_AddBoolToObject(json, "recoveryReady", net_hosted_recovery_ready());
  /* The node scheduler (cam_sched.h): how often maintenance ran, how often it
   * stood aside for a capture, how often a capture waited for a probe to end.
   * Additive; the bench reads them to prove discovery keeps running. */
  {
    uint32_t probes_run = 0, probes_deferred = 0, capture_waits = 0;
    capture_sched_stats(&probes_run, &probes_deferred, &capture_waits);
    cJSON_AddNumberToObject(json, "probesRun", probes_run);
    cJSON_AddNumberToObject(json, "probesDeferred", probes_deferred);
    cJSON_AddNumberToObject(json, "captureProbeWaits", capture_waits);
  }

  // Real die temperatures or null — never a fabricated number.
  cJSON *temp = cJSON_AddObjectToObject(json, "tempC");
  float celsius = 0;
  if (kdp_srv_tsens != NULL && temperature_sensor_get_celsius(kdp_srv_tsens, &celsius) == ESP_OK) {
    cJSON_AddNumberToObject(temp, "p4", (double)((int)(celsius + 0.5f)));
  } else {
    cJSON_AddNullToObject(temp, "p4");
  }
  /* One entry per channel. A node's die temperature arrives in its STATUS
   * reply, which the probe sweep in main.c now asks of every online channel
   * (camlink_ping_ch); null for a channel that is offline or whose node has
   * not reported one. This was cam1 followed by three hardcoded nulls, from
   * before CAM2-4 had links. */
  cJSON *cams = cJSON_AddArrayToObject(temp, "cams");
  for (int i = 0; i < CAMLINK_CAMS; i++) {
    camlink_info_t info;
    camlink_get_info_ch(i, &info);
    if (info.online && info.temp_c != CAMLINK_TEMP_UNKNOWN) {
      cJSON_AddItemToArray(cams, cJSON_CreateNumber(info.temp_c));
    } else {
      cJSON_AddItemToArray(cams, cJSON_CreateNull());
    }
  }

  camlink_stats_t link;
  camlink_get_stats(&link);
  cJSON *protocol = cJSON_AddObjectToObject(json, "protocol");
  cJSON_AddNumberToObject(protocol, "droppedPackets", kdp_srv_decoder.stats.resyncs);
  cJSON_AddNumberToObject(protocol, "crcFailures", kdp_srv_decoder.stats.crc_failures);
  cJSON_AddNumberToObject(protocol, "cameraTimeouts", link.timeouts);
  cJSON_AddNumberToObject(protocol, "sdErrors", storage_sd_errors());
  /* Events this device could not deliver: no room in the queue, or the host
   * did not take the frame inside EVENT_WRITE_TIMEOUT_MS. Both mean nobody
   * was draining the link. Nonzero is not a fault; it is the price of the UI
   * and the request path not stalling behind it. */
  cJSON_AddNumberToObject(protocol, "droppedLogEvents",
                          (double)atomic_load(&kdp_srv_log_dropped));
  /* Frames that never reached the wire: the TX lock was held past
   * TX_LOCK_TIMEOUT_MS, or the host did not take a whole frame inside its
   * write deadline. Responses count here, so nonzero means a host somewhere
   * saw a command time out - which is why it is not folded into
   * droppedLogEvents above. */
  cJSON_AddNumberToObject(protocol, "droppedTxFrames",
                          (double)atomic_load(&kdp_srv_tx_dropped));

  /*
   * Per-task stack headroom, additive and optional.
   *
   * Thirteen long-lived tasks carry hand-chosen stack sizes that have never
   * been measured, and the 500-capture soak in M1 is exactly the workload that
   * would find one of them short. Cheap to expose now; expensive to discover
   * as a stack-overflow panic mid-soak.
   *
   * `minFreeBytes` is BYTES on this target and the unit is derived, not
   * assumed: uxTaskGetStackHighWaterMark() divides its byte count by
   * sizeof(StackType_t), and the ESP-IDF RISC-V port defines
   * portSTACK_TYPE as uint8_t, so that division is by one. FreeRTOS's own
   * header says "words" - true on ports where StackType_t is wider. See
   * taskmon.h.
   *
   * It is the MINIMUM FREE space the task has ever had, not the amount used.
   * Small is bad.
   */
  taskmon_row_t rows[TASKMON_MAX];
  const int rows_n = taskmon_snapshot(rows, TASKMON_MAX);
  cJSON *tasks = cJSON_AddArrayToObject(json, "tasks");
  for (int i = 0; i < rows_n; i++) {
    cJSON *t = cJSON_CreateObject();
    cJSON_AddStringToObject(t, "name", rows[i].name);
    /* The size beside the watermark (#259): a reader can tell 2 KB free of
     * 4 KB from 2 KB free of 16 KB without opening the source. */
    if (rows[i].stack_bytes != 0) {
      cJSON_AddNumberToObject(t, "stackBytes", rows[i].stack_bytes);
    }
    if (rows[i].measured) {
      cJSON_AddNumberToObject(t, "minFreeBytes", rows[i].min_free_bytes);
    } else {
      /* Registered but no handle retained: the row exists and says it has no
       * measurement rather than reporting a plausible zero. */
      cJSON_AddNullToObject(t, "minFreeBytes");
    }
    /* Present only when true: a one-shot task that has finished, whose number
     * is its last reading rather than a live one. Emitting it for every row
     * would put a false on sixteen long-lived tasks to describe one. */
    if (rows[i].exited) cJSON_AddBoolToObject(t, "exited", true);
    cJSON_AddItemToArray(tasks, t);
  }
  cJSON_AddNumberToObject(json, "tasksUnmeasured", taskmon_unmeasured());

  /*
   * Is the UI task still turning over?
   *
   * The rows above say how close each task came to overflowing its stack and
   * nothing at all about whether it is still running - taskmon holds a handle,
   * not a heartbeat. The UI's own once-a-second klog line cannot answer it
   * either: that line runs ON the UI task, so a task blocked in a draw simply
   * stops producing it, and silence is indistinguishable from a healthy idle
   * camera with nothing to say. Reading the old line as a wedge, and then
   * having the boot evidence flooded out of the ring by it, is issue #140.
   *
   * This is the positive form. The loop stamps a pass counter and a timestamp;
   * this handler runs on the KDP server task at priority 9 and answers whether
   * or not that loop ever runs again. `lastPassAgeMs` should be a few tens of
   * milliseconds - the loop's own delay is 20-90 ms - so anything in seconds is
   * a wedge, positively, and `passes == 0` is a UI that never started rather
   * than one that stopped.
   */
  {
    uint32_t ui_passes = 0, ui_age_ms = 0;
    bool ui_stalled = false;
    ui_liveness(&ui_passes, &ui_age_ms, &ui_stalled);
    cJSON *ui = cJSON_AddObjectToObject(json, "ui");
    cJSON_AddNumberToObject(ui, "passes", ui_passes);
    cJSON_AddNumberToObject(ui, "lastPassAgeMs", ui_age_ms);
    /* The health watch's latched verdict: the loop is running and has not
     * presented a frame it owed. Not derived from lastPassAgeMs - a UI that
     * loops without presenting has a healthy age and a stale panel, which is
     * the failure the two fields exist to tell apart. */
    cJSON_AddBoolToObject(ui, "stalled", ui_stalled);
  }

  kdp_send_json(KDP_CMD_GET_RUNTIME_STATS, seq, json);
}

// ---- self test ----

#define SELFTEST_TOTAL 6

static void selftest_emit(int index, const char *name, const char *status,
                          const char *detail, cJSON *results) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "index", index);
  cJSON_AddNumberToObject(json, "total", SELFTEST_TOTAL);
  cJSON_AddStringToObject(json, "name", name);
  cJSON_AddStringToObject(json, "status", status);
  if (detail != NULL) cJSON_AddStringToObject(json, "detail", detail);
  if (results != NULL) {
    cJSON_AddBoolToObject(json, "done", true);
    cJSON_AddItemToObject(json, "results", results);
  }
  kdp_send_event(KDP_EVT_SELF_TEST, json);
}

/* Only checks this hardware actually implements: six today, never a faked
 * display/touch/speaker row. The count grows with the milestones. */
static void selftest_task(void *arg) {
  (void)arg;
  static const char *NAMES[SELFTEST_TOTAL] = {"P4 heap",  "PSRAM",     "SD card",
                                              "SD write", "CAM1 link", "CAM1 sensor"};
  cJSON *results = cJSON_CreateArray();
  int passed = 0;

  for (int i = 0; i < SELFTEST_TOTAL; i++) {
    selftest_emit(i, NAMES[i], "running", NULL, NULL);
    const char *status = "fail";
    char detail[64] = "";

    switch (i) {
      case 0: {
        uint32_t heap = kdp_heap_kb();
        snprintf(detail, sizeof detail, "%lu KB free", (unsigned long)heap);
        status = heap > 32 ? "pass" : "fail";
        break;
      }
      case 1: {
        size_t total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
        if (total > 0) {
          snprintf(detail, sizeof detail, "%u MB", (unsigned)(total / (1024 * 1024)));
          status = "pass";
        } else {
          snprintf(detail, sizeof detail, "not detected");
        }
        break;
      }
      case 2: {
        storage_status_t sd;
        storage_get_status(&sd);
        if (sd.present) {
          snprintf(detail, sizeof detail, "%lu MB free",
                   (unsigned long)(sd.free_bytes / (1024 * 1024)));
          status = "pass";
        } else {
          snprintf(detail, sizeof detail, "no card");
        }
        break;
      }
      case 3: {
        if (!storage_present()) {
          status = "skip";
          snprintf(detail, sizeof detail, "no card");
        } else if (!capture_lock(100)) {
          status = "skip";
          snprintf(detail, sizeof detail, "capture busy");
        } else if (!storage_acquire(STORAGE_USER_UI, 3000)) {
          /* The card as well, as kdp_handle_storage_self_test() takes it:
           * storage_watch.c runs this test on the same path and buffer, and
           * the loser latched a write failure on a healthy card (#210). */
          capture_unlock();
          status = "skip";
          snprintf(detail, sizeof detail, "card busy");
        } else {
          storage_selftest_result_t st;
          storage_self_test(&st);
          storage_release(STORAGE_USER_UI);
          capture_unlock();
          if (st.ok) {
            status = "pass";
            snprintf(detail, sizeof detail, "%lu KB verified",
                     (unsigned long)(st.bytes_tested / 1024));
          } else {
            status = "fail";
            snprintf(detail, sizeof detail, "%s",
                     storage_selftest_phase_str(st.failed_phase));
          }
        }
        break;
      }
      case 4: {
        if (camlink_hello() == ESP_OK) {
          camlink_info_t info;
          camlink_get_info(&info);
          snprintf(detail, sizeof detail, "answered in %lu ms",
                   (unsigned long)info.latency_ms);
          status = "pass";
        } else {
          snprintf(detail, sizeof detail, "no answer at %d baud", NL_DEFAULT_BAUD);
        }
        break;
      }
      case 5: {
        camlink_info_t info;
        camlink_get_info(&info);
        if (!info.online) {
          status = "skip";
          snprintf(detail, sizeof detail, "link down");
        } else if (info.sensor_detected) {
          snprintf(detail, sizeof detail, "%s (%s)", info.sensor, info.sensor_pid);
          status = "pass";
        } else {
          snprintf(detail, sizeof detail, "node answers, no sensor");
        }
        break;
      }
    }

    if (strcmp(status, "pass") == 0) passed++;
    cJSON *row = cJSON_CreateObject();
    cJSON_AddStringToObject(row, "name", NAMES[i]);
    cJSON_AddStringToObject(row, "status", status);
    cJSON_AddStringToObject(row, "detail", detail);
    cJSON_AddItemToArray(results, row);
    selftest_emit(i, NAMES[i], status, detail, i == SELFTEST_TOTAL - 1 ? results : NULL);
  }

  klog("P4", "self-test done — %d/%d pass", passed, SELFTEST_TOTAL);
  s_selftest_running = false;
  taskmon_task_done_sized("selftest", 6144);
  vTaskDelete(NULL);
}

void kdp_handle_self_test(uint32_t seq) {
  if (s_selftest_running) {
    kdp_send_nack(KDP_CMD_SELF_TEST, seq, "BUSY", "Self test already running");
    return;
  }
  s_selftest_running = true;
  if (xTaskCreate(selftest_task, "selftest", 6144, NULL, 5, NULL) != pdPASS) {
    s_selftest_running = false;
    kdp_send_nack(KDP_CMD_SELF_TEST, seq, "OUT_OF_MEMORY", "Could not start self-test task");
    return;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "started", true);
  kdp_send_json(KDP_CMD_SELF_TEST, seq, json);
}

void kdp_handle_hw_validation(uint32_t seq) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "p4ResetReason", reset_reason_str());
  cJSON *items = cJSON_AddArrayToObject(json, "items");
  for (int i = 0; i < HWV_COUNT; i++) {
    cJSON *item = cJSON_CreateObject();
    cJSON_AddStringToObject(item, "id", hwv_item_id((hwv_item_t)i));
    cJSON_AddStringToObject(item, "status", hwv_status_str(hwv_status((hwv_item_t)i)));
    const char *detail = hwv_detail((hwv_item_t)i);
    if (detail[0] != '\0') cJSON_AddStringToObject(item, "detail", detail);
    cJSON_AddItemToArray(items, item);
  }
  kdp_send_json(KDP_CMD_GET_HW_VALIDATION, seq, json);
}
