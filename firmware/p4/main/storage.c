#include "storage.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "board_d4v1.h"
#include "cJSON.h"
#include "esp_attr.h"
#include "upload_queue.h"  /* upload_queue_card_cleared: a format empties the queue's RAM window */
#include "upload_store.h"  /* UPLOAD_STORE_RECORD / _TEMP: this firmware's own files in a capture folder */
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hardware_validation.h"
#include "kdp/crc32.h"
#include "klog.h"
#include "pure.h"
#include "nvs.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

static const char *TAG = "storage";
#define MOUNT "/sdcard"

static sdmmc_card_t *s_card;
static sd_pwr_ctrl_handle_t s_pwr_ctrl;
static bool s_power_ok;
static uint32_t s_mount_attempts;
static uint32_t s_sd_errors;
static char s_last_error[48];
static const char *s_write_test = "none";
static uint32_t s_selftest_ms;  /* how long the last write test took */
static bool s_removed;          /* the card was pulled while running */
static bool s_card_seen;        /* a card answered but its filesystem would not mount */
static bool s_quiet_mount;      /* a retry from the watcher: no log line per failure */

static void set_error(const char *code) {
  if (code[0] != '\0') s_sd_errors++;
  strlcpy(s_last_error, code, sizeof s_last_error);
  s_last_error[sizeof s_last_error - 1] = '\0';
}

uint32_t storage_sd_errors(void) { return s_sd_errors; }

/* ------------------------------------------------------------------ */
/* Card access coordination                                            */
/* ------------------------------------------------------------------ */

/*
 * One card, one SDMMC controller, one FAT mount with a fixed descriptor
 * budget. Before this, capture.c held a file-static mutex nothing else could
 * see and the upload worker coordinated through a boolean — which is a hint,
 * not exclusion. A reader that opened a handle between the check and the
 * capture could still take the last descriptor and make a frame fail to open.
 *
 * A plain mutex would be first-come-first-served, so a capture arriving during
 * a 300 KB upload read would wait for it. That is the wrong way round on a
 * camera, and it is why `storage_yield_requested()` exists: the low-priority
 * holder polls it and lets go early. Cooperative rather than preemptive,
 * because there is no safe way to take a file handle away from a task
 * mid-read — but the holder checks between chunks, so the wait is bounded by
 * one chunk instead of one whole file.
 */
static SemaphoreHandle_t s_card_lock;
/* Tasks waiting, per priority. Read without the mutex by
 * storage_yield_requested(), so a critical section rather than a lock: the
 * yield check runs inside a read loop and must be cheap. */
static portMUX_TYPE s_wait_mux = portMUX_INITIALIZER_UNLOCKED;
static uint16_t s_waiting[3];
static int s_holder = -1;
/* Which task holds it. Needed because one helper (upload_store_save, via
 * upload_queue_enqueue) is called both from inside a capture's own acquire and
 * from the KDP task holding nothing — see storage_acquire_unless_held(). */
static TaskHandle_t s_holder_task;
static uint32_t s_yield_requests;
static uint32_t s_acquire_timeouts;

bool storage_acquire(storage_user_t user, int timeout_ms) {
  if (s_card_lock == NULL) return false; /* before storage_init() */
  if ((int)user < 0 || (int)user > STORAGE_USER_UPLOAD) return false;

  portENTER_CRITICAL(&s_wait_mux);
  s_waiting[user]++;
  portEXIT_CRITICAL(&s_wait_mux);

  const TickType_t wait =
      timeout_ms == STORAGE_WAIT_FOREVER ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
  const bool got = xSemaphoreTake(s_card_lock, wait) == pdTRUE;

  portENTER_CRITICAL(&s_wait_mux);
  s_waiting[user]--;
  if (got) {
    s_holder = (int)user;
    s_holder_task = xTaskGetCurrentTaskHandle();
  }
  portEXIT_CRITICAL(&s_wait_mux);

  if (!got) s_acquire_timeouts++;
  return got;
}

void storage_release(storage_user_t user) {
  if (s_card_lock == NULL) return;
  portENTER_CRITICAL(&s_wait_mux);
  if (s_holder == (int)user) {
    s_holder = -1;
    s_holder_task = NULL;
  }
  portEXIT_CRITICAL(&s_wait_mux);
  xSemaphoreGive(s_card_lock);
}

bool storage_held_by_this_task(void) {
  if (s_card_lock == NULL) return false;
  const TaskHandle_t me = xTaskGetCurrentTaskHandle();
  portENTER_CRITICAL(&s_wait_mux);
  const bool mine = s_holder_task != NULL && s_holder_task == me;
  portEXIT_CRITICAL(&s_wait_mux);
  return mine;
}

bool storage_acquire_unless_held(storage_user_t user, int timeout_ms, bool *took) {
  if (took != NULL) *took = false;
  if (storage_held_by_this_task()) {
    /* Already ours, at whatever priority we took it. Do not acquire again: the
     * mutex is not recursive and this task would block on itself forever. */
    return true;
  }
  const bool got = storage_acquire(user, timeout_ms);
  if (took != NULL) *took = got;
  return got;
}

void storage_release_if_taken(storage_user_t user, bool took) {
  if (took) storage_release(user);
}

bool storage_yield_requested(storage_user_t user) {
  bool wanted = false;
  portENTER_CRITICAL(&s_wait_mux);
  /* Lower enum value is higher priority. Anyone above us waiting means let
   * go — this is the only thing that stops a capture queueing behind a
   * background file read. */
  for (int u = 0; u < (int)user; u++) {
    if (s_waiting[u] > 0) {
      wanted = true;
      break;
    }
  }
  portEXIT_CRITICAL(&s_wait_mux);
  if (wanted) s_yield_requests++;
  return wanted;
}

bool storage_capture_active(void) {
  portENTER_CRITICAL(&s_wait_mux);
  const bool active = s_holder == (int)STORAGE_USER_CAPTURE ||
                      s_waiting[STORAGE_USER_CAPTURE] > 0;
  portEXIT_CRITICAL(&s_wait_mux);
  return active;
}

void storage_lock_stats(uint32_t *yields, uint32_t *timeouts) {
  if (yields != NULL) *yields = s_yield_requests;
  if (timeouts != NULL) *timeouts = s_acquire_timeouts;
}

/* The priority classes as prose, because these strings end up in a NACK a
 * person reads. Named for what the holder IS doing rather than for the enum:
 * "the camera UI" covers the gallery's index rebuild, a thumbnail decode and a
 * host's MEDIA_* command, which is honest - they share the class precisely
 * because they are the same priority - where "UI" alone would read as the
 * screen and send a reader to ui.c. */
static const char *holder_class(int user) {
  switch (user) {
    case STORAGE_USER_CAPTURE: return "a capture";
    case STORAGE_USER_UI: return "the camera UI";
    case STORAGE_USER_UPLOAD: return "an upload";
    default: return "nothing";
  }
}

void storage_holder_name(char *out, size_t len) {
  if (out == NULL || len == 0) return;
  char task[configMAX_TASK_NAME_LEN];
  task[0] = '\0';
  portENTER_CRITICAL(&s_wait_mux);
  const int who = s_holder;
  if (s_holder_task != NULL) {
    /* pcTaskGetName() returns a pointer into the TCB's own name array, so this
     * is a copy out of live memory rather than a call that can block. Inside
     * the critical section so the handle cannot be cleared between the test
     * and the read. */
    const char *n = pcTaskGetName(s_holder_task);
    if (n != NULL) strlcpy(task, n, sizeof task);
  }
  portEXIT_CRITICAL(&s_wait_mux);

  if (who < 0) {
    snprintf(out, len, "nothing");
  } else if (task[0] != '\0') {
    snprintf(out, len, "%s (task %s)", holder_class(who), task);
  } else {
    snprintf(out, len, "%s", holder_class(who));
  }
}

void storage_card_busy_message(char *out, size_t len) {
  if (out == NULL || len == 0) return;
  char who[STORAGE_HOLDER_NAME_LEN];
  storage_holder_name(who, sizeof who);
  if (who[0] == '\0' || strcmp(who, "nothing") == 0) {
    /* Free again by the time we asked. The honest answer is that the wait ran
     * out, not a name: whoever takes the lock next did not cause this, and
     * naming them would be a new version of the same lie. */
    snprintf(out, len, "Card was busy and the wait ran out");
  } else {
    snprintf(out, len, "Card is busy: %s holds it", who);
  }
}

/* ------------------------------------------------------------------ */
/* Free space, remembered (#248)                                       */
/* ------------------------------------------------------------------ */

/*
 * esp_vfs_fat_info() is f_getfree() under the FatFs volume lock, and the
 * upload worker's reconciliation pass and the gallery's walk hold that lock
 * call after call for up to a second. The screen read it in every frame's
 * record and its moves dropped to 4-47 fps. So the figure is read here, on
 * the tasks that may wait, and storage_get_status_cached() hands out the copy.
 *
 * In PSRAM: read a few times a frame at most. The two 64-bit figures are
 * copied under s_wait_mux so a reader never gets half of one. `gen` counts
 * invalidations, so a read that raced one stays stale.
 */
static EXT_RAM_BSS_ATTR struct {
  uint64_t total, free_bytes;
  int64_t at_us; /* when they were read; 0 for never */
  uint32_t gen;  /* bumped by storage_media_count_invalidate() */
  bool stale;
} s_info;

static void info_mark_stale(void) {
  portENTER_CRITICAL(&s_wait_mux);
  s_info.gen++;
  s_info.stale = true;
  portEXIT_CRITICAL(&s_wait_mux);
}

static uint32_t info_gen(void) {
  portENTER_CRITICAL(&s_wait_mux);
  const uint32_t gen = s_info.gen;
  portEXIT_CRITICAL(&s_wait_mux);
  return gen;
}

/* Figures read at generation `gen`: fresh unless an invalidation landed
 * since. */
static void info_store(uint64_t total, uint64_t free_bytes, uint32_t gen) {
  const int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_wait_mux);
  s_info.total = total;
  s_info.free_bytes = free_bytes;
  s_info.at_us = now;
  s_info.stale = s_info.gen != gen;
  portEXIT_CRITICAL(&s_wait_mux);
}

/* Read the card's figures now. The caller may wait on the volume lock. */
static void info_read(void) {
  const uint32_t gen = info_gen();
  uint64_t total = 0, free_bytes = 0;
  if (s_card == NULL || esp_vfs_fat_info(MOUNT, &total, &free_bytes) != ESP_OK) return;
  info_store(total, free_bytes, gen);
}

/* Mount the card. With format_if_mount_failed a card the filesystem will not
 * read is formatted and mounted - storage_format()'s path for an unreadable
 * card; the boot mount never formats anything on its own. */
static esp_err_t card_mount(bool format_if_mount_failed) {
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
  /*
   * Slot 0, explicitly, and this line is load-bearing twice over.
   *
   * `SDMMC_HOST_DEFAULT()` sets `.slot = SDMMC_HOST_SLOT_1`. Nothing assigned
   * it here, so the card has been on slot 1 — which is the slot ESP-Hosted
   * needs for the C6 radio, and the two share one SDMMC controller. Separate
   * pins are not separate driver resources; that is the actual constraint and
   * the reason the coexistence question was never a pin question.
   *
   * Slot 0 is also just correct for a card on these pins. GPIO39-44 are the
   * P4's slot-0 IOMUX pads (soc/esp32p4/.../sdmmc_pins.h) and slot 1 has no
   * IOMUX path at all, so the old configuration routed the card's own
   * dedicated pads through the GPIO matrix to reach the wrong slot.
   *
   * The card mounted either way, which is exactly why this was worth finding
   * before the radio arrived rather than after. See C6_HARDWARE_MAP.md.
   */
  host.slot = BOARD_SD_SLOT;

  esp_err_t err = ESP_OK;
  if (s_pwr_ctrl == NULL) {
    sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = BOARD_SD_LDO_CHANNEL};
    err = sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &s_pwr_ctrl);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "SD_POWER_ENABLE failed: %s", esp_err_to_name(err));
      set_error("POWER_ENABLE_FAILED");
      s_power_ok = false;
      s_pwr_ctrl = NULL;
      return err;
    }
  }
  s_power_ok = true;
  host.pwr_ctrl_handle = s_pwr_ctrl;
  ESP_LOGI(TAG, "SD_POWER_ENABLE ok (LDO ch%d)", BOARD_SD_LDO_CHANNEL);

  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 4;
  slot.clk = BOARD_SD_CLK;
  slot.cmd = BOARD_SD_CMD;
  slot.d0 = BOARD_SD_D0;
  slot.d1 = BOARD_SD_D1;
  slot.d2 = BOARD_SD_D2;
  slot.d3 = BOARD_SD_D3;

  esp_vfs_fat_sdmmc_mount_config_t mount_config = {
      .format_if_mount_failed = format_if_mount_failed,
      .max_files = STORAGE_MAX_OPEN_FILES,
      .allocation_unit_size = 16 * 1024,
  };

  if (!format_if_mount_failed) s_mount_attempts++;
  err = esp_vfs_fat_sdmmc_mount(MOUNT, &host, &slot, &mount_config, &s_card);
  if (err != ESP_OK) {
    // Missing/unreadable card is a reported state, not a boot failure. The
    // registry is NOT marked failed here — an empty slot and a wrong pin
    // look identical from software; that diagnosis is bench work.
    /* ESP_FAIL is the card answering and the filesystem refusing: a 64 GB
     * card straight from the shop is exFAT, which this build does not read.
     * Anything else is the slot not answering, which is no card. */
    s_card_seen = err == ESP_FAIL;
    if (!s_quiet_mount) {
      ESP_LOGW(TAG, "SD_MOUNT failed: %s", esp_err_to_name(err));
      klog("SD", "mount failed: %s", esp_err_to_name(err));
      set_error(err == ESP_ERR_TIMEOUT ? "MOUNT_TIMEOUT"
                                       : (err == ESP_FAIL ? "NO_FILESYSTEM" : "MOUNT_FAILED"));
    }
    s_card = NULL;
    return err;
  }

  klog("SD", "mounted, %llu MB",
       ((uint64_t)s_card->csd.capacity * s_card->csd.sector_size) / (1024 * 1024));
  set_error("");
  // A real mount on this unit proves the whole pin set and the LDO channel.
  char detail[32];
  snprintf(detail, sizeof detail, "mounted %lluMB",
           ((uint64_t)s_card->csd.capacity * s_card->csd.sector_size) / (1024 * 1024));
  hwv_mark_validated(HWV_SD_CLK_GPIO43, detail);
  hwv_mark_validated(HWV_SD_CMD_GPIO44, detail);
  hwv_mark_validated(HWV_SD_D0_GPIO39, detail);
  hwv_mark_validated(HWV_SD_D1_GPIO40, detail);
  hwv_mark_validated(HWV_SD_D2_GPIO41, detail);
  hwv_mark_validated(HWV_SD_D3_GPIO42, detail);
  hwv_mark_validated(HWV_SD_LDO_CH4, detail);
  /*
   * The slot, separately from the pins.
   *
   * The pins above were validated on 2026-08-26 by a real mount — but on slot
   * 1, because SDMMC_HOST_DEFAULT() selects it and nothing here overrode it.
   * They are the same six pins and they are the chip's own SD pads, so slot 0
   * is expected to be a no-op or an improvement. Expected is not observed, and
   * this is a change to an already-validated path, so it gets its own row
   * rather than riding on theirs.
   */
  hwv_mark_validated(HWV_SD_SLOT0, detail);
  /* Free space for the screen, before anything draws it: a card with no
   * figure yet would read as full. */
  info_read();
  return ESP_OK;
}

esp_err_t storage_init(void) {
  if (s_card_lock == NULL) {
    s_card_lock = xSemaphoreCreateMutex();
    if (s_card_lock == NULL) {
      ESP_LOGE(TAG, "no memory for the card lock");
      return ESP_ERR_NO_MEM;
    }
  }
  return card_mount(false);
}

esp_err_t storage_format(void) {
  esp_err_t err;
  if (s_card != NULL) {
    err = esp_vfs_fat_sdcard_format(MOUNT, s_card);
  } else {
    /* Nothing mounted: the card is in but the filesystem would not read.
     * Formatting it is the mount that was refused at boot. */
    s_mount_attempts++;
    err = card_mount(true);
  }
  if (err == ESP_OK) {
    mkdir(MOUNT "/KINO", 0775);
    mkdir(MOUNT "/KINO/CAPTURES", 0775);
    set_error("");
    storage_media_count_invalidate();
    /* Every queued upload named a folder that is gone. Left in RAM, each job
     * re-read a missing asset to the retry cap and parked FAILED. */
    upload_queue_card_cleared();
    info_read(); /* the empty card's figure, on the caller's task: it already waited seconds */
    klog("SD", "card formatted");
  } else {
    klog("SD", "format failed: %s", esp_err_to_name(err));
    set_error("FORMAT_FAILED");
  }
  return err;
}

bool storage_present(void) { return s_card != NULL; }

/* The trash: a deleted capture's folder moved aside for thirty seconds so
 * DELETE has an UNDO. One rename each way; the purge is the ordinary delete
 * on whatever is left, on the UI's clock and at every boot. */
#define TRASH_DIR MOUNT "/KINO/TRASH"

esp_err_t storage_capture_trash(const char *id) {
  if (s_card == NULL || id == NULL || id[0] == '\0') return ESP_ERR_INVALID_STATE;
  char from[96], to[96];
  snprintf(from, sizeof from, MOUNT "/KINO/CAPTURES/%s", id);
  snprintf(to, sizeof to, TRASH_DIR "/%s", id);
  mkdir(TRASH_DIR, 0775);
  storage_capture_delete(to); /* a stale one of the same name would block the rename */
  return rename(from, to) == 0 ? ESP_OK : ESP_FAIL;
}

esp_err_t storage_capture_untrash(const char *id) {
  if (s_card == NULL || id == NULL || id[0] == '\0') return ESP_ERR_INVALID_STATE;
  char from[96], to[96];
  snprintf(from, sizeof from, TRASH_DIR "/%s", id);
  snprintf(to, sizeof to, MOUNT "/KINO/CAPTURES/%s", id);
  return rename(from, to) == 0 ? ESP_OK : ESP_FAIL;
}

void storage_capture_remove(const char *id) {
  if (s_card == NULL || id == NULL || id[0] == '\0') return;
  char dir[96];
  if (storage_capture_trash(id) == ESP_OK) {
    snprintf(dir, sizeof dir, TRASH_DIR "/%s", id);
  } else {
    snprintf(dir, sizeof dir, MOUNT "/KINO/CAPTURES/%s", id);
  }
  storage_capture_delete(dir);
}

void storage_trash_purge(void) {
  if (s_card == NULL) return;
  /* One entry per pass of the directory, reopened each time: deleting the
   * entry a DIR is standing on is the one thing FatFs does not promise. */
  /* Entries this call could not remove. They stay at the front of the
   * directory, so each later round steps over that many: one folder holding
   * a file this firmware never wrote used to be taken 64 times, and nothing
   * behind it was ever purged. */
  int stuck = 0;
  for (int round = 0; round < 64; round++) {
    DIR *d = opendir(TRASH_DIR);
    if (d == NULL) return;
    char name[48] = "";
    struct dirent *e;
    int passed = 0;
    while ((e = readdir(d)) != NULL) {
      if (e->d_name[0] == '.') continue;
      if (passed++ < stuck) continue;
      strlcpy(name, e->d_name, sizeof name);
      break;
    }
    closedir(d);
    if (name[0] == '\0') return;
    char path[96];
    snprintf(path, sizeof path, TRASH_DIR "/%s", name);
    storage_capture_delete(path);
    rmdir(path); /* a folder with files this firmware never wrote stays; not ours to take */
    struct stat left;
    if (stat(path, &left) == 0) {
      if (stuck == 0) klog("SD", "trash: %.8s holds files that are not ours; left in place", name);
      stuck++;
    }
  }
}

esp_err_t storage_remount(void) {
  if (s_card != NULL) return ESP_OK;
  if (s_card_lock == NULL) return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(s_card_lock, 0) != pdTRUE) return ESP_ERR_TIMEOUT;
  s_quiet_mount = true;
  const esp_err_t err = card_mount(false);
  s_quiet_mount = false;
  if (err == ESP_OK) {
    s_removed = false;
    storage_media_count_invalidate();
  }
  xSemaphoreGive(s_card_lock);
  return err;
}

bool storage_card_alive(void) {
  if (s_card == NULL) return false;
  /* Busy means a task of ours is talking to it, which is proof enough. */
  if (s_card_lock == NULL || xSemaphoreTake(s_card_lock, 0) != pdTRUE) return true;
  const esp_err_t err = sdmmc_get_status(s_card);
  if (err == ESP_OK) {
    xSemaphoreGive(s_card_lock);
    return true;
  }
  /* Pulled. Unmounted here, so the rest of the firmware sees "no card"
   * rather than a write error per attempt; the watcher tries the slot again. */
  klog("SD", "card stopped answering (%s); unmounted", esp_err_to_name(err));
  esp_vfs_fat_sdcard_unmount(MOUNT, s_card);
  s_card = NULL;
  s_removed = true;
  s_write_test = "none";
  set_error("CARD_REMOVED");
  storage_media_count_invalidate();
  xSemaphoreGive(s_card_lock);
  return false;
}

/* Every field but the two figures: flags and strings, no card access. */
static void status_live(storage_status_t *out) {
  memset(out, 0, sizeof *out);
  out->present = s_card != NULL || (s_card_seen && !s_removed);
  out->mounted = s_card != NULL;
  out->filesystem = s_card != NULL ? "FAT" : NULL;
  out->mount_attempts = s_mount_attempts;
  out->last_error = s_last_error[0] != '\0' ? s_last_error : NULL;
  out->write_test = s_write_test;
  out->write_test_ms = s_selftest_ms;
  out->removed = s_removed;
}

void storage_get_status(storage_status_t *out) {
  status_live(out);
  if (s_card != NULL) {
    const uint32_t gen = info_gen();
    uint64_t total = 0, free_bytes = 0;
    if (esp_vfs_fat_info(MOUNT, &total, &free_bytes) == ESP_OK) {
      out->capacity_bytes = total;
      out->free_bytes = free_bytes;
      info_store(total, free_bytes, gen);
    }
  }
}

void storage_get_status_cached(storage_status_t *out) {
  status_live(out);
  if (s_card == NULL) return; /* unmounted: no figures, as storage_get_status() says */
  portENTER_CRITICAL(&s_wait_mux);
  out->capacity_bytes = s_info.total;
  out->free_bytes = s_info.free_bytes;
  portEXIT_CRITICAL(&s_wait_mux);
}

void storage_status_refresh(void) {
  if (s_card == NULL) return;
  const int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&s_wait_mux);
  const bool due = s_info.stale || s_info.at_us == 0 ||
                   now - s_info.at_us >= (int64_t)STORAGE_INFO_MAX_AGE_MS * 1000;
  portEXIT_CRITICAL(&s_wait_mux);
  if (due) info_read();
}

const char *storage_selftest_phase_str(storage_selftest_phase_t phase) {
  switch (phase) {
    case STORAGE_ST_POWER_ENABLE_FAILED: return "POWER_ENABLE_FAILED";
    case STORAGE_ST_MOUNT_FAILED: return "MOUNT_FAILED";
    case STORAGE_ST_WRITE_FAILED: return "WRITE_FAILED";
    case STORAGE_ST_READ_FAILED: return "READ_FAILED";
    case STORAGE_ST_VERIFY_FAILED: return "VERIFY_FAILED";
    case STORAGE_ST_REMOVE_FAILED: return "REMOVE_FAILED";
    default: return "OK";
  }
}

#define SELFTEST_BYTES (64 * 1024)
#define SELFTEST_CHUNK 4096

void storage_self_test(storage_selftest_result_t *out) {
  memset(out, 0, sizeof *out);
  int64_t start = esp_timer_get_time();
  const char *path = MOUNT "/KINO/SELFTEST.TMP";

  storage_selftest_phase_t phase = STORAGE_ST_OK;
  do {
    if (!s_power_ok) { phase = STORAGE_ST_POWER_ENABLE_FAILED; break; }
    if (s_card == NULL) { phase = STORAGE_ST_MOUNT_FAILED; break; }

    mkdir(MOUNT "/KINO", 0775); /* may already exist */

    /*
     * Deterministic pattern, written and verified chunk-wise.
     *
     * The buffer is static because 4 KB does not belong on the stack of
     * either caller - the card watcher runs on 6 KB in PSRAM - and the path
     * is fixed. Both of those are only safe because every caller holds the
     * card lock: storage_watch.c takes it around the once-per-card test, and
     * the KDP handler takes it around Studio's. Two callers inside at once
     * would write and unlink the same file through the same buffer, and the
     * loser would report a healthy card as failed (#210).
     */
    /* In PSRAM: it is touched only by tasks, never from an ISR or with the
     * cache off, and internal RAM is the scarce pool (#210, #162). */
    static EXT_RAM_BSS_ATTR uint8_t block[SELFTEST_CHUNK];
    uint32_t written_state = kdp_crc32_begin();
    FILE *f = fopen(path, "wb");
    if (f == NULL) { phase = STORAGE_ST_WRITE_FAILED; break; }
    bool failed = false;
    for (uint32_t off = 0; off < SELFTEST_BYTES; off += SELFTEST_CHUNK) {
      for (uint32_t i = 0; i < SELFTEST_CHUNK; i++) {
        block[i] = (uint8_t)(((off + i) * 2654435761u) >> 24);
      }
      written_state = kdp_crc32_update(written_state, block, SELFTEST_CHUNK);
      if (fwrite(block, 1, SELFTEST_CHUNK, f) != SELFTEST_CHUNK) { failed = true; break; }
    }
    failed |= fflush(f) != 0;
    failed |= fsync(fileno(f)) != 0;
    failed |= fclose(f) != 0;
    if (failed) { phase = STORAGE_ST_WRITE_FAILED; break; }
    uint32_t written_crc = kdp_crc32_final(written_state);

    uint32_t read_crc = 0, read_bytes = 0;
    if (storage_file_crc32(path, &read_crc, &read_bytes) != ESP_OK) {
      phase = STORAGE_ST_READ_FAILED;
      break;
    }
    if (read_bytes != SELFTEST_BYTES || read_crc != written_crc) {
      phase = STORAGE_ST_VERIFY_FAILED;
      break;
    }
    if (unlink(path) != 0) { phase = STORAGE_ST_REMOVE_FAILED; break; }
  } while (0);

  if (phase != STORAGE_ST_OK && phase != STORAGE_ST_REMOVE_FAILED) unlink(path);

  out->ok = phase == STORAGE_ST_OK;
  out->failed_phase = phase;
  out->bytes_tested = out->ok ? SELFTEST_BYTES : 0;
  out->duration_ms = (uint32_t)((esp_timer_get_time() - start) / 1000);
  s_write_test = out->ok ? "pass" : "fail";
  s_selftest_ms = out->duration_ms;
  if (!out->ok) set_error(storage_selftest_phase_str(phase));
  klog("SD", "self-test %s (%s, %lu ms)", out->ok ? "pass" : "FAIL",
       storage_selftest_phase_str(phase), (unsigned long)out->duration_ms);
}

/* ------------------------------------------------------------------ */
/* Throughput benchmark                                                */
/* ------------------------------------------------------------------ */

/* Bounds. A host asking for 4 GB would fill the card it is measuring, and one
 * asking for a 4 MB block would fail the allocation on a part whose internal
 * RAM is already 50% committed. */
#define BENCH_SIZE_KB_MIN 64u
#define BENCH_SIZE_KB_MAX 8192u /* 8 MiB — enough to outlast any write cache */
#define BENCH_BLOCK_KB_MIN 4u
#define BENCH_BLOCK_KB_MAX 128u
#define BENCH_PASSES_MAX 8u
/* Per-chunk latency samples kept for the percentile. 8 MiB at 4 KiB blocks is
 * 2048 chunks per pass; the cap keeps the array at 8 KB of stack-free heap and
 * is reported when it bites rather than silently truncating the distribution. */
#define BENCH_MAX_SAMPLES 2048u

/* Unmistakably temporary, and NOT under CAPTURES: a benchmark file inside a
 * capture directory would be indistinguishable from a frame to every reader of
 * the card, including our own gallery scan. */
#define BENCH_PATH MOUNT "/KINO/BENCH.TMP"

const char *storage_bench_phase_str(storage_bench_phase_t phase) {
  switch (phase) {
    case STORAGE_BENCH_NOT_MOUNTED: return "SD_NOT_MOUNTED";
    case STORAGE_BENCH_BAD_REQUEST: return "BAD_REQUEST";
    case STORAGE_BENCH_OUT_OF_MEMORY: return "OUT_OF_MEMORY";
    case STORAGE_BENCH_OPEN_FAILED: return "OPEN_FAILED";
    case STORAGE_BENCH_WRITE_FAILED: return "WRITE_FAILED";
    case STORAGE_BENCH_FLUSH_FAILED: return "FLUSH_FAILED";
    case STORAGE_BENCH_FSYNC_FAILED: return "FSYNC_FAILED";
    case STORAGE_BENCH_CLOSE_FAILED: return "CLOSE_FAILED";
    case STORAGE_BENCH_READ_FAILED: return "READ_FAILED";
    case STORAGE_BENCH_CRC_MISMATCH: return "CRC_MISMATCH";
    case STORAGE_BENCH_SHORT_READ: return "SHORT_READ";
    case STORAGE_BENCH_CLEANUP_FAILED: return "CLEANUP_FAILED";
    default: return "OK";
  }
}

/* The same deterministic pattern storage_self_test uses, so a byte at a given
 * offset is identical between the two commands and a mismatch localises to the
 * card rather than to the generator. */
static void bench_fill(uint8_t *block, uint32_t offset, uint32_t len) {
  for (uint32_t i = 0; i < len; i++) {
    block[i] = (uint8_t)(((offset + i) * 2654435761u) >> 24);
  }
}

static uint32_t percentile_us(uint32_t *samples, uint32_t n, int pct) {
  if (n == 0) return 0;
  /* Insertion sort. n is capped at BENCH_MAX_SAMPLES and this runs once per
   * pass, so dragging in qsort's comparator indirection buys nothing. */
  for (uint32_t i = 1; i < n; i++) {
    const uint32_t key = samples[i];
    uint32_t j = i;
    while (j > 0 && samples[j - 1] > key) {
      samples[j] = samples[j - 1];
      j--;
    }
    samples[j] = key;
  }
  uint32_t idx = (uint32_t)(((uint64_t)(n - 1) * (uint64_t)pct) / 100u);
  if (idx >= n) idx = n - 1;
  return samples[idx];
}

/** One write+verify+read cycle at one size. Leaves BENCH_PATH in place. */
static storage_bench_phase_t bench_one(uint32_t bytes, uint32_t chunk, uint8_t *block,
                                       uint32_t *samples, storage_bench_pass_t *p) {
  memset(p, 0, sizeof *p);
  p->bytes = bytes;
  p->chunk_bytes = chunk;

  /* ---- write ---- */
  FILE *f = fopen(BENCH_PATH, "wb");
  if (f == NULL) return STORAGE_BENCH_OPEN_FAILED;

  uint32_t crc = kdp_crc32_begin();
  uint32_t worst = 0, best = UINT32_MAX, samples_kept = 0;
  uint64_t sum_us = 0;
  const int64_t w0 = esp_timer_get_time();

  for (uint32_t off = 0; off < bytes; off += chunk) {
    const uint32_t len = (bytes - off) < chunk ? (bytes - off) : chunk;
    bench_fill(block, off, len);
    crc = kdp_crc32_update(crc, block, len);

    /* Timed around the write alone: the pattern generation and the CRC are
     * ours, not the card's, and folding them in would flatter a slow card. */
    const int64_t c0 = esp_timer_get_time();
    const size_t got = fwrite(block, 1, len, f);
    const int64_t c1 = esp_timer_get_time();
    if (got != len) {
      fclose(f);
      return STORAGE_BENCH_WRITE_FAILED;
    }
    const uint32_t us = (uint32_t)(c1 - c0);
    if (us > worst) worst = us;
    if (us < best) best = us;
    sum_us += us;
    if (samples_kept < BENCH_MAX_SAMPLES) samples[samples_kept++] = us;
  }

  /* flush, fsync and close are separate phases because they fail for different
   * reasons and a card that writes but will not fsync is a specific fault. */
  if (fflush(f) != 0) {
    fclose(f);
    return STORAGE_BENCH_FLUSH_FAILED;
  }
  if (fsync(fileno(f)) != 0) {
    fclose(f);
    return STORAGE_BENCH_FSYNC_FAILED;
  }
  /* The clock stops after fsync: bytes sitting in a FAT cache are not bytes on
   * a card, and a throughput figure that excluded the flush would be a
   * measurement of RAM. */
  const int64_t w1 = esp_timer_get_time();
  if (fclose(f) != 0) return STORAGE_BENCH_CLOSE_FAILED;

  p->write_ms = (uint32_t)((w1 - w0) / 1000);
  p->crc_written = kdp_crc32_final(crc);
  p->chunks = (bytes + chunk - 1) / chunk;
  p->worst_write_chunk_us = worst;
  p->best_write_chunk_us = best == UINT32_MAX ? 0 : best;
  p->mean_write_chunk_us = p->chunks ? (uint32_t)(sum_us / p->chunks) : 0;
  p->p95_write_chunk_us = percentile_us(samples, samples_kept, 95);

  /* ---- read back, from a fresh handle ---- */
  f = fopen(BENCH_PATH, "rb");
  if (f == NULL) return STORAGE_BENCH_OPEN_FAILED;

  uint32_t rcrc = kdp_crc32_begin();
  uint32_t read_total = 0;
  const int64_t r0 = esp_timer_get_time();
  for (;;) {
    const size_t got = fread(block, 1, chunk, f);
    if (got == 0) break;
    rcrc = kdp_crc32_update(rcrc, block, got);
    read_total += (uint32_t)got;
  }
  const int64_t r1 = esp_timer_get_time();
  const bool read_err = ferror(f) != 0;
  fclose(f);
  if (read_err) return STORAGE_BENCH_READ_FAILED;

  p->read_ms = (uint32_t)((r1 - r0) / 1000);
  p->crc_read = kdp_crc32_final(rcrc);
  p->crc_match = p->crc_written == p->crc_read;

  if (read_total != bytes) return STORAGE_BENCH_SHORT_READ;
  if (!p->crc_match) return STORAGE_BENCH_CRC_MISMATCH;

  /* Rates only after verification. A throughput number attached to data that
   * did not survive the round trip is worse than no number. */
  if (p->write_ms > 0) p->write_bytes_per_sec = (uint32_t)((uint64_t)bytes * 1000u / p->write_ms);
  if (p->read_ms > 0) p->read_bytes_per_sec = (uint32_t)((uint64_t)bytes * 1000u / p->read_ms);
  return STORAGE_BENCH_OK;
}

void storage_bench(uint32_t size_kb, uint32_t block_kb, uint32_t passes,
                   storage_bench_result_t *out) {
  memset(out, 0, sizeof *out);
  const int64_t t0 = esp_timer_get_time();

  if (s_card == NULL) {
    out->failed_phase = STORAGE_BENCH_NOT_MOUNTED;
    return;
  }

  if (size_kb == 0) size_kb = 1024;  /* 1 MiB: past any plausible write cache */
  if (block_kb == 0) block_kb = 32;  /* a plausible JPEG-ish write unit */
  if (passes == 0) passes = 1;
  if (size_kb < BENCH_SIZE_KB_MIN) size_kb = BENCH_SIZE_KB_MIN;
  if (size_kb > BENCH_SIZE_KB_MAX) size_kb = BENCH_SIZE_KB_MAX;
  if (block_kb < BENCH_BLOCK_KB_MIN) block_kb = BENCH_BLOCK_KB_MIN;
  if (block_kb > BENCH_BLOCK_KB_MAX) block_kb = BENCH_BLOCK_KB_MAX;
  if (passes > BENCH_PASSES_MAX) passes = BENCH_PASSES_MAX;
  out->passes = passes;

  const uint32_t chunk = block_kb * 1024u;
  uint8_t *block = malloc(chunk);
  /* The timing samples are CPU-only, so PSRAM (#244): 8 KB that a plain
   * malloc put in internal SRAM. `block` stays where it was - it is the write
   * source, and moving it would change what the bench measures. */
  uint32_t *samples =
      heap_caps_malloc(BENCH_MAX_SAMPLES * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (samples == NULL) samples = malloc(BENCH_MAX_SAMPLES * sizeof(uint32_t));
  if (block == NULL || samples == NULL) {
    free(block);
    free(samples);
    out->failed_phase = STORAGE_BENCH_OUT_OF_MEMORY;
    return;
  }

  mkdir(MOUNT "/KINO", 0775); /* may already exist */

  storage_bench_phase_t phase = STORAGE_BENCH_OK;

  /* The 64 KiB run first, matching STORAGE_SELF_TEST's size so the two
   * commands are comparable on the same card. */
  phase = bench_one(BENCH_SIZE_KB_MIN * 1024u, chunk, block, samples, &out->small);

  /* Then the sustained run, repeated. The worst block across ALL passes is
   * kept, because that single stall is what a four-frame burst trips over. */
  if (phase == STORAGE_BENCH_OK) {
    for (uint32_t i = 0; i < passes && phase == STORAGE_BENCH_OK; i++) {
      storage_bench_pass_t p;
      phase = bench_one(size_kb * 1024u, chunk, block, samples, &p);
      if (phase != STORAGE_BENCH_OK) break;
      if (i == 0) {
        out->sustained = p;
      } else {
        /* Aggregate across passes: slowest of the worsts, mean of the means,
         * and the slowest observed rate rather than the best - a benchmark
         * should report the number the product will actually meet. */
        if (p.worst_write_chunk_us > out->sustained.worst_write_chunk_us) {
          out->sustained.worst_write_chunk_us = p.worst_write_chunk_us;
        }
        if (p.best_write_chunk_us < out->sustained.best_write_chunk_us) {
          out->sustained.best_write_chunk_us = p.best_write_chunk_us;
        }
        if (p.p95_write_chunk_us > out->sustained.p95_write_chunk_us) {
          out->sustained.p95_write_chunk_us = p.p95_write_chunk_us;
        }
        /* Slowest wins, except that a zero cannot be beaten by anything.
         * bench_one leaves the rate at 0 when a pass measured under a
         * millisecond, and once a zero is in the accumulator no later pass can
         * ever replace it - the run then reports 0 KB/s for a card that was
         * merely fast. So a zero baseline is seeded by the first pass that
         * measured a rate at all, and only then does the minimum apply. */
        if (out->sustained.write_bytes_per_sec == 0 ||
            (p.write_bytes_per_sec != 0 &&
             p.write_bytes_per_sec < out->sustained.write_bytes_per_sec)) {
          out->sustained.write_bytes_per_sec = p.write_bytes_per_sec;
          out->sustained.write_ms = p.write_ms;
        }
        if (out->sustained.read_bytes_per_sec == 0 ||
            (p.read_bytes_per_sec != 0 &&
             p.read_bytes_per_sec < out->sustained.read_bytes_per_sec)) {
          out->sustained.read_bytes_per_sec = p.read_bytes_per_sec;
          out->sustained.read_ms = p.read_ms;
        }
        /* Pass i is the (i+1)th. Halving per pass weighted the last pass at
         * 1/2 and the first at 1/2^(n-1), which is not a mean. */
        out->sustained.mean_write_chunk_us =
            (uint32_t)(((uint64_t)out->sustained.mean_write_chunk_us * i + p.mean_write_chunk_us) /
                       (i + 1u));
      }
    }
  }

  free(block);
  free(samples);

  /* Cleanup always attempted, even on a failed run: a benchmark that leaves
   * megabytes behind after every failure fills the card it is measuring. */
  out->cleanup_ok = unlink(BENCH_PATH) == 0;
  if (phase == STORAGE_BENCH_OK && !out->cleanup_ok) phase = STORAGE_BENCH_CLEANUP_FAILED;

  out->failed_phase = phase;
  out->ok = phase == STORAGE_BENCH_OK;
  out->total_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);

  if (!out->ok) set_error(storage_bench_phase_str(phase));
  klog("SD", "bench %s (%s): %lu KB/s write, %lu KB/s read, worst block %lu us, %lu ms",
       out->ok ? "ok" : "FAIL", storage_bench_phase_str(phase),
       (unsigned long)(out->sustained.write_bytes_per_sec / 1024u),
       (unsigned long)(out->sustained.read_bytes_per_sec / 1024u),
       (unsigned long)out->sustained.worst_write_chunk_us, (unsigned long)out->total_ms);
}

/*
 * Persistent capture counter — ids are never reused after a reboot.
 *
 * Every NVS return is checked, and the reason is the failure mode: this
 * ignored all four of them and returned the untouched `count`, so a namespace
 * that would not open, or a partition with no free pages, gave 0 to every
 * capture and the whole card filled with folders called CAP_000000. Duplicate
 * ids are not a cosmetic fault - they are what the host sorts and de-duplicates
 * captures by.
 *
 * ESP_ERR_NVS_NOT_FOUND from the get is not a failure: it is the first capture
 * on a fresh device, and the count starts at 1.
 */
static bool next_capture_number(uint32_t *out) {
  nvs_handle_t nvs;
  uint32_t count = 0;
  if (nvs_open("kino", NVS_READWRITE, &nvs) != ESP_OK) return false;
  esp_err_t err = nvs_get_u32(nvs, "capture", &count);
  if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
    nvs_close(nvs);
    return false;
  }
  count++;
  err = nvs_set_u32(nvs, "capture", count);
  if (err == ESP_OK) err = nvs_commit(nvs);
  nvs_close(nvs);
  if (err != ESP_OK) return false;
  *out = count;
  return true;
}

esp_err_t storage_capture_open(storage_capture_t *c, const char *capture_uuid,
                               const char *id_prefix) {
  if (s_card == NULL) return ESP_ERR_NOT_FOUND;
  memset(c, 0, sizeof *c);
  c->open_cam = -1;

  const char *prefix = id_prefix != NULL ? id_prefix : "CAP";
  const char *uuid = capture_uuid != NULL ? capture_uuid : "000000";
  uint32_t seq = 0;
  if (next_capture_number(&seq)) {
    snprintf(c->id, sizeof c->id, "%s_%06lu", prefix, (unsigned long)seq);
  } else {
    /* NVS would not give a number, so the id comes from the capture UUID
     * instead: six hex digits of 122 random bits, which keeps ids unique on the
     * card when the sequence cannot. What is lost is the ordering, and the "x"
     * says so at a glance rather than leaving a mystery in a folder listing.
     * Ordering is recoverable from capturedAtMs in META.JSON; a colliding id
     * is not recoverable at all. */
    ESP_LOGE(TAG, "capture counter unavailable in NVS; id falls back to the UUID");
    klog("SD", "capture id from UUID: the NVS sequence is unreadable");
    snprintf(c->id, sizeof c->id, "%s_x%.6s", prefix, uuid);
  }
  snprintf(c->dir, sizeof c->dir, "%s/KINO/CAPTURES/%s", MOUNT, uuid);

  mkdir(MOUNT "/KINO", 0775);
  mkdir(MOUNT "/KINO/CAPTURES", 0775);
  if (mkdir(c->dir, 0775) != 0) {
    ESP_LOGE(TAG, "mkdir %s failed", c->dir);
    set_error("SD_WRITE_FAILED");
    return ESP_FAIL;
  }
  return ESP_OK;
}

esp_err_t storage_capture_frame_begin(storage_capture_t *c, int cam) {
  if (cam < 0 || cam >= STORAGE_CAPTURE_FRAMES) return ESP_ERR_INVALID_ARG;
  if (c->jpg != NULL) return ESP_ERR_INVALID_STATE;

  /* Kept on the capture, not on this stack: the path is what a failed write
   * needs in order to take the truncated file with it, and by then this
   * function has long returned. */
  snprintf(c->open_path, sizeof c->open_path, "%s/C%d.JPG", c->dir, cam + 1);
  c->jpg = fopen(c->open_path, "wb");
  if (c->jpg == NULL) {
    c->open_path[0] = '\0';
    set_error("SD_WRITE_FAILED");
    return ESP_FAIL;
  }
  c->open_cam = cam;
  return ESP_OK;
}

/** Forget the frame that was open, and delete its file if there is one. */
static void frame_discard(storage_capture_t *c) {
  if (c->open_path[0] != '\0') unlink(c->open_path);
  c->open_path[0] = '\0';
  c->open_cam = -1;
}

esp_err_t storage_capture_frame_abandon(storage_capture_t *c) {
  if (c->jpg == NULL) return ESP_ERR_INVALID_STATE;
  fclose(c->jpg);
  c->jpg = NULL;
  frame_discard(c);
  return ESP_OK;
}

esp_err_t storage_capture_frame_end(storage_capture_t *c) {
  if (c->jpg == NULL) return ESP_ERR_INVALID_STATE;
  /* fflush then fclose, and deliberately no fsync between them.
   *
   * esp_vfs_fat's close is f_close(), and FatFs f_close() begins with
   * f_sync(): the file's dirty sector, its directory entry, the FAT chain and
   * the CTRL_SYNC to the card all go out there regardless. An explicit
   * fsync() one line earlier is a second, identical f_sync — 10-30 ms of
   * serialised card time per frame, 40-120 ms across four.
   *
   * That time is not just slow. SDMMC DMA out of PSRAM does its cache
   * writeback in a critical section with interrupts off, while the other
   * cameras are still pushing bytes into a 128-byte UART RX FIFO with no flow
   * control — 96 bytes of slack (cam_link.c). A card transaction that buys
   * nothing is a chance to destroy another camera's in-flight frame.
   *
   * The guarantee is unchanged: when this returns ESP_OK the frame is on the
   * card, directory entry and all, exactly as it was with the extra fsync. */
  int failed = fflush(c->jpg) != 0;
  failed |= fclose(c->jpg) != 0;
  c->jpg = NULL;
  if (failed) {
    /* The file on the card is whatever fwrite managed, which is not a JPEG.
     * It leaves with the failure: the written bit stays clear, so META.JSON
     * will not list this frame, and a folder with an unlisted C<n>.JPG in it
     * is exactly the orphan the delete and sweep paths then have to argue
     * about. */
    set_error("SD_WRITE_FAILED");
    frame_discard(c);
    return ESP_FAIL;
  }
  if (c->open_cam >= 0) c->written |= (uint8_t)(1u << c->open_cam);
  c->open_cam = -1;
  c->open_path[0] = '\0';
  return ESP_OK;
}

esp_err_t storage_capture_begin(storage_capture_t *c, const char *capture_uuid) {
  esp_err_t err = storage_capture_open(c, capture_uuid, "TC");
  if (err != ESP_OK) return err;
  return storage_capture_frame_begin(c, 0);
}

esp_err_t storage_capture_append(storage_capture_t *c, const uint8_t *data, size_t len) {
  if (c->jpg == NULL) return ESP_ERR_INVALID_STATE;
  return fwrite(data, 1, len, c->jpg) == len ? ESP_OK : ESP_FAIL;
}

esp_err_t storage_capture_commit(storage_capture_t *c, const char *meta_json) {
  /* A multi-frame capture has already closed its frames one at a time; the
   * single-frame bench path still has one open here. Both arrive with the
   * bytes on the card, so committing is only ever about META.JSON.
   *
   * Every frame was committed by its own fclose() (see frame_end), so the one
   * fsync below is the last card sync a capture needs: after it returns
   * ESP_OK, all four JPEGs and the metadata survive a power cut. */
  if (c->jpg != NULL && storage_capture_frame_end(c) != ESP_OK) return ESP_FAIL;
  if (c->written == 0) return ESP_ERR_INVALID_STATE;

  /*
   * Written to META.TMP and renamed, not written in place. META.JSON is the
   * commit marker: everything that reads the card treats its presence as
   * "this photograph is finished", and several readers stat() it without
   * parsing. A power cut in the middle of a write in place left a truncated
   * META.JSON that passed that test. The rename is one directory-entry
   * update, so the marker either exists whole or not at all; a leftover
   * META.TMP is an interrupted commit. The boot sweep renames it to META.JSON
   * when it parses whole (meta_tmp_probe) and removes the folder when it
   * does not; storage_capture_delete() unlinks it by name.
   */
  char tmp[80], path[80];
  snprintf(tmp, sizeof tmp, "%s/META.TMP", c->dir);
  snprintf(path, sizeof path, "%s/META.JSON", c->dir);
  FILE *meta = fopen(tmp, "wb");
  if (meta == NULL) return ESP_FAIL;
  size_t len = strlen(meta_json);
  int failed = fwrite(meta_json, 1, len, meta) != len;
  failed |= fflush(meta) != 0;
  failed |= fsync(fileno(meta)) != 0;
  failed |= fclose(meta) != 0;
  if (failed) {
    /* The write itself failed: META.TMP is short or unsynced, and worthless. */
    set_error("SD_WRITE_FAILED");
    unlink(tmp);
    return ESP_FAIL;
  }
  unlink(path); /* a re-commit of the same folder; FAT rename will not replace */
  if (rename(tmp, path) != 0 && rename(tmp, path) != 0 && !storage_meta_tmp_restore(c->dir)) {
    /* A whole META.TMP is the only copy of the document now, so it is not
     * unlinked: if the caller's abort cannot remove the folder either, the
     * boot sweep still finds a photograph it can finish. */
    klog("SD", "META.JSON rename failed (errno %d); the document waits in META.TMP", errno);
    set_error("SD_WRITE_FAILED");
    return ESP_FAIL;
  }
  return ESP_OK;
}

void storage_capture_abort(storage_capture_t *c) {
  if (c->jpg != NULL) {
    fclose(c->jpg);
    c->jpg = NULL;
  }
  /* No separate name list here: the whole folder goes below, and one list of
   * a capture's files is the only way the two paths can agree. */
  c->open_cam = -1;
  c->open_path[0] = '\0';
  c->written = 0;
  storage_capture_delete(c->dir);
}

esp_err_t storage_file_crc32(const char *path, uint32_t *out_crc, uint32_t *out_bytes) {
  /* One buffer per call, not one static shared by every caller.
   *
   * This was `static uint8_t buf[SELFTEST_CHUNK]`, which is only safe while
   * exactly one task is ever inside this function: with a shared buffer, a
   * second caller's fread lands between the first's fread and its
   * kdp_crc32_update, and the first hashes the second's bytes. That reads as
   * an intermittent CRC mismatch on a card that kept every byte - a false
   * alarm that discards a good file, or worse, a false pass.
   *
   * The capture path no longer calls this at all; the read-back was removed
   * from the shutter on 2026-08-29. The remaining callers are the storage
   * self-test and kdp_server's bench read-back, which do not currently run
   * concurrently - so this is now defence against a future second caller
   * rather than a fix for a live race.
   *
   * Heap rather than stack because SELFTEST_CHUNK is 4 KB and the callers do
   * not have that to spare. PSRAM is fine: fread copies through FATFS's own
   * sector cache and the CRC loop reads sequentially. */
  uint8_t *buf = heap_caps_malloc(SELFTEST_CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buf == NULL) buf = malloc(SELFTEST_CHUNK);
  if (buf == NULL) return ESP_ERR_NO_MEM;
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    free(buf);
    return ESP_ERR_NOT_FOUND;
  }
  uint32_t state = kdp_crc32_begin();
  uint32_t total = 0;
  size_t n;
  while ((n = fread(buf, 1, SELFTEST_CHUNK, f)) > 0) {
    state = kdp_crc32_update(state, buf, n);
    total += (uint32_t)n;
  }
  int err = ferror(f);
  fclose(f);
  free(buf);
  if (err) return ESP_FAIL;
  *out_crc = kdp_crc32_final(state);
  if (out_bytes != NULL) *out_bytes = total;
  return ESP_OK;
}

/* ------------------------------------------------------------------ */
/* Pre-capture space reservation                                       */
/* ------------------------------------------------------------------ */


uint64_t storage_capture_reserve_bytes(int frames, uint32_t width, uint32_t height) {
  return pure_capture_reserve_bytes(frames, width, height);
}
bool storage_capture_space_ok(int frames, uint32_t width, uint32_t height, uint64_t *need,
                              uint64_t *avail) {
  const uint64_t want = storage_capture_reserve_bytes(frames, width, height);
  if (need != NULL) *need = want;

  const uint32_t gen = info_gen();
  uint64_t total = 0, free_bytes = 0;
  if (s_card == NULL || esp_vfs_fat_info(MOUNT, &total, &free_bytes) != ESP_OK) {
    if (avail != NULL) *avail = 0;
    return false;
  }
  info_store(total, free_bytes, gen);
  if (avail != NULL) *avail = free_bytes;
  return free_bytes >= want;
}

/* ------------------------------------------------------------------ */
/* Interrupted-capture recovery                                        */
/* ------------------------------------------------------------------ */

bool storage_is_capture_dirname(const char *name) { return pure_is_capture_dirname(name); }
/* Bounded so one bad card cannot stall a boot or escalate into a mass
 * deletion. A card with more orphans than this has a bigger problem than the
 * sweep can fix, and the remainder is reported rather than removed. */
#define SWEEP_MAX_DIRS 512
#define SWEEP_MAX_REMOVALS 32

/*
 * The sweep's wall-clock budget, and why it needs one.
 *
 * This runs on the main task before usb_link_init(), so every millisecond it
 * spends is a millisecond the board answers no host and shows no UI. The work
 * is one stat() per capture directory across FatFs and SDMMC, and it was
 * measured at boot on a card holding 520 captures: SWEEP_MAX_DIRS of them, at
 * tens of milliseconds each on a slow card, is the recorded 60 s boot.
 *
 * 800 ms, and the rest is left for the next boot. An orphan is not urgent -
 * it costs a few hundred kilobytes and nothing reads it - while a camera that
 * appears dead after power-on is the fault everyone reports. It was 3 s, all of
 * it dark glass before the first frame (#245, FW-39); main.c logs what a boot
 * spent here as "orphan sweep N ms".
 *
 * The remainder is picked up on the next boot because a persisted cursor says
 * where this pass stopped (sweep_cursor_load below). It used to say instead
 * that "the completed ones are skipped after one stat() each, so successive
 * boots reach further in" - which was wrong in the way that matters: one
 * stat() each is precisely what the budget is spent on, so with no cursor
 * every boot re-walked the same leading directories and nothing past that
 * horizon was ever examined at all.
 */
#define SWEEP_BUDGET_MS 800

/* ------------------------------------------------------------------ */
/* Local media count                                                   */
/* ------------------------------------------------------------------ */

/* A capture folder came or went. What that changes here is the free space;
 * the count of photographs is the gallery's (gallery_media_count). */
void storage_media_count_invalidate(void) { info_mark_stale(); }

/**
 * How many capture directories the last sweep got through, kept across boots.
 *
 * Without this the budget above bought nothing. The comment on
 * SWEEP_BUDGET_MS claimed "successive boots reach further in" because the
 * completed ones are skipped after one stat() each - but one stat() each is
 * exactly what the budget is spent on, so every boot re-examined the same
 * leading directories and nothing past that horizon was ever looked at. On a
 * card holding 1,540 captures the sweep saw the first few hundred, for ever.
 * Orphans past the horizon were permanent.
 *
 * The same shape as rq_scan_skip() in roll_queue.c, which fixed this for the
 * upload scan and was not carried over: skip what the last pass counted,
 * work, then record where we stopped - and reset to the top when the pass
 * reaches the end, so the next boot starts a fresh cycle.
 *
 * readdir() order is FatFs directory order, which is stable for a directory
 * nothing is adding to. A capture written between two boots can shift an
 * entry across the cursor and be skipped for one cycle; it is picked up on
 * the next, and an orphan is not urgent. Losing a boot's worth of sweeping is
 * the cost of not stat()ing 1,540 directories at every power-on.
 */
static uint32_t sweep_cursor_load(void) {
  nvs_handle_t nvs;
  uint32_t at = 0;
  if (nvs_open("kino", NVS_READONLY, &nvs) != ESP_OK) return 0;
  if (nvs_get_u32(nvs, "sweepat", &at) != ESP_OK) at = 0;
  nvs_close(nvs);
  return at;
}

static void sweep_cursor_store(uint32_t at) {
  nvs_handle_t nvs;
  if (nvs_open("kino", NVS_READWRITE, &nvs) != ESP_OK) return;
  if (nvs_set_u32(nvs, "sweepat", at) == ESP_OK) nvs_commit(nvs);
  nvs_close(nvs);
}

/* What META.TMP in `dir` is. WHOLE parses as a JSON object; TORN was read in
 * full and does not, which is an interrupted write. Anything that could not
 * be opened, read or allocated for is UNKNOWN, never TORN: the sweep deletes
 * on TORN. 4 KB is the cap every META.JSON reader on this card uses. */
static pure_meta_tmp_t meta_tmp_probe(const char *dir) {
  char tmp[80];
  snprintf(tmp, sizeof tmp, "%s/META.TMP", dir);
  errno = 0;
  FILE *f = fopen(tmp, "rb");
  if (f == NULL) return errno == ENOENT ? PURE_META_TMP_ABSENT : PURE_META_TMP_UNKNOWN;
  /* PSRAM: a plain malloc of 4 KB lands in internal SRAM here
   * (SPIRAM_MALLOC_ALWAYSINTERNAL 16384), the pool that runs short. */
  char *buf = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (buf == NULL) buf = malloc(4096);
  if (buf == NULL) {
    fclose(f);
    return PURE_META_TMP_UNKNOWN;
  }
  const size_t n = fread(buf, 1, 4096, f);
  const bool read_failed = ferror(f) != 0;
  fclose(f);
  if (read_failed) {
    free(buf);
    return PURE_META_TMP_UNKNOWN;
  }
  const bool sized = n > 0 && n < 4096;
  cJSON *doc = sized ? cJSON_ParseWithLength(buf, n) : NULL;
  free(buf);
  const bool whole = cJSON_IsObject(doc);
  cJSON_Delete(doc);
  if (whole) return PURE_META_TMP_WHOLE;
  /* cJSON says NULL for no memory as well as for bad JSON. A 4 KB document
   * parses in a few kilobytes of nodes; with less than 32 KB free the
   * failure proves nothing about the file. */
  if (sized && heap_caps_get_free_size(MALLOC_CAP_DEFAULT) < 32 * 1024) {
    return PURE_META_TMP_UNKNOWN;
  }
  return PURE_META_TMP_TORN;
}

static bool meta_tmp_rename(const char *dir) {
  char tmp[80], path[80];
  snprintf(tmp, sizeof tmp, "%s/META.TMP", dir);
  snprintf(path, sizeof path, "%s/META.JSON", dir);
  return rename(tmp, path) == 0;
}

bool storage_meta_tmp_restore(const char *dir) {
  if (dir == NULL) return false;
  return meta_tmp_probe(dir) == PURE_META_TMP_WHOLE && meta_tmp_rename(dir);
}

void storage_sweep_orphans(storage_sweep_t *out) {
  storage_sweep_t s = {0};
  if (out != NULL) *out = s;
  if (s_card == NULL) return;

  DIR *d = opendir(MOUNT "/KINO/CAPTURES");
  if (d == NULL) return; /* no captures directory yet is not a fault */

  const int64_t deadline = esp_timer_get_time() + (int64_t)SWEEP_BUDGET_MS * 1000;
  const uint32_t skip_to = sweep_cursor_load();
  uint32_t seen = 0;
  int looked_at = 0;
  bool halted = false; /* a folder could not be read: no more deletes this boot */
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    if (e->d_name[0] == '.') continue;
    if (!storage_is_capture_dirname(e->d_name)) continue;
    /* Where the last boot stopped. Counted but not stat()ed - the whole point
     * is that a directory the previous pass already answered for costs
     * nothing this time. */
    if (seen++ < skip_to) continue;
    /* Both bounds counted, not just hit: a sweep that stopped early used to
     * look exactly like a sweep that found nothing more, so the one card that
     * needed attention was the one the log said least about. */
    if (halted || looked_at >= SWEEP_MAX_DIRS || esp_timer_get_time() >= deadline) {
      s.skipped++;
      continue;
    }
    looked_at++;
    s.scanned++;

    /* Copy into a bounded buffer before building paths. storage_is_capture_dirname
     * has already proved this is exactly 36 characters, but d_name is declared
     * as up to NAME_MAX and the compiler reasons from the declaration - so the
     * bound has to be visible in the types, not just true. */
    char name[37];
    memcpy(name, e->d_name, 36);
    name[36] = '\0';

    char dir[64];
    snprintf(dir, sizeof dir, "%s/KINO/CAPTURES/%s", MOUNT, name);

    char meta[80];
    snprintf(meta, sizeof meta, "%s/KINO/CAPTURES/%s/META.JSON", MOUNT, name);
    struct stat st;
    /* Only ENOENT proves a document is not there. A stat that failed on EIO,
     * an fopen that failed, a read cut short or no memory to parse with used
     * to read as "no META" and the photograph was deleted for it. */
    errno = 0;
    const bool have_meta = stat(meta, &st) == 0;
    const pure_file_state_t meta_is = pure_file_state(have_meta, errno);
    const pure_meta_tmp_t tmp_is =
        meta_is == PURE_FILE_ABSENT ? meta_tmp_probe(dir) : PURE_META_TMP_UNKNOWN;
    pure_sweep_act_t act = pure_sweep_decide(meta_is, tmp_is);
    /* A whole META.TMP is a finished document that lost its rename: a commit
     * fsyncs it before the unlink, and a META.JSON rewrite (favourite, pivot)
     * writes it whole first. Put it in place rather than delete a photograph
     * for a power cut between two directory updates. A rename that fails
     * leaves the whole document where the next boot finds it. */
    if (act == PURE_SWEEP_RESTORE && !meta_tmp_rename(dir)) act = PURE_SWEEP_STOP;
    if (act == PURE_SWEEP_KEEP) {
      s.complete++;
      continue; /* a real capture; never touched */
    }
    if (act == PURE_SWEEP_RESTORE) {
      s.complete++;
      klog("SD", "capture %.8s: META.JSON restored from META.TMP", name);
      continue;
    }
    if (act == PURE_SWEEP_STOP) {
      /* The card or the heap is not answering straight. The folder stays,
       * nothing after it is examined, and the cursor moves past it so the
       * next boot carries on behind it. */
      s.unread++;
      halted = true;
      ESP_LOGW(TAG, "capture %s could not be read (errno %d); sweep stopped", name, errno);
      klog("SD", "capture %.8s unreadable (errno %d): kept, sweep stopped for this boot", name,
           errno);
      continue;
    }

    if (s.removed >= SWEEP_MAX_REMOVALS) {
      s.preserved++;
      continue;
    }

    /* storage_capture_delete unlinks only the names in STORAGE_CAPTURE_FILES
     * and STORAGE_CAPTURE_INTERNAL_FILES and then rmdir()s, which fails on a
     * directory holding anything else. So this either takes an orphan that is
     * entirely ours, or leaves it intact. Since 0.4.14 the upload record is in
     * the second list, so the husks left by a delete of a queued capture are
     * finally swept here instead of being preserved for ever. */
    storage_capture_delete(dir);
    if (stat(dir, &st) == 0) {
      s.preserved++;
      ESP_LOGW(TAG, "orphan %s holds unexpected files; kept for inspection", name);
      klog("SD", "orphan capture kept (unexpected contents): %.8s", name);
    } else {
      s.removed++;
      ESP_LOGI(TAG, "removed interrupted capture %s", name);
      klog("SD", "removed interrupted capture %.8s", name);
    }
  }
  closedir(d);

  /* Where to start next time. Reaching the end closes the cycle and goes back
   * to the top; stopping early records the position so the next boot begins
   * there instead of re-walking what this one already answered for. */
  /* Less what this pass removed: those folders are gone from the listing, so
   * everything behind them moved up by that many, and a cursor that did not
   * move with them skipped that many unexamined folders next boot. */
  sweep_cursor_store(s.skipped > 0 ? skip_to + (uint32_t)(s.scanned - s.removed) : 0u);

  if (s.scanned > 0) {
    ESP_LOGI(TAG, "capture sweep: %d scanned, %d complete, %d removed, %d preserved, %d left",
             s.scanned, s.complete, s.removed, s.preserved, s.skipped);
  }
  if (s.removed > 0 || s.preserved > 0) {
    klog("SD", "capture sweep: %d removed, %d preserved of %d", s.removed, s.preserved,
         s.scanned);
  }
  if (s.skipped > 0) {
    /* Its own line, and in the ring as well as the console: this is the state
     * where the card holds more than one boot can look at, and it is invisible
     * from the counts above. Nothing is wrong with the captures - the next boot
     * carries on from here. */
    ESP_LOGW(TAG, "capture sweep stopped early: %d directories not examined (%d ms budget, "
                  "%d dir cap)", s.skipped, SWEEP_BUDGET_MS, SWEEP_MAX_DIRS);
    klog("SD", "capture sweep left %d dirs for the next boot", s.skipped);
  }
  if (out != NULL) *out = s;
}

/*
 * Every file a capture directory can hold, in one place.
 *
 * This used to be five names built inline here - C1..C4 and META.JSON - while
 * capture_fire() wrote THUMB.JPG on every success. So the rmdir below always
 * refused the still-occupied directory, the delete silently did nothing, and
 * the capture reappeared on the next gallery scan. Five names against six
 * files is the kind of drift a list beats a loop at, which is why kdp_server's
 * media allow-list reads this same array rather than keeping its own.
 */
const char *const STORAGE_CAPTURE_FILES[STORAGE_CAPTURE_FILE_COUNT] = {
    "C1.JPG", "C2.JPG", "C3.JPG", "C4.JPG", "META.JSON", "THUMB.JPG", "META.TMP",
};

/*
 * The upload record and its temp file, the seventh and eighth things a capture
 * folder can hold.
 *
 * Missing from the delete path until 0.4.14, and the failure is the one the
 * comment above already describes happening with THUMB.JPG: a capture that had
 * been queued for a Roll kept UPLOAD.JSON, the rmdir below refused the folder,
 * and the husk stayed on the card for ever. Measured on the bench card
 * (KD4-D121BC, 2026-08-31): 275 photographs deleted over KDP freed their
 * JPEGs but left 275 folders, and MEDIA_LIST - which counts directories - went
 * on reporting 529 captures on a card holding 254. The orphan sweep logs
 * "orphan capture kept (unexpected contents)" for each one, which is this bug
 * naming itself once per boot.
 *
 * Deleting the record with the photograph is also the right answer on its own
 * terms: the file it would upload no longer exists, and rq_reconcile_action
 * already ignores a folder with no META.JSON.
 */
const char *const STORAGE_CAPTURE_INTERNAL_FILES[STORAGE_CAPTURE_INTERNAL_FILE_COUNT] = {
    UPLOAD_STORE_RECORD,
    UPLOAD_STORE_TEMP,
};

void storage_capture_delete(const char *dir) {
  char path[80];
  for (int i = 0; i < STORAGE_CAPTURE_FILE_COUNT; i++) {
    snprintf(path, sizeof path, "%s/%s", dir, STORAGE_CAPTURE_FILES[i]);
    unlink(path);
  }
  for (int i = 0; i < STORAGE_CAPTURE_INTERNAL_FILE_COUNT; i++) {
    snprintf(path, sizeof path, "%s/%s", dir, STORAGE_CAPTURE_INTERNAL_FILES[i]);
    unlink(path);
  }
  /* rmdir only removes an empty directory, so anything unexpected left in the
   * folder keeps the folder - deleting a capture must never take a file this
   * firmware did not put there. */
  rmdir(dir);
}
