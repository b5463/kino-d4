/* ui.c, part: screen and dialog tables, canvas window helpers, per-pass caches, the display-list recorder, UI statics. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Screens                                                             */
/* ------------------------------------------------------------------ */

typedef enum {
  SCR_MENU = 0,
  /* SHOOT is the viewfinder AND the mode picker. They were two screens and
   * that was one too many: the mode is a property of the photograph you are
   * about to take, so it belongs beside the picture you are framing, not
   * behind a separate tile you have to remember to visit. */
  SCR_SHOOT,
  SCR_LOOK,
  SCR_GALLERY,
  SCR_PHOTO,
  SCR_ROLL,
  SCR_SETTINGS,
  SCR_DISPLAY,
  SCR_SOUND,
  SCR_CONNECTION,
  SCR_STORAGE,
  SCR_ABOUT,
  SCR_STATUS,
  SCR_POWER,
  /* Under CONNECTION (#312): the networks in range, and the keyboard for
   * one passphrase. At the end: GET_SCREEN's ids are this order. */
  SCR_WIFI,
  SCR_WIFI_KEY,
  /* Under ROLL: the code this camera pairs with (#312). */
  SCR_PAIR,
  SCR_COUNT,
} screen_t;

/* What each screen calls itself. Typeset at draw time out of the same face
 * as everything else, rather than baked to bitmaps by a tool that needs a
 * browser to run: a screen title is one word in the interface's own voice and
 * there was never a reason for it to be a different kind of object. */
static const char *const SCREEN_NAME[SCR_COUNT] = {
    [SCR_MENU] = NULL,          [SCR_SHOOT] = NULL,
    [SCR_LOOK] = "LOOK",        [SCR_GALLERY] = "GALLERY",
    [SCR_PHOTO] = "PHOTO",      [SCR_ROLL] = "ROLL",
    [SCR_SETTINGS] = "SETTINGS", [SCR_DISPLAY] = "DISPLAY",
    [SCR_SOUND] = "SOUND",      [SCR_CONNECTION] = "CONNECTION",
    [SCR_STORAGE] = "STORAGE",  [SCR_ABOUT] = "ABOUT",
    [SCR_STATUS] = "STATUS",
    [SCR_POWER] = "POWER",
    [SCR_WIFI] = "WI-FI",      [SCR_WIFI_KEY] = "PASSWORD",
    [SCR_PAIR] = "PAIR",
};

/* Where Back goes. One level, always, and never to a remembered screen. */
static const screen_t SCREEN_PARENT[SCR_COUNT] = {
    [SCR_MENU] = SCR_MENU, [SCR_SHOOT] = SCR_MENU,
    [SCR_LOOK] = SCR_MENU, [SCR_GALLERY] = SCR_MENU,
    [SCR_PHOTO] = SCR_GALLERY, [SCR_ROLL] = SCR_MENU, [SCR_SETTINGS] = SCR_MENU,
    [SCR_DISPLAY] = SCR_SETTINGS, [SCR_SOUND] = SCR_SETTINGS,
    [SCR_CONNECTION] = SCR_SETTINGS, [SCR_STORAGE] = SCR_SETTINGS,
    [SCR_ABOUT] = SCR_SETTINGS, [SCR_STATUS] = SCR_SETTINGS, [SCR_POWER] = SCR_MENU,
    [SCR_WIFI] = SCR_CONNECTION, [SCR_WIFI_KEY] = SCR_WIFI,
    [SCR_PAIR] = SCR_ROLL,
};

/* The six menu tiles, in grid order, and where each one goes. */
static const screen_t MENU_DEST[6] = {
    SCR_SHOOT, SCR_LOOK, SCR_GALLERY, SCR_ROLL, SCR_SETTINGS, SCR_POWER,
};
static const char *const MENU_LABEL[6] = {
    "SHOOT", "LOOK", "GALLERY", "ROLL", "SETTINGS", "POWER",
};

typedef enum {
  DLG_NONE = 0,
  DLG_RESTART,
  DLG_DELETE,
  DLG_DELETE_ALL,
  DLG_WELCOME, /* the first boot's one note */
  DLG_FORMAT,
  DLG_FACTORY,
  DLG_UPDATED, /* the first boot after an update, once */
} dialog_t;

/*
 * The drawing target, fetched on every use rather than cached at start-up.
 *
 * It is a window onto the logical screen (gfx_target_t): most of the time
 * the whole canvas, and inside a render pass one tile of it in internal
 * SRAM. Every primitive below clips to the window and addresses pixels
 * through cv_ptr(), so the same drawing code draws a whole frame or one band
 * of it without knowing which. A call per access costs nothing next to the
 * memory write it precedes.
 */
#define TG (gfx_target())

/** Whether logical (x, y) is inside the target's window. */
static inline bool cv_in(const gfx_target_t *t, int x, int y) {
  return x >= t->x0 && y >= t->y0 && x < t->x0 + t->w && y < t->y0 + t->h;
}

/** The pixel at logical (x, y), which the caller has checked is inside. */
static inline uint16_t *cv_ptr(const gfx_target_t *t, int x, int y) {
  return t->px + (size_t)(y - t->y0) * (size_t)t->stride + (size_t)(x - t->x0);
}

/* The window's edges, for clamping a loop before it starts. */
#define CV_X1(t) ((t)->x0 + (t)->w)
#define CV_Y1(t) ((t)->y0 + (t)->h)
/*
 * State the screens read while drawing, gathered once per frame.
 *
 * A tile frame calls the screen's drawing code once per tile - 85 times,
 * 17 x 5 tiles of 48 x 96 - and every call ran storage_get_status() (a FatFs
 * free-space query behind its mutex) and net_link_status() (another lock)
 * again. On the panel
 * that was most of a 34 ms frame during a move into GALLERY or SETTINGS. The
 * facts do not change inside a frame, so they are fetched on the first call
 * of a pass and handed back from here for the rest of it.
 *
 * The card's figures are storage.c's copy, never the card (#248). Once per
 * pass was still a FatFs call inside the record: f_getfree() waited on the
 * volume lock while the upload worker's reconciliation pass or the gallery's
 * walk held it, and open and back moves ran at 4-47 fps. The card watcher
 * reads free space again (storage_status_refresh()); a draw only copies it.
 */
static const storage_status_t *sd_status(void) {
  static storage_status_t sd;
  static uint32_t pass = UINT32_MAX;
  if (pass != gfx_pass_id()) {
    storage_get_status_cached(&sd);
    pass = gfx_pass_id();
  }
  return &sd;
}
static const net_status_t *net_status(void) {
  static net_status_t net;
  static uint32_t pass = UINT32_MAX;
  if (pass != gfx_pass_id()) {
    net_link_status(&net, esp_timer_get_time() / 1000);
    pass = gfx_pass_id();
  }
  return &net;
}

/*
 * The display list: a frame's drawing, recorded once and replayed per tile.
 *
 * The tile renderer calls a frame's drawing code once per tile - 85 times,
 * 17 x 5 tiles of 48 x 96 - and the screens' drawing code is not free to
 * call: it formats strings, measures text, reads state and lays rows out before it
 * touches a pixel. Measured on the panel (0.4.58, #177) with every primitive
 * clipping perfectly, a static screen still cost 12-30 ms to draw through the
 * tiles against 8 ms for the splash, and a move into LOOK cost 35 ms a frame:
 * the fixed cost of the code, once per tile (70 tiles of 128 x 48 then).
 *
 * So the frame is drawn once, into a list of primitives, and the tile pass
 * replays the list: for each tile, the primitives whose box touches it, in
 * order, clipped by the primitive itself as before. The fixed cost is paid
 * once; the per-tile cost is the pixels plus one rectangle test per command.
 *
 * The commands live in PSRAM and are read once per tile they touch; their
 * boxes live in internal SRAM, because the test against every command runs
 * 85 times a frame and must not go over the bus. A view (draw_placed)
 * is recorded onto each command as its shift and clip, so a move records the
 * menu's columns and the destination screen exactly as it drew them.
 *
 * If the list fills, the frame is drawn the old way; nothing is lost.
 */
/* The card in the words the bars use, from one place: the header, the SHOOT
 * bar and the menu card each said it their own way. Six MB a photograph,
 * counted as what is LEFT: "4871 SHOTS" beside "14 PHOTOS" read as photographs
 * taken. The last five are counted down, and a full card says so. */
static void card_words(char *out, size_t cap, const storage_status_t *sd) {
  if (!sd->mounted) {
    /* A card in the slot that would not mount is not "no card". */
    snprintf(out, cap, "%s", sd->removed ? "CARD OUT" : sd->present ? "CARD UNREADABLE" : "NO CARD");
    return;
  }
  const int shots = (int)(sd->free_bytes / COND_SHOT_BYTES);
  if (shots <= 0) snprintf(out, cap, "CARD FULL");
  else if (shots <= 5) snprintf(out, cap, "LAST %d", shots);
  else snprintf(out, cap, "%d LEFT", shots);
}

/* Whether the card is worth a word on a bar: none mounted, or under the
 * COND_CARD_LOW line. A healthy card says nothing at rest; the count is on
 * SETTINGS and STORAGE for whoever asks. */
static bool card_abnormal(const storage_status_t *sd) {
  return !sd->mounted || (int)(sd->free_bytes / COND_SHOT_BYTES) < COND_CARD_LOW_SHOTS;
}

/* A count whose noun changes with it, "1 photo" or "12 photos", then what
 * follows it. GALLERY's header, ROLL's card line and the DELETE and DELETE ALL
 * sub lines go through here; each used to spell its own plural, and the
 * dialogs said "1 photos". Pass the nouns and the tail as literals at the
 * call: scripts/check-device-copy.mjs reads them there. */
static void count_words(char *out, size_t cap, int n, const char *one, const char *many,
                        const char *tail) {
  snprintf(out, cap, "%d %s%s", n, n == 1 ? one : many, tail);
}

/* "TODAY 18:01" or "21 SEP 18:01", in the zone the clock prints with. The
 * capture id stays where it is; this is what a person reads first. */
static void date_words(char *out, size_t cap, int64_t ms) {
  if (ms <= 0) {
    out[0] = '\0';
    return;
  }
  const time_t local = (time_t)(ms / 1000 + (int64_t)clock_offset_min() * 60);
  const time_t now_local = (time_t)(clock_now_ms() / 1000 + (int64_t)clock_offset_min() * 60);
  struct tm t, n;
  gmtime_r(&local, &t);
  gmtime_r(&now_local, &n);
  if (t.tm_year == n.tm_year && t.tm_yday == n.tm_yday) {
    snprintf(out, cap, "TODAY %02d:%02d", t.tm_hour, t.tm_min);
  } else {
    static const char *const MON[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                        "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    snprintf(out, cap, "%d %s %02d:%02d", t.tm_mday, MON[t.tm_mon % 12], t.tm_hour, t.tm_min);
  }
}

#ifndef UI_DRAW_PROFILE
#define UI_DRAW_PROFILE 0
#endif
enum {
  DL_FILL, DL_SCRIM, DL_TEXT,
  DL_SHBLIT, DL_SHBLIT1, DL_BLIT, DL_BITS, DL_FOCUS, DL_MASK, DL_HALF,
};
#define DL_OPS (DL_HALF + 1)
/* What the per-tile pass needs about a command without touching PSRAM:
 * its box, and whether it paints every pixel of that box (a fill, a blit). */
typedef struct {
  int16_t x0, y0, x1, y1;
  uint8_t opaque; /* bit 0: paints its whole box */
} dl_bb_t; /* 10 bytes with padding; DL_MAX of them live in internal SRAM */
typedef struct {
  uint8_t op;
  int16_t sx, sy;             /* the view's shift: logical -> canvas */
  int16_t cx0, cy0, cx1, cy1; /* the view's clip, canvas coordinates */
  uint16_t col;
  int32_t a, b, c, d, e, g;
  const void *p;
} dl_cmd_t;
/* 384 x 10 bytes of internal SRAM for the boxes. The busiest frame seen is
 * an open move at about 230 commands; a fuller one draws direct. */
#define DL_MAX 384
#define DL_STR 8192
#define DL_COVER_N 16
static struct {
  bool rec;        /* primitives record instead of drawing */
  bool full;       /* the list or the string arena ran out this frame */
  bool play;       /* inside dl_replay(): primitives are being drawn from the list */
  int n;
  int str_n;
  int16_t sx, sy;
  int16_t cx0, cy0, cx1, cy1;
  dl_cmd_t *cmd;   /* DL_MAX, PSRAM */
  char *str;       /* DL_STR, PSRAM */
  dl_bb_t bb[DL_MAX];    /* canvas-space box of each command; internal */
  /* The last DL_COVER_N opaque commands big enough to cover a tile, newest
   * last (a ring): dl_replay() looks for its occluder here, not in all n. */
  uint16_t cover[DL_COVER_N];
  int cover_n;
#if UI_DRAW_PROFILE
  bool prof;       /* bench: time each op type in dl_replay() */
  uint32_t prof_us[DL_OPS];
  uint32_t prof_n[DL_OPS];
#endif
} s_dl;

static void dl_begin(void) {
  if (s_dl.cmd == NULL) {
    s_dl.cmd = heap_caps_aligned_calloc(64, DL_MAX, sizeof(dl_cmd_t), MALLOC_CAP_SPIRAM);
    s_dl.str = heap_caps_aligned_calloc(64, 1, DL_STR, MALLOC_CAP_SPIRAM);
  }
  s_dl.n = 0;
  s_dl.cover_n = 0;
  s_dl.str_n = 0;
  s_dl.full = s_dl.cmd == NULL || s_dl.str == NULL;
  s_dl.sx = s_dl.sy = 0;
  s_dl.cx0 = s_dl.cy0 = 0;
  s_dl.cx1 = UI_W;
  s_dl.cy1 = UI_H;
  s_dl.rec = !s_dl.full;
}
/** Stop recording. True when the whole frame fitted. */
static bool dl_end(void) {
  s_dl.rec = false;
  return !s_dl.full;
}
/**
 * Append a command whose logical-space box is [x0,x1) x [y0,y1). Returns NULL
 * when it lands wholly outside the view's clip (and is dropped) or the list
 * is full (and the frame falls back to direct drawing).
 */
static dl_cmd_t *dl_push(uint8_t op, int x0, int y0, int x1, int y1) {
  x0 += s_dl.sx; x1 += s_dl.sx;
  y0 += s_dl.sy; y1 += s_dl.sy;
  if (x0 < s_dl.cx0) x0 = s_dl.cx0;
  if (y0 < s_dl.cy0) y0 = s_dl.cy0;
  if (x1 > s_dl.cx1) x1 = s_dl.cx1;
  if (y1 > s_dl.cy1) y1 = s_dl.cy1;
  if (x0 >= x1 || y0 >= y1) return NULL;
  if (s_dl.n >= DL_MAX) {
    s_dl.full = true;
    return NULL;
  }
  dl_cmd_t *c = &s_dl.cmd[s_dl.n];
  dl_bb_t *b = &s_dl.bb[s_dl.n];
  b->x0 = (int16_t)x0;
  b->y0 = (int16_t)y0;
  b->x1 = (int16_t)x1;
  b->y1 = (int16_t)y1;
  b->opaque = op == DL_FILL || op == DL_BLIT || op == DL_SHBLIT || op == DL_SHBLIT1 ||
              op == DL_HALF;
  /* 32 x 96: the narrowest tile, the last column of a frame. */
  if (b->opaque && x1 - x0 >= 32 && y1 - y0 >= 96) {
    s_dl.cover[s_dl.cover_n % DL_COVER_N] = (uint16_t)s_dl.n;
    s_dl.cover_n++;
  }
  s_dl.n++;
  c->op = op;
  c->sx = s_dl.sx; c->sy = s_dl.sy;
  c->cx0 = s_dl.cx0; c->cy0 = s_dl.cy0; c->cx1 = s_dl.cx1; c->cy1 = s_dl.cy1;
  return c;
}
/** Recording, and a logical box that dl_push() would drop at the clip. */
static bool dl_clip_misses(int x0, int y0, int x1, int y1) {
  return s_dl.rec && (x1 + s_dl.sx <= s_dl.cx0 || x0 + s_dl.sx >= s_dl.cx1 ||
                      y1 + s_dl.sy <= s_dl.cy0 || y0 + s_dl.sy >= s_dl.cy1);
}
/** A copy of `str` in the arena, as an offset; -1 when it does not fit. */
static int dl_str(const char *str) {
  const size_t n = strlen(str) + 1;
  if ((size_t)s_dl.str_n + n > DL_STR) {
    s_dl.full = true;
    return -1;
  }
  memcpy(s_dl.str + s_dl.str_n, str, n);
  const int at = s_dl.str_n;
  s_dl.str_n += (int)n;
  return at;
}
static void dl_replay(void *ctx);

static screen_t s_screen = SCR_MENU;
static int s_focus[SCR_COUNT];
/* Whether focus is worth DRAWING.
 *
 * Focus is what a d-pad moves. On a device whose only input is a finger,
 * nothing is focused - you touch the thing you want - and painting a
 * selection on a tile nobody chose is just a highlight that appears on boot
 * and then follows you around. It stays tracked, because the shutter and FN
 * pins will one day have four friends, and it starts being drawn the moment
 * a physical key is actually used. */
static bool s_focus_shown;

static bool foc(screen_t sc, int i) { return s_focus_shown && s_focus[sc] == i; }
static int s_pressed = -1;      /* held item index, -1 for none */
static dialog_t s_dialog = DLG_NONE;
static int s_dlg_focus;          /* 0 = safe action, 1 = the other one */
/* DELETE's question was opened with the photograph's tile in memory, so its
 * room is kept until it closes (dialog_open()). */
static bool s_dlg_thumb;
static int64_t s_shot_seen_us;
/* shoot.displayAfterShotS = -1: the report is up and waiting to be dismissed
 * by a touch or a key rather than by a timer. See shot_hold_ack(). */
static bool s_shot_hold;
static char s_toast[48];
static int64_t s_toast_us;
static bool s_toast_long;        /* the undo toast: thirty seconds, not two */
/* The software dim: how dark the scrim over the screen is (0 = awake), and
 * when the DIM stage began, for the MOTION_DIM_MS eased arrival. 150 of 255
 * leaves the screen readable and unmistakably dimmed. */
#define DIM_SCRIM_K 150
static int s_dim_k;
static int64_t s_dim_since_us;
/*
 * A lift: the scrim coming off the screen, never in one step. The undim
 * (MOTION_UNDIM_MS), the wake from sleep and a sleep called off part-way
 * (MOTION_WAKE_MS). s_lift_mark is the sleep mark's visibility over the scrim
 * while a called-off sleep's mark leaves first; draw_screen() reads it.
 */
static int64_t s_lift_us; /* when the lift began, 0 = none running */
static int32_t s_lift_ms;
static int s_lift_k0, s_lift_mark0;
static int s_lift_mark;
static char s_undo_id[40];       /* a capture in the trash, restorable until s_undo_until_us */
static int64_t s_undo_ms;
static int64_t s_undo_until_us;
#define IT_UNDO 201
static uint16_t *s_photo;        /* PH_W * PH_H, decoded on entering SCR_PHOTO */
static bool s_photo_ok;
static char s_photo_id[40];
static char s_photo_mode[12];
static int s_photo_frames;
/* Which lenses the open photograph has on the card (bit i for C(i+1)), and
 * whether its capture lost any: gallery.c's answer, taken from the item. */
static uint8_t s_photo_have;
static bool s_photo_partial;
/* Which lenses the capture asked, bit i for C(i+1). The card does not record
 * it, so it is all four from the gallery; the review after a shot has it from
 * the report, so a lens left out stays an outline there and is not counted
 * MISSING, as on the strip beside it. */
static uint8_t s_photo_asked = 0xF;
/* The open photograph's favourite flag. Read from META.JSON when the screen
 * opens and kept here, not re-read on every draw: a draw runs many times a
 * second and this would be an SD read and a JSON parse in each of them. */
static bool s_photo_fav;
static int64_t s_photo_ms;
static bool s_photo_sent;
/* Its place in the gallery when it was opened, 1 for the newest; 0 when it
 * was not opened from a gallery slot (the review after a shot). */
static int16_t s_photo_pos;
/*
 * A step past the page's edge (#247): the page has turned and the photograph
 * at its near end opens once the gallery task has read it. +1 opens the first
 * slot, -1 the last; 0 when nothing is owed. s_photo_seek_us is when it was
 * asked, so a card that never answers falls back to the grid.
 */
static int8_t s_photo_seek;
static int64_t s_photo_seek_us;
#define PHOTO_SEEK_MAX_US 4000000

/*
 * The wigglegram player (#160).
 *
 * A wiggle is four photographs of one moment from four lenses 19 mm apart,
 * and the parallax between them is the whole of what the camera makes. Shown
 * as C1 for ever, the screen was a picture of one lens - the one thing a
 * wiggle is not. So the frames are decoded in the background (gallery.c owns
 * that; this task must never decode) and, once they are all in, this steps
 * through them.
 *
 * Nothing here allocates. The pixels belong to gallery.c, are never freed and
 * never move, and a frame is read only while its bit is in `s_wig_have` for
 * `s_wig_gen` - which is what makes a torn frame impossible without a lock on
 * the draw path.
 */
static uint32_t s_wig_gen;       /* the gallery job token, 0 when none */
static uint32_t s_wig_have;      /* frames decoded, bit i for C(i+1) */
static bool s_wig_play;          /* stepping */
static bool s_wig_repeat;        /* false for the KDP `sweep` loop: one pass, then hold */
static bool s_wig_oneway;        /* continuous/sweep: the far->near wrap is a snap, not a swing */
static uint8_t s_wig_seq[PURE_WIGGLE_SEQ_MAX];
static int s_wig_len;
static int s_wig_pos;
static int s_wig_period_ms;
static int64_t s_wig_next_us;
/* How many of the four decoded, for the "3 OF 4 FRAMES" note. 0 means there
 * is nothing to say - no job, or not finished yet. */
static int s_wig_count;
/*
 * A quad's detail view is all four looks at once, 2x2 in the well, not a
 * still of one of them. It uses the same background frames job as the swing,
 * at half the well's size; s_quad says the job is a grid and not a swing, and
 * s_quad_ready that all four were tried and the grid may replace the still.
 * Nothing steps: the grid is drawn once when it is ready and then owes no
 * frames, exactly like a still.
 */
static bool s_quad;
static bool s_quad_ready;
_Static_assert(PH_W == GALLERY_FRAME_MAX_W && PH_H == GALLERY_FRAME_MAX_H,
               "the frame buffers are sized to the photograph well");

/*
 * Every wigglegram measured on its own four frames before it plays (#230).
 *
 * The body's calibration (calibrate.h) is one measurement, off the first
 * photograph, and it pins the distance that photograph was taken at: a
 * subject nearer or further swims. The reference reel this player is judged
 * against pins the subject of EVERY photograph - the face, when there is one
 * - and holds the vertical residual under a pixel; and the lenses sit in a
 * row, so any vertical motion between frames is the mount, never the
 * picture. The camera has to do this itself: Studio is a convenience, not a
 * requirement. So a wiggle's frames job waits (`s_wig_wait`) while the
 * capture's tiles are measured on a task of their own, the window on the
 * aiming lens's face when the cascade finds one, the calibration as the
 * prior; the job then begins with the measurement when every decoded frame
 * measured, and with the prior otherwise - all or nothing, because a swing
 * half measured and half calibrated puts the subject in two places. Nothing
 * is stored: it is this photograph's own, and the next one measures again.
 *
 * The task is the calib_task pattern: a PSRAM stack, the card taken for the
 * decodes, one int to report through. The still is on screen throughout.
 */
static volatile int s_match_result; /* 0 nothing to report, 1 measured (see s_match_n) */
/* Parked when it has finished and deleted by wiggle_match_poll(), as the
 * calibration's task is: ending in vTaskDelete(NULL) left a TCB in internal
 * RAM and 12 KB of PSRAM behind for every photograph opened. */
static TaskHandle_t s_match_task;
static bool s_match_busy;
static char s_match_dir[128];
static char s_match_id[48];
static int s_match_ref;
static bool s_match_has_prior;
static const faces_cascade_t *s_match_faces;
static pure_cam_offset_t s_match_prior[PURE_WIGGLE_FRAMES_MAX];
static pure_cam_offset_t s_match_off[PURE_WIGGLE_FRAMES_MAX];
static int s_match_n;           /* cameras measured against the reference */
static uint8_t s_match_decoded; /* bit i: C(i+1) decoded */
static bool s_match_pinned;     /* the window was a face's */
static bool s_match_has_win;    /* the window was the pin's (s_match_win) */
static int s_match_win[4];
static uint32_t s_match_gen;    /* s_wig_pin_gen when it started */
static bool s_wig_wait;         /* a wiggle whose frames job waits on the match */
static int s_wig_fw, s_wig_fh;
static bool s_wig_has_prior;
static pure_cam_offset_t s_wig_prior[PURE_WIGGLE_FRAMES_MAX];
/*
 * The pin (0.4.73): where this wigglegram is pinned, as fractions of the
 * frame, from the capture's META.JSON or from a tap on the review. With a
 * pin the measurement takes a window round it (cal_pin_window) instead of
 * the face or the centre: the pivot is a choice, and a tap on the far wall
 * pins the wall and lets the subject swing, which is a wigglegram the
 * reference reel also makes. `s_wig_pin_gen` counts the taps, so a
 * measurement started before a tap is dropped when it lands rather than
 * played as the pinned one.
 */
static bool s_wig_pin;
static float s_wig_pin_x, s_wig_pin_y;
static uint32_t s_wig_pin_gen;
static int64_t s_wig_pin_shown_us; /* the pin's mark is on the picture until this */
#define PH_PIN_NEAR 0.06f          /* a tap this close to the pin takes it out */
#define PH_PIN_R 14                /* the mark: an open square of this half-side */
#define PH_PIN_SHOW_US 1500000

/*
 * The face cascade, embedded in the image (main/CMakeLists.txt EMBED_FILES,
 * from packages/media/assets/facefinder - the one file Studio reads too) and
 * unpacked once into PSRAM on the first wiggle. NULL when it is not usable,
 * and the window stays the middle of the frame, which is what it was.
 */
#ifdef ESP_PLATFORM
extern const uint8_t _binary_facefinder_start[];
extern const uint8_t _binary_facefinder_end[];
static faces_cascade_t s_faces;
static bool s_faces_tried;
#endif

static const faces_cascade_t *faces_cascade(void) {
#ifdef ESP_PLATFORM
  if (!s_faces_tried) {
    s_faces_tried = true;
    const size_t len = (size_t)(_binary_facefinder_end - _binary_facefinder_start);
    const size_t need = faces_cascade_bytes(_binary_facefinder_start, len);
    void *buf = need != 0 ? heap_caps_malloc(need, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    if (buf == NULL || !faces_cascade_unpack(_binary_facefinder_start, len, buf, need, &s_faces)) {
      free(buf);
      s_faces.codes = NULL;
      klog("P4", "face cascade unusable (%u bytes): wigglegrams pin the centre", (unsigned)len);
    }
  }
  return s_faces.codes != NULL ? &s_faces : NULL;
#else
  return NULL;
#endif
}

/*
 * Frames are hard cuts, on purpose (#161, 0.4.21-0.4.23).
 *
 * Two crossfades were tried between them and both taken out. A dissolve across
 * the dwell was smooth and dead - a picture always part-way between two lenses
 * never pops, and the pop is the wigglegram. A 70 ms front-loaded fade kept
 * the pop but was then measured against the reference the camera is meant to
 * match: a reel of another four-lens camera's wigglegrams, at 30 fps, changes
 * picture every third frame with EXACTLY zero difference between changes. No
 * blend, at any weight, for any duration. Its smoothness is alignment (the
 * subject pinned, the background moving) and a constant direction, both of
 * which live elsewhere - gallery_frames_begin()'s per-camera offsets and the
 * continuous loop default. So the player is #160's: one frame per period,
 * from the decoded PSRAM buffer, no composite buffer, no sub-steps.
 */

/* Item index reserved for the header's Back target on every detail screen.
 * Kept out of the 0..N-1 range so a screen's own items can be plain indices. */
#define IT_BACK 200
/* The header chip, on every screen with a header but STATUS: it opens STATUS. */
#define IT_CHIP 202
