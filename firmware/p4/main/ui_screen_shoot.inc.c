/* ui.c, part: shoot_look_name, sh_panel, draw_shoot. Included by ui.c only. */

/* look_display() lives with the LOOK screen's other look plumbing, 200 lines
 * below. The finder needs the same string - the same look, spelled the same
 * way - and a second copy of that lookup is how two screens start disagreeing
 * about which look is loaded. */
static void look_display(char *out, size_t cap);

/**
 * The look's name for the status bar, remembered between frames.
 *
 * look_display() walks the recipe list to turn an id into a name:
 * kdp_recipes_name() is a cJSON_GetArrayItem per entry - O(n^2) over up to 35
 * looks - and it takes a critical section for every custom one, which disables
 * interrupts. That is fine on LOOK, which repaints when a finger lands. On the
 * finder it would run about seventeen times a second for an answer that
 * changes when someone visits another screen.
 *
 * So the walk happens only when the id under it changes. The id itself is
 * cheap: one config read in WIGGLE, up to four in QUAD with target ALL.
 *
 * Keyed on the id, which means a look RENAMED in Studio while the finder is
 * open keeps its old name here until the id changes or the screen is left.
 * Worth it: the alternative is the walk, and a rename mid-frame is not a thing
 * anyone does with the camera held up.
 */
static const char *shoot_look_name(void) {
  static char s_id[KDP_RECIPE_ID_MAX];
  static char s_name[KDP_RECIPE_NAME_MAX];
  static bool s_have;

  char cur[KDP_RECIPE_ID_MAX];
  /* False is QUAD/ALL with four slots that disagree, where look_current_id
   * leaves cam1's id in the buffer - a legal id, and the wrong cache key. \x01
   * cannot appear in one (^[a-z0-9][a-z0-9-]*$), so it is the key for MIXED. */
  if (!look_current_id(cur, sizeof cur)) snprintf(cur, sizeof cur, "\x01");
  if (!s_have || strcmp(cur, s_id) != 0) {
    snprintf(s_id, sizeof s_id, "%s", cur);
    look_display(s_name, sizeof s_name);
    s_have = true;
  }
  return s_name;
}

/** One panel of the status bar: the recess, and its reading inside it.
 *  `down` is the pressed face, for the panels that are a control. */
static int sh_panel(int x, int w, const char *s, bool down) {
  round_rect(x, SH_PN_Y, w, SH_PN_H, UI_R, down ? K_ON : K_GROUND);
  text(K_TYPE_CAPTION, x + SH_PN_PAD, SH_PN_Y + (SH_PN_H - K_TYPE_CAPTION->line_h) / 2, s,
       down ? K_ON_INK : K_INK);
  return x + w + SH_PN_GAP;
}

/**
 * SHOOT: four streams, a way back, and how the next photograph will be taken.
 *
 * The decisions are made on LOOK - mode, flash, which look - because choosing
 * is not part of seeing. But a viewfinder that cannot tell you what it is set
 * to makes you leave it to check, which is worse than a 34 px bar. So the
 * finder states them and changes none of them: everything on the strip is a
 * reading, and a press on it opens LOOK. The only other things that can be
 * pressed are the way out and, on a pane with no picture, its restart.
 *
 * Nothing on the strip is invented. Mode and flash are the config fields LOOK
 * writes, the look is the string LOOK's picker shows, and the count is the
 * panes that decoded a frame this pass - the same fact that decided whether
 * each quarter got a picture or a reason.
 */
static void draw_shoot(void) {
  s_sh_dead = 0;
  s_sh_live = 0;
  const bool starting = cams_starting();
  const bool in_flight = capture_in_flight();
  /* Which of the four are on screen, as the mark rather than as a sentence.
   * Filled in by the pane loop below, for the same reason `live` is: what the
   * strip reports is what the screen is showing. */
  fm_cell_t cams_st[4] = {FM_OFF, FM_OFF, FM_OFF, FM_OFF};
  int live = 0;
  const finder_view_t fv = finder_view();
  for (int i = 0; i < 4; i++) {
    int px, py;
    sh_pane_rect(i, &px, &py);

    const uint16_t *tile = viewfinder_ready() ? viewfinder_tile(i) : NULL;
    vf_status_t st = {0};
    if (viewfinder_ready()) viewfinder_status(i, &st);

    if (tile != NULL) {
      if (fv == FINDER_FOUR) sh_blit(tile, px, py);
      /* Counted here rather than from viewfinder_status(): what the strip
       * reports is what the screen is showing. A pane with pixels on it is a
       * camera that answered, whatever the status word says a moment later.
       * In the one view the strip still counts the four: it is about the
       * lenses, and the view is about the picture. */
      live++;
      cams_st[i] = FM_ON;
      s_sh_live |= (uint8_t)(1u << i);
      continue;
    }
    if (fv != FINDER_FOUR) continue; /* the one view says it once, below */

    /* No pixels. Say so quietly, because this is the one state where the
     * screen has nothing better to show, and offer the fix. */
    fill(px, py, SH_PANE_W, SH_PANE_H, K_GROUND);
    const bool settling = st.state == VF_NO_LINK &&
                          esp_timer_get_time() - s_shoot_since_us < SH_SETTLE_US;
    if (!settling) sh_dead_pane(i, px + SH_PANE_W / 2, starting, in_flight);
  }
  if (fv != FINDER_FOUR) draw_finder_one(fv, starting, in_flight);

  /* ---- the way out ---- */

  /* The back button with its word, pressed the way every control is. */
  const int sbx = sh_back_x();
  btn_text(sbx, SH_BACK_Y, SH_BACK_W, SH_BACK_H, s_pressed == SH_IT_BACK ? CTL_DOWN : CTL_REST,
           K_GROUND, "MENU", ICON_BACK);
  if (foc(SCR_SHOOT, SH_IT_BACK)) focus_inset(sbx, SH_BACK_Y, SH_BACK_W, SH_BACK_H, K_INK);

  /* The view, beside MENU: its words are the view a tap goes to. */
  btn_text(sh_view_x(), SH_VIEW_Y, SH_VIEW_W, SH_VIEW_H,
           s_pressed == SH_IT_VIEW ? CTL_DOWN : CTL_REST, K_GROUND, FINDER_NAMES[finder_next(fv)], ICON_N);

  /* ATTACHED LIGHT on: the shutter on the glass, for a light that covers the
   * key. Off: nothing here is drawn and nothing is hit. */
  s_sh_fire = config_bool("shoot.attachedLight", false);
  if (s_sh_fire) {
    /* The word a row is set in, not the bar's caption: it is read at a
     * glance, with the camera up. */
    const int fx = sh_fire_x();
    const uint16_t ink = ctl_face(fx, SH_FIRE_Y, SH_FIRE_W, SH_FIRE_H, UI_R,
                                  s_pressed == SH_IT_FIRE ? CTL_DOWN : CTL_REST, K_GROUND);
    text_mid(K_TYPE_LABEL, fx + SH_FIRE_W / 2, SH_FIRE_Y + (SH_FIRE_H - K_TYPE_LABEL->line_h) / 2, "SHOOT", ink);
  }

  /* ---- how it will shoot ---- */

  /* No flash fitted, no flash panel (#247): D4-V1 has had nothing to fire
   * since ECN-0003, and AUTO on the bar promised light that does not exist.
   * The panel and its gap go; the look's panel takes the room. */
  const bool flash_fitted = capture_has_flash();
  const char *const flash = FLASH_NAMES[flash_index()];
  /* `live` counts the four panes, so this is nine characters. The buffer is
   * sized for a full int anyway: the compiler cannot see the bound and
   * -Werror=format-truncation is right to insist, and a buffer that only fits
   * the value the code happens to produce is one refactor from a cut string. */
  /* Only when one is missing: four cells and "4/4" said the same thing
   * twice, and the bar at rest should be the picture's settings. */
  char cams[24] = "";
  if (live < 4) snprintf(cams, sizeof cams, "%d/4", live);

  /* The bolt labels the flash panel so the word does not have to. ICON_BOLT
   * is 16 px tall and 10 wide in its box; the panel is 28. */
  const int bolt_w = 10, bolt_gap = 6;
  const char *const mode = mode_is_quad() ? "QUAD" : "WIGGLE";
  const int w_mode = text_w(K_TYPE_CAPTION, mode) + 2 * SH_PN_PAD;
  const int w_flash = flash_fitted ? bolt_w + bolt_gap + text_w(K_TYPE_CAPTION, flash) + 2 * SH_PN_PAD : 0;
  const int g_flash = flash_fitted ? SH_PN_GAP : 0;
  /* The mark, then the count. Four cells at the floor and three 6 px gaps. */
#define SH_FM_CELL FM_CELL_MIN
#define SH_FM_W (4 * SH_FM_CELL + 3 * FM_GAP)
  const int w_cams = SH_FM_W + (cams[0] != '\0' ? 10 + text_w(K_TYPE_CAPTION, cams) : 0) + 2 * SH_PN_PAD;

  AUDIT_CHROME(true);
  fill(0, SH_BAR_Y, UI_W, SH_BAR_H, K_FACE);
  /* Raised, unlike the menu's, which sits inside a window frame that supplies
   * the edge. This screen has no frame - the panes run to all four sides - so
   * the bar draws its own, and the white top line is what separates it from
   * the picture rather than a keyline that belongs to neither. */

  /* The card and the Studio link, in their own panels beside the four, and
   * only when they have something to say. The card speaks when it is short
   * or missing: a healthy card's count is a number nobody acts on, and the
   * finder is for the picture. The link says STUDIO while Studio is talking.
   * A panel with nothing to say is not drawn: no width, no gap. */
  const storage_status_t sd_bar = *sd_status();
  char card_bar[24] = "";
  /* While the card pill is up it owns the card: the bar counts at 6 MB a
   * photograph and the pill at capture.c's reserve, so at 2048x1536 the bar
   * read LAST 1 under CARD FULL. The count hides the pill, so the bar keeps
   * the card then. */
  if (card_abnormal(&sd_bar) && (timer_counting() || sh_card_pill(&sd_bar) == NULL))
    card_words(card_bar, sizeof card_bar, &sd_bar);
  const char *const pwr_bar = link_words(usb_attached());
  const int w_card = card_bar[0] != '\0' ? text_w(K_TYPE_CAPTION, card_bar) + 2 * SH_PN_PAD : 0;
  const int w_pwr = pwr_bar != NULL ? text_w(K_TYPE_CAPTION, pwr_bar) + 2 * SH_PN_PAD : 0;
  const int g_card = w_card > 0 ? SH_PN_GAP : 0;
  const int g_pwr = w_pwr > 0 ? SH_PN_GAP : 0;

  /*
   * Two groups and the timer, and the hand decides which end each takes.
   *
   * The three DECISIONS - mode, flash, look - are the group a thumb changes,
   * so they sit at the hand's end of the bar and press as one control that
   * opens LOOK; the READINGS - cameras, link, card - are the group
   * nobody presses, so they take the far end. The TIMER panel is outermost
   * at the hand's end, beyond MODE: its own control, which changes in place,
   * and the one a thumb reaches first. The panels start and end on the page
   * margin, which is where the MENU button above them starts.
   *
   * The look takes what is left between the two groups: one elastic panel
   * and the rest sized to their contents, which is the split the menu's
   * status bar used. A look's name may be 40 characters by the wire
   * contract, so it is the one reading that can outgrow its panel - and the
   * elastic panel is the one that can afford to cut it.
   */
  const bool set_down = s_pressed == SH_IT_LOOK;
  /* Sized for the longer of its two words, so nothing on the bar moves when
   * it is pressed. */
  const int w_tm = text_w(K_TYPE_CAPTION, "TIMER 10 S") + 2 * SH_PN_PAD;
  const int tm_x = from_hand(PAGE_M, w_tm);
  const int w_read = w_cams + g_pwr + w_pwr + g_card + w_card;
  const int read_x0 = s_right_hand ? PAGE_M : UI_W - PAGE_M - w_read;
  const int set_x0 = s_right_hand ? read_x0 + w_read + SH_PN_GAP : tm_x + w_tm + SH_PN_GAP;
  const int set_x1 = s_right_hand ? tm_x - SH_PN_GAP : UI_W - PAGE_M - w_read - SH_PN_GAP;
  s_sh_set_x0 = set_x0;
  s_sh_set_x1 = set_x1;

  /* The readings, cameras outermost. */
  int cams_x, pwr_x, card_x;
  if (s_right_hand) {
    cams_x = read_x0;
    pwr_x = cams_x + w_cams + g_pwr;
    card_x = pwr_x + w_pwr + g_card;
  } else {
    card_x = read_x0;
    pwr_x = card_x + w_card + g_card;
    cams_x = pwr_x + w_pwr + g_pwr;
  }
  if (w_card > 0) sh_panel(card_x, w_card, card_bar, false);
  if (w_pwr > 0) sh_panel(pwr_x, w_pwr, pwr_bar, false);

  /* The decisions, mode outermost, look nearest the readings. */
  int mode_x, flash_x, look_x;
  const int w_look = (set_x1 - set_x0) - w_mode - SH_PN_GAP - w_flash - g_flash;
  if (s_right_hand) {
    mode_x = set_x1 - w_mode;
    flash_x = mode_x - SH_PN_GAP - w_flash;
    look_x = set_x0;
  } else {
    mode_x = set_x0;
    flash_x = mode_x + w_mode + SH_PN_GAP;
    look_x = flash_x + w_flash + g_flash;
  }
  sh_panel(mode_x, w_mode, mode, set_down);
  if (flash_fitted) {
    /* The flash panel by hand, because it is the one with a glyph in it. */
    const uint16_t ink = set_down ? K_ON_INK : K_INK;
    round_rect(flash_x, SH_PN_Y, w_flash, SH_PN_H, UI_R, set_down ? K_ON : K_GROUND);
    icon(ICON_BOLT, flash_x + SH_PN_PAD + bolt_w / 2, SH_PN_Y + SH_PN_H / 2, ink);
    text(K_TYPE_CAPTION, flash_x + SH_PN_PAD + bolt_w + bolt_gap,
         SH_PN_Y + (SH_PN_H - K_TYPE_CAPTION->line_h) / 2, flash, ink);
  }
  if (w_look > 2 * SH_PN_PAD + 24) {
    char look[KDP_RECIPE_ID_MAX + 4];
    text_fit(look, sizeof look, K_TYPE_CAPTION, shoot_look_name(), w_look - 2 * SH_PN_PAD);
    sh_panel(look_x, w_look, look, set_down);
  }
  if (foc(SCR_SHOOT, SH_IT_LOOK)) focus_inset(set_x0, SH_PN_Y, set_x1 - set_x0, SH_PN_H, K_INK);
  {
    /* The timer. Its own control, so a 2 px ink rule stands in the gap
     * between it and the decisions it is not part of: WIGGLE TIMER OFF read
     * as one phrase. On is a K_SEL fill, the colour of every setting that is
     * on; off is the page with quiet words. A state told by the ink's tone
     * alone was the only one on the glass. Never a bare OFF: the flash
     * panel, two along past MODE, can say OFF too. */
    const bool tm_down = s_pressed == SH_IT_TIMER;
    fill(s_right_hand ? tm_x - SH_PN_GAP : tm_x + w_tm, SH_PN_Y, SH_PN_GAP, SH_PN_H, K_INK);
    round_rect(tm_x, SH_PN_Y, w_tm, SH_PN_H, UI_R, tm_down ? K_ON : s_timer_on ? K_SEL : K_GROUND);
    text(K_TYPE_CAPTION, tm_x + SH_PN_PAD, SH_PN_Y + (SH_PN_H - K_TYPE_CAPTION->line_h) / 2,
         s_timer_on ? "TIMER 10 S" : "TIMER OFF",
         tm_down ? K_ON_INK : s_timer_on ? K_SEL_INK : K_INK_QUIET);
    if (foc(SCR_SHOOT, SH_IT_TIMER)) focus_inset(tm_x, SH_PN_Y, w_tm, SH_PN_H, K_INK);
  }
  /*
   * The four, in the one place the four lenses are actually in front of you.
   *
   * This panel said "4/4 LIVE" in words, on the only screen where the mark
   * that means four-frames-in-hand was missing - it is under every tile in
   * the gallery, across the capture banner, beside an opened photograph and
   * counting up through the boot splash, and not on the viewfinder. The
   * product's own glyph belongs where its subject is.
   */
  {
    well(cams_x, SH_PN_Y, w_cams, SH_PN_H);
    four_mark(cams_x + SH_PN_PAD, SH_PN_Y + (SH_PN_H - SH_FM_CELL) / 2, SH_FM_CELL, cams_st);
    if (cams[0] != '\0')
      text(K_TYPE_CAPTION, cams_x + SH_PN_PAD + SH_FM_W + 10,
           SH_PN_Y + (SH_PN_H - K_TYPE_CAPTION->line_h) / 2, cams, K_INK);
  }
  AUDIT_CHROME(false);
}
