/* ui.c, part: the KDP half, ui_touch, the plate and shot pass, ui_pass, ui_task, ui_start. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* The screen over KDP (#246): the UI task's half                      */
/* ------------------------------------------------------------------ */

/* The sleep's mark counts only while its wind-down runs. s_sleep_mark stays
 * set through the sleep itself, until the wake clears it; a body asleep is
 * still, and its render is the screen under SLEEP_DARK_K. */
bool ui_screen_moving(void) {
  return anim_active() || (s_sleep_mark && power_sleep_pending()) || s_lift_us != 0;
}

uint32_t ui_shot_ask(void) {
  uint32_t t = __atomic_load_n(&s_kdp.shot_asked, __ATOMIC_RELAXED) + 1;
  if (t == 0) t = 1;
  __atomic_store_n(&s_kdp.shot_asked, t, __ATOMIC_RELEASE);
  return t;
}

ui_shot_state_t ui_shot_poll(uint32_t ticket, ui_shot_t *out) {
  if (__atomic_load_n(&s_kdp.shot_done, __ATOMIC_ACQUIRE) != ticket) return UI_SHOT_WAITING;
  if (out != NULL) *out = s_kdp.shot;
  return (ui_shot_state_t)s_kdp.shot_state;
}

int ui_tap_post(int x, int y, int hold_ms) {
  const uint32_t head = s_kdp.tap_head;
  const uint32_t tail = __atomic_load_n(&s_kdp.tap_tail, __ATOMIC_ACQUIRE);
  if (head - tail >= UI_TAP_Q) return 0;
  s_kdp.taps[head % UI_TAP_Q] = (ui_tap_t){(int16_t)x, (int16_t)y, (uint16_t)hold_ms};
  __atomic_store_n(&s_kdp.tap_head, head + 1, __ATOMIC_RELEASE);
  return (int)(head + 1 - tail);
}

bool ui_key_post(bool shutter, bool long_press) {
  if (s_btn_q == NULL) return false;
  /* What buttons.c does on a down edge: activity, which wakes a dark panel,
   * and the press is not swallowed - a shutter press means a photograph. */
  power_activity();
  const btn_event_t down = {.id = shutter ? BTN_SHUTTER : BTN_FN, .long_press = false};
  if (xQueueSend(s_btn_q, &down, 0) != pdTRUE) return false;
  if (long_press) {
    const btn_event_t hold = {.id = down.id, .long_press = true};
    (void)xQueueSend(s_btn_q, &hold, 0);
  }
  klog("P4", "host key %s%s", shutter ? "SHUTTER" : "FN", long_press ? " held" : "");
  return true;
}

void ui_plate_post(bool on) {
  s_kdp.plate_want = on ? 1 : 0;
  __atomic_store_n(&s_kdp.plate_asked, s_kdp.plate_asked + 1, __ATOMIC_RELEASE);
}

/*
 * The touch panel, or the host's tap. Every touch read in ui_pass() comes
 * through here, so a tap from UI_TAP meets the same palm edge, drift and
 * hold rules and the same wake as a finger. Touch is in panel space; the tap
 * is turned back into it with the inverse of the quarter turn ui_pass()
 * applies (lx = ty, ly = DISPLAY_H_RES - 1 - tx).
 */
static bool ui_touch(uint16_t *tx, uint16_t *ty) {
  const int64_t now = esp_timer_get_time();
  if (s_kdp.tap_until_us == 0 && now - s_kdp.tap_up_us >= UI_TAP_GAP_US) {
    const uint32_t tail = s_kdp.tap_tail;
    if (__atomic_load_n(&s_kdp.tap_head, __ATOMIC_ACQUIRE) != tail) {
      s_kdp.tap_now = s_kdp.taps[tail % UI_TAP_Q];
      __atomic_store_n(&s_kdp.tap_tail, tail + 1, __ATOMIC_RELEASE);
      s_kdp.tap_until_us = now + (int64_t)s_kdp.tap_now.hold_ms * 1000;
      if (s_kdp.tap_until_us == 0) s_kdp.tap_until_us = 1;
      klog("P4", "host tap %d,%d held %d ms", s_kdp.tap_now.x, s_kdp.tap_now.y, s_kdp.tap_now.hold_ms);
      /* touch.c reports a contact as activity on its own task; this one did
       * not pass through it. */
      power_activity();
    }
  }
  if (s_kdp.tap_until_us != 0) {
    if (now < s_kdp.tap_until_us) {
      *tx = (uint16_t)(DISPLAY_H_RES - 1 - s_kdp.tap_now.y);
      *ty = (uint16_t)s_kdp.tap_now.x;
      return true;
    }
    /* The lift: this read sees no contact, which is what fires the press. */
    s_kdp.tap_until_us = 0;
    s_kdp.tap_up_us = now;
    return false;
  }
  return touch_ready() && touch_get(tx, ty);
}

static void plate_set(bool on, const char *why) {
  if (on == s_kdp.plate_on) return;
  s_kdp.plate_on = on;
  s_kdp.plate_since_us = esp_timer_get_time();
  klog("P4", "screen plate %s: %s", on ? "on" : "off", why);
  if (on) {
    viewfinder_run(false);
    power_activity();
  }
  s_pressed = -1;
  held = -1;
  ui_render(render_screen, NULL);
}

/*
 * The plate, asked for or dropped, and its rules while it is up. True while
 * it owns the panel: the pass ends there, so nothing under it is pressed and
 * no screen paints over it. It holds the panel awake, and ends on a touch, a
 * key, SCREEN_PLATE off, a sleep asked for (the lens cover closing), or after
 * UI_PLATE_MAX_US. The press that ends it does nothing else.
 */
static bool plate_pass(void) {
  const uint32_t asked = __atomic_load_n(&s_kdp.plate_asked, __ATOMIC_ACQUIRE);
  /* Not while a move, the wind-down or a lift runs: lift_step() does not run
   * while the plate owns the pass, so a lift under it would never end. A body
   * asleep takes it: plate_set() wakes it, and the wake's lift runs when the
   * plate drops. */
  if (asked != s_kdp.plate_seen && !ui_screen_moving()) {
    s_kdp.plate_seen = asked;
    plate_set(s_kdp.plate_want != 0, "asked over KDP");
  }
  if (!s_kdp.plate_on) return false;
  if (power_sleep_pending()) {
    plate_set(false, "sleep");
    return false;
  }
  if (esp_timer_get_time() - s_kdp.plate_since_us >= UI_PLATE_MAX_US) {
    plate_set(false, "5 minutes up");
    return false;
  }
  bool ended = false;
  btn_event_t ev;
  while (s_btn_q != NULL && xQueueReceive(s_btn_q, &ev, 0) == pdTRUE) ended = true;
  uint16_t tx, ty;
  if (ui_touch(&tx, &ty)) {
    /* Held until the finger lifts, so the lift presses nothing under it. */
    swallow_touch = true;
    ended = true;
  }
  if (ended) {
    plate_set(false, "a press");
    return true;
  }
  /* A sleep asked for (the lens cover closing, power_sleep_now()) only ages
   * the idle clock, and power.c acts on it on its next 500 ms poll. This
   * pass refreshes the clock every 20 ms, so it would cancel that ask nearly
   * every time and power_sleep_pending() would never go true. While the
   * plate is up nothing else can age the clock past body.sleepS: let go of
   * the panel and leave the clock aged. */
  power_state_t ps;
  power_get(&ps);
  const int sleep_s = config_int("body.sleepS", 120);
  if (sleep_s > 0 && ps.idle_s >= (uint32_t)sleep_s) {
    plate_set(false, "sleep asked");
    return false;
  }
  power_activity();
  return true;
}

/*
 * The cool-down's pass (#323). True while it owns the panel, as the plate
 * does: nothing under it is pressed and no screen paints over it.
 *
 * It starts on the scan's own list: COND_LENS_HOT with two or more lenses in
 * its mask. Not under an update, maintenance or a photograph in flight, which
 * hold the rail up anyway; the next pass asks again. The bank's power goes
 * off for PURE_HEAT_REST_S, because a lens that is powered is a lens that is
 * heating, then comes back to be read, because a lens that is off says
 * nothing. Still hot is another round. A sleep asked for ends it: the camera
 * is being put away, and the wake reads the lenses again.
 */
static void heat_enter_rest(const char *why) {
  s_heat.phase = HEAT_REST;
  s_heat.since_us = esp_timer_get_time();
  s_heat.drawn_s = -1;
  viewfinder_run(false);
  power_heat_rest(true);
  klog("P4", "too hot: %d C in %d of 4 lenses, %s", s_heat.peak, s_heat.nhot, why);
}

static void heat_leave(const char *why) {
  s_heat.phase = HEAT_OFF;
  power_heat_rest(false);
  power_activity();
  klog("P4", "cool-down over: %s", why);
  s_pressed = -1;
  held = -1;
  ui_render(render_screen, NULL);
}

static bool heat_pass(void) {
  if (s_heat.phase == HEAT_OFF) {
    const cond_t *hot = NULL;
    for (int i = 0; i < conditions_count(); i++)
      if (conditions_at(i)->id == COND_LENS_HOT) hot = conditions_at(i);
    if (hot == NULL || !pure_heat_rest_due(hot->mask)) return false;
    if (fw_update_busy() || maint_active() || capture_in_flight() || capture_busy()) return false;
    s_heat.nhot = pure_heat_count(hot->mask);
    s_heat.peak = 0;
    for (int i = 0; i < 4; i++)
      if ((hot->mask & (1u << i)) && s_cams[i].temp_c != CAMLINK_TEMP_UNKNOWN &&
          (int)s_cams[i].temp_c > s_heat.peak)
        s_heat.peak = (int)s_cams[i].temp_c;
    heat_enter_rest("resting");
    audio_warning();
    s_pressed = -1;
    held = -1;
    ui_render(render_screen, NULL);
    return true;
  }

  if (power_sleep_pending()) {
    heat_leave("sleep");
    return false;
  }
  /* Every key and every touch is eaten. A key gets the warning sound, so a
   * shutter that does nothing is not a shutter that is broken. */
  btn_event_t ev;
  bool key = false;
  while (s_btn_q != NULL && xQueueReceive(s_btn_q, &ev, 0) == pdTRUE) key = true;
  if (key) audio_warning();
  uint16_t tx, ty;
  if (ui_touch(&tx, &ty)) swallow_touch = true;

  const int64_t now = esp_timer_get_time();
  if (s_heat.phase == HEAT_REST) {
    const int left = heat_left_s();
    if (left == 0) {
      s_heat.phase = HEAT_CHECK;
      s_heat.since_us = now;
      power_heat_rest(false);
      klog("P4", "cool-down: waking the lenses to read them");
      ui_render(render_screen, NULL);
    } else if (left != s_heat.drawn_s) {
      s_heat.drawn_s = left;
      ui_render(render_screen, NULL);
    }
  } else {
    int temps[4] = {0, 0, 0, 0};
    unsigned known = 0;
    for (int i = 0; i < 4; i++) {
      if (!s_cams[i].online || s_cams[i].temp_c == CAMLINK_TEMP_UNKNOWN) continue;
      temps[i] = (int)s_cams[i].temp_c;
      known |= 1u << i;
    }
    double set = 0;
    const int line = pure_lens_hot_line(config_num("body.lensHotC", &set), set);
    const int waited = (int)((now - s_heat.since_us) / 1000000);
    /* Two seconds at least: s_cams still holds the readings from before the
     * rest until the lenses have been asked again. */
    const pure_heat_verdict_t v =
        waited < 2 ? PURE_HEAT_WAIT : pure_heat_check(temps, known, line, waited);
    if (v == PURE_HEAT_COOL) {
      heat_leave("the lenses read cool");
      return false;
    }
    if (v == PURE_HEAT_STILL_HOT) {
      int n = 0, peak = 0;
      for (int i = 0; i < 4; i++) {
        if (!(known & (1u << i))) continue;
        if (temps[i] > peak) peak = temps[i];
        if (temps[i] > line - PURE_LENS_COOL_BY) n++;
      }
      s_heat.peak = peak;
      s_heat.nhot = n;
      heat_enter_rest("another round");
      ui_render(render_screen, NULL);
    }
  }
  /* Holds the panel awake, as the plate does: the rest is short and the
   * screen is the only thing saying why the shutter is dead. */
  power_activity();
  return true;
}

/*
 * A GET_SCREEN render, on this task, into the canvas, between two passes.
 * The canvas is only a transition's scratch: no move is running (they are
 * refused), and every move draws its own first frame into it before it reads
 * it. The finder's panes, the toast, the dim scrim and a held press are drawn
 * as the glass shows them, because render_screen() is what the glass shows.
 */
static void shot_pass(void) {
  const uint32_t asked = __atomic_load_n(&s_kdp.shot_asked, __ATOMIC_ACQUIRE);
  if (asked == s_kdp.shot_done) return;
  if (ui_screen_moving() || power_sleep_pending()) {
    s_kdp.shot_state = UI_SHOT_BUSY;
  } else {
    gfx_render_canvas(render_screen, NULL);
    s_kdp.shot.gen = gfx_canvas_gen();
    s_kdp.shot.screen = (uint8_t)s_screen;
    s_kdp.shot.plate = s_kdp.plate_on;
    s_kdp.shot_state = UI_SHOT_DONE;
  }
  __atomic_store_n(&s_kdp.shot_done, asked, __ATOMIC_RELEASE);
}

static uint32_t ui_pass(void) {
  {
    /* The pulse, first thing and unconditionally. Several branches below
     * return early, and a stamp that some passes skip reads as a wedge on a
     * loop that is merely swallowing a wake press. */
    s_ui_pass++;
    s_ui_pass_ms = (uint32_t)(esp_timer_get_time() / 1000);

    /* A thumb resting on the finder is someone framing, and keeps the camera
     * awake for PURE_REST_CONTACT_S. Anywhere else a still contact stops
     * counting after PURE_STILL_CONTACT_S (touch.c). Here, before any early
     * return. */
    touch_rest_counts(s_screen == SCR_SHOOT);

    /* The camera snapshot every draw reads (s_cams), before anything draws.
     * Not during a move, which should not wait on a channel lock between two
     * frames: the start reads camlink_online_mask() and tells s_cams what it
     * drew (start_tell()). */
    if (!anim_active()) cams_refresh();

    /* The screen over KDP (#246): a render the host asked for, before
     * anything this pass draws, and the test plate, which owns the pass
     * while it is up. */
    shot_pass();
    if (plate_pass()) return 20;

    /*
     * A move in flight gets the pass, and nothing else in this function runs.
     *
     * Deliberately before the button drain and the touch read: a transition
     * is short and a press landing in the middle of one is almost always the
     * user pressing again because the first press has not visibly done
     * anything yet. Servicing it would start a second move from inside the
     * first. The press is not swallowed - it stays in its queue and is read
     * on the pass after the move ends.
     *
     * The start is the exception. A finger on the glass or a key going down
     * during it is somebody who wants the camera, not the picture
     * (start_input()). A key lands the menu on the spot and fires on this
     * same pass. A finger runs the rest of the build in MOTION_START_CUT_MS
     * and is swallowed until it lifts, because the thing it landed on was
     * drawn after it landed.
     */
    if (anim_active()) {
      if (s_anim.kind != ANIM_START) return anim_tick();
      uint16_t sx = 0, sy = 0;
      const bool finger = !s_anim.st_quick && ui_touch(&sx, &sy);
      const bool key = s_btn_q != NULL && uxQueueMessagesWaiting(s_btn_q) > 0;
      if (finger) swallow_touch = true;
      if (!start_input(finger, key)) return anim_tick();
    }

    /* The cool-down owns the pass while the lenses rest (#323). After a move
     * has landed, so it never starts under one. */
    if (heat_pass()) return 20;

    /* Physical keys first: they were recorded on the buttons task and this
     * is the task that owns the canvas and the compositor. */
    drain_buttons();

    /*
     * The conditions, on a slow schedule of their own.
     *
     * Never in a draw: the chip these feed is on every screen at every
     * repaint. The cameras come from s_cams, refreshed at the top of this
     * pass. Two seconds is as fast as any of this changes - a node does not
     * come back, a card does not fill and a clock does not get set between
     * two frames.
     */
    {
      static int64_t scan_us;
      const int64_t now_us = esp_timer_get_time();
      if (scan_us == 0 || now_us - scan_us > 2000000) {
        scan_us = now_us;
        conditions_scan(s_cams, lens_grace());
        wifi_saved_refresh();
        /* Above the warm line the finder drops to a few frames a second: the
         * four nodes and the PPA are most of the heat. STATUS says why. */
        viewfinder_throttle(conditions_has(COND_WARM));
      }
    }

    /*
     * A camera that drops or comes back repaints the screen.
     *
     * The menu card's four-mark, its line and ABOUT read s_cams, and an idle
     * screen presents only when something changes. Without this a node that
     * dropped kept its filled cell until the next touch. The rescan puts the
     * card line in the same frame as the cells. Not on SHOOT, which repaints
     * on its own clock; not under a finger, a move or the sleep's wind-down,
     * which own the frame. A change while asleep is drawn by the wake. So
     * does the start's wait running out (lens_grace()): a lens still silent
     * then is called down on that pass, not on the next slow scan.
     *
     * The LOOK screen's numbers for a custom look are read here too, off the
     * card and outside any draw (#248), and a read that changed them repaints
     * LOOK the same way.
     */
    {
      static uint8_t drawn_on = 0xFF;
      static bool drawn_grace;
      const bool grace = lens_grace();
      uint8_t on = 0;
      for (int i = 0; i < 4; i++)
        if (s_cams[i].online) on |= (uint8_t)(1u << i);
      const bool cams_moved = on != drawn_on || grace != drawn_grace;
      const bool look_read = !anim_active() && look_capture_refresh() && s_screen == SCR_LOOK;
      if (cams_moved) {
        drawn_on = on;
        drawn_grace = grace;
        conditions_scan(s_cams, grace);
      }
      if (cams_moved || look_read) {
        power_state_t ps;
        power_get(&ps);
        if (s_screen != SCR_SHOOT && held == -1 && !anim_active() && !s_sleep_mark &&
            !power_sleep_pending() && ps.stage != POWER_ASLEEP)
          ui_render(render_screen, NULL);
      }
    }
    calib_poll();
    /* The review clock and a page turn's owed photograph both repaint or start
     * a move, so neither runs under the sleep's wind-down or while the body
     * is asleep: s_sleep_mark holds until the wake clears it. Whatever is owed
     * runs on the first pass after the wake. */
    if (!s_sleep_mark && !power_sleep_pending()) {
      first_review_poll();
      photo_seek_poll();
    }
    dlg_content_poll();
    storage_events_poll();
    lens_hint_poll();
    timer_poll();
    undo_poll();
    wifi_poll();
    roll_ui_poll();
    /* Maintenance's deadline: here and on kdp_server's loop (maint.h). */
    maint_poll();
    update_poll();
    if (s_cams_restart_us != 0 && esp_timer_get_time() - s_cams_restart_us >= CAMS_RESTART_BANNER_US) {
      s_cams_restart_us = 0;
      ui_render(render_screen, NULL);
    }

    uint16_t tx = 0, ty = 0;
    int region = -1;
    const bool down = ui_touch(&tx, &ty);
    /* True on the first pass of a contact only. A thumb resting on the
     * picture when the count starts never sets `held`, so without this every
     * pass would read it as a new tap. */
    const bool landed = down && !s_touch_was_down;
    s_touch_was_down = down;

    /* A touch that wakes a sleeping screen wakes it and does nothing else.
     * Reaching into a bag for a camera whose backlight has timed out and
     * having it fire whatever tile the thumb landed on is the worst possible
     * answer, and it is what the naive version does. */
    /* Repaint the moment the panel comes back, before anything else.
     *
     * Nothing else in the loop presents a frame while the menu is idle - it
     * has no reason to, the picture has not changed - so after a sleep the
     * screen depends entirely on the framebuffer having survived with the
     * backlight off. If it did not, for any reason, the camera comes back
     * showing nothing and every press lands on a screen the user cannot
     * read, which is indistinguishable from a device that has stopped
     * responding. One redraw makes that impossible. */
    power_state_t pst;
    power_get(&pst);
    const bool asleep_now = pst.stage == POWER_ASLEEP;
    if (was_asleep && !asleep_now) {
      /* The panel was left on the ground by the sleep's fade, so the repaint
       * starts there - the picture under a full scrim - and the scrim lifts
       * over MOTION_WAKE_MS. It was one frame from dark to the whole screen. */
      ESP_LOGI(TAG, "woke: repainting");
      klog("P4", "woke, repainting");
      s_sleep_mark = false;
      if (anim_active()) {
        /* The press that woke it started a move: the move lifts the scrim
         * (go()), and nothing presents before its first frame. */
        move_takes_scrim(255, MOTION_WAKE_MS);
      } else {
        lift_start(255, 0, MOTION_WAKE_MS);
        ui_render(render_screen, NULL);
      }
    }
    if (asleep_now && !was_asleep) {
      /* The timer setting does not outlive the session it was set in. */
      s_timer_on = false;
      s_timer_end_us = 0;
      sleep_safe_state();
    }
    was_asleep = asleep_now;

    /*
     * Dim, in software. The backlight is a GPIO with no PWM, so power.c's
     * DIM stage changed nothing a person could see: the screen sat at full
     * brightness for the whole idle time and then, at the sleep, went out.
     * The dim is drawn instead - a scrim over whatever is on the screen,
     * eased in over MOTION_DIM_MS so it reads as the camera settling, not as
     * a fault - and lifted over MOTION_UNDIM_MS the moment a touch or the
     * shutter brings the stage back to AWAKE. The lift was a cut. SHOOT
     * holds it back to just before the sleep (dim_drawn()).
     */
    bool lifting = false, lift_drew = false;
    {
      const bool dim_now = dim_drawn(&pst) && !power_sleep_pending() && !asleep_now;
      if (dim_now && s_dim_since_us == 0) {
        s_dim_since_us = gfx_due_us();
        ramp_begin(RAMP_DIM);
      }
      if (!dim_now) s_dim_since_us = 0;
      if (power_sleep_pending() || s_sleep_mark) {
        s_lift_us = 0; /* the sleep's wind-down owns the scrim from here */
        s_lift_mark = 0;
      } else if (dim_now) {
        /* Eased over MOTION_DIM_MS on the frame clock, so the room goes quiet
         * rather than stepping down. */
        s_lift_us = 0;
        s_lift_mark = 0;
        const int64_t up = gfx_due_us() - s_dim_since_us;
        float t = (float)up / (float)(MOTION_DIM_MS * 1000);
        if (t > 1.0f) t = 1.0f;
        const int k = (int)(ease_ui(t) * (float)DIM_SCRIM_K + 0.5f);
        if (k != s_dim_k) {
          s_dim_k = k;
          ui_render(render_screen, NULL);
          /* Straight back round, like a lift: on the 20 ms pass a frame
           * landed every third or fourth refresh (#248). A pass that drew
           * nothing sleeps as before, so the slow ends of the curve do not
           * spin the task. */
          lift_drew = true;
          lifting = true;
        }
        if (t >= 1.0f) ramp_end(RAMP_DIM);
      } else if (anim_active()) {
        /* A press on this pass started a move: the move takes the undim. */
        move_takes_scrim(s_dim_k, MOTION_UNDIM_MS);
      } else {
        if (s_lift_us == 0 && (s_dim_k > 0 || s_lift_mark > 0)) {
          lift_start(s_dim_k, s_lift_mark, MOTION_UNDIM_MS);
        }
        lifting = lift_step(&lift_drew);
      }
    }

    /*
     * Going to sleep: the mark, then the dark.
     *
     * power_task has decided to sleep and is holding the backlight for this
     * (power_sleep_pending). The camera's own mark goes up - the same one a
     * shutdown and a restart leave on the screen - and power.c is told it is
     * there. If the sleep is then called off by a touch, or it is over and
     * the panel is back, the screen underneath is redrawn.
     */
    if (power_sleep_pending() && !s_sleep_mark) {
      /* One continuous timeline from the dimmed picture to the dark, so
       * there is no cut anywhere in it: the picture under its dim scrim
       * darkens to the ground (SLEEP_OUT_US), the mark fades in from the
       * ground (SLEEP_IN_US), holds (SLEEP_HOLD_US), fades out
       * (SLEEP_FADE_US) - and then power.c cuts the light. The first frame
       * is the screen exactly as it was, so nothing jumps. */
      s_sleep_stage = -1;
      s_sleep_dim0 = s_dim_k;
      s_sleep_mark_us = gfx_due_us();
      power_sleep_shown();
      s_sleep_mark = true;
      klog("P4", "sleep: wind-down from dim %d on screen %d", s_dim_k, (int)s_screen);
      ramp_begin(RAMP_SLEEP_DARK);
    } else if (s_sleep_mark && power_sleep_pending() && !asleep_now) {
      const int64_t up = gfx_due_us() - s_sleep_mark_us;
      /* The wind-down's three parts, each reported (ramp_end() ignores a
       * part already ended); the hold between the last two draws nothing. */
      if (up >= SLEEP_OUT_US && s_ramp.what == RAMP_SLEEP_DARK) {
        ramp_end(RAMP_SLEEP_DARK);
        ramp_begin(RAMP_SLEEP_IN);
      }
      if (up >= SLEEP_OUT_US + SLEEP_IN_US) ramp_end(RAMP_SLEEP_IN);
      if (up >= SLEEP_OUT_US + SLEEP_IN_US + SLEEP_HOLD_US + SLEEP_FADE_US) ramp_end(RAMP_SLEEP_OUT);
      else if (up >= SLEEP_OUT_US + SLEEP_IN_US + SLEEP_HOLD_US && s_ramp.what == NULL) ramp_begin(RAMP_SLEEP_OUT);
      if (up < SLEEP_OUT_US) {
        const float t = (float)up / (float)SLEEP_OUT_US;
        const int k = s_sleep_dim0 + (int)((float)(SLEEP_DARK_K - s_sleep_dim0) * ease_ui(t) + 0.5f);
        if (k != s_dim_k) {
          s_dim_k = k;
          ui_render(render_screen, NULL);
          lift_drew = true; /* paced like the dim, above */
          lifting = true;
        }
      } else {
        const int64_t u = up - SLEEP_OUT_US;
        int k;
        if (u < SLEEP_IN_US) {
          k = (int)(ease_ui((float)u / (float)SLEEP_IN_US) * 255.0f + 0.5f);
        } else if (u < SLEEP_IN_US + SLEEP_HOLD_US) {
          k = 255;
        } else {
          float t = (float)(u - SLEEP_IN_US - SLEEP_HOLD_US) / (float)SLEEP_FADE_US;
          if (t > 1.0f) t = 1.0f;
          k = 255 - (int)(ease_ui(t) * 255.0f + 0.5f);
        }
        if (k != s_sleep_stage) {
          s_sleep_stage = k;
          ui_render(render_sleep, &s_sleep_stage);
          lift_drew = true;
          lifting = true;
        }
      }
    } else if (s_sleep_mark && !power_sleep_pending() && !asleep_now) {
      /* Called off by a touch: the screen comes back over MOTION_WAKE_MS,
       * from wherever the wind-down had got to. Still darkening: the scrim
       * lifts from its level. The mark up: the mark leaves first, then the
       * picture comes up from the ground (lift_at). It was one frame. */
      s_sleep_mark = false;
      if (anim_active()) {
        /* Called off by a key that started a move: the move lifts it. */
        move_takes_scrim(s_sleep_stage >= 0 ? 255 : s_dim_k, MOTION_WAKE_MS);
      } else {
        if (s_sleep_stage >= 0) lift_start(255, s_sleep_stage, MOTION_WAKE_MS);
        else lift_start(s_dim_k, 0, MOTION_WAKE_MS);
        ui_render(render_screen, NULL);
        lifting = true;
      }
    }

    if (!down) {
      power_end_wake_gesture();
      wake_since_us = 0;
    }
    if (power_wake_gesture()) {
      /* Swallow the press that woke the screen - but only for as long as a
       * press can plausibly last.
       *
       * The flag is cleared by the finger lifting, which is normally the
       * next thing that happens. If anything stops that being seen - a
       * dropped read on the bus the codec shares, or a stage that got put
       * back to sleep underneath the wake - the UI would go permanently
       * deaf, which is the worst failure this screen has. A ceiling costs
       * nothing and makes that impossible. */
      const int64_t now = esp_timer_get_time();
      if (wake_since_us == 0) wake_since_us = now;
      if (now - wake_since_us < 1200000) {
        /* The wake's lift runs under this press: straight back while it does,
         * or its 240 ms would be a frame every 40 ms. */
        return lifting ? 0 : 20;
      }
      power_end_wake_gesture();
      wake_since_us = 0;
      klog("P4", "wake gesture outlived a press - releasing the UI");
    }

    /*
     * A held report is dismissed by the touch that lands on it, wherever it
     * lands, and that touch does nothing else.
     *
     * Handled at the DOWN edge and swallowed until the finger lifts, rather
     * than at the release, because a tap on empty screen never reaches the
     * release path at all - hit_test() returns -1, `held` stays -1, and the
     * branch below is skipped. A report on the SHOOT screen covers nothing but
     * picture, so "tap anywhere" is the only gesture that always works.
     */
    if (!down) swallow_touch = false;
    const bool counting = s_timer_end_us != 0 && s_screen == SCR_SHOOT;
    if (down && s_shot_hold && !swallow_touch && (!counting || landed)) {
      /* Under HOLD a report can land while the self-timer counts. The count
       * owns the finder: a tap that lands during it cancels it, and the
       * report waits for the next one, as it does for a key (key_acts). A
       * thumb that was already resting is not a tap: the report stays held
       * and shutter_now() clears it when the count ends. Once per contact: a
       * finger already swallowed - this one, a palm, a drift - is not a
       * second tap. */
      if (counting) timer_cancel("Timer cancelled");
      else shot_hold_ack();
      swallow_touch = true;
    }
    if (swallow_touch) {
      s_swipe.on = false;
      return lifting ? 0 : 20;
    }

    if (down) {
      /* Touch reports in panel space, so the same quarter turn applies in
       * reverse: touch y is the logical x. */
      const int lx = ty;
      const int ly = DISPLAY_H_RES - 1 - tx;

      /* A swipe under way: follow it, press nothing. Judged on the lift. */
      if (s_swipe.on && !landed) {
        s_swipe.x = (int16_t)lx;
        s_swipe.y = (int16_t)ly;
        return 20;
      }
      s_swipe.on = false;

      /*
       * The palm.
       *
       * With the chrome on the hand's side, the base of the thumb rests where
       * the controls now are. Three rules keep a rest from being a press: a
       * contact that begins on the hand's edge is not a finger, and a contact
       * that travels more than TOUCH_DRIFT px from where it landed, or stays
       * down longer than PURE_TAP_MAX_MS, is not a tap - it is released with
       * nothing fired and ignored until it lifts. A tap rocks by a millimetre
       * or two; 40 px is 4.7 mm. The release happens while the finger is
       * still down, so the pressed paint goes and the person sees the press
       * drop rather than finding out at the lift.
       */
      if (held == -1 && (at_hand_edge(lx) || s_sleep_mark)) {
        /* A palm on the edge, or a tap on the going-to-sleep mark: the
         * latter has already called the sleep off through power_activity()
         * and must not also press whatever the mark is covering. */
        swallow_touch = true;
        return 20;
      }
      if (held != -1) {
        const int64_t held_ms = (esp_timer_get_time() - s_down_us) / 1000;
        const pure_tap_t tap = pure_tap_check(lx - s_down_x, ly - s_down_y, TOUCH_DRIFT, held_ms);
        if (tap != PURE_TAP_OPEN) {
          /* One line per contact: swallow_touch holds until the lift. */
          if (tap == PURE_TAP_DRIFTED) {
            klog("P4", "touch drifted %d,%d from %d,%d - not a tap", lx, ly, s_down_x, s_down_y);
          } else {
            klog("P4", "touch held %d ms at %d,%d - not a tap", (int)held_ms, s_down_x, s_down_y);
          }
          s_pressed = -1;
          held = -1;
          swallow_touch = true;
          ui_render(render_screen, NULL);
          return 20;
        }
      } else {
        s_down_x = lx;
        s_down_y = ly;
        s_down_us = esp_timer_get_time();
      }
      /* A finger on the review after a shot: the person is looking at it.
       * It is not pulled back to the finder from under them, and the shutter
       * goes back to only opening the finder. BACK still goes there. */
      if (s_screen == SCR_PHOTO) s_first_review_us = 0;
      region = undo_hit(lx, ly) ? IT_UNDO : hit_test(lx, ly);
      if (landed && held == -1 && region < 0 && s_screen == SCR_SHOOT && s_timer_end_us != 0) {
        /* A tap on the picture while it counts is the cancel the caption
         * asks for. Only a contact that lands during the count: a thumb
         * already resting on the picture when it starts is the framing grip.
         * MENU, LOOK and TIMER keep their own answers, and each ends the
         * count too: MENU and LOOK leave SHOOT (timer_poll), TIMER OFF
         * cancels in activate(). */
        timer_cancel("Timer cancelled");
        swallow_touch = true;
        return 20;
      }
      if (landed && held == -1 && region < 0 && ly < SH_BAR_Y && sh_first_use_shown() &&
          (s_sh_live & (1u << sh_pane_at(lx, ly)))) {
        /* Before the first photograph, a tap on the picture is someone
         * looking for the shutter on the glass (#247). The pill says where
         * it is; the toast says it under the finger. */
        toast("Press the shutter on top.");
        swallow_touch = true;
        ui_render(render_screen, NULL);
        return 20;
      }
      if (landed && held == -1 && region < 0 && s_screen == SCR_PHOTO && s_dialog == DLG_NONE &&
          in(lx, ly, ph_well_x(), PH_TOP, PH_W, PH_H)) {
        /* On the photograph itself: nothing there is a target, so the
         * contact is watched as a swipe instead (#247). A tap that does not
         * travel still stops the review's clock, above, and does nothing
         * else, as it always did. */
        s_swipe.on = true;
        s_swipe.x0 = s_swipe.x = (int16_t)lx;
        s_swipe.y0 = s_swipe.y = (int16_t)ly;
        return 20;
      }
    }

    if (!down && s_swipe.on) {
      s_swipe.on = false;
      const int dir = pure_swipe_dir(s_swipe.x - s_swipe.x0, s_swipe.y - s_swipe.y0,
                                     PURE_SWIPE_TRAVEL_PX, PURE_SWIPE_OFF_AXIS_PX);
      if (dir != 0 && s_screen == SCR_PHOTO && s_dialog == DLG_NONE) {
        /* Leftwards brings the next photograph in, the way a page turns,
         * whichever hand holds the camera: reading order does not mirror. */
        photo_step(-dir);
        ui_render(render_screen, NULL);
      } else if (dir == 0 && s_screen == SCR_PHOTO && s_dialog == DLG_NONE &&
                 (esp_timer_get_time() - s_down_us) / 1000 <= PURE_TAP_MAX_MS) {
        /* A tap that stayed put is the pin (0.4.73). A finger that rested
         * on the picture longer than a tap is a grip, and pins nothing. */
        photo_pin(s_swipe.x0, s_swipe.y0);
        ui_render(render_screen, NULL);
      }
      return 20;
    }

    if (down && region != s_pressed && (held != -1 || landed || region < 0)) {
      /* Press paints; activation waits for the release, so a finger that
       * lands on the wrong thing can be slid off it. A press starts only on
       * the pass the finger lands: a contact that landed on nothing and slid
       * onto a control never had the drift and hold rules, and is not a tap
       * on it. */
      s_pressed = region;
      held = region;
      if (region >= 0 && !press_dead(region) && config_bool("body.sounds.ui", true)) audio_tick();
      ui_render(render_screen, NULL);
    } else if (!down && held != -1) {
      const int fired = (s_pressed == held) ? held : -1;
      s_pressed = -1;
      held = -1;
      if (fired == IT_UNDO) {
        undo_delete();
      } else if (fired != -1) {
        /* Touch sets focus as well as acting, so the two input models never
         * disagree about what is selected. */
        if (s_dialog != DLG_NONE) s_dlg_focus = fired;
        else if (fired != IT_BACK && fired < item_count(s_screen)) s_focus[s_screen] = fired;
        s_by_hand = true;
        activate(fired);
        s_by_hand = false;
      } else {
        ui_render(render_screen, NULL);
      }
    }

    /*
     * A press or a key above may have started a move. Nothing below this line
     * may present while it is pending.
     *
     * Opening SHOOT is the case that showed it: go() drew the viewfinder onto
     * the canvas and stashed it for the card to grow into, and then this same
     * pass reached the SHOOT tail below - `s_screen` was already SCR_SHOOT and
     * nothing was held - which presented the finished screen at full size.
     * The next pass played the open move from the card, and the pass after
     * that arrived at the same screen again. Seen from the glass: the
     * destination flashes, snaps back to a card, and grows. The move owns the
     * panel from the pass that starts it; the viewfinder gets it back when the
     * move has landed.
     */
    if (anim_active()) return 0;

    /* The nodes are only asked for frames while the viewfinder is up. Left
     * running behind a menu it would be four sensors and four UARTs burning
     * battery to fill a buffer nobody reads. */
    viewfinder_run(s_screen == SCR_SHOOT);
    finder_measure_poll();

    const capture_stage_t cstage = capture_stage();
    if (cstage == CAPTURE_DONE) {
      if (s_shot_seen_us == 0) {
        /* The first pass on which the report exists, which is the only place
         * the UI learns that a capture failed or came back short. The strip
         * has said so since draw_capture_banner() was written; a strip in the
         * corner of a viewfinder someone has already lowered says it to
         * nobody. land_start() puts the landed cells in the shade before the
         * review below can stash them. */
        land_start();
        capture_report_t r;
        capture_last(&r);
        /* A full or absent card arrives here too - it is a failed report with
         * a STORAGE err_code, not a separate path - so this one call covers
         * both halves of the requirement. */
        if (!r.ok || r.stored < r.online) {
          audio_warning();
          /* capture.c refused it for the card (an SD_ code). If the pill
           * already said so, it pulses: the answer is where it was. */
          if (!r.ok && strncmp(r.err_code, "SD_", 3) == 0 && s_screen == SCR_SHOOT &&
              sh_card_pill(sd_status()) != NULL)
            s_pill_pulse_us = esp_timer_get_time();
        } else {
          /*
           * The sound the body has always had for this and has never made.
           *
           * audio.h describes audio_sync() as "two short pitched taps, 45 ms
           * apart, as the four marks on the screen close on a point. The UI
           * fires it at that moment" - and the UI fired it nowhere. Five
           * voices, three used, and the two unused ones were both the ones
           * that mean it worked: the camera warned five ways when something
           * went wrong and was silent when four cameras landed a photograph.
           *
           * This is that moment: the pass on which the report first exists,
           * which is the pass the banner first draws the marks on.
           */
          audio_sync();
        }

        /*
         * The first photograph is the one that measures the four cameras
         * against each other.
         *
         * ui.c has said for as long as the wigglegram player has existed that
         * step 2 of the offset rule - the live device calibration - does not
         * exist on this body, so every capture on every card plays untouched.
         * This is where it starts existing, and the first frame someone
         * actually takes is better data than any calibration card: it is
         * pointed at something with structure in it, at a distance they
         * chose, at the exposure they wanted.
         *
         * Started here, at the moment the report is up; measured on its own
         * task (calib_task), stored and announced by calib_poll() below.
         */
        if (r.ok && r.stored >= 2 && !config_bool("body.calibration.done", false)) {
          calib_start(r.dir, r.id);
        }
        if (s_shot_queued) {
          /* The press taken while saving: the next photograph starts now,
           * review or none, with no timer in front of it - a timed press
           * was queued at the count's end. shutter_now() acknowledges the
           * report and clears s_shot_seen_us, so the queued shot's own
           * report is seen when it lands. */
          s_shot_queued = false;
          shutter_now();
        } else if (r.ok && r.stored >= 2 && s_screen == SCR_SHOOT && s_timer_end_us == 0) {
          /* Not while the self-timer counts: the review would leave SHOOT and
           * cancel the count (timer_poll). The count owns the finder; the
           * report stays on SHOOT's banner, acknowledged by its own clock or
           * by shutter_now() at the count's end. */
          const int hold_s = config_int("shoot.displayAfterShotS", 2);
          if (hold_s != 0) {
            /* One loop of the wiggle is about three seconds with the load;
             * a shorter AFTER SHOT still gets the loop, HOLD gets no clock. */
            s_review_span_us = hold_s < 0 ? 0
                                          : (int64_t)(hold_s < MOTION_REVIEW_MIN_S ? MOTION_REVIEW_MIN_S : hold_s) * 1000000 +
                                                (int64_t)MOTION_REVIEW_TAIL_MS * 1000;
            first_review_open(&r);
          }
        }
      }
      /*
       * -1 is HOLD: keep the report up until someone acknowledges it.
       *
       * It used to be multiplied straight into the deadline, so -1 gave a
       * deadline one second in the PAST and the report was acknowledged on the
       * first pass - hold behaved exactly like 0, which is the one value it
       * is supposed to be the opposite of. 0 still means no hold at all: the
       * comparison below is > 0 microseconds elapsed, which the next pass
       * satisfies.
       */
      const int hold_s = config_int("shoot.displayAfterShotS", 2);
      if (s_shot_seen_us == 0) {
        /* shutter_now() above handed the report to the queued shot: there
         * is nothing left to hold or to time out. */
      } else if (hold_s < 0) {
        s_shot_hold = true;
      } else if (esp_timer_get_time() - s_shot_seen_us > (int64_t)hold_s * 1000000) {
        capture_ack();
        s_shot_seen_us = 0;
        if (s_screen == SCR_GALLERY) gallery_refresh();
        ui_render(render_screen, NULL);
      }
    } else if (cstage == CAPTURE_IDLE) {
      s_shot_seen_us = 0;
      s_shot_hold = false;
    }

    /* A capture in progress, a gallery still decoding, and a toast on its way
     * out all change the screen without anyone touching anything. */
    /* The wipe is the fourth: DELETE ALL PHOTOS runs on the gallery task for
     * up to a minute on a full card, and the DELETING n OF m line on the
     * storage screen is the only thing that says it is still going. */
    /* A toast that has run its time leaves here, between frames, and the
     * repaint below is what takes it off the screen. */
    if (toast_expired()) s_toast[0] = '\0';
    /* Both stepped on every pass. A cell easing in keeps the 20 ms pace the
     * landing does only once every transfer has ended (SAVING): before that
     * the other lenses can still be receiving, and a present every 20 ms puts
     * the compositor's cache writeback in the UART window (#158). There the
     * cells step on the pass that runs anyway, 60 ms on SHOOT, 90 elsewhere. */
    const bool arriving = in_step(cstage);
    const bool landing = land_step() || (arriving && cstage == CAPTURE_WRITING);
    const bool busy = cstage != CAPTURE_IDLE ||
                      (s_screen == SCR_GALLERY && gallery_loading()) ||
                      (s_screen == SCR_STORAGE && gallery_deleting()) || s_toast[0] != '\0';

    /*
     * The wigglegram advances here, above the busy branch rather than in the
     * tail, so that a toast or a capture banner over the photograph does not
     * freeze the picture underneath it. It is a state step and not a draw: it
     * moves the frame index and says whether the screen owes a repaint.
     *
     * It is asked only on the screen that has one, and only with no finger
     * down - a press repaints on its own edge, and stepping a frame under a
     * held button would fight it for the canvas.
     */
    const bool wig_moved = (s_screen == SCR_PHOTO && held == -1) ? wiggle_tick() : false;

    if (held == -1 && s_screen != SCR_SHOOT && (busy || wig_moved)) {
      if (!lift_drew || wig_moved) ui_render(render_screen, NULL);
      /*
       * 90 ms is the busy cadence; a wiggle frame that is only waiting for its
       * own deadline goes back round at the loop's own 20 ms so the next
       * deadline is not missed by 70.
       *
       * A PLAYING wigglegram keeps the 20 ms pass even while something is busy.
       * #160 could take the 90 ms here because its deadline was a whole frame
       * period, 66..200 ms; a crossfade sub-step is ~33 ms, so 90 ms would make
       * the swing run at a third speed for as long as a toast was up - and a
       * toast is exactly what FAVOURITE raises on this screen.
       */
      const bool wig_pacing = s_screen == SCR_PHOTO && s_wig_play;
      /* And a capture landing: its colour leaves over 180 ms, and at 90 ms a
       * pass that is two frames, a step and not a fade. With the links idle
       * it goes straight back round, as on SHOOT. */
      if (lifting) return 0;
      if (landing && cstage != CAPTURE_TRIGGERING && cstage != CAPTURE_READING) return 0;
      return (busy && !wig_pacing && !landing) ? 90 : 20;
    }

    /*
     * Once a second: was a frame DUE, and did one come out?
     *
     * A stuck preview has three quite different causes and they are
     * indistinguishable from the outside. The pump is known to keep running -
     * measured at 5-6.7 fps while the screen looked frozen - so the question is
     * what the UI is doing. If frames advance, the compositor is running and
     * the panel is stale; if they stop while a frame was owed, the UI is
     * looping without presenting; if the loop stops entirely, ui_liveness()
     * says so to a host, because nothing running on this task can.
     *
     * "Was a frame due" is the whole of issue #140. The test used to be "did a
     * frame come out", which an idle screen legitimately fails - it presents
     * only when something changes - so the line fired every second forever and
     * emptied the klog ring of the boot evidence someone needed. The decision
     * lives in ui_health_step() (pure.c, host-tested) together with the
     * reasoning and the rejected alternatives; this block supplies the two
     * facts and prints the edges.
     *
     * `present_due` is the tail of this pass, below: the SHOOT screen with
     * nothing latched is the one path that presents unconditionally. The busy
     * path presents and returns before reaching here, and a latched press
     * means no repaint is owed - which is why the latch is watched separately
     * rather than folded into the stall.
     */
    {
      const int64_t ui_now_us = esp_timer_get_time();
      if (ui_now_us - s_ui_report_us >= 1000000) {
        s_ui_report_us = ui_now_us;
        uint32_t ui_frames = 0;
        gfx_stats(&ui_frames, NULL);
        const bool frames_advanced = ui_frames != s_ui_last_frames;
        /* A playing wigglegram is the second screen that owes frames, and it
         * has to be counted or a photograph that stopped moving would read as
         * a settled screen. It is stated as "playback is running" rather than
         * "a frame is due on THIS pass", which is the only truthful form at
         * this resolution: the check is once a second, a frame falls every
         * 66-200 ms, and sampling the deadline would answer false on five
         * passes out of six while the screen was in fact painting eight times
         * a second. A photograph that is NOT playing - still loading, one
         * frame, a quad - owes nothing and says so. */
        /* A playing wigglegram owes frames only while it is actually stepping.
         * Under a DELETE dialog or an in-flight capture wiggle_tick() pauses -
         * s_wig_play stays set so the swing resumes in place, but nothing is due
         * and nothing comes out, so a paused photo must read as owing nothing or
         * the health watch calls the pause a stall (#161: paused owes none). */
        const bool wig_presenting = s_screen == SCR_PHOTO && s_wig_play &&
                                    s_dialog == DLG_NONE && cstage == CAPTURE_IDLE;
        const bool present_due = held == -1 && (s_screen == SCR_SHOOT || wig_presenting);
        const bool latched = held != -1 || s_pressed != -1;
        switch (ui_health_step(&health, present_due, frames_advanced, latched)) {
          case UI_HEALTH_STALLED:
            klog("P4", "ui STALLED on screen %d - a frame was due, frames stuck at %lu",
                 (int)s_screen, (unsigned long)ui_frames);
            break;
          case UI_HEALTH_PRESENTING:
            klog("P4", "ui presenting again on screen %d, frames %lu", (int)s_screen,
                 (unsigned long)ui_frames);
            break;
          case UI_HEALTH_STALL_ENDED:
            klog("P4", "ui stall over on screen %d without a frame - nothing owed now",
                 (int)s_screen);
            break;
          case UI_HEALTH_LATCH_STUCK:
            klog("P4", "ui press latched %d s on screen %d (held %d pressed %d) - no lift",
                 PURE_UI_LATCH_TICKS, (int)s_screen, held, s_pressed);
            break;
          case UI_HEALTH_LATCH_CLEARED:
            klog("P4", "ui press released on screen %d", (int)s_screen);
            break;
          case UI_HEALTH_QUIET:
            break;
        }
        /* Published for ui_liveness(), so a host reading GET_RUNTIME_STATS gets
         * the same latched answer as the klog rather than having to find the
         * line in a ring that may already have rolled past it. */
        s_ui_stalled = health.stalled;
        s_ui_last_frames = ui_frames;
      }
    }

    /* The viewfinder repaints on the link's clock, not the panel's: it is the
     * one screen that presents with nothing having been touched. */
    if (s_screen == SCR_SHOOT && held == -1) {
      /* Not over the sleep's mark: the wind-down draws it, and the finder
       * drawn after it on the same pass took it off the glass again. */
      if (!lift_drew && !(s_sleep_mark && s_sleep_stage >= 0)) ui_render(render_screen, NULL);
      /* Paced against the link, not the panel: new frames arrive a few times
       * a second at best. A landing capture is paced against the panel
       * instead, so its 180 ms return is a fade and not three steps, and so
       * is the card pill's pulse, whose 140 ms out would be two frames at
       * 60, and the countdown's ring, which eases every frame. A lift goes
       * straight back round so it is one too. The ring gives up its 20 ms
       * while a capture's frames cross the links (TRIGGERING, READING): a
       * count can start under a transfer, and a present every 20 ms there
       * puts the compositor's cache writeback in the UART window (#158). It
       * eases on the 60 ms pass until SAVING. The pill's pulse gives up its
       * 20 ms there too: a card refusal can raise it on the pass that starts
       * a queued shot, and even a refused capture probes the nodes. The stage
       * is read again here: that shot started after cstage was taken. */
      if (lifting) return 0;
      const capture_stage_t st = capture_stage();
      const bool links_busy = st == CAPTURE_TRIGGERING || st == CAPTURE_READING;
      const bool ring_paced = s_timer_end_us != 0 && !links_busy;
      /* The landing and the pill's pulse are short, so with the links idle
       * they go straight back round, a frame a refresh: on the 20 ms pass
       * they were a frame every other one, 33 fps (#248). The countdown's
       * ring keeps the 20 ms pass: it runs for seconds, and a finder drawn
       * back to back for that long starves the panes' own decode. */
      if ((landing || pill_pulsing()) && !links_busy) return 0;
      return (landing || ring_paced) ? 20 : 60;
    }
    /* A lift (undim, wake, a sleep called off) repaints every pass it runs;
     * at the loop's 20 ms on top of the draw it would be a frame every 40. */
    return lifting ? 0 : 20;
  }
}

static void ui_task(void *arg) {
  (void)arg;
  ui_boot();
  for (;;) vTaskDelay(pdMS_TO_TICKS(ui_pass()));
}

esp_err_t ui_start(void) {
  if (!display_ready()) return ESP_ERR_INVALID_STATE;
  if (!s_launch_set) ui_set_launch_index(0);

  esp_err_t err = gfx_init();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "compositor unavailable: %s", esp_err_to_name(err));
    return err;
  }
  /* The queue exists before the handler is registered, or a press arriving
   * between the two would be dropped by on_button's NULL guard. */
  s_btn_q = xQueueCreate(4, sizeof(btn_event_t));
  if (s_btn_q == NULL) {
    /* Not fatal: the touch panel is the primary input and a camera with no
     * physical keys is what this body already is. Said out loud because a
     * silently dead shutter pin is exactly the ambiguity this fix removes. */
    ESP_LOGE(TAG, "no room for the button queue - physical keys will do nothing");
  }
  buttons_on_press(on_button);

  ESP_LOGI(TAG, "UI_READY %dx%d landscape via PPA", UI_W, UI_H);
  TaskHandle_t ui_h = NULL;
  /* 8192, not 6144. The ROLL screen calls qr_encode(), which puts roughly
   * 1.4 KB of bitfields and codeword buffers on this stack - two 456-byte
   * module grids plus 562 bytes of codewords - on top of whatever the draw
   * path already uses. That figure is CALCULATED from the sizes in qr.c, not
   * measured on a board, so the margin is deliberate: an overflow here would
   * land on a repaint and read as a display or touch fault rather than as a
   * QR encoder. Confirm against GET_RUNTIME_STATS on the first bench run that
   * opens the ROLL screen with a Roll assigned - that is what the per-task
   * high-water figure is for. */
  /*
   * Pinned to CPU1, away from the link interrupts.
   *
   * gfx_present() does a blocking PPA rotate and a DPI handoff over two
   * 768 KB PSRAM framebuffers, and the cache maintenance underneath runs
   * inside a critical section - interrupts off on the running core for 1-2 ms
   * while it writes back up to 256 KB of L2. The UART RX FIFO is 128 bytes,
   * with its full threshold at 32 (cam_link.c), so the ISR has 96 bytes of
   * headroom: about 320 us at the 3 Mbaud the link runs at
   * (NL_BAUD_PREFERRED), about 1.04 ms at the 921600 fallback. A present that
   * lands on the core owning the link ISRs overruns the FIFO and the frame in
   * flight is lost.
   *
   * That is what made captures fail while CAMERA_TEST passed over the same
   * wire: capture_fire sets s_stage, the loop below treats a capture as
   * "busy" and presents every 60-90 ms for the whole transfer, and
   * CAMERA_TEST - which never touches s_stage - presents nothing at all. The
   * arithmetic matches what the bench saw: 14-73 bytes lost past a 128-byte
   * FIFO is a 1.5-2.2 ms window, far too short for a flash erase and exactly
   * a cache writeback.
   *
   * camlink_init() runs from app_main on CPU0, so the link ISRs are there.
   * Keeping the compositor on CPU1 lets both run at full rate instead of
   * trading the preview against the shutter.
   */
  /* Checked, like capture.c does. A UI task that was never created leaves a
   * board that boots, logs UI_READY and then stays dark for ever - which
   * reads as a display or touch fault rather than as an out-of-memory. */
  if (xTaskCreatePinnedToCore(ui_task, "ui", TASK_STACK_UI, NULL, UI_PRIO, &ui_h, 1) != pdPASS) {
    ESP_LOGE(TAG, "no room for the ui task");
    return ESP_ERR_NO_MEM;
  }
  taskmon_register_sized("ui", ui_h, TASK_STACK_UI);

  return ESP_OK;
}
