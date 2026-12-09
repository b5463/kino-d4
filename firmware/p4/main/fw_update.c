#include "fw_update.h"

#include <string.h>

#include "cam_link.h"
#include "capture.h"
#include "display.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_private/system_internal.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "gfx.h"
#include "klog.h"
#include "maint.h"
#include "mbedtls/sha256.h"
#include "node_link/node_link.h"
#include "power.h"
#include "pure.h"
#include "viewfinder.h"

static const char *TAG_P4 = "FW";

/* The image size the contract allows; both OTA slots are 3 MB, checked
 * against the real slot at BEGIN as well. */
#define FW_MAX_IMAGE (4u * 1024u * 1024u)
/* What FW_BEGIN advertises to the host. The KDP payload cap is 16 KB and the
 * chunk carries an 8-byte header; 8 KB is what Studio's updater clamps to. */
#define FW_HOST_CHUNK 8192u
/* A node that does not answer HELLO this long after FW_END gets the camera
 * bank cycled, which is what makes its bootloader roll back an image that
 * never reached a healthy state. After the second wait it is an error. */
#define FW_NODE_BACK_MS 40000
#define FW_NODE_GIVEUP_MS 95000
/* The reply to FW_END has to leave the device before the device restarts. */
#define FW_P4_RESTART_DELAY_US 800000

typedef struct {
  const char *state;
  char error[80];
  char pending_version[24];
  int64_t end_us;     /* when FW_END finished, for the node watch */
  bool bank_cycled;   /* the one power cycle a lost node is allowed */
} target_t;

static struct {
  SemaphoreHandle_t lock;
  bool open;
  fw_target_t target;
  uint32_t id;
  uint32_t size;
  uint32_t received;
  int64_t last_us; /* BEGIN or the last chunk taken, for fw_update_poll() */
  uint8_t want[32];
  char version[24];
  mbedtls_sha256_context sha;
  /* P4 only */
  esp_ota_handle_t handle;
  const esp_partition_t *part;
  esp_timer_handle_t restart;
  /* Node only: the viewfinder is held for the whole session (below). */
  bool vf_held;
} s;

static target_t s_t[FW_T_COUNT];
/* A verified P4 image is in the boot slot and the restart is on its way.
 * fw_update_busy() reports it until the reset, so no capture starts in the
 * 800 ms the FW_END reply is given to leave. */
static volatile bool s_rebooting;
static uint32_t s_next_id = 100;

static const char *const NAMES[FW_T_COUNT] = {"p4", "cam1", "cam2", "cam3", "cam4"};

static void ensure_lock(void) {
  if (s.lock == NULL) {
    s.lock = xSemaphoreCreateMutex();
    for (int i = 0; i < FW_T_COUNT; i++) {
      if (s_t[i].state == NULL) s_t[i].state = "idle";
    }
  }
}

bool fw_update_target_parse(const char *str, fw_target_t *out) {
  if (str == NULL || out == NULL) return false;
  for (int i = 0; i < FW_T_COUNT; i++) {
    if (strcmp(str, NAMES[i]) == 0) {
      *out = (fw_target_t)i;
      return true;
    }
  }
  return false;
}

const char *fw_update_target_name(fw_target_t t) {
  return (t >= 0 && t < FW_T_COUNT) ? NAMES[t] : "?";
}

static void refuse(fw_refusal_t *why, const char *code, const char *message) {
  if (why == NULL) return;
  why->code = code;
  why->message = message;
}

static void set_error(fw_target_t t, const char *message) {
  s_t[t].state = "error";
  strlcpy(s_t[t].error, message, sizeof s_t[t].error);
  klog(TAG_P4, "%s update failed: %s", NAMES[t], message);
}

static bool hex_to_bytes(const char *hex, uint8_t *out, size_t n) {
  if (hex == NULL || strlen(hex) != n * 2) return false;
  for (size_t i = 0; i < n; i++) {
    unsigned v = 0;
    for (int k = 0; k < 2; k++) {
      const char c = hex[i * 2 + k];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
      else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
      else return false;
    }
    out[i] = (uint8_t)v;
  }
  return true;
}

/* Give the cameras back to the viewfinder, once, if a node session took
 * them. Caller holds the lock. */
static void vf_give_back(void) {
  if (!s.vf_held) return;
  s.vf_held = false;
  viewfinder_release();
}

/* Close the session without applying anything. Caller holds the lock. */
static void drop_session(void) {
  if (!s.open) return;
  if (s.target == FW_T_P4) {
    esp_ota_abort(s.handle);
  } else {
    camlink_fw_abort_ch((int)s.target - 1);
  }
  mbedtls_sha256_free(&s.sha);
  s.open = false;
  vf_give_back();
}

/*
 * The camera bank may be dark: power.c cuts the rail after
 * body.camIdleTimeoutS of idle, and a capture wakes it through
 * cams_powered() while an update did not - FW_BEGIN to a node on a dark
 * bank came back CAM_UNREACHABLE every time the body had sat for five
 * minutes, and worked every time it had just restarted (2026-12-01, a
 * whole afternoon of it). Wake the bank the same way and wait for the
 * sweep's ladder to bring the node back, bounded.
 */
static bool node_awake(int cam, uint32_t wait_ms) {
  power_state_t p;
  power_get(&p);
  if (!p.cam_bank_on) {
    klog(TAG_P4, "waking the camera bank for the update");
    power_activity();
  }
  const int64_t t0 = esp_timer_get_time();
  for (;;) {
    camlink_info_t info;
    camlink_get_info_ch(cam, &info);
    power_get(&p);
    if (info.online && p.cam_bank_on) return true;
    /* Ask the channel itself: the sweep searches a silent socket only every
     * fifth pass, which left a node booted at 1 s unfound for 11 (0.4.69
     * bench). It listens at the default rate after a dark bank; lift it. */
    if (p.cam_bank_on && camlink_hello_ch_timeout(cam, 300) == ESP_OK) {
      const uint32_t want = camlink_wanted_baud();
      if (camlink_baud_ch(cam) != want) (void)camlink_set_baud_ch(cam, want);
      return true;
    }
    if ((esp_timer_get_time() - t0) / 1000 >= (int64_t)wait_ms) return false;
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

esp_err_t fw_update_begin(fw_target_t t, uint32_t size, const char *sha256_hex,
                          const char *version, uint32_t *session_id, uint32_t *chunk_size,
                          fw_refusal_t *why) {
  ensure_lock();
  if (t < 0 || t >= FW_T_COUNT) {
    refuse(why, "INVALID_ARGUMENT", "target must be p4 or cam1..cam4");
    return ESP_ERR_INVALID_ARG;
  }
  uint8_t want[32];
  if (!hex_to_bytes(sha256_hex, want, sizeof want)) {
    refuse(why, "INVALID_ARGUMENT", "sha256 must be 64 hex characters");
    return ESP_ERR_INVALID_ARG;
  }
  if (size == 0 || size > FW_MAX_IMAGE) {
    refuse(why, "BAD_SIZE", "Image size must be 1 byte to 4 MB");
    return ESP_ERR_INVALID_SIZE;
  }
  xSemaphoreTake(s.lock, portMAX_DELAY);
  if (s.open || s_rebooting) {
    xSemaphoreGive(s.lock);
    refuse(why, "BUSY", "An update session is already open");
    return ESP_ERR_INVALID_STATE;
  }
  /* In maintenance the capture lock is maintenance's own (maint.c), and no
   * capture can be running behind it. */
  if (!maint_active() && capture_busy()) {
    xSemaphoreGive(s.lock);
    refuse(why, "INVALID_STATE", "A capture is running");
    return ESP_ERR_INVALID_STATE;
  }

  esp_err_t err = ESP_OK;
  if (t == FW_T_P4) {
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    if (next == NULL) {
      xSemaphoreGive(s.lock);
      refuse(why, "HARDWARE_ERROR", "No OTA slot to write: single-app partition table");
      return ESP_ERR_NOT_SUPPORTED;
    }
    if (size > next->size) {
      xSemaphoreGive(s.lock);
      refuse(why, "BAD_SIZE", "Image is larger than the OTA slot");
      return ESP_ERR_INVALID_SIZE;
    }
    /* The slot is erased as the chunks arrive (OTA_WITH_SEQUENTIAL_WRITES),
     * not here: erasing 3 MB up front held the KDP task for seconds, past
     * the host's 8 s BEGIN timeout once, and on 2026-12-01 the P4 never
     * answered again until a reset over the serial lines. Each chunk now
     * pays its own 64 KB erase inside its own write. */
    err = esp_ota_begin(next, OTA_WITH_SEQUENTIAL_WRITES, &s.handle);
    if (err != ESP_OK) {
      xSemaphoreGive(s.lock);
      klog(TAG_P4, "esp_ota_begin: %s", esp_err_to_name(err));
      refuse(why, "FLASH_WRITE", "Could not open the OTA slot");
      return err;
    }
    s.part = next;
  } else {
    char code[24] = "";
    uint32_t node_chunk = 0;
    /*
     * The viewfinder off the nodes first, and for the whole session.
     *
     * A node holds one frame between the finder's CAPTURE and its RELEASE,
     * and answers FW_BEGIN with BUSY while it does. With the finder pumping
     * at 8 fps that was most of the time: on the first stacked bench
     * (2026-12-01) two of four nodes refused the first knock and later all
     * four refused five tries each. viewfinder_hold() stops the pump and
     * waits for the one in flight, so the node has released its frame by
     * the time BEGIN reaches it; keeping it held until the session closes
     * keeps a preview CAPTURE from landing on a node mid-flash. Given back
     * in drop_session() and after FW_END, which are the only exits.
     */
    if (!node_awake((int)t - 1, 8000)) {
      xSemaphoreGive(s.lock);
      static char dark[72];
      snprintf(dark, sizeof dark, "%s did not answer in 8 s after the camera bank was woken", NAMES[t]);
      refuse(why, "CAM_UNREACHABLE", dark);
      return ESP_ERR_TIMEOUT;
    }
    (void)viewfinder_hold(1500);
    s.vf_held = true;
    err = camlink_fw_begin_ch((int)t - 1, size, sha256_hex, version != NULL ? version : "",
                              &node_chunk, code, sizeof code);
    if (err != ESP_OK) {
      vf_give_back();
      xSemaphoreGive(s.lock);
      if (err == ESP_ERR_INVALID_RESPONSE && code[0] != '\0') {
        /* The node's own reason, in its own words: BAD_SIZE, FLASH_WRITE,
         * HARDWARE_ERROR for a node still on a single-app table. */
        static char msg[64];
        snprintf(msg, sizeof msg, "%s refused the update: %s", NAMES[t], code);
        refuse(why, strcmp(code, "HARDWARE_ERROR") == 0 ? "HARDWARE_ERROR" : "FLASH_WRITE", msg);
      } else {
        refuse(why, "CAM_UNREACHABLE", "The camera node did not answer");
      }
      return err;
    }
  }

  s.open = true;
  s.target = t;
  s.id = s_next_id++;
  s.size = size;
  s.received = 0;
  s.last_us = esp_timer_get_time();
  memcpy(s.want, want, sizeof want);
  strlcpy(s.version, version != NULL ? version : "", sizeof s.version);
  mbedtls_sha256_init(&s.sha);
  mbedtls_sha256_starts(&s.sha, 0);
  s_t[t].state = "receiving";
  s_t[t].error[0] = '\0';
  s_t[t].bank_cycled = false;
  strlcpy(s_t[t].pending_version, s.version, sizeof s_t[t].pending_version);
  xSemaphoreGive(s.lock);

  klog(TAG_P4, "%s update begins: %lu B, version %s, session %lu", NAMES[t], (unsigned long)size,
       s.version[0] ? s.version : "?", (unsigned long)s.id);
  if (session_id != NULL) *session_id = s.id;
  if (chunk_size != NULL) *chunk_size = FW_HOST_CHUNK;
  return ESP_OK;
}

esp_err_t fw_update_chunk(uint32_t session_id, uint32_t offset, const uint8_t *data, size_t len,
                          fw_refusal_t *why) {
  ensure_lock();
  xSemaphoreTake(s.lock, portMAX_DELAY);
  if (!s.open) {
    xSemaphoreGive(s.lock);
    refuse(why, "NO_SESSION", "No update session is open");
    return ESP_ERR_INVALID_STATE;
  }
  if (session_id != s.id) {
    xSemaphoreGive(s.lock);
    refuse(why, "BAD_SESSION", "That session is not the open one");
    return ESP_ERR_INVALID_ARG;
  }
  if (offset != s.received) {
    xSemaphoreGive(s.lock);
    refuse(why, "BAD_OFFSET", "Chunks must arrive in order");
    return ESP_ERR_INVALID_ARG;
  }
  if (len == 0 || s.received + len > s.size) {
    xSemaphoreGive(s.lock);
    refuse(why, "BAD_SIZE", "Chunk runs past the image size named at BEGIN");
    return ESP_ERR_INVALID_SIZE;
  }

  esp_err_t err = ESP_OK;
  if (s.target == FW_T_P4) {
    err = esp_ota_write(s.handle, data, len);
    if (err != ESP_OK) {
      klog(TAG_P4, "esp_ota_write at %lu: %s", (unsigned long)offset, esp_err_to_name(err));
      set_error(s.target, "Flash write failed");
      drop_session();
      xSemaphoreGive(s.lock);
      refuse(why, "FLASH_WRITE", "Flash write failed");
      return err;
    }
  } else {
    /* The node link carries smaller frames than the host link: a host chunk
     * is several node chunks, each acknowledged. */
    for (size_t at = 0; at < len; at += NL_FW_CHUNK_MAX) {
      const size_t n = len - at < NL_FW_CHUNK_MAX ? len - at : NL_FW_CHUNK_MAX;
      char code[24] = "";
      err = camlink_fw_chunk_ch((int)s.target - 1, offset + (uint32_t)at, data + at, n, code,
                                sizeof code);
      /* A timeout is usually a lost ACK. The node acknowledges the same chunk
       * sent again without writing it twice (node_fw.c), so one resend at the
       * same offset; a refusal is final. One only: the host allows 8 s a
       * chunk and each try can take 4. */
      if (err == ESP_ERR_TIMEOUT) {
        klog(TAG_P4, "cam%d fw chunk at %lu timed out; sending it again", (int)s.target,
             (unsigned long)(offset + (uint32_t)at));
        code[0] = '\0';
        err = camlink_fw_chunk_ch((int)s.target - 1, offset + (uint32_t)at, data + at, n, code,
                                  sizeof code);
      }
      if (err != ESP_OK) {
        set_error(s.target, code[0] ? code : "The camera node stopped answering");
        drop_session();
        xSemaphoreGive(s.lock);
        refuse(why, code[0] ? "FLASH_WRITE" : "CAM_UNREACHABLE",
               code[0] ? "The camera node refused a chunk" : "The camera node did not answer");
        return err;
      }
    }
  }
  mbedtls_sha256_update(&s.sha, data, len);
  s.received += (uint32_t)len;
  s.last_us = esp_timer_get_time();
  xSemaphoreGive(s.lock);
  return ESP_OK;
}

/*
 * The restart after a verified P4 update, in two stages.
 *
 * The orderly esp_restart() runs every registered shutdown handler, the
 * radio's among them, and on 2026-12-01 one verified update was followed by
 * no restart at all: the unit sat at the old image with its uptime running
 * (859 s at the next look) and the host reading the old version back as if
 * nothing had happened. A restart that never comes is worse than a rough
 * one, so a second timer forces the reset if the first is still alive 3 s
 * later. The orderly restart runs on its own task rather than in the timer
 * task, so a handler that hangs cannot also hang the timer that backs it.
 */
static void restart_task(void *arg) {
  (void)arg;
  klog(TAG_P4, "restarting into the new image");
  esp_restart();
  vTaskDelete(NULL);
}

static void restart_force_cb(void *arg) {
  (void)arg;
  klog(TAG_P4, "the orderly restart did not come; forcing the reset");
  esp_restart_noos();
}

static void restart_cb(void *arg) {
  (void)arg;
  static esp_timer_handle_t force;
  if (force == NULL) {
    const esp_timer_create_args_t args = {.callback = restart_force_cb, .name = "fw-force"};
    esp_timer_create(&args, &force);
  }
  if (force != NULL) esp_timer_start_once(force, 3000000);
  if (xTaskCreate(restart_task, "fw-restart", 4096, NULL, configMAX_PRIORITIES - 2, NULL) != pdPASS) {
    esp_restart();
  }
}

esp_err_t fw_update_end(bool *verified, fw_refusal_t *why) {
  ensure_lock();
  if (verified != NULL) *verified = false;
  xSemaphoreTake(s.lock, portMAX_DELAY);
  if (!s.open) {
    xSemaphoreGive(s.lock);
    refuse(why, "NO_SESSION", "No update session is open");
    return ESP_ERR_INVALID_STATE;
  }
  const fw_target_t t = s.target;
  if (s.received < s.size) {
    static char msg[72];
    snprintf(msg, sizeof msg, "Only %lu of %lu bytes arrived", (unsigned long)s.received,
             (unsigned long)s.size);
    set_error(t, msg);
    drop_session();
    xSemaphoreGive(s.lock);
    refuse(why, "SHORT_IMAGE", msg);
    return ESP_ERR_INVALID_SIZE;
  }

  s_t[t].state = "verifying";
  uint8_t got[32];
  mbedtls_sha256_finish(&s.sha, got);
  if (memcmp(got, s.want, sizeof got) != 0) {
    set_error(t, "SHA-256 of the received image does not match");
    drop_session();
    xSemaphoreGive(s.lock);
    refuse(why, "CHECKSUM_FAILED", "SHA-256 of the received image does not match");
    return ESP_ERR_INVALID_CRC;
  }

  if (t == FW_T_P4) {
    /* esp_ota_end validates the image header and, with secure boot off, the
     * app's own checksum. A rejected image never becomes the boot slot. */
    esp_err_t err = esp_ota_end(s.handle);
    mbedtls_sha256_free(&s.sha);
    /* Before the session closes, so busy never reads false in between. */
    s_rebooting = err == ESP_OK;
    s.open = false;
    if (err != ESP_OK) {
      set_error(t, err == ESP_ERR_OTA_VALIDATE_FAILED ? "Image failed validation"
                                                       : "Could not finish the OTA write");
      xSemaphoreGive(s.lock);
      refuse(why, err == ESP_ERR_OTA_VALIDATE_FAILED ? "CHECKSUM_FAILED" : "FLASH_WRITE",
             s_t[t].error);
      return err;
    }
    s_t[t].state = "applying";
    err = esp_ota_set_boot_partition(s.part);
    if (err != ESP_OK) {
      s_rebooting = false;
      set_error(t, "Could not select the new slot");
      xSemaphoreGive(s.lock);
      refuse(why, "FLASH_WRITE", "Could not select the new slot");
      return err;
    }
    s_t[t].state = "rebooting";
    klog(TAG_P4, "p4 update verified into %s; restarting into version %s", s.part->label,
         s.version[0] ? s.version : "?");
    if (s.restart == NULL) {
      const esp_timer_create_args_t args = {.callback = restart_cb, .name = "fw-restart"};
      esp_timer_create(&args, &s.restart);
    }
    if (s.restart == NULL ||
        esp_timer_start_once(s.restart, FW_P4_RESTART_DELAY_US) != ESP_OK) {
      /* No restart is coming from here: do not hold the shutter for one. */
      s_rebooting = false;
      klog(TAG_P4, "restart timer unavailable; the new image boots on the next reset");
    }
    xSemaphoreGive(s.lock);
    if (verified != NULL) *verified = true;
    return ESP_OK;
  }

  /* A node verifies its own copy against the same hash and restarts itself
   * when it answers; the P4 hears whether it verified and then watches for
   * it to come back. */
  bool node_ok = false;
  char code[24] = "";
  esp_err_t err = camlink_fw_end_ch((int)t - 1, &node_ok, code, sizeof code);
  mbedtls_sha256_free(&s.sha);
  s.open = false;
  vf_give_back();
  if (err != ESP_OK || !node_ok) {
    /* The P4's session is closed either way. Tell the node so, or it keeps
     * its OTA session and the half-written slot open until it is restarted.
     * A node that verified, or one that is not answering, ignores this. */
    (void)camlink_fw_abort_ch((int)t - 1);
    set_error(t, code[0] ? code : "The camera node did not confirm the image");
    xSemaphoreGive(s.lock);
    refuse(why, code[0] ? "CHECKSUM_FAILED" : "CAM_UNREACHABLE",
           code[0] ? "The camera node rejected the image" : "The camera node did not answer");
    return err != ESP_OK ? err : ESP_ERR_INVALID_RESPONSE;
  }
  s_t[t].state = "rebooting";
  s_t[t].end_us = esp_timer_get_time();
  klog(TAG_P4, "%s update verified; the node is restarting into version %s", NAMES[t],
       s.version[0] ? s.version : "?");
  xSemaphoreGive(s.lock);
  if (verified != NULL) *verified = true;
  return ESP_OK;
}

void fw_update_abort(void) {
  ensure_lock();
  xSemaphoreTake(s.lock, portMAX_DELAY);
  if (s.open) {
    klog(TAG_P4, "%s update aborted by the host at %lu of %lu B", NAMES[s.target],
         (unsigned long)s.received, (unsigned long)s.size);
    s_t[s.target].state = "idle";
    drop_session();
  }
  xSemaphoreGive(s.lock);
}

bool fw_update_busy(void) { return s.open || s_rebooting; }

bool restart_safe_now(void) {
  if (fw_update_busy()) return false;
  const capture_stage_t stage = capture_stage();
  const bool capturing =
      stage == CAPTURE_TRIGGERING || stage == CAPTURE_READING || stage == CAPTURE_WRITING;
  return !pure_restart_refused(capturing, capture_stage_since_us(), esp_timer_get_time(), false);
}

/*
 * Confirming the running image (rollback).
 *
 * A new image boots PENDING_VERIFY and the bootloader returns to the previous
 * slot on the next reset unless the image is marked valid. The mark is written
 * from fw_update_poll(), which runs on the KDP server's loop: reaching it at
 * all proves that task is alive. The rule is pure_fw_confirm_due(): a host
 * HELLO answered, or 45 s of uptime with a frame on the panel, or 45 s on a
 * body whose panel never came up. The nodes do the same on their first HELLO
 * (camnode node_fw.c).
 */
static volatile bool s_hello;
static bool s_confirm_done;     /* the KDP task only */
static int64_t s_confirm_retry_us;

void fw_update_note_hello(void) { s_hello = true; }

static void confirm_poll(void) {
  static const esp_partition_t *running;
  if (running == NULL) {
    running = esp_ota_get_running_partition();
    esp_ota_img_states_t st;
    if (running == NULL || esp_ota_get_state_partition(running, &st) != ESP_OK ||
        st != ESP_OTA_IMG_PENDING_VERIFY) {
      s_confirm_done = true; /* nothing to confirm */
      return;
    }
    klog(TAG_P4, "image in %s is on trial until it is confirmed", running->label);
  }
  const int64_t now_us = esp_timer_get_time();
  if (now_us < s_confirm_retry_us) return;
  const bool hello = s_hello;
  const bool panel = display_ready();
  uint32_t frames = 0;
  gfx_stats(&frames, NULL);
  if (!pure_fw_confirm_due(now_us / 1000, hello, panel, frames)) return;
  const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
  if (err != ESP_OK) {
    /* Not done: tried again in 10 s. Logged as confirmed, the image rolled
     * back on the next reset with nothing to say why. */
    s_confirm_retry_us = now_us + 10 * 1000000LL;
    klog(TAG_P4, "could not confirm the image in %s: %s", running->label, esp_err_to_name(err));
    return;
  }
  s_confirm_done = true;
  klog(TAG_P4, "new image in %s confirmed: %s", running->label,
       hello ? "host HELLO" : panel ? "45 s up, panel drawing" : "45 s up, no panel");
}

void fw_update_poll(void) {
  if (!s_confirm_done) confirm_poll();
  /* Unlocked first look: the 100 ms loop asks every pass and nearly every
   * pass the answer is no. The decision is taken again under the lock. */
  if (!s.open || s.lock == NULL) return;
  xSemaphoreTake(s.lock, portMAX_DELAY);
  if (pure_fw_session_idle(s.open, s.last_us, esp_timer_get_time())) {
    const fw_target_t t = s.target;
    klog(TAG_P4, "%s update abandoned: no chunk for %d s at %lu of %lu B", NAMES[t],
         PURE_FW_IDLE_MS / 1000, (unsigned long)s.received, (unsigned long)s.size);
    /* FW_ABORT's teardown; the state says why, for a host that comes back
     * and asks FW_STATUS. */
    drop_session();
    set_error(t, "No data for 60 s. Update abandoned");
  }
  xSemaphoreGive(s.lock);
}

bool fw_update_progress(fw_target_t *target, int *percent) {
  /* Plain reads of words the KDP task writes, for the glass: true at the
   * instant they are read. The UI task must not wait on s.lock, which is held
   * across a flash write. */
  if (!s.open) return false;
  if (target != NULL) *target = s.target;
  if (percent != NULL) *percent = pure_fw_percent(s.received, s.size);
  return true;
}

/* A node's way back: HELLO answered with the version we sent. Called from
 * FW_STATUS, so the host's polling is what advances it. */
static void watch_node(fw_target_t t) {
  target_t *tt = &s_t[t];
  if (strcmp(tt->state, "rebooting") != 0) return;
  const int64_t elapsed_ms = (esp_timer_get_time() - tt->end_us) / 1000;
  if (elapsed_ms < 3000) return; /* still writing otadata and resetting */
  const int cam = (int)t - 1;
  /* Through the node scheduler like every background HELLO (cam_sched.h): a
   * capture owns the link while it runs, and this asks again on the next
   * FW_STATUS poll. A bare HELLO here could land between two chunk reads of a
   * live capture. In maintenance the capture lock is held by maintenance, so
   * the scheduler defers every probe, and no capture can run: the HELLO goes
   * straight out. */
  const bool gated = !maint_active();
  if (gated && !capture_probe_begin(cam)) return;
  /* Wherever it comes up: a rebooted node is at the default rate and this
   * channel may be at 3 Mbaud; the recovery finds it and lifts it, and a
   * plain HELLO at the old rate was the "did not come back" of the first
   * stacked bench. */
  const esp_err_t hello = camlink_recover_ch(cam);
  if (gated) capture_probe_end(cam);
  if (hello == ESP_OK) {
    camlink_info_t info;
    camlink_get_info_ch(cam, &info);
    if (tt->pending_version[0] == '\0' || strcmp(info.firmware, tt->pending_version) == 0) {
      tt->state = "ready";
      klog(TAG_P4, "%s is back on %s after %lld ms", NAMES[t], info.firmware,
           (long long)elapsed_ms);
      return;
    }
    if (elapsed_ms > FW_NODE_BACK_MS) {
      /* Answering, but with the old version: the bootloader rolled it back,
       * or the image never took. Say which version is running. */
      char msg[80];
      snprintf(msg, sizeof msg, "%s came back on %s, not %s", NAMES[t], info.firmware,
               tt->pending_version);
      set_error(t, msg);
    }
    return;
  }
  if (elapsed_ms > FW_NODE_BACK_MS && !tt->bank_cycled) {
    /* Not answering: the new image may have hung before it could confirm
     * itself. A reset is what makes its bootloader roll back, and the bank
     * switch is the one reset the P4 has over a node. */
    tt->bank_cycled = true;
    klog(TAG_P4, "%s silent %lld ms after its update; cycling the camera bank", NAMES[t],
         (long long)elapsed_ms);
    power_cam_bank_cycle();
    return;
  }
  if (elapsed_ms > FW_NODE_GIVEUP_MS) {
    set_error(t, "The camera node did not come back after the update");
  }
}

const char *fw_update_state(fw_target_t t) {
  ensure_lock();
  if (t < 0 || t >= FW_T_COUNT) return "idle";
  if (t != FW_T_P4) watch_node(t);
  return s_t[t].state;
}

const char *fw_update_error(fw_target_t t) {
  ensure_lock();
  if (t < 0 || t >= FW_T_COUNT) return "";
  return strcmp(s_t[t].state, "error") == 0 ? s_t[t].error : "";
}

