/* ui.c, part: sleep mark, banners, landing inks, the capture banner. Included by ui.c only. */

/*
 * Going to sleep: the mark and the line under it, faded in from the ground,
 * held, and faded out again, on one continuous timeline (ui_pass, the
 * MOTION_SLEEP_* lengths) - and then the light goes. A screen that shows one
 * thing and cuts to black reads as a crash; one that visibly winds down reads
 * as sleep.
 *
 * The mark and its line at visibility `k` (0 = the dark ground alone,
 * 255 = full), drawn over whatever is there. draw_screen() puts it over the
 * picture while a called-off sleep's mark leaves.
 */
static void draw_sleep_mark(int k) {
  leave_mark(k);
  text_mid(K_TYPE_CAPTION, UI_W / 2, UI_H - PAGE_M - K_TYPE_CAPTION->line_h, "GOING TO SLEEP.  TAP TO WAKE",
           fade_in(K_INK_QUIET, k));
}

/* One frame of the sleep's fade-in and fade-out: `ctx` is the visibility. */
static void render_sleep(void *ctx) {
  const int k = ctx != NULL ? *(const int *)ctx : 255;
  fill(0, 0, UI_W, UI_H, K_GROUND);
  draw_sleep_mark(k);
}

static void draw_working_banner(const char *line) {
  const fm_cell_t st[4] = {FM_ON, FM_ON, FM_ON, FM_ON};
  draw_strip(st, line, K_INK, FM_GAP);
}

/*
 * The update banner's line while a firmware update session is open (#242):
 * the body's own image, or which lens, and the whole percent received. False
 * when no session is open. Ink, like every working banner: an update is a
 * state, not an event. Redrawn per percent by update_poll(), not per chunk.
 */
static bool update_line(char *out, size_t cap) {
  fw_target_t target = FW_T_P4;
  int pct = 0;
  if (!fw_update_progress(&target, &pct)) {
    /* In maintenance between two images, or before the first: the body is
     * still set aside, so the strip stays, without a number (#242). */
    if (!maint_active()) return false;
    snprintf(out, cap, "UPDATING");
    return true;
  }
  char done[8];
  snprintf(done, sizeof done, "%d%%", pct);
  if (target == FW_T_P4) snprintf(out, cap, "UPDATING %s", done);
  else snprintf(out, cap, "UPDATING CAMERA %d %s", (int)target - FW_T_CAM1 + 1, done);
  return true;
}

/*
 * The landing: colour arrives, does its job and leaves.
 *
 * The cells that reached the card, and the bar at the strip's end, are in
 * the launch shade for MOTION_LAND_HOLD_MS, then return to K_INK over
 * MOTION_LAND_BACK_MS on smootherstep - 300 ms in all, MAO's LAND rule. A lost
 * cell and a failed strip stay K_FAULT for as long as the strip is up: a
 * lost frame is a fact, not an event.
 *
 * `t_us` is the time since the strip was first on the glass with no move
 * pending (s_land_us). Pure: ui_pass calls it once per pass through
 * land_step(), and host_preview calls it with chosen times to draw the
 * frames of the move.
 */
static uint16_t land_ink(int64_t t_us) {
  const int64_t t_ms = t_us / 1000;
  if (t_ms < MOTION_LAND_HOLD_MS) return K_ACCENT_MARK;
  if (t_ms >= MOTION_LAND_MS) return K_INK;
  const float k = ease_ui((float)(t_ms - MOTION_LAND_HOLD_MS) / (float)MOTION_LAND_BACK_MS);
  return mix(K_ACCENT_MARK, K_INK, (int)(k * 255.0f + 0.5f));
}

/*
 * The strip's gap `t_ms` into the landing of a full four-lens shot: the four
 * close on a point and open again, inside the same 300 ms the colour takes.
 * FM_GAP to 0 over MOTION_LAND_HOLD_MS on a quadratic ease-out, shut while
 * the shade turns, and open again over the last LAND_REOPEN_MS on
 * smoothstep: at rest the mark is four cells. Whole pixels, integer only,
 * one call a pass. Pure: host_preview calls it with chosen times.
 */
#define LAND_REOPEN_MS 120
static int close_gap(int32_t t_ms) {
  if (t_ms <= 0 || t_ms >= MOTION_LAND_MS) return FM_GAP;
  if (t_ms < MOTION_LAND_HOLD_MS) {
    const int u = 256 - (int)(t_ms * 256 / MOTION_LAND_HOLD_MS); /* left to close */
    return (FM_GAP * u * u + 32768) / 65536;
  }
  const int32_t open_at = MOTION_LAND_MS - LAND_REOPEN_MS;
  if (t_ms < open_at) return 0;
  const int u = (int)((t_ms - open_at) * 256 / LAND_REOPEN_MS);
  return (FM_GAP * (u * u * (768 - 2 * u) / 256) + 32768) / 65536;
}

/*
 * The report has just been seen. The landed cells go into the shade now,
 * before anything on this pass draws.
 *
 * The default AFTER SHOT opens the review on this same pass, and that move
 * stashes both screens straight away and owns the panel for 420 ms; ui_pass
 * returns before land_step() while it runs. Timed from here, the 300 ms were
 * spent behind the move and the strip was stashed in ink: a good shot never
 * showed the shade. So the stash carries the shade, and the clock starts on
 * the first pass with no move pending (land_step).
 */
static void land_start(void) {
  s_shot_seen_us = esp_timer_get_time();
  s_land_us = 0;
  s_land_ink = K_ACCENT_MARK;
  s_strip_gap = FM_GAP;
}

/* Advance the landing for this pass. True while it is still moving, so the
 * loop keeps its 20 ms cadence until the colour has gone. ui_pass calls it
 * below its anim_active() return, so the first call after land_start() is
 * the first pass the strip is on the glass without a move. */
static bool land_step(void) {
  if (s_shot_seen_us == 0) {
    s_land_us = 0;
    s_land_ink = K_INK;
    s_strip_gap = FM_GAP;
    return false;
  }
  const int64_t now = gfx_due_us();
  if (s_land_us == 0) {
    s_land_us = now;
    ramp_begin(RAMP_LAND);
  }
  const int64_t t = now - s_land_us;
  s_land_ink = land_ink(t);
  s_strip_gap = (uint8_t)close_gap((int32_t)(t < (int64_t)MOTION_LAND_MS * 1000 ? t / 1000 : MOTION_LAND_MS));
  if (t >= (int64_t)MOTION_LAND_MS * 1000) ramp_end(RAMP_LAND);
  return t < (int64_t)MOTION_LAND_MS * 1000;
}

/*
 * A frame crossing in: its cell goes from K_OFF to K_INK over IN_EASE_MS on
 * a quadratic ease-out, `t_ms` after its bit was first seen. Integer only,
 * one call per cell per pass. Pure: host_preview calls it with chosen times.
 */
#define IN_EASE_MS 120
static uint16_t in_ink(int32_t t_ms) {
  if (t_ms <= 0) return K_OFF;
  if (t_ms >= IN_EASE_MS) return K_INK;
  const int u = 256 - (int)(t_ms * 256 / IN_EASE_MS); /* 256 .. 1 left to go */
  return mix(K_OFF, K_INK, 256 - (u * u) / 256);
}

/*
 * Step a running capture's cells for this pass, from capture_frames_in().
 * True while a cell is still easing in. ui_pass paces at 20 ms for it only
 * from SAVING (CAPTURE_WRITING), when every link is idle; while the frames
 * cross, the cells step on the slower pass so no extra presents land there.
 *
 * The frames-in word only grows during a capture and is cleared at the
 * trigger, so a bit that went away is the next capture starting: the queued
 * shot can go from DONE to TRIGGERING between two passes.
 */
static bool in_step(capture_stage_t cs) {
  if (cs != CAPTURE_TRIGGERING && cs != CAPTURE_READING && cs != CAPTURE_WRITING) {
    s_in_prev = 0;
    for (int i = 0; i < 4; i++) s_in_ink[i] = K_INK;
    return false;
  }
  const int32_t now = (int32_t)(esp_timer_get_time() / 1000);
  const uint8_t in = (uint8_t)(capture_frames_in() & 0xFu);
  if ((in & s_in_prev) != s_in_prev) s_in_prev = 0;
  const uint8_t fresh = (uint8_t)(in & ~s_in_prev);
  s_in_prev = in;
  bool easing = false;
  for (int i = 0; i < 4; i++) {
    if (fresh & (1u << i)) s_in_at_ms[i] = now;
    if (!(in & (1u << i))) {
      /* The ease's first value, so a cell is never left at a stale K_INK. */
      s_in_ink[i] = K_OFF;
      continue;
    }
    s_in_ink[i] = in_ink(now - s_in_at_ms[i]);
    if (now - s_in_at_ms[i] < IN_EASE_MS) easing = true;
  }
  return easing;
}

/*
 * The capture strip. Cell i is lens i, in slot order, for the whole capture:
 *
 *   running  - not asked: an outline, as on the menu card. Asked: K_OFF.
 *              Its frame across the link and through the CRC: eases to K_INK.
 *   DONE     - from r.cam[i]. On the card: the launch shade, then ink.
 *              Asked and lost: red. Not asked: an outline.
 *
 * It used to count stages - one cell for SHOOTING, two for READING, three for
 * SAVING - so two lit cells read as two dead lenses; and at DONE every cell
 * past `stored` was red, so a body with one lens online showed three red
 * cells beside SAVED on every good shot.
 */
static void draw_capture_banner(void) {
  const capture_stage_t cs = capture_stage();
  if (cs == CAPTURE_IDLE) return;

  capture_report_t r;
  capture_last(&r);

  fm_cell_t st[4];
  char line[64];
  uint16_t accent = K_INK;
  int gap = FM_GAP;
  switch (cs) {
    case CAPTURE_TRIGGERING:
    case CAPTURE_READING:
    case CAPTURE_WRITING: {
      /* 0 until the probe has decided: every lens counts as asked until then. */
      const uint32_t asked_raw = capture_asked_cams();
      const uint32_t asked = asked_raw != 0 ? asked_raw : 0xFu;
      /* Only the frames in_step() has seen, and that are still in: a frame
       * that lands after in_step(), or a render before it this pass, stays
       * K_OFF until its ease starts; a bit left from the last capture of a
       * queued pair is gone from the live word and is not drawn. */
      const uint32_t in = (uint32_t)s_in_prev & capture_frames_in();
      for (int i = 0; i < 4; i++) {
        const uint32_t b = 1u << i;
        st[i] = !(asked & b) ? FM_ABSENT : (in & b) ? FM_IN : FM_OFF;
      }
      /* The exposure is over once the frames are on the links: from there it
       * is TAKEN, and the rest is the card. */
      if (cs == CAPTURE_TRIGGERING) snprintf(line, sizeof line, "SHOOTING");
      else snprintf(line, sizeof line, "%s", s_shot_queued ? "TAKEN. NEXT ONE QUEUED" : "TAKEN. SAVING");
      break;
    }
    default: {
      /* With nothing asked - a refusal before the probe, no card - the cells
       * are empty rather than outlined: no lens was left out. */
      bool any = false;
      for (int i = 0; i < 4; i++) any = any || r.cam[i].attempted;
      for (int i = 0; i < 4; i++) {
        if (!r.cam[i].attempted) st[i] = any ? FM_ABSENT : FM_OFF;
        /* A failed report has nothing on the card, even for a lens whose
         * frame arrived: the half-made folder is removed. */
        else if (r.cam[i].ok && r.ok) st[i] = FM_SPARK;
        else st[i] = FM_LOST;
      }
      if (!r.ok) {
        /* The reason a person can act on, not the contract code. "Needs
         * 4096 KB, 812 KB free" was computed for every failure and never
         * drawn; SD_FULL was. The code stays in the log and the KDP reply. */
        snprintf(line, sizeof line, "%.60s",
                 r.err_msg[0] ? r.err_msg : (r.err_code[0] ? r.err_code : "NO PHOTO"));
        accent = K_FAULT;
      } else {
        if (r.stored == r.online) snprintf(line, sizeof line, "SAVED");
        else
          snprintf(line, sizeof line, "SAVED, %d CAMERA%s MISSED", r.online - r.stored,
                   r.online - r.stored == 1 ? "" : "S");
        accent = r.stored == r.online ? s_land_ink : K_FAULT;
        /* Four lenses, four frames on the card: the four close into one bar
         * as the shade lands, and open again. Nothing short of that closes. */
        int on_card = 0;
        for (int i = 0; i < 4; i++) on_card += st[i] == FM_SPARK;
        if (on_card == 4) gap = s_strip_gap;
      }
      break;
    }
  }

  draw_strip(st, line, accent, gap);
}
