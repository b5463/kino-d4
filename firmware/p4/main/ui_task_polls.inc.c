/* ui.c, part: liveness, ui_boot, first start, undo, storage events, boot bench, sleep-safe state, polls. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Task                                                                */
/* ------------------------------------------------------------------ */

/*
 * The UI task's own pulse. See ui_liveness() in ui.h for why it exists at all.
 *
 * uint32 milliseconds, not the int64 microseconds everything else in this file
 * uses: the reader is another task, a 32-bit aligned load is one instruction on
 * RV32 and an int64 is two, and a torn read of the high word would report an
 * age of days on a perfectly healthy camera. Wraps at 49.7 days of uptime; a
 * body up that long has other problems and other diagnostics.
 *
 * Single writer (ui_task), many readers, no lock. volatile is enough: the only
 * hazard a lock would remove is a reader seeing the pass counter one newer than
 * the timestamp, which changes an age by one loop period.
 */
static volatile uint32_t s_ui_pass;
static volatile uint32_t s_ui_pass_ms;
static volatile bool s_ui_stalled;

void ui_liveness(uint32_t *passes, uint32_t *age_ms, bool *stalled) {
  const uint32_t stamp = s_ui_pass_ms;
  if (passes != NULL) *passes = s_ui_pass;
  if (stalled != NULL) *stalled = s_ui_stalled;
  if (age_ms != NULL) {
    /* 0 rather than the whole uptime before the first pass: a camera whose UI
     * has not started yet must not read as a UI that has been gone since boot. */
    *age_ms = stamp == 0 ? 0 : (uint32_t)(esp_timer_get_time() / 1000) - stamp;
  }
}

/* The boot, once: the start, which lands on the menu (anim_tick()). */
static void ui_boot(void) {
  scrim_pie_check();
  anim_start_boot();
}

/*
 * The one thing a fresh body says on its own: what to do first. A camera out
 * of the box boots to a menu with "Cameras not measured" three screens deep
 * in STATUS; this puts the first step in front of the person holding it,
 * once. `body.firstRunSeen` is a firmware-only config key like `body.hand`.
 */
static void first_start_note(void) {
  if (!config_bool("body.firstRunSeen", false)) {
    cfg_set_bool("body.firstRunSeen", true);
    cfg_set_str("body.lastVersion", KINO_FW_VERSION);
    dialog_open(DLG_WELCOME);
    ui_render(render_screen, NULL);
    return;
  }
  /* The first boot after an update says so, once. body.lastVersion is a
   * firmware-only key like firstRunSeen; a body that never had it is on its
   * first updated boot, which is true. */
  if (strcmp(config_str("body.lastVersion", ""), KINO_FW_VERSION) != 0) {
    cfg_set_str("body.lastVersion", KINO_FW_VERSION);
    dialog_open(DLG_UPDATED);
    ui_render(render_screen, NULL);
  }
}

/*
 * Every photograph plays back as the wiggle it is, for the AFTER SHOT time.
 * The review hold used to show a still, and a still of a four-lens
 * photograph shows nothing of what was bought; one loop of the motion does.
 * Then back to SHOOT on its own (HOLD stays until a finger moves it), unless
 * a finger got there first.
 */
static void first_review_open(const capture_report_t *r) {
  gallery_item_t it;
  memset(&it, 0, sizeof it);
  snprintf(it.id, sizeof it.id, "%s", r->uuid);
  snprintf(it.label, sizeof it.label, "%s", r->id);
  snprintf(it.mode, sizeof it.mode, "%s", r->mode);
  it.frames = r->stored;
  /* What gallery.c would read back from the card for this capture: a lens
   * whose frame was stored has its file, and META says partial when fewer
   * were stored than were online. Left at zero, PHOTO drew every lens of a
   * good shot as not asked. */
  it.partial = r->stored < r->online;
  for (int i = 0; i < CAPTURE_CAMS && i < 4; i++)
    if (r->ok && r->cam[i].ok) it.have |= (uint8_t)(1u << i);
  it.captured_ms = r->captured_at_ms;
  if (!photo_open(&it)) return; /* the card is still busy with it; a still it is */
  /* The lenses this shot asked, which the card does not keep: a lens left
   * out is an outline here as on the strip, and only a lens asked and short
   * counts as MISSING. */
  s_photo_asked = 0;
  for (int i = 0; i < CAPTURE_CAMS && i < 4; i++)
    if (r->cam[i].attempted) s_photo_asked |= (uint8_t)(1u << i);
  s_focus[SCR_PHOTO] = P_IT_DELETE;
  s_first_review_us = esp_timer_get_time();
  s_review_from_shot = true;
  go(SCR_PHOTO, MOTION_OPEN_MS);
}
static void first_review_poll(void) {
  if (s_first_review_us == 0) return;
  if (s_screen != SCR_PHOTO) {
    s_first_review_us = 0;
    return;
  }
  if (s_review_span_us == 0) return; /* HOLD: a finger ends it */
  /* A question on the glass is never carried off to another screen. */
  if (s_dialog != DLG_NONE) return;
  if (esp_timer_get_time() - s_first_review_us < s_review_span_us) return;
  s_first_review_us = 0;
  go(SCR_SHOOT, MOTION_BACK_MS);
}

/* The undo: the folder back where it was, the gallery told, the toast
 * answered. Thirty seconds after the delete, or at the next boot, the trash
 * is emptied for good. */
static void undo_delete(void) {
  if (s_undo_id[0] == '\0' || esp_timer_get_time() > s_undo_until_us) return;
  if (!ui_card_take(2000)) {
    toast("Card busy. Try again");
    return;
  }
  const esp_err_t err = storage_capture_untrash(s_undo_id);
  storage_release(STORAGE_USER_UI);
  if (err == ESP_OK) {
    gallery_note_added(s_undo_id, s_undo_ms > 0 ? (uint64_t)s_undo_ms : 0);
    gallery_refresh();
    toast("Restored");
    audio_done();
  } else {
    toast("Could not restore it");
    audio_warning();
  }
  s_undo_id[0] = '\0';
  ui_render(render_screen, NULL);
}
static void undo_poll(void) {
  if (s_undo_id[0] == '\0' || esp_timer_get_time() <= s_undo_until_us) return;
  if (!ui_card_take(0)) return; /* next pass */
  storage_trash_purge();
  storage_release(STORAGE_USER_UI);
  s_undo_id[0] = '\0';
}
static bool undo_hit(int x, int y) {
  if (s_undo_id[0] == '\0' || s_toast[0] == '\0' || toast_expired()) return false;
  int tx, ty, tw, th;
  toast_rect(&tx, &ty, &tw, &th);
  /* Slop a toast near the top edge would lose off the glass is added
   * below, so the box stays 52 px. */
  int y0 = ty - 8, h = th + 16;
  if (y0 < 0) {
    h -= y0;
    y0 = 0;
  }
  return in(x, y, tx - 8, y0, tw + 16, h);
}

/* What the card watcher saw, said on the screen it happened under. */
static void storage_events_poll(void) {
  storage_event_t ev;
  while (storage_watch_take(&ev)) {
    /* The mount read the figures already (card_mount()); this task does not
     * wait on the card for them (#248). */
    storage_status_t sd;
    storage_get_status_cached(&sd);
    gallery_refresh();
    if (ev == STORAGE_EV_MOUNTED) {
      /* In a sentence, not the bars' capitals: "Card ready, 4871 SHOTS". */
      const int left = (int)(sd.free_bytes / COND_SHOT_BYTES);
      char line[48];
      if (left > 0) snprintf(line, sizeof line, "Card ready, %d left", left);
      else snprintf(line, sizeof line, "Card full. Delete photos");
      toast(line);
      audio_done();
    } else {
      toast("Card taken out. Photos cannot be saved");
      audio_warning();
    }
    conditions_scan(s_cams, lens_grace());
    ui_render(render_screen, NULL);
  }
}

/* The figures a boot leaves in the ring for the bench: what internal SRAM is
 * left, and - with UI_BOOT_BENCH - what each screen costs to draw. */
#ifndef UI_BOOT_BENCH
#define UI_BOOT_BENCH 0
#endif
static void boot_bench(void) {
  /* Internal SRAM is the pool this board runs out of first (#162). The
   * recovery reserve's 2/2 says whether it fitted; this says by how much. */
  klog("P4", "internal heap: %lu KB free, %lu KB minimum since boot",
       (unsigned long)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
       (unsigned long)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));

#if UI_BOOT_BENCH
  /* What each screen costs to draw through the tile pass, for the ring. The
   * moves are drawn from these, so a slow one here is a slow move. Nothing
   * is shown; the menu is already up. */
  {
    const screen_t keep = s_screen;
    char line[160];
    int n = 0;
    for (int i = 0; i < 6; i++) {
      s_screen = MENU_DEST[i];
      const int64_t r0 = esp_timer_get_time();
      dl_begin();
      render_screen(NULL);
      const bool ok = dl_end();
      const uint32_t rec = (uint32_t)(esp_timer_get_time() - r0);
      const uint32_t us = ok ? gfx_measure_draw_us(dl_replay, NULL) : gfx_measure_draw_us(render_screen, NULL);
      if (i == 3) { klog("P4", "tile draw ms (record+replay/cmds): %s", line); n = 0; }
      n += snprintf(line + n, sizeof line - (size_t)n, "%s%s %lu.%lu+%lu.%lu/%d", i && i != 3 ? ", " : "",
                    MENU_LABEL[i], (unsigned long)(rec / 1000), (unsigned long)(rec / 100 % 10),
                    (unsigned long)(us / 1000), (unsigned long)(us / 100 % 10), s_dl.n);
    }
    s_screen = keep;
    klog("P4", "tile draw ms (record+replay/cmds): %s", line);
#if UI_DRAW_PROFILE
    s_screen = SCR_MENU;
    dl_profile("menu", render_screen, NULL);
    s_screen = SCR_GALLERY;
    dl_profile("gallery", render_screen, NULL);
    s_screen = SCR_LOOK;
    dl_profile("look", render_screen, NULL);
    s_screen = keep;
#endif
    s_anim.row = 2;
    s_anim.card = SCR_GALLERY;
    s_anim.opening = true;
    n = 0;
    for (int i = 0; i < 3; i++) {
      float t = i == 0 ? 0.15f : i == 1 ? 0.5f : 0.9f;
      const int64_t r0 = esp_timer_get_time();
      dl_begin();
      render_open(&t);
      const bool ok = dl_end();
      const uint32_t rec = (uint32_t)(esp_timer_get_time() - r0);
      const uint32_t us = ok ? gfx_measure_draw_us(dl_replay, NULL) : gfx_measure_draw_us(render_open, &t);
      n += snprintf(line + n, sizeof line - (size_t)n, "%st=%d.%02d %lu.%lu+%lu.%lu/%d", i ? ", " : "",
                    (int)t, (int)(t * 100) % 100, (unsigned long)(rec / 1000),
                    (unsigned long)(rec / 100 % 10), (unsigned long)(us / 1000),
                    (unsigned long)(us / 100 % 10), s_dl.n);
    }
    klog("P4", "open GALLERY frame draw ms: %s", line);
#if UI_DRAW_PROFILE
    float t15 = 0.15f;
    dl_profile("open t=0.15", render_open, &t15);
#endif
    /* The start, from the state it left: a frame of the hold under the mark
     * and one half way through the build, the busiest the start draws. */
    {
      const int16_t keep_exit = s_anim.st_exit;
      const bool keep_quick = s_anim.st_quick;
      if (s_anim.st_exit < 0) s_anim.st_exit = 1500;
      s_anim.st_quick = false;
      int32_t at[2] = {s_anim.st_exit - 300, s_anim.st_exit + 600};
      n = 0;
      for (int i = 0; i < 2; i++) {
        const int64_t r0 = esp_timer_get_time();
        dl_begin();
        render_start(&at[i]);
        const bool ok = dl_end();
        const uint32_t rec = (uint32_t)(esp_timer_get_time() - r0);
        const uint32_t us = ok ? gfx_measure_draw_us(dl_replay, NULL) : gfx_measure_draw_us(render_start, &at[i]);
        n += snprintf(line + n, sizeof line - (size_t)n, "%s%s %lu.%lu+%lu.%lu/%d", i ? ", " : "",
                      i ? "build" : "hold", (unsigned long)(rec / 1000), (unsigned long)(rec / 100 % 10),
                      (unsigned long)(us / 1000), (unsigned long)(us / 100 % 10), s_dl.n);
      }
      klog("P4", "start frame draw ms: %s", line);
#if UI_DRAW_PROFILE
      dl_profile("start hold", render_start, &at[0]);
      dl_profile("start build", render_start, &at[1]);
#endif
      s_anim.st_exit = keep_exit;
      s_anim.st_quick = keep_quick;
    }
    /* SETTINGS -> STORAGE, the slide, reported like a move. On 2026-09-21 the
     * compositor loop it replaced measured 28 fps here and the same frames
     * drawn through the tiles 41. */
    {
      s_screen = SCR_SETTINGS;
      gfx_render_canvas(render_screen, NULL);
      gfx_snapshot();
      s_screen = SCR_STORAGE;
      anim_start_slide(SCR_STORAGE, true, 400);
      while (anim_active()) anim_tick();
      s_screen = keep;
    }
  }
#endif
}

/*
 * After a sleep, a safe place to wake to (#247).
 *
 * A camera that went to sleep in a bag on FORMAT's question, or on LOOK with a
 * thumb near QUAD, woke on the same question under a thumb that only meant to
 * wake it. So when the panel goes dark: an open dialog closes with its safe
 * answer - the cancel row, never dialog_commit() - and the SETTINGS subtree,
 * POWER and LOOK go back to the menu, with the menu's focus on the row that
 * led there. SHOOT, MENU, GALLERY, PHOTO and ROLL stay: they are where a
 * person picks up from. The two notes stay open: they ask nothing, the wake
 * touch presses nothing (power_wake_gesture()), and first_start_note() has
 * already marked them seen, so a note closed here would never come back - a
 * fresh camera put down unread would lose its first step. A note over a
 * screen that moves stays over the menu. Done while the panel is dark, so
 * the wake's lift is the first frame of the new place and nothing moves on
 * the glass.
 */
static void sleep_safe_state(void) {
  const dialog_t d = s_dialog;
  const bool note = d == DLG_WELCOME || d == DLG_UPDATED;
  if (!note) {
    s_dialog = DLG_NONE;
    s_dlg_focus = 0;
  }
  const screen_t from = s_screen;
  /* A passphrase half typed does not wait in RAM for the wake: this leaves
   * the keyboard without go(), which is what wipes it everywhere else. */
  if (from == SCR_WIFI_KEY) kb_wipe();
  screen_t top = from;
  while (SCREEN_PARENT[top] != SCR_MENU && SCREEN_PARENT[top] != top) top = SCREEN_PARENT[top];
  const bool home = top == SCR_SETTINGS || top == SCR_POWER || top == SCR_LOOK;
  if (home) {
    const int row = menu_item_of(top);
    if (row >= 0) s_focus[SCR_MENU] = row;
    s_look_from_shoot = false;
    s_status_from = SCR_COUNT;
    s_screen = SCR_MENU;
  }
  s_pressed = -1;
  if ((d != DLG_NONE && !note) || home)
    klog("P4", "sleep: dialog %d closed, screen %d -> %d", (int)(note ? DLG_NONE : d), (int)from, (int)s_screen);
}

/*
 * The loop's carry-over state, which used to be ui_task's locals.
 *
 * One pass of the loop is a function, ui_pass(), and the task below is the
 * trivial `for (;;) vTaskDelay(ui_pass())`. That is what lets a host drive
 * the same pass from its own scheduler: KINO Twin runs this file's real
 * screens in a browser (firmware/p4/twin_ui) the way host_preview renders
 * them, and a task that never returns cannot be stepped. Nothing about the
 * camera changed: the body, its ordering and its sleeps are exactly what they
 * were, and every `continue` became `return <the delay it used to sleep>`.
 * The names are kept so the body reads as it did.
 */
static int held = -1;
static int64_t s_ui_report_us = 0;
static uint32_t s_ui_last_frames = 0;
static ui_health_t health = {0};
static int64_t wake_since_us = 0;
static bool was_asleep = false;
/* True from the touch that dismissed a held report until that finger lifts,
 * so the dismissal does not also press whatever was underneath it. Also set
 * by the palm rules below, for the same reason. */
static bool swallow_touch = false;
/* Whether the last pass saw a contact, so a contact that lands can be told
 * from one that was already resting (the self-timer cancel). */
static bool s_touch_was_down = false;
/* Where and when the current contact landed, for the drift and hold rules
 * (pure_tap_check()). */
static int s_down_x, s_down_y;
static int64_t s_down_us;
#define TOUCH_DRIFT 40
/* A contact that landed on PHOTO's well, watched as a swipe until it lifts
 * (#247): where it landed and where it was last seen. While it is down it
 * presses nothing, so a swipe that ends over a button fires no tap. */
static struct {
  bool on;
  int16_t x0, y0, x, y;
} s_swipe;
/* The camera's mark is on the panel because sleep is coming (power.c asked).
 * Touches are swallowed while it is, and the screen is redrawn when the sleep
 * is called off or over. */
static bool s_sleep_mark = false;
static int s_sleep_stage; /* the mark's visibility last drawn, -1 before the first */
static int s_sleep_dim0;  /* the dim level the wind-down started from */
static int64_t s_sleep_mark_us;
#define SLEEP_DARK_K 245     /* the picture's scrim at the end of its darkening: the ground */
#define SLEEP_OUT_US (MOTION_SLEEP_OUT_MS * 1000)   /* the picture darkening */
#define SLEEP_IN_US (MOTION_SLEEP_IN_MS * 1000)     /* the mark fading in */
#define SLEEP_HOLD_US (MOTION_SLEEP_HOLD_MS * 1000) /* the mark and the line, still */
#define SLEEP_FADE_US (MOTION_SLEEP_FADE_MS * 1000) /* the mark fading out; power.c cuts the light at SLEEP_WIND_MS */

/*
 * The scrim and the sleep mark `t_us` into a lift (s_lift_*). Pure: ui_pass
 * steps it, host_preview draws frames from it.
 *
 * The scrim comes off on motion_ease_out, from k0 to 0. With a mark still on
 * the glass (mark0 > 0, a sleep called off after its mark came up) the mark
 * leaves first, over MOTION_WAKE_MARK_MS with the picture still under the
 * full scrim, and the picture comes up in what is left - so neither the mark
 * nor the picture ever appears or goes in one frame.
 */
static void lift_at(int64_t t_us, int32_t span_ms, int k0, int mark0, int *k, int *mark) {
  float t = span_ms > 0 ? (float)t_us / ((float)span_ms * 1000.0f) : 1.0f;
  if (t < 0.0f) t = 0.0f;
  if (t > 1.0f) t = 1.0f;
  *mark = 0;
  if (mark0 > 0) {
    const float split = (float)MOTION_WAKE_MARK_MS / (float)MOTION_WAKE_MS;
    if (t < split) {
      *mark = mark0 - (int)(motion_ease_out(t / split) * (float)mark0 + 0.5f);
      *k = k0;
      return;
    }
    t = (t - split) / (1.0f - split);
  }
  *k = k0 - (int)(motion_ease_out(t) * (float)k0 + 0.5f);
}

/* Start a lift from scrim `k0`, and from a sleep mark at `mark0` (0: none). */
static void lift_start(int k0, int mark0, int32_t span_ms) {
  s_lift_us = gfx_due_us();
  if (s_lift_us == 0) s_lift_us = 1;
  ramp_begin(span_ms == MOTION_UNDIM_MS ? RAMP_UNDIM : RAMP_WAKE);
  s_lift_ms = span_ms;
  s_lift_k0 = k0;
  s_lift_mark0 = mark0;
  s_dim_k = k0;
  s_lift_mark = mark0;
}

/* Advance a lift by one pass. Repaints when the frame changed and sets *drew,
 * so the SHOOT tail does not draw the same frame twice. True while the lift
 * is still running, so the pass comes straight back. */
static bool lift_step(bool *drew) {
  if (s_lift_us == 0) return false;
  const int64_t t = gfx_due_us() - s_lift_us;
  int k, m;
  lift_at(t, s_lift_ms, s_lift_k0, s_lift_mark0, &k, &m);
  if (k != s_dim_k || m != s_lift_mark) {
    s_dim_k = k;
    s_lift_mark = m;
    ui_render(render_screen, NULL);
    *drew = true;
  }
  if (t >= (int64_t)s_lift_ms * 1000) {
    s_lift_us = 0;
    s_dim_k = 0;
    s_lift_mark = 0;
    ramp_end(s_lift_ms == MOTION_UNDIM_MS ? RAMP_UNDIM : RAMP_WAKE);
    return false;
  }
  return true;
}

/*
 * Whether the dim scrim is drawn now, for power.c's stage `p`.
 *
 * Everywhere but SHOOT it follows the DIM stage. On SHOOT someone is framing
 * and waiting for the moment, and the scrim saves no current (the backlight is
 * a GPIO), so it only took the finder's contrast. There it waits for
 * pure_shoot_dim_due(): PURE_SHOOT_DIM_LEAD_S before the sleep, never with
 * sleep off. power.c still reports DIM at body.autoDimS, so KDP says "dim"
 * while SHOOT draws none.
 */
static bool dim_drawn(const power_state_t *p) {
  if (p->stage != POWER_DIM) return false;
  if (s_screen != SCR_SHOOT) return true;
  return pure_shoot_dim_due(p->idle_s, config_int("body.autoDimS", 30), config_int("body.sleepS", 120));
}

/** One pass of the UI loop. Returns how long the task sleeps before the next. */
/* The update banner, repainted when its percent or its target changes and
 * once more when the session closes. SHOOT repaints on its own clock; a
 * finger, a move or the sleep own the frame, and the next pass catches up. */
static void update_poll(void) {
  static int drawn = -1;
  fw_target_t target = FW_T_P4;
  int pct = 0;
  const int key = fw_update_progress(&target, &pct) ? (int)target * 1000 + pct
                  : maint_active()                    ? -2
                                                      : -1;
  if (key == drawn) return;
  if (s_screen == SCR_SHOOT) {
    drawn = key;
    return;
  }
  power_state_t ps;
  power_get(&ps);
  if (held != -1 || anim_active() || s_sleep_mark || power_sleep_pending() ||
      ps.stage == POWER_ASLEEP)
    return;
  drawn = key;
  ui_render(render_screen, NULL);
}

/* An open question's content, repainted when it changes (#247): DELETE's
 * tile decoded or dropped, an erasure's count arriving or going. The room was
 * fixed at the open (dialog_open()), so the repaint fills it and moves no row.
 * Nothing is repainted on the pass a question opens: the open drew it. A
 * finger, a move or the sleep own the frame, and the next pass catches up. */
static void dlg_content_poll(void) {
  static int open = DLG_NONE;
  static int drawn;
  int n = 0;
  const int key = s_dialog == DLG_DELETE ? (dlg_thumb_on() && photo_thumb() != NULL)
                  : dlg_count(&n)        ? n
                                         : -1;
  if ((int)s_dialog != open) {
    open = (int)s_dialog;
    drawn = key;
    return;
  }
  if (s_dialog == DLG_NONE || key == drawn) return;
  power_state_t ps;
  power_get(&ps);
  if (held != -1 || anim_active() || s_sleep_mark || power_sleep_pending() ||
      ps.stage == POWER_ASLEEP)
    return;
  drawn = key;
  ui_render(render_screen, NULL);
}
