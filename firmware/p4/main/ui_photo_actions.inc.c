/* ui.c, part: PHOTO: pixels, favourite, send to Roll, pin, stepping. Included by ui.c only. */

/** The pixels the photograph screen should draw: the frame of the swing when
 * one is playing, the still otherwise. Never a buffer whose bit is clear. */
static const uint16_t *photo_pixels(void) {
  if (s_wig_len >= 2) {
    const int frame = s_wig_seq[s_wig_pos];
    if (s_wig_have & (1u << frame)) {
      const uint16_t *px = gallery_frame_pixels(frame);
      if (px != NULL) return px;
    }
  }
  return s_photo_ok ? s_photo : NULL;
}

/*
 * Flip the open photograph's favourite flag, on the card.
 *
 * The same META.JSON rewrite MEDIA_FAVORITE performs, through the same
 * function (kdp_server.h) rather than a second copy of it here - the two would
 * otherwise be free to disagree about the document's shape, and the host and
 * the body would then show different flags for the same photograph.
 *
 * Takes the card, like photo_open() and the delete: this is a write to a
 * directory a capture may be writing into. 2 s, and on a refusal nothing is
 * written and the star does not move, which is the only honest answer - a UI
 * that flips the star and loses the write is worse than one that says no.
 */
/*
 * Send this photograph to the active Roll.
 *
 * A photograph taken ON the Roll was queued by the shutter and the queue
 * refuses to queue it twice (upload_queue_enqueue is the same path). One
 * taken off any Roll - before the body joined one, or with the radio down -
 * is a local photograph, and this is the one way to adopt it: queued for the
 * Roll active now, with whichever frames the card actually holds.
 */
static void photo_send_to_roll(void) {
  if (s_photo_id[0] == '\0') return;
  if (!roll_state_active()) {
    toast("No active roll");
    audio_warning();
    return;
  }
  /* What the card holds for this capture: the thumbnail, and which frames.
   * Asked of the gallery, which owns the card's layout; this file never
   * touches the filesystem itself. Those are FatFs reads, so never from a
   * draw: a tap's handler on this task (#248). */
  assert(!s_in_render && "card read inside a draw");
  bool has_thumb = false;
  uint8_t slots[4];
  const int n = gallery_capture_files(s_photo_id, &has_thumb, slots, 4);
  esp_err_t err = upload_queue_enqueue(s_photo_id, has_thumb);
  if (err == ESP_ERR_INVALID_STATE) {
    roll_state_t roll;
    if (!roll_state_get(&roll) || roll.roll_id[0] == '\0') {
      toast("No active roll");
      audio_warning();
      return;
    }
    if (n <= 0) {
      toast("No pictures on the card to send");
      audio_warning();
      return;
    }
    err = upload_queue_enqueue_slots(s_photo_id, roll.roll_id, slots, n, has_thumb);
  }
  if (err == ESP_OK) {
    toast("Sent to the roll");
    audio_done();
  } else if (err == ESP_ERR_TIMEOUT) {
    /* A capture held the card past the queue's wait: not a send failure. */
    toast("Card busy. Try again");
    audio_warning();
  } else {
    toast("Could not send. Try again later");
    audio_warning();
  }
}

/*
 * Pin the wigglegram where the finger landed (0.4.73).
 *
 * The tap is the pivot: fractions of the picture well, which shows the
 * aiming lens's frame at PH_W x PH_H, so the window the measurement takes
 * is round what was under the finger. The swing stops, the frames are
 * measured again on that window, and come back pinned there - about three
 * seconds, the wait of an open. The pin goes into the capture's META.JSON
 * so the next open, and Studio, pin the same point. A second tap on the
 * pin takes it out, and the face or the centre is the pivot again. A tap
 * on the far wall pins the wall: the subject swings instead, which is the
 * other wigglegram the reference reel makes.
 *
 * The write takes the card like the favourite does, and a photograph with
 * no META.JSON (NOT_FOUND) is pinned for this open only: the swing is the
 * point, the record is a courtesy.
 */
/*
 * Where the aiming lens's frame is in the well: the still while one shows,
 * the aiming lens's own frame of the swing otherwise. The still is fitted
 * and centred, the swing's frames are a crop of theirs, so neither is the
 * well corner to corner and the pin has to go through this both ways. False
 * where no loader recorded a view (the Twin, whose frames fill the well):
 * the well is the frame there.
 */
static bool ph_view(thumb_view_t *v) {
  const uint16_t *shown = photo_pixels();
  if (shown == NULL) return false;
  if (shown != s_photo) {
    const int rc = match_ref();
    const uint16_t *r = (s_wig_have & (1u << rc)) ? gallery_frame_pixels(rc) : NULL;
    if (r != NULL) shown = r;
  }
  return thumb_view_of(shown, v) && v->ow > 0 && v->oh > 0 && v->sw > 0 && v->sh > 0 &&
         v->src_w > 0 && v->src_h > 0;
}

static void photo_pin(int lx, int ly) {
  if (s_photo_id[0] == '\0' || strcmp(s_photo_mode, "wiggle") != 0 || s_photo_frames < 2) return;
  float fx = (float)(lx - ph_well_x()) / (float)PH_W, fy = (float)(ly - PH_TOP) / (float)PH_H;
  thumb_view_t pv = {0};
  if (ph_view(&pv)) {
    const int tx = lx - ph_well_x() - pv.ox, ty = ly - PH_TOP - pv.oy;
    /* The well's own ground beside a fitted picture is not the picture. */
    if (tx < 0 || ty < 0 || tx >= pv.ow || ty >= pv.oh) return;
    fx = ((float)pv.sx + (float)tx * (float)pv.sw / (float)pv.ow) / (float)pv.src_w;
    fy = ((float)pv.sy + (float)ty * (float)pv.sh / (float)pv.oh) / (float)pv.src_h;
  }
  if (fx < 0.0f) fx = 0.0f;
  if (fx > 1.0f) fx = 1.0f;
  if (fy < 0.0f) fy = 0.0f;
  if (fy > 1.0f) fy = 1.0f;
  const bool remove = s_wig_pin && fabsf(fx - s_wig_pin_x) < PH_PIN_NEAR &&
                      fabsf(fy - s_wig_pin_y) < PH_PIN_NEAR;
  if (!ui_card_take(2000)) {
    toast("Card busy. Try again");
    audio_warning();
    return;
  }
  const double pivot[2] = {fx, fy};
  const esp_err_t err = media_pivot_set(s_photo_id, remove ? NULL : pivot);
  storage_release(STORAGE_USER_UI);
  if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
    toast("Could not save the change");
    audio_warning();
    return;
  }
  s_wig_pin = !remove;
  s_wig_pin_x = fx;
  s_wig_pin_y = fy;
  s_wig_pin_gen++;
  s_wig_pin_shown_us = esp_timer_get_time() + PH_PIN_SHOW_US;
  klog("P4", "wiggle %s %s %.2f,%.2f%s", s_photo_id, remove ? "pin removed at" : "pinned at", fx, fy,
       err == ESP_ERR_NOT_FOUND ? " (no META.JSON: this open only)" : "");
  /* The swing stops and the frames are measured again, round the pin. The
   * frame size and the prior are the open's; only the window changes. */
  wiggle_stop();
  s_wig_wait = true;
  /* So the slot behind this screen carries the pin when the photograph is
   * opened again from the same page. A card rescan on the gallery task. */
  if (err == ESP_OK) gallery_refresh();
  toast(remove ? "Pin removed" : "Pinned here");
}

static void photo_toggle_favourite(void) {
  if (s_photo_id[0] == '\0') return;
  if (!ui_card_take(2000)) {
    toast("Card busy. Try again");
    audio_warning();
    return;
  }
  const bool want = !s_photo_fav;
  const esp_err_t err = media_favorite_set(s_photo_id, want);
  storage_release(STORAGE_USER_UI);
  if (err != ESP_OK) {
    /* NOT_FOUND is a capture with no META.JSON, which the gallery can show and
     * this cannot mark. One message for all of them: the user's next move is
     * the same whichever it was. */
    toast("Could not save the change");
    audio_warning();
    return;
  }
  s_photo_fav = want;
  klog("P4", "favourite %s %s", s_photo_id, want ? "on" : "off");
  /* So the tile behind this screen carries the mark when the user goes back.
   * The refresh is a card rescan on the gallery task, not work done here. */
  gallery_refresh();
  toast(want ? "Favourite" : "Not favourite");
}

/*
 * Which slot of the current gallery page the open photograph is, or -1.
 *
 * The page's six slots are what the gallery task has in RAM; the open
 * photograph came from one of them, so this is a string compare per slot and
 * no card. -1 when the page has turned under the screen, or the slot has not
 * been filled yet after a turn.
 */
static int photo_slot(void) {
  if (s_photo_id[0] == '\0') return -1;
  const gallery_item_t *slots = gallery_slots();
  for (int i = 0; i < GALLERY_PAGE; i++) {
    if (slots[i].state != TILE_EMPTY && strcmp(slots[i].id, s_photo_id) == 0) return i;
  }
  return -1;
}

/*
 * The neighbour a step would open: within the page it is a slot, and at the
 * page's ends it is the page beyond. `*slot` is -1 when the step leaves the
 * page. False when there is nothing that way at all.
 */
static bool photo_neighbour(int delta, int *slot) {
  const int at = photo_slot();
  *slot = -1;
  if (at < 0) return false;
  const int want = at + delta;
  const gallery_item_t *slots = gallery_slots();
  if (want >= 0 && want < GALLERY_PAGE && slots[want].state != TILE_EMPTY) {
    *slot = want;
    return true;
  }
  const int pg = gallery_page();
  return delta < 0 ? pg > 0 : pg < gallery_pages() - 1;
}

/*
 * PHOTO 37: the open photograph's place in the gallery, 1 the newest. From its
 * slot while its page is the one in RAM, else the place it was opened at, so
 * the line holds while a step turns the page under it. 0 when neither knows:
 * the review after a shot, before the gallery's page holds it.
 */
static int photo_pos(void) {
  const int at = photo_slot();
  if (at >= 0) return gallery_page() * GALLERY_PAGE + at + 1;
  return s_photo_pos;
}

/*
 * Step to the previous or next photograph.
 *
 * Within the page it opens the neighbour in place, on this screen. Past the
 * page's end it turns the page and stays (#247): the six new slots are ids
 * the gallery task has not read yet, so the photograph on the glass stays up
 * until the near end of the new page has been read, and photo_seek_poll()
 * opens it - NEXT the first, PREV the last. The roll's two ends are the only
 * dead ends. It never starts a move: whatever it opens is a repaint.
 */
static void photo_step(int delta) {
  /* A step already turning the page: the next photograph opens by itself,
   * and a second press would turn a second page under it. */
  if (s_photo_seek != 0) return;
  int slot;
  if (!photo_neighbour(delta, &slot)) {
    toast(photo_slot() < 0 ? "Still reading the card" : (delta < 0 ? "First photo" : "Last photo"));
    return;
  }
  if (slot < 0) {
    gallery_turn(delta);
    s_photo_seek = (int8_t)(delta < 0 ? -1 : 1);
    s_photo_seek_us = esp_timer_get_time();
    return;
  }
  const gallery_item_t *it = &gallery_slots()[slot];
  if (it->id[0] == '\0') {
    toast("Still reading the card");
    return;
  }
  if (!photo_open(it)) {
    toast("Card busy. Try again");
    audio_warning();
  }
}

/*
 * The photograph a step across the page's edge owes, opened once the gallery
 * task has read its slot: the first of the new page after NEXT, the last
 * after PREV. ui_pass() only, never a draw. It waits under a question, which
 * is about the photograph still on the glass. A card that has not answered in
 * PHOTO_SEEK_MAX_US, or a page that came back empty, gets the grid, which is
 * where the reading is shown.
 */
static void photo_seek_poll(void) {
  if (s_photo_seek == 0) return;
  if (s_screen != SCR_PHOTO) {
    s_photo_seek = 0;
    return;
  }
  if (s_dialog != DLG_NONE || anim_active()) return;
  const gallery_item_t *slots = gallery_slots();
  int want = 0;
  if (s_photo_seek < 0) {
    want = -1;
    for (int i = GALLERY_PAGE - 1; i >= 0 && want < 0; i--) {
      if (slots[i].state != TILE_EMPTY) want = i;
    }
  }
  const bool empty = want < 0 || slots[want].state == TILE_EMPTY;
  if (!empty && (slots[want].state == TILE_PENDING || slots[want].id[0] == '\0')) {
    if (esp_timer_get_time() - s_photo_seek_us <= PHOTO_SEEK_MAX_US) return;
  }
  if (empty || slots[want].state == TILE_PENDING || slots[want].id[0] == '\0') {
    s_photo_seek = 0;
    go(SCR_GALLERY, MOTION_BACK_MS);
    return;
  }
  s_photo_seek = 0;
  if (!photo_open(&slots[want])) {
    /* The page under the glass has turned, so the photograph still up has no
     * neighbours here any more: the grid, with the reason. */
    toast("Card busy. Try again");
    audio_warning();
    go(SCR_GALLERY, MOTION_BACK_MS);
    return;
  }
  ui_render(render_screen, NULL);
}
