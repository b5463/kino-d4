/* ui.c, part: SHOOT statics and layout, finder views, sh_blit, the finder measurement task, draw_finder_one. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Viewfinder                                                          */
/* ------------------------------------------------------------------ */

/* What you can touch on this screen: the way out, the three decisions on the
 * status bar, which open LOOK, the self-timer's panel at the bar's hand end,
 * and on a pane with no picture its RESTART THE CAMERAS button, SH_IT_PANE0 +
 * the pane. */
#define SH_IT_BACK 0
#define SH_IT_LOOK 1
#define SH_IT_TIMER 2
#define SH_IT_PANE0 3
/* The panes whose button the last draw put up, one bit each. Set by the draw
 * and read by the hit test, the same rule as s_sh_set_x0. */
static uint8_t s_sh_dead;
/* The panes the last draw put a picture on, one bit each: where a tap
 * before the first photograph is told to use the shutter (#247). */
static uint8_t s_sh_live;
/* A photograph between the press and the card, queued shot included. */
static bool capture_in_flight(void);
/* The self-timer is counting. */
static bool timer_counting(void);
/* What the card pill says over the finder, or NULL when it is not up. */
static const char *sh_card_pill(const storage_status_t *sd);
/* That button: the one control style at the thumb floor, wide enough for its
 * words with the control's margins. */
#define SH_DEAD_BTN_W 248
#define SH_DEAD_BTN_H 52
/* Where the decisions group sits on the bar, set by the draw and read by the
 * hit test - the same rule as s_list_top. The timer panel is everything from
 * the group's hand-side end to the hand's edge. */
static int s_sh_set_x0, s_sh_set_x1;
/*
 * The self-timer setting, TIMER OFF or TIMER 10 S on the bar. Session state
 * only: off at boot and at the sleep, never written to config, so the next
 * person to pick the camera up does not get one that waits ten seconds. It
 * stays on across the review after a shot, so a group can take several in a
 * row.
 */
static bool s_timer_on;
/* LOOK opened from the finder goes back to the finder, not to the menu: the
 * hand that changed the flash is still holding the camera up. */
static bool s_look_from_shoot;
/* STATUS opened from the header chip goes back to the screen the chip was
 * on, SCR_COUNT for none: opened from its SETTINGS row it goes to SETTINGS.
 * Set by activate(), cleared by go() when STATUS is left and by the sleep. */
static screen_t s_status_from = SCR_COUNT;
/*
 * The review after a shot (first_review_open) is PHOTO opened from the
 * finder, not from GALLERY, and it goes back where it came from: BACK and a
 * confirmed DELETE end on SHOOT. Set by first_review_open() and by nothing
 * else; cleared by go() when PHOTO is left. PHOTO opened from a gallery tile
 * never has it.
 *
 * s_first_review_us is when the review opened, 0 once a finger has touched
 * it or it has gone; s_review_span_us is how long it stays, 0 for HOLD.
 * While both are set the review is still the camera's, not the person's,
 * and the shutter on it takes the next photograph (handle_button).
 */
static bool s_review_from_shot;
static int64_t s_first_review_us;
static int64_t s_review_span_us;

/*
 * The two markings, and the only two.
 *
 * The way out is a system button, not a glyph on a fade. What was here was a
 * 92x34 per-pixel darkening ramp with a chevron and the word MENU laid into
 * the corner: no margin, no plate, no bevel, and a press that changed the ink
 * and nothing else. It was the last hand-rolled chrome in this file. A plate
 * does everything the ramp was for - it is opaque, so the type on it is legible
 * over any room - and it costs 116 x 44 fills instead of 3128 unpack-mix-pack
 * round trips a frame.
 *
 * The facts go in a status bar at the foot of the picture, which is the menu's
 * status bar in the same tones at the same 34 px: one band, panels sized to
 * their contents with one elastic panel, 2 px of face grey between them. The
 * screen used to say nothing at all about how it was going to shoot - not the
 * mode, not the flash, not the look, not how many cameras were answering - so
 * every one of those decisions was made on another screen and then taken on
 * trust while framing.
 *
 * Bottom rather than top: it is where a status bar goes, it is where the
 * capture banner already lands (the banner is 40 px and covers this exactly,
 * so a capture replaces the strip rather than stacking on it), and a bar under
 * the picture cuts the two bottom panes rather than the two the horizon
 * usually sits in.
 *
 * 34 px of 480 is 7% of the picture. Everything else is room.
 */
/*
 * The way out, at the header's own button origin.
 *
 * It used to be a 116x44 plate at 10,10 while every other screen put its back
 * button at hd_btn_x(), HD_BTN_Y as a 44 px square - so the one control that is
 * on every screen was in a different place and a different shape on this one,
 * which is the loudest way an interface says it was assembled rather than
 * designed. Origin and height now come from the header's constants; only the
 * width differs, because this button carries the word as well as the mark and
 * the viewfinder is the one screen with nothing else to say what it does.
 */
#define SH_BACK_Y HD_BTN_Y
#define SH_BACK_W 116
#define SH_BACK_H HD_BTN
static int sh_back_x(void) { return from_hand(PAGE_M, SH_BACK_W); }
#define SH_BAR_H 34    /* the status bar along the finder's foot */
#define SH_BAR_Y (UI_H - SH_BAR_H)
#define SH_PN_Y (SH_BAR_Y + 3)
#define SH_PN_H (SH_BAR_H - 6)
#define SH_PN_GAP 2    /* the face grey a Win98 status bar divides panels with */
/* The decisions group is pressed as one control, and its target is taller
 * than the 34 px bar it is drawn in: 52 px up from the panel's foot, the
 * thumb floor (8.5 px/mm). The 18 px above the bar is picture nobody frames
 * with, and the back button is at the top of the screen. */
#define SH_LOOK_HIT_H 52
#define SH_PN_PAD 10   /* text to panel edge, as on the menu's bar */

_Static_assert(SH_BACK_Y + SH_BACK_H < SH_BAR_Y, "the back button runs into the status bar");
_Static_assert(SH_LOOK_HIT_H >= SH_BAR_H && SH_BACK_Y + SH_BACK_H < UI_H - SH_LOOK_HIT_H,
               "the LOOK target covers the bar and stays clear of the back button");

/*
 * How long a pane waits before it says why it is empty.
 *
 * The pump starts on the pass that opens SHOOT, and the first frame is a
 * request over the link, a JPEG, and a decode away - several hundred
 * milliseconds on the camera, a few hundred in the Twin. For that long every
 * pane said NO CAMERA on a body whose four cameras were answering, and then
 * all four snapped to pictures at once: a false reading, then a hard cut.
 * A pane that has never had a frame now holds its ground for this long and
 * lets the picture arrive on black, which is what a camera does when it is
 * switched on. Only a pane that is still empty after the grace says why.
 * STALLED and ERROR are not waited out - those are real, and recent.
 */
#define SH_SETTLE_US (MOTION_SHOOT_SETTLE_MS * 1000)
static int64_t s_shoot_since_us;

/*
 * After RESTART THE CAMERAS the four nodes are switched off and boot again.
 * Their panes stay dark for longer than the settle above and longer than the
 * 3 s strip, and a pane that offered the button again in that time would ask
 * for a second power cycle into a node that is still booting. For this long a
 * pane with no picture says STARTING and carries no button, and the STATUS
 * row answers with a toast instead of cycling the bank.
 *
 * 7 s is a guess, not a measurement. Time a node on the bench from the bank
 * cycle to its first finder frame and set this to that plus a second.
 */
#define CAM_RESTART_GRACE_MS 7000
static int64_t s_cams_boot_us; /* the last restart, from either entry point; 0 for none */
static bool cams_starting(void) {
  return s_cams_boot_us != 0 &&
         esp_timer_get_time() - s_cams_boot_us < (int64_t)CAM_RESTART_GRACE_MS * 1000;
}

/*
 * The finder's view (0.4.73), shoot.finder.
 *
 * ONE is the aiming lens the width of the glass, with the window the next
 * photograph will be pinned on drawn over it and a word for the depth; the
 * four panes were four pictures to frame with and none of them said what
 * the wigglegram would hold still. FOUR is those panes. LIVE is the debug
 * view: the four lenses played as the photograph screen would play them,
 * corrected by the live measurement, with the numbers - the camera finding
 * and correcting the wiggle, watched in real time. The VIEW button beside
 * MENU, in the hand's corner, swaps ONE and FOUR; LIVE is reached only
 * through the config, and VIEW leaves it. The config keeps the choice.
 */
typedef enum { FINDER_ONE = 0, FINDER_FOUR, FINDER_LIVE } finder_view_t;
static const char *const FINDER_WORDS[3] = {"one", "four", "live"};
/* What the VIEW button says, by the view a tap goes to: the action, not the
 * view that is up. The glass already shows which one is up. Two words: LIVE
 * is the bench view, set over KDP (shoot.finder=live) and never by a tap. */
static const char *const FINDER_NAMES[2] = {"SHOW 1", "SHOW 4"};
static finder_view_t finder_view(void) {
  const char *const v = config_str("shoot.finder", "one");
  for (int i = 0; i < 3; i++) {
    if (strcmp(v, FINDER_WORDS[i]) == 0) return (finder_view_t)i;
  }
  return FINDER_ONE;
}
/* Where a tap on VIEW goes: 1 LENS and 4 LENSES swap, and LIVE leaves for
 * 1 LENS, the view it is a variant of. */
static finder_view_t finder_next(finder_view_t fv) { return fv == FINDER_ONE ? FINDER_FOUR : FINDER_ONE; }
/* The aiming lens, which the one view shows and every measurement is
 * against; defined with the photograph screen's measurement below. */
static int match_ref(void);
#define SH_IT_VIEW 8
#define SH_VIEW_W 128
#define SH_VIEW_Y SH_BACK_Y
#define SH_VIEW_H SH_BACK_H
/* The hand's corner, inward of MENU: it sat at the far top corner, 650 px
 * from the thumb that presses it. */
static int sh_view_x(void) { return from_hand(PAGE_M + SH_BACK_W + PAIR_GAP, SH_VIEW_W); }
/* The top band the two buttons leave, from the far margin to GRID short of
 * VIEW. The card pill, the hints and the live view's numbers are centred in
 * it. */
/* ATTACHED LIGHT (shoot.attachedLight): a light on the body's top wall can
 * sit over the shutter key, so the finder carries a SHOOT button of its own.
 * A square the width of MENU, under it on the hand's edge, centred in the
 * picture above the bar, where the thumb rests. It fires fire_shutter(), the
 * key's own path: the timer, the refusals, the sounds and the queue behind a
 * save are the key's. s_sh_fire is what the draw read, and the hit test
 * reads it back, so a setting written between the two moves nothing. */
#define SH_IT_FIRE 9
#define SH_FIRE_W SH_BACK_W
#define SH_FIRE_H SH_BACK_W
#define SH_FIRE_Y ((SH_BAR_Y - SH_FIRE_H) / 2)
static bool s_sh_fire;
static int sh_fire_x(void) { return from_hand(PAGE_M, SH_FIRE_W); }
static void sh_top_band(int *lo, int *hi) {
  const int vx = sh_view_x();
  *lo = s_right_hand ? PAGE_M : vx + SH_VIEW_W + GRID;
  *hi = s_right_hand ? vx - GRID : UI_W - PAGE_M;
}

static void sh_pane_rect(int cam, int *x, int *y) {
  *x = (cam % 2) * SH_PANE_W;
  *y = (cam / 2) * SH_PANE_H;
}
/* The pane under logical (x, y): sh_pane_rect() read backwards. In the one
 * view the whole picture is the aiming lens's. */
static int sh_pane_at(int x, int y) {
  if (finder_view() != FINDER_FOUR) return match_ref();
  return (y >= SH_PANE_H ? 2 : 0) + (x >= SH_PANE_W ? 1 : 0);
}

/* A dead pane's two pieces, centred in the part of the pane the status bar
 * leaves: the bottom two lose SH_BAR_H to it. One function for the draw and
 * the hit test, so the button is pressed where it is drawn. `ly` is the
 * caption's top, `bx`/`by` the button's corner. */
#define SH_DEAD_H (K_TYPE_CAPTION->line_h + GRID + SH_DEAD_BTN_H)
static void sh_dead_layout(int cam, int *ly, int *bx, int *by) {
  int px = 0, py = 0, pw = UI_W, vis_h = SH_BAR_Y;
  if (finder_view() == FINDER_FOUR) {
    sh_pane_rect(cam, &px, &py);
    pw = SH_PANE_W;
    vis_h = py + SH_PANE_H > SH_BAR_Y ? SH_BAR_Y - py : SH_PANE_H;
  }
  *ly = py + (vis_h - SH_DEAD_H) / 2;
  *bx = px + (pw - SH_DEAD_BTN_W) / 2;
  *by = *ly + K_TYPE_CAPTION->line_h + GRID;
}

/* Scaled to fill and cropped, rather than fitted and bordered.
 *
 * The source row and column for every destination pixel are fixed by four
 * compile-time constants, so they are worked out once into a pair of tables
 * instead of a multiply and a divide per pixel. Four panes of 400x240 is
 * 384 000 pixels a frame, and the finder redraws several times a second.
 * The tables are 1280 bytes together and the arithmetic is unchanged, so the
 * output is the same pixels as before, one for one. */
static uint16_t s_sh_xmap[SH_PANE_W];
static uint16_t s_sh_ymap[SH_PANE_H];
static bool s_sh_map_built;

static void sh_build_maps(void) {
  const int span = VF_H - 2 * SH_CROP;
  for (int y = 0; y < SH_PANE_H; y++) s_sh_ymap[y] = (uint16_t)(SH_CROP + y * span / SH_PANE_H);
  for (int x = 0; x < SH_PANE_W; x++) s_sh_xmap[x] = (uint16_t)(x * VF_W / SH_PANE_W);
  s_sh_map_built = true;
}

static void sh_blit(const uint16_t *tile, int px, int py) {
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_SHBLIT, px, py, px + SH_PANE_W, py + SH_PANE_H);
    if (k) { k->p = tile; k->a = px; k->b = py; }
    return;
  }
  if (!s_sh_map_built) sh_build_maps();
  AUDIT_IMAGE(px, py, SH_PANE_W, SH_PANE_H);
  const gfx_target_t *t = TG;
  int y0 = py < t->y0 ? t->y0 - py : 0, y1 = SH_PANE_H;
  if (py + y1 > CV_Y1(t)) y1 = CV_Y1(t) - py;
  int x0 = px < t->x0 ? t->x0 - px : 0, x1 = SH_PANE_W;
  if (px + x1 > CV_X1(t)) x1 = CV_X1(t) - px;
  if (y0 >= y1 || x0 >= x1) return;
  for (int y = y0; y < y1; y++) {
    const uint16_t *src = tile + (size_t)s_sh_ymap[y] * VF_W;
    uint16_t *dst = cv_ptr(t, px + x0, py + y);
    for (int x = x0; x < x1; x++) dst[x - x0] = src[s_sh_xmap[x]];
  }
}

/*
 * The one view: the tile at twice its size, the width of the glass, cropped
 * to the rows above the bar - 8 tile rows off the top and the bottom - by
 * the same kind of tables as the panes. `dx`, `dy` shift the source by a
 * correction in tile pixels (the live view); what the shift takes off the
 * tile is ground, which is what the photograph screen's crop does too.
 *
 * Each glass pixel is a blend of the four tile pixels round it, weights in
 * 32nds from the same tables. The preview is a 3 KB JPEG, so a plain
 * surface arrives as flat 8x8 blocks and at 2.5 times they are 20 px
 * squares. The blend takes the hard edge off them and no more; the finer
 * picture comes from the node (viewfinder_focus). Measured on the body:
 * the finder holds 20 fps on every lens with it. The four-pane view is 1.25 times
 * and keeps its copy.
 */
#define SH_ONE_H SH_BAR_Y
#define SH_ONE_CROP_Y ((UI_H - SH_ONE_H) / 2) /* glass rows the crop hides above the view */
static uint16_t s_sh1_xmap[UI_W];
static uint16_t s_sh1_ymap[SH_ONE_H];
static uint8_t s_sh1_xw[UI_W]; /* 0..31: how far toward the next column */
static uint8_t s_sh1_yw[SH_ONE_H];
static bool s_sh1_map_built;
#define SH1_SPREAD(p) ((((uint32_t)(p)) | ((uint32_t)(p) << 16)) & 0x07E0F81Fu)

static void sh_build_one_maps(void) {
  for (int y = 0; y < SH_ONE_H; y++) {
    const int f = (y + SH_ONE_CROP_Y) * VF_H * 32 / UI_H;
    s_sh1_ymap[y] = (uint16_t)(f >> 5);
    s_sh1_yw[y] = (uint8_t)(f & 31);
  }
  for (int x = 0; x < UI_W; x++) {
    const int f = x * VF_W * 32 / UI_W;
    s_sh1_xmap[x] = (uint16_t)(f >> 5);
    s_sh1_xw[x] = (uint8_t)(f & 31);
  }
  s_sh1_map_built = true;
}

static void sh_blit_one(const uint16_t *tile, int dx, int dy, bool hi) {
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_SHBLIT1, 0, 0, UI_W, SH_ONE_H);
    if (k) { k->p = tile; k->a = dx; k->b = dy; k->c = hi; }
    return;
  }
  if (!s_sh1_map_built) sh_build_one_maps();
  AUDIT_IMAGE(0, 0, UI_W, SH_ONE_H);
  /* `hi`: the source is the focused lens's VF_HI frame, twice the tile each
   * way, so every table entry is doubled and the shift with it. */
  const int sw = hi ? VF_HI_W : VF_W, sh = hi ? VF_HI_H : VF_H, mul = hi ? 2 : 1;
  const gfx_target_t *t = TG;
  int y0 = t->y0 > 0 ? t->y0 : 0, y1 = SH_ONE_H;
  if (y1 > CV_Y1(t)) y1 = CV_Y1(t);
  int x0 = t->x0 > 0 ? t->x0 : 0, x1 = UI_W;
  if (x1 > CV_X1(t)) x1 = CV_X1(t);
  if (y0 >= y1 || x0 >= x1) return;
  for (int y = y0; y < y1; y++) {
    uint16_t *dst = cv_ptr(t, x0, y);
    const int fy = (((int)s_sh1_ymap[y] << 5) | s_sh1_yw[y]) * mul;
    const int sy = (fy >> 5) + dy * mul;
    if (sy < 0 || sy >= sh) {
      for (int x = x0; x < x1; x++) dst[x - x0] = K_GROUND;
      continue;
    }
    const uint16_t *r0 = tile + (size_t)sy * sw;
    const uint16_t *r1 = sy + 1 < sh ? r0 + sw : r0;
    const uint32_t wy = (uint32_t)(fy & 31);
    for (int x = x0; x < x1; x++) {
      const int fx = (((int)s_sh1_xmap[x] << 5) | s_sh1_xw[x]) * mul;
      const int sx = (fx >> 5) + dx * mul;
      if (sx < 0 || sx >= sw) {
        dst[x - x0] = K_GROUND;
        continue;
      }
      const int sn = sx + 1 < sw ? sx + 1 : sx;
      const uint32_t wx = (uint32_t)(fx & 31);
      uint32_t a = ((SH1_SPREAD(r0[sx]) * (32 - wx) + SH1_SPREAD(r0[sn]) * wx) >> 5) & 0x07E0F81Fu;
      if (wy) {
        const uint32_t b =
            ((SH1_SPREAD(r1[sx]) * (32 - wx) + SH1_SPREAD(r1[sn]) * wx) >> 5) & 0x07E0F81Fu;
        a = ((a * (32 - wy) + b * wy) >> 5) & 0x07E0F81Fu;
      }
      dst[x - x0] = (uint16_t)(a | (a >> 16));
    }
  }
}

/*
 * The finder's measurement (0.4.73).
 *
 * What the one view and the live view draw on the picture: the window the
 * next photograph will be pinned on (a face on the aiming lens, else the
 * middle) and how much depth there is between it and the far plane. The
 * tiles the nodes send the finder are 320x240, the working size of the
 * photograph's measurement, so this is calib_measure's search run on live
 * pictures: the aiming lens against its neighbour on the pin's window and
 * on the top band of the frame, and for the live view against every lens.
 *
 * Depth is the difference between the two moves, in tile pixels for one
 * lens pitch. The limits are this body's own photographs: 50 captures from
 * one D4 V1, 2026-12-30 and 31, replayed at the tile's size. A portrait at
 * arm's length to 1.5 m measures 4 to 12 px, people across a room 0 to 2.
 * The limits before (6 and 29, off reels of another camera with a wider
 * pitch) called 35 of the 50 flat. The mount's own offset is in both moves
 * and cancels.
 *
 * On its own task, a pass every FM_PERIOD_MS at the lowest priority, so
 * the finder's loop and the link never wait on a face search, and never
 * while a photograph is in flight. The task fills s_fm_next and raises
 * `done`; the UI task copies it into s_fm, the only one the draws read.
 */
#define FM_PERIOD_MS 500
#define FM_RANGE 40  /* how far a lens may be out on the tile, px: 12 % of the width */
#define FM_COARSE 4
#define FM_FLAT_PX 3  /* under this a lens, the scene is flat: 0.9 % of the width */
#define FM_MUCH_PX 24 /* over this a lens, too close: 7.5 % of the width */
/* A region's match counts as the far plane only when it stands out this much
 * and sits on the pin's row: two lenses side by side move a thing sideways,
 * so a match that also went up or down is a wrong one. Both false TOO CLOSE
 * in the 50 captures were matches at 0.28 and 0.31. */
#define FM_FAR_CONF 0.35
#define FM_FAR_DY 3.0
#define FM_STALE_US 2000000
typedef struct {
  bool valid;
  int64_t at_us;
  uint32_t took_ms;
  int ref;
  int win[4];
  bool face;
  uint8_t have;           /* bit i: lens i measured against the aiming lens */
  int off_x[4], off_y[4]; /* the correction per lens, tile px */
  bool depth_ok;
  float near_dx, far_dx;  /* the pin's plane and the far plane, px for one pitch */
  float conf;             /* the pin window's match, 0..1 */
} fm_t;
static fm_t s_fm, s_fm_next;
static volatile bool s_fm_busy, s_fm_done;
/* The measuring task, parked when it has finished: finder_measure_poll()
 * deletes it. See calib_task() for why it does not delete itself: a task
 * made by xTaskCreateWithCaps() that ends in vTaskDelete(NULL) leaves its
 * TCB in internal RAM and its stack in PSRAM, and this one runs twice a
 * second. That was 0.3 KB of internal RAM a second in the one view and the
 * live view until the card driver had none left (0.4.73 bench). */
static TaskHandle_t s_fm_task;
static bool s_fm_all; /* every lens, for the live view */
static uint8_t *s_fm_luma[4];
static void *s_fm_scratch;

static int fm_round(double v) { return (int)(v >= 0 ? v + 0.5 : v - 0.5); }

static void finder_task(void *arg) {
  (void)arg;
  fm_t *m = &s_fm_next;
  const int64_t t0 = esp_timer_get_time();
  memset(m, 0, sizeof *m);
  m->ref = match_ref();
  const int rc = m->ref & 3;
  bool have[4] = {false, false, false, false};
  for (int i = 0; i < 4; i++) {
    const uint16_t *tile = viewfinder_tile(i);
    if (tile == NULL) continue;
    if (s_fm_luma[i] == NULL) s_fm_luma[i] = cal_alloc((size_t)VF_W * VF_H);
    if (s_fm_luma[i] == NULL) continue;
    cal_luma(tile, s_fm_luma[i], (size_t)VF_W * VF_H);
    have[i] = true;
  }
  if (have[rc]) {
    pure_match_params_t p = {CAL_MARGIN_X, CAL_MARGIN_Y, VF_W - CAL_MARGIN_X, VF_H - CAL_MARGIN_Y,
                             CAL_STEP, FM_RANGE, FM_COARSE, 0, 0};
    const faces_cascade_t *fc = faces_cascade();
    if (fc != NULL && s_fm_scratch == NULL) s_fm_scratch = cal_alloc(faces_scratch_bytes(CAL_FACE_DETS));
    if (fc != NULL && s_fm_scratch != NULL) {
      faces_params_t fp = faces_params_default();
      fp.min_score = CAL_FACE_MIN_SCORE;
      faces_face_t found[CAL_FACES_MAX];
      const int n = faces_find(s_fm_luma[rc], VF_W, VF_H, fc, &fp, s_fm_scratch,
                               faces_scratch_bytes(CAL_FACE_DETS), found, CAL_FACES_MAX);
      int x0, y0, x1, y1;
      if (n > 0 && faces_window(found, n, VF_W, VF_H, 0.6f, 0.4f, &x0, &y0, &x1, &y1)) {
        p.x0 = x0;
        p.y0 = y0;
        p.x1 = x1;
        p.y1 = y1;
        m->face = true;
      }
    }
    m->win[0] = p.x0;
    m->win[1] = p.y0;
    m->win[2] = p.x1;
    m->win[3] = p.y1;
    /* The body's calibration is the prior: the sweep starts where the mount
     * put each lens, as the photograph's measurement does. */
    pure_cam_offset_t cal[PURE_WIGGLE_FRAMES_MAX];
    const bool have_cal = calib_load(cal);
    const int nb = rc + 1 < 4 ? rc + 1 : rc - 1; /* the neighbour: one pitch away */
    double near_dy = 0;
    for (int i = 0; i < 4; i++) {
      if (i == rc || !have[i] || (!s_fm_all && i != nb)) continue;
      p.guess_dx = have_cal ? cal_guess(cal[i].x - cal[rc].x, (double)PURE_ALIGN_SENSOR_BASE_W / VF_W) : 0;
      p.guess_dy = have_cal ? cal_guess(cal[i].y - cal[rc].y, (double)PURE_ALIGN_SENSOR_BASE_W / VF_W) : 0;
      pure_match_t r;
      if (!pure_match_search(s_fm_luma[rc], s_fm_luma[i], VF_W, VF_H, &p, &r)) continue;
      if (i == nb) {
        m->near_dx = (float)r.dx;
        near_dy = r.dy;
        m->conf = (float)r.conf;
      }
      if (r.conf < CAL_MIN_CONF) continue;
      m->have |= (uint8_t)(1u << i);
      m->off_x[i] = fm_round(-r.dx);
      m->off_y[i] = fm_round(-r.dy);
    }
    if (m->have & (1u << nb)) {
      /* The far plane: the farthest of five regions round the subject, against
       * the neighbour. It was the top band alone, and a head that reaches into
       * it made a close portrait read flat. The neighbour on the right sees a
       * nearer thing further left, so the farthest region is the one with the
       * largest move; for a neighbour on the left, the smallest. */
      static const int FAR_WIN[5][4] = {
          {64, 0, 256, 60},   /* the top band */
          {40, 0, 136, 96},   /* the upper corners */
          {184, 0, 280, 96},
          {24, 72, 104, 192}, /* beside the subject */
          {216, 72, 296, 192},
      };
      _Static_assert(VF_W == 320 && VF_H == 240, "FAR_WIN is in 320x240 tile pixels");
      const double side = nb > rc ? 1.0 : -1.0;
      double far_dx = 0;
      for (int k = 0; k < 5; k++) {
        pure_match_params_t f = p;
        f.x0 = FAR_WIN[k][0];
        f.y0 = FAR_WIN[k][1];
        f.x1 = FAR_WIN[k][2];
        f.y1 = FAR_WIN[k][3];
        f.guess_dx = have_cal ? cal_guess(cal[nb].x - cal[rc].x, (double)PURE_ALIGN_SENSOR_BASE_W / VF_W) : 0;
        f.guess_dy = have_cal ? cal_guess(cal[nb].y - cal[rc].y, (double)PURE_ALIGN_SENSOR_BASE_W / VF_W) : 0;
        pure_match_t r;
        if (!pure_match_search(s_fm_luma[rc], s_fm_luma[nb], VF_W, VF_H, &f, &r)) continue;
        if (r.conf < FM_FAR_CONF || fabs(r.dy - near_dy) > FM_FAR_DY) continue;
        if (!m->depth_ok || side * r.dx > side * far_dx) far_dx = r.dx;
        m->depth_ok = true;
      }
      /* Nothing round the subject is farther than it: no depth, not a
       * negative one. */
      if (m->depth_ok && side * far_dx < side * (double)m->near_dx) far_dx = m->near_dx;
      m->far_dx = (float)far_dx;
    }
    m->valid = true;
  }
  m->at_us = esp_timer_get_time();
  m->took_ms = (uint32_t)((m->at_us - t0) / 1000);
#ifdef ESP_PLATFORM
  taskmon_task_done_sized("finder", 12288); /* before the result: the UI task deletes this task on it */
#endif
  s_fm_done = true;
#ifdef ESP_PLATFORM
  vTaskSuspend(NULL); /* parked; the UI task deletes it and clears busy */
#else
  s_fm_busy = false;
#endif
}

/* One pass of the finder's measurement, from ui_pass(): take a finished
 * one, start the next when it is due. Nothing while a photograph is in
 * flight: the link is the capture's then, and the words can wait. */
static bool capture_in_flight(void);
static void finder_measure_poll(void) {
  if (s_fm_task != NULL && s_fm_done) {
    /* Done is written a few instructions before the park; until the task
     * is suspended its stack is in use, and the next pass looks again. */
    if (eTaskGetState(s_fm_task) != eSuspended) return;
    vTaskDeleteWithCaps(s_fm_task);
    s_fm_task = NULL;
    s_fm_busy = false;
  }
  if (s_fm_done) {
    s_fm_done = false;
    s_fm = s_fm_next;
    if (s_fm.valid) {
      klog_tel("P4", "finder on %s: near %+.1f far %+.1f conf %.2f lenses %d, %lu ms",
               s_fm.face ? "a face" : "the centre", s_fm.near_dx, s_fm.far_dx, s_fm.conf,
               __builtin_popcount(s_fm.have), (unsigned long)s_fm.took_ms);
    }
  }
  const finder_view_t fv = finder_view();
  /* One picture on the glass: that lens sends its finer preview. */
  viewfinder_focus(s_screen == SCR_SHOOT && fv == FINDER_ONE ? match_ref() : -1);
  if (s_screen != SCR_SHOOT || fv == FINDER_FOUR || s_fm_busy || anim_active()) return;
  if (capture_in_flight() || !viewfinder_ready() || viewfinder_tile(match_ref()) == NULL) return;
  const int64_t now = esp_timer_get_time();
  if (s_fm.at_us != 0 && now - s_fm.at_us < (int64_t)FM_PERIOD_MS * 1000) return;
  s_fm_all = fv == FINDER_LIVE;
  s_fm_busy = true;
#ifdef ESP_PLATFORM
  if (xTaskCreateWithCaps(finder_task, "finder", 12288, NULL, 1, &s_fm_task, MALLOC_CAP_SPIRAM) != pdPASS) {
    s_fm_task = NULL;
    s_fm_busy = false;
    s_fm.at_us = now; /* try again a period on */
  }
#else
  finder_task(NULL);
#endif
}

/* A word on the picture, in a panel: the finder's one grammar for text
 * over the view. Centred on `cx`, its top at `y`. */
static void sh_word(int cx, int y, const char *s) {
  const int w = text_w(K_TYPE_CAPTION, s) + 2 * SH_PN_PAD;
  round_rect(cx - w / 2, y, w, SH_PN_H, UI_R, K_FACE);
  text_mid(K_TYPE_CAPTION, cx, y + (SH_PN_H - K_TYPE_CAPTION->line_h) / 2, s, K_INK);
}

/*
 * A pane with no pixels, after its ground: what it says and the fix.
 *
 * No button while the nodes are still booting (a second press would cycle a
 * node mid-boot), nor while the other lenses take a photograph (the cycle
 * cuts all four nodes mid-transfer and that photograph is lost), nor while
 * the self-timer counts (the timed shot would land on four booting nodes).
 * With no button the pane is picture, and a tap on it cancels the count
 * (ui_pass). Otherwise one reason for no link, no recent frame and an error
 * alike - a person cannot tell them apart and the fix is the same - in quiet
 * ink, and under it the fix as a button doing what the STATUS row does. The
 * button is the target, not the pane: a thumb resting on the rest of it
 * presses nothing.
 */
static void sh_dead_pane(int cam, int cx, bool starting, bool in_flight) {
  int ly, bx, by;
  sh_dead_layout(cam, &ly, &bx, &by);
  if (starting) {
    text_mid(K_TYPE_CAPTION, cx, ly + (SH_DEAD_H - K_TYPE_CAPTION->line_h) / 2, "STARTING",
             K_INK_QUIET);
    return;
  }
  if (in_flight || timer_counting()) {
    text_mid(K_TYPE_CAPTION, cx, ly + (SH_DEAD_H - K_TYPE_CAPTION->line_h) / 2, "NO PICTURE",
             K_INK_QUIET);
    return;
  }
  text_mid(K_TYPE_CAPTION, cx, ly, "NO PICTURE", K_INK_QUIET);
  btn_text(bx, by, SH_DEAD_BTN_W, SH_DEAD_BTN_H,
           s_pressed == SH_IT_PANE0 + cam ? CTL_DOWN : CTL_REST, K_GROUND, "RESTART THE CAMERAS",
           ICON_N);
  s_sh_dead |= (uint8_t)(1u << cam);
}

/*
 * The one view and the live view. The aiming lens the width of the glass;
 * in the live view the lens the bounce is on, shifted by its correction, so
 * the pin's window holds still and the rest moves. Over it the window and
 * the depth word; in the live view the numbers too.
 */
static void draw_finder_one(finder_view_t fv, bool starting, bool in_flight) {
  const int rc = match_ref();
  const int64_t now = esp_timer_get_time();
  const bool fresh = s_fm.valid && now - s_fm.at_us < FM_STALE_US;
  int cam = rc, dx = 0, dy = 0;
  if (fv == FINDER_LIVE && fresh) {
    /* The photograph screen's bounce, at the camera's feel. */
    static const uint8_t SEQ[6] = {0, 1, 2, 3, 2, 1};
    const int period = pure_wiggle_period_ms(config_int("wiggle.fps", PURE_WIGGLE_FPS_DEFAULT));
    const int c = SEQ[(now / 1000 / period) % 6];
    if (c == rc || (s_fm.have & (1u << c))) {
      cam = c;
      dx = s_fm.off_x[c];
      dy = s_fm.off_y[c];
    }
  }
  const uint16_t *tile = viewfinder_ready() ? viewfinder_tile(cam) : NULL;
  if (tile == NULL && cam != rc) {
    tile = viewfinder_ready() ? viewfinder_tile(rc) : NULL;
    dx = dy = 0;
  }
  if (tile == NULL) {
    /* No pixels: the same words a pane says, centred on the view. */
    fill(0, 0, UI_W, SH_ONE_H, K_GROUND);
    vf_status_t st = {0};
    if (viewfinder_ready()) viewfinder_status(rc, &st);
    const bool settling = st.state == VF_NO_LINK && now - s_shoot_since_us < SH_SETTLE_US;
    if (!settling) sh_dead_pane(rc, UI_W / 2, starting, in_flight);
    return;
  }
  /* The one view shows the focused lens's own 640x480 when it has one; the
   * live view steps through all four and stays on tiles. */
  const uint16_t *big = fv == FINDER_ONE && cam == rc ? viewfinder_tile_hi(cam) : NULL;
  if (big != NULL) sh_blit_one(big, 0, 0, true);
  else sh_blit_one(tile, dx, dy, false);
  if (!fresh) return;

  /* The pin's window, on the glass: twice the tile, less the crop. Ink
   * between two lines of ground, so it reads on any picture. */
  const int bx0 = s_fm.win[0] * UI_W / VF_W, bx1 = s_fm.win[2] * UI_W / VF_W;
  const int by0 = s_fm.win[1] * UI_H / VF_H - SH_ONE_CROP_Y;
  const int by1 = s_fm.win[3] * UI_H / VF_H - SH_ONE_CROP_Y;
  outline(bx0 - 1, by0 - 1, bx1 - bx0 + 2, by1 - by0 + 2, K_GROUND);
  outline(bx0, by0, bx1 - bx0, by1 - by0, K_INK);
  outline(bx0 + 1, by0 + 1, bx1 - bx0 - 2, by1 - by0 - 2, K_GROUND);

  /* The depth, as what to do about it, under the window; above it when the
   * window runs to the bar. */
  const int wy = by1 + GRID + SH_PN_H + GRID <= SH_ONE_H ? by1 + GRID : by0 - GRID - SH_PN_H;
  if (s_fm.conf < CAL_MIN_CONF) {
    sh_word(UI_W / 2, wy, "NOTHING TO PIN. AIM AT A FACE");
  } else if (s_fm.depth_ok) {
    const float d = fabsf(s_fm.far_dx - s_fm.near_dx);
    if (d < FM_FLAT_PX) sh_word(UI_W / 2, wy, "FLAT. STEP CLOSER");
    else if (d > FM_MUCH_PX) sh_word(UI_W / 2, wy, "TOO CLOSE. STEP BACK");
    else sh_word(UI_W / 2, wy, "GOOD DEPTH");
  }
  if (fv == FINDER_LIVE) {
    /* The numbers, for the bench: the two moves in tile pixels, how many
     * lenses matched, and the pass's time. */
    char line[64];
    snprintf(line, sizeof line, "NEAR %+d  FAR %+d  %d/4  %lu MS", fm_round(s_fm.near_dx),
             fm_round(s_fm.far_dx), __builtin_popcount(s_fm.have) + 1,
             (unsigned long)(s_fm.took_ms % 100000));
    int lo, hi;
    sh_top_band(&lo, &hi);
    sh_word((lo + hi) / 2, GRID, line);
  }
}
