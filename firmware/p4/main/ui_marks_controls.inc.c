/* ui.c, part: the four-frame mark, mask_blit, marks, controls, config writes, toast(), flash and mode, easing. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* The four-frame mark                                                 */
/*                                                                     */
/* The product's own glyph, and the one piece of the interface that is  */
/* neither Windows nor generic. Four cells, one per camera, in the      */
/* order the lenses sit on the bar.                                     */
/*                                                                     */
/* It appears wherever four frames are the subject: filling one by one  */
/* at boot, as the progress of a capture, and beside a capture in the   */
/* gallery. Always the same four cells, always left to right, so it     */
/* reads as one mark rather than four decorations.                      */
/* ------------------------------------------------------------------ */

typedef enum {
  FM_OFF = 0,  /* an empty cell - a lens asked, its frame not in yet */
  FM_ON,       /* a frame in hand */
  FM_SPARK,    /* a frame that just landed: the launch shade, for 300 ms */
  FM_LOST,     /* a lens that was asked and lost its frame */
  FM_ABSENT,   /* a lens that was not asked: an outline, as on the menu card */
  FM_IN,       /* a frame crossing in: s_in_ink[i], K_OFF to K_INK over 120 ms */
} fm_cell_t;

#define FM_GAP 6
/* The smallest cell the mark is drawn at: a CAPTION capital's height. The
 * SHOOT bar and the gallery strip drew it at 8, which the keyline left 6 px
 * of ink in: 0.7 mm on this glass. */
#define FM_CELL_MIN 12

/* The ink a landed cell is in on this pass: the launch shade for 120 ms,
 * then back to K_INK. Set once per pass by land_step(), never inside a
 * draw, so every tile of a frame agrees. */
static uint16_t s_land_ink = K_INK;
/* The first pass the landed strip could be on the glass with no move
 * pending; the 300 ms run from here. 0 = not yet. */
static int64_t s_land_us;
/* A running capture's cells, one per lens: the ink each FM_IN cell is in on
 * this pass, set once per pass by in_step(), and what it is stepped from -
 * the frames seen last pass and when each one came in. 25 bytes. The strip
 * draws a cell as in only when s_in_prev has it, never from the capture
 * module's live word alone: a frame in_step() has not stepped yet has no ink
 * of its own. */
static uint16_t s_in_ink[4] = {K_INK, K_INK, K_INK, K_INK};
static uint8_t s_in_prev;
static int32_t s_in_at_ms[4];
/* The strip's gap on this pass, FM_GAP open and 0 one bar: set once per pass
 * by land_step() from close_gap(). */
static uint8_t s_strip_gap = FM_GAP;

/**
 * Four cells of `cell` px, left to right, with `st[4]` their states.
 *
 * This is the product's mark. It is on the gallery tiles, the viewfinder's
 * status bar, the photograph's column, the capture banner and the boot
 * screen - and it was drawn in BLUE, with a yellow cell for the one just
 * taken, in a camera whose palette is a near-black ground, one terracotta and
 * one mint. Blue appeared nowhere else in the product, which made the one
 * shape that says "this is a KINO" the one shape that did not look like it.
 *
 * It is ink now, like every mark: K_INK for a frame in hand, the launch
 * shade for the moment one lands (s_land_ink, gone again in 300 ms), red
 * when a lens lost it, and K_OFF for a cell that is empty. The tones read
 * on both grounds.
 *
 * Cell i is always lens i, in slot order, never the i-th frame counted. A
 * lens that was not asked is an outline in K_INK, a sixth of the cell thick
 * (cell / 6, at least 1 px). That is heavier than the menu card's 3 px on 56,
 * so it still reads as a ring at 8 to 14 px. It has the menu card's meaning.
 *
 * `gap` is FM_GAP everywhere but the landing of a full four-lens shot, where
 * the strip closes the four into one bar and opens them again (close_gap()).
 * The mark keeps its centre while it closes, and a closed mark is one bar
 * with one keyline.
 */
static void four_mark_gap(int x, int y, int cell, const fm_cell_t *st, int gap) {
  x += 3 * (FM_GAP - gap) / 2;
  for (int i = 0; i < 4; i++) {
    const int cx = x + i * (cell + gap);
    if (st[i] == FM_ABSENT) {
      frame(cx, y, cell, cell, cell / 6 > 0 ? cell / 6 : 1, K_INK);
      continue;
    }
    uint16_t fill_c;
    switch (st[i]) {
      case FM_ON: fill_c = K_INK; break;
      case FM_SPARK: fill_c = s_land_ink; break;
      case FM_LOST: fill_c = K_FAULT; break;
      case FM_IN: fill_c = s_in_ink[i]; break;
      default: fill_c = K_OFF; break;
    }
    fill(cx, y, cell, cell, fill_c);
    /* A one-pixel keyline, so an empty cell is still a cell rather than a
     * hole in the background. */
    if (gap > 0) outline(cx, y, cell, cell, K_RULE);
  }
  if (gap == 0) outline(x, y, 4 * cell, cell, K_RULE);
}

static void four_mark(int x, int y, int cell, const fm_cell_t *st) {
  four_mark_gap(x, y, cell, st, FM_GAP);
}

/*
 * One lens, named by its place in the row: the four-mark at 14 px with cell
 * `lens` in `ink` and the other three a quarter tone of it on `bg`, centred
 * on (cx, cy). It replaced CAM1..CAM4 on LOOK's TARGET band, the last camera
 * numbers on the glass but ABOUT's.
 */
static void lens_glyph(int cx, int cy, int lens, uint16_t ink, uint16_t bg) {
  const int c = 14, w = 4 * c + 3 * FM_GAP;
  const int x = cx - w / 2, y = cy - c / 2;
  const uint16_t quiet = mix(bg, ink, 64);
  for (int k = 0; k < 4; k++) fill(x + k * (c + FM_GAP), y, c, c, k == lens ? ink : quiet);
}

/* ------------------------------------------------------------------ */
/* The marks                                                           */
/*                                                                     */
/* A coverage mask for the ODD JOBS mark, and since #280 every other    */
/* mark is a character in the label face.                               */
/* ------------------------------------------------------------------ */

/*
 * A coverage mask, blended in the ink: the glyph_blend loop over a table
 * that is not a glyph. Exact size and never opaque; the coverage stays where
 * it is and nothing is copied. About 20 cycles a covered pixel, integer only.
 */
static void mask_blit(const uint8_t *cov, int w, int h, int stride, int x, int y, uint16_t ink) {
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_MASK, x, y, x + w, y + h);
    if (k) { k->p = cov; k->a = w; k->b = h; k->c = stride; k->d = x; k->e = y; k->col = ink; }
    return;
  }
  const gfx_target_t *t = TG;
  if (x + w <= t->x0 || y + h <= t->y0 || x >= CV_X1(t) || y >= CV_Y1(t)) return;
  const int c0 = x < t->x0 ? t->x0 - x : 0;
  const int c1 = x + w > CV_X1(t) ? CV_X1(t) - x : w;
  const int r0 = y < t->y0 ? t->y0 - y : 0;
  const int r1 = y + h > CV_Y1(t) ? CV_Y1(t) - y : h;
  PX_BLEND((size_t)(c1 - c0) * (size_t)(r1 - r0));
  for (int r = r0; r < r1; r++) {
    const uint8_t *src = cov + (size_t)r * (size_t)stride;
    uint16_t *dst = cv_ptr(t, x, y + r);
    for (int c = c0; c < c1; c++) {
      const int a = src[c];
      if (a == 0) continue;
      dst[c] = a >= 254 ? ink : mix(dst[c], ink, a);
    }
  }
}

/* The box a mark is centred in; btn_text() packs a word beside it. */
#define ICON_BOX 22

typedef enum {
  ICON_BACK, /* the way out of a screen */
  ICON_PREV, /* the page or the item before */
  ICON_NEXT, /* the page or the item after */
  ICON_BOLT, /* the flash */
  ICON_STAR, /* a favourite */
  ICON_N     /* no mark */
} icon_t;

/** Mark `id` centred on (cx, cy), in `ink`. */
static void icon(icon_t id, int cx, int cy, uint16_t ink) {
  /* #280: a mark is a character in the label face, or nothing. */
  const char *s = id == ICON_BACK ? "<-" : id == ICON_PREV ? "<" : id == ICON_NEXT ? ">"
                : id == ICON_BOLT ? "F" : id == ICON_STAR ? "*" : NULL;
  if (s == NULL) return;
  text_mid(K_TYPE_LABEL, cx, cy - K_TYPE_LABEL->line_h / 2, s, ink);
}

/* ------------------------------------------------------------------ */
/* The shared controls                                                 */
/* ------------------------------------------------------------------ */

/*
 * A thing you press, in one of six states, and the ink its mark is set in.
 *
 * There were five treatments of it: button() went K_OFF under a finger and
 * moved its mark a pixel, control() went to the launch shade, PHOTO's
 * column painted its own round_rect faces, DELETE its own red, and a gallery
 * tile drew a square outline inside the picture. One function now, and one
 * rule each:
 *
 *   REST         one step lighter than its ground, with the edge that says
 *                it is a control: K_SURFACE on the page, K_OFF
 *                on a card or a row
 *   DOWN         the launch shade with its dark ink, the press everywhere
 *   ON           K_INK with the ground's ink: a state that stays
 *   DEAD         the resting face with no edge, and a quiet ink: there is
 *                nothing to press (a page at the end, no Roll)
 *   DANGER       resting, the word in red
 *   DANGER_DOWN  the red face with the ground's ink
 *
 * Nothing moves under a finger: the colour is the press.
 */
typedef enum {
  CTL_REST,
  CTL_DOWN,
  CTL_ON,
  CTL_DEAD,
  CTL_DANGER,
  CTL_DANGER_DOWN,
} ctl_t;

static uint16_t ctl_face(int x, int y, int w, int h, int r, ctl_t st, uint16_t ground) {
  (void)r;
  (void)ground;
  switch (st) {
    case CTL_ON:
      fill(x, y, w, h, K_SEL);
      return K_SEL_INK;
    case CTL_DOWN:
      fill(x, y, w, h, K_ON);
      return K_ON_INK;
    case CTL_DANGER_DOWN:
      fill(x, y, w, h, K_FAULT);
      return K_GROUND;
    case CTL_DEAD:
      fill(x, y, w, h, K_GROUND);
      frame(x, y, w, h, 1, K_RULE);
      /* The quietest ink that still clears the floor: a dead control's mark
       * was K_INK_QUIET, which on the blue page sat one step under a live
       * one and read as live. */
      return dim_ink(K_INK_QUIET, K_GROUND);
    default:
      fill(x, y, w, h, K_GROUND);
      frame(x, y, w, h, 2, st == CTL_DANGER ? K_FAULT_INK : K_INK);
      return st == CTL_DANGER ? K_FAULT_INK : K_INK;
  }
}

/* A control whose face carries one mark. */
static void ctl_icon(int x, int y, int w, int h, int r, ctl_t st, uint16_t ground, icon_t id) {
  icon(id, x + w / 2, y + h / 2, ctl_face(x, y, w, h, r, st, ground));
}

/** The way out of a screen: ICON_BACK on a 52 px square, on the page. */
static void btn_back(int x, int y, bool down) {
  ctl_icon(x, y, BTN_SQ, BTN_SQ, UI_R, down ? CTL_DOWN : CTL_REST, K_GROUND, ICON_BACK);
}

/** The item or page before or after. Dead at the end rather than gone: a
 *  control that disappears moves the other one and teaches nothing. */
static void btn_pager(int x, int y, int w, int h, bool next, bool live, bool down, uint16_t ground) {
  ctl_icon(x, y, w, h, UI_R, down ? CTL_DOWN : live ? CTL_REST : CTL_DEAD, ground,
           next ? ICON_NEXT : ICON_PREV);
}

/** A picker's two buttons, 52 px squares at `y`, on a card or a row. */
static void picker_pair(int prev_x, int next_x, int y, int r, uint16_t ground, bool live, bool pd,
                        bool nd) {
  ctl_icon(prev_x, y, BTN_SQ, BTN_SQ, r, pd ? CTL_DOWN : live ? CTL_REST : CTL_DEAD, ground, ICON_PREV);
  ctl_icon(next_x, y, BTN_SQ, BTN_SQ, r, nd ? CTL_DOWN : live ? CTL_REST : CTL_DEAD, ground, ICON_NEXT);
}

/** A control with a word, and a mark before it when `id` is not ICON_N: the
 *  two centred as one group, so the face is padded evenly whatever the word
 *  measures. */
static void btn_text(int x, int y, int w, int h, ctl_t st, uint16_t ground, const char *label, icon_t id) {
  const uint16_t ink = ctl_face(x, y, w, h, UI_R, st, ground);
  const int gap = GRID;
  const int iw = id < ICON_N ? ICON_BOX + gap : 0;
  const int tw = text_w(K_TYPE_CAPTION, label);
  const int gx = x + (w - (iw + tw)) / 2;
  if (id < ICON_N) icon(id, gx + ICON_BOX / 2, y + h / 2, ink);
  AUDIT_ALIGN(1); /* centred on its face */
  text(K_TYPE_CAPTION, gx + iw, y + (h - K_TYPE_CAPTION->line_h) / 2, label, ink);
  AUDIT_ALIGN(-1);
}

/* ------------------------------------------------------------------ */
/* Configuration writes                                                */
/*                                                                     */
/* Every control on every screen goes through one of these. The old UI */
/* had MODE and FLASH mutating statics and never touching the store,   */
/* so the screens did not change what the camera did - and the         */
/* viewfinder, which read the config, visibly disagreed with the       */
/* screen you had just used.                                           */
/* ------------------------------------------------------------------ */

/**
 * Build {"a":{"b":{"c":leaf}}} from "a.b.c" and merge it.
 *
 * config_merge takes a bare config object and deep-merges it, so a patch is
 * exactly the path spelled out as nested objects with the new value at the
 * bottom. Everything the config store does not see stays as it was.
 */
static bool cfg_patch(const char *path, cJSON *leaf) {
  /* The nesting is meta.c's, so it can be host-tested against the real cJSON
   * rather than only exercised by pressing buttons on a bench. */
  cJSON *root = meta_patch_path(path, leaf);
  if (root == NULL) return false;

  const esp_err_t err = config_merge(root);
  cJSON_Delete(root);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "config merge failed for %s: %s", path, esp_err_to_name(err));
    return false;
  }
  config_save();
  return true;
}

static bool cfg_set_str(const char *path, const char *v) {
  return cfg_patch(path, cJSON_CreateString(v));
}
static bool cfg_set_int(const char *path, int v) {
  return cfg_patch(path, cJSON_CreateNumber(v));
}
static bool cfg_set_bool(const char *path, bool v) {
  return cfg_patch(path, cJSON_CreateBool(v));
}

/* power.c reports it through a snapshot struct rather than a getter. Despite
 * the name, `usb_attached` is "a KDP byte arrived in the last 5 s": Studio
 * talking, not a cable carrying power. */
static bool usb_attached(void) {
  power_state_t p;
  power_get(&p);
  return p.usb_attached;
}

/* The link in one word, for the header and the SHOOT bar, or NULL for
 * nothing. It said USB or BATTERY, and the board has no sense pin that tells
 * a charger from the cells: a camera on a charger said BATTERY. So
 * the bars say the one thing that is true - Studio is talking - and nothing
 * otherwise. */
static const char *link_words(bool live) { return live ? "STUDIO" : NULL; }

static void toast(const char *s) {
  snprintf(s_toast, sizeof s_toast, "%s", s);
  s_toast_long = false;
  s_toast_us = esp_timer_get_time();
}

/* ------------------------------------------------------------------ */
/* Flash and mode, the two controls that live on the viewfinder        */
/* ------------------------------------------------------------------ */

static const char *const FLASH_ORDER[3] = {"auto", "on", "off"};
/* The segments read AUTO / ON / OFF left to right, which is the same order
 * the cycle uses, so one table serves both. */
#define FLASH_ORDER_BY_INDEX FLASH_ORDER

/* The same three, as they are set on screen. Two screens show them now - LOOK's
 * segmented band and the finder's status bar - and two copies of three strings
 * is how one of them ends up saying something the other does not. */
static const char *const FLASH_NAMES[3] = {"AUTO", "ON", "OFF"};

static int flash_index(void) {
  const char *v = config_str("shoot.flashMode", "auto");
  for (int i = 0; i < 3; i++) if (strcmp(v, FLASH_ORDER[i]) == 0) return i;
  return 0;
}

/* The flash used to be a control ON the viewfinder, and a quarter-second
 * yellow burn on the bolt was how a change announced itself while you were
 * looking at the picture rather than at the control. The control moved to LOOK
 * in 0.4.15, where the pressed segment says the same thing permanently and the
 * finder is not even on screen - so the timestamp had no reader left and the
 * burn had nothing to burn on. Both are gone. The SHOOT strip states the flash
 * mode instead of flashing about it, which is what a status bar is for.
 * A body with no flash (capture_has_flash(), D4-V1 since ECN-0003) steps
 * nothing: no screen shows the mode, so a change would be a setting nobody
 * can see (#247). */
static void flash_cycle(void) {
  if (!capture_has_flash()) return;
  const int next = (flash_index() + 1) % 3;
  cfg_set_str("shoot.flashMode", FLASH_ORDER[next]);
}

static bool mode_is_quad(void) { return strcmp(config_str("mode", "wiggle"), "quad") == 0; }

/* Smootherstep (ui_motion.h): no speed and no acceleration at either end. The
 * same curve gfx.c eases on, because a product whose transitions ease three
 * ways reads as three products. */
static float ease_ui(float t) { return motion_smooth(t); }

static float span01(float t, float from, float to) {
  if (to <= from) return t >= to ? 1.0f : 0.0f;
  return ease_ui((t - from) / (to - from));
}

/*
 * a to b at e, rounded half away from zero: the same rule both ways.
 *
 * It added 0.5 and cast, and a cast truncates toward zero, so every negative
 * step rounded up: the card's x and y shrinking to 0 stayed a pixel short
 * until e was exactly 1, and the final render snapped that pixel on the last
 * open frame and jumped it on the first back frame.
 */
static int lerpi(int a, int b, float e) {
  const float d = (float)(b - a) * e;
  return a + (int)(d < 0.0f ? d - 0.5f : d + 0.5f);
}
