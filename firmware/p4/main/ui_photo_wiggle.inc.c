/* ui.c, part: PHOTO: the match task and the wiggle player. Included by ui.c only. */

static void match_task(void *arg) {
  (void)arg;
  int n = 0;
  uint8_t decoded = 0;
  bool pinned = false;
  if (storage_acquire(STORAGE_USER_UI, 5000)) {
    n = calib_measure(s_match_dir, s_match_ref, s_match_has_prior ? s_match_prior : NULL,
                      s_match_faces, s_match_has_win ? s_match_win : NULL, s_match_off, &decoded,
                      &pinned);
    storage_release(STORAGE_USER_UI);
  }
  s_match_n = n;
  s_match_decoded = decoded;
  s_match_pinned = pinned;
#ifdef ESP_PLATFORM
  taskmon_task_done_sized("match", 12288); /* before the result: the UI task deletes this task on it */
#endif
  s_match_result = 1;
#ifdef ESP_PLATFORM
  vTaskSuspend(NULL);
#endif
}

/* The aiming lens: everything is measured against it, so the corrected
 * photograph sits where it was framed. The same choice calib_task makes. */
static int match_ref(void) {
  /* Copied: the finder and calib tasks call this too, and config_str()'s
   * four-slot ring is shared with every task. */
  char v[8] = "";
  config_str_copy("shoot.viewfinder", v, sizeof v);
  return (v[3] >= '1' && v[3] <= '4') ? v[3] - '1' : 1;
}

static bool match_start(const char *id, bool has_prior, const pure_cam_offset_t *prior) {
  if (s_match_busy || s_match_result != 0) {
    klog("P4", "wiggle %s: a measurement is still running", id);
    return false;
  }
  /* Said once per open, so the ring shows what the swing waited on: this
   * line to `measured` is the measurement, `measured` to `playing` is the
   * frames job. A swing that never came is readable from here too. */
  klog("P4", "wiggle %s: measuring against cam%d%s%s", id, match_ref() + 1,
       has_prior ? " from the calibration" : "", s_wig_pin ? " on the pin" : "");
  snprintf(s_match_dir, sizeof s_match_dir, "%s/%s", CAPTURES_DIR, id);
  snprintf(s_match_id, sizeof s_match_id, "%s", id);
  s_match_ref = match_ref();
  s_match_has_prior = has_prior;
  s_match_faces = faces_cascade();
  s_match_has_win = s_wig_pin;
  s_match_gen = s_wig_pin_gen;
  if (s_wig_pin) cal_pin_window(s_wig_pin_x, s_wig_pin_y, CAL_W, CAL_H, s_match_win);
  for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
    s_match_prior[i] = has_prior ? prior[i] : (pure_cam_offset_t){0, 0, 0};
  }
  s_match_busy = true;
#ifdef ESP_PLATFORM
  if (xTaskCreateWithCaps(match_task, "match", 12288, NULL, 3, &s_match_task, MALLOC_CAP_SPIRAM) != pdPASS) {
    s_match_task = NULL;
    s_match_busy = false;
    klog("P4", "wiggle %s: no task to measure on, playing as calibrated", id);
    return false;
  }
#else
  match_task(NULL);
#endif
  return true;
}

/* Begin the waiting wiggle's frames job with `off`, and stop waiting. */
static void wiggle_begin_frames(const pure_cam_offset_t *off) {
  uint32_t gen = 0;
  s_wig_wait = false;
  if (gallery_frames_begin(s_photo_id, s_wig_fw, s_wig_fh, K_GROUND, off, &gen) == ESP_OK) {
    s_wig_gen = gen;
  }
}

/*
 * One pass of the wait, on the UI task: take a finished measurement if it is
 * this photograph's, start one if none is running.
 *
 * A measurement that belongs to a photograph someone has already left is
 * dropped, and the one for the photograph on screen starts on the next pass.
 */
static void wiggle_match_poll(void) {
  if (s_match_result != 0) {
    if (s_match_task != NULL) {
      if (eTaskGetState(s_match_task) != eSuspended) return;
      vTaskDeleteWithCaps(s_match_task);
      s_match_task = NULL;
    }
    s_match_result = 0;
    s_match_busy = false;
    /* This photograph's, and measured on the pin as it is now: a result from
     * before a tap is the old pivot and is dropped, and the next pass starts
     * the measurement again round the pin. */
    if (strcmp(s_match_id, s_photo_id) == 0 && s_match_gen == s_wig_pin_gen) {
      int decoded = 0;
      for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
        if (s_match_decoded & (1u << i)) decoded++;
      }
      const bool ref_in = (s_match_decoded & (1u << (s_match_ref & 3))) != 0;
      const bool whole = ref_in && s_match_n > 0 && s_match_n == decoded - 1;
      if (whole) {
        /* Centred on the decoded frames' mean, like Studio: the crop that
         * survives the moves is then the smallest and the picture stays
         * where it was framed. A frame that did not decode is not shown and
         * does not vote. */
        double mx = 0, my = 0;
        for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
          if (!(s_match_decoded & (1u << i))) continue;
          mx += s_match_off[i].x / decoded;
          my += s_match_off[i].y / decoded;
        }
        for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
          if (!(s_match_decoded & (1u << i))) continue;
          s_match_off[i].x -= mx;
          s_match_off[i].y -= my;
        }
        klog_tel("P4", "wiggle %s measured %d/%d on %s: %+.0f,%+.0f %+.0f,%+.0f %+.0f,%+.0f %+.0f,%+.0f",
                 s_photo_id, s_match_n, decoded,
                 s_match_has_win ? "the pin" : s_match_pinned ? "a face" : "the centre",
                 s_match_off[0].x, s_match_off[0].y, s_match_off[1].x, s_match_off[1].y,
                 s_match_off[2].x, s_match_off[2].y, s_match_off[3].x, s_match_off[3].y);
        wiggle_begin_frames(s_match_off);
      } else {
        klog_tel("P4", "wiggle %s measured %d/%d: %s", s_photo_id, s_match_n, decoded,
                 s_wig_has_prior ? "the calibration" : "untouched");
        wiggle_begin_frames(s_wig_has_prior ? s_wig_prior : NULL);
      }
      return;
    }
  }
  if (!s_match_busy && !match_start(s_photo_id, s_wig_has_prior, s_wig_prior)) {
    /* No task to measure on: the photograph plays as it did before. */
    wiggle_begin_frames(s_wig_has_prior ? s_wig_prior : NULL);
  }
}

/*
 * One pass of the player. True when the picture on screen has to change.
 *
 * Called from ui_task on every pass, which is every 20 ms, and it is the only
 * thing that moves the frame. The panel is paced by that loop rather than by a
 * timer or a spin: a 20 ms pass lands within one pass of every 66..200 ms
 * frame deadline, and the deadline is advanced by whole periods rather than
 * set from `now`, so the swing does not drift.
 *
 * Rejected: a present loop of its own, the way SCR_SHOOT presents
 * unconditionally at 60 ms. That would make the photograph screen a painter
 * whether or not anything moved - a still photograph would repaint 12 times a
 * second for as long as someone looked at it, on a battery.
 */
static bool wiggle_tick(void) {
  if (s_wig_wait) {
    wiggle_match_poll();
    return false;
  }
  if (s_wig_gen == 0) return false;
  /* A quad grid that has been drawn is finished: it neither loads nor plays. */
  if (s_quad_ready) return false;

  /* Not while a dialog is up, not while a capture is running.
   *
   * The dialog is the plain one: DELETE asks a question over the picture, and
   * a picture that keeps moving under a modal is a screen that has not
   * stopped to ask. The capture is the important one: the shutter owns the
   * camera for a second or two and this is a decoration. Both PAUSE - the
   * position and the deadline are kept - so dismissing a dialog carries on
   * mid-swing rather than snapping back to frame one.
   *
   * CAPTURE_DONE is not a running capture: it is the report waiting for its
   * acknowledgement, which under AFTER SHOT = HOLD is a finger that may never
   * come. The review after a shot IS this screen, opened on that report, so
   * pausing on DONE held every review as a still until it was touched - on
   * the bench, a shot measured and loaded in six seconds and swung only at a
   * tap two minutes later. */
  const capture_stage_t cstage = capture_stage();
  if (s_dialog != DLG_NONE || (cstage != CAPTURE_IDLE && cstage != CAPTURE_DONE)) {
    s_wig_next_us = 0;
    return false;
  }

  if (s_wig_len == 0) {
    /* Still loading. Nothing on screen changes until every frame has been
     * tried: a swing that grows from two frames to four while someone watches
     * changes speed and shape twice, which reads as a fault. */
    uint32_t have = 0;
    bool done = false;
    if (!gallery_frames_state(s_wig_gen, &have, &done) || !done) return false;

    s_wig_have = have;
    s_wig_count = 0;
    for (int i = 0; i < GALLERY_FRAME_MAX; i++) {
      if (have & (1u << i)) s_wig_count++;
    }

    if (s_quad) {
      /* A grid, not a swing: no order, no period, nothing to step. One repaint
       * replaces the still with the four looks (or the still stays, when none
       * decoded - the NO IMAGE of a quad is its still). s_wig_gen is kept so
       * photo_release cancels the finished job like any other. */
      s_quad_ready = s_wig_count > 0;
      if (!s_quad_ready) klog("P4", "quad %s: no frame decoded, showing the still", s_photo_id);
      return s_quad_ready;
    }

    /* The camera's own stored preference, not a second one invented here.
     * config_str's result is used on the next line and not kept, which is what
     * that ring is for. */
    const pure_wiggle_loop_t loop = pure_wiggle_loop(config_str("wiggle.loop", "continuous"));
    const bool rtl = pure_wiggle_direction_rtl(config_str("wiggle.direction", "ltr"));
    s_wig_len = pure_wiggle_sequence(loop, rtl, have, s_wig_seq, (int)sizeof s_wig_seq,
                                     &s_wig_repeat);
    s_wig_period_ms = pure_wiggle_period_ms(config_int("wiggle.fps", PURE_WIGGLE_FPS_DEFAULT));
    /* One-way modes snap from the far frame back to the near one, and that snap
     * is the effect; a bounce turns around instead. Kept as state because the
     * note row and future readers need to know which kind of wrap they saw. */
    s_wig_oneway = loop != PURE_WIGGLE_BOUNCE;

    if (s_wig_len < 2) {
      /*
       * Nothing to play: no frame decoded, or one. The still IS the graceful
       * answer, so there is no banner - but it is said once, here, because a
       * wiggle that will not play is either a partly-written capture or a
       * codec that stopped, and neither is visible from the outside.
       * Once per photograph, never per frame: s_wig_gen is cleared below, so
       * this branch cannot be re-entered for the same open.
       */
      klog("P4", "wiggle %s will not play: %d of 4 frames decoded", s_photo_id, s_wig_count);
      wiggle_stop();
      return false;
    }
    /* An order exists from here on, and `s_wig_len` is what says so. It stays
     * set for as long as the photograph is open, through a pause and past the
     * end of a sweep, because it is also what tells the draw to keep showing
     * the frame the swing rests on rather than snapping back to the still. */

    s_wig_play = true;
    s_wig_pos = 0;
    s_wig_next_us = esp_timer_get_time() + (int64_t)s_wig_period_ms * 1000;
    klog("P4", "wiggle %s playing %d frames at %d ms", s_photo_id, s_wig_len, s_wig_period_ms);
    /* Repaint now: the first frame of the order is not necessarily what the
     * still showed (rtl starts at C4), and the frame note appears with it. */
    return true;
  }

  /* A sweep that has run its one pass, holding its last frame. */
  if (!s_wig_play) return false;

  const int64_t now = esp_timer_get_time();
  const int64_t period_us = (int64_t)s_wig_period_ms * 1000;
  if (s_wig_next_us == 0) {
    /* Resuming from a pause. Give the frame on screen a full period rather
     * than firing immediately, or dismissing a dialog would jump the swing. */
    s_wig_next_us = now + period_us;
    return false;
  }
  if (now < s_wig_next_us) return false;

  if (s_wig_pos + 1 >= s_wig_len && !s_wig_repeat) {
    /* KDP `sweep` is media's `once` (packages/media/src/playback.ts): one pass,
     * then hold the last frame. Holding rather than snapping back to C1,
     * because the end of the sweep is where the photograph was left. */
    s_wig_play = false;
    return false;
  }
  s_wig_pos = (s_wig_pos + 1) % s_wig_len;

  /* By whole periods, so a late pass does not shorten the next frame. A deadline
   * that has fallen more than a period behind - the loop was busy with a toast
   * or a capture banner - is resynced instead of firing several times in a row
   * to catch up, which would be a stutter rather than a wiggle. */
  s_wig_next_us += period_us;
  if (s_wig_next_us < now) s_wig_next_us = now + period_us;
  return true;
}
