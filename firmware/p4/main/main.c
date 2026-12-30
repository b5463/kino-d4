// KINO D4 P4 main controller — Milestone 1. Boots, mounts SD, serves KDP on
// USB-Serial-JTAG, probes CAM1 in the background. Capture priority over
// background work arrives with the capture coordinator in milestone 2.
#include <stdio.h>

#include "audio.h"
#include "buttons.h"
#include "cJSON.h"
#include "cam_link.h"
#include "node_link/node_link.h"
#include "capture.h"
#include "gallery.h"
#include "thumb.h"
#include "clock.h"
#include "config_store.h"
#include "display.h"
#include "touch.h"
#include "ui.h"
#include "viewfinder.h"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "fw_update.h"
#include "esp_core_dump.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hardware_validation.h"
#include "kdp_server.h"
#include "klog.h"
#include "lid.h"
#include "esp_timer.h"
#include "net_hosted.h"
#include "net_link.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "power.h"
#include "roll_api.h"
#include "roll_http.h"
#include "roll_state.h"
#include "safe_mode.h"
#include "storage.h"
#include "storage_watch.h"
#include "taskmon.h"
#include "upload_queue.h"
#include "wifi_creds.h"

static const char *TAG = "kino_p4";

/*
 * A capture just landed, so the card has one more photograph on it.
 *
 * Told, not discovered. This used to call gallery_refresh(), which walked the
 * whole captures directory and read a META.JSON per folder to work out where
 * the new picture belonged in the newest-first order - on the capture task,
 * with the next shutter press behind it. The capture already knows both facts
 * the order needs, so it hands them over: the folder name and the instant.
 *
 * `r->captured_at_ms` is the same value the capture writes into META.JSON as
 * `capturedAtMs`, which is the field the gallery sorts on - so a told order and
 * a rebuilt order agree by construction rather than by luck. `r->uuid` is the
 * folder name.
 *
 * Only when a capture actually reached the card: a report with nothing stored
 * has no folder to show, and gallery_note_added would name a directory that
 * does not exist. gallery_refresh() after it, because the page on screen still
 * has to be redrawn.
 */
static void gallery_on_capture(const capture_report_t *r) {
  if (r != NULL && r->ok && r->stored > 0 && r->uuid[0] != '\0') {
    gallery_note_added(r->uuid, (uint64_t)(r->captured_at_ms > 0 ? r->captured_at_ms : 0));
  }
  gallery_refresh();
}

/** HELLO timeout for a channel that answered nothing last time. */
#define OFFLINE_PROBE_MS 300u

/* Bench only: the five colour bands on the panel before the UI starts, which
 * prove the scan-out, the pixel format and row zero (display.h). A product
 * boot shows nothing until the start's first frame (#245, FW-08). Build with
 * -DKINO_BOOT_TEST_PATTERN=1 to see them. */
#ifndef KINO_BOOT_TEST_PATTERN
#define KINO_BOOT_TEST_PATTERN 0
#endif

static uint32_t next_boot_count(void) {
  nvs_handle_t nvs;
  uint32_t count = 0;
  if (nvs_open("kino", NVS_READWRITE, &nvs) == ESP_OK) {
    nvs_get_u32(nvs, "boot", &count);
    count++;
    nvs_set_u32(nvs, "boot", count);
    nvs_commit(nvs);
    nvs_close(nvs);
  }
  return count;
}

/*
 * The rate to drive the link to, from the config, checked against the rates a
 * node will actually accept.
 *
 * A value that is not one of them - a typo, a stale key, a zero left behind by
 * something trying to clear it - would otherwise be handed to
 * camlink_resync_baud_ch(), which would ask every node for a rate each one
 * refuses and then put them all back. Anything unrecognised means the
 * preferred rate, and says so once.
 */
static uint32_t link_baud_from_config(void) {
  static const uint32_t supported[NL_BAUD_SUPPORTED_N] = NL_BAUD_SUPPORTED_LIST;
  const uint32_t want = (uint32_t)config_int("body.linkBaud", NL_BAUD_PREFERRED);
  for (int i = 0; i < NL_BAUD_SUPPORTED_N; i++) {
    if (supported[i] == want) return want;
  }
  klog("P4", "body.linkBaud %lu is not a rate a node takes; using %d", (unsigned long)want,
       NL_BAUD_PREFERRED);
  return NL_BAUD_PREFERRED;
}

/*
 * Bring every channel to `want`, or leave them all on the default.
 *
 * All four together on purpose. A capture ends when its slowest link ends, so
 * one camera stuck at 921600 makes the whole shutter as slow as it was and the
 * other three gain nothing - a mixed link is all cost and no benefit, and a
 * state nobody can read at a glance.
 *
 * A channel with nothing fitted answers at no rate at all and is not a
 * failure; a channel whose node is found and will not move is. The first of
 * those stops the sweep, because a body that cannot hold the rate should find
 * that out in one channel's time rather than four.
 *
 * Returns false when a capture owns the cameras, so the next sweep tries again
 * rather than leaving the link half-set.
 */
static bool settle_link_baud(uint32_t want) {
  /*
   * The rate asked for, then the one every node since 0.4.59 takes, then
   * the default. A node older than 0.4.73 refuses anything over 3 Mbaud,
   * and a body with one of those fitted should lose the step it cannot
   * take, not everything above 921600.
   */
  const uint32_t tries[2] = {want, NL_BAUD_FALLBACK};
  for (int t = 0; t < 2; t++) {
    if (t > 0 && tries[t] >= tries[t - 1]) break;
    bool demote = false;
    for (int cam = 0; cam < CAMLINK_CAMS; cam++) {
      if (!capture_probe_begin(cam)) return false;
      const esp_err_t err = camlink_resync_baud_ch(cam, tries[t]);
      capture_probe_end(cam);
      if (err == ESP_ERR_NOT_FOUND) continue; /* nothing fitted on this channel */
      if (err != ESP_OK) {
        demote = true;
        break;
      }
    }
    if (!demote) {
      camlink_set_wanted_baud(tries[t]);
      return true;
    }
    klog("P4", "a camera would not hold %lu baud", (unsigned long)tries[t]);
  }

  klog("P4", "all four back to %d", NL_DEFAULT_BAUD);
  camlink_set_wanted_baud(NL_DEFAULT_BAUD);
  for (int cam = 0; cam < CAMLINK_CAMS; cam++) {
    if (!capture_probe_begin(cam)) continue;
    camlink_resync_baud_ch(cam, NL_DEFAULT_BAUD);
    capture_probe_end(cam);
  }
  return true;
}

// Keep CAM1 identity fresh: probe every 2 s while offline, every 10 s while
// online. GET_CAMERA_INFO reads the cached result instead of blocking.
/**
 * Keep every camera's online state current, not just CAM1's.
 *
 * This used to greet CAM1 alone, which was right when one node was all the
 * harness had. It stopped being right the moment a capture asked which
 * cameras to fire: a channel that has never been greeted reports offline, so
 * a body with four nodes wired would have taken a one-frame photograph and
 * called three cameras missing. The viewfinder happens to exercise all four,
 * but only while its screen is showing, which is not a state the shutter can
 * depend on.
 *
 * Channels are greeted in turn rather than at once. Four HELLOs on four UARTs
 * would be faster and would also mean four timeouts landing together every
 * two seconds on a bench unit with one node fitted.
 */
static void cam_probe_task(void *arg) {
  (void)arg;
  bool was_online[CAMLINK_CAMS] = {false};
  /*
   * The link's rate, settled once per boot, for all four channels.
   *
   * The nodes do not share the body's reset, so after a restart the body's
   * UARTs are back at NL_DEFAULT_BAUD and the nodes are wherever they were
   * left. Two cases and one answer (#221): the stored rate is not what this
   * end is on, so the nodes have to be moved to it; or the stored rate is the
   * default and a node is still somewhere else, so it has to be found.
   * camlink_resync_baud_ch() handles both - it tries the intended rate first,
   * which is one HELLO on every boot where nothing moved.
   *
   * All four in one go rather than per channel, because the rate is only
   * worth having if every link takes it (settle_link_baud).
   *
   * Here rather than in app_main() because a body with no nodes fitted pays
   * three extra probes per channel, and that belongs in the background sweep
   * rather than in front of the splash.
   */
  bool baud_settled = false;
  /* How many sweeps a channel has been silent, so an empty socket is
   * searched at every rate now and then rather than on every pass. */
  uint32_t silent_sweeps[CAMLINK_CAMS] = {0};
  for (;;) {
    /*
     * Maintenance, one bounded transaction at a time, and never in the
     * shutter's way.
     *
     * Two hazards shaped this loop. A HELLO slipping between two chunk reads
     * of a live transfer opens with uart_flush_input() and loses the chunk -
     * the per-chunk byte loss the bench once recorded. And a HELLO into an
     * empty socket holds that channel's mutex for its whole timeout, so a
     * capture starting behind it waited seconds. The first answer to both was
     * to take capture_lock() for the whole sweep, which made a CAMERA_CAPTURE
     * arriving mid-sweep answer BUSY "A capture is already running" with no
     * capture running (Gate F bench 2026-08-30: 14 of 20 idle requests, then
     * 5 of 41 after the probe was shortened).
     *
     * capture_probe_begin() is the scheduler's answer (cam_sched.h): a probe
     * may start only while no capture is admitted, so nothing lands inside a
     * transfer; a capture admitted while one probe is on the wire waits for
     * that transaction alone - 300 ms on an empty socket, milliseconds on a
     * node that answers - and starts. The channel mutex in cam_link.c still
     * keeps the wire serial. The sweep holds nothing between channels, so a
     * shutter press lands in the gap and maintenance stands aside; a deferred
     * sweep simply comes back.
     */
    /* The rate, before anything asks a node a question at the wrong one.
     * Read from the settings here, not at the task's start: the settings
     * may not have been loaded when this task began. */
    if (!baud_settled) baud_settled = settle_link_baud(link_baud_from_config());

    int online_count = 0;
    bool deferred = false;
    for (int cam = 0; cam < CAMLINK_CAMS; cam++) {
      if (!capture_probe_begin(cam)) {
        deferred = true;
        break;
      }
      /* A channel believed empty gets a short HELLO: the default 3000 ms per
       * absent channel cost ~9 s of probing every ~19 s on a one-camera body.
       * A node that is present answers in a few milliseconds; one that has
       * stopped answering costs one 3000 ms transaction before it is marked
       * offline, and that is the longest a capture can ever wait here. */
      const uint32_t probe_ms = was_online[cam] ? 3000u : OFFLINE_PROBE_MS;
      bool online = camlink_hello_ch_timeout(cam, probe_ms) == ESP_OK;
      /*
       * A node that stops answering may have rebooted, and a rebooted node is
       * at the default rate while this channel may be at 3 Mbaud: search the
       * rates for it before calling it offline, and lift it when found. An
       * empty socket pays that search every fifth sweep, not every one, so
       * a one-camera body is not probing four rates on three sockets all
       * day. A node that answers at the wrong rate is lifted on the spot.
       */
      if (!online && (was_online[cam] || (silent_sweeps[cam]++ % 5) == 0)) {
        online = camlink_recover_ch(cam) == ESP_OK;
      } else if (online && camlink_baud_ch(cam) != camlink_wanted_baud() && baud_settled) {
        (void)camlink_set_baud_ch(cam, camlink_wanted_baud());
      }
      if (online) silent_sweeps[cam] = 0;
      capture_probe_end(cam);
      if (online) {
        online_count++;
        /* A node that answered HELLO gets one STATUS too: that is the reply
         * carrying its die temperature (and heap), which HELLO does not, and
         * nothing else asked for it - GET_RUNTIME_STATS tempC.cams held
         * whatever the last bench capture happened to leave on cam1 and null
         * for the rest. Its own probe window, so a shutter press between the
         * two transactions still lands in the gap; a deferral here leaves
         * the previous sample standing, which is what "cached" means. */
        if (capture_probe_begin(cam)) {
          (void)camlink_ping_ch(cam, NULL);
          capture_probe_end(cam);
        }
      }
      if (online == was_online[cam]) continue;

      char tag[4];
      snprintf(tag, sizeof tag, "C%d", cam + 1);
      if (online) {
        camlink_info_t info;
        camlink_get_info_ch(cam, &info);
        klog(tag, "node online — fw %s, sensor %s, boot %s", info.firmware,
             info.sensor_detected ? info.sensor : "none", info.reset_reason);
      } else {
        klog(tag, "node offline — stopped answering");
      }
      was_online[cam] = online;
    }
    /* The first full sweep after the rate is settled: from here every fitted
     * camera has answered once, and a shot asks all of them (capture_fire). */
    if (!deferred && baud_settled && !camlink_boot_ready()) {
      camlink_set_boot_ready();
      klog("P4", "cameras ready: %d answering", online_count);
    }
    if (deferred) {
      /* A capture has the cameras. Come back when it is likely done: one
       * capture is ~1.5 s on this body. No lock is held while waiting. */
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    /* Slow down once anything has answered. A body that is up needs its
     * cameras confirmed occasionally; an empty bench harness needs a retry
     * often enough that plugging a node in feels immediate. */
    vTaskDelay(pdMS_TO_TICKS(online_count > 0 ? 10000 : 2000));
  }
}


/*
 * The last panic, said out loud at boot.
 *
 * The console is UART0 only since 0.4.43 (KDP owns USB-Serial-JTAG), so the
 * panic handler's backtrace reaches nobody on the bench. The coredump in
 * flash has it: the crashing task, its PC, and the RISC-V trap cause and
 * value, which espcoredump does not print for this chip. One line per boot
 * while a dump exists, so GET_LOGS carries the cause of the last crash until
 * the next one overwrites it. The 2026-09-05 panic (capture task, inside
 * sprintf while writing UPLOAD.JSON, 1.5 KB of stack free) is the case this
 * would have answered.
 */
static void log_last_panic(void) {
  if (esp_core_dump_image_check() != ESP_OK) return;
  esp_core_dump_summary_t *s = heap_caps_calloc(1, sizeof *s, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (s == NULL) return;
  if (esp_core_dump_get_summary(s) == ESP_OK) {
    /*
     * Whose dump this is. A dump from a different image cannot be decoded
     * against this build's ELF, and the bench read "last panic: task vf_cam3"
     * for weeks from an image long since replaced. It is reported once, named
     * as the older firmware's, and erased, so the line that stays in the ring
     * is always about the firmware that is running.
     */
    char running[APP_ELF_SHA256_SZ + 1] = "";
    esp_app_get_elf_sha256(running, sizeof running);
    const bool ours = strncmp((const char *)s->app_elf_sha256, running, APP_ELF_SHA256_SZ - 1) == 0;
    klog("P4", "last panic%s: task %s pc 0x%08lx mcause 0x%lx mtval 0x%08lx ra 0x%08lx sp 0x%08lx",
         ours ? "" : " (older firmware, dump erased)", s->exc_task, (unsigned long)s->exc_pc,
         (unsigned long)s->ex_info.mcause, (unsigned long)s->ex_info.mtval,
         (unsigned long)s->ex_info.ra, (unsigned long)s->ex_info.sp);
    if (!ours) esp_core_dump_image_erase();
  }
  free(s);
}

/*
 * cJSON allocates from PSRAM first (#244).
 *
 * cJSON calls plain malloc, and every node is far under
 * CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL, so each KDP reply, each GET_CONFIG copy
 * of the settings document (#242) and the two documents kept for the life of
 * the boot - the settings and the factory looks - were small allocations out of
 * internal SRAM, the pool the C6 recovery reserve and every DMA buffer come from.
 *
 * Safe because no cJSON call needs internal memory:
 *   - every cJSON call is in task context. The firmware's own ISRs - gfx.c's
 *     on_refresh_done and on_srm_done, and isr_watch.c's on_alarm - never
 *     touch cJSON, and nothing calls cJSON with the cache disabled. Grep
 *     cJSON_ before adding one to an ISR or an esp_timer ISR callback;
 *   - NVS writes take a finished string, and esp_flash_write copies a source
 *     outside DRAM through its own bounce buffer before the cache goes off;
 *   - a printed string reaches USB, UART or a socket through a copy (send_raw
 *     encodes into s_tx, itself in PSRAM), and the card through SDMMC DMA,
 *     which reaches PSRAM on the P4 or bounces an unaligned buffer.
 * Internal RAM only when PSRAM is full. Everything cJSON hands out may be
 * released with free() or cJSON_free(), as before.
 *
 * Installed before the first cJSON call of the boot: config_init() below.
 * With hooks other than malloc/free cJSON grows a print buffer by
 * allocate-copy-free instead of realloc; the extra copy is in PSRAM.
 */
static void *json_alloc(size_t size) {
  return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_DEFAULT);
}

void app_main(void) {
  cJSON_Hooks json_hooks = {.malloc_fn = json_alloc, .free_fn = free};
  cJSON_InitHooks(&json_hooks);

  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    /* These were the last two ESP_ERROR_CHECKs in the firmware, on the first
     * statements of a boot written from end to end to degrade. The branch is
     * entered by design after a partition-table change (#143), and inside it
     * nvs_flash_erase() answers ESP_ERR_NOT_FOUND on a table with no nvs
     * partition and nvs_flash_init() can fail on a corrupt key partition -
     * each of which aborted before kdp_server_start() and display_init(), so
     * the panic took the recovery channel and the screen with it, and
     * PANIC_REBOOT_DELAY 0 made it a tight loop. Every NVS consumer already
     * treats a failed open as "no key": a camera with no NVS still takes
     * photographs to the card, and says why it has no settings. */
    const esp_err_t erase = nvs_flash_erase();
    err = erase == ESP_OK ? nvs_flash_init() : erase;
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "NVS unavailable: %s - booting without persisted settings",
             esp_err_to_name(err));
  }

  /* Settings load before any subsystem reads one. Power management, the UI
   * and the KDP config commands all sit on top of this. */
  config_init();

  kdp_identity_t id;
  uint8_t mac[6] = {0};
  esp_efuse_mac_get_default(mac);
  snprintf(id.serial, sizeof id.serial, "KD4-%02X%02X%02X", mac[3], mac[4], mac[5]);
  snprintf(id.device_id, sizeof id.device_id, "kino-%02x%02x%02x", mac[3], mac[4], mac[5]);
  /* Read once: it names the KDP session and picks the UI's launch shade. */
  const uint32_t boots = next_boot_count();
  snprintf(id.session_id, sizeof id.session_id, "boot-%lu", (unsigned long)boots);

  /* The clock before anything that timestamps: config_init is settings only,
   * but the first capture can happen the moment KDP is up. */
  clock_init();

  klog_init();
  /* Telemetry off unless this body has been asked for it. See klog.h for what
   * belongs on which channel (#202). */
  klog_set_telemetry(config_bool("body.log.telemetry", false));
  klog("P4", "boot %s serial %s session %s", KINO_FW_VERSION, id.serial, id.session_id);
  log_last_panic();
  safe_mode_boot();
  ESP_LOGI(TAG, "P4_BOOT %s serial %s session %s transport usb-serial-jtag",
           KINO_FW_VERSION, id.serial, id.session_id);
  hwv_init();
  storage_init(); /* mount failure is a reported state, not a boot failure */

  /* Clean up captures that never got their META.JSON.
   *
   * META.JSON is written last, so a folder without one is an interrupted
   * commit - a reboot, a brownout, or a card pulled between the last frame
   * and the metadata. It can never become a valid capture and nothing will
   * ever explain the JPEGs inside it. Here, at boot, is the only moment
   * nothing else is writing to the card.
   *
   * Bounded and conservative: only UUID-shaped directories, only the names in
   * STORAGE_CAPTURE_FILES, and an orphan containing anything else is
   * preserved rather than forced. See storage_sweep_orphans.
   *
   * Time-bounded, which matters HERE rather than in storage.c: this line is
   * ahead of kdp_server_start() and of the display, so its cost is dead time
   * with nothing on the screen and no host able to connect. A card carrying
   * 520 captures spent about a minute here. The sweep now stops at its budget
   * and reports what it left for the next boot.
   *
   * The budget is 800 ms (FW-39): the screen is dark for all of it, and the
   * cursor carries the rest to the next boot. It stays here, before KDP and
   * the display, because its safety rests on nothing else writing the card
   * yet. */
  storage_sweep_t sweep;
  const int64_t sweep_us = esp_timer_get_time();
  storage_sweep_orphans(&sweep);
  klog("P4", "orphan sweep %lu ms", (unsigned long)((esp_timer_get_time() - sweep_us) / 1000));

  /* The camera link, and its failure is reported like every other line here.
   *
   * This was ESP_ERROR_CHECK, which aborts - the one abort in a boot sequence
   * written from end to end to degrade. It also fired twenty lines BEFORE
   * kdp_server_start(), so the failure it caught took the recovery channel with
   * it: a body that panicked here had no KDP, no console commands and nothing
   * to diagnose it with except the backtrace.
   *
   * Nothing downstream needs the link to have come up. camlink_init() reports
   * a port that will not install per channel and carries on, and every
   * per-channel entry point tests valid_cam() first - which is false for a
   * channel with no mutex, including all four when this never ran. The camera
   * then behaves exactly as it does with no nodes fitted: offline cameras, a
   * capture that fails CAMERA_OFFLINE, and a screen that says so. */
  esp_err_t cl_err = camlink_init();
  if (cl_err != ESP_OK) {
    ESP_LOGE(TAG, "camera link unavailable: %s - every camera reads offline",
             esp_err_to_name(cl_err));
  }

  /* Capture before the KDP server, because CAMERA_CAPTURE is dispatched the
   * instant the server is listening and a NACK saying "not ready" on the
   * first frame after boot would be this firmware's own fault. */
  /* Thumbnails are optional: a camera whose JPEG codec will not start still
   * takes and stores photographs, and every reader treats a missing
   * THUMB.JPG as absent rather than as damage. */
  esp_err_t th_err = thumb_init();
  if (th_err != ESP_OK) {
    ESP_LOGW(TAG, "thumbnails unavailable: %s - captures are unaffected",
             esp_err_to_name(th_err));
  }

  esp_err_t cap_err = capture_init(id.device_id);
  if (cap_err != ESP_OK) {
    ESP_LOGE(TAG, "capture unavailable: %s - the camera cannot take pictures",
             esp_err_to_name(cap_err));
  }

  esp_err_t kdp_err = kdp_server_start(&id);
  if (kdp_err != ESP_OK) {
    // No silent boot hang: the device keeps running, the console says why
    // Studio cannot connect, and the camera/SD paths stay debuggable.
    ESP_LOGE(TAG, "KDP server unavailable: %s", esp_err_to_name(kdp_err));
  } else {
    ESP_LOGI(TAG, "KDP_READY session %s", id.session_id);
  }
  TaskHandle_t probe = NULL;
  /* 8192, not 4096. Measured on the first P4 bring-up (firmware 0.3.0, no
   * nodes fitted): cam_probe sat at 356 free bytes of 4096 — steady across
   * six GET_RUNTIME_STATS calls — while doing nothing but timing out on four
   * channels. The online branch is the expensive one: it puts a
   * camlink_info_t (~128 B) on this stack, fills it through
   * camlink_get_info_ch(), then formats a klog line through varargs. That
   * path first runs the instant CAM1 answers, so the overflow would land on
   * the node-greeting checkpoint and read as a link or node fault. */
  /* Checked, like capture.c checks its own xTaskCreate calls. A task that was
   * not created still leaves a NULL handle here, and taskmon_register() would
   * then list a task that does not exist - so the stack report that exists to
   * find this kind of fault would be the thing hiding it. */
  if (xTaskCreate(cam_probe_task, "cam_probe", TASK_STACK_CAM_PROBE, NULL, 5, &probe) != pdPASS) {
    ESP_LOGE(TAG, "camera probe unavailable: %s - online state will not refresh",
             esp_err_to_name(ESP_ERR_NO_MEM));
  } else {
    taskmon_register_sized("cam_probe", probe, TASK_STACK_CAM_PROBE);
  }

  /* The panel comes up last, deliberately, and its failure is never fatal.
   * It is the newest and least proven peripheral on this board, and KDP over
   * USB is the only way to diagnose or recover the device — so a display
   * that cannot start must leave a camera that can still be talked to. The
   * same ordering the camera bench tool learned: bring up the thing that
   * lets you look at the problem before the thing that might be one. */
  esp_err_t lcd_err = display_init();
  if (lcd_err != ESP_OK) {
    ESP_LOGE(TAG, "display unavailable: %s — KDP and storage are unaffected",
             esp_err_to_name(lcd_err));
  } else {
#if KINO_BOOT_TEST_PATTERN
    display_test_pattern();
#endif
    /* Audio BEFORE touch, and the order is load-bearing.
     *
     * The ES8311 shares one I2C bus with the GT911, and the touch driver
     * starts a task that polls it every 20 ms. Bringing the codec up behind
     * that failed every transaction with a NACK at 0x18, while a bus scan on
     * a quiet bus saw 0x18 answer perfectly well. The codec gets the bus
     * while it is still calm; the touch poll can contend with nothing
     * afterwards.
     *
     * A camera with no sound is still a camera, so failure is reported and
     * ignored rather than gating the screen. */
    esp_err_t au_err = audio_init();
    if (au_err != ESP_OK) ESP_LOGE(TAG, "audio unavailable: %s", esp_err_to_name(au_err));

#if KINO_AUDIO_CALIBRATE
    /* Bench only. Plays a dozen sounds into the mic and prints the measured
     * levels, which is how the shutter and tick levels were chosen instead of
     * guessed at. Set KINO_AUDIO_CALIBRATE to 0 in audio.h for normal builds -
     * it adds several seconds to boot and is loud. */
    audio_calibrate();
#endif

    /* Touch only after the panel is drawable: a touch report is only
     * meaningful once there is something on screen to have touched. */
    esp_err_t tp_err = touch_init();
    if (tp_err != ESP_OK) {
      ESP_LOGE(TAG, "touch unavailable: %s - the panel and KDP are unaffected",
               esp_err_to_name(tp_err));
    }

    /* The gallery after the card and the codec, before the UI can show it.
     * Its own failure costs the gallery screen and nothing else. */
    esp_err_t gal_err = gallery_init();
    if (gal_err != ESP_OK) ESP_LOGE(TAG, "gallery unavailable: %s", esp_err_to_name(gal_err));
    else capture_on_done(gallery_on_capture);

    /* The viewfinder before the UI: the first screen the UI draws is the
     * viewfinder, and a pane that reports NO LINK because the module has not
     * started yet is indistinguishable from one that reports it because the
     * harness is unplugged. */
    esp_err_t vf_err = viewfinder_init();
    if (vf_err != ESP_OK) ESP_LOGE(TAG, "viewfinder unavailable: %s", esp_err_to_name(vf_err));

    /* The UI's first frame is the panel's first light (display_first_light).
     * It runs without touch too - a screen that shows the camera's state is
     * worth having even if nothing can be pressed. */
    /* The pink shifts a step toward lavender on each start: ui.c holds no
     * NVS, so the count it picks the shade by comes from here. */
    ui_set_launch_index(boots);
    /* The roll's web pages wear the same row (#335): the heartbeat carries it. */
    roll_api_set_launch_row((int)ui_launch_row());
    esp_err_t ui_err = ui_start();
    if (ui_err != ESP_OK) ESP_LOGE(TAG, "ui unavailable: %s", esp_err_to_name(ui_err));
    /* ui_start() returning means the task exists, not that a frame was
     * drawn. A new image is confirmed later, from the KDP loop: see
     * confirm_poll() in fw_update.c. */
  }

  /*
   * Controls and power come up whether or not the panel did.
   *
   * These used to sit inside the display-success branch above, on the
   * reasoning that power management's job is turning a backlight off and a
   * backlight needs a panel. That reasoning covered half of what power.c
   * does and none of what buttons.c does. The other half drops CAM_PWR_EN,
   * which is what stops four idle camera nodes draining the cell, and the
   * buttons are the physical shutter.
   *
   * So a panel that failed to initialise took the shutter and the battery
   * protection with it - the two things that matter most on a camera whose
   * screen is dead, in a bag, on a battery. Both are independent of the
   * panel and both now start unconditionally; power.c checks display_ready()
   * before touching the backlight rather than assuming one exists.
   */
  esp_err_t btn_err = buttons_init();
  if (btn_err != ESP_OK) ESP_LOGE(TAG, "buttons unavailable: %s", esp_err_to_name(btn_err));

  esp_err_t pw_err = power_init();
  if (pw_err != ESP_OK) {
    ESP_LOGE(TAG, "power management unavailable: %s", esp_err_to_name(pw_err));
  }

  /* Reads the lens cover off the viewfinder's own frames, so it needs both of
   * the two above it. It observes and logs and changes nothing until its two
   * thresholds have been measured at the bench - see lid.h - so failing to
   * start costs a diagnostic, not a behaviour. */
  esp_err_t lid_err = lid_init();
  if (lid_err != ESP_OK) {
    ESP_LOGE(TAG, "lens cover watcher unavailable: %s", esp_err_to_name(lid_err));
  }
  /*
   * Whether it acts on what it sees, as a setting rather than as a rebuild.
   *
   * lid_set_acting() existed and nothing anywhere called it, so the watcher
   * could only ever observe and the sleep behind it could not happen on any
   * body (#169). The default is still false, for the reason lid.h gives: the
   * two thresholds are unmeasured and the mistake this makes is putting the
   * camera to sleep in the middle of a party. What changes is that measuring
   * them and trying the result no longer needs a reflash.
   */
  lid_set_acting(config_bool("body.coverWatch", false));

  /*
   * Networking last, and every line of it is allowed to fail.
   *
   * The camera is already usable by the time this runs: the card is mounted,
   * the capture pipeline is up, the shutter works and the UI is drawing. That
   * ordering is the product requirement, not a preference — a camera that
   * waited on a radio to become a camera would be broken by an absent access
   * point, and on this body it would never finish, because there is no
   * transport to the C6 at all (firmware/C6_HARDWARE_MAP.md).
   *
   * So none of these four is checked with ESP_ERROR_CHECK, none blocks, and
   * none gates anything above it. The worst case is a camera that takes
   * photographs and cannot upload them, which is exactly what this body does
   * today and is a working camera.
   */
  net_link_init(esp_timer_get_time() / 1000);

  esp_err_t wc_err = wifi_creds_init();
  if (wc_err != ESP_OK) {
    ESP_LOGW(TAG, "saved networks unavailable: %s - the camera cannot remember Wi-Fi",
             esp_err_to_name(wc_err));
  }

  esp_err_t rs_err = roll_state_init();
  if (rs_err != ESP_OK) {
    ESP_LOGW(TAG, "roll membership unreadable: %s - the camera has forgotten its roll",
             esp_err_to_name(rs_err));
  }
  if (rs_err == ESP_OK) kdp_server_import_roll_credential();
  /* The token goes to the server that issued it only (roll_http.h). */
  if (rs_err == ESP_OK) roll_http_credential_boot();

  /* The radio, in the build that has one. In the default build this is an
   * inline `return ESP_ERR_NOT_SUPPORTED` and no pin is driven — the reason is
   * in net_hosted.h and it is a safety property, not an omission.
   *
   * Last, and after the UI and the capture pipeline are already usable, which
   * is the whole point of the ordering above: bring-up drives GPIO54 and opens
   * an SDIO host, and a camera whose radio wedges must still take a
   * photograph. */
  /* Three crashes in a row and the radio and the uploads stay out of this
   * boot (safe_mode.h): the camera still shoots, STATUS says what is off. */
  esp_err_t nh_err = safe_mode_active() ? ESP_ERR_NOT_SUPPORTED : net_hosted_start();
  if (nh_err != ESP_OK && nh_err != ESP_ERR_NOT_SUPPORTED) {
    ESP_LOGW(TAG, "radio host would not start: %s - NETWORK_STATUS says why",
             esp_err_to_name(nh_err));
  }

  /* Reconciles the card against the queue and starts the worker. This is the
   * half of the durability guarantee that runs at boot: a capture committed
   * while the last power cut happened, or taken with no network months ago,
   * is found here and queued. It must come after storage_init() and after
   * roll_state_init(), because it needs the card and the Roll it belongs to. */
  esp_err_t uq_err = safe_mode_active() ? ESP_OK : upload_queue_start();
  if (uq_err != ESP_OK) {
    ESP_LOGW(TAG, "upload queue unavailable: %s - captures stay on the card",
             esp_err_to_name(uq_err));
  }

  /* The card watched, the log written to it (storage_watch.h). Last, so
   * nothing it does contends with the boot. */
  if (storage_watch_start() != ESP_OK) ESP_LOGW(TAG, "card watcher would not start");

  /* Every new capture is queued by upload_queue.c's own capture-done listener,
   * registered in upload_queue_start(): it has the shutter's Roll snapshot and
   * the list of cameras whose frames reached the card, which is what a job
   * needs (#164). A second listener here used to enqueue the same capture
   * again from a frame count; the queue de-duplicated it and it is gone. */

  ESP_LOGI(TAG, "KINO D4 P4 %s up: serial %s, session %s, sd %s, display %s", KINO_FW_VERSION,
           id.serial, id.session_id, storage_present() ? "mounted" : "absent",
           display_ready() ? "up" : "down");
}
