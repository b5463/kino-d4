/* ui.c, part: surfaces, scrim and its PIE path, focus ring, draw_bits. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Chrome                                                              */
/*                                                                     */
/* Two surfaces, one corner, one focus ring. What stood here was the   */
/* Windows 98 bevel - four tones of grey, two pixels, raised, sunken   */
/* and etched - and a paragraph explaining why that reads as a         */
/* physical control. It did. It is also gone, along with the last of   */
/* its call sites, and a comment describing a grammar the file no      */
/* longer speaks is worse than no comment at all.                      */
/* ------------------------------------------------------------------ */

/*
 * The surfaces, and there are two of them.
 *
 * A thing you press and a thing you read. Both are a flat fill with the
 * corners taken off; neither has an edge, a highlight or a shadow, because
 * the 1998 grammar those came from said "this is a physical control" with
 * four tones of grey and this one says it with a shape and a value.
 *
 * The corner is the product's one radius. It is on the menu card, on the
 * rows, on every button and every field, and it is the single thing holding
 * the interface together now that the bevels are gone - which is why it is a
 * constant and not an argument.
 */
/*
 * One radius, and one rule for anything drawn inside something else.
 *
 * A surface's corner is UI_R whatever its size - a 50 px row and a 168 px
 * card have the same corner, the way a system does it, rather than a radius
 * scaled to each box. Anything inset by n px uses UI_R - n so the two curves
 * stay concentric; that is geometry, not a second radius, and it is the only
 * reason a number other than UI_R may appear in a round_rect().
 *
 * There were three before this: 10 here, 14 on the menu, and 14 again on the
 * dialog, in a file whose comment claimed "the product's one radius".
 * A pill - a badge, a progress bar - is the one other shape: R_PILL(h).
 */
#define UI_R R_CARD

/** A thing you read. Flat, and no edge - it is not going anywhere. */
static void well(int x, int y, int w, int h) {
  fill(x, y, w, h, K_GROUND);
  frame(x, y, w, h, 1, K_EDGE);
}

/**
 * Dim what is behind, in place.
 *
 * The one compositing operation this grammar needs and cannot express with a
 * bevel: a modal has to make the screen under it read as unavailable, and a
 * half-lit list still invites a press. `k` is 0..255 towards `tint`.
 *
 * It is a per-pixel loop and there is no cheaper way to darken pixels that are
 * already on the canvas - but it is named and lives here so there is exactly
 * one of it. It was written out by hand inside draw_dialog(), which is how a
 * second one appeared on the viewfinder to keep MENU legible; that one is gone
 * (a plate does the job for nothing), and this is the only caller left.
 *
 * Only for surfaces that are drawn once and then held. Nothing on a path that
 * repaints at frame rate may call it: 800 x 480 is 384 000 unpack-mix-pack
 * round trips.
 */
/*
 * The scrim's eight-pixels-at-a-time path, on the P4's vector unit (PIE).
 *
 * mix(a, t, k) per channel is a + ((t - a) * k >> 8), which is exactly
 * (a * (256 - k) + t * k) >> 8: a times 256 divides by 256, so the floor
 * moves across it. Both terms fit in 16 bits (63 * 256 at most), so a lane
 * holds them with no overflow. Eight pixels: split the channels with 32-bit
 * shifts and a mask (a pixel's neighbour shifts into bits the mask clears),
 * multiply by 256 - k, add t * k, shift down 8, mask again, shift back into
 * place, OR. 33 instructions for eight pixels against 17 for one by table.
 *
 * Exactness is not taken on trust: ui_boot() runs this against mix() on a
 * pattern before the first frame and leaves it off on any difference
 * (s_scrim_pie). Off on host_preview and the Twin, which have no PIE.
 *
 * `cst` is six 16-byte aligned vectors of eight lanes: 256 - k, 0x1F, 0x3F,
 * then the tint's red, green and blue times k. `p` is 16-byte aligned; `n8`
 * groups of eight are done in place. PIE takes its address and SAR operands
 * from x8-x15 only, hence the pinned registers.
 */
#if defined(__riscv) && defined(CONFIG_IDF_TARGET_ESP32P4)
#define SCRIM_PIE 1
static void scrim_pie(uint16_t *p_, int n8, const uint16_t *cst) {
  register uint16_t *p __asm__("a0") = p_;
  register int n __asm__("a1") = n8;
  register const uint16_t *c __asm__("a2") = cst;
  __asm__ __volatile__(
      "esp.vld.128.ip q4, %[c], 16\n\t" /* 256 - k */
      "esp.vld.128.ip q5, %[c], 16\n\t" /* 0x001F */
      "esp.vld.128.ip q6, %[c], 16\n\t" /* 0x003F */
      "1:\n\t"
      "mv a3, %[c]\n\t"
      "esp.vld.128.ip q0, %[p], 0\n\t"
      "li a4, 11\n\t"
      "esp.movx.w.sar a4\n\t"
      "esp.vsr.u32 q1, q0\n\t"
      "esp.andq q1, q1, q5\n\t" /* red */
      "li a4, 5\n\t"
      "esp.movx.w.sar a4\n\t"
      "esp.vsr.u32 q2, q0\n\t"
      "esp.andq q2, q2, q6\n\t" /* green */
      "esp.andq q3, q0, q5\n\t" /* blue */
      "li a4, 0\n\t"
      "esp.movx.w.sar a4\n\t"
      "esp.vmul.u16 q1, q1, q4\n\t"
      "esp.vmul.u16 q2, q2, q4\n\t"
      "esp.vmul.u16 q3, q3, q4\n\t"
      "esp.vld.128.ip q7, a3, 16\n\t"
      "esp.vadd.u16 q1, q1, q7\n\t"
      "esp.vld.128.ip q7, a3, 16\n\t"
      "esp.vadd.u16 q2, q2, q7\n\t"
      "esp.vld.128.ip q7, a3, 16\n\t"
      "esp.vadd.u16 q3, q3, q7\n\t"
      "li a4, 8\n\t"
      "esp.movx.w.sar a4\n\t"
      "esp.vsr.u32 q1, q1\n\t"
      "esp.andq q1, q1, q5\n\t"
      "esp.vsr.u32 q2, q2\n\t"
      "esp.andq q2, q2, q6\n\t"
      "esp.vsr.u32 q3, q3\n\t"
      "esp.andq q3, q3, q5\n\t"
      "li a4, 11\n\t"
      "esp.movx.w.sar a4\n\t"
      "esp.vsl.32 q1, q1\n\t"
      "li a4, 5\n\t"
      "esp.movx.w.sar a4\n\t"
      "esp.vsl.32 q2, q2\n\t"
      "esp.orq q1, q1, q2\n\t"
      "esp.orq q1, q1, q3\n\t"
      "esp.vst.128.ip q1, %[p], 16\n\t"
      "addi %[n], %[n], -1\n\t"
      "bnez %[n], 1b\n\t"
      : [p] "+r"(p), [n] "+r"(n), [c] "+r"(c)
      :
      : "a3", "a4", "memory");
}
/* Set by scrim_pie_check(); read per scrim call. PSRAM, one byte. */
static EXT_RAM_BSS_ATTR bool s_scrim_pie;

/* The six constant vectors scrim_pie() reads, for `tint` and `k`. */
static void scrim_pie_cst(uint16_t *cst, uint16_t tint, int k) {
  const int tr = (tint >> 11) & 0x1F, tg = (tint >> 5) & 0x3F, tb = tint & 0x1F;
  for (int i = 0; i < 8; i++) {
    cst[i] = (uint16_t)(256 - k);
    cst[8 + i] = 0x1F;
    cst[16 + i] = 0x3F;
    cst[24 + i] = (uint16_t)(tr * k);
    cst[32 + i] = (uint16_t)(tg * k);
    cst[40 + i] = (uint16_t)(tb * k);
  }
}
#else
#define SCRIM_PIE 0
#endif

/*
 * The vector path against mix(), once, on the task that draws: every 16-bit
 * pattern's channels at their ends and a spread between, under five tints
 * and the k values the screens use. Any difference leaves the table path on
 * and says so; the frames are then slower and the same.
 */
static void scrim_pie_check(void) {
#if SCRIM_PIE
  static const uint16_t TINTS[] = {0x0000, 0xFFFF, 0x18C3, 0xF81F, 0x07E0};
  static const int KS[] = {0, 1, 37, 128, 200, 255, 256};
  uint16_t px[64] __attribute__((aligned(16)));
  uint16_t want[64];
  uint16_t cst[48] __attribute__((aligned(16)));
  int bad = 0;
  for (size_t ti = 0; ti < sizeof TINTS / sizeof TINTS[0]; ti++) {
    for (size_t ki = 0; ki < sizeof KS / sizeof KS[0]; ki++) {
      for (int base = 0; base < 65536; base += 64 * 97) {
        for (int i = 0; i < 64; i++) {
          px[i] = (uint16_t)(base + i * 1021 + (i & 1 ? 0xF81F : 0x07E0));
          want[i] = mix(px[i], TINTS[ti], KS[ki]);
        }
        scrim_pie_cst(cst, TINTS[ti], KS[ki]);
        scrim_pie(px, 8, cst);
        for (int i = 0; i < 64; i++) bad += px[i] != want[i];
      }
    }
  }
  s_scrim_pie = bad == 0;
  klog("P4", "scrim: vector path %s (%d of %d pixels differ)", bad == 0 ? "on" : "OFF", bad,
       (int)(sizeof TINTS / sizeof TINTS[0] * sizeof KS / sizeof KS[0]) * 11 * 64);
#endif
}

/* mix(p, tint, k) by channel: three tables of 32, 64 and 32 entries. */
static bool scrim_lut(uint16_t *lr, uint16_t *lg, uint16_t *lb, uint16_t tint, int k) {
  const int br = (tint >> 11) & 0x1F, bg = (tint >> 5) & 0x3F, bb = tint & 0x1F;
  for (int i = 0; i < 32; i++) {
    lr[i] = (uint16_t)((i + (((br - i) * k) >> 8)) << 11);
    lb[i] = (uint16_t)(i + (((bb - i) * k) >> 8));
  }
  for (int i = 0; i < 64; i++) lg[i] = (uint16_t)((i + (((bg - i) * k) >> 8)) << 5);
  return true;
}

static void scrim(int x, int y, int w, int h, uint16_t tint, int k) {
  if (s_dl.rec) {
    dl_cmd_t *c = dl_push(DL_SCRIM, x, y, x + w, y + h);
    if (c) { c->a = x; c->b = y; c->c = w; c->d = h; c->e = k; c->col = tint; }
    return;
  }
  const gfx_target_t *t = TG;
  if (x < t->x0) { w += x - t->x0; x = t->x0; }
  if (y < t->y0) { h += y - t->y0; y = t->y0; }
  if (x + w > CV_X1(t)) w = CV_X1(t) - x;
  if (y + h > CV_Y1(t)) h = CV_Y1(t) - y;
  if (w <= 0 || h <= 0) return;
  PX_BLEND((size_t)w * h);
  /*
   * mix() per pixel, by table. With the tint and k fixed, each channel of the
   * result depends on that channel of the pixel alone, so three tables of
   * 32, 64 and 32 entries - built here, 128 steps of mix()'s own arithmetic -
   * give the same bits for three lookups and two ORs. Measured on the panel
   * (#248): a full-screen scrim was 25 ms of a dim frame's 32 ms of drawing,
   * and the dim ran at 15 fps.
   */
  /* Built on the first pixel that needs them: a tile-wide scrim on aligned
   * rows goes all through the vector path and never reads them. */
  uint16_t lr[32], lg[64], lb[32];
  bool lut = false;
#if SCRIM_PIE
  /* Eight at a time where a row is 16-byte aligned, the table at its ends
   * (scrim_pie()). Measured on the panel (#248): the dim's 25 ms of drawing
   * a frame was 19 ms of this loop by table. */
  uint16_t cst[48] __attribute__((aligned(16)));
  const bool vec = s_scrim_pie && k >= 0 && k <= 256 && w >= 16;
  if (vec) scrim_pie_cst(cst, tint, k);
#endif
  for (int r = 0; r < h; r++) {
    uint16_t *row = cv_ptr(t, x, y + r);
    int c = 0, end = w;
#if SCRIM_PIE
    if (vec) {
      while (c < w && ((uintptr_t)(row + c) & 15u) != 0) c++;
      const int n8 = (w - c) / 8;
      end = c;
      if (n8 > 0) scrim_pie(row + c, n8, cst);
      if (end > 0 && !lut) lut = scrim_lut(lr, lg, lb, tint, k);
      for (int i = 0; i < end; i++) {
        const uint16_t p = row[i];
        row[i] = (uint16_t)(lr[p >> 11] | lg[(p >> 5) & 0x3F] | lb[p & 0x1F]);
      }
      c += n8 * 8;
      end = w;
    }
#endif
    if (c < end && !lut) lut = scrim_lut(lr, lg, lb, tint, k);
    for (; c < end; c++) {
      const uint16_t p = row[c];
      row[c] = (uint16_t)(lr[p >> 11] | lg[(p >> 5) & 0x3F] | lb[p & 0x1F]);
    }
  }
}

/**
 * The focus ring: a rounded outline, inset inside the control it belongs to.
 *
 * It was a rectangle drawn on alternating pixels - the Windows 98 keyboard
 * focus mark, and the last piece of that grammar left in the file. A dotted
 * rectangle around a rounded card is two shapes disagreeing about what the
 * control is, and on a 480 px panel at arm's length the dots read as an
 * artefact rather than as a state.
 *
 * Two pixels, rounded to the product's corner, in whichever ink reads against
 * what it is drawn on - half the focusable things here are dark type on a warm
 * plate and half are light type on a dark one.
 */
/*
 * Whether anything on this body can move the focus.
 *
 * Nothing can. The shutter fires, and the touch panel acts on what it lands
 * on; there is no direction key, because BTN_FN has no pin until the I2C
 * expander ECN-0003 deferred arrives. A ring that marks a position no input
 * can move is not a focus indicator - it is a decoration that looks like a
 * selection, and on a list it says "this one" about a row the user has no
 * reason to think is special. It was showing on the last row anyone touched.
 *
 * The ring, the focus array and every call site stay exactly as they are, so
 * the day that pin exists this is one line. Drawing it before then is not.
 */
#if defined(BOARD_BTN_FN) && BOARD_BTN_FN != BOARD_BTN_NONE
#define UI_FOCUS_VISIBLE 1
#else
#define UI_FOCUS_VISIBLE 0
#endif

static void focus_ring(int x, int y, int w, int h, int r, uint16_t ink) {
  /* Before recording: an op that draws nothing still cost a fetch per tile. */
  if (!UI_FOCUS_VISIBLE) return;
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_FOCUS, x - 6, y - 6, x + w + 6, y + h + 6);
    if (k) { k->a = x; k->b = y; k->c = w; k->d = h; k->e = r; k->col = ink; }
    return;
  }
  for (int e = 0; e < 2; e++) {
    const int ox = x + e, oy = y + e, ow = w - 2 * e, oh = h - 2 * e;
    const int rr = r - e > 0 ? r - e : 0;
    /* The ring, as the difference between two rounded rectangles: the outline
     * is what one covers and the next one in does not. */
    for (int py = oy; py < oy + oh; py++) {
      for (int px = ox; px < ox + ow; px++) {
        const bool edge = px == ox || px == ox + ow - 1 || py == oy || py == oy + oh - 1;
        if (!edge) continue;
        /* Skip the corner squares the radius has taken off. */
        const int dx = px < ox + rr ? ox + rr - px : (px >= ox + ow - rr ? px - (ox + ow - rr) + 1 : 0);
        const int dy = py < oy + rr ? oy + rr - py : (py >= oy + oh - rr ? py - (oy + oh - rr) + 1 : 0);
        if (dx > 0 && dy > 0) continue;
        px_set(px, py, ink);
      }
    }
    /* And the corners themselves, as arcs. */
    for (int a = 0; a <= 90; a += 3) {
      const float t = (float)a * 3.14159265f / 180.0f;
      const float cx = (float)rr - 0.5f, cy = (float)rr - 0.5f;
      const int ax = (int)(cx - cosf(t) * (float)rr + 0.5f);
      const int ay = (int)(cy - sinf(t) * (float)rr + 0.5f);
      px_set(ox + ax, oy + ay, ink);
      px_set(ox + ow - 1 - ax, oy + ay, ink);
      px_set(ox + ax, oy + oh - 1 - ay, ink);
      px_set(ox + ow - 1 - ax, oy + oh - 1 - ay, ink);
    }
  }
}

/** The standard focus mark: 3 px inside the control, in whichever ink reads. */
static void focus_inset(int x, int y, int w, int h, uint16_t ink) {
  focus_ring(x + 3, y + 3, w - 6, h - 6, UI_R - 3 > 0 ? UI_R - 3 : 0, ink);
}


static void draw_bits(const uint8_t *bits, int w, int h, int stride, int x, int y, int scale,
                      uint16_t ink) {
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_BITS, x, y, x + w * scale, y + h * scale);
    if (k) { k->p = bits; k->a = w; k->b = h; k->c = stride; k->d = x; k->e = y; k->g = scale; k->col = ink; }
    return;
  }
  if (scale < 1) return;
  /* Only the modules that reach the window - the ROLL QR spans about 28
   * tiles - and a run of set modules as one fill. */
  const gfx_target_t *t = TG;
  int r0 = 0, r1 = h, c0 = 0, c1 = w;
  if (t->y0 > y) r0 = (t->y0 - y) / scale;
  if (CV_Y1(t) < y + h * scale) r1 = (CV_Y1(t) - y + scale - 1) / scale;
  if (t->x0 > x) c0 = (t->x0 - x) / scale;
  if (CV_X1(t) < x + w * scale) c1 = (CV_X1(t) - x + scale - 1) / scale;
  for (int row = r0; row < r1; row++) {
    const uint8_t *src = bits + (size_t)row * stride;
    for (int col = c0; col < c1;) {
      if (!(src[col >> 3] & (0x80 >> (col & 7)))) {
        col++;
        continue;
      }
      int end = col + 1;
      while (end < c1 && (src[end >> 3] & (0x80 >> (end & 7)))) end++;
      fill(x + col * scale, y + row * scale, (end - col) * scale, scale, ink);
      col = end;
    }
  }
}
