/* ui.c, part: card lock, KDP block, plate, render callbacks, the move driver, cadence and ramp reports. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* The animation driver                                                */
/* ------------------------------------------------------------------ */
/*
 * One frame per UI pass, rather than a loop that runs a move to completion.
 *
 * Every animation here used to be a `for(;;)` that read the clock, drew, and
 * presented until its time was up - which is the obvious way to write it and
 * has two faults that only show up off the bench.
 *
 * The first is the Twin. It runs this same code compiled to WebAssembly, and
 * a pass is ONE blocking call: whatever a pass presents is copied into a ring
 * of 40 frames and played back afterwards. The boot sequence presents about
 * 119 frames. Seventy-nine of them were landing in the same slot, so the
 * splash played its first third and then snapped to its end - which is
 * exactly what it looked like, and no amount of easing was ever going to fix
 * it, because the frames were being computed and thrown away.
 *
 * The second is the camera. A blocking move owns the UI task for its whole
 * duration, so nothing else on that task - the conditions scan, a shutter
 * press, a wake - can be serviced until it ends.
 *
 * So a move is state, and `anim_tick()` advances it by one frame. The loop
 * that owns the clock is the UI loop, which is the one loop that should.
 */
/* Drawn later in the file; the driver only needs to be able to call them. */
static void draw_screen(void);
static void open_frame(int row, float t);
static void go(screen_t s, int ms);

/*
 * The frames, as functions the compositor can call.
 *
 * gfx_render() decides where a frame is drawn - the whole canvas, or a band
 * of it at a time - and calls the drawing back once per place. So every
 * frame this file shows is one of these: a function of the UI's state and
 * its context, drawing the whole logical screen, and nothing after it that
 * draws. `render_screen` is the current screen; the others are the moves and
 * the marks.
 */
static void ui_render(gfx_draw_fn draw, void *ctx);
static void render_start(void *ctx);
static void boot_bench(void);
static void first_start_note(void);

/*
 * True while a frame is being recorded or drawn. A draw may be replayed once
 * per tile, so anything it calls must be pure and must not wait: no camlink
 * channel lock, no card, no NVS. cams_refresh() asserts on this flag, which
 * is how a lock that creeps back into a draw is caught on the first frame
 * instead of as a stutter during a capture. Saved and restored rather than
 * cleared, because ui_render() draws render_screen() and both set it.
 */
static bool s_in_render;

/*
 * The card, taken from this task. Every take in this file goes through here,
 * and the assert is cams_refresh()'s for the card: a card lock or a FatFs call
 * in a draw stalled the record behind the upload worker and the gallery
 * (#248). calib_task() takes the card on its own task and does not use this:
 * s_in_render belongs to the ui task.
 */
static bool ui_card_take(int timeout_ms) {
  assert(!s_in_render && "card lock inside a draw");
  return storage_acquire(STORAGE_USER_UI, timeout_ms);
}

/*
 * The screen over KDP (#246): what kdp_ui.c asks of this task, and where the
 * answers wait. The KDP task writes the asks, this task writes the answers;
 * every field has one writer, so plain loads and stores with acquire and
 * release order carry it, with no lock and no read-modify-write shared
 * between the cores. In PSRAM: nothing here is touched more than once a
 * pass, and internal SRAM is the scarce pool.
 */
typedef struct {
  int16_t x, y;      /* logical */
  uint16_t hold_ms;
} ui_tap_t;
#define UI_TAP_Q 4
#define UI_PLATE_MAX_US (300LL * 1000000) /* the plate lets go by itself after 5 minutes */
#define UI_TAP_GAP_US 40000               /* up between two taps, so each lands as its own */
static EXT_RAM_BSS_ATTR struct {
  /* Written by the KDP task. */
  uint32_t shot_asked;
  uint32_t plate_asked;
  uint8_t plate_want;
  uint32_t tap_head;
  ui_tap_t taps[UI_TAP_Q];
  /* Written by the UI task. */
  uint32_t shot_done;
  uint8_t shot_state;
  ui_shot_t shot;
  uint32_t plate_seen;
  uint32_t tap_tail;
  ui_tap_t tap_now;     /* the host's contact on the glass */
  int64_t tap_until_us; /* when it lifts; 0 for none down */
  int64_t tap_up_us;    /* when the last one lifted */
  bool plate_on;
  int64_t plate_since_us;
} s_kdp;
_Static_assert(sizeof((const char *const[]){UI_SCREEN_IDS}) / sizeof(const char *) == SCR_COUNT &&
                   UI_SCREEN_COUNT == SCR_COUNT,
               "UI_SCREEN_IDS names every screen_t, in order");

/*
 * The test plate, for photographs of the panel: a 32-step grey ramp, every
 * palette colour in K_COLOURS order, the eight launch shades over their
 * pressed steps, and a 1 px grid at a 20 px pitch with its last line on the
 * panel's last row and column. Fills only, no words: it is a picture to
 * measure, not a screen to read. MockScreen.ts in packages/test-fixtures
 * draws the same layout.
 */
static void draw_plate(void) {
  fill(0, 0, UI_W, UI_H, K_SCRIM);
  for (int i = 0; i < 32; i++) {
    const int v = (i * 255 + 15) / 31;
    fill(i * 25, 0, 25, 80, RGB(v, v, v));
  }
#define PLATE_COLOUR(c) c,
  static const uint16_t COLOURS[] = {K_COLOURS(PLATE_COLOUR)};
#undef PLATE_COLOUR
  const int n = (int)(sizeof COLOURS / sizeof COLOURS[0]);
  const int cw = UI_W / n;
  for (int i = 0; i < n; i++) fill(i * cw, 80, i == n - 1 ? UI_W - i * cw : cw, 80, COLOURS[i]);
  for (int i = 0; i < K_LAUNCH_N; i++) {
    fill(i * (UI_W / K_LAUNCH_N), 160, UI_W / K_LAUNCH_N, 40, K_LAUNCH[i]);
    fill(i * (UI_W / K_LAUNCH_N), 200, UI_W / K_LAUNCH_N, 40, K_LAUNCH_DOWN[i]);
  }
  for (int x = 0; x < UI_W; x += 20) fill(x, 240, 1, UI_H - 240, K_INK);
  fill(UI_W - 1, 240, 1, UI_H - 240, K_INK);
  for (int y = 240; y < UI_H; y += 20) fill(0, y, UI_W, 1, K_INK);
  fill(0, UI_H - 1, UI_W, 1, K_INK);
}

/*
 * The cool-down (#323). Two or more lenses over the line and the camera
 * stops: the whole panel goes red (K_HOT), the lens bank's power is
 * cut, and nothing is pressed until the lenses read cool. heat_pass()
 * (ui_task.inc.c) runs it; the rules are pure.h's.
 */
enum { HEAT_OFF = 0, HEAT_REST, HEAT_CHECK };
static struct {
  uint8_t phase;
  int64_t since_us; /* when this phase began */
  int peak;         /* the hottest lens at the last reading, C */
  int nhot;         /* how many were over the line then */
  int drawn_s;      /* the countdown as last painted */
} s_heat;

static int heat_left_s(void) {
  const int gone = (int)((esp_timer_get_time() - s_heat.since_us) / 1000000);
  return gone >= PURE_HEAT_REST_S ? 0 : PURE_HEAT_REST_S - gone;
}

static void draw_heat(void) {
  fill(0, 0, UI_W, UI_H, K_HOT);
  char line[48];
  /* What to do, first and largest: the screen is read at arm's length by
   * someone holding a hot camera. Only these two lines are on the red. */
  text_mid(K_TYPE_TITLE, UI_W / 2, 30, "TOO HOT", K_INK);
  text_mid(K_TYPE_TITLE, UI_W / 2, 30 + K_TYPE_TITLE->line_h + 4, "PUT THE CAMERA DOWN", K_INK);

  /* Everything else on the page's blue: the reading, the seconds with a bar
   * that empties as the rest runs out, and what the camera will do. */
  const int bx = 60, by = 140, bw = UI_W - 2 * bx, bh = UI_H - by - 30;
  fill(bx, by, bw, bh, K_GROUND);
  snprintf(line, sizeof line, "%d C in %d of 4 lenses. They are off to cool.", s_heat.peak, s_heat.nhot);
  text_mid(K_TYPE_BODY_L, UI_W / 2, by + 20, line, K_INK);
  if (s_heat.phase == HEAT_CHECK) {
    text_mid(K_TYPE_TITLE, UI_W / 2, by + 92, "CHECKING", K_INK);
  } else {
    const int left = heat_left_s();
    text_mid(K_TYPE_LABEL, UI_W / 2, by + 70, "BACK IN", K_INK_QUIET);
    snprintf(line, sizeof line, "%d S", left);
    text_mid(K_TYPE_TITLE, UI_W / 2, by + 98, line, K_INK);
    const int tw = bw - 96, tx = bx + 48, ty = by + 160;
    fill(tx, ty, tw, 12, K_RULE);
    fill(tx, ty, tw * left / PURE_HEAT_REST_S, 12, K_INK);
  }
  text_mid(K_TYPE_BODY, UI_W / 2, by + 204, "The shutter and the screen are off until then.", K_INK);
  text_mid(K_TYPE_BODY, UI_W / 2, by + 204 + K_TYPE_BODY->line_h + 4, "The camera comes back by itself.", K_INK);
}

static void render_screen(void *ctx) {
  (void)ctx;
  const bool was = s_in_render;
  s_in_render = true;
  if (s_kdp.plate_on) draw_plate();
  else if (s_heat.phase != HEAT_OFF) draw_heat();
  else draw_screen();
  s_in_render = was;
}

/* render_open() is with the animation state it reads, below. */

/* The maker's mark on the ground, and the same mark going to black: `*ctx`
 * is how far, 0 the mark, 255 black. The ground darkens to K_SCRIM and the
 * mark's ink goes down through the greys, never through khaki. */
static void render_mark(void *ctx) {
  (void)ctx;
  fill(0, 0, UI_W, UI_H, K_GROUND);
  leave_mark(255);
}
static void render_sleep(void *ctx);

static void render_mark_fade(void *ctx) {
  const int k = *(const int *)ctx;
  /* K_GROUND is one code step above black in each channel; any level between
   * the two is tinted (green truncated, magenta rounded), so the ground takes
   * its one step at the middle, which no eye sees at that depth. */
  fill(0, 0, UI_W, UI_H, k < 128 ? K_GROUND : K_SCRIM);
  leave_mark(255 - k);
}

static void render_black(void *ctx) {
  (void)ctx;
  fill(0, 0, UI_W, UI_H, K_SCRIM);
}

static void render_restarting(void *ctx) {
  (void)ctx;
  fill(0, 0, UI_W, UI_H, K_FACE);
  text_mid(K_TYPE_TITLE, UI_W / 2, UI_H / 2 - K_TYPE_TITLE->line_h / 2, "RESTARTING", K_INK);
}

/*
 * How long a move takes.
 *
 * Three numbers, in one place, because a product whose transitions are all
 * slightly different lengths reads as a product nobody timed. They are longer
 * than they were: the first cut ran at 160-220 ms, which is the length of a
 * transition you are meant to feel and not to watch, and on a screen the size
 * of a postcard held at arm's length it was over before the eye had found the
 * thing that moved. These are long enough to read and short enough that
 * nobody waits for them.
 *
 * Going back is quicker than going in. Opening something is the interesting
 * direction - it is where you are arriving - and a return trip that takes as
 * long as the outbound one feels like being made to sit through it.
 *
 * The two are MOTION_OPEN_MS and MOTION_BACK_MS, in ui_motion.h with every
 * other length the screen moves for.
 */
static bool look_current_id(char *out, size_t cap);
static const char *shoot_look_name(void);

/*
 * The four cameras, as ui_pass() last read them.
 *
 * Draws read this and nothing else about the cameras. camlink_get_info_ch()
 * waits up to 20 ms per channel for the lock request() holds across a whole
 * round trip, and a capture runs under any screen, so a draw that asked the
 * link directly could stall a frame behind a capture. ui_pass() refreshes the
 * copy outside any draw (cams_refresh()); ABOUT, the menu card and the
 * conditions all read the same four structs. The start reads
 * camlink_online_mask() instead, and tells this copy what it drew.
 *
 * Four camlink_info_t is about 512 bytes. Internal SRAM is the pool this
 * board runs out of first (#162), so the copy lives in PSRAM; it is read a
 * few times a frame at most.
 */
static EXT_RAM_BSS_ATTR camlink_info_t s_cams[4];
static void cams_refresh(void);

/*
 * Time spent recording frames into the display list since boot, in us
 * (ui_render()). gfx_pass_split() times the replay, the write-out and the
 * panel wait, and not this: a record that waited on a lock was invisible in
 * the move report, which said 8-14 ms a frame while the moves ran at 4-47 fps
 * (#248). anim_report() prints it beside the other three.
 */
static uint64_t s_record_us;

typedef enum {
  ANIM_NONE = 0,
  ANIM_START, /* the maker's mark, the cameras answering, the menu building (#245) */
  ANIM_OPEN,
  ANIM_SLIDE, /* a detail screen pushing its parent aside, both from stashes */
} anim_kind_t;

static struct {
  anim_kind_t kind;
  int phase;
  int64_t t0_us;   /* when THIS phase began */
  int64_t start_us; /* when the whole move began */
  uint32_t f0;      /* frames the compositor had presented when it began */
  uint64_t draw0_us, xpose0_us, vsync0_us; /* gfx_pass_split() when it began */
  uint64_t record0_us;                     /* s_record_us when it began */
  int32_t span_ms;
  int row;
  bool opening;
  screen_t card;    /* the screen drawn inside the card: arriving when opening, leaving when not */
  bool snap;        /* the card is blitted from the stash, drawn there once at the start */
  bool from_right;  /* ANIM_SLIDE: the new screen arrives from the right (deeper) */
  /* ANIM_OPEN: the scrim the move took off the glass (scrim0), coming off
   * over scrim_ms of the move on motion_ease_out. scrim_k is this frame's
   * value, set by anim_tick() before the frame is drawn. See go(). */
  int scrim0, scrim_k;
  int32_t scrim_ms;
  /* A person started this move: it runs on motion_by_hand() (move_ease()).
   * Taken from s_by_hand when the move starts. */
  bool by_hand;
  /* ANIM_START, all in ms from its first frame, -1 for not yet: when each
   * camera was first seen answering, when its cell starts filling, when the
   * build began. st_missing is the cameras drawn missing at
   * MOTION_START_WAIT_MS, st_told the cells s_cams was last given (0xFF for
   * none yet), st_quick a build a finger shortened. 21 bytes. */
  int16_t st_seen[4];
  int16_t st_fill[4];
  int16_t st_exit;
  uint8_t st_missing;
  uint8_t st_told;
  bool st_quick;
} s_anim;

/*
 * True while a tap's release or a key is being acted on, and only then: the
 * touch path brackets activate() with it and handle_button() brackets the
 * key. A move started inside the bracket is by hand. The review opening after
 * a shot and closing on its clock, and the start, run outside it and stay on
 * motion_smooth().
 */
static bool s_by_hand;

static bool anim_active(void) { return s_anim.kind != ANIM_NONE; }

/* One frame of the open move at phase *ctx, as a frame the compositor calls. */
static void render_open(void *ctx) {
  const float *p = ctx;
  open_frame(s_anim.row, *p);
}

/*
 * A move's clock is the panel's: each frame is drawn at the moment it will be
 * on the glass (gfx_due_us()), not the moment it is drawn. Read from the draw
 * time, the picture stepped by however long the last frame happened to take
 * - 13 ms of motion one frame, 19 the next - on a panel that shows every
 * frame for exactly one refresh (#248). The ramps (dim, lift, sleep,
 * landing) read the same clock.
 */
static void anim_phase(int phase, int32_t span_ms) {
  s_anim.phase = phase;
  s_anim.span_ms = span_ms;
  s_anim.t0_us = gfx_due_us();
}

/*
 * The gaps between frames on the glass, from the panel's own refresh count
 * (gfx_cadence()): min, median, p90 and max in ms, and how many frames were
 * held past 20 ms and past 34 ms - one refresh missed, two missed. A move at
 * an average 52 fps can be every frame on time but the first, or one frame in
 * five held twice, and only the second judders; this line tells them apart
 * (#248). The longest gap is printed exact, with the moment the frame that
 * ended it went to the panel (seconds since boot, as the ring's own stamps),
 * so a stall can be put beside what else the log says happened then. Longest
 * line, a 14-character name, a four-digit max and three-digit counts: 93
 * characters. The refresh period is the start's own line.
 */
static void cadence_report(const char *what) {
  gfx_cadence_t c;
  gfx_cadence(&c);
  const uint32_t per = c.period_us != 0 ? c.period_us : 16667;
  uint32_t n = 0;
  for (int k = 0; k < 8; k++) n += c.hist[k];
  if (n == 0) {
    klog("P4", "%s gaps: no second frame", what);
    return;
  }
  int kmin = -1, kmed = 0, k90 = 0;
  uint32_t run = 0, over20 = 0, over34 = 0;
  for (int k = 0; k < 8; k++) {
    if (c.hist[k] == 0) continue;
    if (kmin < 0) kmin = k;
    const uint32_t before = run;
    run += c.hist[k];
    if (before * 2 < n && run * 2 >= n) kmed = k;
    if (before * 10 < n * 9 && run * 10 >= n * 9) k90 = k;
    if ((uint32_t)k * per > 20000) over20 += c.hist[k];
    if ((uint32_t)k * per > 34000) over34 += c.hist[k];
  }
  /* Tenths of a ms. */
  const unsigned t_min = (unsigned)(((uint32_t)kmin * per + 50) / 100), t_med = (unsigned)(((uint32_t)kmed * per + 50) / 100);
  const unsigned t_90 = (unsigned)(((uint32_t)k90 * per + 50) / 100);
  const unsigned t_max = (unsigned)(((uint64_t)c.max_n * per + 50) / 100);
  const unsigned long at_ms = (unsigned long)(c.max_us / 1000);
  klog("P4", "%s gaps ms: min %u.%u med %u.%u p90 %u.%u max %u.%u at %lu.%03lu s, >20 %lu, >34 %lu", what,
       t_min / 10, t_min % 10, t_med / 10, t_med % 10, t_90 / 10, t_90 % 10, t_max / 10, t_max % 10,
       at_ms / 1000, at_ms % 1000, (unsigned long)over20, (unsigned long)over34);
}

/*
 * What a move actually ran at, on this panel, in the log ring.
 *
 * The Twin steps one virtual frame per pass and cannot look choppy, so the
 * only frame rate that means anything is the camera's own, and until now
 * nobody could read it: the one figure - the boot cascade - went to ESP_LOGI,
 * which does not reach the host. Every move reports here now, so GET_LOGS
 * after a tap says what the eye saw.
 *
 * Two lines, because one did not fit: the ring keeps 95 characters a line and
 * the old single line lost its tail ("... 2 ms wa"). The second line splits a
 * frame four ways - recording the display list, drawing (the replay through
 * the tiles), writing out and waiting for the panel - and "recording" is new
 * (#248): a record that waited on the card lock was in none of the other
 * three, so the report read 14 ms a frame for a move that ran at 4 fps.
 * Longest second line, four-digit values: 94 characters.
 *
 * The third line is the cadence (cadence_report()).
 */
static void anim_report(const char *what) {
  uint32_t f1 = 0;
  gfx_stats(&f1, NULL);
  const uint32_t ms = (uint32_t)((esp_timer_get_time() - s_anim.start_us) / 1000);
  const uint32_t frames = f1 - s_anim.f0;
  uint64_t d1 = 0, x1 = 0, v1 = 0;
  gfx_pass_split(&d1, &x1, &v1);
  const uint32_t record_ms = (uint32_t)((s_record_us - s_anim.record0_us) / 1000);
  const uint32_t draw_ms = (uint32_t)((d1 - s_anim.draw0_us) / 1000);
  const uint32_t xpose_ms = (uint32_t)((x1 - s_anim.xpose0_us) / 1000);
  const uint32_t vsync_ms = (uint32_t)((v1 - s_anim.vsync0_us) / 1000);
  const char *const card =
      s_anim.kind == ANIM_OPEN || s_anim.kind == ANIM_SLIDE ? SCREEN_NAME[s_anim.card] : NULL;
  klog("P4", "%s%s%s: %lu frames in %lu ms (%lu fps)", what, card ? " " : "", card ? card : "",
       (unsigned long)frames, (unsigned long)ms, (unsigned long)(ms ? frames * 1000 / ms : 0));
  klog("P4", "%s per frame: %lu ms recording, %lu ms drawing, %lu ms writing out, %lu ms waiting", what,
       (unsigned long)(frames ? record_ms / frames : 0), (unsigned long)(frames ? draw_ms / frames : 0),
       (unsigned long)(frames ? xpose_ms / frames : 0), (unsigned long)(frames ? vsync_ms / frames : 0));
  cadence_report(what);
}

/*
 * The same report for what moves on the glass without being a move: the dim
 * arriving, a lift (undim, wake), the sleep's wind-down in its three parts, a
 * capture's strip landing, the power-down fade. Each runs frame by frame from
 * ui_pass() (the fade from its own loop), so each is begun and ended where it
 * starts and stops, and reports its frames, their split and the cadence on
 * three lines, as a move does. One at a
 * time, and a move takes the cadence over: a move starting drops the ramp
 * without a line. The names are compared as pointers.
 */
static const char RAMP_DIM[] = "dim", RAMP_UNDIM[] = "undim", RAMP_WAKE[] = "wake",
                  RAMP_SLEEP_DARK[] = "sleep dark", RAMP_SLEEP_IN[] = "sleep mark in",
                  RAMP_SLEEP_OUT[] = "sleep mark out", RAMP_LAND[] = "land", RAMP_FADE[] = "power fade";
static EXT_RAM_BSS_ATTR struct {
  const char *what; /* NULL: none running */
  int64_t t0_us;
  uint32_t f0;
  uint64_t draw0_us, xpose0_us, vsync0_us, record0_us;
} s_ramp;

static void ramp_begin(const char *what) {
  s_ramp.what = what;
  s_ramp.t0_us = esp_timer_get_time();
  gfx_stats(&s_ramp.f0, NULL);
  gfx_pass_split(&s_ramp.draw0_us, &s_ramp.xpose0_us, &s_ramp.vsync0_us);
  s_ramp.record0_us = s_record_us;
  gfx_cadence_begin();
}

static void ramp_end(const char *what) {
  if (s_ramp.what != what) return;
  s_ramp.what = NULL;
  uint32_t f1 = 0;
  gfx_stats(&f1, NULL);
  const uint32_t ms = (uint32_t)((esp_timer_get_time() - s_ramp.t0_us) / 1000);
  const uint32_t frames = f1 - s_ramp.f0;
  klog("P4", "%s: %lu frames in %lu ms (%lu fps)", what, (unsigned long)frames, (unsigned long)ms,
       (unsigned long)(ms ? frames * 1000 / ms : 0));
  uint64_t d1 = 0, x1 = 0, v1 = 0;
  gfx_pass_split(&d1, &x1, &v1);
  const uint32_t n = frames ? frames : 1;
  /* Shorter than a move's: a ramp's name is up to 14 characters. */
  klog("P4", "%s per frame ms: %lu recording, %lu drawing, %lu writing out, %lu waiting", what,
       (unsigned long)((s_record_us - s_ramp.record0_us) / 1000 / n), (unsigned long)((d1 - s_ramp.draw0_us) / 1000 / n),
       (unsigned long)((x1 - s_ramp.xpose0_us) / 1000 / n), (unsigned long)((v1 - s_ramp.vsync0_us) / 1000 / n));
  cadence_report(what);
}

/*
 * The UI task's priority: UI_PRIO, and UI_MOVE_PRIO while a move runs.
 *
 * At 4 the UI task shares the level with the gallery task and the touch
 * poll, and FreeRTOS does not preempt a running task for one of its own
 * level that wakes: a frame whose engine copy finished while the gallery
 * was decoding waited for the next 10 ms tick. Measured on the panel
 * (#248), the slide into PHOTO and back - with the photograph's frames
 * being read and decoded behind it - held a frame for 65 ms each way. A
 * move is under half a second and spends most of it waiting on the panel,
 * so for its length it runs above them; the capture workers' 5 it only
 * shares. Every move ends through move_over().
 */
#define UI_PRIO 4
#define UI_MOVE_PRIO 5

/** A move starting: the cadence is the move's from here. */
static void cadence_for_move(void) {
  s_ramp.what = NULL;
  gfx_cadence_begin();
  vTaskPrioritySet(NULL, UI_MOVE_PRIO);
}

/** A move over: its kind cleared and the task back to UI_PRIO. */
static void move_over(void) {
  s_anim.kind = ANIM_NONE;
  vTaskPrioritySet(NULL, UI_PRIO);
}

/** ms since the start's first frame, held to what st_seen[] can carry: on
 *  the panel's clock, from the moment its first frame went up (anim_phase). */
static int32_t start_ms(void) {
  const int64_t ms = (gfx_due_us() - s_anim.t0_us) / 1000;
  return ms < 0 ? 0 : ms > 30000 ? 30000 : (int32_t)ms;
}
