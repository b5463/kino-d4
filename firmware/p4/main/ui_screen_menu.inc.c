/* ui.c, part: the menu: geometry, words, draw_menu. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Main menu                                                           */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* The menu as a stack                                                  */
/*
 * One card and five rows, not six equal tiles.
 *
 * Six peers in a grid is a desktop metaphor and it has been wrong since the
 * product split in two: the camera is not a sibling of SETTINGS. The stack
 * says the hierarchy with geometry instead of with navigation - SHOOT is a
 * card four times the height of anything else, and the rest are a list under
 * it. Nothing about where a press goes changed; one tap still opens.
 *
 * The palette and the shapes: MAO's near-black ground, the launch shade on
 * the one thing that matters, the five rows flat K_ROW with their words in
 * ink, and a corner radius. The card is the only colour on the screen at
 * rest; a row takes the shade only under a finger.
 */
/*
 * Two columns, and which is which is the hand's.
 *
 * The stack was one card over five rows, all full width, and the card - the
 * one thing on the screen the shooting hand wants - was as far from the thumb
 * as the rows were. Now the card takes the hand's half of the panel at the
 * panel's full height, and the five rows are a column on the far side, 83 px
 * each: 9.8 mm, which is a target the other hand cannot miss either.
 *
 * On the grid (UI-14): 8 px between rows and 16 between the columns. Five
 * 83 px rows and four gaps are 447 px, so the stack and the card end 1 px
 * above the bottom margin rather than a row being a pixel taller.
 */
/*
 * #280: one plate and five ruled rows, edge to edge. SHOOT is the top 192 px
 * of the panel in the launch shade; under it LOOK, GALLERY, ROLL, SETTINGS
 * and POWER are 56 px rows (6.6 mm) the panel's full width, each under a 2 px
 * ink rule. The page closes on the same 2 px rule: POWER's face takes the
 * 6 px left over, where 8 px of solid ink used to stand, four times any other
 * rule. Nothing is on one hand's side: every target runs from bezel to bezel.
 */
#define MZ_M PAGE_M                 /* the one left edge, and the right one */
#define MZ_PAD 24
#define MZ_CARD_W UI_W
#define MZ_CARD_H 192
#define MZ_ROW_W UI_W
#define MZ_ROW_H 56
#define MZ_RULE 2
#define MZ_FOOT (UI_H - MZ_CARD_H - 5 * MZ_ROW_H) /* 8 */
#define MZ_ROW_Y(i) (MZ_CARD_H + ((i) - 1) * MZ_ROW_H)
_Static_assert(MZ_FOOT >= 0 && MZ_FOOT <= GRID, "the menu does not fill the page");
_Static_assert(MZ_ROW_H >= 52, "a menu row is under the 52 px floor");

/** Where item `i` of the menu is. One function, so the drawing and the finger
 *  cannot disagree - which they did, the last time this screen moved. */
static void menu_rect(int i, int *x, int *y, int *w, int *h) {
  *x = 0;
  *w = UI_W;
  if (i <= 0) {
    *y = 0;
    *h = MZ_CARD_H;
  } else {
    *y = MZ_ROW_Y(i);
    /* POWER takes the foot with it, so a slice of the last row is the whole
     * of what is under it. */
    *h = MZ_ROW_H + (i == 5 ? MZ_FOOT : 0);
  }
}

/**
 * Six targets on a light screen, and a strip that says where the power is.
 *
 * They were six loose objects: artwork and a word, floating on face grey, with
 * nothing round either. That reads as a desktop, and this is not a desktop -
 * every one of the six is a button, and a launcher whose targets have no edges
 * makes a user aim at a picture and hope. Each entry is now a raised tile that
 * pushes in, which is the only thing on this screen that had to change for it
 * to stop looking unfinished.
 *
 * Still no status bar across the TOP: a permanent strip of SD/WIFI/ROLL is
 * what a miniature PC looks like, and none of it is glanceable on a camera.
 * The strip at the FOOT carries the two things that were already down there.
 *
 * A press fills the row with the launch shade; focus is a dotted rectangle
 * round it. The icons are drawn, not artwork (menu_icon), in the row's ink.
 */
/* The face of one menu item, at any rectangle. Drawn from the rect rather
 * than from its home position so the same code paints the menu and paints it
 * mid-move. */
static uint16_t menu_face(int i, bool down) {
  /*
   * The card in the launch shade, the rows one flat K_ROW.
   *
   * The rows were a green ramp, each a step darker than the one above. With
   * the card as the one colour, a second colour family on the same screen
   * argued with it, and the list reads as a list without the ramp: the card
   * says where the eye starts. A pressed row takes the shade, the way every
   * other control does.
   */
  if (i == 0) return down ? K_ACCENT_DOWN : K_ACCENT;
  /* #280: a row is the ground between two rules, and a press inverts it. */
  return down ? K_ON : K_GROUND;
}

/* What the camera has, in the place the reference puts its status. */
static void menu_card_line(char *out, size_t cap) {
  const storage_status_t sd = *sd_status();
  const cond_t *worst = conditions_at(0);
  if (worst != NULL) snprintf(out, cap, "%s", worst->title);
  else if (!sd.mounted) card_words(out, cap, &sd);
  else {
    char w[24];
    card_words(w, sizeof w, &sd);
    snprintf(out, cap, "CAMERA  %s", w);
  }
  upcase(out);
}


/**
 * The six marks, drawn rather than sourced.
 *
 * The reference carries a small pictogram beside each row and this menu had
 * none, because the icons it used to have were Windows 98 tile artwork drawn
 * for a 250 x 205 tile - at a 50 px row they were twice the height of the row,
 * and scaling tile art down is not a pictogram, it is a smaller mess. So they
 * are marks from the icon set (icon_sd()): no file, no licence, nothing to
 * bake.
 *
 * One construction rule, which is what makes six drawings read as one set: a
 * 22 px box, a 2.5 px stroke, and every mark built from the product's own
 * vocabulary rather than from a picture of the thing it names. LOOK is the
 * four frames with one of them picked; GALLERY is the four as a grid; ROLL is
 * two rings, the party and its guests; SETTINGS is three tracks with their
 * knobs at different positions, which is what every screen behind that row
 * actually looks like; POWER is the power mark.
 */
/* The card's four-mark: four MZ_MARK_CELL cells MZ_MARK_GAP apart in the
 * card's upper middle, an offline camera an MZ_MARK_KEY outline. One place,
 * because the start's cells land on it (#245). */
#define MZ_MARK_CELL 56
#define MZ_MARK_GAP 12
#define MZ_MARK_KEY 3
#define MZ_MARK_BOX (2 * MZ_MARK_CELL + MZ_MARK_GAP)
static void card_mark_at(int x, int y, int w, int *mx, int *my) {
  /* #280: hard against the plate's right margin, centred on its height. */
  *mx = x + w - MZ_PAD - MZ_MARK_BOX;
  *my = y + (MZ_CARD_H - MZ_MARK_BOX) / 2;
}
/**
 * Everything on a menu item but its face, in one ink.
 *
 * Split from menu_item() so a move can draw the touched item's words over the
 * growing card in an ink that fades with the wash: the label dissolves into
 * the screen arriving under it instead of vanishing on the first frame.
 */
/* with_mark false draws the card's words without its four-mark: the start
 * (render_start()) draws the four itself as they arrive. */
static void menu_words(int i, int x, int y, int w, int h, uint16_t ink, bool with_word, bool with_mark) {
  /* One left rule and one right rule for everything on this screen. Three
   * left edges and two right ones is what it had, and a 10 px disagreement
   * between the card's type and the rows' type is visible at arm's length as
   * a wobble down the page. */
  const int lx = x + MZ_PAD;
  const int rx = x + w - MZ_PAD;

  if (i == 0) {
    char line[64];
    menu_card_line(line, sizeof line);
    /* The state line carries the severity mark the header and the settings
     * list both carry. It was set in the card's own ink beside "TAP TO OPEN",
     * so a fault and an instruction were in identical voices. */
    /* As a word, not a dot: "WARN  THE DATE IS NOT SET". The dot was the
     * severity in colour alone, and yellow on this card measured 1.3:1. */
    /* No PROBLEM on the plate. The shade is one of four start colours and
     * one of them is red: PROBLEM over red on an ordinary start read as an
     * alarm in two voices, and the title already says what is wrong. CHECK
     * and NOTE stay, because they say a condition is milder than its title
     * sounds. STATUS keeps all three words. */
    const cond_t *worst = conditions_at(0);
    int tx = lx;
    /* A toast up on the menu stands on this line (toast_owns_readings()). */
    const bool yield = toast_owns_readings(SCR_MENU);
    if (worst != NULL && worst->sev != COND_FAULT && !yield) {
      const char *sw = sev_word(worst->sev);
      text(K_TYPE_CAPTION, tx, y + 12, sw, ink);
      tx += text_w(K_TYPE_CAPTION, sw) + 14;
    }
    /* Over two lines, both on the title's own left edge, and cut only on the
     * second. A condition title is written for a full-width row and the card
     * is half the panel: on one line LENSES ARE NOT ANSWERING lost its verb. */
    if (!yield)
      text_two_lines(K_TYPE_CAPTION, tx, y + 12, rx - MZ_MARK_BOX - MZ_PAD - tx, K_TYPE_CAPTION->line_h + 2, line, ink);

    /* The four, large, in the card's upper middle: the card is the panel's
     * full height now and the mark is the one thing on it that can carry
     * that much room without becoming a headline.
     *
     * Each cell is a camera, CAM1 to CAM4 in reading order, and says whether
     * it answers: filled when it does, a 3 px outline when it does not. Read
     * from s_cams, the snapshot ui_pass() refreshes (every 2 s, or within
     * 100 ms of a camera answering or dropping; the start writes it through
     * start_tell()) - never from camlink inside a draw - in the card's own
     * ink, so no new colour.
     * Four filled cells was a picture of a camera that might not be there. */
    if (with_mark) {
      const int cell = MZ_MARK_CELL, gap = MZ_MARK_GAP, keyline = MZ_MARK_KEY;
      int mx, my;
      card_mark_at(x, y, w, &mx, &my);
      for (int k = 0; k < 4; k++) {
        const int cx = mx + (k % 2) * (cell + gap), cy = my + (k / 2) * (cell + gap);
        if (s_cams[k].online) {
          fill(cx, cy, cell, cell, ink);
        } else {
          frame(cx, cy, cell, cell, keyline, ink);
        }
      }
    }

  } else {
    /* #280: no pictogram and no chevron. The right edge carries what the row
     * holds, as a raw value in the row's ink. */
    char v[KDP_RECIPE_NAME_MAX + 8] = "";
    if (MENU_DEST[i] == SCR_GALLERY) {
      const int n = gallery_media_count();
      if (n >= 0) snprintf(v, sizeof v, "%d", n);
    } else if (MENU_DEST[i] == SCR_LOOK) {
      snprintf(v, sizeof v, "%s", shoot_look_name());
      upcase(v);
    } else if (MENU_DEST[i] == SCR_SETTINGS) {
      snprintf(v, sizeof v, "%s", KINO_FW_VERSION);
    }
    if (v[0] != '\0') text_right(K_TYPE_CAPTION, rx, y + MZ_RULE + (MZ_ROW_H - MZ_RULE - K_TYPE_CAPTION->line_h) / 2, v, ink);
  }

  if (!with_word) return;
  /*
   * No artwork beside the word. The reference carries a 16 px pictogram; this
   * body's icons were the old tile artwork, drawn for a 250 x 205 tile, and at
   * a 50 px row they were twice the height of the row. Scaling tile art down
   * is not a pictogram, it is a smaller mess - and it is gone with everything
   * else that was baked. The word is the control.
   */
  /* SHOOT at twice the 75 px face, its line sat on the plate's foot. */
  if (i == 0) {
    AUDIT_ALIGN(1);
    text_big(K_TYPE_HERO, lx, y + MZ_CARD_H - 2 * K_TYPE_HERO->line_h + 4, MENU_LABEL[0], ink, 2);
    AUDIT_ALIGN(-1);
  }
  /* A pixel high of centre: POWER's line then ends on the page margin. */
  else {
    char n[4];
    snprintf(n, sizeof n, "%02d", i);
    text(K_TYPE_CAPTION, lx, y + MZ_RULE + (MZ_ROW_H - MZ_RULE - K_TYPE_TITLE->line_h) / 2 - 1 + K_TYPE_TITLE->ascent - K_TYPE_CAPTION->ascent, n, ink);
    text_ink(K_TYPE_TITLE, lx + 40, y + MZ_RULE + (MZ_ROW_H - MZ_RULE - K_TYPE_TITLE->line_h) / 2 - 1, MENU_LABEL[i], ink);
  }
}

/** The ink an item's words are set in, on its face, pressed or not. */
static uint16_t menu_ink(int i, bool down) {
  return i == 0 ? K_ACCENT_INK : (down ? K_ON_INK : K_INK);
}

static void menu_item(int i, int x, int y, int w, int h, bool down, bool with_word) {
  fill(x, y, w, h, menu_face(i, down));
  if (i > 0) {
    fill(x, y, w, MZ_RULE, K_INK);
    /* POWER's rect runs to the foot: the closing rule is its last MZ_RULE px. */
    if (h > MZ_ROW_H) fill(x, y + h - MZ_RULE, w, MZ_RULE, K_INK);
  }
  menu_words(i, x, y, w, h, menu_ink(i, down), with_word, true);
}

static void draw_menu(void) {
  fill(0, 0, UI_W, UI_H, K_GROUND);
  for (int i = 0; i < 6; i++) {
    int x, y, w, h;
    menu_rect(i, &x, &y, &w, &h);
    /* The open move records the menu through two bands; a row neither
     * reaches would record nothing after all its formatting. 8 px of slack
     * for type that sits on the row's edge. */
    if (dl_clip_misses(x - 8, y - 8, x + w + 8, y + h + 8)) continue;
    menu_item(i, x, y, w, h, s_pressed == i, true);
  }
}
