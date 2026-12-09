/* ui.c, part: blit_rows, blit_half, dl_exec, dl_replay, dl_profile, ui_render. Included by ui.c only. */

/**
 * Rows of a picture into the target, clipped to its window. Every blit of
 * decoded pixels - a gallery tile, the photograph, a quad's quadrant - goes
 * through this so the clipping is written once.
 */
static void blit_rows(const uint16_t *src, int src_stride, int x, int y, int w, int h) {
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_BLIT, x, y, x + w, y + h);
    if (k) { k->p = src; k->a = src_stride; k->b = x; k->c = y; k->d = w; k->e = h; }
    return;
  }
  AUDIT_IMAGE(x, y, w, h);
  const gfx_target_t *t = TG;
  int sx = 0, sy = 0;
  if (x < t->x0) { sx = t->x0 - x; w -= sx; x = t->x0; }
  if (y < t->y0) { sy = t->y0 - y; h -= sy; y = t->y0; }
  if (x + w > CV_X1(t)) w = CV_X1(t) - x;
  if (y + h > CV_Y1(t)) h = CV_Y1(t) - y;
  if (w <= 0 || h <= 0) return;
  for (int r = 0; r < h; r++) {
    memcpy(cv_ptr(t, x, y + r), src + (size_t)(sy + r) * (size_t)src_stride + sx,
           (size_t)w * sizeof(uint16_t));
  }
}

/*
 * A picture at half its size into the target: each pixel the mean of a 2 x 2
 * block of `src`, so a 252 x 189 gallery tile lands as 126 x 94 without the
 * stair-steps every other pixel would leave. `w` x `h` is the size drawn;
 * `src` holds at least 2w x 2h at `src_stride`. Integer only: the four are
 * summed with each channel spread apart in one word, two bits of headroom
 * per channel, then rounded and folded back.
 */
static void blit_half(const uint16_t *src, int src_stride, int x, int y, int w, int h) {
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_HALF, x, y, x + w, y + h);
    if (k) { k->p = src; k->a = src_stride; k->b = x; k->c = y; k->d = w; k->e = h; }
    return;
  }
  AUDIT_IMAGE(x, y, w, h);
  const gfx_target_t *t = TG;
  int sx = 0, sy = 0;
  if (x < t->x0) { sx = t->x0 - x; w -= sx; x = t->x0; }
  if (y < t->y0) { sy = t->y0 - y; h -= sy; y = t->y0; }
  if (x + w > CV_X1(t)) w = CV_X1(t) - x;
  if (y + h > CV_Y1(t)) h = CV_Y1(t) - y;
  if (w <= 0 || h <= 0) return;
  for (int r = 0; r < h; r++) {
    const uint16_t *s0 = src + (size_t)(2 * (sy + r)) * (size_t)src_stride + 2 * sx;
    const uint16_t *s1 = s0 + src_stride;
    uint16_t *dst = cv_ptr(t, x, y + r);
    for (int c = 0; c < w; c++) {
      uint32_t sum = 0x00401002u; /* +2 in each channel: round to nearest */
      sum += ((uint32_t)s0[2 * c] | ((uint32_t)s0[2 * c] << 16)) & 0x07E0F81Fu;
      sum += ((uint32_t)s0[2 * c + 1] | ((uint32_t)s0[2 * c + 1] << 16)) & 0x07E0F81Fu;
      sum += ((uint32_t)s1[2 * c] | ((uint32_t)s1[2 * c] << 16)) & 0x07E0F81Fu;
      sum += ((uint32_t)s1[2 * c + 1] | ((uint32_t)s1[2 * c + 1] << 16)) & 0x07E0F81Fu;
      sum = (sum >> 2) & 0x07E0F81Fu;
      dst[c] = (uint16_t)(sum | (sum >> 16));
    }
  }
}

/* One recorded command, drawn for real through whatever the target is now. */
static void dl_exec(const dl_cmd_t *c) {
  switch (c->op) {
    case DL_FILL: fill(c->a, c->b, c->c, c->d, c->col); break;
    case DL_SCRIM: scrim(c->a, c->b, c->c, c->d, c->col, c->e); break;
    case DL_TEXT:
      s_text_scale = c->e > 1 ? c->e : 1;
      text((const ui_font_t *)c->p, c->a, c->b, s_dl.str + c->g, c->col);
      s_text_scale = 1;
      break;
    case DL_SHBLIT: sh_blit((const uint16_t *)c->p, c->a, c->b); break;
    case DL_SHBLIT1: sh_blit_one((const uint16_t *)c->p, c->a, c->b, c->c != 0); break;
    case DL_BLIT: blit_rows((const uint16_t *)c->p, c->a, c->b, c->c, c->d, c->e); break;
    case DL_BITS: draw_bits((const uint8_t *)c->p, c->a, c->b, c->c, c->d, c->e, c->g, c->col); break;
    case DL_FOCUS: focus_ring(c->a, c->b, c->c, c->d, c->e, c->col); break;
    case DL_MASK: mask_blit((const uint8_t *)c->p, c->a, c->b, c->c, c->d, c->e, c->col); break;
    case DL_HALF: blit_half((const uint16_t *)c->p, c->a, c->b, c->c, c->d, c->e); break;
    default: break;
  }
}

/**
 * The tile pass's drawing function: every command whose box touches the
 * target, in order, through a view that puts the command's shift and clip
 * back the way they were when it was recorded.
 */
static void dl_replay(void *ctx) {
  (void)ctx;
  s_dl.play = true;
  const gfx_target_t *t = gfx_target();
  const int tx0 = t->x0, ty0 = t->y0, tx1 = CV_X1(t), ty1 = CV_Y1(t);
  /*
   * Nothing under the last thing that covers the whole tile is visible, so
   * the replay starts there. The ground every screen opens with, and the
   * ground under every card and well, used to be painted and painted over
   * in every tile: on the panel the fills were 6 ms of a 10 ms GALLERY frame.
   */
  /* Searched among the big opaque commands only (dl_push), newest first. A
   * cover missed is only drawing that gets drawn over. */
  int start = 0;
  const int nc = s_dl.cover_n < DL_COVER_N ? s_dl.cover_n : DL_COVER_N;
  for (int j = 0; j < nc; j++) {
    const int i = s_dl.cover[(s_dl.cover_n - 1 - j) % DL_COVER_N];
    const dl_bb_t *b = &s_dl.bb[i];
    if (i == 0 || b->x0 > tx0 || b->y0 > ty0 || b->x1 < tx1 || b->y1 < ty1) continue;
    start = i;
    break;
  }
  for (int i = start; i < s_dl.n; i++) {
    const dl_bb_t *bb = &s_dl.bb[i];
    if (bb->x1 <= tx0 || bb->x0 >= tx1 || bb->y1 <= ty0 || bb->y0 >= ty1) continue;
    const dl_cmd_t *c = &s_dl.cmd[i];
#if UI_DRAW_PROFILE
    const int64_t p0 = s_dl.prof ? esp_timer_get_time() : 0;
#endif
    if (c->sx == 0 && c->sy == 0 && c->cx0 <= tx0 && c->cy0 <= ty0 && c->cx1 >= tx1 &&
        c->cy1 >= ty1) {
      dl_exec(c);
#if UI_DRAW_PROFILE
      if (s_dl.prof) { s_dl.prof_us[c->op] += (uint32_t)(esp_timer_get_time() - p0); s_dl.prof_n[c->op]++; }
#endif
      continue;
    }
    const int x0 = c->cx0 > tx0 ? c->cx0 : tx0, y0 = c->cy0 > ty0 ? c->cy0 : ty0;
    const int x1 = c->cx1 < tx1 ? c->cx1 : tx1, y1 = c->cy1 < ty1 ? c->cy1 : ty1;
    if (x0 >= x1 || y0 >= y1) continue;
    const gfx_target_t view = {cv_ptr(t, x0, y0), x0 - c->sx, y0 - c->sy, x1 - x0, y1 - y0,
                               t->stride};
    gfx_target_view(&view);
    dl_exec(c);
    gfx_target_view(NULL);
#if UI_DRAW_PROFILE
    if (s_dl.prof) { s_dl.prof_us[c->op] += (uint32_t)(esp_timer_get_time() - p0); s_dl.prof_n[c->op]++; }
#endif
  }
  s_dl.play = false;
}

/*
 * Bench: replay `draw` once through the tiles with every op type timed, and
 * put the totals in the ring. Build with -DUI_DRAW_PROFILE=1 to have boot log
 * the menu, GALLERY, LOOK and an open frame this way; it is how the
 * per-tile occlusion was found (#177).
 */
#if UI_DRAW_PROFILE
static void dl_profile(const char *what, gfx_draw_fn draw, void *ctx) {
  /* In enum order. Unsized, so the assert below can see a name added or
   * dropped: a stale "odd" sat between "text" and "field" here and every op
   * after it printed under its neighbour's name. */
  static const char *const OP[] = {"fill", "scrim", "text", "shblit", "shblit1",
                                   "blit", "bits", "focus", "mask", "half"};
  _Static_assert(sizeof OP / sizeof OP[0] == DL_OPS, "one name per display-list op, in enum order");
  dl_begin();
  draw(ctx);
  if (!dl_end()) return;
  memset(s_dl.prof_us, 0, sizeof s_dl.prof_us);
  memset(s_dl.prof_n, 0, sizeof s_dl.prof_n);
  s_dl.prof = true;
  const uint32_t total = gfx_measure_draw_us(dl_replay, NULL);
  s_dl.prof = false;
  char line[200];
  int n = snprintf(line, sizeof line, "%s %lu.%lu ms:", what, (unsigned long)(total / 1000), (unsigned long)(total / 100 % 10));
  for (int i = 0; i < DL_OPS && n < (int)sizeof line; i++) {
    if (s_dl.prof_n[i] == 0) continue;
    n += snprintf(line + n, sizeof line - (size_t)n, " %s %lu.%lu/%lu", OP[i], (unsigned long)(s_dl.prof_us[i] / 1000), (unsigned long)(s_dl.prof_us[i] / 100 % 10), (unsigned long)s_dl.prof_n[i]);
  }
  klog("P4", "%s", line);
}
#endif

/**
 * A frame to the panel: recorded once, replayed per tile. Falls back to
 * drawing the frame directly into every tile when the list overflows.
 */
static void ui_render(gfx_draw_fn draw, void *ctx) {
  const bool was = s_in_render;
  s_in_render = true;
  const int64_t rec0 = esp_timer_get_time();
  dl_begin();
  draw(ctx);
  const bool listed = dl_end();
  s_record_us += (uint64_t)(esp_timer_get_time() - rec0);
  if (listed) {
    gfx_render(dl_replay, NULL);
  } else {
    static uint32_t warned;
    if (warned++ == 0) klog("P4", "display list full at %d commands; frame drawn direct", s_dl.n);
    gfx_render(draw, ctx);
  }
  s_in_render = was;
}
