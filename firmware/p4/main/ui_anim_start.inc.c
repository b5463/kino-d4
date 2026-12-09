/* ui.c, part: the start's state machine, move starts, anim_tick, power-down. Included by ui.c only. */

/* How long this build runs: the whole of it, or what a finger left. */
static int32_t start_build_ms(void) { return s_anim.st_quick ? MOTION_START_CUT_MS : MOTION_START_BUILD_MS; }

/* When the build ends, from the first frame; INT32_MAX before it starts. */
static int32_t start_end_ms(void) {
  return s_anim.st_exit < 0 ? INT32_MAX : s_anim.st_exit + start_build_ms();
}

/**
 * How far cell k is filled at `ms`, 0..1: from its turn, over
 * MOTION_START_CELL_IN_MS, or faster when less of the build is left, never
 * under MOTION_START_LATE_FILL_MS for a camera heard during the build. No
 * heard camera's turn falls on or after the build's last frame:
 * start_hear() and start_input() pull it inside.
 */
static float start_cell_k(int k, int32_t ms) {
  const int32_t at = s_anim.st_fill[k];
  if (at < 0 || ms <= at) return 0.0f;
  const int32_t left = start_end_ms() - at;
  const int32_t dur = left < MOTION_START_CELL_IN_MS ? left : MOTION_START_CELL_IN_MS;
  if (dur <= 0) return 0.0f;
  return span01((float)ms, (float)at, (float)(at + dur));
}

/** The cells drawn filled at `ms`, bit k for CAM(k+1). */
static uint8_t start_shown(int32_t ms) {
  uint8_t m = 0;
  for (int k = 0; k < 4; k++)
    if (start_cell_k(k, ms) > 0.0f) m |= (uint8_t)(1u << k);
  return m;
}

/*
 * The start's wait, MOTION_START_WAIT_MS from its first frame. Inside it a
 * lens that has not answered is still booting, not down: the conditions do
 * not call it down (conditions_scan()). A full start ends after the wait and
 * never sees this; a start cut by a finger or a key lands the menu inside it,
 * and the card says nothing wrong until a lens is late. Its own clock, not
 * s_anim.start_us, which the next move overwrites. 8 bytes.
 */
static int64_t s_start_from_us;
static bool lens_grace(void) {
  if (s_start_from_us == 0) return false;
  const int64_t d = esp_timer_get_time() - s_start_from_us;
  return d >= 0 && d < (int64_t)MOTION_START_WAIT_MS * 1000;
}

/*
 * The menu card reads s_cams and the conditions, and the start lands on the
 * card, so they have to say what the start drew: a camera filled on the
 * glass is online on the card and in its status line, one left an outline is
 * not. Only `online` is written. The rest of each struct waits for the first
 * cams_refresh() after the start, which conditions_scan() does not need: it
 * reads `online`, and the firmware only from a camera with one.
 */
static void start_tell(uint8_t shown) {
  if (shown == s_anim.st_told) return;
  s_anim.st_told = shown;
  for (int i = 0; i < 4; i++) s_cams[i].online = (shown >> i) & 1u;
  conditions_scan(s_cams, lens_grace());
}

/*
 * What the cameras said, read before the frame and never in it.
 *
 * camlink_online_mask() is one atomic byte: no channel lock, so a dead node
 * whose HELLO holds its lock cannot stall the frame. A camera seen for the
 * first time gets its turn to fill: when it answered, but not before
 * MOTION_START_CELL_FROM_MS and not within MOTION_START_CELL_GAP_MS of a
 * turn already given, so four that answer at once still fill one by one,
 * slot order breaking the tie.
 */
static void start_hear(int32_t ms) {
  const uint8_t on = camlink_online_mask();
  for (int i = 0; i < 4; i++) {
    if (s_anim.st_seen[i] >= 0 || !(on & (1u << i))) continue;
    int32_t at = ms > MOTION_START_CELL_FROM_MS ? ms : MOTION_START_CELL_FROM_MS;
    for (int j = 0; j < 4; j++)
      if (s_anim.st_fill[j] >= 0 && s_anim.st_fill[j] + MOTION_START_CELL_GAP_MS > at)
        at = s_anim.st_fill[j] + MOTION_START_CELL_GAP_MS;
    /* Heard during the build: the cell still opens, and lands filled. Its
     * turn comes at least MOTION_START_LATE_FILL_MS before the build ends
     * and never before the frame it was heard on. Heard later than that, it
     * is not heard by the start: it lands an outline and the menu's next
     * cams_refresh() fills it, rather than a cell that pops in one frame. */
    if (s_anim.st_exit >= 0) {
      const int32_t last = start_end_ms() - MOTION_START_LATE_FILL_MS;
      if (ms > last) continue;
      if (at > last) at = last;
    }
    s_anim.st_seen[i] = (int16_t)ms;
    s_anim.st_fill[i] = (int16_t)(at < 30000 ? at : 30000);
  }
}

/* The cameras heard so far, bit i for CAM(i+1). */
static uint8_t start_heard(void) {
  uint8_t m = 0;
  for (int i = 0; i < 4; i++)
    if (s_anim.st_seen[i] >= 0) m |= (uint8_t)(1u << i);
  return m;
}

/*
 * When the build begins: the last cell in and settled, or the wait over. A
 * camera heard just before the wait ends does not push the build past it:
 * the build starts by WAIT + MISSING + SETTLE whatever is still filling, and
 * a cell still filling finishes inside the travel.
 */
static void start_decide(int32_t ms) {
  if (s_anim.st_exit >= 0) return;
  uint8_t unseen = 0;
  int32_t last = 0;
  for (int i = 0; i < 4; i++) {
    if (s_anim.st_fill[i] < 0) unseen |= (uint8_t)(1u << i);
    else if (s_anim.st_fill[i] + MOTION_START_CELL_IN_MS > last) last = s_anim.st_fill[i] + MOTION_START_CELL_IN_MS;
  }
  int32_t go_at = -1;
  if (unseen == 0) {
    go_at = last + MOTION_START_SETTLE_MS;
    if (go_at < MOTION_START_MIN_HOLD_MS) go_at = MOTION_START_MIN_HOLD_MS;
  } else if (ms >= MOTION_START_WAIT_MS) {
    if (s_anim.st_missing == 0) s_anim.st_missing = unseen;
    go_at = MOTION_START_WAIT_MS + MOTION_START_MISSING_MS + MOTION_START_SETTLE_MS;
  }
  const int32_t cap = MOTION_START_WAIT_MS + MOTION_START_MISSING_MS + MOTION_START_SETTLE_MS;
  if (go_at > cap) go_at = cap;
  if (go_at >= 0 && ms >= go_at) s_anim.st_exit = (int16_t)ms;
}

static void anim_start_boot(void) {
  s_anim.kind = ANIM_START;
  s_anim.by_hand = false;
  s_anim.scrim0 = s_anim.scrim_k = 0;
  /* The hand before the first frame. draw_screen() sets it, and the start
   * draws the menu's rows and card without it: a left-handed body built its
   * card on the right and snapped it across when the menu landed. */
  s_right_hand = strcmp(config_str("body.hand", "right"), "left") != 0;
  for (int i = 0; i < 4; i++) s_anim.st_seen[i] = s_anim.st_fill[i] = -1;
  s_anim.st_exit = -1;
  s_anim.st_missing = 0;
  s_anim.st_told = 0xFF;
  s_anim.st_quick = false;
  s_anim.start_us = esp_timer_get_time();
  s_start_from_us = s_anim.start_us;
  gfx_stats(&s_anim.f0, NULL);
  gfx_pass_split(&s_anim.draw0_us, &s_anim.xpose0_us, &s_anim.vsync0_us);
  s_anim.record0_us = s_record_us;
  cadence_for_move();
  anim_phase(0, 0);
}

/*
 * The start is over: the menu as itself, then the bench lines and the
 * first-start note when it is due. `cams` is the cameras the card shows as
 * answering: what the last frame drew, or on a cut, what was heard. A key
 * skips the note: it fires on this same pass, and the note stays due for
 * the next start.
 */
static void start_done(uint8_t cams, bool note) {
  start_tell(cams);
  anim_report("start");
  {
    gfx_cadence_t c;
    gfx_cadence(&c);
    klog("P4", "panel refresh %lu us", (unsigned long)c.period_us);
  }
  klog("P4", "start: lenses answered at %d %d %d %d ms, build at %d ms%s", s_anim.st_seen[0],
       s_anim.st_seen[1], s_anim.st_seen[2], s_anim.st_seen[3], s_anim.st_exit,
       s_anim.st_quick ? ", cut short" : "");
  move_over();
  ui_render(render_screen, NULL);
  boot_bench();
  if (note) first_start_note();
}

/*
 * A finger or a key during the start, from ui_pass(). A key lands the menu
 * now, with the cameras heard so far, and the key fires on this pass. A
 * finger runs what is left of the build in MOTION_START_CUT_MS, every beat in
 * step: every camera heard so far lands filled (a cell whose turn had not
 * come yet fills now, 20 ms apart in slot order), the rest as outlines, the
 * truth at that moment. Returns true when the start is over.
 */
static bool start_input(bool finger, bool key) {
  if (key) {
    klog("P4", "start cut by key");
    start_done(start_heard(), false);
    return true;
  }
  if (finger && !s_anim.st_quick) {
    klog("P4", "start cut by touch");
    const int32_t ms = start_ms();
    if (s_anim.st_exit < 0) {
      s_anim.st_exit = (int16_t)ms;
    } else {
      /* Already building: keep the build's own clock where it is and run
       * the rest at the quicker rate, so nothing on the glass jumps. */
      const int32_t b = ms - s_anim.st_exit;
      s_anim.st_exit = (int16_t)(ms - b * MOTION_START_CUT_MS / MOTION_START_BUILD_MS);
    }
    s_anim.st_quick = true;
    /* Pull every heard camera's turn into what is left of the build, a
     * late fill's length before its end where there is room for one. */
    const int32_t last = start_end_ms() - MOTION_START_LATE_FILL_MS;
    for (int i = 0; i < 4; i++) {
      if (s_anim.st_seen[i] < 0 || s_anim.st_fill[i] <= ms) continue;
      int32_t at = ms + i * 20;
      if (at > last) at = last > ms ? last : ms;
      s_anim.st_fill[i] = (int16_t)at;
    }
  }
  return false;
}

static void anim_start_open(int row, bool opening, screen_t card, int ms) {
  s_anim.kind = ANIM_OPEN;
  s_anim.row = row;
  s_anim.opening = opening;
  s_anim.card = card;
  s_anim.by_hand = s_by_hand;
  s_anim.scrim0 = s_anim.scrim_k = 0; /* go() sets the carry after this */
  /*
   * Two screens are too costly to draw on every frame of a move: SHOOT, whose
   * four panes are remapped pixel by pixel from the finder's tiles (18 ms a
   * frame, the one move still at 30 fps), and GALLERY, whose thumbnails are
   * half a megabyte of PSRAM reads (25 fps). Each is drawn once, here, into
   * the stash, and the move blits the card from that - a frozen finder for
   * 400 ms, which is what the review hold already shows after a shot, and a
   * page of pictures that travels as a picture.
   */
  const bool snap = card == SCR_SHOOT || card == SCR_GALLERY;
  if (snap) {
    const screen_t keep = s_screen;
    s_screen = card;
    gfx_render_stash(render_screen, NULL);
    s_screen = keep;
  }
  /* No stash buffer (its 768 KB of PSRAM was refused at init): the card
   * draws its screen every frame instead of blitting from nothing. */
  s_anim.snap = snap && gfx_stash_px() != NULL;
  s_anim.start_us = esp_timer_get_time();
  gfx_stats(&s_anim.f0, NULL);
  gfx_pass_split(&s_anim.draw0_us, &s_anim.xpose0_us, &s_anim.vsync0_us);
  s_anim.record0_us = s_record_us;
  cadence_for_move();
  anim_phase(0, ms);
}

/*
 * A detail screen arriving beside its parent - SETTINGS to STORAGE, GALLERY
 * to PHOTO, and every way back.
 *
 * This was gfx_slide(): the compositor memcpy'd a whole 800x480 frame out of
 * two PSRAM canvases and rotated it through the PPA in one piece, every
 * frame, in a loop of its own with no UI pass - the last move still going to
 * the panel that way after the open moves and the cascade left it, at 28 fps
 * with the shutter and the touch dead for the duration. The frame drops on
 * the settings screens were this loop. It runs on the animation clock now:
 * the screen leaving is what gfx_snapshot() kept, the one arriving is drawn
 * once into the stash and rotated once (gfx_slide_prepare), and each frame is
 * gfx_slide_show() - two copies in the panel's own orientation. Drawing the
 * same frames through the tiles measured 41 fps; this is the panel's rate.
 * The caller has drawn the leaving screen and snapshotted it; s_screen
 * already names the arriving one.
 */
static void anim_start_slide(screen_t to, bool from_right, int ms) {
  s_anim.kind = ANIM_SLIDE;
  s_anim.card = to;
  s_anim.from_right = from_right;
  s_anim.by_hand = s_by_hand;
  s_anim.scrim0 = s_anim.scrim_k = 0;
  s_anim.snap = true;
  gfx_render_stash(render_screen, NULL);
  gfx_slide_prepare();
  s_anim.start_us = esp_timer_get_time();
  gfx_stats(&s_anim.f0, NULL);
  gfx_pass_split(&s_anim.draw0_us, &s_anim.xpose0_us, &s_anim.vsync0_us);
  s_anim.record0_us = s_record_us;
  cadence_for_move();
  anim_phase(0, ms);
}

/** How far through the current phase, 0..1, clamped. */
static float anim_t(void) {
  if (s_anim.span_ms <= 0) return 1.0f;
  const float t = (float)(gfx_due_us() - s_anim.t0_us) / ((float)s_anim.span_ms * 1000.0f);
  return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}

/**
 * One frame of whatever is running. Returns the ms to wait before the next.
 *
 * Zero means "as soon as the compositor will take one", which on the camera
 * is the panel's own refresh - gfx_present() blocks on it - and in the Twin
 * is one virtual frame. A hold returns real milliseconds, because there is
 * nothing to draw and the only thing being waited for is the clock.
 */
static uint32_t anim_tick(void) {
  const float t = anim_t();
  const bool done = t >= 1.0f;

  switch (s_anim.kind) {
    case ANIM_START: {
      /* A loop that stalled past MOTION_START_LATE_MS (a Twin in a hidden
       * tab, a UI task held) would find start_ms() held at its 30 s cap
       * short of a build end it can no longer reach. Land the menu now with
       * the cameras that answer: a cut, the same as a key. */
      const int64_t raw = (esp_timer_get_time() - s_anim.start_us) / 1000;
      if (raw >= MOTION_START_LATE_MS) {
        const uint8_t on = camlink_online_mask() & 0xFu;
        for (int i = 0; i < 4; i++)
          if (s_anim.st_seen[i] < 0 && (on & (1u << i))) s_anim.st_seen[i] = (int16_t)start_ms();
        klog("P4", "start cut: the loop stalled, %ld ms in", (long)raw);
        start_done(on, true);
        return 0;
      }
      const int32_t ms = start_ms();
      /* Nothing new is heard on the frame the build ends: every camera heard
       * before it has filled by then (start_hear(), start_input()), so the
       * card says what the last frame drew. */
      if (s_anim.st_exit < 0 || ms < start_end_ms()) start_hear(ms);
      start_decide(ms);
      if (s_anim.st_exit >= 0) start_tell(start_shown(ms));
      int32_t at = ms;
      ui_render(render_start, &at);
      const int32_t end = start_end_ms();
      if (ms >= end) start_done(start_shown(end), true);
      return 0;
    }

    case ANIM_OPEN: {
      float p = t;
      if (!s_anim.opening) p = 1.0f - p;
      /* The scrim the move took over (go()), on the move's own clock, set
       * here so open_frame() stays a pure draw of state. */
      if (s_anim.scrim0 > 0) {
        int32_t sms = s_anim.scrim_ms;
        if (sms > s_anim.span_ms) sms = s_anim.span_ms;
        const float te = sms > 0 ? (float)(gfx_due_us() - s_anim.t0_us) / ((float)sms * 1000.0f) : 1.0f;
        s_anim.scrim_k = s_anim.scrim0 - (int)(motion_ease_out(te) * (float)s_anim.scrim0 + 0.5f);
        if (s_anim.scrim_k < 0) s_anim.scrim_k = 0;
      } else {
        s_anim.scrim_k = 0;
      }
      ui_render(render_open, &p);
      if (done) {
        /* The exact end: the destination drawn as itself, not as the move's
         * last frame. Going back, the destination has never been drawn at all. */
        ui_render(render_screen, NULL);
        anim_report(s_anim.opening ? "open move" : "back move");
        move_over();
      }
      return 0;
    }

    case ANIM_SLIDE: {
      /* The arriving screen covers o columns from its edge; the leaving one
       * moves 3/8 as far the other way, the parallax the compositor had. */
      int o = (int)((s_anim.by_hand ? motion_by_hand(t) : ease_ui(t)) * (float)UI_W);
      if (o < 0) o = 0;
      if (o > UI_W) o = UI_W;
      gfx_slide_show(o, (o * 3) / 8, s_anim.from_right);
      if (done) {
        ui_render(render_screen, NULL);
        anim_report(s_anim.from_right ? "slide in" : "slide back");
        move_over();
      }
      return 0;
    }

    default:
      move_over();
      return 0;
  }
}

/* The power-down scrim at `t` (0..1) through its fade: 0 is the mark on the
 * ground, 255 is black. Pure; host_preview draws frames from it. */
static int power_fade_k(float t) { return (int)(motion_smooth(t) * 255.0f + 0.5f); }

/**
 * Power off and restart: the mark, and then the screen letting go of it.
 *
 * It used to put the four-cell mark up and take the cells out one at a time,
 * which is a sentence about the four cameras - the right thing to say while a
 * capture is happening and the wrong thing to say while the camera is
 * switching off. What is leaving is the camera, so its maker's mark is what
 * is on the screen, where the start put it, and then it is not (#245).
 *
 * A blocking loop, and it stays one (UI-09): it runs only on the way to
 * esp_restart() or power-off, where no input is acted on, and an animation
 * kind would add state for a screen that ends in a reset.
 */
static void power_down_anim(void) {
  ui_render(render_mark, NULL);
  vTaskDelay(pdMS_TO_TICKS(MOTION_POWER_MARK_MS));

  /*
   * Out through the ground rather than to black in one step: the panel's
   * backlight is still on for a moment after this returns, and a hard cut
   * leaves it showing an empty lit rectangle. It was seven linear 55 ms
   * steps, which is a staircase on a dark ground. It is on motion_smooth now,
   * a frame a refresh on the panel's clock (gfx_due_us()): each frame is
   * drawn where the curve is when it goes up, about 23 over the span. It was
   * MOTION_POWER_FADE_FRAMES frames each due at i/N of the span, waited for
   * with a delay on the 10 ms tick, and three of the twenty were held for
   * two refreshes (#248).
   */
  const int64_t t0 = gfx_due_us();
  const int64_t span_us = (int64_t)MOTION_POWER_FADE_MS * 1000;
  ramp_begin(RAMP_FADE);
  for (;;) {
    float t = (float)(gfx_due_us() - t0) / (float)span_us;
    if (t > 1.0f) t = 1.0f;
    int k = power_fade_k(t);
    ui_render(render_mark_fade, &k);
    if (t >= 1.0f) break;
  }
  ramp_end(RAMP_FADE);
  ui_render(render_black, NULL);
  vTaskDelay(pdMS_TO_TICKS(MOTION_POWER_BLACK_MS));
}
