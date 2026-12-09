/* ui.c, part: LOOK: layout, look plumbing, draw_look. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Look                                                                */
/* ------------------------------------------------------------------ */

/* COLOUR and B&W are real: SlotColorMode is 'recipe' | 'mono' in the wire
 * contract, the value persists, and it is stamped into META.JSON. What the
 * camera does NOT do is apply it - there is no grading anywhere in the
 * firmware - so the screen says where it is applied instead of implying the
 * preview will change. */
static bool look_is_mono(void) {
  return strcmp(config_str("quad.slots.cam1.colorMode", "recipe"), "mono") == 0;
}

/* The four camera ids as the config tree spells them, CAM1 first. */
static const char *const CAM_IDS[4] = {"cam1", "cam2", "cam3", "cam4"};

static void look_set_mono(bool mono) {
  char path[64];
  for (int i = 0; i < 4; i++) {
    snprintf(path, sizeof path, "quad.slots.%s.colorMode", CAM_IDS[i]);
    cfg_set_str(path, mono ? "mono" : "recipe");
  }
}

/* Five decisions about the photograph, in one place.
 *
 * Mode and flash used to live on the viewfinder, which put two pickers in
 * front of the thing they are meant to be describing. They are not part of
 * seeing the room, they are part of deciding what to do with it - the same
 * kind of decision as the look - so they are here, and the viewfinder is
 * only the room.
 *
 * Rows are a label, a 40 px control and 8 px of air, at a 68 px pitch. The
 * old 84 px pitch fitted three rows and there are now five, of which the
 * fifth exists in QUAD only. */
/*
 * LOOK, laid out around the thing the screen is named after.
 *
 * It was five identical bands stacked down the panel - MODE, FLASH, the look
 * picker, COLOUR, TARGET - each a caption with a sentence beside it and a
 * segmented track under it, all at one weight. The screen is called LOOK and
 * the look was the third band, indistinguishable from the flash mode. Nothing
 * on it said what it was for.
 *
 * So: the look is a card, and the three things that modify it are three
 * smaller cards in a row under it - the reference's own composition, one
 * large surface and a row of small ones, rather than a stack of equals. The
 * look's own parameters live inside its card, which is where they belong:
 * they describe the look, and they were a separate strip at the foot of the
 * screen under nothing at all.
 *
 * One table below, read by the drawing AND by the hit test. The item indices
 * are unchanged so activate() does not move.
 */
#define LK_CAP_H (K_TYPE_CAPTION->line_h + 6) /* a caption line above a card */
#define LK_CTL_H 56                     /* 6.6 mm: a segment a thumb can hit */
/* The card's height with the target row under it; without that row the
 * card takes the row's room, so the screen is full either way rather than
 * a card over a third of empty ground. */
#define LK_HERO_MIN 168
#define LK_GAP (2 * GRID)
#define LK_COL_GAP (2 * GRID)
#define LK_W (UI_W - 2 * PAGE_M)
#define LK_PICK_BTN BTN_SQ

/*
 * The picker's two buttons, at the hero card's foot on the hand's side, and
 * the two x positions the card's type is laid between - the far margin and
 * the picker's near edge. PREV is always the left of the pair, as in the header
 * pair: the slots mirror with the hand, reading order does not. The outer
 * slot is the pair's page-side edge for both hands.
 */
static int lk_pair_inner_x(void) { return from_hand(PAGE_M + 2 * GRID, LK_PICK_BTN); }
static int lk_pair_outer_x(void) { return from_hand(PAGE_M + 2 * GRID + LK_PICK_BTN + PAIR_GAP, LK_PICK_BTN); }
static int lk_next_x(void) { return s_right_hand ? lk_pair_inner_x() : lk_pair_outer_x(); }
static int lk_prev_x(void) { return s_right_hand ? lk_pair_outer_x() : lk_pair_inner_x(); }
static int lk_text_x0(void) {
  return s_right_hand ? PAGE_M + INSET_TEXT : lk_pair_outer_x() + LK_PICK_BTN + 3 * GRID;
}
static int lk_text_x1(void) { return s_right_hand ? lk_pair_outer_x() - 3 * GRID : UI_W - PAGE_M - INSET_TEXT; }

/*
 * The three columns under the card, in the order the hand wants them.
 *
 * FLASH is the setting changed most at a party and it sat in the middle;
 * MODE, the one changed least, sat at the far left. The visual column `c`
 * maps to a group through this, so the near column is FLASH whichever hand
 * holds the body.
 *
 * With no flash fitted (capture_has_flash()) there is no FLASH column at all
 * (#247): two columns share the row, MODE nearer the hand, and nothing drawn
 * or hit-tested offers AUTO / ON / OFF for light that does not exist.
 */
enum { LK_G_MODE = 0, LK_G_FLASH, LK_G_COLOR };
static int lk_cols(void) { return capture_has_flash() ? 3 : 2; }
static int lk_col_w(void) { return (LK_W - (lk_cols() - 1) * LK_COL_GAP) / lk_cols(); }
static int lk_group_of_col(int c) {
  static const int RIGHT[3] = {LK_G_COLOR, LK_G_MODE, LK_G_FLASH};
  static const int LEFT[3] = {LK_G_FLASH, LK_G_MODE, LK_G_COLOR};
  static const int RIGHT_DARK[2] = {LK_G_COLOR, LK_G_MODE};
  static const int LEFT_DARK[2] = {LK_G_MODE, LK_G_COLOR};
  if (!capture_has_flash()) return s_right_hand ? RIGHT_DARK[c] : LEFT_DARK[c];
  return s_right_hand ? RIGHT[c] : LEFT[c];
}

/* The target row: ALL at the hand's end, the four cameras in order beside it.
 * `seg` is the drawn position, `target` is the value LOOK writes (0 = ALL). */
static int lk_target_of_seg(int seg) {
  if (s_right_hand) return seg == 4 ? 0 : seg + 1;
  return seg == 0 ? 0 : seg;
}
static int lk_seg_of_target(int target) {
  if (s_right_hand) return target == 0 ? 4 : target - 1;
  return target;
}

/** Where the three blocks start, top to bottom. `quad` adds the target row. */
static int lk_hero_h(bool quad) {
  return quad ? LK_HERO_MIN : LK_HERO_MIN + LK_GAP + LK_CAP_H + LK_CTL_H;
}
static int lk_top(bool quad) {
  const int h = lk_hero_h(quad) + LK_GAP + LK_CAP_H + LK_CTL_H +
                (quad ? LK_GAP + LK_CAP_H + LK_CTL_H : 0);
  return body_top(h);
}
static int lk_hero_y(bool quad) { return lk_top(quad); }
static int lk_trio_y(bool quad) { return lk_hero_y(quad) + lk_hero_h(quad) + LK_GAP; }
/* The picker row, inset from the hero card's foot. The draw and the hit test
 * both come through here: this screen has had a hit map outlive its layout
 * twice, and both times it was this row. */
static int lk_pick_y(bool quad) { return lk_hero_y(quad) + lk_hero_h(quad) - 2 * GRID - LK_PICK_BTN; }
static int lk_tgt_y(bool quad) { return lk_trio_y(quad) + LK_CAP_H + LK_CTL_H + LK_GAP; }
/** Column `i` of the row under the card: three up, or two with no flash. */
static int lk_col_x(int i) { return PAGE_M + i * (lk_col_w() + LK_COL_GAP); }

/* Item ranges. The target row is last so the item indices below it are the
 * same in both modes, which is what lets item_count() simply drop it. */
#define LK_IT_MODE 0    /* 0..1  WIGGLE / QUAD */
#define LK_IT_FLASH 2   /* 2..4  AUTO / ON / OFF */
#define LK_IT_PREV 5    /* the look picker's left button */
#define LK_IT_NEXT 6    /* and its right one */
#define LK_IT_COLOR 7   /* 7..8  COLOUR / B&W */
#define LK_IT_TARGET 9  /* 9..13 ALL / CAM1..CAM4, QUAD only */
#define LK_IT_COUNT 14

/* Which camera the picker writes to, in QUAD. 0 is ALL, 1..4 are cam1..cam4.
 * Not persisted: it is a question about the next press, not a setting. */
static int s_look_target;

static void look_slot_path(char *out, size_t cap, int cam /* 1..4 */) {
  snprintf(out, cap, "quad.slots.%s.recipeId", CAM_IDS[cam - 1]);
}

/**
 * The look id the picker is showing.
 *
 * False means there is no single answer: QUAD with target ALL and four slots
 * that do not agree. Saying MIXED there is the honest reading - claiming
 * cam1's look for all four would misdescribe three cameras.
 */
static bool look_current_id(char *out, size_t cap) {
  if (!mode_is_quad()) {
    config_str_copy("wiggle.recipeId", out, cap);
    return true;
  }
  char path[48];
  if (s_look_target > 0) {
    look_slot_path(path, sizeof path, s_look_target);
    config_str_copy(path, out, cap);
    return true;
  }
  look_slot_path(path, sizeof path, 1);
  config_str_copy(path, out, cap);
  for (int i = 2; i <= 4; i++) {
    char other[KDP_RECIPE_ID_MAX];
    look_slot_path(path, sizeof path, i);
    config_str_copy(path, other, sizeof other);
    if (strcmp(other, out) != 0) return false;
  }
  return true;
}

/* Where a chosen look lands. WIGGLE has one look; QUAD has one per camera,
 * and ALL writes every slot AND the wiggle field so switching back to WIGGLE
 * does not silently revert what was just chosen. */
static void look_apply(const char *id) {
  if (!mode_is_quad()) {
    cfg_set_str("wiggle.recipeId", id);
    return;
  }
  char path[48];
  if (s_look_target > 0) {
    look_slot_path(path, sizeof path, s_look_target);
    cfg_set_str(path, id);
    return;
  }
  for (int i = 1; i <= 4; i++) {
    look_slot_path(path, sizeof path, i);
    cfg_set_str(path, id);
  }
  cfg_set_str("wiggle.recipeId", id);
}

/** What the picker's well says: the look's name, uppercased. */
static void look_display(char *out, size_t cap) {
  char cur[KDP_RECIPE_ID_MAX];
  if (!look_current_id(cur, sizeof cur)) {
    snprintf(out, cap, "MIXED");
    return;
  }
  for (int i = 0, n = kdp_recipes_count(); i < n; i++) {
    char id[KDP_RECIPE_ID_MAX], name[KDP_RECIPE_NAME_MAX];
    if (kdp_recipes_name(i, id, sizeof id, name, sizeof name) && strcmp(id, cur) == 0) {
      snprintf(out, cap, "%s", name);
      upcase(out);
      return;
    }
  }
  /* A look named in the config that is not on this camera - a card pulled, a
   * look deleted in Studio. Its id, not a blank: a setting you cannot read is
   * a setting you cannot decide to change. */
  const char *const id = cur[0] ? cur : "NONE";
  if (strlen(id) < cap || cap < 4) snprintf(out, cap, "%s", id);
  else snprintf(out, cap, "%.*s...", (int)(cap - 4), id);
  upcase(out);
}

static bool look_capture_refresh(void);

static void look_step(int delta) {
  const int n = kdp_recipes_count();
  if (n <= 0) {
    toast("No looks on this camera");
    return;
  }
  char cur[KDP_RECIPE_ID_MAX];
  const bool single = look_current_id(cur, sizeof cur);

  int at = -1;
  if (single) {
    for (int i = 0; i < n; i++) {
      char id[KDP_RECIPE_ID_MAX];
      if (kdp_recipes_name(i, id, sizeof id, NULL, 0) && strcmp(id, cur) == 0) {
        at = i;
        break;
      }
    }
  }
  /* MIXED, or a look this camera does not have, enters the list at an end
   * rather than staying put: an arrow that does nothing reads as a dead
   * control. */
  const int next = at < 0 ? (delta > 0 ? 0 : n - 1) : (((at + delta) % n) + n) % n;

  char id[KDP_RECIPE_ID_MAX], name[KDP_RECIPE_NAME_MAX];
  if (!kdp_recipes_name(next, id, sizeof id, name, sizeof name)) return;
  look_apply(id);
  /* The new look's numbers, here on the tap and not in the redraw (#248). */
  (void)look_capture_refresh();
  upcase(name);
  toast(name);
}

/* ---- what the selected look actually does -------------------------------
 *
 * The picker used to be `< PARTY NEG >` and nothing else: eleven factory looks
 * plus up to twenty-four custom ones, cycled blind, with a caption underneath
 * saying the choice did not reach the camera at all. Since 0.4.9 it does
 * (contract D19), so the screen shows the five numbers that go to the sensor
 * and where in the list you are - which is also the difference between cycling
 * a list and choosing from one.
 */

/**
 * The look's capture block, cached on its id.
 *
 * Cached for a harder reason than the ROLL screen's QR is: for a CUSTOM look
 * kdp_recipes_capture_block() takes the card (`storage_acquire_unless_held`),
 * and a draw runs every 90 ms while anything is busy. Per frame that would put
 * the SD arbiter in the repaint path, which is the one place a draw must never
 * block - the capture task holds the card for the length of a capture.
 *
 * The cost of the cache: a look edited in Studio under the SAME id keeps
 * showing its old numbers until the picker steps off it and back. That is the
 * right trade. The alternative is a screen that can stall behind a shutter.
 *
 * The cache was filled from the draw itself, on the first frame that showed a
 * new id: a move into LOOK on a custom look recorded its first frame behind
 * the card lock (#248). It is filled outside any draw now, by
 * look_capture_refresh(): every pass that is not a move (ui_pass()) and every
 * step of the picker. In PSRAM: read once a frame at most.
 */
static EXT_RAM_BSS_ATTR struct {
  char id[KDP_RECIPE_ID_MAX];
  recipe_capture_t cap;
  bool have; /* the look sets something */
  bool read; /* `cap` and `have` are the answer for `id` */
} s_lk;

/** Read the shown look's block if it is not the one held. True when it read.
 *  May take the card: never in a draw. */
static bool look_capture_refresh(void) {
  assert(!s_in_render && "card lock inside a draw");
  char id[KDP_RECIPE_ID_MAX];
  if (!look_current_id(id, sizeof id)) return false;
  if (s_lk.read && strcmp(s_lk.id, id) == 0) return false;
  s_lk.have = kdp_recipes_capture_block(id, &s_lk.cap);
  snprintf(s_lk.id, sizeof s_lk.id, "%s", id);
  s_lk.read = true;
  return true;
}

/**
 * The block for the draw: 1 the look sets something, 0 it sets nothing, -1 a
 * custom look not read yet. A factory look is answered from RAM
 * (kdp_recipes_capture_block_ram()); a custom one waits for the next pass's
 * look_capture_refresh(), which draws the screen again.
 */
static int look_capture(const char *id, recipe_capture_t *out) {
  if (s_lk.read && strcmp(s_lk.id, id) == 0) {
    *out = s_lk.cap;
    return s_lk.have ? 1 : 0;
  }
  bool known = false;
  const bool have = kdp_recipes_capture_block_ram(id, out, &known);
  return !known ? -1 : have ? 1 : 0;
}


/**
 * What the look sets, on one line inside its own card.
 *
 * Five readings - exposure, gain ceiling, quality, denoise, sharpness - and
 * they were a five-column strip at the foot of the screen, under a control
 * they had nothing to do with. They describe the look; they live in the
 * look's card, set small, with the ones the look does not touch left out
 * rather than printed as "NOT SET" five times.
 */
static void lk_detail_row(int x, int y, int w) {
  char id[KDP_RECIPE_ID_MAX];
  if (!look_current_id(id, sizeof id)) {
    /* QUAD, target ALL, four slots that disagree. Showing cam1's numbers for
     * all four would misdescribe three cameras, which is the same reason
     * look_display() says MIXED rather than guessing. */
    text(K_TYPE_BODY, x, y + K_TYPE_CAPTION->line_h, "Four cameras, four looks. Pick one to see it.",
         K_INK_QUIET);
    return;
  }
  recipe_capture_t cap;
  const int got = look_capture(id, &cap);
  if (got < 0) return; /* a custom look not read yet: the next pass reads it and draws again */
  if (got == 0) {
    text(K_TYPE_BODY, x, y + K_TYPE_CAPTION->line_h, "Sets nothing on the sensor.", K_INK_QUIET);
    return;
  }

  char line[96];
  int n = 0;
  line[0] = '\0';
#define LK_ADD(fmt, ...)                                                       \
  do {                                                                         \
    n += snprintf(line + n, sizeof line - (size_t)n, (n ? "   " fmt : fmt), __VA_ARGS__); \
    if (n > (int)sizeof line) n = (int)sizeof line;                            \
  } while (0)

  if (cap.has_exposure_bias) {
    const double b = cap.exposure_bias;
    const int t10 = (int)(b * 10.0 + (b >= 0 ? 0.5 : -0.5));
    const int mag = t10 < 0 ? -t10 : t10;
    LK_ADD("%s%d.%d EV", t10 < 0 ? "-" : "+", mag / 10, mag % 10);
  }
  if (cap.has_gain_limit) LK_ADD("x%d", cap.gain_limit);
  if (cap.has_jpeg_quality) LK_ADD("%d%%", cap.jpeg_quality_percent);
  if (cap.has_denoise) LK_ADD("DENOISE %d", cap.denoise);
  if (cap.has_sharpness) LK_ADD("SHARP %d", cap.sharpness);
#undef LK_ADD

  if (line[0] == '\0') {
    text(K_TYPE_BODY, x, y + K_TYPE_CAPTION->line_h, "Sets nothing on the sensor.", K_INK_QUIET);
    return;
  }
  text(K_TYPE_CAPTION, x, y, "AT CAPTURE", K_INK_QUIET);
  char fitted[96];
  text_fit(fitted, sizeof fitted, K_TYPE_BODY, line, w);
  text(K_TYPE_BODY, x, y + K_TYPE_CAPTION->line_h, fitted, K_INK);
}

/**
 * Where the selected look sits in the list, as "4 / 11".
 *
 * Written into `out` empty when there is no single answer - MIXED, or a look
 * the camera does not have - because a position in a list the look is not in is
 * a number that means nothing.
 *
 * Factory-or-custom is deliberately NOT shown. The boundary is
 * kdp_recipes.c's own `cJSON_GetArraySize(s_factory)` and no accessor publishes
 * it; hardcoding 11 here would be a second copy of an invariant that breaks
 * silently the first time a factory look is added.
 */
static void look_position(char *out, size_t cap) {
  out[0] = '\0';
  char cur[KDP_RECIPE_ID_MAX];
  if (!look_current_id(cur, sizeof cur)) return;
  const int n = kdp_recipes_count();
  for (int i = 0; i < n; i++) {
    char id[KDP_RECIPE_ID_MAX];
    if (kdp_recipes_name(i, id, sizeof id, NULL, 0) && strcmp(id, cur) == 0) {
      snprintf(out, cap, "%d / %d", i + 1, n);
      return;
    }
  }
}

static void draw_look(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_LOOK);

  static const char *const MODE_NAMES[2] = {"WIGGLE", "QUAD"};
  static const char *const COLOR_NAMES[2] = {"COLOUR", "B&W"};
  /* The four lenses have no words: each is drawn as the four-mark with its
   * own cell lit (lens_glyph(), after the band). ALL stays a word. */
  static const char *const TARGET_R[5] = {"", "", "", "", "ALL"};
  static const char *const TARGET_L[5] = {"ALL", "", "", "", ""};
  const char *const *TARGET_NAMES = s_right_hand ? TARGET_R : TARGET_L;

  const int p0 = s_pressed;
  const int f0 = s_focus_shown ? s_focus[SCR_LOOK] : -1;
  const bool quad = mode_is_quad();

  /* ---- the look itself, as the screen's one large card ---- */
  const int hy = lk_hero_y(quad);
  /* No caption over the card: the header says LOOK, and with the card
   * hung from the header the caption sat on the header's rule. */
  const int hh = lk_hero_h(quad);
  fill(PAGE_M, hy, LK_W, hh, K_GROUND);
  frame(PAGE_M, hy, LK_W, hh, 2, K_INK);

  char look[KDP_RECIPE_ID_MAX];
  look_display(look, sizeof look);
  upcase(look);
  /* Where you are in the list. Cycling one at a time through up to 35 entries
   * with no idea how many there are is the complaint the picker earned. */
  char pos[24];
  look_position(pos, sizeof pos);

  /* With no looks the pair is dead: no edge, the quietest ink that reads. */
  const bool have = kdp_recipes_count() > 0;
  /* The two picker buttons at the card's foot on the hand's side, and the
   * name filling the rest of it - the name is the subject, so it takes the
   * room. */
  const int by = lk_pick_y(quad);
  const int nx = lk_next_x();
  const int px2 = lk_prev_x();
  const bool pd = band_rel(p0, LK_IT_PREV, 2) == 0, nd = band_rel(p0, LK_IT_PREV, 2) == 1;
  picker_pair(px2, nx, by, UI_R, K_GROUND, have, pd, nd);

  /* The name, big, hung off the card's far rule with the position above it -
   * the reference anchors a card's content to one corner and leaves the air
   * at the other, which is where the buttons are. */
  const int tx0 = lk_text_x0(), tw = lk_text_x1() - tx0;
  {
    /* The position and the name at the card's head, the capture line at its
     * foot, whatever the card's height: the air is between the two facts,
     * where it reads as room and not as a gap. */
    const int ny = hy + 52;
    if (pos[0] != '\0') text(K_TYPE_CAPTION, tx0, ny - K_TYPE_CAPTION->line_h - GRID, pos, K_INK_QUIET);
    char fitted[KDP_RECIPE_ID_MAX + 4];
    const ui_font_t *nf = fit_face(fitted, sizeof fitted, look, tw);
    text_ink(nf, tx0, ny, fitted, have ? K_INK : dim_ink(K_INK, K_OFF));
  }

  /* And what the look actually sets, inside the card it belongs to. It was a
   * strip at the foot of the screen under nothing at all. */
  lk_detail_row(tx0, hy + hh - 2 * GRID - K_TYPE_CAPTION->line_h - K_TYPE_BODY->line_h, tw);

  /* ---- the three that modify it ---- */
  const int ty = lk_trio_y(quad);
  static const char *const CAPS[3] = {"MODE", "FLASH", "COLOUR"};
  const int cw = lk_col_w();
  for (int c = 0; c < lk_cols(); c++) {
    const int g = lk_group_of_col(c);
    text(K_TYPE_CAPTION, lk_col_x(c), ty, CAPS[g], K_INK_QUIET);
    switch (g) {
      case LK_G_MODE:
        draw_segments(lk_col_x(c), ty + LK_CAP_H, cw, LK_CTL_H, MODE_NAMES, 2, quad ? 1 : 0,
                      band_rel(p0, LK_IT_MODE, 2), band_rel(f0, LK_IT_MODE, 2));
        break;
      case LK_G_FLASH:
        draw_segments(lk_col_x(c), ty + LK_CAP_H, cw, LK_CTL_H, FLASH_NAMES, 3,
                      flash_index(), band_rel(p0, LK_IT_FLASH, 3), band_rel(f0, LK_IT_FLASH, 3));
        break;
      default:
        draw_segments(lk_col_x(c), ty + LK_CAP_H, cw, LK_CTL_H, COLOR_NAMES, 2,
                      look_is_mono() ? 1 : 0, band_rel(p0, LK_IT_COLOR, 2),
                      band_rel(f0, LK_IT_COLOR, 2));
        break;
    }
  }

  /* QUAD only, because it is the only mode with four independent slots. In
   * WIGGLE there is one look and a target row would be a control with one
   * legal value. The pressed and focused positions are item indices, which
   * are drawn positions on this row; the SELECTED one is a value. */
  if (quad) {
    const int gy = lk_tgt_y(quad);
    text(K_TYPE_CAPTION, PAGE_M, gy, "TARGET", K_INK_QUIET);
    const int sel = lk_seg_of_target(s_look_target), pr = band_rel(p0, LK_IT_TARGET, 5);
    draw_segments(PAGE_M, gy + LK_CAP_H, LK_W, LK_CTL_H, TARGET_NAMES, 5, sel, pr,
                  band_rel(f0, LK_IT_TARGET, 5));
    /* The segments' own geometry (draw_segments: w / count each), and the
     * fill each one has under it, so the three quiet cells are a tone of
     * the ink on that fill. */
    const int cw = LK_W / 5;
    for (int seg = 0; seg < 5; seg++) {
      const int lens = lk_target_of_seg(seg) - 1;
      if (lens < 0) continue;
      const bool on = seg == sel;
      const uint16_t bg = on ? K_SEL : seg == pr ? K_OFF : K_GROUND;
      lens_glyph(PAGE_M + seg * cw + cw / 2, gy + LK_CAP_H + LK_CTL_H / 2, lens, on ? K_SEL_INK : K_INK, bg);
    }
  }
}
