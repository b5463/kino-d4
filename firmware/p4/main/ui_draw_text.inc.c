/* ui.c, part: audit hooks, glyph blend, text and its fit and wrap helpers. Included by ui.c only. */

/**
 * Type, blended rather than stamped.
 *
 * Every glyph is a box of coverage - 0 where the page shows through, 255
 * where the ink is solid, and the real numbers in between along every curve
 * and diagonal. So a letter is a run of mixes into whatever is already on the
 * canvas, which is why it can sit on the pink card and the near-black
 * ground and look like the same letter on both.
 *
 * The header before this one was one bit per pixel, thresholded out of a
 * headless browser, and every diagonal on the panel was a staircase. That is
 * not a small-type look, it is a worse typeface: at 19 px the difference
 * between a stem that is 1.4 px wide and one rounded to 1 or 2 is most of
 * what makes a face legible.
 *
 * `y` is the top of the line, as it always was, so nothing that positions
 * text had to move.
 */
static int text_w(const ui_font_t *f, const char *s) {
  int w = 0;
  for (; *s; s++) {
    const int i = (unsigned char)*s - f->first;
    if (i < 0 || i >= f->count) continue;
    w += f->glyphs[i].adv;
  }
  return w;
}

/* Off everywhere but the host renderer; see text(). */
#ifndef KINO_UI_AUDIT
#define KINO_UI_AUDIT 0
#endif
#if KINO_UI_AUDIT
void ui_audit_text(int x, int y, int w, int h, const char *s);
/* The contrast and picture hooks. text() hands over every string it draws -
 * during the replay or a direct draw, before the glyphs land - and the two
 * blits name the pixels that are picture rather than chrome, so the renderer
 * can measure each string's ink against the pixels it is set on and skip the
 * strings set over a photograph or the finder. */
void ui_audit_ink(const ui_font_t *f, int x, int y, const char *s, uint16_t ink);
void ui_audit_image(int x, int y, int w, int h);
#define AUDIT_IMAGE(x, y, w, h) ui_audit_image((x), (y), (w), (h))
/* The left edges (UI-14). text() reports where a left-set string starts;
 * text_mid, text_right and the right-packed chrome hold s_audit_align up
 * while they set one, because a centred or right-set string has no left
 * edge to line up. text_ink reports the edge its ink starts at. */
void ui_audit_edge(int x);
static int s_audit_align;
static int s_audit_ink_x = -1;
#define AUDIT_ALIGN(d) (s_audit_align += (d))
#else
#define AUDIT_IMAGE(x, y, w, h) ((void)0)
#define AUDIT_ALIGN(d) ((void)0)
#endif
#if KINO_UI_AUDIT
/* Set while drawing a band that paints its own ground edge to edge - the
 * viewfinder's status bar, which is the one piece of chrome on a screen with
 * no frame. Inside a band the page's top and bottom margins do not apply,
 * because the band is not on the page; the side margins still do, and that is
 * the bound that catches a status word running into the corner. */
static bool s_audit_chrome;
#define AUDIT_CHROME(v) (s_audit_chrome = (v))
#else
#define AUDIT_CHROME(v) ((void)0)
#endif

static void glyph_blend(const ui_glyph_t *g, int pen, int baseline, uint16_t ink) {
  if (g->cov == NULL) return;
  PX_BLEND((size_t)g->w * g->h);
  const int gx = pen + g->bx;
  const int gy = baseline - g->by;
  const gfx_target_t *t = TG;
  /* A glyph wholly outside the window costs nothing: in a tile pass the same
   * text is set once per tile and most of it lands in other tiles. */
  if (gx + g->w <= t->x0 || gy + g->h <= t->y0 || gx >= CV_X1(t) || gy >= CV_Y1(t)) return;
  const int c0 = gx < t->x0 ? t->x0 - gx : 0;
  const int c1 = gx + g->w > CV_X1(t) ? CV_X1(t) - gx : g->w;
  for (int r = 0; r < g->h; r++) {
    const int py = gy + r;
    if (py < t->y0 || py >= CV_Y1(t)) continue;
    const uint8_t *src = g->cov + (size_t)r * g->w;
    uint16_t *dst = cv_ptr(t, gx, py);
    for (int c = c0; c < c1; c++) {
      const int a = src[c];
      if (a == 0) continue;
      dst[c] = a >= 254 ? ink : mix(dst[c], ink, a);
    }
  }
}

/* #280: type set at a whole multiple of its face. The menu's SHOOT is the
 * 75 px face at 2: 150 px of line on a 192 px plate. A 150 px face would be
 * about 38 KB of flash the radio image does not have, so the coverage is
 * interpolated between samples and then steepened: repeating each sample as
 * a block showed as stairs on the glass. */
static int s_text_scale = 1;
static void glyph_blend_x(const ui_glyph_t *g, int pen, int baseline, uint16_t ink, int sc) {
  if (g->cov == NULL) return;
  const int gw = g->w * sc, gh = g->h * sc;
  PX_BLEND((size_t)gw * gh);
  const int gx = pen + g->bx * sc;
  const int gy = baseline - g->by * sc;
  const gfx_target_t *t = TG;
  if (gx + gw <= t->x0 || gy + gh <= t->y0 || gx >= CV_X1(t) || gy >= CV_Y1(t)) return;
  const int c0 = gx < t->x0 ? t->x0 - gx : 0;
  int c1 = gx + gw > CV_X1(t) ? CV_X1(t) - gx : gw;
  /* Each column's source position, worked out once a glyph and not once a
   * pixel: the divide per pixel, in every tile the plate crosses, put 4 ms on
   * each frame of a move back to the menu (#280; 7 ms a frame before SHOOT
   * was set at twice its face, 11 after). Indexed from c0, so a tile needs
   * at most its own width; a wider window works the rest out per pixel. */
  enum { GLYPH_X_MAX = 160 };
  int32_t us[GLYPH_X_MAX];
  const int nt = c1 - c0 < GLYPH_X_MAX ? c1 - c0 : GLYPH_X_MAX;
  for (int i = 0; i < nt; i++) us[i] = ((2 * (c0 + i) + 1) * 128) / sc - 128;
  /* Only the rows in the window. */
  const int r0 = gy < t->y0 ? t->y0 - gy : 0;
  const int r1 = gy + gh > CV_Y1(t) ? CV_Y1(t) - gy : gh;
  for (int r = r0; r < r1; r++) {
    const int py = gy + r;
    /* Source position of this row's centre, in 1/256 px. */
    const int v = ((2 * r + 1) * 128) / sc - 128;
    const int y0 = v >> 8, fy = v & 255;
    const uint8_t *r0 = y0 >= 0 && y0 < g->h ? g->cov + (size_t)y0 * g->w : NULL;
    const uint8_t *r1 = y0 + 1 >= 0 && y0 + 1 < g->h ? g->cov + (size_t)(y0 + 1) * g->w : NULL;
    uint16_t *dst = cv_ptr(t, gx, py);
    for (int c = c0; c < c1; c++) {
      const int uu = c - c0 < nt ? us[c - c0] : ((2 * c + 1) * 128) / sc - 128;
      const int x0 = uu >> 8, fx = uu & 255;
      const bool in0 = x0 >= 0 && x0 < g->w, in1 = x0 + 1 >= 0 && x0 + 1 < g->w;
      const int p00 = r0 && in0 ? r0[x0] : 0, p01 = r0 && in1 ? r0[x0 + 1] : 0;
      const int p10 = r1 && in0 ? r1[x0] : 0, p11 = r1 && in1 ? r1[x0 + 1] : 0;
      /* Most of a letter this size is all ink or all page. */
      const int sum = p00 + p01 + p10 + p11;
      if (sum == 0) continue;
      if (sum == 4 * 255) {
        dst[c] = ink;
        continue;
      }
      const int top = p00 * (256 - fx) + p01 * fx, bot = p10 * (256 - fx) + p11 * fx;
      int a = (top * (256 - fy) + bot * fy) >> 16;
      /* Twice as steep about the half: the edge is one output pixel wide
       * again instead of sc of them. */
      a = (a - 128) * sc + 128;
      if (a <= 0) continue;
      dst[c] = a >= 254 ? ink : mix(dst[c], ink, a);
    }
  }
}

static void text(const ui_font_t *f, int x, int y, const char *s, uint16_t ink) {
  const int sc = s_text_scale;
#if KINO_UI_AUDIT
  /* Every string this shell sets is either a literal broken by hand or a
   * snprintf of somebody's data, and both run out of room silently:
   * glyph_blend() clips at the canvas edge, so a line that does not fit just
   * stops looking wrong on the screenshot nobody took. The About note had
   * been over the bezel since the type changed.
   *
   * Renderer only. It reports rather than asserts, because a long roll name
   * genuinely can outgrow its column and the answer there is fit_face() or
   * text_fit(), not a crash on the bench. */
  /* Once per string, at the recording call: a replay is the same string
   * again, after the chrome flag has moved on. */
  if (!s_dl.play && sc == 1) {
    /* The bound is the page margin, not the canvas edge. Clipping is the
     * obvious fault and the audit was built for it, but a sentence that ends
     * 2 px from the bezel is the fault the interface actually has - it does
     * not look broken, it looks cheap, and that is harder to find by eye than
     * a missing word. Everything on these screens sits inside PAGE_M except
     * the header plate and the viewfinder's own status bar, and both of those
     * are chrome that draws its own ground to the edge. */
    const int w = text_w(f, s) * sc;
    const bool over_side = x < PAGE_M || x + w > UI_W - PAGE_M;
    const bool over_end =
        !s_audit_chrome && (y < BODY_Y - HEAD_H || y + f->line_h * sc > UI_H - PAGE_M);
    if (over_side || over_end) {
      ui_audit_text(x, y, w, f->line_h * sc, s);
    }
    /* Chrome - the finder's bar, the capture strip, a banner - is a row of
     * chips, each its own surface; it has no column to line up with. */
    if (s_audit_align == 0 && !s_audit_chrome) ui_audit_edge(s_audit_ink_x >= 0 ? s_audit_ink_x : x);
  }
#endif
  const int baseline = y + f->ascent * sc;
  if (s_dl.rec) {
    /* The exact box of the set glyphs, so a string in another tile costs
     * that tile nothing at all. */
    int bx0 = INT32_MAX, by0 = INT32_MAX, bx1 = INT32_MIN, by1 = INT32_MIN, pen = x;
    for (const char *q = s; *q; q++) {
      const int i = (unsigned char)*q - f->first;
      if (i < 0 || i >= f->count) continue;
      const ui_glyph_t *g = &f->glyphs[i];
      if (g->cov != NULL) {
        const int gx = pen + g->bx * sc, gy = baseline - g->by * sc;
        if (gx < bx0) bx0 = gx;
        if (gy < by0) by0 = gy;
        if (gx + g->w * sc > bx1) bx1 = gx + g->w * sc;
        if (gy + g->h * sc > by1) by1 = gy + g->h * sc;
      }
      pen += g->adv * sc;
    }
    if (bx0 >= bx1 || by0 >= by1) return;
    dl_cmd_t *k = dl_push(DL_TEXT, bx0, by0, bx1, by1);
    if (k) {
      const int at = dl_str(s);
      if (at < 0) { s_dl.n--; return; }
      k->p = f; k->a = x; k->b = y; k->e = sc; k->g = at; k->col = ink;
    }
    return;
  }
#if KINO_UI_AUDIT
  ui_audit_ink(f, x, y, s, ink);
#endif
  /* Left to right: once the pen is a line height past the window's right
   * edge no later glyph can reach back into it. */
  const int stop = CV_X1(TG) + f->line_h * sc;
  for (; *s && x < stop; s++) {
    const int i = (unsigned char)*s - f->first;
    if (i < 0 || i >= f->count) continue;
    const ui_glyph_t *g = &f->glyphs[i];
    if (sc == 1) glyph_blend(g, x, baseline, ink);
    else glyph_blend_x(g, x, baseline, ink, sc);
    x += g->adv * sc;
  }
}

static void text_big(const ui_font_t *f, int x, int y, const char *s, uint16_t ink, int sc) {
  s_text_scale = sc;
  text(f, x, y, s, ink);
  s_text_scale = 1;
}

static void text_right(const ui_font_t *f, int x, int y, const char *s, uint16_t ink) {
  AUDIT_ALIGN(1);
  text(f, x - text_w(f, s), y, s, ink);
  AUDIT_ALIGN(-1);
}

/**
 * `s` set into `w` pixels, broken between words, returning the height used.
 *
 * Every note on these screens used to be two `text()` calls with the break
 * chosen by eye against whatever face was current. That survives exactly as
 * long as the face does: the About note was written for the old bitmap type
 * and, once Inter went in, its first line ran off the right of the panel and
 * out over the bezel. A line break is a measurement, not a literary decision,
 * so it belongs here where the widths are.
 *
 * Greedy, no hyphenation, no justification - these blocks are two or three
 * short lines of plain English. A single word wider than `w` is set anyway
 * rather than dropped: overflowing is bad, vanishing is worse.
 */
static int text_wrap(const ui_font_t *f, int x, int y, int w, const char *s, uint16_t ink,
                     bool draw) {
  const int lead = f->line_h + 3;
  int lines = 0;

  while (*s) {
    while (*s == ' ') s++;
    if (*s == '\0') break;

    /* Walk word by word, keeping the last break that still fit. */
    const char *end = s;
    const char *fits = NULL;
    int used = 0;

    for (;;) {
      const char *word = end;
      while (*word == ' ') word++;
      if (*word == '\0') break;
      const char *stop = word;
      while (*stop != '\0' && *stop != ' ') stop++;

      int adv = 0;
      for (const char *c = end; c < stop; c++) {
        const int i = (unsigned char)*c - f->first;
        if (i >= 0 && i < f->count) adv += f->glyphs[i].adv;
      }
      if (used + adv > w && fits != NULL) break;
      used += adv;
      end = stop;
      fits = stop;
    }
    if (fits == NULL) fits = end; /* one word, too wide: set it regardless */

    if (draw) {
      char line[96];
      size_t len = (size_t)(fits - s);
      if (len >= sizeof line) len = sizeof line - 1;
      memcpy(line, s, len);
      line[len] = '\0';
      text(f, x, y + lines * lead, line, ink);
    }

    lines++;
    s = fits;
  }
  return lines > 0 ? (lines - 1) * lead + f->line_h : 0;
}

static int text_block(const ui_font_t *f, int x, int y, int w, const char *s, uint16_t ink) {
  return text_wrap(f, x, y, w, s, ink, true);
}

/**
 * `s` into `out`, cut to `w` pixels with an ellipsis when it did not fit.
 *
 * fit_face() is the other half of this problem and only works where the
 * container can afford two type sizes. A status panel cannot: it is 18 rows
 * tall and the string in it is a look's name, which the wire contract allows
 * to be 40 characters - about 440 px, wider than the panel will ever be.
 *
 * Three dots rather than a hard cut, because a name that simply stops reads as
 * a truncated write rather than as a label too long for its box; and three
 * ASCII dots rather than a single ellipsis glyph, because the face is ASCII
 * 32..126. Both are what the era did.
 *
 * The chop is by character and re-measures each time - the face is
 * proportional, so there is no character width to divide by. At most 40
 * iterations over a string of at most 40 glyphs, and only when the name is
 * actually too long.
 */
static void text_fit(char *out, size_t cap, const ui_font_t *f, const char *s, int w) {
  snprintf(out, cap, "%s", s);
  if (text_w(f, out) <= w) return;
  const int budget = w - text_w(f, "...");
  size_t n = strlen(out);
  while (n > 0) {
    out[--n] = '\0';
    if (text_w(f, out) <= budget) break;
  }
  snprintf(out + n, cap - n, "...");
}

/**
 * `s` on at most two lines of `w` pixels, `lead` apart: broken at the last
 * space that fits, and the rest cut with an ellipsis on the second line.
 * One line when it fits on one. Returns the lines used.
 */
static int text_two_lines(const ui_font_t *f, int x, int y, int w, int lead, const char *s,
                          uint16_t ink) {
  char a[64];
  snprintf(a, sizeof a, "%s", s);
  if (text_w(f, a) <= w) {
    text(f, x, y, a, ink);
    return 1;
  }
  /* The longest run of whole words that fits the first line. */
  size_t brk = 0;
  for (size_t i = 1; a[i] != '\0'; i++) {
    if (a[i] != ' ') continue;
    a[i] = '\0';
    const bool fits = text_w(f, a) <= w;
    a[i] = ' ';
    if (!fits) break;
    brk = i;
  }
  if (brk == 0) {
    /* One word wider than the line: cut it there. */
    char cut[64];
    text_fit(cut, sizeof cut, f, a, w);
    text(f, x, y, cut, ink);
    return 1;
  }
  a[brk] = '\0';
  text(f, x, y, a, ink);
  const char *rest = a + brk + 1;
  while (*rest == ' ') rest++;
  char cut[64];
  text_fit(cut, sizeof cut, f, rest, w);
  text(f, x, y + lead, cut, ink);
  return 2;
}

/**
 * A name in the largest display face it fits, into `out`.
 *
 * Every string set this big is user data - a roll name, a look name, a roll
 * code - so none of them can be sized by eye at build time. TITLE when it
 * fits, LABEL when it does not, and cut with an ellipsis at LABEL when even
 * that is too wide. Both are Oxanium: the fallback used to drop to Inter, so a
 * long name changed typeface as well as size and read as a different object.
 */
static const ui_font_t *fit_face(char *out, size_t cap, const char *s, int w) {
  const ui_font_t *f = text_w(K_TYPE_TITLE, s) <= w ? K_TYPE_TITLE : K_TYPE_LABEL;
  text_fit(out, cap, f, s, w);
  return f;
}

/**
 * Whether `s` is a word set in capitals: no lowercase letter, at least two
 * letters, and letters for at least half of what is not a space.
 *
 * "2 MIN", "KINO D4" and "ESP32-C6" are; "29.7 GB" and "0.9.0  OV3660" are
 * readings - a number with a unit - and stay in the reading face beside the
 * numbers they sit with. host_preview's caps audit uses this same test.
 */
static bool is_caps(const char *s) {
  int letters = 0, solid = 0;
  for (; *s; s++) {
    if (*s >= 'a' && *s <= 'z') return false;
    if (*s >= 'A' && *s <= 'Z') letters++;
    if (*s != ' ') solid++;
  }
  return letters >= 2 && 2 * letters >= solid;
}

/**
 * The face a value is set in, from what the value is.
 *
 * A row's or a fact's value is data: a network name, a serial, a sound's
 * name, "2 MIN". Set in its Inter role when it reads as words, and in the
 * Oxanium role of about the same weight when it is caps - BODY becomes
 * CAPTION, BODY_L becomes LABEL - so a caps reading never lands in Inter.
 */
static const ui_font_t *text_face(const ui_font_t *f, const char *s) {
  if (!is_caps(s)) return f;
  if (f == K_TYPE_BODY) return K_TYPE_CAPTION;
  if (f == K_TYPE_BODY_L) return K_TYPE_LABEL;
  return f;
}

static void text_mid(const ui_font_t *f, int cx, int y, const char *s, uint16_t ink) {
  AUDIT_ALIGN(1);
  text(f, cx - text_w(f, s) / 2, y, s, ink);
  AUDIT_ALIGN(-1);
}

/**
 * Text whose INK starts at x, rather than whose pen does.
 *
 * A glyph carries a left side bearing, and it scales with the type: at 17 px
 * Oxanium's S starts about a pixel in, at 74 px about five. So a caps line and
 * a headline set from the same x do not share a left edge - the big one sits
 * further right by the difference, which on the menu card was four pixels of
 * wobble between three pieces of type that are meant to hang off one rule.
 *
 * Only worth it where two different sizes have to align down a common edge,
 * which is the card and the screen titles. Everywhere else the pen is fine.
 */
static void text_ink(const ui_font_t *f, int x, int y, const char *s, uint16_t ink) {
  const int i = (unsigned char)*s - f->first;
  const int bx = (i >= 0 && i < f->count) ? f->glyphs[i].bx : 0;
#if KINO_UI_AUDIT
  s_audit_ink_x = x;
#endif
  text(f, x - bx, y, s, ink);
#if KINO_UI_AUDIT
  s_audit_ink_x = -1;
#endif
}

/* Uppercase in place, ASCII only.
 *
 * Look and sound names arrive as whoever authored them typed them - "Party
 * Neg", "cheap-digi" - and every control label on this interface is
 * uppercase. Done here rather than in the JSON so the name Studio shows and
 * the name the camera shows are the same string. */
static void upcase(char *s) {
  for (; *s; s++)
    if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 'a' + 'A');
}
