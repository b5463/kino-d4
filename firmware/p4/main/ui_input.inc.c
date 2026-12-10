/* ui.c, part: dialog_commit, activate, shutter and timer, the key queue. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Activation                                                          */
/* ------------------------------------------------------------------ */

/*
 * A restart cuts a photograph between the lenses and the card, and an image
 * in the middle of its flash write. Refused during a firmware update or
 * maintenance, and while a photograph is in flight or queued or anything
 * else holds the capture (a bench capture over KDP, a probe sweep): the two
 * lines RESTART THE CAMERAS gives. restart_safe_now() is fw_update.c's own
 * gate, asked last so a reason this file does not know still refuses.
 */
static bool restart_refused(void) {
  if (fw_update_busy() || maint_active()) toast("Updating. Keep the camera on.");
  else if (capture_in_flight() || capture_busy() || !restart_safe_now())
    toast("Wait for the photo to save");
  else return false;
  audio_warning();
  return true;
}

static void dialog_commit(void) {
  const dialog_t d = s_dialog;
  s_dialog = DLG_NONE;
  switch (d) {
    case DLG_RESTART:
      if (restart_refused()) break;
      config_save();
      /* What the camera is doing, not a farewell. It said GOOD NIGHT and
       * then came straight back up, which reads as a shutdown that failed. */
      ui_render(render_restarting, NULL);
      vTaskDelay(pdMS_TO_TICKS(MOTION_RESTARTING_MS));
      power_down_anim();
      esp_restart();
      break;
    case DLG_DELETE: {
      char dir[128];
      snprintf(dir, sizeof dir, "%s/%s", CAPTURES_DIR, s_photo_id);
      /* Unlinking four JPEGs and a META.JSON is a card operation like any
       * other and went through no arbiter at all - so a delete could land in
       * the middle of a capture writing to the same directory tree. Same 2 s
       * budget as the gallery; on a timeout nothing is deleted and the
       * screen does not move, which is the only safe answer for an
       * irreversible operation. */
      if (!ui_card_take(2000)) {
        toast("Card busy. Try again");
        audio_warning();
        break;
      }
      /* Queue first, files second, as Delete All does: a job left behind
       * re-reads a missing asset to the retry cap and parks FAILED. */
      upload_queue_forget(s_photo_id);
      /* Into the trash, not gone: thirty seconds of UNDO on the toast. A
       * rename that fails (a card with no room for a folder entry) falls
       * back to the delete it always was. */
      const bool trashed = storage_capture_trash(s_photo_id) == ESP_OK;
      if (!trashed) storage_capture_delete(dir);
      storage_release(STORAGE_USER_UI);
      if (trashed) {
        snprintf(s_undo_id, sizeof s_undo_id, "%s", s_photo_id);
        s_undo_ms = s_photo_ms;
        s_undo_until_us = esp_timer_get_time() + (int64_t)MOTION_UNDO_MS * 1000;
      }
      photo_release();
      /* Told, not discovered, and before the refresh: the gallery's order
       * index still names this capture, and the only other way it would find
       * out is a tile failing to open its META.JSON - which costs a full walk
       * of the card. Non-blocking; the gallery task does the work. */
      gallery_note_removed(s_photo_id);
      gallery_refresh();
      toast(trashed ? "Deleted.  TAP TO UNDO" : "Deleted");
      s_toast_long = trashed;
      /* The review after a shot ends where it started, on the finder, with
       * the same thirty seconds of UNDO. */
      go(s_review_from_shot ? SCR_SHOOT : SCR_GALLERY, MOTION_BACK_MS);
      return;
    }
    case DLG_DELETE_ALL:
      /* Runs on the gallery task, not here. This handler is the UI task
       * inside a touch handler: deleting 500 folders on it would freeze the
       * screen for the whole minute it takes, and the shutter with it. The
       * gallery task takes the card in bursts and yields per folder, so a
       * photograph taken during the wipe still wins. */
      gallery_delete_all();
      toast("Deleting photos");
      break;
    case DLG_FORMAT: {
      /* On this task, behind the working banner: a format is a few seconds,
       * and the card is locked for all of them - the gallery, the upload
       * worker and a capture all wait, which is the one correct order for
       * an operation that removes what they would be reading. */
      if (!ui_card_take(5000)) {
        toast("Card busy. Try again");
        audio_warning();
        break;
      }
      s_formatting = true;
      ui_render(render_screen, NULL);
      const esp_err_t err = storage_format();
      s_formatting = false;
      storage_release(STORAGE_USER_UI);
      gallery_refresh();
      if (err == ESP_OK) {
        audio_done();
        toast("Card formatted");
      } else {
        audio_warning();
        toast("The card could not be formatted");
      }
      break;
    }
    case DLG_FACTORY:
      if (restart_refused()) break;
      ui_render(render_restarting, NULL);
      factory_reset_erase();
      vTaskDelay(pdMS_TO_TICKS(MOTION_RESTARTING_MS));
      power_down_anim();
      esp_restart();
      break;
    case DLG_WELCOME:
    case DLG_UPDATED:
      /* Read, and dismissed. These two fell through to the default and
       * GOT IT on the first-start note toasted the shutdown line. */
      break;
    default:
      /* DLG_NONE: nothing was asked, so nothing is said. */
      break;
  }
  ui_render(render_screen, NULL);
}

static void activate(int item) {
  if (s_dialog != DLG_NONE) {
    if (item == 1) dialog_commit();
    else {
      s_dialog = DLG_NONE;
      ui_render(render_screen, NULL);
    }
    return;
  }

  if (item == IT_BACK) { go_back(); return; }
  if (item == IT_CHIP) {
    /* The chip names the worst condition; STATUS lists them all. Back from
     * there is the screen the chip was pressed on; from SETTINGS that is
     * SETTINGS, with its STATUS row in focus. */
    if (s_screen == SCR_SETTINGS) s_focus[SCR_SETTINGS] = 5;
    else s_status_from = s_screen;
    go(SCR_STATUS, MOTION_OPEN_MS);
    return;
  }

  switch (s_screen) {
    case SCR_MENU:
      if (item >= 0 && item < 6) {
        s_focus[SCR_MENU] = item;
        go(MENU_DEST[item], MOTION_OPEN_MS);
      }
      return;

    case SCR_SHOOT:
      if (item == SH_IT_BACK) { go_back(); return; }
      if (item == SH_IT_LOOK) {
        s_look_from_shoot = true;
        go(SCR_LOOK, MOTION_OPEN_MS);
        return;
      }
      if (item == SH_IT_TIMER) {
        /* OFF and 10 S, nothing else, and no toast: the panel's own words
         * change under the thumb. Turned off while it counts is a cancel,
         * said the way every other cancel is. */
        s_timer_on = !s_timer_on;
        if (!s_timer_on) timer_cancel("Timer cancelled");
        break;
      }
      if (item == SH_IT_VIEW) {
        /* The other view, and no toast: the button's own words change. The
         * last measurement is dropped so a stale box is not drawn on a view
         * that has not measured yet. */
        cfg_set_str("shoot.finder", FINDER_WORDS[finder_next(finder_view())]);
        s_fm.valid = false;
        break;
      }
      if (item == SH_IT_FIRE) {
        /* The key's path, whole: a count started or cancelled, a refusal
         * said, a press queued behind a save. */
        fire_shutter();
        return;
      }
      if (item >= SH_IT_PANE0 && item < SH_IT_PANE0 + 4) {
        /* A press that beat the repaint which took the button away: the
         * count is cancelled, as a tap on the picture would, and nothing is
         * cycled. */
        if (timer_counting()) {
          timer_cancel("Timer cancelled");
          return;
        }
        cams_restart();
        return;
      }
      break;

    case SCR_LOOK:
      if (item < LK_IT_FLASH) {
        cfg_set_str("mode", item == 1 ? "quad" : "wiggle");
        toast(item == 1 ? "QUAD" : "WIGGLE");
        /* WIGGLE has fewer items than QUAD, so a focus parked on the TARGET
         * row has just stopped existing. Left alone it draws nowhere and the
         * next key press acts on nothing. */
        if (s_focus[SCR_LOOK] >= item_count(SCR_LOOK)) s_focus[SCR_LOOK] = 0;
      } else if (item < LK_IT_PREV) {
        /* Never reached with no flash: the column is not drawn or hit. */
        if (capture_has_flash()) cfg_set_str("shoot.flashMode", FLASH_ORDER_BY_INDEX[item - LK_IT_FLASH]);
      } else if (item <= LK_IT_NEXT) {
        look_step(item == LK_IT_NEXT ? 1 : -1);
      } else if (item < LK_IT_TARGET) {
        look_set_mono(item == LK_IT_COLOR + 1);
        toast(item == LK_IT_COLOR + 1 ? "B&W" : "COLOUR");
      } else if (item < LK_IT_COUNT) {
        /* Which camera the next look lands on. Nothing is written here: it
         * changes what the picker above is describing, and pressing it must
         * not overwrite four slots by itself. The item is a drawn position;
         * the value is what that position means for this hand. */
        s_look_target = lk_target_of_seg(item - LK_IT_TARGET);
      }
      break;

    case SCR_GALLERY:
      if (item == G_IT_PREV) { gallery_turn(-1); break; }
      if (item == G_IT_NEXT) { gallery_turn(1); break; }
      if (item >= 0 && item < GALLERY_PAGE) {
        const gallery_item_t *slots = gallery_slots();
        if (slots[item].state == TILE_EMPTY) break;
        /* The card was busy, so nothing was decoded. Stay on the gallery and
         * say why rather than opening an empty photograph screen that looks
         * like a lost capture. */
        if (!photo_open(&slots[item])) {
          toast("Card busy. Try again");
          audio_warning();
          break;
        }
        s_focus[SCR_PHOTO] = P_IT_DELETE;
        go(SCR_PHOTO, MOTION_OPEN_MS);
        return;
      }
      break;

    case SCR_PHOTO:
      if (item == P_IT_DELETE) {
        dialog_open(DLG_DELETE);
      } else if (item == P_IT_FAV) {
        photo_toggle_favourite();
      } else if (item == P_IT_ROLL) {
        photo_send_to_roll();
      } else if (item == P_IT_PREV || item == P_IT_NEXT) {
        photo_step(item == P_IT_NEXT ? 1 : -1);
      }
      break;

    case SCR_SETTINGS:
      if (item >= 0 && item < settings_rows()) { go(SET_DEST[item], MOTION_OPEN_MS); return; }
      break;

    case SCR_DISPLAY: {
      /* One table again, and one write. The setting each row owns is named
       * beside the row rather than in a chain of index ranges here, so the
       * four cannot get out of step with the four bands that were drawn. */
      static const char *const DSP_PATH[DSP_ROWS] = {"body.autoDimS", "body.sleepS",
                                                     "shoot.displayAfterShotS",
                                                     "body.camIdleTimeoutS", "shoot.attachedLight"};
      for (int r = 0; r < DSP_ROWS; r++) {
        const int rel = band_rel(item, DSP_ROW[r].base, DSP_ROW[r].count);
        if (rel < 0) continue;
        /* ATTACHED LIGHT is a bool in the config, OFF / ON on the band. */
        if (DSP_ROW[r].base == DSP_IT_LIGHT) cfg_set_bool(DSP_PATH[r], DSP_ROW[r].values[rel] != 0);
        else cfg_set_int(DSP_PATH[r], DSP_ROW[r].values[rel]);
        break;
      }
      break;
    }

    case SCR_SOUND:
      if (item == SN_IT_PREV || item == SN_IT_NEXT) snd_step(item == SN_IT_NEXT ? 1 : -1);
      else if (item == SN_IT_SHUTTER)
        cfg_set_bool("body.sounds.save", !config_bool("body.sounds.save", true));
      else if (item == SN_IT_BUTTON)
        cfg_set_bool("body.sounds.ui", !config_bool("body.sounds.ui", true));
      else if (item >= SN_IT_VOL && item < SN_IT_COUNT)
        cfg_set_int("shoot.volume", VOL_LEVEL[item - SN_IT_VOL]);
      break;

    case SCR_STORAGE:
      /* Both go through the same confirm as FORMAT and RESTART: focus starts
       * on CANCEL, and the go button is the destructive one. A wipe already
       * running takes neither press - there is nothing useful a second
       * DELETE ALL could mean. */
      if (gallery_deleting()) break;
      if (item == ST_IT_DELETE_ALL) {
        if (gallery_media_count() <= 0) {
          toast("No photos on the card");
          break;
        }
        dialog_open(DLG_DELETE_ALL);
      }
      if (item == ST_IT_FORMAT) {
        if (!sd_status()->present) {
          toast("No card in the slot");
          break;
        }
        dialog_open(DLG_FORMAT);
      }
      break;

    case SCR_CONNECTION:
      if (item == CN_IT_TZ_MINUS || item == CN_IT_TZ_PLUS) {
        clock_set_offset(clock_offset_min() + (item == CN_IT_TZ_PLUS ? 30 : -30));
      }
      break;

    case SCR_STATUS:
      if (item == STS_IT_REMEASURE) {
        /* Clear the result; the next photograph measures, exactly as the first
         * did. The condition comes back on the next scan, which is the
         * screen's own way of saying it took. */
        cfg_set_bool("body.calibration.done", false);
        toast("The next photo measures the cameras");
      }
      if (item == STS_IT_RESTART_CAMS) cams_restart();
      break;

    case SCR_POWER:
      if (item == PW_IT_RESTART) { dialog_open(DLG_RESTART); break; }
      if (item == PW_IT_SHUTDOWN) toast("Hold the power slide to switch off");
      if (item == PW_IT_RESET) { dialog_open(DLG_FACTORY); break; }
      break;

    default: break;
  }

  s_pressed = -1;
  ui_render(render_screen, NULL);
}

/* ------------------------------------------------------------------ */
/* The shutter                                                         */
/* ------------------------------------------------------------------ */

/**
 * One shutter, whichever thing pressed it.
 *
 * The physical key fires on SHOOT and on the untouched review after a shot
 * (handle_button). Anywhere else it opens the finder first. The capture strip
 * reports a running capture over whatever is on the glass. With TIMER 10 S on
 * the bar the press starts the count instead, and the count's end is the
 * capture (timer_poll).
 */
static void fire_shutter(void) {
  if (s_timer_end_us != 0) {
    /* Any press while the timer runs is "no". key_acts() says it first;
     * this keeps a second count from starting over the first. */
    timer_cancel("Timer cancelled");
    return;
  }
  if (s_timer_on) {
    s_timer_end_us = esp_timer_get_time() + (int64_t)TIMER_S * 1000000;
    s_timer_last_s = TIMER_S;
    s_timer_last_q = TIMER_S * 4;
    /* The count's ticks are UI sounds: SOUND's UI OFF silences them too. */
    if (config_bool("body.sounds.ui", true)) audio_tick();
    ui_render(render_screen, NULL);
    return;
  }
  shutter_now();
}

/* The capture itself, with no timer in front of it: a press with the timer
 * off, the count reaching zero, and the press queued behind a save. The
 * report still up is acknowledged here, on the capture path, whichever of
 * the three it is. */
static void shutter_now(void) {
  /*
   * The shutter sound is the capture's, not the key's: it plays only once the
   * pipeline has taken the press (LAND, ui_motion.h). It used to play first,
   * so a refused press sounded like a photograph and then warned, and a press
   * queued behind a save played two shutters for one picture. Refused: the
   * warning alone. Queued: silent now, one shutter when it fires (ui_pass
   * calls back in here). Ignored: silent.
   */
  if (capture_stage() == CAPTURE_DONE) {
    /* The last report is still up (AFTER SHOT is 2 s by default). It is
     * acknowledged here, before the next request: capture.c goes from DONE
     * straight to TRIGGERING, ui_pass never sees IDLE in between, and a
     * stale s_shot_seen_us made the next report play no sound and open no
     * review. */
    capture_ack();
    s_shot_seen_us = 0;
    s_shot_hold = false;
  }
  if (capture_request("shutter")) {
    if (config_bool("body.sounds.save", true)) audio_shutter();
    /* The undo toast belongs to the photograph before; it does not sit over
     * the finder through the next ones. The undo itself runs out on its own
     * clock, as it would have. */
    if (s_toast_long) {
      s_toast[0] = '\0';
      s_toast_long = false;
    }
  } else {
    if (fw_update_busy() || maint_active()) {
      /* The shutter waits for the update: capture.c refuses while a session
       * is open, and maintenance holds the capture lock (#242). Said, because
       * a silent shutter reads as broken. */
      toast("Updating. Keep the camera on.");
      audio_warning();
      klog("P4", "shutter refused - an update is running");
      ui_render(render_screen, NULL);
    } else if (!capture_ready()) {
      /* Not "a capture is already running", which is what this used to say to
       * a body whose capture pipeline never started (#210). */
      toast("Cameras did not start. Restart KINO");
      audio_warning();
      klog("P4", "shutter refused - the capture pipeline did not start");
      ui_render(render_screen, NULL);
    } else if (capture_stage() != CAPTURE_IDLE && !s_shot_queued) {
      /* A second press while saving is not a mistake to swallow: it fires
       * the moment the report lands, and the banner says so meanwhile. */
      s_shot_queued = true;
      klog("P4", "shutter while saving - next shot queued");
      ui_render(render_screen, NULL);
    } else {
      klog("P4", "shutter ignored - a capture is already running");
    }
  }
}

static void timer_poll(void) {
  if (s_timer_end_us == 0) return;
  if (s_screen != SCR_SHOOT) {
    /* Said, not silent: the person walking into the picture has to learn
     * from the screen that nothing is coming. */
    timer_cancel("Timer cancelled");
    return;
  }
  const int64_t left = s_timer_end_us - esp_timer_get_time();
  if (left <= 0) {
    s_timer_end_us = 0;
    shutter_now();
    return;
  }
  const int secs = (int)((left + 999999) / 1000000);
  const int q = (int)((left + 249999) / 250000);
  /* A tick a second, then four a second for the last three. */
  const bool tick = secs != s_timer_last_s || (secs <= 3 && q != s_timer_last_q);
  s_timer_last_q = q;
  if (tick) {
    s_timer_last_s = secs;
    if (config_bool("body.sounds.ui", true)) audio_tick();
    ui_render(render_screen, NULL);
  }
}

/**
 * Acknowledge a held capture report.
 *
 * shoot.displayAfterShotS = -1 means the report stays until a person dismisses
 * it, so a touch or a key press is the acknowledgement and does nothing else -
 * the same rule the wake gesture follows, for the same reason: the input that
 * clears something off the screen must not also act on what was under it.
 *
 * Returns true when there was a held report, so the caller can swallow the
 * press it just consumed.
 */
static bool shot_hold_ack(void) {
  if (!s_shot_hold) return false;
  s_shot_hold = false;
  capture_ack();
  s_shot_seen_us = 0;
  if (s_screen == SCR_GALLERY) gallery_refresh();
  ui_render(render_screen, NULL);
  return true;
}

/* ------------------------------------------------------------------ */
/* Physical keys, handed to the UI task rather than acted on            */
/*                                                                      */
/* buttons.c calls the handler from its own task - priority 5, no core   */
/* affinity. Everything a press does touches state the UI task owns: go()*/
/* redraws the canvas, takes a gfx_snapshot() and runs a gfx_dissolve(), */
/* which the ui task is doing at the same moment on CPU1. Two writers on */
/* one canvas and two callers into the compositor is a torn frame at     */
/* best and a PPA transaction started from under another one at worst.   */
/*                                                                      */
/* It has never been seen because board_d4v1.h assigns no button pins, so*/
/* buttons.c reads nothing and the handler is never called. But that     */
/* header promises the opposite: "assign a real pin and the control comes*/
/* alive with no other change". So the fault ships armed, and the first  */
/* harness with a shutter wired to it is what fires it. A queue is the   */
/* whole fix - the press is recorded on the buttons task and acted on by */
/* the task that owns the screen.                                        */
/* ------------------------------------------------------------------ */

typedef struct {
  button_id_t id;
  bool long_press;
} btn_event_t;

/* Length 4: a finger cannot outrun the UI loop's 20 ms period by more than
 * that, and a backlog of stale presses is worse than a dropped one. */
static QueueHandle_t s_btn_q;

/* Runs on the buttons task. Records and returns - no drawing, no capture,
 * no config, nothing that reaches the canvas. */
static void on_button(button_id_t id, bool long_press) {
  if (s_btn_q == NULL) return;
  const btn_event_t ev = {.id = id, .long_press = long_press};
  /* Never blocks. The buttons task is above the UI in priority, so waiting
   * here would hold the debouncer off the pins for as long as the UI is busy
   * presenting a frame. */
  (void)xQueueSend(s_btn_q, &ev, 0);
}

/* From the menu, the shutter opens the viewfinder rather than taking a
 * photograph of the inside of a bag. From the viewfinder it captures. That is
 * the safest camera-like reading of a single-stage button. On the review after
 * a shot, while its clock runs, it captures and the finder slides back in.
 *
 * Called only from ui_task, via the queue above, through handle_button(). */
/* #282: the shutter held SHUTTER_OFF_MS sleeps the body. Armed on a down
 * edge that did not take a photograph; a press on the finder has spent itself
 * on one, and a hold after it is somebody holding the camera still. */
#define SHUTTER_OFF_MS 2000
static bool s_off_armed;
static int64_t s_off_down_us;
static volatile bool s_off_host; /* UI_KEY shutter long, from the bench */

static void shutter_off_check(void) {
  if (!s_off_armed) {
    s_off_host = false;
    return;
  }
  const bool held = button_held(BTN_SHUTTER);
  if (!held && !s_off_host) {
    /* Let go, unless the down edge is still inside the debounce of a real
     * key: a host press has no key under it at all. */
    if (esp_timer_get_time() - s_off_down_us > 100000) s_off_armed = false;
    return;
  }
  if (s_off_host || esp_timer_get_time() - s_off_down_us >= (int64_t)SHUTTER_OFF_MS * 1000) {
    s_off_armed = false;
    s_off_host = false;
    power_sleep_force();
  }
}

static void key_acts(const btn_event_t *ev) {
  /* A long press does nothing. Every key acts on its down edge, so by the
   * time buttons.c reports the hold at 600 ms the press has been spent.
   * Acting on it again took a photograph and then armed the self-timer,
   * opened SHOOT and then armed it there, cleared a held report and then
   * armed it, or stepped the flash twice. */
  if (ev->long_press) return;
  if (ev->id == BTN_SHUTTER) {
    s_off_armed = s_screen != SCR_SHOOT && s_screen != SCR_PHOTO;
    s_off_down_us = esp_timer_get_time();
  }
  /* A physical key was used: from here on the focus ring is drawn. This is
   * the only place that flips it, matching the contract at s_focus_shown.
   * Only on a body with a key that moves focus: the shutter alone left the
   * gallery's surround on the last tile touched. */
  if (UI_FOCUS_VISIBLE) s_focus_shown = true;
  /* While the self-timer counts, any key is "no", FN included: the caption
   * says PRESS TO CANCEL. Before the held report's ack, so under HOLD a report
   * that landed during the count does not eat the cancel; the report stays up
   * for the next key. */
  if (s_timer_end_us != 0) {
    timer_cancel("Timer cancelled");
    return;
  }
  /* A held report is dismissed by the next key, and that key does nothing
   * else. Before the FN and shutter branches, so a press cannot both clear the
   * report and fire the next photograph. */
  if (shot_hold_ack()) return;
  if (ev->id == BTN_FN) {
    flash_cycle();
    return;
  }
  if (ev->id != BTN_SHUTTER) return;
  if (s_screen == SCR_PHOTO && s_review_from_shot && s_first_review_us != 0 && s_review_span_us != 0 &&
      s_dialog == DLG_NONE) {
    /*
     * The review after a shot, still on its clock and untouched: the shutter
     * is the next photograph, not only a way back to the finder. It fires
     * first, so the press is as quick as one on SHOOT and anything it says
     * is drawn before the move owns the panel; then the finder slides back
     * in. HOLD (span 0) keeps its rule: the first press acknowledges, the
     * next opens the finder. A finger on the review clears the clock, and
     * the press goes back to only opening the finder. With TIMER 10 S on,
     * the press starts the count, and it runs on the finder it slides to.
     */
    s_first_review_us = 0;
    fire_shutter();
    go(SCR_SHOOT, MOTION_BACK_MS);
    return;
  }
  if (s_screen != SCR_SHOOT) {
    /* No present here: go() starts the move, it does not run it, and the
     * canvas is holding the destination the move is about to reveal. Pushing
     * it to the panel now would show the end of the transition before its
     * first frame. */
    go(SCR_SHOOT, MOTION_OPEN_MS);
    return;
  }
  fire_shutter();
}

/* A key is a person: a move it starts runs on motion_by_hand(). */
static void handle_button(const btn_event_t *ev) {
  s_by_hand = true;
  key_acts(ev);
  s_by_hand = false;
}

/* Drained once per loop iteration, before anything reads the touch panel: a
 * key press and a tap in the same 20 ms should resolve in the order they
 * arrived, and the key got there first. */
static void drain_buttons(void) {
  if (s_btn_q == NULL) return;
  btn_event_t ev;
  while (xQueueReceive(s_btn_q, &ev, 0) == pdTRUE) handle_button(&ev);
}
