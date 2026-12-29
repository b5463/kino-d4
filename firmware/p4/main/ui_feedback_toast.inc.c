/* ui.c, part: toast, calibration task, draw_screen. Included by ui.c only. */

/* How long a toast stays. Expiry is decided in ui_pass, once per pass, and
 * never inside a draw: a draw runs once per tile of a frame, and a toast that
 * expired between two tiles would be half on the screen. */
static bool toast_expired(void) {
  return s_toast[0] != '\0' && esp_timer_get_time() - s_toast_us > (int64_t)(s_toast_long ? (int64_t)MOTION_UNDO_MS : MOTION_TOAST_MS) * 1000;
}

static void toast_rect(int *ox, int *oy, int *ow, int *oh) {
  int w = text_w(K_TYPE_CAPTION, s_toast) + 40;
  const int h = 36;
  int y = UI_H - 14 - h;
  if (s_screen == SCR_SHOOT) y = SH_BAR_Y - h - 10;
  int x = (UI_W - w) / 2;
  if (s_screen == SCR_MENU) {
    /* In the plate's status line, which yields while it is up
     * (toast_owns_readings()): its words on the line's own left edge, GRID
     * of chip each side. Every other place on the menu is a row someone
     * aims at; the POWER row's right half was one. */
    w = text_w(K_TYPE_CAPTION, s_toast) + 2 * GRID;
    x = MZ_PAD - GRID;
    y = 12 - (h - K_TYPE_CAPTION->line_h) / 2;
  }
  if (s_screen == SCR_GALLERY) {
    /* In the header's readings, which yield while it is up: against the
     * page pair, never over a tile's picture or the title. */
    const char *const name = SCREEN_NAME[SCR_GALLERY];
    const int lo = hd_plate_x(SCR_GALLERY) + 2 + (name != NULL ? text_w(K_TYPE_TITLE, name) : 0) + GRID;
    const int hi = head_state_right(SCR_GALLERY);
    if (w > hi - lo) w = hi - lo;
    x = hi - w;
    y = (HEAD_H - 2 - h) / 2;
  }
  if (s_screen == SCR_PHOTO) {
    x = ph_well_x() + (PH_W - w) / 2;
    /* Above the capture strip while it is up, as on SHOOT, not over it. */
    if (capture_stage() != CAPTURE_IDLE) y = PH_STRIP_Y - h - 10;
  }
  *ox = x; *oy = y; *ow = w; *oh = h;
}

static void draw_toast(void) {
  if (s_toast[0] == '\0' || toast_expired()) return;
  /*
   * A dark chip with an edge, floating.
   *
   * A remark is not an event, so it carries no colour: the surface, the
   * edge every control has, and the ink. It was a mint plate, the one cool
   * colour in the set, kept so a remark could not be mistaken for a
   * selection; with selection in ink and a press in the launch shade, the
   * plain chip is already neither.
   *
   * Where it rests matters more than what it looks like. It floated 44 px off
   * the bottom on every screen, which on the menu put it across the SETTINGS
   * row's label - a message covering the control it was raised by, which is
   * the exact failure. So it sits clear of the last row on a list screen,
   * above the finder's status bar where the controls are, and centred on the
   * photograph's own well rather than the panel, because every message there
   * is about the picture and the panel's centre straddles the button column.
   * On the menu and on GALLERY it is beside what it is about, never on it
   * (toast_rect()).
   */
  int x, y, w, h;
  toast_rect(&x, &y, &w, &h);
  /* #280: the inverted chip, square. On the menu it inverts the plate it
   * sits on: the plate's ink as the chip, the shade as its words, so it reads
   * on all four shades (the cream one is K_ON itself). */
  const bool plate = s_screen == SCR_MENU;
  fill(x, y, w, h, plate ? K_ACCENT_INK : K_ON);
  text_mid(K_TYPE_CAPTION, x + w / 2, y + (h - K_TYPE_CAPTION->line_h) / 2, s_toast,
           plate ? K_ACCENT : K_ON_INK);
}


/*
 * The four being measured against each other, while it happens.
 *
 * The search is a few hundred milliseconds on this task, and a screen that
 * stops without a word for that long is a camera that has hung. This is drawn
 * and presented before the arithmetic starts, so the frame someone is looking
 * at during the wait is one that says what the wait is.
 *
 * IN THE BANNER, NOT IN A MODAL. It was a centred grey dialog, and laid out
 * beside the rest of the product that is the fault: the camera already has an
 * object for "something is happening right now" - the strip along the bottom,
 * four cells and a word, which is what a capture uses and what a toast uses -
 * and this was a second one that blocked the whole screen for a state nobody
 * has to answer. The rule the set now keeps: a strip when the camera is
 * working, a modal only when it is asking, because a modal is a question and
 * this is not one.
 */
static bool s_formatting;

/*
 * The first photograph's measurement, on its own task.
 *
 * It ran on this task behind a MEASURING THE CAMERAS banner, and the screen
 * and the shutter froze for the second it took - which on a first photograph
 * is the one moment the camera is being judged. The search is arithmetic on
 * four 160x120 tiles and has no business on the UI task; it gets a task with
 * its stack in PSRAM, which is free, and reports back through s_calib_result.
 * The store stays here: an NVS write runs with the flash cache off, and a
 * task with an external stack must not be the one calling it.
 */
static volatile int s_calib_result; /* 0 nothing to report, >0 measured, -1 not, -2 card busy */
static bool s_calib_busy;
/* The measuring task, from its creation until calib_poll() has deleted it. */
static TaskHandle_t s_calib_task;
static char s_calib_dir[128];
static char s_calib_id[48];
static pure_cam_offset_t s_calib_off[PURE_WIGGLE_FRAMES_MAX];

static void calib_task(void *arg) {
  (void)arg;
  const int ref = match_ref();
  int res = -2; /* the card stayed busy: not the scene's fault */
  if (storage_acquire(STORAGE_USER_UI, 5000)) {
    const int n = calib_measure(s_calib_dir, ref, NULL, NULL, NULL, s_calib_off, NULL, NULL);
    storage_release(STORAGE_USER_UI);
    res = n > 0 ? n : -1;
  }
#ifdef ESP_PLATFORM
  taskmon_task_done_sized("calib", 8192); /* before the result: the UI task deletes this task on it */
#endif
  s_calib_result = res;
  /*
   * Parked, and deleted from the UI task by calib_poll().
   *
   * A task made by xTaskCreateWithCaps() must go through vTaskDeleteWithCaps()
   * or its TCB and stack are never freed: the plain vTaskDelete(NULL) this
   * did leaked the TCB, which is in internal SRAM, and the 8 KB PSRAM stack
   * on every attempt. vTaskDeleteWithCaps(NULL) does work on 5.5.1,
   * but only by creating a cleanup task in internal RAM and aborting the
   * chip when that allocation fails - on the pool this board runs out of
   * first. IDF recommends deleting from another task; the UI task polls for
   * the result anyway, so it waits for the park and deletes from there, once
   * this stack is no longer in use. On the host this returns at once.
   */
  vTaskSuspend(NULL);
}

static void calib_start(const char *dir, const char *id) {
  if (s_calib_busy || s_calib_result != 0 || s_calib_task != NULL) return;
  snprintf(s_calib_dir, sizeof s_calib_dir, "%s", dir);
  snprintf(s_calib_id, sizeof s_calib_id, "%s", id);
  s_calib_busy = true;
#ifdef ESP_PLATFORM
  if (xTaskCreateWithCaps(calib_task, "calib", 8192, NULL, 3, &s_calib_task, MALLOC_CAP_SPIRAM) !=
      pdPASS) {
    s_calib_task = NULL;
    klog("P4", "no task for the calibration; next photograph tries again");
    s_calib_busy = false;
  }
#else
  calib_task(NULL);
#endif
}

/* The result, on the UI task: free the task, store, say so. */
static void calib_poll(void) {
  const int res = s_calib_result;
  if (res == 0) return;
  if (s_calib_task != NULL) {
    /* The result is written a few instructions before the park. Until the
     * task is suspended its stack is still in use; the next pass looks again. */
    if (eTaskGetState(s_calib_task) != eSuspended) return;
    vTaskDeleteWithCaps(s_calib_task);
    s_calib_task = NULL;
  }
  s_calib_result = 0;
  s_calib_busy = false;
  if (res > 0 && calib_store(s_calib_off, s_calib_id) == ESP_OK) {
    klog("P4", "calibrated %d cameras off %s: %+d,%+d %+d,%+d %+d,%+d %+d,%+d", res, s_calib_id,
         (int)s_calib_off[0].x, (int)s_calib_off[0].y, (int)s_calib_off[1].x,
         (int)s_calib_off[1].y, (int)s_calib_off[2].x, (int)s_calib_off[2].y,
         (int)s_calib_off[3].x, (int)s_calib_off[3].y);
    /* "Landed: one soft mid tone, for a transfer that finished and anything
     * else that completes." A calibration that only ever finishes once in a
     * body's life is exactly that. */
    audio_done();
    toast("Cameras measured");
  } else if (res == -2) {
    /* The card was held for 5 s by a capture or an upload. The scene is not
     * the cause; the next photograph tries again. */
    klog("P4", "calibration: card busy, nothing measured off %s", s_calib_id);
    toast("Card busy. Try again");
  } else {
    /* Not a failure worth a warning sound: the photograph is on the card and
     * plays the way every photograph has played until now. The condition
     * list keeps saying they are unmeasured, and the next photograph tries
     * again. */
    klog("P4", "calibration measured nothing off %s", s_calib_id);
    toast("Not measured. Aim at a busier scene");
  }
  ui_render(render_screen, NULL);
}

static void draw_screen(void) {
  /*
   * The body's top, reset before every screen.
   *
   * A screen that wants its content centred says so; one that says nothing
   * gets the default rather than whatever the last screen happened to leave
   * behind. Without this ABOUT, DISPLAY and ROLL - which read the value and
   * never set it - would have drawn at the previous screen's offset, and the
   * hit test with them.
   */
  s_list_top = LIST_TOP_DEFAULT;
  /* The hand, once per frame. The hit test reads the flag the draw used, so
   * the two cannot disagree about a side within one press. */
  s_right_hand = strcmp(config_str("body.hand", "right"), "left") != 0;

  switch (s_screen) {
    case SCR_MENU: draw_menu(); break;
    case SCR_SHOOT: draw_shoot(); break;
    case SCR_LOOK: draw_look(); break;
    case SCR_GALLERY: draw_gallery(); break;
    case SCR_PHOTO: draw_photo(); break;
    case SCR_ROLL: draw_roll(); break;
    case SCR_SETTINGS: draw_settings(); break;
    case SCR_STATUS: draw_status(); break;
    case SCR_DISPLAY: draw_display(); break;
    case SCR_SOUND: draw_sound(); break;
    case SCR_CONNECTION: draw_connection(); break;
    case SCR_STORAGE: draw_storage(); break;
    case SCR_ABOUT: draw_about(); break;
    case SCR_POWER: draw_power(); break;
    case SCR_WIFI: draw_wifi(); break;
    case SCR_WIFI_KEY: draw_wifi_key(); break;
    case SCR_PAIR: draw_pair(); break;
    default: break;
  }
  draw_capture_banner();
  if (s_screen == SCR_SHOOT && s_timer_end_us != 0) {
    /*
     * The countdown, over the finder: the one number that matters for the
     * next ten seconds, the ring that drains with it, and how to stop it, on
     * one plate centred on the panes' cross. The caption used to sit on the
     * bare picture under a plate only as wide as the digit.
     */
    char n[8];
    snprintf(n, sizeof n, "%d", s_timer_last_s);
    const char *const cap = "SELF-TIMER.  PRESS TO CANCEL";
    const int cap_h = K_TYPE_CAPTION->line_h;
    /* The plate: 18 px over the ring, the caption 20 px under its lowest
     * reach, 14 px under the caption. Centred on the cross as a whole. */
    const int top = TIMER_RING_R + TIMER_DOT / 2 + 18;
    const int cap_dy = TIMER_RING_R + 20;
    const int foot = cap_dy + cap_h + 14;
    const int cx = UI_W / 2, cy = UI_H / 2 - (foot - top) / 2;
    const int pw = text_w(K_TYPE_CAPTION, cap) + 48;
    scrim(cx - pw / 2, cy - top, pw, top + foot, K_GROUND, 160);
    /*
     * The ring. The dot for the second being spent eases from ink to the
     * off tone across that second on motion_smooth, so the ring drains
     * clockwise and never steps. One float a frame. Monochrome: a countdown
     * is a state, not an event.
     */
    const int64_t left = s_timer_end_us - esp_timer_get_time();
    const int secs = left <= 0 ? 0 : (int)((left + 999999) / 1000000);
    const int spent = TIMER_S - secs; /* dots already out */
    int fade = 255;
    if (secs > 0) {
      const float into = 1.0f - (float)(left - (int64_t)(secs - 1) * 1000000) / 1000000.0f;
      fade = (int)(motion_smooth(into) * 255.0f + 0.5f);
    }
    for (int j = 0; j < TIMER_S; j++) {
      const uint16_t c = j < spent ? K_OFF : j == spent ? mix(K_INK, K_OFF, fade) : K_INK;
      /* A circle from the corner table: no square root a pixel. */
      round_rect(cx + TIMER_RING[j][0] - TIMER_DOT / 2, cy + TIMER_RING[j][1] - TIMER_DOT / 2,
                 TIMER_DOT, TIMER_DOT, TIMER_DOT / 2, c);
    }
    text_mid(K_TYPE_TITLE, cx, cy - K_TYPE_TITLE->line_h / 2, n, K_INK);
    text_mid(K_TYPE_CAPTION, cx, cy + cap_dy, cap, K_INK);
  } else if (s_screen == SCR_SHOOT) {
    /* One slot, four claimants: the self-timer above, then the card, then
     * the first-use hint, then the lens hint. A covered lens costs one
     * picture; the card costs all of them. */
    const char *pill = sh_card_pill(sd_status());
    const int g = pill != NULL ? pill_pulse_px() : 0;
    /* Until the first photograph exists, where the shutter is (#247). In
     * ink, not red: nothing is wrong, the person has not found it yet. */
    bool teach = false;
    if (pill == NULL && sh_first_use()) {
      pill = "PRESS THE SHUTTER ON TOP";
      teach = true;
    }
    if (pill == NULL && s_lens_hint[0] != '\0') pill = s_lens_hint;
    if (pill != NULL) {
      int w = text_w(K_TYPE_CAPTION, pill) + 32;
      const int h = 30;
      /* Centred in the band MENU and VIEW leave, GRID clear of VIEW: the
       * longest line gives up padding for that. */
      int lo, hi;
      sh_top_band(&lo, &hi);
      if (w > hi - lo) w = hi - lo;
      const int cx = (lo + hi) / 2, x = cx - w / 2;
      /* The ground's ink on the red, 5.1:1; K_INK on it is 3.4:1 (#176).
       * The pulse grows the pill round its words, which stay put. */
      round_rect(x - g, 12 - g, w + 2 * g, h + 2 * g, UI_R + g, teach ? K_INK : K_FAULT);
      text_mid(K_TYPE_CAPTION, cx, 12 + (h - K_TYPE_CAPTION->line_h) / 2, pill, K_GROUND);
    }
  }
  char update[32];
  if (update_line(update, sizeof update)) draw_working_banner(update);
  else if (s_formatting) draw_working_banner("FORMATTING THE CARD");
  else if (s_cams_restart_us != 0 && esp_timer_get_time() - s_cams_restart_us < CAMS_RESTART_BANNER_US)
    draw_working_banner("RESTARTING THE CAMERAS");
  draw_toast();
  if (s_dialog != DLG_NONE) draw_dialog();
  /* The software dim, last, over everything - it is the room going quiet,
   * not a layer of the interface. */
  if (s_dim_k > 0) scrim(0, 0, UI_W, UI_H, K_GROUND, s_dim_k);
  /* A called-off sleep's mark, leaving over the ground the scrim has made
   * of the picture, before the picture comes up (lift_at). */
  if (s_lift_mark > 0) draw_sleep_mark(s_lift_mark);
}
