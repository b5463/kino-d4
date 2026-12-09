/* ui.c, part: PHOTO: draw_photo. Included by ui.c only. */

static void draw_photo(void) {
  fill(0, 0, UI_W, UI_H, K_GROUND);

  const int px = ph_well_x(), py = PH_TOP;
  const int col_x = ph_col_x(), fx = col_x + PH_FPAD;
  /* The frame of the swing while one is playing, the still otherwise. Same
   * size, same well, same everything else: the picture moves and no pixel of
   * the chrome around it does. */
  const uint16_t *src = s_quad_ready ? NULL : photo_pixels();
  if (s_quad_ready) {
    /*
     * The quad: all four looks, 2x2, in reading order - C1 top-left, C2
     * top-right, C3 bottom-left, C4 bottom-right, the same order the gallery
     * tile and META count them. Each quadrant is one frame decoded at exactly
     * this size, so nothing is scaled here. A look that did not open is a dark
     * pane in place, so the other three do not move to fill it: a quad with a
     * hole says where the hole is.
     *
     * The pane says which lens with the mark - this lens's cell red (an
     * outline for a lens that was not asked), the others as they opened -
     * and why in one word: MISSING when the file is
     * not on the card, DAMAGED when it is and would not decode. It said "C3",
     * a camera number.
     */
    const int qw = PH_W / 2, qh = PH_H / 2;
    for (int i = 0; i < GALLERY_FRAME_MAX; i++) {
      const int qx = px + (i & 1) * qw, qy = py + (i >> 1) * qh;
      const uint16_t *fp = (s_wig_have & (1u << i)) ? gallery_frame_pixels(i) : NULL;
      if (fp != NULL) {
        blit_rows(fp, qw, qx, qy, qw, qh);
      } else {
        fill(qx, qy, qw, qh, K_GROUND);
        fm_cell_t gst[4];
        for (int k = 0; k < 4; k++) gst[k] = (s_wig_have & (1u << k)) ? FM_ON : FM_OFF;
        /* Red when the lens was asked; an outline when it was never asked. */
        const uint32_t qb = 1u << i;
        const bool asked_short = s_photo_partial && (s_photo_asked & qb);
        gst[i] = ((s_photo_have & qb) || asked_short) ? FM_LOST : FM_ABSENT;
        const int gc = 14, gw = 4 * gc + 3 * FM_GAP;
        const int gy = qy + (qh - (gc + 8 + K_TYPE_CAPTION->line_h)) / 2;
        four_mark(qx + (qw - gw) / 2, gy, gc, gst);
        text_mid(K_TYPE_CAPTION, qx + qw / 2, gy + gc + 8,
                 (s_photo_have & (1u << i)) ? "DAMAGED" : "MISSING", K_INK_QUIET);
      }
    }
    /* A 2 px seam in the ground colour between the quadrants, over one edge
     * pixel of each: four pictures touching read as one picture with a crease,
     * and the same tone as the surround makes the grid read as four wells. */
    fill(px + qw - 1, py, 2, PH_H, K_GROUND);
    fill(px, py + qh - 1, PH_W, 2, K_GROUND);
  } else if (src != NULL) {
    blit_rows(src, PH_W, px, py, PH_W, PH_H);
  } else {
    fill(px, py, PH_W, PH_H, K_GROUND);
    text_mid(K_TYPE_LABEL, px + PH_W / 2, py + PH_H / 2 - 12, "NO IMAGE", K_INK_QUIET);
  }
  /* The picture in a well, in the dark chrome's own tones. It was a 1 px
   * keyline, which is the one thing this grammar has no word for: a frame is
   * either raised or sunken, and a photograph is set into the body. */
  outline(px - 1, py - 1, PH_W + 2, PH_H + 2, K_RULE);

  /* The pin, while the frames are measured round it and for a moment after:
   * an open square on the point, ink over ground, so the finger sees what it
   * chose. Not left on the picture - the pinned swing is the thing to look
   * at, and the pin is the one thing in it that does not move. */
  if (s_wig_pin && src != NULL && (s_wig_wait || esp_timer_get_time() < s_wig_pin_shown_us)) {
    int cx = px + (int)(s_wig_pin_x * (float)PH_W), cy = py + (int)(s_wig_pin_y * (float)PH_H);
    thumb_view_t pv = {0};
    if (ph_view(&pv)) {
      cx = px + pv.ox +
           (int)((s_wig_pin_x * (float)pv.src_w - (float)pv.sx) * (float)pv.ow / (float)pv.sw);
      cy = py + pv.oy +
           (int)((s_wig_pin_y * (float)pv.src_h - (float)pv.sy) * (float)pv.oh / (float)pv.sh);
    }
    /* A pin the swing's crop left outside the well is drawn at its edge. */
    if (cx < px + PH_PIN_R + 1) cx = px + PH_PIN_R + 1;
    if (cx > px + PH_W - PH_PIN_R - 1) cx = px + PH_W - PH_PIN_R - 1;
    if (cy < py + PH_PIN_R + 1) cy = py + PH_PIN_R + 1;
    if (cy > py + PH_H - PH_PIN_R - 1) cy = py + PH_H - PH_PIN_R - 1;
    outline(cx - PH_PIN_R - 1, cy - PH_PIN_R - 1, 2 * PH_PIN_R + 2, 2 * PH_PIN_R + 2, K_GROUND);
    outline(cx - PH_PIN_R, cy - PH_PIN_R, 2 * PH_PIN_R, 2 * PH_PIN_R, K_INK);
    outline(cx - PH_PIN_R + 1, cy - PH_PIN_R + 1, 2 * PH_PIN_R - 2, 2 * PH_PIN_R - 2, K_GROUND);
  }

  /* Back: the system button, at the header's own origin. This screen drew a
   * bare chevron and the word BACK straight on the ground, the viewfinder
   * drew a plate at 10,10 and every other screen a 44 px square at
   * hd_btn_x() - three treatments of the one control that is on every screen.
   * It is the same button in the same place everywhere now. */
  {
    const int bx0 = hd_btn_x();
    btn_back(bx0, HD_BTN_Y, s_pressed == IT_BACK);
    if (foc(SCR_PHOTO, IT_BACK)) focus_inset(bx0, HD_BTN_Y, HD_BTN_W, HD_BTN, K_INK);
  }

  /* The caption, one fact per line down the column: when, what kind, and
   * where in the gallery. The frame count was a line too - "4 frames" - and
   * it is the mark below instead: the gallery already says this with
   * four cells and saying it twice in two grammars is how an interface stops
   * having one. */
  /*
   * The facts go in a well, the way every other value on this interface does.
   *
   * This column had two grammars in it: bare type on bare ground at the top,
   * three rounded controls at the foot, and 114 px of nothing between them -
   * which is what makes a screen read as placed rather than composed, and is
   * the reason this one looked unfinished next to LOOK and ABOUT. A well is
   * the container the column never had; it also gives the gap above the
   * buttons an edge to be a gap FROM.
   *
   * The height is computed from the same conditions the drawing below uses,
   * because the well has to be painted before the type that sits on it.
   */
  /* MISSING counts the lenses a partial capture asked and has no file for,
   * from the card, so it is there from the first frame. DAMAGED counts files
   * on the card that would not decode, once the decode has tried them all.
   * One line: a lens missing outranks a frame damaged. */
  int missing = 0, damaged = 0;
  if (s_photo_partial) {
    for (int k = 0; k < 4; k++) missing += (s_photo_asked & (1u << k)) && !(s_photo_have & (1u << k));
  }
  const bool decoded = (s_wig_len >= 2 || s_quad_ready) && s_wig_count > 0;
  if (decoded) {
    for (int k = 0; k < 4; k++) damaged += (s_photo_have & (1u << k)) && !(s_wig_have & (1u << k));
  }
  const bool short_wiggle = missing > 0 || damaged > 0;
  /*
   * The facts, top to bottom (#247): when it was taken, what kind of capture
   * it is, and where it is in the gallery - PHOTO 37. The raw capture number
   * led here and said nothing a person can use: CAP_000039 is a folder name,
   * the same prefix on every capture, and the number in it is not the
   * gallery's count. The date leads in ink; the mode and the place are
   * quiet, the mode in ink once the Roll has it.
   *
   * All three in the caption face. The date does not fit the column in the
   * label face - 170 px for 14 OCT 18:02 against PH_FACT_W - and a date cut
   * to fit is no date. A photograph from before the clock was set reads NO
   * DATE: DATE NOT SET ran to 6 px from the well's right edge.
   */
  char mode[24];
  snprintf(mode, sizeof mode, "%s", s_photo_mode);
  upcase(mode);
  const int pos = photo_pos();
  const int blk_pad = PH_BLK_PAD;
  int blk_h = blk_pad + K_TYPE_CAPTION->line_h;
  if (mode[0] != '\0') blk_h += K_TYPE_CAPTION->line_h;
  if (pos > 0) blk_h += K_TYPE_CAPTION->line_h;
  if (short_wiggle) blk_h += 6 + K_TYPE_CAPTION->line_h;
  blk_h += 18 + K_TYPE_CAPTION->line_h + 6 + 14; /* CAMERAS, then the mark */
  blk_h += blk_pad;
  well(col_x, PH_CAP_Y - blk_pad, PH_COL_W, blk_h);

  int cy = PH_CAP_Y;
  {
    /* A date the clock never set is 1970 plus the uptime: said as such, not
     * printed as 1 JAN. */
    char when[24];
    if (pure_epoch_plausible(s_photo_ms)) date_words(when, sizeof when, s_photo_ms);
    else snprintf(when, sizeof when, "NO DATE");
    char fitted[32];
    text_fit(fitted, sizeof fitted, K_TYPE_CAPTION, when, PH_FACT_W);
    text(K_TYPE_CAPTION, fx, cy, fitted, K_INK);
    cy += K_TYPE_CAPTION->line_h;

    /* The mode, and whether the Roll has it. One space: WIGGLE  SENT with
     * two ran 136 px, over PH_FACT_W. The mode comes from the card's manifest,
     * so it is fitted first and the suffix always shows. */
    if (mode[0] != '\0') {
      char fitmode[24], sub[48];
      text_fit(fitmode, sizeof fitmode, K_TYPE_CAPTION, mode,
               PH_FACT_W - (s_photo_sent ? text_w(K_TYPE_CAPTION, " SENT") : 0));
      snprintf(sub, sizeof sub, "%s%s", fitmode, s_photo_sent ? " SENT" : "");
      text(K_TYPE_CAPTION, fx, cy, sub, s_photo_sent ? K_INK : K_INK_QUIET);
      cy += K_TYPE_CAPTION->line_h;
    }

    if (pos > 0) {
      char place[24];
      snprintf(place, sizeof place, "PHOTO %d", pos);
      text(K_TYPE_CAPTION, fx, cy, place, K_INK_QUIET);
      cy += K_TYPE_CAPTION->line_h;
    }
  }

  /*
   * A photograph short of a lens says so, on the caption's fourth line.
   *
   * It used to be four minus what DECODED, so a one-lens body's photograph
   * read "3 MISSING" for lenses that were never asked, and a frame on the card
   * that would not open read as one that never arrived. Now the two are
   * counted apart (above), from gallery.c's `have` and the decode's mask.
   * Said only when it is short - a complete photograph needs no note.
   *
   * In the column rather than over the picture: the well is a photograph and
   * nothing this firmware has to say belongs inside it.
   */
  if (short_wiggle) {
    char note[24];
    if (missing > 0) snprintf(note, sizeof note, "%d MISSING", missing);
    else snprintf(note, sizeof note, "%d DAMAGED", damaged);
    text(K_TYPE_CAPTION, fx, cy + 6, note, K_INK_QUIET);
    cy += 6 + K_TYPE_CAPTION->line_h;
  }

  /*
   * Which of the four lenses this photograph has, and what the body is
   * running on - in the middle of the column, which was 250 px of nothing
   * between the facts at the top and the buttons at the foot. Two clumps and
   * a hole is what a screen looks like when its content was placed rather
   * than composed.
   *
   * The mark is the gallery's, at the size a column can afford: the one
   * object in this interface that says four cameras, in the one place the
   * user is looking at what four cameras made.
   */
  {
    fm_cell_t st[4];
    /* By lens, as the gallery tile: on the card, lost from a partial
     * capture, or not asked. Once the decode has tried them all, a file on
     * the card that would not open is red too, so DAMAGED says which lens
     * the way MISSING does. */
    for (int k = 0; k < 4; k++) {
      const uint32_t b = 1u << k;
      if (s_photo_have & b) st[k] = (decoded && !(s_wig_have & b)) ? FM_LOST : FM_ON;
      else st[k] = (s_photo_partial && (s_photo_asked & b)) ? FM_LOST : FM_ABSENT;
    }
    /* Flowed from the caption rather than pinned to a constant. PH_FOUR_Y was
     * 132 and the caption grew past it the day the typeface changed, which put
     * "3 OF 4 FRAMES" through the mark. A column reads top to bottom; its
     * geometry should too. */
    /* The word above the mark, not under it. Every other label on this
     * interface sits over the thing it names - CODE over the code, NAME over
     * the name, MODE and FLASH and COLOUR over their values - and this was
     * the one caption written underneath, which is why the column read as
     * two facts and a loose row of squares rather than three labelled
     * things. */
    text(K_TYPE_CAPTION, fx, cy + 18, "CAMERAS", K_INK_QUIET);
    const int fy4 = cy + 18 + K_TYPE_CAPTION->line_h + 6;
    four_mark(fx, fy4, 14, st);
    cy = fy4 + 14;
  }
  /* The card and the power source used to be a line at the foot of this well.
   * The page buttons below took its room; the header carries both readings on
   * every other screen and the finder's bar carries them on SHOOT. */

  /*
   * The previous and next photograph, side by side above the stack. Greyed
   * at the roll's two ends rather than hidden, the way the gallery's page
   * buttons are: a control that disappears moves the other one. Within the
   * page a step opens the neighbour here; at the page's edge it turns the
   * page and opens the near end of the next one (photo_seek_poll()). While
   * that page is read both stay live: they were live a moment ago, and a
   * pair that greys for a few hundred milliseconds reads as a fault.
   */
  const int bh = PH_BTN_H, bx = col_x, bw = PH_BTN_W;
  {
    int ignored;
    const bool has_prev = s_photo_seek != 0 || photo_neighbour(-1, &ignored);
    const bool has_next = s_photo_seek != 0 || photo_neighbour(1, &ignored);
    /* Half the column each, not 52 px squares: the pair is one row of the
     * column, on the same two edges as the three buttons under it. */
    const int nx0 = bx + PH_PN_W + PH_BTN_GAP;
    btn_pager(bx, PH_PN_Y, PH_PN_W, PH_PN_H, false, has_prev, s_pressed == P_IT_PREV, K_GROUND);
    btn_pager(nx0, PH_PN_Y, PH_PN_W, PH_PN_H, true, has_next, s_pressed == P_IT_NEXT, K_GROUND);
  }

  /* The three controls, stacked at the foot of the column: DELETE at the top,
   * furthest from where the thumb rests, SEND TO ROLL in the middle and
   * FAVOURITE at the foot. */

  const int dy = PH_BTN_Y(0);
  const bool dd = s_pressed == P_IT_DELETE;
  /* Deleting a photograph is the one destructive thing a finger can reach on
   * this screen, and it is the only red on it. */
  btn_text(bx, dy, bw, bh, dd ? CTL_DANGER_DOWN : CTL_DANGER, K_GROUND, "DELETE", ICON_N);
  /* Through foc(), not the raw array. P_IT_DELETE is 0 and s_focus[] starts
   * zeroed, so reading it directly put a focus ring on DELETE the first time
   * any photograph was opened, on a body whose only input is a finger. */
  if (foc(SCR_PHOTO, P_IT_DELETE)) focus_inset(bx, dy, bw, bh, K_INK);

  /* The star carries the state and the word carries the action, which is why
   * the label does not change between them: a button reading "UNFAVOURITE" on
   * a photograph that IS one, next to a lit star, says the same thing twice
   * and in two different grammars. The chip fills when it is a favourite, the
   * same way a live segment does on every other screen here. */
  const int fy = PH_BTN_Y(2);
  const bool fd = s_pressed == P_IT_FAV;
  /* Pressed is the launch shade; set is the ink, the way a live segment is. */
  btn_text(bx, fy, bw, bh, fd ? CTL_DOWN : s_photo_fav ? CTL_ON : CTL_REST, K_GROUND, "FAVOURITE",
           ICON_STAR);
  if (foc(SCR_PHOTO, P_IT_FAV)) focus_inset(bx, fy, bw, bh, K_INK);

  /* Live while the body is on a Roll; asleep, in the same shape, when it is
   * not - a control that vanishes teaches nothing. Asleep, it does not take
   * the launch shade under a finger (press_dead()). */
  const int ry = PH_BTN_Y(1);
  const bool on_roll = roll_state_active();
  const bool rd = s_pressed == P_IT_ROLL && on_roll;
  btn_text(bx, ry, bw, bh, rd ? CTL_DOWN : on_roll ? CTL_REST : CTL_DEAD, K_GROUND, "SEND TO ROLL",
           ICON_N);
  if (foc(SCR_PHOTO, P_IT_ROLL)) focus_inset(bx, ry, bw, bh, K_INK);
}
