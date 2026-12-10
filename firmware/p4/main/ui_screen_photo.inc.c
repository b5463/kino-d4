/* ui.c, part: PHOTO: open and release. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* One photograph                                                      */
/* ------------------------------------------------------------------ */

/*
 * The photograph screen's three controls, top to bottom in the hand column:
 * DELETE (PH_BTN_Y(0)), SEND TO ROLL (PH_BTN_Y(1)), FAVOURITE (PH_BTN_Y(2)).
 *
 * The item numbers are not the drawn order: FAVOURITE was added as item 1,
 * which moved P_IT_ROLL from 1 to 2. SEND TO ROLL is drawn dead while the
 * body is on no Roll (press_dead()).
 *
 * item_count(SCR_PHOTO) is 3: DELETE, FAVOURITE and SEND TO ROLL all act.
 */
#define P_IT_DELETE 0
#define P_IT_FAV 1
#define P_IT_ROLL 2
/* The previous and next photograph. Above the item_count() range on purpose:
 * they are targets, not focus stops, on a body with no direction keys. */
#define P_IT_PREV 3
#define P_IT_NEXT 4

/*
 * Stop playing and forget the job. Safe to call at any time, from this task.
 *
 * There is no wait in it and there must not be: gallery_frames_cancel() drops
 * the job, and a decode already in flight lands in a buffer this screen has
 * stopped reading (gallery.h, the lifetime rule). A dialog opening, a
 * navigation, a DELETE and a capture all reach this, and a DELETE that took
 * two seconds to acknowledge because a decode was waiting on a busy card
 * would be a worse camera than one that shows a still.
 */
static void wiggle_stop(void) {
  if (s_wig_gen != 0) gallery_frames_cancel();
  s_wig_gen = 0;
  s_wig_have = 0;
  s_wig_play = false;
  s_wig_repeat = false;
  s_wig_oneway = false;
  s_wig_len = 0;
  s_wig_pos = 0;
  s_wig_count = 0;
  s_wig_next_us = 0;
  s_quad = false;
  s_quad_ready = false;
  s_wig_wait = false;
}

static void photo_release(void) {
  wiggle_stop();
  /* Per photograph, not per swing: wiggle_stop() is also a dialog and a
   * capture, and the pin has to survive those. */
  s_wig_pin = false;
  s_wig_pin_shown_us = 0;
  if (s_photo) { free(s_photo); s_photo = NULL; }
  s_photo_ok = false;
  s_photo_fav = false;
  s_photo_seek = 0; /* leaving PHOTO, or opening another: nothing is owed */
}

/* Decoded at PH_W x PH_H rather than by scaling the 252 px gallery tile:
 * thumb_load takes any target size, so there is no reason to show a
 * thumbnail blown up to most of the screen.
 *
 * Takes the card, like every other reader. This runs up to three full-res
 * hardware JPEG decodes off the SD card and it did so without going through
 * the arbiter at all, while gallery.c's scan and its tile loads both hold
 * STORAGE_USER_UI for the same bus. A decode that lands mid-capture shares
 * the SDMMC bus with four frames being written and widens the spread between
 * them, which is the one number the capture pipeline exists to keep small.
 * Same 2 s budget as the gallery.
 *
 * Returns false when the card could not be taken, so the caller can say so
 * and stay where it is. It still returns true for a decode that found no
 * readable file - that is the NO IMAGE state, which is a picture of the
 * photograph screen rather than a reason not to open it. */
static bool photo_open(const gallery_item_t *it) {
  /* The card first, before any state names the new photograph: a refused
   * acquire must leave the module describing whatever it described before,
   * with nothing allocated for a picture that was never decoded. */
  if (!ui_card_take(2000)) return false;

  photo_release();
  snprintf(s_photo_id, sizeof s_photo_id, "%s", it->id);
  snprintf(s_photo_mode, sizeof s_photo_mode, "%s", it->mode);
  s_photo_frames = it->frames;
  s_photo_have = it->have;
  s_photo_partial = it->partial;
  s_photo_asked = 0xF; /* the card cannot say; first_review_open() can */
  /* The gallery already read META.JSON for this tile, so the flag is taken
   * from the item rather than read off the card a second time. The screen owns
   * its own copy from here on because the toggle below changes it and the
   * gallery's slot is only refreshed on the next scan. */
  s_photo_fav = it->favorite;
  s_photo_ms = it->captured_ms;
  s_photo_sent = it->sent;
  s_photo_pos = 0;
  {
    const gallery_item_t *slots = gallery_slots();
    for (int i = 0; i < GALLERY_PAGE; i++) {
      if (it == &slots[i]) s_photo_pos = (int16_t)(gallery_page() * GALLERY_PAGE + i + 1);
    }
  }

  /* 64-byte aligned, because this is a PPA destination and the PPA is a DMA
   * engine: a plain heap_caps_malloc gave 4-byte alignment and every scale
   * returned ESP_ERR_INVALID_ARG, including a 1:1 one, so the gallery drew
   * nothing for every capture ever taken. viewfinder.c allocates its own
   * tiles this way already; this is the same rule, applied where it was
   * missed. */
  s_photo = heap_caps_aligned_calloc(64, 1, THUMB_TILE_BYTES(PH_W, PH_H), MALLOC_CAP_SPIRAM);
  if (s_photo == NULL) {
    storage_release(STORAGE_USER_UI);
    return true;
  }

  static const char *const TRY[3] = {"C1.JPG", "THUMB.JPG", "C2.JPG"};
  for (int i = 0; i < 3; i++) {
    char path[128];
    snprintf(path, sizeof path, "%s/%s/%s", CAPTURES_DIR, it->id, TRY[i]);
    if (thumb_load(path, s_photo, PH_W, PH_H, K_GROUND) == ESP_OK) {
      s_photo_ok = true;
      break;
    }
  }
  storage_release(STORAGE_USER_UI);

  /*
   * The rest of the wiggle, in the background, after the card is back.
   *
   * Only for a wiggle with more than one frame: a quad is four views of four
   * different framings and stepping through them is a slideshow, not a
   * parallax, and a single has nothing to step through. Both stay exactly as
   * they were, which is the requirement.
   *
   * Posted after the release rather than before it so the gallery task is not
   * queued behind a lock this task is still holding for a decode it has
   * already finished.
   *
   * C1 is decoded again by the job even though `s_photo` usually holds it.
   * That is one extra decode on a background task, and it buys the one thing
   * that matters: every frame in the swing came from the same source at the
   * same size. `s_photo` falls back to THUMB.JPG and even to C2, so reusing
   * it would put a 300 px thumbnail, or the wrong lens, into position one of
   * a swing of full-size frames - a visible pop once a cycle.
   */
  const bool wiggle = strcmp(s_photo_mode, "wiggle") == 0;
  const bool quad = strcmp(s_photo_mode, "quad") == 0;
  if ((wiggle || quad) && s_photo_frames > 1) {
    uint32_t gen = 0;
    /* A quad's four looks share the well, so each is decoded at half its size
     * and drawn in its own quadrant; the well stays 4:3 because the quadrant
     * is. No alignment for a quad - four framings of four different looks are
     * meant to differ. */
    s_quad = quad;
    const int fw = quad ? PH_W / 2 : PH_W, fh = quad ? PH_H / 2 : PH_H;
    /*
     * Where the alignment offsets come from (#161), in the order the contract
     * gives (types.ts, MEDIA_INFO `meta.calibration`):
     *
     *   1. the CAPTURE's own META.JSON block - what was true at the shutter
     *      press, which is the only honest answer for a photograph taken
     *      before the lenses were last calibrated. The gallery's single META
     *      parse already carried it here in `it->cal`.
     *   2. failing that, the live device calibration - and this body HAS none:
     *      nothing in the firmware stores per-camera offsets, and nothing
     *      writes that META block either, so every capture on every card today
     *      reaches step 3.
     *   3. all zeros, which is a clean no-op - NULL here, and the frames are
     *      placed exactly as #160 placed them. Never an invented offset: a
     *      guessed correction moves the subject to a place it never was.
     *
     * The day an align editor writes either source, the panel and the Roll's
     * baked WebP crop and shift identically, because both compute it from
     * pure_align_plan().
     */
    static pure_cam_offset_t dev_cal[PURE_WIGGLE_FRAMES_MAX];
    const bool have_dev = wiggle && calib_load(dev_cal) &&
                          pure_align_has_offset(dev_cal, PURE_WIGGLE_FRAMES_MAX);
    const pure_cam_offset_t *off =
        (wiggle && it->cal_present && pure_align_has_offset(it->cal, PURE_WIGGLE_FRAMES_MAX))
            ? it->cal
        : have_dev ? dev_cal
                   : NULL;
    if (wiggle) {
      /* Not yet: the frames are measured first (wiggle_match_poll), and that
       * source is the prior the measurement starts from and falls back to. */
      s_wig_fw = fw;
      s_wig_fh = fh;
      s_wig_has_prior = off != NULL;
      for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
        s_wig_prior[i] = off != NULL ? off[i] : (pure_cam_offset_t){0, 0, 0};
      }
      /* The capture's own pin, off the same META parse as its calibration. */
      s_wig_pin = it->pivot_present;
      s_wig_pin_x = it->pivot_x;
      s_wig_pin_y = it->pivot_y;
      s_wig_wait = true;
    } else if (gallery_frames_begin(it->id, fw, fh, K_GROUND, off, &gen) == ESP_OK) {
      s_wig_gen = gen;
    }
  }
  return true;
}
