#include "ui.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "audio.h"
#include "buttons.h"
#include "cam_link.h"
#include "capture.h"
#include "cJSON.h"
#include "gallery.h"
#include "calibrate.h"
#include "conditions.h"
#include "config_store.h"
#include "display.h"
#include "esp_attr.h" /* EXT_RAM_BSS_ATTR */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "factory_reset.h"
#include "fw_update.h"
#include "maint.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#ifdef ESP_PLATFORM
#include "freertos/idf_additions.h" /* xTaskCreateWithCaps */
#endif
#include "gfx.h"
/* For KDP_PROTOCOL_VERSION, which the About screen reports: the same constant
 * GET_DEVICE_INFO answers as `protocol`, not a second copy of the number. */
#include "kdp/protocol.h"
#include "kdp_recipes.h"
/* For media_favorite_set/get, and for kdp_device_serial() and
 * KDP_HARDWARE_REV, which is what the About screen's Serial and Hardware rows
 * are: the strings GET_DEVICE_INFO already answers. */
#include "kdp_server.h"
#include "kdp_sounds.h"
#include "klog.h"
#include "lid.h"
#include "taskmon.h"
#include "meta.h"
#include "net_hosted.h" /* net_hosted_request_retry: a join asked for on the glass */
#include "net_link.h"
#include "power.h"
#include "pure.h"
#include "qr.h"
#include "roll_pair.h"
#include "roll_state.h"
#include "storage.h"
#include "storage_watch.h"
#include <time.h>
#include "upload_queue.h"
#include "wifi_creds.h"
#include "thumb.h"
#include "touch.h"
#include "viewfinder.h"
#include "ui_font.h"
#include "ui_mark_odd_jobs.h"
#include "ui_motion.h"
#include "ui_theme.h"

static const char *TAG = "ui";

#define CAPTURES_DIR "/sdcard/KINO/CAPTURES"

/*
 * The launch shade: K_ACCENT and K_ACCENT_DOWN (ui_theme.h) read these two.
 *
 * One row of K_LAUNCH / K_LAUNCH_DOWN, picked once per start by
 * ui_set_launch_index() and never again, so a session wears one shade from
 * the boot field to the last press. Two halfwords, not a pointer into the
 * table: every draw reads them, and the table is in flash. Zero until set;
 * ui_start() sets row 0 if main.c did not.
 */
static uint16_t s_accent, s_accent_down, s_accent_ink, s_sel, s_accent_mark;
static bool s_launch_set;
static uint32_t s_launch_row;

void ui_set_launch_index(uint32_t boot_count) {
  const uint32_t i = boot_count % K_LAUNCH_N;
  s_accent = K_LAUNCH[i];
  s_accent_down = K_LAUNCH_DOWN[i];
  s_accent_ink = K_LAUNCH_INK[i];
  s_sel = K_LAUNCH_SEL[i];
  s_accent_mark = K_LAUNCH_MARK[i];
  s_launch_row = i;
  s_launch_set = true;
}

uint32_t ui_launch_row(void) {
  return s_launch_row;
}
_Static_assert(K_LAUNCH_N == K_LAUNCH_DOWN_N && K_LAUNCH_N == K_LAUNCH_INK_N && K_LAUNCH_N == K_LAUNCH_SEL_N &&
                   K_LAUNCH_N == K_LAUNCH_MARK_N,
               "one row of every launch table per launch shade");

/*
 * The rest of the UI, one translation unit in this order: each part sees
 * everything above it, as when this was one file. Each part is #included
 * here and nowhere else; none compiles on its own.
 */
#include "ui_layout.inc.c"
#include "ui_state.inc.c"
#include "ui_draw_shape.inc.c"
#include "ui_draw_surface.inc.c"
#include "ui_draw_text.inc.c"
#include "ui_marks_controls.inc.c"
#include "ui_start_mark.inc.c"
#include "ui_anim.inc.c"
#include "ui_anim_start.inc.c"
#include "ui_chrome.inc.c"
#include "ui_screen_menu.inc.c"
#include "ui_finder.inc.c"
#include "ui_displaylist.inc.c"
#include "ui_screen_shoot.inc.c"
#include "ui_screen_look.inc.c"
#include "ui_screen_gallery.inc.c"
#include "ui_screen_photo.inc.c"
#include "ui_photo_wiggle.inc.c"
#include "ui_photo_actions.inc.c"
#include "ui_photo_draw.inc.c"
#include "ui_screen_roll.inc.c"
#include "ui_screen_settings.inc.c"
#include "ui_screen_system.inc.c"
#include "ui_screen_wifi.inc.c"
#include "ui_screen_pair.inc.c"
#include "ui_dialog.inc.c"
#include "ui_feedback.inc.c"
#include "ui_feedback_banner.inc.c"
#include "ui_feedback_toast.inc.c"
#include "ui_nav.inc.c"
#include "ui_hit.inc.c"
#include "ui_input.inc.c"
#include "ui_task_polls.inc.c"
#include "ui_task.inc.c"
