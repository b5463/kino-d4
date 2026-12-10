/* ui.c, part: the header and its readings, rows, fact rows, toggle, segments, human_bytes. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Shared chrome                                                       */
/* ------------------------------------------------------------------ */

/*
 * The title bar, and the three surfaces it is made of.
 *
 * It was a navy plate floating in the 4 px gap inside the window frame, with a
 * chevron drawn nearly edge to edge in a box that was almost square. Three
 * things were wrong with that and all three are geometry: a caption bar in this
 * grammar sits ON a raised bar rather than in a hole, a system button carries a
 * glyph with air round it, and the caption is inset from the left of the plate
 * rather than starting at it.
 *
 * HEAD_H is unchanged at 62 px on purpose. hit_test() sends the whole band back
 * with `y < HEAD_H` and that is the right target - a 44 px button is smaller
 * than a thumb - so the drawing had to fit the existing rectangle rather than
 * the other way round.
 */

/* PREV and NEXT are header system buttons in the cluster beside Back, on the
 * hand's side of the bar - hd_prev_x() and hd_next_x(), declared with the
 * rest of the header geometry, because draw_header() has to keep its own
 * readings clear of them and a constant two thousand lines away is one
 * nobody checks. */

/** Whether this screen's header carries the page pair. */
static bool hd_paging(screen_t s) { return s == SCR_GALLERY && gallery_pages() > 1; }

/** How much of the bar the button cluster takes, plate gap included. */
static int hd_cluster_w(screen_t s) {
  return HD_BTN_W + HD_BTN_GAP + (hd_paging(s) ? 2 * HD_BTN_W + PAIR_GAP + HD_BTN_GAP : 0);
}

/*
 * What needs attention, at the right end of whatever bar the screen has.
 *
 * This used to be on two screens out of six - the menu's status bar, and half
 * of it on the viewfinder's. It is on every screen now, and it speaks only
 * when something is short, missing or talking: a card under the low line,
 * Studio on the link. A reading that is always there and always fine is one
 * nobody reads by the time it matters.
 *
 * There is no fuel gauge and no power-source pin on this board, so nothing
 * here says what the camera runs on: a guess would be invented.
 *
 * Returns the left edge of what it drew, so a caller with something else on
 * the same line can end before it.
 */
/*
 * The header bar's rhythm, and why it is two numbers and not four.
 *
 * Measured on the gallery, the bar held six readings separated by gaps of 14,
 * 34, 39 and 22 px - while the gap between two WORDS of one reading is 10.
 * A 14 px separator is four pixels wider than a word space, so "GALLERY" and
 * "2 OF 3" read as one phrase and the whole bar collapsed into a single run
 * of type nobody could parse.
 *
 * Two gaps, and they have to be far enough apart to be told apart at arm's
 * length: readings inside a group are one space, groups are another, and
 * nothing else on the bar is spaced by eye.
 */
#define BAR_READ_GAP 26 /* between two readings of the same group */
#define BAR_GROUP_GAP 40 /* between the title and the readings */
/* Where the last header drew its chip, x0..x1; equal when it drew none. Set
 * by the draw and read by the hit test, the same rule as s_list_top. */
static int s_chip_x0, s_chip_x1;
#define CHIP_SLOP 13 /* the target past the chip's words, each side: half a reading gap */

/**
 * The readout: everything on the right of the header bar, laid by one
 * function at one rhythm.
 *
 * Five readings can want this space - the screen's own (the gallery's count),
 * a condition chip, how much card is left, whether Studio is talking, and
 * whatever the screen wants nearest its right edge (the gallery's page
 * position) - and on a 622 px plate beside a 170 px title they do not all
 * fit. Two things follow, and neither is optional.
 *
 * **They are laid on one rhythm.** Measured before this existed, the bar's
 * separators were 14, 34, 39 and 22 px while the gap between two WORDS of one
 * reading is 10. A 14 px separator is four pixels wider than a word space, so
 * the title and the reading beside it read as a single phrase and the whole
 * bar collapsed into a run of type nobody could parse.
 *
 * **They are dropped by importance, not by position.** The first version laid
 * them right to left and dropped whatever it reached when it ran out of room,
 * which meant the gallery lost its photograph count - the one reading that
 * screen exists to show - because the count happened to be laid last, and by
 * two pixels. Everything is measured first, kept in priority order, and only
 * then placed:
 *
 *   1 the condition chip   the only reading a person has to act on
 *   2 the screen's own     what you came to this screen to see
 *   3 the page position    where you are, and what the page pair beside it
 *                          will change: it labels two buttons
 *   4 the card             how many photographs are left, when short
 *   5 the Studio link      true, and the least urgent thing on the bar
 *
 * Returns the group's left edge, so the screen can keep its title clear of it.
 */
static int chrome_state(int left, int right, int y, uint16_t ink, const char *first,
                        const char *last) {
  /* From the pass cache, which copies storage.c's figures: never a FatFs
   * call in a draw (#248). */
  const storage_status_t sd = *sd_status();
  const char *const pwr = link_words(usb_attached());

  /* The chip exists only when a WARN or a FAULT does, so an unmarked bar
   * means a camera with nothing to act on - which is the reading that has to
   * be trustworthy for the mark to be worth anything. A NOTE (the clock on
   * UTC, the cameras not measured) stays on STATUS. The chip is a target:
   * it opens STATUS (hd_chip_at()); the rest of the band still goes back. */
  /* The worst condition's short name, not its severity: "PROBLEM" said a lens
   * was down and a card was missing in one word. Red on a FAULT, the ink on a
   * WARN, so the one reading that asks for something is not in the quiet ink
   * of the readings beside it. */
  const cond_t *const worst = conditions_at(0);
  const bool chip = worst != NULL && worst->sev >= COND_WARN;
  char cnt[24] = "";
  if (chip) chip_words(cnt, sizeof cnt, worst);

  /* The card, only when it is short or missing, and not when the chip
   * already names it. */
  char card[24] = "";
  if (card_abnormal(&sd) && !(chip && cond_is_card(worst->id))) card_words(card, sizeof card, &sd);

  /* Spatial order, left to right, with the priority each one is kept by. */
  struct {
    const char *s;
    int prio;
    bool keep;
    int w;
  } it[5] = {
      {last, 2, false, 0},  {NULL, 1, false, 0}, {card, 4, false, 0},
      {pwr, 5, false, 0},   {first, 3, false, 0},
  };
  it[1].s = chip ? cnt : NULL;

  for (int i = 0; i < 5; i++) {
    if (it[i].s == NULL || it[i].s[0] == '\0') continue;
    it[i].w = text_w(K_TYPE_CAPTION, it[i].s);
  }

  /* Keep what fits, most important first. */
  int used = 0, kept = 0;
  for (int p = 1; p <= 5; p++) {
    for (int i = 0; i < 5; i++) {
      if (it[i].prio != p || it[i].w == 0) continue;
      const int need = it[i].w + (kept > 0 ? BAR_READ_GAP : 0);
      if (used + need > right - left) continue;
      used += need;
      kept++;
      it[i].keep = true;
    }
  }

  /* And place them, right to left, in spatial order. */
  int x = right;
  s_chip_x0 = s_chip_x1 = 0;
  AUDIT_ALIGN(1); /* packed from the right: no left edge */
  for (int i = 4; i >= 0; i--) {
    if (!it[i].keep) continue;
    x -= it[i].w;
    if (i == 1) {
      /* Under a finger the chip inverts, like every control. */
      const bool down = s_pressed == IT_CHIP && s_dialog == DLG_NONE;
      s_chip_x0 = x;
      s_chip_x1 = x + it[i].w;
      if (down) fill(x - GRID, HD_BTN_Y, it[i].w + 2 * GRID, HD_BTN, K_ON);
      text(K_TYPE_CAPTION, x, y, it[i].s, down ? K_ON_INK : sev_ink(worst->sev));
    } else {
      text(K_TYPE_CAPTION, x, y, it[i].s, ink);
    }
    x -= BAR_READ_GAP;
  }
  AUDIT_ALIGN(-1);
  return kept > 0 ? x + BAR_READ_GAP : right;
}

/**
 * Where the caption plate ends.
 *
 * The gallery puts two page buttons at the bar's right end, so on that screen
 * the plate stops short of them. It used to be drawn full width and then have
 * a rectangle of the page's own colour painted back over its right end - a
 * square patch cut into a rounded plate, which left the one surface on every
 * screen with a hard-cut edge in a product where every other surface has the
 * same corner. Patching a shape to the size you wanted is a habit from an
 * interface made of rectangles; here the plate is simply drawn at the width
 * it needs.
 */
/* The plate takes whatever the button cluster leaves, on the far side. */
static int hd_plate_x(screen_t s) { return s_right_hand ? PAGE_M : PAGE_M + hd_cluster_w(s); }
static int hd_plate_right(screen_t s) {
  return s_right_hand ? UI_W - PAGE_M - hd_cluster_w(s) : UI_W - PAGE_M;
}

/** Where chrome_state() ends on a header screen: just short of the buttons. */
static int head_state_right(screen_t s) { return hd_plate_right(s) - 4; }

/*
 * Whether x is on the header chip's target: its words and CHIP_SLOP each
 * side, 52 px at least, kept inside the plate so it never reaches Back or
 * the page pair. The band is HEAD_H tall. Not on STATUS: the chip opens it.
 */
static bool hd_chip_at(screen_t s, int x) {
  if (s == SCR_STATUS || s_chip_x1 <= s_chip_x0) return false;
  int x0 = s_chip_x0 - CHIP_SLOP, x1 = s_chip_x1 + CHIP_SLOP;
  if (x1 - x0 < BTN_SQ) {
    x0 = (s_chip_x0 + s_chip_x1 - BTN_SQ) / 2;
    x1 = x0 + BTN_SQ;
  }
  if (x1 > hd_plate_right(s)) x1 = hd_plate_right(s);
  if (x0 < hd_plate_x(s)) x0 = hd_plate_x(s);
  return x >= x0 && x < x1;
}

/* What the screen wants at the two ends of the readout group, set before
 * draw_header() runs - it lays the whole group and nothing else may. */
static char s_head_first[32]; /* "%d / %d": two ints and a separator, 25 at most */
static char s_head_last[32];


/*
 * Whether a toast stands in this screen's readings. The menu and GALLERY are
 * targets bezel to bezel and picture to picture: there is no place on either
 * that is neither a control nor a reading. So the toast takes the line of
 * readings, which yields while it is up - the plate's status line on the
 * menu, the header's readings and chip on GALLERY - and covers nothing.
 * Defined with the toast: toast_expired() is in ui_feedback_toast.inc.c.
 */
static bool toast_expired(void);
static bool toast_owns_readings(screen_t s) {
  return s_screen == s && (s == SCR_MENU || s == SCR_GALLERY) && s_toast[0] != '\0' && !toast_expired();
}

static void draw_header(screen_t s) {
  fill(0, 0, UI_W, HEAD_H, K_FACE);

  /* No plate. The screen's name sits on the ground in K_TITLE, the ink,
   * the readings beside it in the quiet ink, and one hairline under
   * the whole band separates the header from the page. The plate was the
   * brightest object on every screen and it carried one word. */
  const int cap_x = hd_plate_x(s);
  fill(0, HEAD_H - 2, UI_W, 2, K_INK);

  /* Back, as a system button on the hand's side. The mark is ICON_BACK, an
   * arrow: the pager's chevrons are the item before and after, and the way
   * out of a screen is not the item before. */
  const int bx = hd_btn_x();
  btn_back(bx, HD_BTN_Y, s_pressed == IT_BACK);
  /* Nothing sets focus to IT_BACK today - touch deliberately does not, and
   * there are no direction keys on this body - but the button is a focusable
   * control the moment there are, and a header that cannot show focus is the
   * one place a d-pad would strand a user. Two comparisons per header. */
  if (foc(s, IT_BACK)) focus_inset(bx, HD_BTN_Y, HD_BTN_W, HD_BTN, K_INK);

  const char *name = SCREEN_NAME[s];
  if (name != NULL) {
    /* At 1. Twice the face is 62 px of capital in a 60 px bar: the glass
     * cut the tops, and that read as a fault, not as a decision (#280). */
    text(K_TYPE_TITLE, cap_x + 2, HD_CAP_Y + (HD_CAP_H - K_TYPE_TITLE->line_h) / 2, name, K_TITLE);
  }
  /* A toast up on GALLERY stands where the readings are: no chip, so no
   * chip target, until it goes. */
  if (toast_owns_readings(s)) {
    s_chip_x0 = s_chip_x1 = 0;
    return;
  }
  chrome_state(
      cap_x + 2 + (name != NULL ? text_w(K_TYPE_TITLE, name) : 0) + BAR_GROUP_GAP,
      head_state_right(s), HD_CAP_Y + (HD_CAP_H - K_TYPE_CAPTION->line_h) / 2, K_INK_QUIET,
      s == SCR_GALLERY ? s_head_first : NULL, s == SCR_GALLERY ? s_head_last : NULL);
}

/**
 * A group: a caption, and the field it names.
 *
 * The screens carried bare captions - MODE, FLASH, VOLUME, CAM IDLE - set
 * above controls with no container at all, which is the half-finished look:
 * the words belong to the control under them and nothing said so. This was an
 * etched frame with the legend cut into its top edge, which is the 1998
 * answer and a good one; with no bevels left in the product the frame has
 * nothing to be etched into, so the caption sits above a flat field instead.
 *
 * The caption is the technical role and is set in the face that carries every
 * technical role on the interface. `note` is the right-hand half of the same
 * line - "Both modes capture four frames", a list position - and stays in the
 * reading face, because it is a remark and not a name.
 *
 * `ink` is the caption's, for exactly one caller: the BRIGHTNESS group on
 * DISPLAY names a setting this body does not have and has said so in grey
 * since it was written. A full-strength caption over a grey sentence would
 * put the two halves of that statement in different voices.
 */
/*
 * No box (#283): the band under a legend has its own 2 px
 * K_INK frame, and a 1 px K_EDGE box round that was a frame in a frame. The
 * legend alone names the band, GROUP_LEGEND_H above it and further from the
 * group before: what says which band a word names is the distance.
 */
#define GROUP_LEGEND_H 20 /* the CAPTION line and 2 px: the legend's top to its band */


/**
 * A row of a list, and every list on the product is made of these.
 *
 *   01   DISPLAY
 *        2 min                                                            >
 *
 * Three pieces of information in three voices: a position, a name, and what
 * the name is currently set to. The version before this was one line with the
 * name at the left and the value pushed to the right edge, half a screen
 * away, which is a table of two columns rather than a list of things - at
 * arm's length the eye had to cross the panel and come back to read one
 * setting. It is also the layout that collided the moment the typeface
 * changed, because "does the value reach the title" was never checked, only
 * observed to be true of the face it was drawn in.
 *
 * `idx` is the row's position. `numbered` prints it - a settings list is a
 * set of destinations and the number helps; a read-only table has positions
 * but nobody counts them. `tone` says what kind of row it is (row_tone_t).
 *
 * A row shorter than two lines falls back to one, with the value measured
 * against the title and truncated rather than drawn through it. That is the
 * narrow second column on ABOUT, and the fallback exists so that a layout
 * this primitive cannot honour degrades to a legible row instead of an
 * illegible one.
 */
/*
 * What a row does, which sets its inks. Every row is the page at rest; only
 * the press, the rule and the words differ.
 *
 *   ROW_PLAIN    a list row, and a dialog's action that loses nothing. At
 *                rest K_INK and a K_INK rule; pressed K_ON with K_ON_INK.
 *   ROW_DANGER   a row or a dialog's action that erases: DELETE ALL PHOTOS,
 *                FORMAT CARD, FACTORY RESET. At rest K_FAULT_INK words and
 *                rule; pressed the K_FAULT fill with the ground's ink;
 *                disabled, dim words and a K_INK rule like any other row.
 *   ROW_CANCEL   the way out of a dialog: K_INK on K_OFF, one step up from
 *                the dialog's own surface so it reads as a row on it.
 *
 * The non-destructive action used to sit filled with the accent at rest,
 * K_INK on it at 2.4:1 (#176); a fill is for the moment of a press.
 */
typedef enum { ROW_PLAIN, ROW_DANGER, ROW_CANCEL } row_tone_t;

static void draw_row_face(int x, int w, int y, int h, int idx, bool numbered, bool focused,
                          bool pressed, bool enabled, const char *title, const char *value,
                          bool arrow, row_tone_t tone) {
  /*
   * A press changes the face; focus only adds the ring.
   *
   * They were the same thing - `focused || pressed` filled the row with the
   * accent - which meant the confirm dialog opened with CANCEL painted as the
   * brightest object on the panel, because focus starts there. A row that is
   * merely where the keyboard is must not look like the row that is about to
   * happen, and on a destructive question that is not a style point.
   */
  const uint16_t face = !pressed ? K_GROUND : tone == ROW_DANGER ? K_FAULT : K_ON;
  const uint16_t lit_ink = K_GROUND;
  const bool lit = pressed;
  /* A page-wide row runs to both bezels: its rule, and its fill under a
   * finger. They disagreed: the fill stopped at the page margin. */
  const bool wide = w >= UI_W - 2 * PAGE_M;
  fill(wide ? 0 : x, y, wide ? UI_W : w, h, face);
  /* A disabled row has receded: its rule is the page's, not the fault's. */
  fill(wide ? 0 : x, y + h, wide ? UI_W : w, 2, tone == ROW_DANGER && enabled ? K_FAULT_INK : K_INK);

  /* The second voice, measured against the row's OWN tone rather than set to
   * a fixed grey. A row can be K_ROW or K_OFF at rest, and one grey cannot be
   * the quiet version of both: K_INK_QUIET on K_OFF is 3.8:1. dim_ink() finds
   * the quietest mix that still clears 4.6:1 on this face.
   *
   * A disabled row is set entirely in that voice, on the same K_ROW, with no
   * edge and no chevron: it loses presence rather than turning into a grey
   * box. It was K_INK_QUIET, and on the old top row it measured 1.5:1 -
   * SHUT DOWN's "Hold the power slide" was the one instruction on the POWER
   * screen and nobody could read it. */
  const uint16_t dim = lit ? lit_ink : dim_ink(K_INK, face);
  const uint16_t ink = lit ? lit_ink
                           : !enabled ? dim
                           : tone == ROW_DANGER ? K_FAULT_INK
                                                : K_INK;

  int tx = x + INSET_TEXT;
  /* The position, only where a key could address it. There is no keypad on
   * this body - BTN_FN has no pin - and the segmented rows already dropped
   * their numbers for that reason (draw_segments); the lists kept theirs, in
   * a dim ink that failed contrast on four rows of six. Same gate, same day
   * they come back. */
  if (numbered) {
    char n[8];
    snprintf(n, sizeof n, "%02d", idx + 1);
    const bool two = h >= 50 && value != NULL && value[0] != '\0';
    const int ly = two ? y + 6 : y + (h - K_TYPE_LABEL->line_h) / 2;
    text(K_TYPE_CAPTION, tx, ly + K_TYPE_LABEL->ascent - K_TYPE_CAPTION->ascent, n, dim);
    tx += 34;
  }

  const bool has_value = value != NULL && value[0] != '\0';
  const int right = x + w - INSET_TEXT - (arrow ? 26 : 0);

  char name[48];
  snprintf(name, sizeof name, "%s", title);
  upcase(name);

  if (h >= 50) {
    /* Two lines: the name, and under it what it is set to. */
    if (has_value) {
      text(K_TYPE_LABEL, tx, y + 6, name, ink);
      /* The value on the reading face's baseline, whichever face it takes. */
      const ui_font_t *vf = text_face(K_TYPE_BODY, value);
      const int vy = y + 6 + K_TYPE_LABEL->line_h - 4 + K_TYPE_BODY->ascent - vf->ascent;
      char v[48];
      text_fit(v, sizeof v, vf, value, right - tx);
      text(vf, tx, vy, v, dim);
    } else {
      text(K_TYPE_LABEL, tx, y + (h - K_TYPE_LABEL->line_h) / 2, name, ink);
    }
  } else {
    /* One line. The value gets whatever the name leaves, and is cut to it. */
    const int ty = y + (h - K_TYPE_LABEL->line_h) / 2;
    text(K_TYPE_LABEL, tx, ty, name, ink);
    if (has_value) {
      const int room = right - (tx + text_w(K_TYPE_LABEL, name) + 16);
      if (room > 24) {
        const ui_font_t *vf = text_face(K_TYPE_BODY, value);
        char v[48];
        text_fit(v, sizeof v, vf, value, room);
        text_right(vf, right, y + (h - vf->line_h) / 2, v, dim);
      }
    }
  }

  if (focused) focus_inset(x, y, w, h, lit ? lit_ink : K_INK);
}

/* The common case: a row in its list's own tone. */
static void draw_row_at(int x, int w, int y, int h, int idx, bool numbered, bool focused,
                        bool pressed, bool enabled, const char *title, const char *value,
                        bool arrow) {
  draw_row_face(x, w, y, h, idx, numbered, focused, pressed, enabled, title, value, arrow, ROW_PLAIN);
}

/* The standard full-width row, which is what every screen but About draws.
 *
 * The dead `value_ink` parameter eleven call sites were passing is gone, and
 * `pressed` took its place: the row picks its own inks from `focused` and
 * `enabled` and always did, but it had no way at all to know a finger was on
 * it. Same arity, and every call site had to be visited to say which item
 * index it draws - which is the point, because that is the line where a row's
 * drawing and its hit rectangle agree or do not. */
/* The full-width row of a list screen: the common case, at the list's own
 * pitch, numbered by its position. */
static void draw_row(int i, bool focused, bool pressed, bool enabled, const char *title,
                     const char *value, bool arrow) {
  draw_row_at(LIST_X, LIST_W, LIST_Y + i * ROW_H, ROW_H - ROW_GAP, i, true, focused, pressed,
              enabled, title, value, arrow);
}

/**
 * A fact: a name and its value, and no surface under them.
 *
 * ABOUT, CONNECTION and the top of STORAGE are tables of things the camera
 * knows, and they were drawn as the same slabs a settings list is made of -
 * so a value nobody can press looked exactly like a row that opens a screen.
 * A fact is a quiet caption on the left, the value on the right in the
 * reading face, and a hairline to the next one. Nothing about it says press.
 */
static void fact_row(int x, int w, int y, int h, const char *title, const char *value,
                     bool enabled, bool last) {
  char name[48];
  snprintf(name, sizeof name, "%s", title);
  upcase(name);
  /* Flush with the hairline under it and with the page's other type: the
   * 4 px indent was a fourth left edge on every screen with a table. */
  text(K_TYPE_CAPTION, x, y + (h - K_TYPE_CAPTION->line_h) / 2, name, K_INK_QUIET);
  if (value != NULL && value[0] != '\0') {
    const int room = w - text_w(K_TYPE_CAPTION, name) - 2 * GRID;
    const ui_font_t *vf = text_face(K_TYPE_BODY_L, value);
    char v[64];
    text_fit(v, sizeof v, vf, value, room > 24 ? room : 24);
    text_right(vf, x + w, y + (h - vf->line_h) / 2, v, enabled ? K_INK : K_INK_QUIET);
  }
  if (!last) fill(x, y + h - 1, w, 1, K_RULE);
}

/* The window a list sits in: face ground, sunken white well. */
/* The body behind a list. The rows are separate cards and carry their own
 * ground, so there is nothing to put them in any more. */
static void draw_list_frame(void) {
  fill(0, BODY_Y, UI_W, UI_H - BODY_Y, K_FACE);
}

/* An on/off pill, the era's answer to a toggle: a recessed well with the live
 * state written in it, not a sliding lozenge. */
/**
 * On or off, as a switch.
 *
 * A tick in a sunken box was the 1998 answer and a good one; with no sunken
 * boxes left it has nothing to sit in, and a tick drawn on a coloured row
 * reads as a mark rather than as a state. A track with the knob at one end is
 * legible at arm's length by its shape alone - which side the knob is on -
 * before the colour is read at all, and colour is the thing a dark room takes
 * away first.
 */
static void draw_toggle(int x, int y, bool on, bool focused) {
  const int w = 52, h = 28;
  fill(x, y, w, h, on ? K_SEL : K_GROUND);
  if (!on) frame(x, y, w, h, 1, K_EDGE);
  text_mid(K_TYPE_CAPTION, x + w / 2, y + (h - K_TYPE_CAPTION->line_h) / 2, on ? "ON" : "OFF",
           on ? K_SEL_INK : K_INK);
  if (focused) focus_ring(x - 3, y - 3, w + 6, h + 6, 0, K_INK);
}

/* A segmented selector: every option visible, the live one filled. */
/*
 * A row of positions, one of them live.
 *
 * Two things changed here and both of them run through every segmented
 * control the camera has, which is what makes this one function worth
 * touching rather than six screens.
 *
 * THE LIVE ONE IS FILLED IN INK. It was drawn pushed in with a lighter face
 * - the 1998 toolbar's toggled button - and on a row of three that is a
 * difference of about ten per cent of a grey. On the DISPLAY screen, four
 * rows of it, you had to hunt for which timeout the camera was actually set
 * to. The live position is now a K_ON pill with the ground's ink knocked
 * out of it, the brightest thing in the group by 15:1. Not the launch
 * shade: colour is for the moment of a press, and a setting is not one.
 *
 * THE POSITIONS ARE NUMBERED. A small index in each segment's corner, so a
 * setting is a position you learn rather than a word you read: DIM AFTER is
 * 2, AFTER SHOT is 3. It costs eleven pixels in a corner that was empty, it
 * gives the camera the same vocabulary its four lenses already speak in, and
 * it is what a numbered keypad would address the day this body has one.
 */
static void draw_segments(int x, int y, int w, int h, const char *const *names, int count,
                          int selected, int pressed_idx, int focus_idx) {
  /* One track with a pill in it, rather than a row of separate buttons.
   * Three buttons side by side is three things to choose between; a track
   * with one filled position is one setting with three values, which is what
   * every one of these actually is. */
  fill(x, y, w, h, K_GROUND);

  const int cw = w / count;
  for (int i = 0; i < count; i++) {
    const int bx = x + i * cw;
    const bool on = i == selected;
    if (on) fill(bx, y, cw, h, K_SEL);
    else if (pressed_idx == i) fill(bx, y, cw, h, K_OFF);
    if (i > 0) fill(bx, y, 2, h, K_INK);
    const uint16_t ink = on ? K_SEL_INK : K_INK;
    text_mid(K_TYPE_LABEL, bx + cw / 2, y + (h - K_TYPE_LABEL->line_h) / 2, names[i], ink);
    /*
     * The position number, for the keypad that would jump to it.
     *
     * There is no keypad - BTN_FN has no pin - so the numbers are the focus
     * ring's problem in a second form: a mark for an input nobody has. They
     * also collided outright the moment a segmented track got narrower than
     * the full panel, printing a "1" through the first letter of AUTO. Gated
     * on the same switch the ring is, and back the day that pin exists.
     */
    if (UI_FOCUS_VISIBLE) {
      char idx[16];
      snprintf(idx, sizeof idx, "%d", i + 1);
      text(K_TYPE_BODY, bx + 10, y + 5, idx, on ? K_SEL_INK : K_INK_QUIET);
    }
    if (focus_idx == i) focus_inset(bx, y, cw - 2, h, K_INK);
  }
  frame(x, y, w, h, 2, K_INK);
}

/* Where an item index sits inside a band of `count` items starting at `base`,
 * or -1 when it is outside. Every segmented row and every picker on this
 * interface is such a band, and this is the arithmetic each of them used to
 * write out twice - once for pressed, once for focused. */
static int band_rel(int v, int base, int count) {
  return (v >= base && v < base + count) ? v - base : -1;
}


static void human_bytes(char *out, size_t n, uint64_t bytes) {
  if (bytes >= (1024ULL * 1024 * 1024))
    snprintf(out, n, "%llu.%llu GB", bytes / (1024ULL * 1024 * 1024),
             (bytes % (1024ULL * 1024 * 1024)) * 10 / (1024ULL * 1024 * 1024));
  else snprintf(out, n, "%llu MB", bytes / (1024ULL * 1024));
}
