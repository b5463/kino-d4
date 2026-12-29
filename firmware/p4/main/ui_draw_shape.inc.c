/* ui.c, part: primitives: px_set, fill, mix, contrast, severity words, frame, outline. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Primitives                                                          */
/* ------------------------------------------------------------------ */

static inline void px_set(int x, int y, uint16_t c) {
  const gfx_target_t *t = TG;
  if (cv_in(t, x, y)) *cv_ptr(t, x, y) = c;
}

/*
 * A run of one colour, two pixels per store.
 *
 * The canvas is 800x480 RGB565 in PSRAM (gfx.c allocates it MALLOC_CAP_SPIRAM),
 * and this used to write it one uint16_t at a time. A full-screen fill is
 * 384,000 of those, over the MSPI bus, and every screen in the product starts
 * with one - nineteen call sites of fill(0, 0, UI_W, UI_H, ...). Pairing them
 * into 32-bit stores halves the transaction count on the bus that is the
 * bottleneck, and the compiler cannot do it for us: it cannot prove the row
 * pointer is aligned or that the span does not alias.
 *
 * Aligned first, because an unaligned 32-bit store to PSRAM is worse than the
 * two 16-bit ones it replaces.
 */
/*
 * Pixel traffic, counted.
 *
 * "Choppy" is a symptom and the cause is a number nobody had: how much of the
 * canvas a frame touches. On this board that number IS the frame time - the
 * canvas lives in PSRAM at roughly 160 MB/s, so one full-screen opaque pass
 * (800 x 480 x 2 bytes = 768 KB) costs about 4.8 ms before a single shape is
 * drawn, and a blended pass costs twice that because it reads before it
 * writes. A frame that touches the screen three times over cannot be smooth
 * on any clock this chip has.
 *
 * Renderer only. Two counters because the two are not the same cost.
 */
#if KINO_UI_AUDIT
uint64_t g_px_write;
uint64_t g_px_blend;
#define PX_WRITE(n) (g_px_write += (uint64_t)(n))
#define PX_BLEND(n) (g_px_blend += (uint64_t)(n))
#else
#define PX_WRITE(n) ((void)0)
#define PX_BLEND(n) ((void)0)
#endif

static inline void fill_run(uint16_t *p, size_t n, uint16_t colour) {
  if (n == 0) return;
  PX_WRITE(n);
  if (((uintptr_t)p & 2u) != 0) { /* odd address: one pixel to reach a word */
    *p++ = colour;
    if (--n == 0) return;
  }
  const uint32_t pair = ((uint32_t)colour << 16) | colour;
  uint32_t *q = (uint32_t *)(void *)p;
  for (size_t i = n >> 1; i != 0; i--) *q++ = pair;
  if ((n & 1u) != 0) *(uint16_t *)(void *)q = colour;
}

static void fill(int x, int y, int w, int h, uint16_t colour) {
  if (s_dl.rec) {
    dl_cmd_t *c = dl_push(DL_FILL, x, y, x + w, y + h);
    if (c) { c->a = x; c->b = y; c->c = w; c->d = h; c->col = colour; }
    return;
  }
  const gfx_target_t *t = TG;
  if (x < t->x0) { w += x - t->x0; x = t->x0; }
  if (y < t->y0) { h += y - t->y0; y = t->y0; }
  if (x + w > CV_X1(t)) w = CV_X1(t) - x;
  if (y + h > CV_Y1(t)) h = CV_Y1(t) - y;
  if (w <= 0 || h <= 0) return;
  /* A rectangle the full width of the window is one contiguous run: the
   * target is row-major, so the rows join and the per-row loop and its
   * pointer arithmetic go away. This is the shape of the fill every screen
   * opens with. */
  if (x == t->x0 && w == t->w && t->stride == t->w) {
    fill_run(cv_ptr(t, x, y), (size_t)h * (size_t)w, colour);
    return;
  }
  for (int r = 0; r < h; r++) fill_run(cv_ptr(t, x, y + r), (size_t)w, colour);
}

static uint16_t mix(uint16_t a, uint16_t b, int k) {
  const int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  const int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  const int r = ar + (((br - ar) * k) >> 8);
  const int g = ag + (((bg - ag) * k) >> 8);
  const int bl = ab + (((bb - ab) * k) >> 8);
  return (uint16_t)((r << 11) | (g << 5) | bl);
}

/*
 * The quiet voice, at a legible distance from its ground.
 *
 * A row's second line and its position number were `mix(ink, face, 110)`: the
 * title pulled 43% of the way into the row. That is one number for six rows
 * of different tone, and measured it was 2.6:1 on the top row and 5.1:1 on
 * the bottom one - the same "2 min" legible at the foot of a list and not at
 * its head. WCAG wants 4.5:1 for text this size, and the only way one rule
 * gives that on every ground is to measure the ground.
 *
 * So: relative luminance (sRGB, the WCAG formula) and a search for the
 * largest pull toward the face that still clears the target. Called a handful
 * of times a frame with a handful of distinct faces, so the last eight
 * answers are kept; the search itself is at most 32 steps of arithmetic.
 */
static float rel_lum(uint16_t c) {
  const float r = (float)(((c >> 11) & 0x1F) * 255 / 31) / 255.0f;
  const float g = (float)(((c >> 5) & 0x3F) * 255 / 63) / 255.0f;
  const float b = (float)((c & 0x1F) * 255 / 31) / 255.0f;
  const float lr = r <= 0.03928f ? r / 12.92f : powf((r + 0.055f) / 1.055f, 2.4f);
  const float lg = g <= 0.03928f ? g / 12.92f : powf((g + 0.055f) / 1.055f, 2.4f);
  const float lb = b <= 0.03928f ? b / 12.92f : powf((b + 0.055f) / 1.055f, 2.4f);
  return 0.2126f * lr + 0.7152f * lg + 0.0722f * lb;
}

static float contrast(uint16_t a, uint16_t b) {
  const float la = rel_lum(a) + 0.05f, lb = rel_lum(b) + 0.05f;
  return la > lb ? la / lb : lb / la;
}

#define DIM_TARGET 4.6f

typedef struct {
  uint16_t ink, face, out;
  bool set;
} dim_entry_t;

static uint16_t dim_ink(uint16_t ink, uint16_t face) {
  static dim_entry_t cache[8];
  static int next;
  for (int i = 0; i < 8; i++) {
    if (cache[i].set && cache[i].ink == ink && cache[i].face == face) return cache[i].out;
  }
  /* The quietest mix that still reads. Steps of 8 out of 256; if even the ink
   * itself does not clear the target, the ink is the answer. */
  uint16_t out = ink;
  for (int k = 128; k >= 0; k -= 8) {
    const uint16_t c = mix(ink, face, k);
    if (contrast(c, face) >= DIM_TARGET) {
      out = c;
      break;
    }
  }
  cache[next] = (dim_entry_t){ink, face, out, true};
  next = (next + 1) & 7;
  return out;
}

/* A condition's severity, as the word the mark's colour stood for alone. */
static const char *sev_word(cond_sev_t sev) {
  /* Plain words. FAULT and WARN were the log's words on a screen a person
   * reads without the log: a PROBLEM stops photographs, a CHECK does not
   * yet, a NOTE is information. */
  return sev == COND_FAULT ? "PROBLEM" : sev == COND_WARN ? "CHECK" : "NOTE";
}
/* The severity's ink: red for a fault, the ink for a warning, the quiet ink
 * for a note. Used with the word, never instead of it. A warning is not an
 * event, so it does not take the launch shade: colour on this interface is a
 * press, a landing, or a failure. */
static uint16_t sev_ink(cond_sev_t sev) {
  return sev == COND_FAULT ? K_FAULT_INK : sev == COND_WARN ? K_INK : K_INK_QUIET;
}

/* Whether a condition is about the card, so the header does not say the card
 * twice: once as the chip and once as the card reading beside it. */
static bool cond_is_card(cond_id_t id) {
  return id == COND_CARD_MISSING || id == COND_CARD_LOW || id == COND_CARD_FAILED ||
         id == COND_CARD_SLOW;
}

/* The header chip: the worst condition by a short name. The severity word
 * alone said a lens was down and a card was missing in the same word, and a
 * person had to open STATUS to learn which. Only WARN and FAULT get here; a
 * NOTE stays on STATUS. */
static void chip_words(char *out, size_t cap, const cond_t *c) {
  switch (c->id) {
    case COND_CAMERA_DOWN: {
      int n = 0;
      for (int i = 0; i < 4; i++) n += (c->mask >> i) & 1u;
      if (n <= 1) snprintf(out, cap, "1 LENS DOWN");
      else snprintf(out, cap, "%d LENSES DOWN", n);
      return;
    }
    case COND_CARD_MISSING: {
      /* The three states the STATUS titles split on, from the pass cache. */
      const storage_status_t sd = *sd_status();
      card_words(out, cap, &sd);
      return;
    }
    case COND_CARD_LOW:
      snprintf(out, cap, "%s", c->sev == COND_FAULT ? "CARD FULL" : "CARD NEARLY FULL");
      return;
    case COND_CARD_FAILED: snprintf(out, cap, "BAD CARD"); return;
    case COND_CARD_SLOW: snprintf(out, cap, "SLOW CARD"); return;
    case COND_NODE_SKEW: snprintf(out, cap, "UPDATE LENSES"); return;
    case COND_CLOCK_UNSET: snprintf(out, cap, "DATE NOT SET"); return;
    case COND_SAFE_MODE: snprintf(out, cap, "NO WI-FI"); return;
    case COND_WARM: snprintf(out, cap, "WARM"); return;
    case COND_LENS_HOT: {
      int n = 0;
      for (int i = 0; i < 4; i++) n += (c->mask >> i) & 1u;
      if (n <= 1) snprintf(out, cap, "LENS HOT");
      else snprintf(out, cap, "%d LENSES HOT", n);
      return;
    }
    case COND_BROWNOUT: snprintf(out, cap, "POWER LOST"); return;
    case COND_ROLL_NO_SERVER: snprintf(out, cap, "NO SERVER"); return;
    default: snprintf(out, cap, "%s", sev_word(c->sev)); return;
  }
}

/** A hard frame `t` px thick, inside the rectangle (#280). */
static void frame(int x, int y, int w, int h, int t, uint16_t c) {
  fill(x, y, w, t, c);
  fill(x, y + h - t, w, t, c);
  fill(x, y + t, t, h - 2 * t, c);
  fill(x + w - t, y + t, t, h - 2 * t, c);
}

/** A one-pixel frame. */
static void outline(int x, int y, int w, int h, uint16_t c) { frame(x, y, w, h, 1, c); }

/* #280: no round corner anywhere. The radius stays at the call sites. */
static void round_rect(int x, int y, int w, int h, int r, uint16_t c) {
  (void)r;
  fill(x, y, w, h, c);
}
