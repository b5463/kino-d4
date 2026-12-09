#include "ui.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "audio.h"
#include "buttons.h"
#include "cam_link.h"
#include "capture.h"
#include "cJSON.h"
#include "gallery.h"
#include "calibrate.h"
#include "conditions.h"
#include "config_store.h"
#include "display.h"
#include "esp_attr.h" /* EXT_RAM_BSS_ATTR */
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "factory_reset.h"
#include "fw_update.h"
#include "maint.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#ifdef ESP_PLATFORM
#include "freertos/idf_additions.h" /* xTaskCreateWithCaps */
#endif
#include "gfx.h"
/* For KDP_PROTOCOL_VERSION, which the About screen reports: the same constant
 * GET_DEVICE_INFO answers as `protocol`, not a second copy of the number. */
#include "kdp/protocol.h"
#include "kdp_recipes.h"
/* For media_favorite_set/get, and for kdp_device_serial() and
 * KDP_HARDWARE_REV, which is what the About screen's Serial and Hardware rows
 * are: the strings GET_DEVICE_INFO already answers. */
#include "kdp_server.h"
#include "kdp_sounds.h"
#include "klog.h"
#include "lid.h"
#include "taskmon.h"
#include "meta.h"
#include "net_link.h"
#include "power.h"
#include "pure.h"
#include "qr.h"
#include "roll_state.h"
#include "storage.h"
#include "storage_watch.h"
#include <time.h>
#include "upload_queue.h"
#include "wifi_creds.h"
#include "thumb.h"
#include "touch.h"
#include "viewfinder.h"
#include "ui_font.h"
#include "ui_mark_odd_jobs.h"
#include "ui_motion.h"
#include "ui_theme.h"

static const char *TAG = "ui";

#define CAPTURES_DIR "/sdcard/KINO/CAPTURES"

/*
 * The launch shade: K_ACCENT and K_ACCENT_DOWN (ui_theme.h) read these two.
 *
 * One row of K_LAUNCH / K_LAUNCH_DOWN, picked once per start by
 * ui_set_launch_index() and never again, so a session wears one shade from
 * the boot field to the last press. Two halfwords, not a pointer into the
 * table: every draw reads them, and the table is in flash. Zero until set;
 * ui_start() sets row 0 if main.c did not.
 */
static uint16_t s_accent, s_accent_down, s_accent_ink, s_sel, s_accent_mark;
static bool s_launch_set;

void ui_set_launch_index(uint32_t boot_count) {
  const uint32_t i = boot_count % K_LAUNCH_N;
  s_accent = K_LAUNCH[i];
  s_accent_down = K_LAUNCH_DOWN[i];
  s_accent_ink = K_LAUNCH_INK[i];
  s_sel = K_LAUNCH_SEL[i];
  s_accent_mark = K_LAUNCH_MARK[i];
  s_launch_set = true;
}
_Static_assert(K_LAUNCH_N == K_LAUNCH_DOWN_N && K_LAUNCH_N == K_LAUNCH_INK_N && K_LAUNCH_N == K_LAUNCH_SEL_N &&
                   K_LAUNCH_N == K_LAUNCH_MARK_N,
               "one row of every launch table per launch shade");


/* ------------------------------------------------------------------ */
/* Layout                                                              */
/* ------------------------------------------------------------------ */

/* The menu's own geometry lives with draw_menu(); nothing else needs it. */

/* Detail screens. */
#define HEAD_H 62
#define ROW_H 64
#define ROW_GAP 8   /* the rows are separate cards, not a list in a box */
#define BODY_Y (HEAD_H + 1)

/* The header bar's geometry.
 *
 * Up here with the rest of the layout rather than beside draw_header(),
 * because the back button's origin is now every screen's back button origin -
 * the viewfinder's and the photograph's included, and both of those are
 * declared long before the header is.
 */
/*
 * The header, on the page's own margins.
 *
 * It used to run 7..792 while every page body ran 16..784, so a screen had
 * four left edges and four right ones - measured, on LOOK: 7, 16, 19, 24 and
 * 775, 780, 783, 792. Nothing lined up with anything, and that misalignment
 * down both sides of every detail screen is the single loudest thing on this
 * interface that says nobody drew it.
 *
 * One margin now, PAGE_M, shared by the header plate, the back button, the
 * list cards, the group fields and the gallery's page buttons. The top inset
 * stays tighter than the sides on purpose: a title bar is flush to the top of
 * a screen, and 480 px of panel cannot spare a 16 px band above it.
 */
/*
 * The spacing grid. One set of numbers for every screen (UI-14):
 *
 *   GRID        8   the step every gap and stack is a multiple of
 *   PAGE_M     16   the page margin: header, cards, wells, page buttons
 *   INSET_TEXT 18   type inside a card or a well, from the card's edge
 *   FACT_PITCH 46   one fact row in a table (CONNECTION: 42, see there)
 *   R_CARD     10   the corner of a card, a button, a row
 *   R_PILL(h)  h/2  the corner of a pill: a badge, a progress bar
 *
 * A stack of rows on a screen is checked against the page with a
 * _Static_assert beside the screen's own constants.
 */
#define GRID 8
#define PAGE_M (2 * GRID)
#define INSET_TEXT 18
#define FACT_PITCH 46
#define R_CARD 10
#define R_PILL(h) ((h) / 2)
#define HD_BAR_Y 2
#define HD_BAR_H (HEAD_H - 4)
/*
 * The system button, and the size a thumb actually needs on this glass.
 *
 * The panel's active area is 93.6 x 56.2 mm for 800 x 480 px - 8.5 px/mm -
 * so the 44 px square this file called "the floor a thumb needs" was 5.2 mm,
 * a figure carried over from phone density. BTN_SQ, 52 x 52, is 6.1 mm a
 * side, the most the 58 px bar can hold, and every icon button is that
 * square: back, the page pair, a picker's two buttons. The hit target is
 * bigger still: the whole band on a list screen, the button plus 12 px and
 * out to the edge on the two screens that have no band.
 */
#define BTN_SQ 52
#define HD_BTN BTN_SQ   /* height */
#define HD_BTN_W BTN_SQ /* width */
#define HD_BTN_Y (HD_BAR_Y + (HD_BAR_H - HD_BTN) / 2)
#define HD_BTN_GAP 8  /* between the button cluster and the plate, and back and the pair */
#define G_PG_GAP 4    /* between PREV and NEXT, so they read as one control with two ends */
#define HD_CAP_Y (HD_BAR_Y + 6)
#define HD_CAP_H (HD_BAR_H - 12)
/* The caption's own inset. A title that starts on the plate's first pixel is
 * the detail that makes a bar read as a coloured rectangle rather than a
 * caption bar; the system used 2 px and this panel is 800 px wide. */
#define HD_CAP_PAD 10
/* The touch target reaches this far past a drawn button on the two screens
 * whose chrome sits on picture rather than in a band. */
#define HIT_SLOP 12

_Static_assert(HD_BTN + 6 <= HD_BAR_H, "the header system button does not fit its bar");

/* ------------------------------------------------------------------ */
/* The hand                                                            */
/*                                                                     */
/* The shutter is at X 115 on the body's top wall (hardware/cad/          */
/* KINO_FIELD_BODY): the right hand wraps the +X end, the index finger  */
/* is on the shutter, the palm covers that wall, and the only digit     */
/* free for the glass is the right thumb, pivoting at the panel's right */
/* edge. From there it reaches about 45 mm - the right 400 px - and the */
/* top-left corner, where every screen's Back used to be, is a second   */
/* hand's job.                                                          */
/*                                                                     */
/* So the chrome lives on the hand's side, and "the hand's side" is one */
/* flag read once per frame from body.hand. Every rectangle that has a  */
/* side is written as an inset from the hand's edge and passed through  */
/* from_hand(); a left-handed shooter, or a body with the shutter moved, */
/* is a config write and not a layout.                                  */
/* ------------------------------------------------------------------ */
static bool s_right_hand = true;

/** A rectangle `w` wide whose near edge is `inset` from the hand's edge. */
static int from_hand(int inset, int w) { return s_right_hand ? UI_W - inset - w : inset; }

/** The hand's edge, for a palm that rests on the glass. */
#define HAND_EDGE 6
static bool at_hand_edge(int x) { return s_right_hand ? x >= UI_W - HAND_EDGE : x < HAND_EDGE; }

/* The header cluster: Back at the hand's edge, and on the gallery the two
 * page buttons inward of it. PREV is always the left of the pair whichever
 * hand holds the body - reading order does not mirror. */
static int hd_btn_x(void) { return from_hand(PAGE_M, HD_BTN_W); }
static int hd_pair_inner_x(void) { return from_hand(PAGE_M + HD_BTN_W + HD_BTN_GAP, HD_BTN_W); }
static int hd_pair_outer_x(void) {
  return from_hand(PAGE_M + 2 * HD_BTN_W + HD_BTN_GAP + G_PG_GAP, HD_BTN_W);
}
static int hd_prev_x(void) { return s_right_hand ? hd_pair_outer_x() : hd_pair_inner_x(); }
static int hd_next_x(void) { return s_right_hand ? hd_pair_inner_x() : hd_pair_outer_x(); }
/* The list well: inset from the window frame, the way a listbox sits inside
 * a dialog rather than bleeding to the edges. */
#define LIST_X PAGE_M
#define LIST_W (UI_W - 2 * LIST_X)
/*
 * Where a screen's body starts, and why it is not a constant.
 *
 * It was BODY_Y + 12 on every screen, so a list hung from the top of the
 * panel whatever its length: POWER put three rows in the top half and left
 * 54% of the panel bare, and SOUND, DISPLAY, CONNECTION and the roll's empty
 * state were between 45 and 71% black below their content. A screen that
 * stops halfway down reads as unfinished whatever is on it - the eye takes
 * the void as something that failed to load.
 *
 * So a body that does not fill the page is centred in it, and one that fills
 * starts at the top and runs. Set by each screen before it draws, and read by
 * the hit test afterwards - which is also why it MUST be set in the draw
 * rather than computed twice: a layout the touch map derives separately is
 * the one bug this file keeps finding.
 */
#define LIST_TOP_DEFAULT (BODY_Y + 2 * GRID)
static int s_list_top = LIST_TOP_DEFAULT;
#define LIST_Y s_list_top

/** Centre `content_h` in the body, or start at the top when it will not fit. */
static int body_top(int content_h) {
  const int room = UI_H - BODY_Y - PAGE_M;
  if (content_h >= room) return LIST_TOP_DEFAULT;
  return BODY_Y + (room - content_h) / 2;
}

/* Viewfinder.
 *
 * Four 4:3 previews in a 2x2 on a 5:3 panel leaves a column of dead space
 * down each side no matter what - the block is 4:3 and the screen is not. So
 * the panes take the full height and the three controls live in the columns
 * that were going to be empty anyway. Putting them in strips above and below
 * instead costs 27 px of pane height each, which is 49% of the picture area,
 * to fill margins that stay dark either way. */
/* SHOOT: the four streams, edge to edge, one way out, and one strip of facts.
 *
 * Four panes of exactly a quarter of the screen. No gap, no keyline, no margin
 * between them - a viewfinder is for looking through, and every line drawn
 * across it is a line between you and the room.
 *
 * The two things that ARE drawn on it are anchored to the edges and to
 * nothing else: the MENU button in the top-left corner, and a 34 px status bar
 * along the foot: 27 200 px of bar and 5104 of button, 8% of the panel between
 * them, and none of it in the middle.
 * That is the price of a finder that can say how it is set, and it was worth
 * paying: the version that drew nothing sent you to another screen to find out
 * whether the flash was on.
 *
 * 400x240 is 5:3 and the sensors are 4:3, so each stream is scaled to fill
 * the width and cropped 24 rows top and bottom - a tenth off each edge. The
 * alternatives were both worse: letterboxing puts a black border round every
 * frame, and stretching to fit makes every face 25% wide. Cropping loses the
 * least and is what a camera does when it changes aspect anyway. */
#define SH_PANE_W (UI_W / 2)                                       /* 400 */
#define SH_PANE_H (UI_H / 2)                                       /* 240 */
/* Rows dropped from each end of the source to make 4:3 into 5:3. */
#define SH_CROP ((VF_H - (VF_W * SH_PANE_H / SH_PANE_W)) / 2)      /* 24 */

/* The single-photograph view decodes at this size rather than scaling the
 * gallery thumbnail: thumb_load takes any target, so there is no reason to
 * show someone a 252 px thumbnail blown up to most of the screen. */
/*
 * The photo screen: the picture on the right, everything else in a column
 * on the left, and nothing on anything else.
 *
 * 600x450 is 1600x1200 at exactly 6/16. thumb_load scales in sixteenths and
 * rounds DOWN so the picture fits the tile, so a well of any other size gets
 * the next step below it and a mat round the picture: the old 464x348 well
 * showed a 400x300 picture (4/16) inside 32 px of white on each side, which
 * is what "the image is so small" meant. At 600x450 a frame fills the well
 * edge to edge, and a quad's quadrants are 300x225 - 3/16, also exact.
 *
 * The column left of the well is what 800 leaves after the well and the page
 * margin, and it takes everything that is not the picture: BACK, the caption
 * as one fact per line, and the three buttons stacked at the foot. They used
 * to be a row under the picture, which spent 62 px of the height on a panel
 * that is short of height and not of width. 4:3 is kept - the sensor's
 * aspect - so the frame is not distorted to make room.
 *
 * The arithmetic is checked below rather than trusted, because every one of
 * these was a loose number in the draw code and the overlap was invisible
 * until someone opened a photograph on the bench.
 */
#define PH_W 600
#define PH_H 450
#define PH_TOP PAGE_M
/*
 * The picture on the far side, the column on the hand's side.
 *
 * It was the other way round - picture right, controls left - which put the
 * thumb on the photograph and the three controls a second hand away. Both
 * rectangles are placed through the hand: the column is an inset from the
 * hand's edge and the well fills what is left.
 */
#define PH_COL_W 162
static int ph_col_x(void) { return from_hand(PAGE_M, PH_COL_W); }
static int ph_well_x(void) { return s_right_hand ? PAGE_M : UI_W - PAGE_M - PH_W; }
/* The facts well runs on the column's own rail, flush with the three buttons
 * under it, so the column has one left edge and one right edge rather than a
 * container 8 px proud of its own contents and 8 px over the page margin.
 * Its type is inset instead. */
#define PH_FPAD INSET_TEXT
#define PH_BLK_PAD 12 /* the well's padding above and below its type */
/* What a facts line may span: INSET_TEXT on the left, the well's own
 * padding on the right, so no line runs into the well's edge. */
#define PH_FACT_W (PH_COL_W - PH_FPAD - PH_BLK_PAD)
/* The first caption line, under the back button: the well starts where the
 * button ends, because its tallest state needs every pixel (below). */
#define PH_CAP_Y (HD_BTN_Y + HD_BTN + PH_BLK_PAD)
/* K_TYPE_BODY->line_h, which _Static_assert cannot read. It said 18 - the bitmap
 * face's line - for as long as the assert below has existed, so the one check
 * standing between the caption and the buttons was measuring a column a third
 * shorter than the one being drawn. */
#define PH_LINE 24
#define PH_CAP_LINES 4    /* date, mode, place, and the short-wiggle note */
/* Three buttons, full column width, top to bottom: DELETE, SEND TO ROLL,
 * FAVOURITE - the harmless one nearest the thumb's rest at the foot of the
 * column and the one that deletes a photograph furthest from it. Written as
 * arithmetic rather than three literals because draw_photo() and hit_test()
 * both walk it, and the two used to carry different widths - 150 drawn
 * against 150 tested only by luck. */
/* 52, not 44: 6.1 mm on this glass, and the most the column has room for
 * with the two page buttons above the stack. */
#define PH_BTN_H 52
#define PH_BTN_W PH_COL_W
#define PH_BTN_GAP GRID   /* between buttons */
#define PH_BTN_BOT PAGE_M /* below the last button, to the bottom edge */
#define PH_BTN_Y(i) (UI_H - PH_BTN_BOT - (3 - (i)) * PH_BTN_H - (2 - (i)) * PH_BTN_GAP)
/* The previous and next photograph, side by side above the stack. Reviewing
 * the roll used to be gallery, tile, back, tile: the thumb can reach one tile
 * in the near column and then walk from there. */
#define PH_PN_H 52
#define PH_PN_W ((PH_COL_W - PH_BTN_GAP) / 2)
#define PH_PN_Y (PH_BTN_Y(0) - PH_BTN_GAP - PH_PN_H)

_Static_assert(PH_W * 3 == PH_H * 4, "photo pane is not 4:3");
_Static_assert(PH_TOP >= 2 && PH_TOP + PH_H + 2 <= UI_H, "the photo well's bevel runs off the screen");
_Static_assert(2 * PAGE_M + PH_W + 6 + PH_COL_W <= UI_W, "the control column runs into the well");
_Static_assert(PH_CAP_Y + PH_CAP_LINES * PH_LINE + 8 <= PH_PN_Y,
               "the caption runs into the page buttons");
/* The facts well at its tallest - date, mode, place, the MISSING line,
 * CAMERAS and the mark (CAPTION lines of 18) - a grid step clear of the page
 * buttons. draw_photo() sizes the well the same way. */
#define PH_WELL_MAX_H (2 * PH_BLK_PAD + 18 + 18 + 18 + (6 + 18) + (18 + 18 + 6 + 14))
_Static_assert(PH_CAP_Y - PH_BLK_PAD + PH_WELL_MAX_H + GRID <= PH_PN_Y,
               "the photo facts well runs into the page buttons");
_Static_assert(PH_BTN_Y(0) < PH_BTN_Y(1) && PH_BTN_Y(1) < PH_BTN_Y(2) &&
                   PH_BTN_Y(2) + PH_BTN_H < UI_H,
               "the buttons are out of order or fall off the bottom");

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
};

/* Where Back goes. One level, always, and never to a remembered screen. */
static const screen_t SCREEN_PARENT[SCR_COUNT] = {
    [SCR_MENU] = SCR_MENU, [SCR_SHOOT] = SCR_MENU,
    [SCR_LOOK] = SCR_MENU, [SCR_GALLERY] = SCR_MENU,
    [SCR_PHOTO] = SCR_GALLERY, [SCR_ROLL] = SCR_MENU, [SCR_SETTINGS] = SCR_MENU,
    [SCR_DISPLAY] = SCR_SETTINGS, [SCR_SOUND] = SCR_SETTINGS,
    [SCR_CONNECTION] = SCR_SETTINGS, [SCR_STORAGE] = SCR_SETTINGS,
    [SCR_ABOUT] = SCR_SETTINGS, [SCR_STATUS] = SCR_SETTINGS, [SCR_POWER] = SCR_MENU,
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
  DL_FILL, DL_RRECT, DL_ROUTLINE, DL_CUT, DL_DISC, DL_SCRIM, DL_TEXT,
  DL_SHBLIT, DL_SHBLIT1, DL_BLIT, DL_BITS, DL_FOCUS, DL_MASK, DL_HALF,
};
#define DL_OPS (DL_HALF + 1)
/* What the per-tile pass needs about a command without touching PSRAM:
 * its box, and whether it paints every pixel of that box (a fill, a blit)
 * or every pixel but its corners (a rounded rectangle, radius r). */
typedef struct {
  int16_t x0, y0, x1, y1;
  uint8_t r;
  uint8_t opaque; /* bit 0: paints its whole box (but the corners when r > 0) */
} dl_bb_t; /* 10 bytes; DL_MAX of them live in internal SRAM */
typedef struct {
  uint8_t op;
  int16_t sx, sy;             /* the view's shift: logical -> canvas */
  int16_t cx0, cy0, cx1, cy1; /* the view's clip, canvas coordinates */
  uint16_t col;
  int32_t a, b, c, d, e, g;
  float f0, f1, f2, f3, f4;
  const void *p;
} dl_cmd_t;
/* 384 x 10 bytes of internal SRAM for the boxes. The busiest frame seen is
 * an open move at about 230 commands; a fuller one draws direct. */
#define DL_MAX 384
#define DL_STR 8192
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
  b->r = 0;
  b->opaque = op == DL_FILL || op == DL_BLIT || op == DL_SHBLIT || op == DL_SHBLIT1 ||
              op == DL_HALF;
  s_dl.n++;
  c->op = op;
  c->sx = s_dl.sx; c->sy = s_dl.sy;
  c->cx0 = s_dl.cx0; c->cy0 = s_dl.cy0; c->cx1 = s_dl.cx1; c->cy1 = s_dl.cy1;
  return c;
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
    case COND_BROWNOUT: snprintf(out, cap, "POWER LOST"); return;
    case COND_ROLL_NO_SERVER: snprintf(out, cap, "NO SERVER"); return;
    default: snprintf(out, cap, "%s", sev_word(c->sev)); return;
  }
}

static void outline(int x, int y, int w, int h, uint16_t c) {
  fill(x, y, w, 1, c);
  fill(x, y + h - 1, w, 1, c);
  fill(x, y, 1, h, c);
  fill(x + w - 1, y, 1, h, c);
}

/**
 * A filled rectangle with its corners taken off, and the corners are smooth.
 *
 * The first version searched for each row's inset with integer arithmetic and
 * filled a hard run, so every corner was a little flight of stairs - four of
 * them on every row of the menu, which is the one thing on the screen the eye
 * runs along. A 14 px radius drawn in whole pixels has about five visible
 * steps in it, and five steps is a corner that looks drawn rather than made.
 *
 * So the corner is sampled rather than searched. For every pixel inside the
 * corner's box, the distance from the arc's centre gives the fraction of that
 * pixel the shape covers, and the fraction is a blend into whatever is behind
 * it. One square root per corner pixel - 4 x 14 x 14 of them, under 800 for a
 * menu row - and the rest of the rectangle is still whole-row fills.
 *
 * Nothing behind a corner is assumed: it reads the canvas and mixes into it,
 * so a card over a photograph is as correct as a card over the ground.
 */
/*
 * Coverage of a rounded corner of radius r, r*r bytes, (dx, dy) counted
 * inward from the corner's outer edges: 255 inside the arc, 0 outside, the
 * ramp across the one pixel the edge crosses. Kept for the last few radii;
 * this interface uses two or three.
 */
#define CORNER_R_MAX 32
static const uint8_t *corner_cov(int r) {
  /* In PSRAM: a corner reads r*r bytes of it per tile, through the cache,
   * and internal SRAM is the pool this board runs out of first. */
  static int cache_r[4];
  static uint8_t *cache[4];
  static int next;
  if (r > CORNER_R_MAX) r = CORNER_R_MAX;
  for (int i = 0; i < 4; i++) {
    if (cache[i] != NULL && cache_r[i] == r) return cache[i];
  }
  const int slot = next++ & 3;
  if (cache[slot] == NULL) {
    cache[slot] = heap_caps_aligned_calloc(64, 1, CORNER_R_MAX * CORNER_R_MAX, MALLOC_CAP_SPIRAM);
    if (cache[slot] == NULL) return NULL; /* out of PSRAM: square corners */
  }
  cache_r[slot] = r;
  const float rf = (float)r;
  for (int dy = 0; dy < r; dy++) {
    for (int dx = 0; dx < r; dx++) {
      const float ox = (float)(r - dx) - 0.5f;
      const float oy = (float)(r - dy) - 0.5f;
      float cov = rf - sqrtf(ox * ox + oy * oy) + 0.5f;
      if (cov <= 0.0f) cov = 0.0f;
      if (cov > 1.0f) cov = 1.0f;
      cache[slot][dy * r + dx] = (uint8_t)(int)(cov * 255.0f + 0.5f);
    }
  }
  return cache[slot];
}

/** A hard frame `t` px thick, inside the rectangle (#280). */
static void frame(int x, int y, int w, int h, int t, uint16_t c) {
  fill(x, y, w, t, c);
  fill(x, y + h - t, w, t, c);
  fill(x, y + t, t, h - 2 * t, c);
  fill(x + w - t, y + t, t, h - 2 * t, c);
}

static void round_rect(int x, int y, int w, int h, int r, uint16_t c) {
  r = 0; /* #280: no round corner anywhere */
  if (r * 2 > w) r = w / 2;
  if (r * 2 > h) r = h / 2;
  if (r < 1) {
    fill(x, y, w, h, c);
    return;
  }
  if (r > CORNER_R_MAX) r = CORNER_R_MAX;
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_RRECT, x, y, x + w, y + h);
    if (k) {
      k->a = x; k->b = y; k->c = w; k->d = h; k->e = r; k->col = c;
      /* Opaque everywhere but its corners; the per-tile pass knows the radius. */
      s_dl.bb[s_dl.n - 1].r = (uint8_t)r;
      s_dl.bb[s_dl.n - 1].opaque = 1;
    }
    return;
  }

  /* The middle: every row that no corner reaches. */
  fill(x, y + r, w, h - 2 * r, c);
  /* The straight parts of the top and bottom edges. */
  fill(x + r, y, w - 2 * r, r, c);
  fill(x + r, y + h - r, w - 2 * r, r, c);

  /*
   * The four corners, sampled from a coverage table.
   *
   * Coverage at (dx, dy) inside a corner of radius r depends on r alone, so
   * it is computed once per radius and kept: a corner is then r*r byte
   * reads and blends, not r*r square roots. And each corner is tested
   * against the window on its own before any of that - a card that spans
   * forty tiles has a corner in four of them, and the other thirty-six used
   * to pay for all four corners every frame. Profiled on the panel (0.4.58,
   * #177) at 4.6 ms of a 13 ms menu frame; this is most of that back.
   */
  const uint8_t *cov = corner_cov(r);
  if (cov == NULL) {
    fill(x, y, w, r, c);
    fill(x, y + h - r, w, r, c);
    return;
  }
  const gfx_target_t *t = TG;
  const int cx[2] = {x, x + w - r};         /* left corners start, right corners start */
  const int cy[2] = {y, y + h - r};
  for (int a = 0; a < 2; a++) {
    for (int b = 0; b < 2; b++) {
      /* This corner's box, clipped to the window. */
      int bx0 = cx[a] > t->x0 ? cx[a] : t->x0, by0 = cy[b] > t->y0 ? cy[b] : t->y0;
      int bx1 = cx[a] + r < CV_X1(t) ? cx[a] + r : CV_X1(t);
      int by1 = cy[b] + r < CV_Y1(t) ? cy[b] + r : CV_Y1(t);
      if (bx0 >= bx1 || by0 >= by1) continue;
      for (int py = by0; py < by1; py++) {
        /* Distance index from the corner's outer edge: dy counts inward. */
        const int dy = b == 0 ? py - cy[0] : (cy[1] + r - 1) - py;
        const uint8_t *row = cov + (size_t)dy * (size_t)r;
        uint16_t *dst = cv_ptr(t, bx0, py);
        for (int px = bx0; px < bx1; px++, dst++) {
          const int dx = a == 0 ? px - cx[0] : (cx[1] + r - 1) - px;
          const int k = row[dx];
          if (k == 0) continue;
          *dst = k >= 254 ? c : mix(*dst, c, k);
        }
      }
    }
  }
}

/** A one-pixel rounded outline, on the shape round_rect() would fill. */
static void round_outline(int x, int y, int w, int h, int r, uint16_t c) {
  r = 0; /* #280 */
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_ROUTLINE, x, y, x + w, y + h);
    if (k) { k->a = x; k->b = y; k->c = w; k->d = h; k->e = r; k->col = c; }
    return;
  }
  if (r * 2 > w) r = w / 2;
  if (r * 2 > h) r = h / 2;
  fill(x + r, y, w - 2 * r, 1, c);
  fill(x + r, y + h - 1, w - 2 * r, 1, c);
  fill(x, y + r, 1, h - 2 * r, c);
  fill(x + w - 1, y + r, 1, h - 2 * r, c);
  const gfx_target_t *t = TG;
  if (x + w <= t->x0 || y + h <= t->y0 || x >= CV_X1(t) || y >= CV_Y1(t)) return;
  /*
   * The corner's 1 px ring: the area between the circle of radius r and the
   * one of r - 1, sampled at the pixel centre like round_rect() and disc().
   *
   * It used to take its coverage from the outer edge alone (r - d), which
   * gave a pixel in the middle of the ring half the ink the straight edges
   * get. Every corner's keyline faded to half and the face under it showed
   * through: a dark bite on the corners of every outlined control.
   */
  const float rf = (float)r;
  for (int dy = 0; dy < r; dy++) {
    for (int dx = 0; dx < r; dx++) {
      const float ox = (float)(r - dx) - 0.5f, oy = (float)(r - dy) - 0.5f;
      const float d = sqrtf(ox * ox + oy * oy);
      float outer = rf - d + 0.5f, inner = rf - 1.0f - d + 0.5f;
      outer = outer < 0.0f ? 0.0f : outer > 1.0f ? 1.0f : outer;
      inner = inner < 0.0f ? 0.0f : inner > 1.0f ? 1.0f : inner;
      const float cov = outer - inner;
      if (cov <= 0.0f) continue;
      const int k = (int)(cov * 255.0f + 0.5f);
      const int xs[2] = {x + dx, x + w - 1 - dx};
      const int ys[2] = {y + dy, y + h - 1 - dy};
      for (int a = 0; a < 2; a++)
        for (int b = 0; b < 2; b++) {
          if (!cv_in(t, xs[a], ys[b])) continue;
          uint16_t *p = cv_ptr(t, xs[a], ys[b]);
          /* Full ink exactly, as the straight edges are filled. */
          *p = k >= 254 ? c : mix(*p, c, k);
        }
    }
  }
}

/**
 * The inverse: put the corners back to the colour behind them.
 *
 * For a rectangle whose fill is already on the canvas - a blit of another
 * frame, say - where the shape still has to be the product's shape. Sampled
 * like round_rect() so the radius can be fractional, which it has to be: a
 * corner that steps through 14, 13, 12 in whole pixels while a card grows
 * flickers along its edge.
 */
static void cut_corners(int x, int y, int w, int h, float rad, uint16_t behind) {
  rad = 0.0f; /* #280: pictures keep their corners */
  if (rad < 0.4f) return;
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_CUT, x, y, x + w, y + h);
    if (k) { k->a = x; k->b = y; k->c = w; k->d = h; k->f0 = rad; k->col = behind; }
    return;
  }
  const gfx_target_t *t = TG;
  if (x + w <= t->x0 || y + h <= t->y0 || x >= CV_X1(t) || y >= CV_Y1(t)) return;
  const int r = (int)rad + 1;
  for (int dy = 0; dy < r; dy++) {
    for (int dx = 0; dx < r; dx++) {
      const float ox = rad - (float)dx - 0.5f;
      const float oy = rad - (float)dy - 0.5f;
      if (ox < 0.0f || oy < 0.0f) continue;
      float cov = sqrtf(ox * ox + oy * oy) - rad + 0.5f;
      if (cov <= 0.0f) continue;
      if (cov > 1.0f) cov = 1.0f;
      const int k = (int)(cov * 255.0f + 0.5f);
      const int xs[2] = {x + dx, x + w - 1 - dx};
      const int ys[2] = {y + dy, y + h - 1 - dy};
      for (int a = 0; a < 2; a++) {
        for (int b = 0; b < 2; b++) {
          if (!cv_in(t, xs[a], ys[b])) continue;
          uint16_t *d = cv_ptr(t, xs[a], ys[b]);
          *d = k >= 254 ? behind : mix(*d, behind, k);
        }
      }
    }
  }
}

/**
 * A disc, sampled the same way as the corners above: a toggle's knob. The
 * marks are tables (icon_mask()), cut by the same edge rule.
 */
static void disc(int cx, int cy, float r, uint16_t c) {
  if (s_dl.rec) {
    const int e = (int)r + 2;
    dl_cmd_t *k = dl_push(DL_DISC, cx - e, cy - e, cx + e + 1, cy + e + 1);
    if (k) { k->a = cx; k->b = cy; k->f0 = r; k->col = c; }
    return;
  }
  PX_BLEND((size_t)((2.0f * r + 2.0f) * (2.0f * r + 2.0f)));

  const gfx_target_t *t = TG;
  int x0 = (int)(cx - r) - 1, x1 = (int)(cx + r) + 1;
  int y0 = (int)(cy - r) - 1, y1 = (int)(cy + r) + 1;
  if (x0 < t->x0) x0 = t->x0;
  if (y0 < t->y0) y0 = t->y0;
  if (x1 >= CV_X1(t)) x1 = CV_X1(t) - 1;
  if (y1 >= CV_Y1(t)) y1 = CV_Y1(t) - 1;
  for (int py = y0; py <= y1; py++) {
    uint16_t *row = cv_ptr(t, t->x0, py) - t->x0;
    for (int px = x0; px <= x1; px++) {
      const float ox = (float)px + 0.5f - (float)cx;
      const float oy = (float)py + 0.5f - (float)cy;
      float cov = r - sqrtf(ox * ox + oy * oy) + 0.5f;
      if (cov <= 0.0f) continue;
      if (cov > 1.0f) cov = 1.0f;
      const int k = (int)(cov * 255.0f + 0.5f);
      row[px] = k >= 254 ? c : mix(row[px], c, k);
    }
  }
}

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

/*
 * The edge of a control, for the ground it stands on.
 *
 * K_EDGE is 4.6-5.1:1 on the dark grounds and 3.4:1 on K_OFF. On a row
 * under a finger - the launch shade - it is about 2:1, a grey halfway between
 * the dark control and the pink row, and invisible against both. There the
 * edge is the dark ink the row's own words are set in; on any other ground
 * where the keyline does not reach 3:1, the row's quiet ink. A row keeps two
 * inks, not three, and the control reads as a cut-out in it.
 */
static uint16_t edge_ink(uint16_t ground) {
  if (contrast(K_EDGE, ground) >= 3.0f) return K_EDGE;
  if (contrast(K_PRESS_INK, ground) >= 3.0f) return K_PRESS_INK;
  return dim_ink(K_INK, ground);
}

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
  const int br = (tint >> 11) & 0x1F, bg = (tint >> 5) & 0x3F, bb = tint & 0x1F;
  uint16_t lr[32], lg[64], lb[32];
  for (int i = 0; i < 32; i++) {
    lr[i] = (uint16_t)((i + (((br - i) * k) >> 8)) << 11);
    lb[i] = (uint16_t)(i + (((bb - i) * k) >> 8));
  }
  for (int i = 0; i < 64; i++) lg[i] = (uint16_t)((i + (((bg - i) * k) >> 8)) << 5);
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
      for (int i = 0; i < end; i++) {
        const uint16_t p = row[i];
        row[i] = (uint16_t)(lr[p >> 11] | lg[(p >> 5) & 0x3F] | lb[p & 0x1F]);
      }
      c += n8 * 8;
      end = w;
    }
#endif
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
  if (s_dl.rec) {
    dl_cmd_t *k = dl_push(DL_FOCUS, x - 6, y - 6, x + w + 6, y + h + 6);
    if (k) { k->a = x; k->b = y; k->c = w; k->d = h; k->e = r; k->col = ink; }
    return;
  }
  if (!UI_FOCUS_VISIBLE) return;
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
  for (int row = 0; row < h; row++) {
    const uint8_t *src = bits + (size_t)row * stride;
    for (int col = 0; col < w; col++) {
      if (!(src[col >> 3] & (0x80 >> (col & 7)))) continue;
      if (scale == 1) px_set(x + col, y + row, ink);
      else fill(x + col * scale, y + row * scale, scale, scale, ink);
    }
  }
}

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
   * was set at twice its face, 11 after). */
  enum { GLYPH_X_MAX = 320 };
  int16_t us[GLYPH_X_MAX];
  if (c1 > GLYPH_X_MAX) c1 = GLYPH_X_MAX;
  for (int c = c0; c < c1; c++) us[c] = (int16_t)(((2 * c + 1) * 128) / sc - 128);
  for (int r = 0; r < gh; r++) {
    const int py = gy + r;
    if (py < t->y0 || py >= CV_Y1(t)) continue;
    /* Source position of this row's centre, in 1/256 px. */
    const int v = ((2 * r + 1) * 128) / sc - 128;
    const int y0 = v >> 8, fy = v & 255;
    const uint8_t *r0 = y0 >= 0 && y0 < g->h ? g->cov + (size_t)y0 * g->w : NULL;
    const uint8_t *r1 = y0 + 1 >= 0 && y0 + 1 < g->h ? g->cov + (size_t)(y0 + 1) * g->w : NULL;
    uint16_t *dst = cv_ptr(t, gx, py);
    for (int c = c0; c < c1; c++) {
      const int uu = us[c];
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
  for (; *s; s++) {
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
 * when a lens lost it, and K_OFF for a cell that is empty. `dark` no longer
 * selects a second set of tones - the tones read on both grounds.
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
      const int k = cell / 6 > 0 ? cell / 6 : 1;
      fill(cx, y, cell, k, K_INK);
      fill(cx, y + cell - k, cell, k, K_INK);
      fill(cx, y + k, k, cell - 2 * k, K_INK);
      fill(cx + cell - k, y + k, k, cell - 2 * k, K_INK);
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

static void four_mark(int x, int y, int cell, const fm_cell_t *st, bool dark) {
  (void)dark;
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
/* The icon set                                                        */
/*                                                                     */
/* One construction rule for every drawn mark that is not type: a 22 px */
/* box, 2.5 px strokes, every edge antialiased. The font is ASCII       */
/* 32..126 and carries none of these, so they are drawn here.           */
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

/*
 * The marks, and why they are tables.
 *
 * Every one of them used to be drawn live out of a stroke, a ring and a disc
 * primitive, which took a square root per edge pixel per tile - a menu frame paid for
 * five rows of them in every tile they touched, and the power mark was a ring
 * and a stroke blended over each other, so the stem's root was inked twice.
 *
 * Now each mark is a signed distance, sampled once into a 24 x 24 coverage
 * table in PSRAM the first time it is asked for, the way corner_cov() keeps
 * its corners: the union of a mark's parts is the minimum of their
 * distances, so a join is inked once. Drawing one is mask_blit(): a byte read
 * and a mix per covered pixel, no float, no root. The geometry below is in
 * the box's own pixels with (0, 0) at its centre, y down.
 */
#define ICON_BOX 22
#define ICON_HW 1.25f /* half of the 2.5 px stroke */
#define ICON_PX (ICON_BOX + 2) /* the box and a pixel of edge round it */

typedef enum {
  ICON_BACK,     /* an arrow: the way out of a screen */
  ICON_PREV,     /* a chevron: the page or the item before */
  ICON_NEXT,     /* a chevron: the page or the item after, and a row that opens a screen */
  ICON_BOLT,     /* the flash */
  ICON_STAR,     /* a favourite */
  ICON_POWER,    /* the power mark: a ring open at the top, and its stem */
  ICON_LOOK,     /* the four frames, one of them chosen */
  ICON_GALLERY,  /* the four frames, all of them */
  ICON_ROLL,     /* two rings: the party and its guests */
  ICON_SETTINGS, /* three tracks with their knobs */
  ICON_N
} icon_t;

typedef struct {
  uint8_t x0, y0, x1, y1; /* the inked part of the table */
  uint8_t cov[ICON_PX * ICON_PX];
} icon_mask_t;

/* 10 x 580 bytes of PSRAM; two bytes of internal SRAM say which are built. */
static EXT_RAM_BSS_ATTR icon_mask_t s_icons[ICON_N];
static uint16_t s_icon_built;
_Static_assert(ICON_N <= 16, "s_icon_built has a bit per mark");

static float icon_clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static float icon_min(float a, float b) { return a < b ? a : b; }

/* Distance to the segment a-b, less the stroke's half width. */
static float sd_line(float x, float y, float ax, float ay, float bx, float by) {
  const float vx = bx - ax, vy = by - ay, qx = x - ax, qy = y - ay;
  const float t = icon_clamp01((qx * vx + qy * vy) / (vx * vx + vy * vy));
  const float dx = qx - t * vx, dy = qy - t * vy;
  return sqrtf(dx * dx + dy * dy) - ICON_HW;
}

/* A box of half sides hx, hy round (cx, cy), corners of radius r: filled. */
static float sd_box(float x, float y, float cx, float cy, float hx, float hy, float r) {
  const float qx = fabsf(x - cx) - (hx - r), qy = fabsf(y - cy) - (hy - r);
  const float ox = qx > 0.0f ? qx : 0.0f, oy = qy > 0.0f ? qy : 0.0f;
  return sqrtf(ox * ox + oy * oy) + icon_min(qx > qy ? qx : qy, 0.0f) - r;
}

/* The same box as a 2.5 px outline whose outer edge is the box's edge. */
static float sd_box_line(float x, float y, float cx, float cy, float hx, float hy, float r) {
  return fabsf(sd_box(x, y, cx, cy, hx - ICON_HW, hy - ICON_HW, r - ICON_HW)) - ICON_HW;
}

/* A ring of radius r round (cx, cy), stroked. */
static float sd_ring(float x, float y, float cx, float cy, float r) {
  const float dx = x - cx, dy = y - cy;
  return fabsf(sqrtf(dx * dx + dy * dy) - r) - ICON_HW;
}

/* A filled polygon: distance to the nearest edge, negative inside (even-odd). */
static float sd_poly(float x, float y, const float (*v)[2], int n) {
  float d = 1e9f;
  bool inside = false;
  for (int i = 0, j = n - 1; i < n; j = i++) {
    const float ax = v[j][0], ay = v[j][1], bx = v[i][0], by = v[i][1];
    d = icon_min(d, sd_line(x, y, ax, ay, bx, by) + ICON_HW);
    if ((by > y) != (ay > y) && x < ax + (bx - ax) * (y - ay) / (by - ay)) inside = !inside;
  }
  return inside ? -d : d;
}

/* The power ring: radius 8 round (0, 1), open at the top from -40 to +40
 * degrees, round ends. */
static float sd_power_ring(float x, float y) {
  const float cy = 1.0f, r = 8.0f, s = 0.6427876f, c = 0.7660444f; /* sin, cos 40 deg */
  const float dx = x, dy = y - cy;
  /* Inside the gap, measured from the top clockwise: the nearer end. */
  if (dy < 0.0f && fabsf(dx) * c < -dy * s) {
    const float ex = dx < 0.0f ? -r * s : r * s, ey = -r * c;
    const float qx = dx - ex, qy = dy - ey;
    return sqrtf(qx * qx + qy * qy) - ICON_HW;
  }
  return fabsf(sqrtf(dx * dx + dy * dy) - r) - ICON_HW;
}

/* Signed distance from (x, y) to mark `id`. */
static float icon_sd(icon_t id, float x, float y) {
  switch (id) {
    case ICON_BACK: /* a shaft and a head, distinct from the chevron at a glance */
      return icon_min(sd_line(x, y, -8.0f, 0.0f, 8.0f, 0.0f),
                      icon_min(sd_line(x, y, -8.0f, 0.0f, -1.0f, -7.0f),
                               sd_line(x, y, -8.0f, 0.0f, -1.0f, 7.0f)));
    case ICON_PREV:
    case ICON_NEXT: {
      const float d = id == ICON_NEXT ? 1.0f : -1.0f;
      return icon_min(sd_line(x, y, -3.75f * d, -7.0f, 3.75f * d, 0.0f),
                      sd_line(x, y, -3.75f * d, 7.0f, 3.75f * d, 0.0f));
    }
    case ICON_BOLT: {
      static const float V[7][2] = {
          {-0.4f, -8.0f}, {4.2f, -8.0f}, {1.2f, -1.6f}, {4.6f, -1.6f},
          {-2.2f, 8.0f},  {-0.4f, 0.8f}, {-4.2f, 0.8f},
      };
      return sd_poly(x, y, V, 7);
    }
    case ICON_STAR: {
      /* Five points, outer radius 9.5 and inner 4.2, point up, set 0.6 px
       * low so the mass sits on the box's centre rather than its tips. */
      float v[10][2];
      for (int i = 0; i < 10; i++) {
        const float a = (float)i * 0.62831853f; /* 36 degrees */
        const float rr = (i & 1) ? 4.2f : 9.5f;
        v[i][0] = rr * sinf(a);
        v[i][1] = -rr * cosf(a) + 0.6f;
      }
      return sd_poly(x, y, (const float (*)[2])v, 10);
    }
    case ICON_POWER:
      return icon_min(sd_power_ring(x, y), sd_line(x, y, 0.0f, -10.0f, 0.0f, 0.0f));
    case ICON_LOOK:
    case ICON_GALLERY: {
      /* Four cells of 9.5 with a 3 px gap: the box exactly. */
      float d = 1e9f;
      for (int n = 0; n < 4; n++) {
        const float cx = (n % 2) ? 6.25f : -6.25f, cy = (n / 2) ? 6.25f : -6.25f;
        const bool solid = id == ICON_GALLERY || n == 1;
        d = icon_min(d, solid ? sd_box(x, y, cx, cy, 4.75f, 4.75f, 1.5f)
                              : sd_box_line(x, y, cx, cy, 4.75f, 4.75f, 1.5f));
      }
      return d;
    }
    case ICON_ROLL:
      return icon_min(sd_ring(x, y, -3.75f, 0.0f, 6.0f), sd_ring(x, y, 3.75f, 0.0f, 6.0f));
    case ICON_SETTINGS: {
      static const float KNOB[3] = {-4.5f, 3.5f, -1.0f};
      float d = 1e9f;
      for (int n = 0; n < 3; n++) {
        const float ty = -7.0f + 7.0f * (float)n;
        d = icon_min(d, sd_line(x, y, -9.75f, ty, 9.75f, ty));
        const float kx = x - KNOB[n], ky = y - ty;
        d = icon_min(d, sqrtf(kx * kx + ky * ky) - 3.25f);
      }
      return d;
    }
    default: return 1e9f;
  }
}

/* The table for `id`, sampled on first use. Recording calls this, so the
 * replay never builds anything. */
static const icon_mask_t *icon_mask(icon_t id) {
  icon_mask_t *m = &s_icons[id];
  if (s_icon_built & (1u << id)) return m;
  int x0 = ICON_PX, y0 = ICON_PX, x1 = 0, y1 = 0;
  for (int j = 0; j < ICON_PX; j++) {
    for (int i = 0; i < ICON_PX; i++) {
      const float x = (float)i + 0.5f - ICON_PX / 2.0f, y = (float)j + 0.5f - ICON_PX / 2.0f;
      const int k = (int)(icon_clamp01(0.5f - icon_sd(id, x, y)) * 255.0f + 0.5f);
      m->cov[j * ICON_PX + i] = (uint8_t)k;
      if (k == 0) continue;
      if (i < x0) x0 = i;
      if (j < y0) y0 = j;
      if (i + 1 > x1) x1 = i + 1;
      if (j + 1 > y1) y1 = j + 1;
    }
  }
  if (x1 <= x0) x0 = y0 = x1 = y1 = 0;
  m->x0 = (uint8_t)x0; m->y0 = (uint8_t)y0; m->x1 = (uint8_t)x1; m->y1 = (uint8_t)y1;
  s_icon_built |= (uint16_t)(1u << id);
  return m;
}

/** Mark `id` centred on (cx, cy), in `ink`. */
static void icon(icon_t id, int cx, int cy, uint16_t ink) {
  /* #280: a mark is a character in the label face, or nothing. */
  (void)icon_mask;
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
 *                it is a control (edge_ink): K_SURFACE on the page, K_OFF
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

static uint16_t ctl_rest_face(uint16_t ground) { return ground == K_GROUND ? K_SURFACE : K_OFF; }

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

/* ------------------------------------------------------------------ */
/* The start                                                           */
/* ------------------------------------------------------------------ */

/*
 * The start (#245): the ODD JOBS mark, the four cameras answering under it,
 * and the four becoming the SHOOT card's mark as the menu builds round them.
 *
 * It replaced the boot field, a lattice of 900 glyphs that grew over 3.8 s
 * and coloured a quadrant per camera, and the menu cascade after it. The
 * field said which camera answered in colour alone and ended on a menu that
 * cut in. This says it with the four cells the menu card already uses, and
 * the cells it ends on are the card's own.
 *
 * Monochrome until the build: the mark and the cells are K_INK on K_GROUND,
 * a slot not yet answered is a K_INK_QUIET outline, a camera given up on is
 * that outline in K_INK. The launch shade arrives once, as the card growing
 * out of the cells' own box: the start's one colour event.
 *
 * The mark is the 128 px bake with its box on the panel's centre. It sat on
 * its coverage centroid across, because the symbol is heavier on its right
 * than its box, which put the box 18 px left of centre: on the glass, with
 * the cells centred under it, that read as a mark off centre (#280). The
 * centroid still places it down the panel, where it is within a pixel of the
 * box's middle. The cells sit ST_MARK_GAP under its box, 2 x 2, CAM1 top
 * left, in the card's order.
 */
#define ST_MARK_W UI_MARK_ODD_JOBS_128_W
#define ST_MARK_H UI_MARK_ODD_JOBS_128_H
#define ST_MARK_X ((UI_W - ST_MARK_W) / 2)
#define ST_MARK_Y (UI_H / 2 - (UI_MARK_ODD_JOBS_128_CY_Q8 + 128) / 256)
#define ST_CELL0 24    /* a cell under the mark */
#define ST_GAP0 6      /* between two of them */
#define ST_KEY0 2      /* a cell's outline at that size */
#define ST_MARK_GAP 40 /* the mark's box foot to the cells' top */
_Static_assert(ST_MARK_Y + ST_MARK_H + ST_MARK_GAP + 2 * ST_CELL0 + ST_GAP0 <= UI_H - 24,
               "the cells under the mark run off the panel");

/*
 * a to b at k (0..255), each channel rounded to nearest.
 *
 * mix() truncates each channel, so every level sits a step toward `a`, and
 * red and blue (5 bits) lose more than green (6 bits). The start's fades pass
 * through every level and must land exactly on their ends, so they round.
 */
static uint16_t mix_even(uint16_t a, uint16_t b, int k) {
  if (k <= 0) return a;
  if (k >= 255) return b;
  const int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  const int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  const int r = ar + (((br - ar) * k + 128) >> 8);
  const int g = ag + (((bg - ag) * k + 128) >> 8);
  const int bl = ab + (((bb - ab) * k + 128) >> 8);
  return (uint16_t)((r << 11) | (g << 5) | bl);
}

/*
 * K_GROUND to `ink` at visibility k (0..255), through neutral greys.
 *
 * The inks are warm, and a straight mix to a warm cream passes through
 * khaki: at a fifth of the way K_INK on the ground is 4A4841, which reads as
 * olive on the dark panel, and where green's sixth bit rounds up it leans
 * green outright. So the dark half is code-neutral grey of the same
 * lightness, and the warmth comes in with the light, on k squared.
 */
static uint16_t fade_in(uint16_t ink, int k) {
  if (k <= 0) return K_GROUND;
  if (k >= 255) return ink;
  /* #280: a straight line from the ground. On the near-black ground the dark
   * half was pulled to grey so green's sixth bit could not tint it; the
   * ground is blue now, and a fade that starts grey leaves the ground on its
   * first step. */
  return mix_even(K_GROUND, ink, k);
}

/** The ODD JOBS mark at its place, `dy` px down, in `ink`. Coverage, never
 *  stepped, never redrawn: a fade moves the ink, not the pixels. */
static void odd_mark(int dy, uint16_t ink) {
  mask_blit(UI_MARK_ODD_JOBS_128, ST_MARK_W, ST_MARK_H, ST_MARK_W, ST_MARK_X, ST_MARK_Y + dy, ink);
}

/*
 * The maker's mark while the camera goes away (#245): going to sleep,
 * restarting and switching off show the ODD JOBS mark the start opens on, at
 * the same place, so a camera opens and closes on one picture. It was the
 * KINO D4 wordmark (logo_kino_d4.h); that bake is not drawn any more, which
 * gives back the flash the 128 px mark costs.
 *
 * `k` is its visibility, 0 the ground alone, 255 full: through the neutral
 * greys (fade_in()), like the start.
 */
static void leave_mark(int k) {
  if (k > 0) odd_mark(0, fade_in(K_MARK, k));
}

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

static void render_screen(void *ctx) {
  (void)ctx;
  const bool was = s_in_render;
  s_in_render = true;
  if (s_kdp.plate_on) draw_plate();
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

/* How long this build runs: the whole of it, or what a finger left. */
static int32_t start_build_ms(void) { return s_anim.st_quick ? MOTION_START_CUT_MS : MOTION_START_BUILD_MS; }

/* When the build ends, from the first frame; INT32_MAX before it starts. */
static int32_t start_end_ms(void) {
  return s_anim.st_exit < 0 ? INT32_MAX : s_anim.st_exit + start_build_ms();
}

/**
 * How far cell k is filled at `ms`, 0..1: from its turn, over
 * MOTION_START_CELL_IN_MS, or faster when less of the build is left, never
 * under MOTION_START_LATE_FILL_MS for a camera heard during the build. No
 * heard camera's turn falls on or after the build's last frame:
 * start_hear() and start_input() pull it inside.
 */
static float start_cell_k(int k, int32_t ms) {
  const int32_t at = s_anim.st_fill[k];
  if (at < 0 || ms <= at) return 0.0f;
  const int32_t left = start_end_ms() - at;
  const int32_t dur = left < MOTION_START_CELL_IN_MS ? left : MOTION_START_CELL_IN_MS;
  if (dur <= 0) return 0.0f;
  return span01((float)ms, (float)at, (float)(at + dur));
}

/** The cells drawn filled at `ms`, bit k for CAM(k+1). */
static uint8_t start_shown(int32_t ms) {
  uint8_t m = 0;
  for (int k = 0; k < 4; k++)
    if (start_cell_k(k, ms) > 0.0f) m |= (uint8_t)(1u << k);
  return m;
}

/*
 * The start's wait, MOTION_START_WAIT_MS from its first frame. Inside it a
 * lens that has not answered is still booting, not down: the conditions do
 * not call it down (conditions_scan()). A full start ends after the wait and
 * never sees this; a start cut by a finger or a key lands the menu inside it,
 * and the card says nothing wrong until a lens is late. Its own clock, not
 * s_anim.start_us, which the next move overwrites. 8 bytes.
 */
static int64_t s_start_from_us;
static bool lens_grace(void) {
  if (s_start_from_us == 0) return false;
  const int64_t d = esp_timer_get_time() - s_start_from_us;
  return d >= 0 && d < (int64_t)MOTION_START_WAIT_MS * 1000;
}

/*
 * The menu card reads s_cams and the conditions, and the start lands on the
 * card, so they have to say what the start drew: a camera filled on the
 * glass is online on the card and in its status line, one left an outline is
 * not. Only `online` is written. The rest of each struct waits for the first
 * cams_refresh() after the start, which conditions_scan() does not need: it
 * reads `online`, and the firmware only from a camera with one.
 */
static void start_tell(uint8_t shown) {
  if (shown == s_anim.st_told) return;
  s_anim.st_told = shown;
  for (int i = 0; i < 4; i++) s_cams[i].online = (shown >> i) & 1u;
  conditions_scan(s_cams, lens_grace());
}

/*
 * What the cameras said, read before the frame and never in it.
 *
 * camlink_online_mask() is one atomic byte: no channel lock, so a dead node
 * whose HELLO holds its lock cannot stall the frame. A camera seen for the
 * first time gets its turn to fill: when it answered, but not before
 * MOTION_START_CELL_FROM_MS and not within MOTION_START_CELL_GAP_MS of a
 * turn already given, so four that answer at once still fill one by one,
 * slot order breaking the tie.
 */
static void start_hear(int32_t ms) {
  const uint8_t on = camlink_online_mask();
  for (int i = 0; i < 4; i++) {
    if (s_anim.st_seen[i] >= 0 || !(on & (1u << i))) continue;
    int32_t at = ms > MOTION_START_CELL_FROM_MS ? ms : MOTION_START_CELL_FROM_MS;
    for (int j = 0; j < 4; j++)
      if (s_anim.st_fill[j] >= 0 && s_anim.st_fill[j] + MOTION_START_CELL_GAP_MS > at)
        at = s_anim.st_fill[j] + MOTION_START_CELL_GAP_MS;
    /* Heard during the build: the cell still opens, and lands filled. Its
     * turn comes at least MOTION_START_LATE_FILL_MS before the build ends
     * and never before the frame it was heard on. Heard later than that, it
     * is not heard by the start: it lands an outline and the menu's next
     * cams_refresh() fills it, rather than a cell that pops in one frame. */
    if (s_anim.st_exit >= 0) {
      const int32_t last = start_end_ms() - MOTION_START_LATE_FILL_MS;
      if (ms > last) continue;
      if (at > last) at = last;
    }
    s_anim.st_seen[i] = (int16_t)ms;
    s_anim.st_fill[i] = (int16_t)(at < 30000 ? at : 30000);
  }
}

/* The cameras heard so far, bit i for CAM(i+1). */
static uint8_t start_heard(void) {
  uint8_t m = 0;
  for (int i = 0; i < 4; i++)
    if (s_anim.st_seen[i] >= 0) m |= (uint8_t)(1u << i);
  return m;
}

/*
 * When the build begins: the last cell in and settled, or the wait over. A
 * camera heard just before the wait ends does not push the build past it:
 * the build starts by WAIT + MISSING + SETTLE whatever is still filling, and
 * a cell still filling finishes inside the travel.
 */
static void start_decide(int32_t ms) {
  if (s_anim.st_exit >= 0) return;
  uint8_t unseen = 0;
  int32_t last = 0;
  for (int i = 0; i < 4; i++) {
    if (s_anim.st_fill[i] < 0) unseen |= (uint8_t)(1u << i);
    else if (s_anim.st_fill[i] + MOTION_START_CELL_IN_MS > last) last = s_anim.st_fill[i] + MOTION_START_CELL_IN_MS;
  }
  int32_t go_at = -1;
  if (unseen == 0) {
    go_at = last + MOTION_START_SETTLE_MS;
    if (go_at < MOTION_START_MIN_HOLD_MS) go_at = MOTION_START_MIN_HOLD_MS;
  } else if (ms >= MOTION_START_WAIT_MS) {
    if (s_anim.st_missing == 0) s_anim.st_missing = unseen;
    go_at = MOTION_START_WAIT_MS + MOTION_START_MISSING_MS + MOTION_START_SETTLE_MS;
  }
  const int32_t cap = MOTION_START_WAIT_MS + MOTION_START_MISSING_MS + MOTION_START_SETTLE_MS;
  if (go_at > cap) go_at = cap;
  if (go_at >= 0 && ms >= go_at) s_anim.st_exit = (int16_t)ms;
}

static void anim_start_boot(void) {
  s_anim.kind = ANIM_START;
  s_anim.by_hand = false;
  s_anim.scrim0 = s_anim.scrim_k = 0;
  /* The hand before the first frame. draw_screen() sets it, and the start
   * draws the menu's rows and card without it: a left-handed body built its
   * card on the right and snapped it across when the menu landed. */
  s_right_hand = strcmp(config_str("body.hand", "right"), "left") != 0;
  for (int i = 0; i < 4; i++) s_anim.st_seen[i] = s_anim.st_fill[i] = -1;
  s_anim.st_exit = -1;
  s_anim.st_missing = 0;
  s_anim.st_told = 0xFF;
  s_anim.st_quick = false;
  s_anim.start_us = esp_timer_get_time();
  s_start_from_us = s_anim.start_us;
  gfx_stats(&s_anim.f0, NULL);
  gfx_pass_split(&s_anim.draw0_us, &s_anim.xpose0_us, &s_anim.vsync0_us);
  s_anim.record0_us = s_record_us;
  cadence_for_move();
  anim_phase(0, 0);
}

/*
 * The start is over: the menu as itself, then the bench lines and the
 * first-start note when it is due. `cams` is the cameras the card shows as
 * answering: what the last frame drew, or on a cut, what was heard. A key
 * skips the note: it fires on this same pass, and the note stays due for
 * the next start.
 */
static void start_done(uint8_t cams, bool note) {
  start_tell(cams);
  anim_report("start");
  {
    gfx_cadence_t c;
    gfx_cadence(&c);
    klog("P4", "panel refresh %lu us", (unsigned long)c.period_us);
  }
  klog("P4", "start: lenses answered at %d %d %d %d ms, build at %d ms%s", s_anim.st_seen[0],
       s_anim.st_seen[1], s_anim.st_seen[2], s_anim.st_seen[3], s_anim.st_exit,
       s_anim.st_quick ? ", cut short" : "");
  move_over();
  ui_render(render_screen, NULL);
  boot_bench();
  if (note) first_start_note();
}

/*
 * A finger or a key during the start, from ui_pass(). A key lands the menu
 * now, with the cameras heard so far, and the key fires on this pass. A
 * finger runs what is left of the build in MOTION_START_CUT_MS, every beat in
 * step: every camera heard so far lands filled (a cell whose turn had not
 * come yet fills now, 20 ms apart in slot order), the rest as outlines, the
 * truth at that moment. Returns true when the start is over.
 */
static bool start_input(bool finger, bool key) {
  if (key) {
    klog("P4", "start cut by key");
    start_done(start_heard(), false);
    return true;
  }
  if (finger && !s_anim.st_quick) {
    klog("P4", "start cut by touch");
    const int32_t ms = start_ms();
    if (s_anim.st_exit < 0) {
      s_anim.st_exit = (int16_t)ms;
    } else {
      /* Already building: keep the build's own clock where it is and run
       * the rest at the quicker rate, so nothing on the glass jumps. */
      const int32_t b = ms - s_anim.st_exit;
      s_anim.st_exit = (int16_t)(ms - b * MOTION_START_CUT_MS / MOTION_START_BUILD_MS);
    }
    s_anim.st_quick = true;
    /* Pull every heard camera's turn into what is left of the build, a
     * late fill's length before its end where there is room for one. */
    const int32_t last = start_end_ms() - MOTION_START_LATE_FILL_MS;
    for (int i = 0; i < 4; i++) {
      if (s_anim.st_seen[i] < 0 || s_anim.st_fill[i] <= ms) continue;
      int32_t at = ms + i * 20;
      if (at > last) at = last > ms ? last : ms;
      s_anim.st_fill[i] = (int16_t)at;
    }
  }
  return false;
}

static void anim_start_open(int row, bool opening, screen_t card, int ms) {
  s_anim.kind = ANIM_OPEN;
  s_anim.row = row;
  s_anim.opening = opening;
  s_anim.card = card;
  s_anim.by_hand = s_by_hand;
  s_anim.scrim0 = s_anim.scrim_k = 0; /* go() sets the carry after this */
  /*
   * Two screens are too costly to draw on every frame of a move: SHOOT, whose
   * four panes are remapped pixel by pixel from the finder's tiles (18 ms a
   * frame, the one move still at 30 fps), and GALLERY, whose thumbnails are
   * half a megabyte of PSRAM reads (25 fps). Each is drawn once, here, into
   * the stash, and the move blits the card from that - a frozen finder for
   * 400 ms, which is what the review hold already shows after a shot, and a
   * page of pictures that travels as a picture.
   */
  s_anim.snap = card == SCR_SHOOT || card == SCR_GALLERY;
  if (s_anim.snap) {
    const screen_t keep = s_screen;
    s_screen = card;
    gfx_render_stash(render_screen, NULL);
    s_screen = keep;
  }
  s_anim.start_us = esp_timer_get_time();
  gfx_stats(&s_anim.f0, NULL);
  gfx_pass_split(&s_anim.draw0_us, &s_anim.xpose0_us, &s_anim.vsync0_us);
  s_anim.record0_us = s_record_us;
  cadence_for_move();
  anim_phase(0, ms);
}

/*
 * A detail screen arriving beside its parent - SETTINGS to STORAGE, GALLERY
 * to PHOTO, and every way back.
 *
 * This was gfx_slide(): the compositor memcpy'd a whole 800x480 frame out of
 * two PSRAM canvases and rotated it through the PPA in one piece, every
 * frame, in a loop of its own with no UI pass - the last move still going to
 * the panel that way after the open moves and the cascade left it, at 28 fps
 * with the shutter and the touch dead for the duration. The frame drops on
 * the settings screens were this loop. It runs on the animation clock now:
 * the screen leaving is what gfx_snapshot() kept, the one arriving is drawn
 * once into the stash and rotated once (gfx_slide_prepare), and each frame is
 * gfx_slide_show() - two copies in the panel's own orientation. Drawing the
 * same frames through the tiles measured 41 fps; this is the panel's rate.
 * The caller has drawn the leaving screen and snapshotted it; s_screen
 * already names the arriving one.
 */
static void anim_start_slide(screen_t to, bool from_right, int ms) {
  s_anim.kind = ANIM_SLIDE;
  s_anim.card = to;
  s_anim.from_right = from_right;
  s_anim.by_hand = s_by_hand;
  s_anim.scrim0 = s_anim.scrim_k = 0;
  s_anim.snap = true;
  gfx_render_stash(render_screen, NULL);
  gfx_slide_prepare();
  s_anim.start_us = esp_timer_get_time();
  gfx_stats(&s_anim.f0, NULL);
  gfx_pass_split(&s_anim.draw0_us, &s_anim.xpose0_us, &s_anim.vsync0_us);
  s_anim.record0_us = s_record_us;
  cadence_for_move();
  anim_phase(0, ms);
}

/** How far through the current phase, 0..1, clamped. */
static float anim_t(void) {
  if (s_anim.span_ms <= 0) return 1.0f;
  const float t = (float)(gfx_due_us() - s_anim.t0_us) / ((float)s_anim.span_ms * 1000.0f);
  return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}

/**
 * One frame of whatever is running. Returns the ms to wait before the next.
 *
 * Zero means "as soon as the compositor will take one", which on the camera
 * is the panel's own refresh - gfx_present() blocks on it - and in the Twin
 * is one virtual frame. A hold returns real milliseconds, because there is
 * nothing to draw and the only thing being waited for is the clock.
 */
static uint32_t anim_tick(void) {
  const float t = anim_t();
  const bool done = t >= 1.0f;

  switch (s_anim.kind) {
    case ANIM_START: {
      /* A loop that stalled past MOTION_START_LATE_MS (a Twin in a hidden
       * tab, a UI task held) would find start_ms() held at its 30 s cap
       * short of a build end it can no longer reach. Land the menu now with
       * the cameras that answer: a cut, the same as a key. */
      const int64_t raw = (esp_timer_get_time() - s_anim.start_us) / 1000;
      if (raw >= MOTION_START_LATE_MS) {
        const uint8_t on = camlink_online_mask() & 0xFu;
        for (int i = 0; i < 4; i++)
          if (s_anim.st_seen[i] < 0 && (on & (1u << i))) s_anim.st_seen[i] = (int16_t)start_ms();
        klog("P4", "start cut: the loop stalled, %ld ms in", (long)raw);
        start_done(on, true);
        return 0;
      }
      const int32_t ms = start_ms();
      /* Nothing new is heard on the frame the build ends: every camera heard
       * before it has filled by then (start_hear(), start_input()), so the
       * card says what the last frame drew. */
      if (s_anim.st_exit < 0 || ms < start_end_ms()) start_hear(ms);
      start_decide(ms);
      if (s_anim.st_exit >= 0) start_tell(start_shown(ms));
      int32_t at = ms;
      ui_render(render_start, &at);
      const int32_t end = start_end_ms();
      if (ms >= end) start_done(start_shown(end), true);
      return 0;
    }

    case ANIM_OPEN: {
      float p = t;
      if (!s_anim.opening) p = 1.0f - p;
      /* The scrim the move took over (go()), on the move's own clock, set
       * here so open_frame() stays a pure draw of state. */
      if (s_anim.scrim0 > 0) {
        int32_t sms = s_anim.scrim_ms;
        if (sms > s_anim.span_ms) sms = s_anim.span_ms;
        const float te = sms > 0 ? (float)(gfx_due_us() - s_anim.t0_us) / ((float)sms * 1000.0f) : 1.0f;
        s_anim.scrim_k = s_anim.scrim0 - (int)(motion_ease_out(te) * (float)s_anim.scrim0 + 0.5f);
        if (s_anim.scrim_k < 0) s_anim.scrim_k = 0;
      } else {
        s_anim.scrim_k = 0;
      }
      ui_render(render_open, &p);
      if (done) {
        /* The exact end: the destination drawn as itself, not as the move's
         * last frame. Going back, the destination has never been drawn at all. */
        ui_render(render_screen, NULL);
        anim_report(s_anim.opening ? "open move" : "back move");
        move_over();
      }
      return 0;
    }

    case ANIM_SLIDE: {
      /* The arriving screen covers o columns from its edge; the leaving one
       * moves 3/8 as far the other way, the parallax the compositor had. */
      int o = (int)((s_anim.by_hand ? motion_by_hand(t) : ease_ui(t)) * (float)UI_W);
      if (o < 0) o = 0;
      if (o > UI_W) o = UI_W;
      gfx_slide_show(o, (o * 3) / 8, s_anim.from_right);
      if (done) {
        ui_render(render_screen, NULL);
        anim_report(s_anim.from_right ? "slide in" : "slide back");
        move_over();
      }
      return 0;
    }

    default:
      move_over();
      return 0;
  }
}

/* The power-down scrim at `t` (0..1) through its fade: 0 is the mark on the
 * ground, 255 is black. Pure; host_preview draws frames from it. */
static int power_fade_k(float t) { return (int)(motion_smooth(t) * 255.0f + 0.5f); }

/**
 * Power off and restart: the mark, and then the screen letting go of it.
 *
 * It used to put the four-cell mark up and take the cells out one at a time,
 * which is a sentence about the four cameras - the right thing to say while a
 * capture is happening and the wrong thing to say while the camera is
 * switching off. What is leaving is the camera, so its maker's mark is what
 * is on the screen, where the start put it, and then it is not (#245).
 *
 * A blocking loop, and it stays one (UI-09): it runs only on the way to
 * esp_restart() or power-off, where no input is acted on, and an animation
 * kind would add state for a screen that ends in a reset.
 */
static void power_down_anim(void) {
  ui_render(render_mark, NULL);
  vTaskDelay(pdMS_TO_TICKS(MOTION_POWER_MARK_MS));

  /*
   * Out through the ground rather than to black in one step: the panel's
   * backlight is still on for a moment after this returns, and a hard cut
   * leaves it showing an empty lit rectangle. It was seven linear 55 ms
   * steps, which is a staircase on a dark ground. It is on motion_smooth now,
   * a frame a refresh on the panel's clock (gfx_due_us()): each frame is
   * drawn where the curve is when it goes up, about 23 over the span. It was
   * MOTION_POWER_FADE_FRAMES frames each due at i/N of the span, waited for
   * with a delay on the 10 ms tick, and three of the twenty were held for
   * two refreshes (#248).
   */
  const int64_t t0 = gfx_due_us();
  const int64_t span_us = (int64_t)MOTION_POWER_FADE_MS * 1000;
  ramp_begin(RAMP_FADE);
  for (;;) {
    float t = (float)(gfx_due_us() - t0) / (float)span_us;
    if (t > 1.0f) t = 1.0f;
    int k = power_fade_k(t);
    ui_render(render_mark_fade, &k);
    if (t >= 1.0f) break;
  }
  ramp_end(RAMP_FADE);
  ui_render(render_black, NULL);
  vTaskDelay(pdMS_TO_TICKS(MOTION_POWER_BLACK_MS));
}

/* ------------------------------------------------------------------ */
/* Shared chrome                                                       */
/* ------------------------------------------------------------------ */

/*
 * The title bar, and the three surfaces it is made of.
 *
 * It was a navy plate floating in the 4 px gap inside the window frame, with a
 * chevron drawn nearly edge to edge in a box that was almost square. Three
 * things were wrong with that and all three are geometry: a caption bar in this
 * grammar sits ON a raised bar rather than in a hole, a system button carries a
 * glyph with air round it, and the caption is inset from the left of the plate
 * rather than starting at it.
 *
 * HEAD_H is unchanged at 62 px on purpose. hit_test() sends the whole band back
 * with `y < HEAD_H` and that is the right target - a 44 px button is smaller
 * than a thumb - so the drawing had to fit the existing rectangle rather than
 * the other way round.
 */

/* PREV and NEXT are header system buttons in the cluster beside Back, on the
 * hand's side of the bar - hd_prev_x() and hd_next_x(), declared with the
 * rest of the header geometry, because draw_header() has to keep its own
 * readings clear of them and a constant two thousand lines away is one
 * nobody checks. */

/** Whether this screen's header carries the page pair. */
static bool hd_paging(screen_t s) { return s == SCR_GALLERY && gallery_pages() > 1; }

/** How much of the bar the button cluster takes, plate gap included. */
static int hd_cluster_w(screen_t s) {
  return HD_BTN_W + HD_BTN_GAP + (hd_paging(s) ? 2 * HD_BTN_W + G_PG_GAP + HD_BTN_GAP : 0);
}

/*
 * What needs attention, at the right end of whatever bar the screen has.
 *
 * This used to be on two screens out of six - the menu's status bar, and half
 * of it on the viewfinder's. It is on every screen now, and it speaks only
 * when something is short, missing or talking: a card under the low line,
 * Studio on the link. A reading that is always there and always fine is one
 * nobody reads by the time it matters.
 *
 * There is no fuel gauge and no power-source pin on this board, so nothing
 * here says what the camera runs on: a guess would be invented.
 *
 * Returns the left edge of what it drew, so a caller with something else on
 * the same line can end before it.
 */
/*
 * The header bar's rhythm, and why it is two numbers and not four.
 *
 * Measured on the gallery, the bar held six readings separated by gaps of 14,
 * 34, 39 and 22 px - while the gap between two WORDS of one reading is 10.
 * A 14 px separator is four pixels wider than a word space, so "GALLERY" and
 * "2 OF 3" read as one phrase and the whole bar collapsed into a single run
 * of type nobody could parse.
 *
 * Two gaps, and they have to be far enough apart to be told apart at arm's
 * length: readings inside a group are one space, groups are another, and
 * nothing else on the bar is spaced by eye.
 */
#define BAR_READ_GAP 26 /* between two readings of the same group */
#define BAR_GROUP_GAP 40 /* between the title and the readings */

/**
 * The readout: everything on the right of the header bar, laid by one
 * function at one rhythm.
 *
 * Five readings can want this space - the screen's own (the gallery's count),
 * a condition chip, how much card is left, whether Studio is talking, and
 * whatever the screen wants nearest its right edge (the gallery's page
 * position) - and on a 622 px plate beside a 170 px title they do not all
 * fit. Two things follow, and neither is optional.
 *
 * **They are laid on one rhythm.** Measured before this existed, the bar's
 * separators were 14, 34, 39 and 22 px while the gap between two WORDS of one
 * reading is 10. A 14 px separator is four pixels wider than a word space, so
 * the title and the reading beside it read as a single phrase and the whole
 * bar collapsed into a run of type nobody could parse.
 *
 * **They are dropped by importance, not by position.** The first version laid
 * them right to left and dropped whatever it reached when it ran out of room,
 * which meant the gallery lost its photograph count - the one reading that
 * screen exists to show - because the count happened to be laid last, and by
 * two pixels. Everything is measured first, kept in priority order, and only
 * then placed:
 *
 *   1 the condition chip   the only reading a person has to act on
 *   2 the screen's own     what you came to this screen to see
 *   3 the page position    where you are, and what the page pair beside it
 *                          will change: it labels two buttons
 *   4 the card             how many photographs are left, when short
 *   5 the Studio link      true, and the least urgent thing on the bar
 *
 * Returns the group's left edge, so the screen can keep its title clear of it.
 */
static int chrome_state(int left, int right, int y, uint16_t ink, const char *first,
                        const char *last) {
  /* From the pass cache, which copies storage.c's figures: never a FatFs
   * call in a draw (#248). */
  const storage_status_t sd = *sd_status();
  const char *const pwr = link_words(usb_attached());

  /* The chip exists only when a WARN or a FAULT does, so an unmarked bar
   * means a camera with nothing to act on - which is the reading that has to
   * be trustworthy for the mark to be worth anything. A NOTE (the clock on
   * UTC, the cameras not measured) stays on STATUS. It is not a target: the
   * whole band goes back on every screen that has one, and a control inside a
   * band that does something else is how a user learns to trust neither. The
   * route is SETTINGS, which lists them. */
  /* The worst condition's short name, not its severity: "PROBLEM" said a lens
   * was down and a card was missing in one word. Red on a FAULT, the ink on a
   * WARN, so the one reading that asks for something is not in the quiet ink
   * of the readings beside it. */
  const cond_t *const worst = conditions_at(0);
  const bool chip = worst != NULL && worst->sev >= COND_WARN;
  char cnt[24] = "";
  if (chip) chip_words(cnt, sizeof cnt, worst);

  /* The card, only when it is short or missing, and not when the chip
   * already names it. */
  char card[24] = "";
  if (card_abnormal(&sd) && !(chip && cond_is_card(worst->id))) card_words(card, sizeof card, &sd);

  /* Spatial order, left to right, with the priority each one is kept by. */
  struct {
    const char *s;
    int prio;
    bool keep;
    int w;
  } it[5] = {
      {last, 2, false, 0},  {NULL, 1, false, 0}, {card, 4, false, 0},
      {pwr, 5, false, 0},   {first, 3, false, 0},
  };
  it[1].s = chip ? cnt : NULL;

  for (int i = 0; i < 5; i++) {
    if (it[i].s == NULL || it[i].s[0] == '\0') continue;
    it[i].w = text_w(K_TYPE_CAPTION, it[i].s);
  }

  /* Keep what fits, most important first. */
  int used = 0, kept = 0;
  for (int p = 1; p <= 5; p++) {
    for (int i = 0; i < 5; i++) {
      if (it[i].prio != p || it[i].w == 0) continue;
      const int need = it[i].w + (kept > 0 ? BAR_READ_GAP : 0);
      if (used + need > right - left) continue;
      used += need;
      kept++;
      it[i].keep = true;
    }
  }

  /* And place them, right to left, in spatial order. */
  int x = right;
  AUDIT_ALIGN(1); /* packed from the right: no left edge */
  for (int i = 4; i >= 0; i--) {
    if (!it[i].keep) continue;
    x -= it[i].w;
    text(K_TYPE_CAPTION, x, y, it[i].s, i == 1 ? sev_ink(worst->sev) : ink);
    x -= BAR_READ_GAP;
  }
  AUDIT_ALIGN(-1);
  return kept > 0 ? x + BAR_READ_GAP : right;
}

/**
 * Where the caption plate ends.
 *
 * The gallery puts two page buttons at the bar's right end, so on that screen
 * the plate stops short of them. It used to be drawn full width and then have
 * a rectangle of the page's own colour painted back over its right end - a
 * square patch cut into a rounded plate, which left the one surface on every
 * screen with a hard-cut edge in a product where every other surface has the
 * same corner. Patching a shape to the size you wanted is a habit from an
 * interface made of rectangles; here the plate is simply drawn at the width
 * it needs.
 */
/* The plate takes whatever the button cluster leaves, on the far side. */
static int hd_plate_x(screen_t s) { return s_right_hand ? PAGE_M : PAGE_M + hd_cluster_w(s); }
static int hd_plate_right(screen_t s) {
  return s_right_hand ? UI_W - PAGE_M - hd_cluster_w(s) : UI_W - PAGE_M;
}

/** Where chrome_state() ends on a header screen: just short of the buttons. */
static int head_state_right(screen_t s) { return hd_plate_right(s) - 4; }

/* What the screen wants at the two ends of the readout group, set before
 * draw_header() runs - it lays the whole group and nothing else may. */
static char s_head_first[32]; /* "%d / %d": two ints and a separator, 25 at most */
static char s_head_last[32];


static void draw_header(screen_t s) {
  fill(0, 0, UI_W, HEAD_H, K_FACE);

  /* No plate. The screen's name sits on the ground in K_TITLE, the ink,
   * the readings beside it in the quiet ink, and one hairline under
   * the whole band separates the header from the page. The plate was the
   * brightest object on every screen and it carried one word. */
  const int cap_x = hd_plate_x(s);
  fill(0, HEAD_H - 2, UI_W, 2, K_INK);

  /* Back, as a system button on the hand's side. The mark is ICON_BACK, an
   * arrow: the pager's chevrons are the item before and after, and the way
   * out of a screen is not the item before. */
  const int bx = hd_btn_x();
  btn_back(bx, HD_BTN_Y, s_pressed == IT_BACK);
  /* Nothing sets focus to IT_BACK today - touch deliberately does not, and
   * there are no direction keys on this body - but the button is a focusable
   * control the moment there are, and a header that cannot show focus is the
   * one place a d-pad would strand a user. Two comparisons per header. */
  if (foc(s, IT_BACK)) focus_inset(bx, HD_BTN_Y, HD_BTN_W, HD_BTN, K_INK);

  const char *name = SCREEN_NAME[s];
  if (name != NULL) {
    /* At 1. Twice the face is 62 px of capital in a 60 px bar: the glass
     * cut the tops, and that read as a fault, not as a decision (#280). */
    text(K_TYPE_TITLE, cap_x + 2, HD_CAP_Y + (HD_CAP_H - K_TYPE_TITLE->line_h) / 2, name, K_TITLE);
  }
  chrome_state(
      cap_x + 2 + (name != NULL ? text_w(K_TYPE_TITLE, name) : 0) + BAR_GROUP_GAP,
      head_state_right(s), HD_CAP_Y + (HD_CAP_H - K_TYPE_CAPTION->line_h) / 2, K_INK_QUIET,
      s == SCR_GALLERY ? s_head_first : NULL, s == SCR_GALLERY ? s_head_last : NULL);
}

/** A reading, set into the page. Flat: a recess is a darker field now, not a
 *  groove, because there are no grooves left anywhere else. */
static void status_panel(int x, int y, int w, int h) {
  fill(x, y, w, h, K_GROUND);
  frame(x, y, w, h, 1, K_EDGE);
}

/**
 * A group: a caption, and the field it names.
 *
 * The screens carried bare captions - MODE, FLASH, VOLUME, CAM IDLE - set
 * above controls with no container at all, which is the half-finished look:
 * the words belong to the control under them and nothing said so. This was an
 * etched frame with the legend cut into its top edge, which is the 1998
 * answer and a good one; with no bevels left in the product the frame has
 * nothing to be etched into, so the caption sits above a flat field instead.
 *
 * The caption is the technical role and is set in the face that carries every
 * technical role on the interface. `note` is the right-hand half of the same
 * line - "Both modes capture four frames", a list position - and stays in the
 * reading face, because it is a remark and not a name.
 *
 * `ink` is the caption's, for exactly one caller: the BRIGHTNESS group on
 * DISPLAY names a setting this body does not have and has said so in grey
 * since it was written. A full-strength caption over a grey sentence would
 * put the two halves of that statement in different voices.
 */
static void group_box(int x, int y, int w, int h, const char *legend, uint16_t ink,
                      const char *note) {
  const int cap_h = (legend != NULL || note != NULL) ? K_TYPE_CAPTION->line_h + 4 : 0;
  fill(x, y + cap_h, w, h - cap_h, K_GROUND);
  frame(x, y + cap_h, w, h - cap_h, 1, K_EDGE);
  /* The legend on the inset its contents are set at, so a box and what is
   * in it share one left edge. */
  if (legend != NULL) text(K_TYPE_CAPTION, x + INSET_TEXT, y, legend, ink);
  if (note != NULL) text_right(K_TYPE_BODY, x + w - INSET_TEXT, y - 2, note, K_INK_QUIET);
}


/**
 * A row of a list, and every list on the product is made of these.
 *
 *   01   DISPLAY
 *        2 min                                                            >
 *
 * Three pieces of information in three voices: a position, a name, and what
 * the name is currently set to. The version before this was one line with the
 * name at the left and the value pushed to the right edge, half a screen
 * away, which is a table of two columns rather than a list of things - at
 * arm's length the eye had to cross the panel and come back to read one
 * setting. It is also the layout that collided the moment the typeface
 * changed, because "does the value reach the title" was never checked, only
 * observed to be true of the face it was drawn in.
 *
 * `idx` is the row's position. `numbered` prints it - a settings list is a
 * set of destinations and the number helps; a read-only table has positions
 * but nobody counts them. `tone` says what kind of row it is (row_tone_t).
 *
 * A row shorter than two lines falls back to one, with the value measured
 * against the title and truncated rather than drawn through it. That is the
 * narrow second column on ABOUT, and the fallback exists so that a layout
 * this primitive cannot honour degrades to a legible row instead of an
 * illegible one.
 */
/*
 * What a row does, which sets its inks. Every row is K_ROW at rest; only the
 * press and the words differ.
 *
 *   ROW_PLAIN    a list row, and a dialog's action that loses nothing. At
 *                rest K_INK on K_ROW; pressed the launch shade with its ink.
 *   ROW_DANGER   a dialog's action that erases. At rest red words on K_ROW;
 *                pressed the red fill with the ground's ink (5.1:1).
 *   ROW_CANCEL   the way out of a dialog: K_INK on K_OFF, one step up from
 *                the dialog's own surface so it reads as a row on it.
 *
 * The non-destructive action used to sit filled with the accent at rest,
 * K_INK on it at 2.4:1 (#176); a fill is for the moment of a press.
 */
typedef enum { ROW_PLAIN, ROW_DANGER, ROW_CANCEL } row_tone_t;

static void draw_row_face(int x, int w, int y, int h, int idx, bool numbered, bool focused,
                          bool pressed, bool enabled, const char *title, const char *value,
                          bool arrow, row_tone_t tone) {
  /*
   * A press changes the face; focus only adds the ring.
   *
   * They were the same thing - `focused || pressed` filled the row with the
   * accent - which meant the confirm dialog opened with CANCEL painted as the
   * brightest object on the panel, because focus starts there. A row that is
   * merely where the keyboard is must not look like the row that is about to
   * happen, and on a destructive question that is not a style point.
   */
  const uint16_t face = !pressed ? K_GROUND : tone == ROW_DANGER ? K_FAULT : K_ON;
  const uint16_t lit_ink = K_GROUND;
  const bool lit = pressed;
  fill(x, y, w, h, face);
  if (w >= UI_W - 2 * PAGE_M) fill(0, y + h, UI_W, 2, tone == ROW_DANGER ? K_FAULT_INK : K_INK);
  else fill(x, y + h, w, 2, tone == ROW_DANGER ? K_FAULT_INK : K_INK);

  /* The second voice, measured against the row's OWN tone rather than set to
   * a fixed grey. A row can be K_ROW or K_OFF at rest, and one grey cannot be
   * the quiet version of both: K_INK_QUIET on K_OFF is 3.8:1. dim_ink() finds
   * the quietest mix that still clears 4.6:1 on this face.
   *
   * A disabled row is set entirely in that voice, on the same K_ROW, with no
   * edge and no chevron: it loses presence rather than turning into a grey
   * box. It was K_INK_QUIET, and on the old top row it measured 1.5:1 -
   * SHUT DOWN's "Hold the power slide" was the one instruction on the POWER
   * screen and nobody could read it. */
  const uint16_t dim = lit ? lit_ink : dim_ink(K_INK, face);
  const uint16_t ink = lit ? lit_ink
                           : !enabled ? dim
                           : tone == ROW_DANGER ? K_FAULT_INK
                                                : K_INK;

  int tx = x + INSET_TEXT;
  /* The position, only where a key could address it. There is no keypad on
   * this body - BTN_FN has no pin - and the segmented rows already dropped
   * their numbers for that reason (draw_segments); the lists kept theirs, in
   * a dim ink that failed contrast on four rows of six. Same gate, same day
   * they come back. */
  if (numbered) {
    char n[8];
    snprintf(n, sizeof n, "%02d", idx + 1);
    const bool two = h >= 50 && value != NULL && value[0] != '\0';
    const int ly = two ? y + 6 : y + (h - K_TYPE_LABEL->line_h) / 2;
    text(K_TYPE_CAPTION, tx, ly + K_TYPE_LABEL->ascent - K_TYPE_CAPTION->ascent, n, dim);
    tx += 34;
  }

  const bool has_value = value != NULL && value[0] != '\0';
  const int right = x + w - INSET_TEXT - (arrow ? 26 : 0);

  char name[48];
  snprintf(name, sizeof name, "%s", title);
  upcase(name);

  if (h >= 50) {
    /* Two lines: the name, and under it what it is set to. */
    if (has_value) {
      text(K_TYPE_LABEL, tx, y + 6, name, ink);
      /* The value on the reading face's baseline, whichever face it takes. */
      const ui_font_t *vf = text_face(K_TYPE_BODY, value);
      const int vy = y + 6 + K_TYPE_LABEL->line_h - 4 + K_TYPE_BODY->ascent - vf->ascent;
      char v[48];
      text_fit(v, sizeof v, vf, value, right - tx);
      text(vf, tx, vy, v, dim);
    } else {
      text(K_TYPE_LABEL, tx, y + (h - K_TYPE_LABEL->line_h) / 2, name, ink);
    }
  } else {
    /* One line. The value gets whatever the name leaves, and is cut to it. */
    const int ty = y + (h - K_TYPE_LABEL->line_h) / 2;
    text(K_TYPE_LABEL, tx, ty, name, ink);
    if (has_value) {
      const int room = right - (tx + text_w(K_TYPE_LABEL, name) + 16);
      if (room > 24) {
        const ui_font_t *vf = text_face(K_TYPE_BODY, value);
        char v[48];
        text_fit(v, sizeof v, vf, value, room);
        text_right(vf, right, y + (h - vf->line_h) / 2, v, dim);
      }
    }
  }

  if (focused) focus_inset(x, y, w, h, lit ? lit_ink : K_INK);
}

/* The common case: a row in its list's own tone. */
static void draw_row_at(int x, int w, int y, int h, int idx, bool numbered, bool focused,
                        bool pressed, bool enabled, const char *title, const char *value,
                        bool arrow) {
  draw_row_face(x, w, y, h, idx, numbered, focused, pressed, enabled, title, value, arrow, ROW_PLAIN);
}

/* The standard full-width row, which is what every screen but About draws.
 *
 * The dead `value_ink` parameter eleven call sites were passing is gone, and
 * `pressed` took its place: the row picks its own inks from `focused` and
 * `enabled` and always did, but it had no way at all to know a finger was on
 * it. Same arity, and every call site had to be visited to say which item
 * index it draws - which is the point, because that is the line where a row's
 * drawing and its hit rectangle agree or do not. */
/* The full-width row of a list screen: the common case, at the list's own
 * pitch, numbered by its position. */
static void draw_row(int i, bool focused, bool pressed, bool enabled, const char *title,
                     const char *value, bool arrow) {
  draw_row_at(LIST_X, LIST_W, LIST_Y + i * ROW_H, ROW_H - ROW_GAP, i, true, focused, pressed,
              enabled, title, value, arrow);
}

/**
 * A fact: a name and its value, and no surface under them.
 *
 * ABOUT, CONNECTION and the top of STORAGE are tables of things the camera
 * knows, and they were drawn as the same slabs a settings list is made of -
 * so a value nobody can press looked exactly like a row that opens a screen.
 * A fact is a quiet caption on the left, the value on the right in the
 * reading face, and a hairline to the next one. Nothing about it says press.
 */
static void fact_row(int x, int w, int y, int h, const char *title, const char *value,
                     bool enabled, bool last) {
  char name[48];
  snprintf(name, sizeof name, "%s", title);
  upcase(name);
  /* Flush with the hairline under it and with the page's other type: the
   * 4 px indent was a fourth left edge on every screen with a table. */
  text(K_TYPE_CAPTION, x, y + (h - K_TYPE_CAPTION->line_h) / 2, name, K_INK_QUIET);
  if (value != NULL && value[0] != '\0') {
    const int room = w - text_w(K_TYPE_CAPTION, name) - 2 * GRID;
    const ui_font_t *vf = text_face(K_TYPE_BODY_L, value);
    char v[64];
    text_fit(v, sizeof v, vf, value, room > 24 ? room : 24);
    text_right(vf, x + w, y + (h - vf->line_h) / 2, v, enabled ? K_INK : K_INK_QUIET);
  }
  if (!last) fill(x, y + h - 1, w, 1, K_RULE);
}

/* The window a list sits in: face ground, sunken white well. */
/* The body behind a list. The rows are separate cards and carry their own
 * ground, so there is nothing to put them in any more. */
static void draw_list_frame(void) {
  fill(0, BODY_Y, UI_W, UI_H - BODY_Y, K_FACE);
}

/* An on/off pill, the era's answer to a toggle: a recessed well with the live
 * state written in it, not a sliding lozenge. */
/**
 * On or off, as a switch.
 *
 * A tick in a sunken box was the 1998 answer and a good one; with no sunken
 * boxes left it has nothing to sit in, and a tick drawn on a coloured row
 * reads as a mark rather than as a state. A track with the knob at one end is
 * legible at arm's length by its shape alone - which side the knob is on -
 * before the colour is read at all, and colour is the thing a dark room takes
 * away first.
 */
static void draw_toggle(int x, int y, bool on, bool focused, uint16_t ground) {
  const int w = 52, h = 28;
  (void)ground;
  fill(x, y, w, h, on ? K_SEL : K_GROUND);
  if (!on) frame(x, y, w, h, 1, K_EDGE);
  text_mid(K_TYPE_CAPTION, x + w / 2, y + (h - K_TYPE_CAPTION->line_h) / 2, on ? "ON" : "OFF",
           on ? K_SEL_INK : K_INK);
  if (focused) focus_ring(x - 3, y - 3, w + 6, h + 6, 0, K_INK);
}

/* A segmented selector: every option visible, the live one filled. */
/*
 * A row of positions, one of them live.
 *
 * Two things changed here and both of them run through every segmented
 * control the camera has, which is what makes this one function worth
 * touching rather than six screens.
 *
 * THE LIVE ONE IS FILLED IN INK. It was drawn pushed in with a lighter face
 * - the 1998 toolbar's toggled button - and on a row of three that is a
 * difference of about ten per cent of a grey. On the DISPLAY screen, four
 * rows of it, you had to hunt for which timeout the camera was actually set
 * to. The live position is now a K_ON pill with the ground's ink knocked
 * out of it, the brightest thing in the group by 15:1. Not the launch
 * shade: colour is for the moment of a press, and a setting is not one.
 *
 * THE POSITIONS ARE NUMBERED. A small index in each segment's corner, so a
 * setting is a position you learn rather than a word you read: DIM AFTER is
 * 2, AFTER SHOT is 3. It costs eleven pixels in a corner that was empty, it
 * gives the camera the same vocabulary its four lenses already speak in, and
 * it is what a numbered keypad would address the day this body has one.
 */
static void draw_segments(int x, int y, int w, int h, const char *const *names, int count,
                          int selected, int pressed_idx, int focus_idx) {
  /* One track with a pill in it, rather than a row of separate buttons.
   * Three buttons side by side is three things to choose between; a track
   * with one filled position is one setting with three values, which is what
   * every one of these actually is. */
  fill(x, y, w, h, K_GROUND);

  const int cw = w / count;
  for (int i = 0; i < count; i++) {
    const int bx = x + i * cw;
    const bool on = i == selected;
    if (on) fill(bx, y, cw, h, K_SEL);
    else if (pressed_idx == i) fill(bx, y, cw, h, K_OFF);
    if (i > 0) fill(bx, y, 2, h, K_INK);
    const uint16_t ink = on ? K_SEL_INK : K_INK;
    text_mid(K_TYPE_LABEL, bx + cw / 2, y + (h - K_TYPE_LABEL->line_h) / 2, names[i], ink);
    /*
     * The position number, for the keypad that would jump to it.
     *
     * There is no keypad - BTN_FN has no pin - so the numbers are the focus
     * ring's problem in a second form: a mark for an input nobody has. They
     * also collided outright the moment a segmented track got narrower than
     * the full panel, printing a "1" through the first letter of AUTO. Gated
     * on the same switch the ring is, and back the day that pin exists.
     */
    if (UI_FOCUS_VISIBLE) {
      char idx[16];
      snprintf(idx, sizeof idx, "%d", i + 1);
      text(K_TYPE_BODY, bx + 10, y + 5, idx, on ? K_SEL_INK : K_INK_QUIET);
    }
    if (focus_idx == i) focus_inset(bx, y, cw - 2, h, K_INK);
  }
  frame(x, y, w, h, 2, K_INK);
}

/* Where an item index sits inside a band of `count` items starting at `base`,
 * or -1 when it is outside. Every segmented row and every picker on this
 * interface is such a band, and this is the arithmetic each of them used to
 * write out twice - once for pressed, once for focused. */
static int band_rel(int v, int base, int count) {
  return (v >= base && v < base + count) ? v - base : -1;
}


static void human_bytes(char *out, size_t n, uint64_t bytes) {
  if (bytes >= (1024ULL * 1024 * 1024))
    snprintf(out, n, "%llu.%llu GB", bytes / (1024ULL * 1024 * 1024),
             (bytes % (1024ULL * 1024 * 1024)) / (107374182ULL));
  else snprintf(out, n, "%llu MB", bytes / (1024ULL * 1024));
}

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
 * ink rule, and 8 px of ink closes the page. Nothing is on one hand's side:
 * every target runs from bezel to bezel.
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
    const cond_t *worst = conditions_at(0);
    int tx = lx;
    if (worst != NULL) {
      const char *sw = sev_word(worst->sev);
      text(K_TYPE_CAPTION, tx, y + 12, sw, ink);
      tx += text_w(K_TYPE_CAPTION, sw) + 14;
    }
    /* Over two lines, both on the title's own left edge, and cut only on the
     * second. A condition title is written for a full-width row and the card
     * is half the panel: on one line LENSES ARE NOT ANSWERING lost its verb. */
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
          fill(cx, cy, cell, keyline, ink);
          fill(cx, cy + cell - keyline, cell, keyline, ink);
          fill(cx, cy + keyline, keyline, cell - 2 * keyline, ink);
          fill(cx + cell - keyline, cy + keyline, keyline, cell - 2 * keyline, ink);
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
    AUDIT_ALIGN(0);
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
    if (h > MZ_ROW_H) fill(x, y + MZ_ROW_H, w, h - MZ_ROW_H, K_INK);
  }
  menu_words(i, x, y, w, h, menu_ink(i, down), with_word, true);
}

static void draw_menu(void) {
  fill(0, 0, UI_W, UI_H, K_GROUND);
  for (int i = 0; i < 6; i++) {
    int x, y, w, h;
    menu_rect(i, &x, &y, &w, &h);
    menu_item(i, x, y, w, h, s_pressed == i, true);
  }
}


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
 * and correcting the wiggle, watched in real time. The VIEW button at the
 * far top corner cycles them; the config keeps the choice.
 */
typedef enum { FINDER_ONE = 0, FINDER_FOUR, FINDER_LIVE } finder_view_t;
static const char *const FINDER_WORDS[3] = {"one", "four", "live"};
/* What the VIEW button says: the view that is up. */
static const char *const FINDER_NAMES[3] = {"1 LENS", "4 LENSES", "LIVE"};
static finder_view_t finder_view(void) {
  const char *const v = config_str("shoot.finder", "one");
  for (int i = 0; i < 3; i++) {
    if (strcmp(v, FINDER_WORDS[i]) == 0) return (finder_view_t)i;
  }
  return FINDER_ONE;
}
/* The aiming lens, which the one view shows and every measurement is
 * against; defined with the photograph screen's measurement below. */
static int match_ref(void);
#define SH_IT_VIEW 8
#define SH_VIEW_W 128
#define SH_VIEW_Y SH_BACK_Y
#define SH_VIEW_H SH_BACK_H
/* The far top corner: the back button has the hand's. */
static int sh_view_x(void) { return s_right_hand ? PAGE_M : UI_W - PAGE_M - SH_VIEW_W; }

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
 * lens pitch. Measured on six reference reels at 560 wide: 3 to 4 px a lens
 * read flat, 30 read right, 76 to 96 read too much; the words below are
 * set at the same fractions of the width. The mount's own offset is in
 * both moves and cancels.
 *
 * On its own task, a pass every FM_PERIOD_MS at the lowest priority, so
 * the finder's loop and the link never wait on a face search, and never
 * while a photograph is in flight. The task fills s_fm_next and raises
 * `done`; the UI task copies it into s_fm, the only one the draws read.
 */
#define FM_PERIOD_MS 500
#define FM_RANGE 40  /* how far a lens may be out on the tile, px: 12 % of the width */
#define FM_COARSE 4
#define FM_FLAT_PX 6  /* under this a lens, the scene is flat: 1.9 % of the width */
#define FM_MUCH_PX 29 /* over this a lens, too close: 9 % of the width */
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
    for (int i = 0; i < 4; i++) {
      if (i == rc || !have[i] || (!s_fm_all && i != nb)) continue;
      p.guess_dx = have_cal ? cal_guess(cal[i].x - cal[rc].x) : 0;
      p.guess_dy = have_cal ? cal_guess(cal[i].y - cal[rc].y) : 0;
      pure_match_t r;
      if (!pure_match_search(s_fm_luma[rc], s_fm_luma[i], VF_W, VF_H, &p, &r)) continue;
      if (i == nb) {
        m->near_dx = (float)r.dx;
        m->conf = (float)r.conf;
      }
      if (r.conf < CAL_MIN_CONF) continue;
      m->have |= (uint8_t)(1u << i);
      m->off_x[i] = fm_round(-r.dx);
      m->off_y[i] = fm_round(-r.dy);
    }
    if (m->have & (1u << nb)) {
      /* The far plane: the top band of the frame, against the neighbour. A
       * tall subject reaches into it; then near and far agree and the word
       * says flat, which for a wall of a person it is. */
      pure_match_params_t f = p;
      f.x0 = CAL_MARGIN_X;
      f.x1 = VF_W - CAL_MARGIN_X;
      f.y0 = 0;
      f.y1 = VF_H / 4;
      pure_match_t r;
      if (pure_match_search(s_fm_luma[rc], s_fm_luma[nb], VF_W, VF_H, &f, &r) &&
          r.conf >= CAL_MIN_CONF) {
        m->far_dx = (float)r.dx;
        m->depth_ok = true;
      }
    }
    m->valid = true;
  }
  m->at_us = esp_timer_get_time();
  m->took_ms = (uint32_t)((m->at_us - t0) / 1000);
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
    if (settling) return;
    int ly, bx, by;
    sh_dead_layout(rc, &ly, &bx, &by);
    const int cx = UI_W / 2;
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
             s_pressed == SH_IT_PANE0 + rc ? CTL_DOWN : CTL_REST, K_GROUND, "RESTART THE CAMERAS",
             ICON_N);
    s_sh_dead |= (uint8_t)(1u << rc);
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
    sh_word(UI_W / 2, GRID, line);
  }
}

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
    case DL_RRECT: round_rect(c->a, c->b, c->c, c->d, c->e, c->col); break;
    case DL_ROUTLINE: round_outline(c->a, c->b, c->c, c->d, c->e, c->col); break;
    case DL_CUT: cut_corners(c->a, c->b, c->c, c->d, c->f0, c->col); break;
    case DL_DISC: disc(c->a, c->b, c->f0, c->col); break;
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
   * A rounded rectangle covers the tile when the tile keeps clear of its
   * corner squares.
   */
  int start = 0;
  for (int i = s_dl.n - 1; i > 0; i--) {
    const dl_bb_t *b = &s_dl.bb[i];
    if (!b->opaque || b->x0 > tx0 || b->y0 > ty0 || b->x1 < tx1 || b->y1 < ty1) continue;
    if (b->r > 0 && !((b->x0 + b->r <= tx0 && b->x1 - b->r >= tx1) ||
                      (b->y0 + b->r <= ty0 && b->y1 - b->r >= ty1))) {
      continue;
    }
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
 * the menu, GALLERY, LOOK and an open frame this way; it is how the corner
 * table, the ring primitive and the per-tile occlusion were found (#177).
 */
#if UI_DRAW_PROFILE
static void dl_profile(const char *what, gfx_draw_fn draw, void *ctx) {
  /* In enum order. Unsized, so the assert below can see a name added or
   * dropped: a stale "odd" sat between "text" and "field" here and every op
   * after it printed under its neighbour's name. */
  static const char *const OP[] = {"fill", "rrect", "routl", "cut", "disc", "scrim", "text",
                                   "shblit", "shblit1", "blit", "bits", "focus", "mask", "half"};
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

/* look_display() lives with the LOOK screen's other look plumbing, 200 lines
 * below. The finder needs the same string - the same look, spelled the same
 * way - and a second copy of that lookup is how two screens start disagreeing
 * about which look is loaded. */
static void look_display(char *out, size_t cap);

/**
 * The look's name for the status bar, remembered between frames.
 *
 * look_display() walks the recipe list to turn an id into a name:
 * kdp_recipes_name() is a cJSON_GetArrayItem per entry - O(n^2) over up to 35
 * looks - and it takes a critical section for every custom one, which disables
 * interrupts. That is fine on LOOK, which repaints when a finger lands. On the
 * finder it would run about seventeen times a second for an answer that
 * changes when someone visits another screen.
 *
 * So the walk happens only when the id under it changes. The id itself is
 * cheap: one config read in WIGGLE, up to four in QUAD with target ALL.
 *
 * Keyed on the id, which means a look RENAMED in Studio while the finder is
 * open keeps its old name here until the id changes or the screen is left.
 * Worth it: the alternative is the walk, and a rename mid-frame is not a thing
 * anyone does with the camera held up.
 */
static const char *shoot_look_name(void) {
  static char s_id[KDP_RECIPE_ID_MAX];
  static char s_name[KDP_RECIPE_NAME_MAX];
  static bool s_have;

  char cur[KDP_RECIPE_ID_MAX];
  /* False is QUAD/ALL with four slots that disagree, where look_current_id
   * leaves cam1's id in the buffer - a legal id, and the wrong cache key. \x01
   * cannot appear in one (^[a-z0-9][a-z0-9-]*$), so it is the key for MIXED. */
  if (!look_current_id(cur, sizeof cur)) snprintf(cur, sizeof cur, "\x01");
  if (!s_have || strcmp(cur, s_id) != 0) {
    snprintf(s_id, sizeof s_id, "%s", cur);
    look_display(s_name, sizeof s_name);
    s_have = true;
  }
  return s_name;
}

/** One panel of the status bar: the recess, and its reading inside it.
 *  `down` is the pressed face, for the panels that are a control. */
static int sh_panel(int x, int w, const char *s, bool down) {
  round_rect(x, SH_PN_Y, w, SH_PN_H, UI_R, down ? K_ON : K_GROUND);
  text(K_TYPE_CAPTION, x + SH_PN_PAD, SH_PN_Y + (SH_PN_H - K_TYPE_CAPTION->line_h) / 2, s,
       down ? K_ON_INK : K_INK);
  return x + w + SH_PN_GAP;
}

/**
 * SHOOT: four streams, a way back, and how the next photograph will be taken.
 *
 * The decisions are made on LOOK - mode, flash, which look - because choosing
 * is not part of seeing. But a viewfinder that cannot tell you what it is set
 * to makes you leave it to check, which is worse than a 34 px bar. So the
 * finder states them and changes none of them: everything on the strip is a
 * reading, and a press on it opens LOOK. The only other things that can be
 * pressed are the way out and, on a pane with no picture, its restart.
 *
 * Nothing on the strip is invented. Mode and flash are the config fields LOOK
 * writes, the look is the string LOOK's picker shows, and the count is the
 * panes that decoded a frame this pass - the same fact that decided whether
 * each quarter got a picture or a reason.
 */
static void draw_shoot(void) {
  s_sh_dead = 0;
  s_sh_live = 0;
  const bool starting = cams_starting();
  const bool in_flight = capture_in_flight();
  /* Which of the four are on screen, as the mark rather than as a sentence.
   * Filled in by the pane loop below, for the same reason `live` is: what the
   * strip reports is what the screen is showing. */
  fm_cell_t cams_st[4] = {FM_OFF, FM_OFF, FM_OFF, FM_OFF};
  int live = 0;
  const finder_view_t fv = finder_view();
  for (int i = 0; i < 4; i++) {
    int px, py;
    sh_pane_rect(i, &px, &py);

    const uint16_t *tile = viewfinder_ready() ? viewfinder_tile(i) : NULL;
    vf_status_t st = {0};
    if (viewfinder_ready()) viewfinder_status(i, &st);

    if (tile != NULL) {
      if (fv == FINDER_FOUR) sh_blit(tile, px, py);
      /* Counted here rather than from viewfinder_status(): what the strip
       * reports is what the screen is showing. A pane with pixels on it is a
       * camera that answered, whatever the status word says a moment later.
       * In the one view the strip still counts the four: it is about the
       * lenses, and the view is about the picture. */
      live++;
      cams_st[i] = FM_ON;
      s_sh_live |= (uint8_t)(1u << i);
      continue;
    }
    if (fv != FINDER_FOUR) continue; /* the one view says it once, below */

    /* No pixels. Say so quietly, because this is the one state where the
     * screen has nothing better to show, and offer the fix. */
    fill(px, py, SH_PANE_W, SH_PANE_H, K_GROUND);
    const bool settling = st.state == VF_NO_LINK &&
                          esp_timer_get_time() - s_shoot_since_us < SH_SETTLE_US;
    if (settling) continue;
    int ly, bx, by;
    sh_dead_layout(i, &ly, &bx, &by);
    const int cx = px + SH_PANE_W / 2;
    if (starting) {
      /* Restarted, and the nodes are still booting. No button: a second
       * press now would cycle a node mid-boot. */
      text_mid(K_TYPE_CAPTION, cx, ly + (SH_DEAD_H - K_TYPE_CAPTION->line_h) / 2, "STARTING",
               K_INK_QUIET);
      continue;
    }
    if (in_flight || timer_counting()) {
      /* The other lenses are taking a photograph. No button: the cycle cuts
       * all four nodes mid-transfer and that photograph is lost. Nor while
       * the self-timer counts: the cycle would land the timed shot on four
       * booting nodes. With no button the pane is picture, and a tap on it
       * cancels the count (ui_pass). */
      text_mid(K_TYPE_CAPTION, cx, ly + (SH_DEAD_H - K_TYPE_CAPTION->line_h) / 2, "NO PICTURE",
               K_INK_QUIET);
      continue;
    }
    /* One reason for no link, no recent frame and an error alike: a person
     * cannot tell them apart and the fix is the same. Which lens it is, is
     * where the pane is. Quiet, and in the palette: two blue-greys lived here
     * that measured under 2:1. Under it, the fix as a button in the one
     * control style, doing what the STATUS row does. The button is the
     * target, not the pane: a thumb resting on the rest of it presses
     * nothing. */
    text_mid(K_TYPE_CAPTION, cx, ly, "NO PICTURE", K_INK_QUIET);
    btn_text(bx, by, SH_DEAD_BTN_W, SH_DEAD_BTN_H,
             s_pressed == SH_IT_PANE0 + i ? CTL_DOWN : CTL_REST, K_GROUND, "RESTART THE CAMERAS",
             ICON_N);
    s_sh_dead |= (uint8_t)(1u << i);
  }
  if (fv != FINDER_FOUR) draw_finder_one(fv, starting, in_flight);

  /* ---- the way out ---- */

  /* The back button with its word, pressed the way every control is. */
  const int sbx = sh_back_x();
  btn_text(sbx, SH_BACK_Y, SH_BACK_W, SH_BACK_H, s_pressed == SH_IT_BACK ? CTL_DOWN : CTL_REST,
           K_GROUND, "MENU", ICON_BACK);
  if (foc(SCR_SHOOT, SH_IT_BACK)) focus_inset(sbx, SH_BACK_Y, SH_BACK_W, SH_BACK_H, K_INK);

  /* The view, at the far top corner: its words are the view that is up. */
  btn_text(sh_view_x(), SH_VIEW_Y, SH_VIEW_W, SH_VIEW_H,
           s_pressed == SH_IT_VIEW ? CTL_DOWN : CTL_REST, K_GROUND, FINDER_NAMES[fv], ICON_N);

  /* ---- how it will shoot ---- */

  /* No flash fitted, no flash panel (#247): D4-V1 has had nothing to fire
   * since ECN-0003, and AUTO on the bar promised light that does not exist.
   * The panel and its gap go; the look's panel takes the room. */
  const bool flash_fitted = capture_has_flash();
  const char *const flash = FLASH_NAMES[flash_index()];
  /* `live` counts the four panes, so this is nine characters. The buffer is
   * sized for a full int anyway: the compiler cannot see the bound and
   * -Werror=format-truncation is right to insist, and a buffer that only fits
   * the value the code happens to produce is one refactor from a cut string. */
  /* Only when one is missing: four cells and "4/4" said the same thing
   * twice, and the bar at rest should be the picture's settings. */
  char cams[24] = "";
  if (live < 4) snprintf(cams, sizeof cams, "%d/4", live);

  /* The bolt labels the flash panel so the word does not have to. ICON_BOLT
   * is 16 px tall and 10 wide in its box; the panel is 28. */
  const int bolt_w = 10, bolt_gap = 6;
  const char *const mode = mode_is_quad() ? "QUAD" : "WIGGLE";
  const int w_mode = text_w(K_TYPE_CAPTION, mode) + 2 * SH_PN_PAD;
  const int w_flash = flash_fitted ? bolt_w + bolt_gap + text_w(K_TYPE_CAPTION, flash) + 2 * SH_PN_PAD : 0;
  const int g_flash = flash_fitted ? SH_PN_GAP : 0;
  /* The mark, then the count. Four 8 px cells and three 6 px gaps. */
#define SH_FM_CELL 8
#define SH_FM_W (4 * SH_FM_CELL + 3 * FM_GAP)
  const int w_cams = SH_FM_W + (cams[0] != '\0' ? 10 + text_w(K_TYPE_CAPTION, cams) : 0) + 2 * SH_PN_PAD;

  AUDIT_CHROME(true);
  fill(0, SH_BAR_Y, UI_W, SH_BAR_H, K_FACE);
  /* Raised, unlike the menu's, which sits inside a window frame that supplies
   * the edge. This screen has no frame - the panes run to all four sides - so
   * the bar draws its own, and the white top line is what separates it from
   * the picture rather than a keyline that belongs to neither. */

  /* The card and the Studio link, in their own panels beside the four, and
   * only when they have something to say. The card speaks when it is short
   * or missing: a healthy card's count is a number nobody acts on, and the
   * finder is for the picture. The link says STUDIO while Studio is talking.
   * A panel with nothing to say is not drawn: no width, no gap. */
  const storage_status_t sd_bar = *sd_status();
  char card_bar[24] = "";
  /* While the card pill is up it owns the card: the bar counts at 6 MB a
   * photograph and the pill at capture.c's reserve, so at 2048x1536 the bar
   * read LAST 1 under CARD FULL. The count hides the pill, so the bar keeps
   * the card then. */
  if (card_abnormal(&sd_bar) && (timer_counting() || sh_card_pill(&sd_bar) == NULL))
    card_words(card_bar, sizeof card_bar, &sd_bar);
  const char *const pwr_bar = link_words(usb_attached());
  const int w_card = card_bar[0] != '\0' ? text_w(K_TYPE_CAPTION, card_bar) + 2 * SH_PN_PAD : 0;
  const int w_pwr = pwr_bar != NULL ? text_w(K_TYPE_CAPTION, pwr_bar) + 2 * SH_PN_PAD : 0;
  const int g_card = w_card > 0 ? SH_PN_GAP : 0;
  const int g_pwr = w_pwr > 0 ? SH_PN_GAP : 0;

  /*
   * Two groups and the timer, and the hand decides which end each takes.
   *
   * The three DECISIONS - mode, flash, look - are the group a thumb changes,
   * so they sit at the hand's end of the bar and press as one control that
   * opens LOOK; the READINGS - cameras, link, card - are the group
   * nobody presses, so they take the far end. The TIMER panel is outermost
   * at the hand's end, beyond MODE: its own control, which changes in place,
   * and the one a thumb reaches first. The panels start and end on the page
   * margin, which is where the MENU button above them starts.
   *
   * The look takes what is left between the two groups: one elastic panel
   * and the rest sized to their contents, which is the split the menu's
   * status bar used. A look's name may be 40 characters by the wire
   * contract, so it is the one reading that can outgrow its panel - and the
   * elastic panel is the one that can afford to cut it.
   */
  const bool set_down = s_pressed == SH_IT_LOOK;
  /* Sized for the longer of its two words, so nothing on the bar moves when
   * it is pressed. */
  const int w_tm = text_w(K_TYPE_CAPTION, "TIMER 10 S") + 2 * SH_PN_PAD;
  const int tm_x = from_hand(PAGE_M, w_tm);
  const int w_read = w_cams + g_pwr + w_pwr + g_card + w_card;
  const int read_x0 = s_right_hand ? PAGE_M : UI_W - PAGE_M - w_read;
  const int set_x0 = s_right_hand ? read_x0 + w_read + SH_PN_GAP : tm_x + w_tm + SH_PN_GAP;
  const int set_x1 = s_right_hand ? tm_x - SH_PN_GAP : UI_W - PAGE_M - w_read - SH_PN_GAP;
  s_sh_set_x0 = set_x0;
  s_sh_set_x1 = set_x1;

  /* The readings, cameras outermost. */
  int cams_x, pwr_x, card_x;
  if (s_right_hand) {
    cams_x = read_x0;
    pwr_x = cams_x + w_cams + g_pwr;
    card_x = pwr_x + w_pwr + g_card;
  } else {
    card_x = read_x0;
    pwr_x = card_x + w_card + g_card;
    cams_x = pwr_x + w_pwr + g_pwr;
  }
  if (w_card > 0) sh_panel(card_x, w_card, card_bar, false);
  if (w_pwr > 0) sh_panel(pwr_x, w_pwr, pwr_bar, false);

  /* The decisions, mode outermost, look nearest the readings. */
  int mode_x, flash_x, look_x;
  const int w_look = (set_x1 - set_x0) - w_mode - SH_PN_GAP - w_flash - g_flash;
  if (s_right_hand) {
    mode_x = set_x1 - w_mode;
    flash_x = mode_x - SH_PN_GAP - w_flash;
    look_x = set_x0;
  } else {
    mode_x = set_x0;
    flash_x = mode_x + w_mode + SH_PN_GAP;
    look_x = flash_x + w_flash + g_flash;
  }
  sh_panel(mode_x, w_mode, mode, set_down);
  if (flash_fitted) {
    /* The flash panel by hand, because it is the one with a glyph in it. */
    const uint16_t ink = set_down ? K_ON_INK : K_INK;
    round_rect(flash_x, SH_PN_Y, w_flash, SH_PN_H, UI_R, set_down ? K_ON : K_GROUND);
    icon(ICON_BOLT, flash_x + SH_PN_PAD + bolt_w / 2, SH_PN_Y + SH_PN_H / 2, ink);
    text(K_TYPE_CAPTION, flash_x + SH_PN_PAD + bolt_w + bolt_gap,
         SH_PN_Y + (SH_PN_H - K_TYPE_CAPTION->line_h) / 2, flash, ink);
  }
  if (w_look > 2 * SH_PN_PAD + 24) {
    char look[KDP_RECIPE_ID_MAX + 4];
    text_fit(look, sizeof look, K_TYPE_CAPTION, shoot_look_name(), w_look - 2 * SH_PN_PAD);
    sh_panel(look_x, w_look, look, set_down);
  }
  if (foc(SCR_SHOOT, SH_IT_LOOK)) focus_inset(set_x0, SH_PN_Y, set_x1 - set_x0, SH_PN_H, K_INK);
  {
    /* The timer. Monochrome at rest: K_INK when the next press waits ten
     * seconds, quiet when it does not. Never a bare OFF: the flash panel,
     * two along past MODE, can say OFF too. */
    const bool tm_down = s_pressed == SH_IT_TIMER;
    round_rect(tm_x, SH_PN_Y, w_tm, SH_PN_H, UI_R, tm_down ? K_ON : K_GROUND);
    text(K_TYPE_CAPTION, tm_x + SH_PN_PAD, SH_PN_Y + (SH_PN_H - K_TYPE_CAPTION->line_h) / 2,
         s_timer_on ? "TIMER 10 S" : "TIMER OFF",
         tm_down ? K_ON_INK : s_timer_on ? K_INK : K_INK_QUIET);
    if (foc(SCR_SHOOT, SH_IT_TIMER)) focus_inset(tm_x, SH_PN_Y, w_tm, SH_PN_H, K_INK);
  }
  /*
   * The four, in the one place the four lenses are actually in front of you.
   *
   * This panel said "4/4 LIVE" in words, on the only screen where the mark
   * that means four-frames-in-hand was missing - it is under every tile in
   * the gallery, across the capture banner, beside an opened photograph and
   * counting up through the boot splash, and not on the viewfinder. The
   * product's own glyph belongs where its subject is.
   */
  {
    status_panel(cams_x, SH_PN_Y, w_cams, SH_PN_H);
    four_mark(cams_x + SH_PN_PAD, SH_PN_Y + (SH_PN_H - SH_FM_CELL) / 2, SH_FM_CELL, cams_st,
              false);
    if (cams[0] != '\0')
      text(K_TYPE_CAPTION, cams_x + SH_PN_PAD + SH_FM_W + 10,
           SH_PN_Y + (SH_PN_H - K_TYPE_CAPTION->line_h) / 2, cams, K_INK);
  }
  AUDIT_CHROME(false);
}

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
static int lk_pair_outer_x(void) { return from_hand(PAGE_M + 2 * GRID + LK_PICK_BTN + GRID, LK_PICK_BTN); }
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
  snprintf(out, cap, "%s", cur[0] ? cur : "NONE");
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

/* ------------------------------------------------------------------ */
/* Gallery                                                             */
/* ------------------------------------------------------------------ */

/*
 * The grid: 3x2 tiles of 252x189, and nothing else in the body.
 *
 * The body used to hold 208x156 tiles, a 20 px caption strip under each, and
 * a 40 px footer for PREV / NEXT and the count, and the pictures came to 39%
 * of the panel. The footer's three things now live in the header bar, which
 * had 700 px of caption plate for a 150 px word, and the caption strip is an
 * overlay along each tile's bottom edge. What that frees goes to the tiles:
 * 252x189 is the widest 4:3 tile three of which fit across 800 with the 6 px
 * block a well needs at each edge and 14 px between columns, and two rows of
 * it fit the 63..478 body with 8 px above and 9 below. THUMB.JPG is 288x224,
 * so a tile shows it at 13/16 - 234x182 - against 198x154 before.
 */
#define G_COLS GALLERY_COLS
#define G_TILE_W GALLERY_TILE_W
#define G_TILE_H GALLERY_TILE_H
/*
 * The grid, on the page's own margins.
 *
 * It was centred in whatever the tiles left over, which put it 8 px from the
 * sides and 11 from the top on a page whose every other element sits 16 from
 * both - so the one screen that is nothing but content was the one screen
 * whose content did not line up with anything. The tile size is the
 * decoder's and cannot move, so the gutters give way instead: 6 across and 8
 * down, which lands all four margins on 16 exactly. Two pixels between the
 * gutters is invisible; the margins are what the eye reads.
 */
#define G_GAP ((UI_W - 2 * PAGE_M - G_COLS * G_TILE_W) / (G_COLS - 1))  /* 6 */
#define G_GAP_Y 8
#define G_X0 PAGE_M
#define G_Y0 (HEAD_H + PAGE_M)
#define G_PITCH (G_TILE_H + G_GAP_Y)
/* The facts plate along the tile's bottom edge: the frame mark and the mode
 * word, on the same dark tone the favourite star sits on. */
#define G_STRIP 20

/* Items 0..5 are tiles, 6 is page-back, 7 is page-forward. */
#define G_IT_PREV 6
#define G_IT_NEXT 7

/* Each tile is a well with a 2 px white mat, so the block round a photograph
 * is 6 px wider on every side than the photograph: 2 of selection plate, 2 of
 * sunken edge, 2 of mat. The gap between tiles has to hold two of them and the
 * screen edge one, and the bottom row's block has to clear the window frame's
 * 2 px bevel. Checked here because the pitch is arithmetic and the margins are
 * literals - the two only agreed by luck before this was written down. */
#define G_BLOCK 6
_Static_assert(G_GAP >= G_BLOCK, "the gallery tile wells touch across a column gap");
_Static_assert(G_PITCH - G_TILE_H >= G_BLOCK, "the gallery tile wells touch across a row gap");
_Static_assert(G_X0 >= G_BLOCK, "the leftmost tile well runs off the screen");
_Static_assert(UI_H - (G_Y0 + G_PITCH + G_TILE_H) == PAGE_M,
               "the gallery grid does not end on the page margin");
_Static_assert(G_Y0 >= BODY_Y + G_BLOCK, "the top row's well runs into the header");
_Static_assert(G_Y0 + G_PITCH + G_TILE_H + G_BLOCK <= UI_H - 2,
               "the bottom row's well runs into the window frame");
_Static_assert(G_STRIP >= 18 && G_STRIP < G_TILE_H / 4,
               "the facts strip does not hold a line of type, or eats the picture");
_Static_assert(2 * PAGE_M + 3 * HD_BTN_W + 2 * HD_BTN_GAP + G_PG_GAP + HD_CAP_PAD + 320 <= UI_W,
               "the paging buttons run into the GALLERY caption and its count");

static void gal_origin(int slot, int *x, int *y) {
  *x = G_X0 + (slot % G_COLS) * (G_TILE_W + G_GAP);
  *y = G_Y0 + (slot / G_COLS) * G_PITCH;
}

/* The favourite mark is ICON_STAR, filled, on a round plate in the tile's
 * corner: the plate keeps it legible over a bright sky. The 11 px bitmap it
 * replaces had to be a bitmap because it was 11 px; at the icon set's 22 px
 * box a polygon keeps all five points. */
#define STAR_PLATE 26

static void gal_blit(const uint16_t *px, int x, int y) {
  blit_rows(px, G_TILE_W, x, y, G_TILE_W, G_TILE_H);
}

static void draw_gallery(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  /* The page position goes at the bar's right end, next to the buttons that
   * change it - not next to the title, which it has nothing to do with. Set
   * before the header draws, because the header lays the whole readout. */
  {
    const int pg = gallery_pages();
    if (pg > 1) snprintf(s_head_first, sizeof s_head_first, "%d / %d", gallery_page() + 1, pg);
    else s_head_first[0] = '\0';

    /* And the count, at the group's other end. While a rebuild walks the card
     * it says so instead: an index hit reads no capture folders at all, so
     * there is no number, and a rebuild on a 500-capture card takes seconds -
     * a bar that says nothing for that long is one that has hung. */
    if (gallery_loading()) {
      const int walked = gallery_scan_progress();
      if (walked > 0) snprintf(s_head_last, sizeof s_head_last, "READING CARD %d", walked);
      else snprintf(s_head_last, sizeof s_head_last, "READING CARD");
    } else {
      const int n = gallery_total();
      count_words(s_head_last, sizeof s_head_last, n, "PHOTO", "PHOTOS", "");
    }
  }
  draw_header(SCR_GALLERY);

  const storage_status_t sd = *sd_status();
  const int total = gallery_total();

  if (total == 0) {
    /* "READING CARD" while the scan is still running, because the scan now
     * happens on the gallery task rather than inside this touch handler: the
     * first entry arrives here with a total of zero and would otherwise say
     * "NO PHOTOS YET" for the second it takes to count them. */
    const bool counting = sd.mounted && gallery_loading();
    /* The count matters most here: this is the first open on a card with no
     * order index yet, which is the one case that still walks every capture
     * folder. Without a number the screen says the same thing for seven
     * seconds and reads as a hang. */
    char h1buf[24];
    const int walked = gallery_scan_progress();
    if (counting && walked > 0) snprintf(h1buf, sizeof h1buf, "READING CARD %d", walked);
    else snprintf(h1buf, sizeof h1buf, "READING CARD");
    const char *h1 = !sd.mounted ? "NO CARD" : counting ? h1buf : "NO PHOTOS YET";
    const char *h2 = !sd.mounted   ? "Insert a microSD card to store photos."
                     : counting    ? "Looking through the captures on the card."
                                   : "Press the shutter to take one.";
    text_mid(K_TYPE_TITLE, UI_W / 2, UI_H / 2 - 40, h1, K_INK);
    text_mid(K_TYPE_BODY, UI_W / 2, UI_H / 2 + 8, h2, K_INK_QUIET);
    return;
  }

  const gallery_item_t *slots = gallery_slots();
  for (int i = 0; i < GALLERY_PAGE; i++) {
    if (slots[i].state == TILE_EMPTY) continue;
    int x, y;
    gal_origin(i, &x, &y);
    const bool selected = foc(SCR_GALLERY, i);
    const bool down = s_pressed == i;

    /* Every photograph sits in a well; the focused one gets an ink plate
     * (K_ON). A pressed one is the shared controls' press (ctl_face): its
     * face, here the plate and the mat together, 6 px round the picture, goes
     * to the launch shade. The picture cannot take the press itself - the
     * blit is exactly G_TILE_W wide - and nothing on the tile moves. The 2 px
     * plate alone was tried and is not enough behind a bright photograph; a
     * square outline inside the picture was the press until the controls
     * became one. */
    /* The frame was a bevel drawn tight against the picture: 2 px of shadow
     * with the photograph's own edge immediately inside it, which is a keyline
     * that happens to be bevelled rather than a well. Every other reading
     * surface on this interface - a list, the roll's figures, the storage
     * bar - is white ground inside a sunken edge, and the grid was the last
     * place a picture sat straight on the face.
     *
     * So: a well, with 2 px of its white ground showing all the way round the
     * photograph as a mat. The picture does not move and does not change size -
     * the blit is exactly G_TILE_W wide and a pixel of travel would put its
     * last column on the frame's shadow - the frame moves outwards instead.
     * The selection plate moves out with it and reads 2 px wide now rather
     * than 1, which is the only other visible difference. */
    fill(x - 6, y - 6, G_TILE_W + 12, G_TILE_H + 12, selected && !down ? K_ON : K_FACE);
    if (down) round_rect(x - 6, y - 6, G_TILE_W + 12, G_TILE_H + 12, UI_R, K_ACCENT_MARK);
    else well(x - 4, y - 4, G_TILE_W + 8, G_TILE_H + 8);
    if (slots[i].state == TILE_READY && slots[i].pixels) {
      gal_blit(slots[i].pixels, x, y);
      if (slots[i].sent) {
        /* The Roll has it: safe to delete, which is the one question a
         * person asks a full card. */
        const int bw = text_w(K_TYPE_CAPTION, "SENT") + 2 * GRID;
        round_rect(x + GRID, y + GRID, bw, 20, R_PILL(20), K_INK);
        text(K_TYPE_CAPTION, x + 2 * GRID, y + GRID + (20 - K_TYPE_CAPTION->line_h) / 2, "SENT",
             K_GROUND);
      }
    } else if (slots[i].state == TILE_PENDING) {
      /* Not yet decoded is not the same state as will not decode, and they
       * used to be drawn identically: the same grey word on the same dark
       * well, so a card still being read looked like a card full of damage.
       * A tile waiting for its picture is the empty frame the picture will
       * arrive into - the well's own white, no word - and the cells in the
       * strip below say how many frames the folder has. */
      /* The well's light grey, not its white. White is the brightest value
       * the panel has, and on a page of six photographs a waiting tile in it
       * is the loudest thing on the screen - which is the opposite of what a
       * tile that has nothing to show yet should be. Seen on a contact sheet
       * of the whole product, where it read as a hole in the grid. */
      /* #280: the page itself inside the tile's frame, not a lighter field. */
      fill(x, y, G_TILE_W, G_TILE_H, K_GROUND);
    } else {
      fill(x, y, G_TILE_W, G_TILE_H, K_GROUND);
      text_mid(K_TYPE_CAPTION, x + G_TILE_W / 2, y + G_TILE_H / 2 - 9, "NO IMAGE", K_INK_QUIET);
    }
    /* The facts, on a plate along the picture's bottom edge rather than in a
     * strip under it. No filename, no size, no path: the picture is the
     * content and the rest is file management. The plate is the same dark
     * tone the favourite star already sits on, so a tile carries one kind of
     * mark and not two; it costs the bottom 20 rows of a 189-row picture,
     * which is less than the 32 rows of caption and gap it replaces and is
     * taken from the picture's edge rather than from its size.
     *
     * The mark instead of a sentence: four cells, lit for the frames that
     * are actually in the folder. A full capture reads as four filled cells
     * at a glance and a partial one is obvious without counting.
     *
     * An empty cell is only LOST when the capture actually lost something.
     * This used to paint every unfilled cell red, so a one-camera body showed
     * three "camera did not answer" marks under every photograph it had ever
     * taken correctly - damage reported where there was none. META.JSON says
     * `partial` when frames were asked for and did not arrive; that is the
     * only case worth colouring as a fault.
     *
     * By lens, not by count: `have` is which of C1..C4 are on the card, so a
     * capture short of C2 lights cells 1, 3 and 4. A lens with no file on a
     * capture that lost nothing was not asked, and is an outline. */
    fm_cell_t st[4];
    for (int k = 0; k < 4; k++) {
      st[k] = (slots[i].have & (1u << k)) ? FM_ON : (slots[i].partial ? FM_LOST : FM_ABSENT);
    }
    const int sy0 = y + G_TILE_H - G_STRIP;
    fill(x, sy0, G_TILE_W, G_STRIP, K_GROUND);
    /* The mark is 8 px in a 20 px strip and the type is 18, so each sits in
     * the strip's middle on its own terms: 6 above the cells, 1 above the
     * line. Dark-ground cells, which is the variant the capture banner uses. */
    four_mark(x + 6, sy0 + (G_STRIP - 8) / 2, 8, st, true);
    /* The mode, only when it is not the one every photograph has. Six tiles
     * that all say `wiggle` is six copies of a word that distinguishes
     * nothing, and a label that never varies stops being read - which is
     * exactly when it fails to be read on the one tile where it differs. */
    if (slots[i].mode[0] && strcmp(slots[i].mode, "wiggle") != 0) {
      /* In caps and in the interface's light ink. It was set in the accent ink,
       * which is the near-black an accent plate is written in, on a near-black
       * strip - so the one word that tells two kinds of photograph apart was
       * the least legible thing on the screen. */
      char mode[16];
      snprintf(mode, sizeof mode, "%s", slots[i].mode);
      upcase(mode);
      text_right(K_TYPE_CAPTION, x + G_TILE_W - 8, sy0 + (G_STRIP - K_TYPE_CAPTION->line_h) / 2,
                 mode, K_INK);
    }

    if (selected) focus_inset(x, y, G_TILE_W, G_TILE_H, K_ON_INK);

    /* A favourite is marked in the top-right corner of the picture, away from
     * the facts strip along the bottom, which already carries the frame mark
     * and the mode; the top-right corner of a tile is the one place that is
     * empty on every photograph.
     *
     * On its own dark plate, because the mark sits over a photograph and a
     * white star on a bright sky is not a mark. */
    if (slots[i].favorite) {
      const int sx = x + G_TILE_W - GRID - STAR_PLATE, sy = y + GRID;
      round_rect(sx, sy, STAR_PLATE, STAR_PLATE, R_PILL(STAR_PLATE), K_GROUND);
      icon(ICON_STAR, sx + STAR_PLATE / 2, sy + STAR_PLATE / 2, K_INK);
    }
  }

  /*
   * The page buttons, at the bar's right end, mirroring BACK at its left.
   * The two readings that used to be laid here by hand - the count and the
   * page position - are set above and laid by draw_header(), because the
   * readout group has one rhythm and one piece of code that knows it.
   */
  const int pages = gallery_pages();

  if (pages > 1) {
    /* Dead at the ends rather than hidden. A control that disappears moves
     * the other one and teaches nothing; a dead one shows you where you are. */
    const bool has_prev = gallery_page() > 0;
    const bool has_next = gallery_page() < pages - 1;
    const int px = hd_prev_x(), nx = hd_next_x();
    btn_pager(px, HD_BTN_Y, HD_BTN_W, HD_BTN, false, has_prev, s_pressed == G_IT_PREV, K_GROUND);
    btn_pager(nx, HD_BTN_Y, HD_BTN_W, HD_BTN, true, has_next, s_pressed == G_IT_NEXT, K_GROUND);
    if (foc(SCR_GALLERY, G_IT_PREV)) focus_inset(px, HD_BTN_Y, HD_BTN_W, HD_BTN, K_INK);
    if (foc(SCR_GALLERY, G_IT_NEXT)) focus_inset(nx, HD_BTN_Y, HD_BTN_W, HD_BTN, K_INK);
  }
}

/* ------------------------------------------------------------------ */
/* One photograph                                                      */
/* ------------------------------------------------------------------ */

/*
 * The photograph screen's three controls, top to bottom in the hand column:
 * DELETE (PH_BTN_Y(0)), SEND TO ROLL (PH_BTN_Y(1)), FAVOURITE (PH_BTN_Y(2)).
 *
 * The item numbers are not the drawn order: FAVOURITE was added as item 1,
 * which moved P_IT_ROLL from 1 to 2. SEND TO ROLL is drawn dead while the
 * body is on no Roll (press_dead()).
 *
 * item_count(SCR_PHOTO) is 3: DELETE, FAVOURITE and SEND TO ROLL all act.
 */
#define P_IT_DELETE 0
#define P_IT_FAV 1
#define P_IT_ROLL 2
/* The previous and next photograph. Above the item_count() range on purpose:
 * they are targets, not focus stops, on a body with no direction keys. */
#define P_IT_PREV 3
#define P_IT_NEXT 4

/*
 * Stop playing and forget the job. Safe to call at any time, from this task.
 *
 * There is no wait in it and there must not be: gallery_frames_cancel() drops
 * the job, and a decode already in flight lands in a buffer this screen has
 * stopped reading (gallery.h, the lifetime rule). A dialog opening, a
 * navigation, a DELETE and a capture all reach this, and a DELETE that took
 * two seconds to acknowledge because a decode was waiting on a busy card
 * would be a worse camera than one that shows a still.
 */
static void wiggle_stop(void) {
  if (s_wig_gen != 0) gallery_frames_cancel();
  s_wig_gen = 0;
  s_wig_have = 0;
  s_wig_play = false;
  s_wig_repeat = false;
  s_wig_oneway = false;
  s_wig_len = 0;
  s_wig_pos = 0;
  s_wig_count = 0;
  s_wig_next_us = 0;
  s_quad = false;
  s_quad_ready = false;
  s_wig_wait = false;
}

static void photo_release(void) {
  wiggle_stop();
  /* Per photograph, not per swing: wiggle_stop() is also a dialog and a
   * capture, and the pin has to survive those. */
  s_wig_pin = false;
  s_wig_pin_shown_us = 0;
  if (s_photo) { free(s_photo); s_photo = NULL; }
  s_photo_ok = false;
  s_photo_fav = false;
  s_photo_seek = 0; /* leaving PHOTO, or opening another: nothing is owed */
}

/* Decoded at PH_W x PH_H rather than by scaling the 252 px gallery tile:
 * thumb_load takes any target size, so there is no reason to show a
 * thumbnail blown up to most of the screen.
 *
 * Takes the card, like every other reader. This runs up to three full-res
 * hardware JPEG decodes off the SD card and it did so without going through
 * the arbiter at all, while gallery.c's scan and its tile loads both hold
 * STORAGE_USER_UI for the same bus. A decode that lands mid-capture shares
 * the SDMMC bus with four frames being written and widens the spread between
 * them, which is the one number the capture pipeline exists to keep small.
 * Same 2 s budget as the gallery.
 *
 * Returns false when the card could not be taken, so the caller can say so
 * and stay where it is. It still returns true for a decode that found no
 * readable file - that is the NO IMAGE state, which is a picture of the
 * photograph screen rather than a reason not to open it. */
static bool photo_open(const gallery_item_t *it) {
  /* The card first, before any state names the new photograph: a refused
   * acquire must leave the module describing whatever it described before,
   * with nothing allocated for a picture that was never decoded. */
  if (!ui_card_take(2000)) return false;

  photo_release();
  snprintf(s_photo_id, sizeof s_photo_id, "%s", it->id);
  snprintf(s_photo_mode, sizeof s_photo_mode, "%s", it->mode);
  s_photo_frames = it->frames;
  s_photo_have = it->have;
  s_photo_partial = it->partial;
  s_photo_asked = 0xF; /* the card cannot say; first_review_open() can */
  /* The gallery already read META.JSON for this tile, so the flag is taken
   * from the item rather than read off the card a second time. The screen owns
   * its own copy from here on because the toggle below changes it and the
   * gallery's slot is only refreshed on the next scan. */
  s_photo_fav = it->favorite;
  s_photo_ms = it->captured_ms;
  s_photo_sent = it->sent;
  s_photo_pos = 0;
  {
    const gallery_item_t *slots = gallery_slots();
    for (int i = 0; i < GALLERY_PAGE; i++) {
      if (it == &slots[i]) s_photo_pos = (int16_t)(gallery_page() * GALLERY_PAGE + i + 1);
    }
  }

  /* 64-byte aligned, because this is a PPA destination and the PPA is a DMA
   * engine: a plain heap_caps_malloc gave 4-byte alignment and every scale
   * returned ESP_ERR_INVALID_ARG, including a 1:1 one, so the gallery drew
   * nothing for every capture ever taken. viewfinder.c allocates its own
   * tiles this way already; this is the same rule, applied where it was
   * missed. */
  s_photo = heap_caps_aligned_calloc(64, 1, THUMB_TILE_BYTES(PH_W, PH_H), MALLOC_CAP_SPIRAM);
  if (s_photo == NULL) {
    storage_release(STORAGE_USER_UI);
    return true;
  }

  static const char *const TRY[3] = {"C1.JPG", "THUMB.JPG", "C2.JPG"};
  for (int i = 0; i < 3; i++) {
    char path[128];
    snprintf(path, sizeof path, "%s/%s/%s", CAPTURES_DIR, it->id, TRY[i]);
    if (thumb_load(path, s_photo, PH_W, PH_H, K_GROUND) == ESP_OK) {
      s_photo_ok = true;
      break;
    }
  }
  storage_release(STORAGE_USER_UI);

  /*
   * The rest of the wiggle, in the background, after the card is back.
   *
   * Only for a wiggle with more than one frame: a quad is four views of four
   * different framings and stepping through them is a slideshow, not a
   * parallax, and a single has nothing to step through. Both stay exactly as
   * they were, which is the requirement.
   *
   * Posted after the release rather than before it so the gallery task is not
   * queued behind a lock this task is still holding for a decode it has
   * already finished.
   *
   * C1 is decoded again by the job even though `s_photo` usually holds it.
   * That is one extra decode on a background task, and it buys the one thing
   * that matters: every frame in the swing came from the same source at the
   * same size. `s_photo` falls back to THUMB.JPG and even to C2, so reusing
   * it would put a 300 px thumbnail, or the wrong lens, into position one of
   * a swing of full-size frames - a visible pop once a cycle.
   */
  const bool wiggle = strcmp(s_photo_mode, "wiggle") == 0;
  const bool quad = strcmp(s_photo_mode, "quad") == 0;
  if ((wiggle || quad) && s_photo_frames > 1) {
    uint32_t gen = 0;
    /* A quad's four looks share the well, so each is decoded at half its size
     * and drawn in its own quadrant; the well stays 4:3 because the quadrant
     * is. No alignment for a quad - four framings of four different looks are
     * meant to differ. */
    s_quad = quad;
    const int fw = quad ? PH_W / 2 : PH_W, fh = quad ? PH_H / 2 : PH_H;
    /*
     * Where the alignment offsets come from (#161), in the order the contract
     * gives (types.ts, MEDIA_INFO `meta.calibration`):
     *
     *   1. the CAPTURE's own META.JSON block - what was true at the shutter
     *      press, which is the only honest answer for a photograph taken
     *      before the lenses were last calibrated. The gallery's single META
     *      parse already carried it here in `it->cal`.
     *   2. failing that, the live device calibration - and this body HAS none:
     *      nothing in the firmware stores per-camera offsets, and nothing
     *      writes that META block either, so every capture on every card today
     *      reaches step 3.
     *   3. all zeros, which is a clean no-op - NULL here, and the frames are
     *      placed exactly as #160 placed them. Never an invented offset: a
     *      guessed correction moves the subject to a place it never was.
     *
     * The day an align editor writes either source, the panel and the Roll's
     * baked WebP crop and shift identically, because both compute it from
     * pure_align_plan().
     */
    static pure_cam_offset_t dev_cal[PURE_WIGGLE_FRAMES_MAX];
    const bool have_dev = wiggle && calib_load(dev_cal) &&
                          pure_align_has_offset(dev_cal, PURE_WIGGLE_FRAMES_MAX);
    const pure_cam_offset_t *off =
        (wiggle && it->cal_present && pure_align_has_offset(it->cal, PURE_WIGGLE_FRAMES_MAX))
            ? it->cal
        : have_dev ? dev_cal
                   : NULL;
    if (wiggle) {
      /* Not yet: the frames are measured first (wiggle_match_poll), and that
       * source is the prior the measurement starts from and falls back to. */
      s_wig_fw = fw;
      s_wig_fh = fh;
      s_wig_has_prior = off != NULL;
      for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
        s_wig_prior[i] = off != NULL ? off[i] : (pure_cam_offset_t){0, 0, 0};
      }
      /* The capture's own pin, off the same META parse as its calibration. */
      s_wig_pin = it->pivot_present;
      s_wig_pin_x = it->pivot_x;
      s_wig_pin_y = it->pivot_y;
      s_wig_wait = true;
    } else if (gallery_frames_begin(it->id, fw, fh, K_GROUND, off, &gen) == ESP_OK) {
      s_wig_gen = gen;
    }
  }
  return true;
}

static void match_task(void *arg) {
  (void)arg;
  int n = 0;
  uint8_t decoded = 0;
  bool pinned = false;
  if (storage_acquire(STORAGE_USER_UI, 5000)) {
    n = calib_measure(s_match_dir, s_match_ref, s_match_has_prior ? s_match_prior : NULL,
                      s_match_faces, s_match_has_win ? s_match_win : NULL, s_match_off, &decoded,
                      &pinned);
    storage_release(STORAGE_USER_UI);
  }
  s_match_n = n;
  s_match_decoded = decoded;
  s_match_pinned = pinned;
  s_match_result = 1;
#ifdef ESP_PLATFORM
  vTaskSuspend(NULL);
#endif
}

/* The aiming lens: everything is measured against it, so the corrected
 * photograph sits where it was framed. The same choice calib_task makes. */
static int match_ref(void) {
  const char *const v = config_str("shoot.viewfinder", "cam2");
  return (v[3] >= '1' && v[3] <= '4') ? v[3] - '1' : 1;
}

static bool match_start(const char *id, bool has_prior, const pure_cam_offset_t *prior) {
  if (s_match_busy || s_match_result != 0) {
    klog("P4", "wiggle %s: a measurement is still running", id);
    return false;
  }
  /* Said once per open, so the ring shows what the swing waited on: this
   * line to `measured` is the measurement, `measured` to `playing` is the
   * frames job. A swing that never came is readable from here too. */
  klog("P4", "wiggle %s: measuring against cam%d%s%s", id, match_ref() + 1,
       has_prior ? " from the calibration" : "", s_wig_pin ? " on the pin" : "");
  snprintf(s_match_dir, sizeof s_match_dir, "%s/%s", CAPTURES_DIR, id);
  snprintf(s_match_id, sizeof s_match_id, "%s", id);
  s_match_ref = match_ref();
  s_match_has_prior = has_prior;
  s_match_faces = faces_cascade();
  s_match_has_win = s_wig_pin;
  s_match_gen = s_wig_pin_gen;
  if (s_wig_pin) cal_pin_window(s_wig_pin_x, s_wig_pin_y, CAL_W, CAL_H, s_match_win);
  for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
    s_match_prior[i] = has_prior ? prior[i] : (pure_cam_offset_t){0, 0, 0};
  }
  s_match_busy = true;
#ifdef ESP_PLATFORM
  if (xTaskCreateWithCaps(match_task, "match", 12288, NULL, 3, &s_match_task, MALLOC_CAP_SPIRAM) != pdPASS) {
    s_match_task = NULL;
    s_match_busy = false;
    klog("P4", "wiggle %s: no task to measure on, playing as calibrated", id);
    return false;
  }
#else
  match_task(NULL);
#endif
  return true;
}

/* Begin the waiting wiggle's frames job with `off`, and stop waiting. */
static void wiggle_begin_frames(const pure_cam_offset_t *off) {
  uint32_t gen = 0;
  s_wig_wait = false;
  if (gallery_frames_begin(s_photo_id, s_wig_fw, s_wig_fh, K_GROUND, off, &gen) == ESP_OK) {
    s_wig_gen = gen;
  }
}

/*
 * One pass of the wait, on the UI task: take a finished measurement if it is
 * this photograph's, start one if none is running.
 *
 * A measurement that belongs to a photograph someone has already left is
 * dropped, and the one for the photograph on screen starts on the next pass.
 */
static void wiggle_match_poll(void) {
  if (s_match_result != 0) {
    if (s_match_task != NULL) {
      if (eTaskGetState(s_match_task) != eSuspended) return;
      vTaskDeleteWithCaps(s_match_task);
      s_match_task = NULL;
    }
    s_match_result = 0;
    s_match_busy = false;
    /* This photograph's, and measured on the pin as it is now: a result from
     * before a tap is the old pivot and is dropped, and the next pass starts
     * the measurement again round the pin. */
    if (strcmp(s_match_id, s_photo_id) == 0 && s_match_gen == s_wig_pin_gen) {
      int decoded = 0;
      for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
        if (s_match_decoded & (1u << i)) decoded++;
      }
      const bool ref_in = (s_match_decoded & (1u << (s_match_ref & 3))) != 0;
      const bool whole = ref_in && s_match_n > 0 && s_match_n == decoded - 1;
      if (whole) {
        /* Centred on the decoded frames' mean, like Studio: the crop that
         * survives the moves is then the smallest and the picture stays
         * where it was framed. A frame that did not decode is not shown and
         * does not vote. */
        double mx = 0, my = 0;
        for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
          if (!(s_match_decoded & (1u << i))) continue;
          mx += s_match_off[i].x / decoded;
          my += s_match_off[i].y / decoded;
        }
        for (int i = 0; i < PURE_WIGGLE_FRAMES_MAX; i++) {
          if (!(s_match_decoded & (1u << i))) continue;
          s_match_off[i].x -= mx;
          s_match_off[i].y -= my;
        }
        klog_tel("P4", "wiggle %s measured %d/%d on %s: %+.0f,%+.0f %+.0f,%+.0f %+.0f,%+.0f %+.0f,%+.0f",
                 s_photo_id, s_match_n, decoded,
                 s_match_has_win ? "the pin" : s_match_pinned ? "a face" : "the centre",
                 s_match_off[0].x, s_match_off[0].y, s_match_off[1].x, s_match_off[1].y,
                 s_match_off[2].x, s_match_off[2].y, s_match_off[3].x, s_match_off[3].y);
        wiggle_begin_frames(s_match_off);
      } else {
        klog_tel("P4", "wiggle %s measured %d/%d: %s", s_photo_id, s_match_n, decoded,
                 s_wig_has_prior ? "the calibration" : "untouched");
        wiggle_begin_frames(s_wig_has_prior ? s_wig_prior : NULL);
      }
      return;
    }
  }
  if (!s_match_busy && !match_start(s_photo_id, s_wig_has_prior, s_wig_prior)) {
    /* No task to measure on: the photograph plays as it did before. */
    wiggle_begin_frames(s_wig_has_prior ? s_wig_prior : NULL);
  }
}

/*
 * One pass of the player. True when the picture on screen has to change.
 *
 * Called from ui_task on every pass, which is every 20 ms, and it is the only
 * thing that moves the frame. The panel is paced by that loop rather than by a
 * timer or a spin: a 20 ms pass lands within one pass of every 66..200 ms
 * frame deadline, and the deadline is advanced by whole periods rather than
 * set from `now`, so the swing does not drift.
 *
 * Rejected: a present loop of its own, the way SCR_SHOOT presents
 * unconditionally at 60 ms. That would make the photograph screen a painter
 * whether or not anything moved - a still photograph would repaint 12 times a
 * second for as long as someone looked at it, on a battery.
 */
static bool wiggle_tick(void) {
  if (s_wig_wait) {
    wiggle_match_poll();
    return false;
  }
  if (s_wig_gen == 0) return false;
  /* A quad grid that has been drawn is finished: it neither loads nor plays. */
  if (s_quad_ready) return false;

  /* Not while a dialog is up, not while a capture is running.
   *
   * The dialog is the plain one: DELETE asks a question over the picture, and
   * a picture that keeps moving under a modal is a screen that has not
   * stopped to ask. The capture is the important one: the shutter owns the
   * camera for a second or two and this is a decoration. Both PAUSE - the
   * position and the deadline are kept - so dismissing a dialog carries on
   * mid-swing rather than snapping back to frame one.
   *
   * CAPTURE_DONE is not a running capture: it is the report waiting for its
   * acknowledgement, which under AFTER SHOT = HOLD is a finger that may never
   * come. The review after a shot IS this screen, opened on that report, so
   * pausing on DONE held every review as a still until it was touched - on
   * the bench, a shot measured and loaded in six seconds and swung only at a
   * tap two minutes later. */
  const capture_stage_t cstage = capture_stage();
  if (s_dialog != DLG_NONE || (cstage != CAPTURE_IDLE && cstage != CAPTURE_DONE)) {
    s_wig_next_us = 0;
    return false;
  }

  if (s_wig_len == 0) {
    /* Still loading. Nothing on screen changes until every frame has been
     * tried: a swing that grows from two frames to four while someone watches
     * changes speed and shape twice, which reads as a fault. */
    uint32_t have = 0;
    bool done = false;
    if (!gallery_frames_state(s_wig_gen, &have, &done) || !done) return false;

    s_wig_have = have;
    s_wig_count = 0;
    for (int i = 0; i < GALLERY_FRAME_MAX; i++) {
      if (have & (1u << i)) s_wig_count++;
    }

    if (s_quad) {
      /* A grid, not a swing: no order, no period, nothing to step. One repaint
       * replaces the still with the four looks (or the still stays, when none
       * decoded - the NO IMAGE of a quad is its still). s_wig_gen is kept so
       * photo_release cancels the finished job like any other. */
      s_quad_ready = s_wig_count > 0;
      if (!s_quad_ready) klog("P4", "quad %s: no frame decoded, showing the still", s_photo_id);
      return s_quad_ready;
    }

    /* The camera's own stored preference, not a second one invented here.
     * config_str's result is used on the next line and not kept, which is what
     * that ring is for. */
    const pure_wiggle_loop_t loop = pure_wiggle_loop(config_str("wiggle.loop", "continuous"));
    const bool rtl = pure_wiggle_direction_rtl(config_str("wiggle.direction", "ltr"));
    s_wig_len = pure_wiggle_sequence(loop, rtl, have, s_wig_seq, (int)sizeof s_wig_seq,
                                     &s_wig_repeat);
    s_wig_period_ms = pure_wiggle_period_ms(config_int("wiggle.fps", PURE_WIGGLE_FPS_DEFAULT));
    /* One-way modes snap from the far frame back to the near one, and that snap
     * is the effect; a bounce turns around instead. Kept as state because the
     * note row and future readers need to know which kind of wrap they saw. */
    s_wig_oneway = loop != PURE_WIGGLE_BOUNCE;

    if (s_wig_len < 2) {
      /*
       * Nothing to play: no frame decoded, or one. The still IS the graceful
       * answer, so there is no banner - but it is said once, here, because a
       * wiggle that will not play is either a partly-written capture or a
       * codec that stopped, and neither is visible from the outside.
       * Once per photograph, never per frame: s_wig_gen is cleared below, so
       * this branch cannot be re-entered for the same open.
       */
      klog("P4", "wiggle %s will not play: %d of 4 frames decoded", s_photo_id, s_wig_count);
      wiggle_stop();
      return false;
    }
    /* An order exists from here on, and `s_wig_len` is what says so. It stays
     * set for as long as the photograph is open, through a pause and past the
     * end of a sweep, because it is also what tells the draw to keep showing
     * the frame the swing rests on rather than snapping back to the still. */

    s_wig_play = true;
    s_wig_pos = 0;
    s_wig_next_us = esp_timer_get_time() + (int64_t)s_wig_period_ms * 1000;
    klog("P4", "wiggle %s playing %d frames at %d ms", s_photo_id, s_wig_len, s_wig_period_ms);
    /* Repaint now: the first frame of the order is not necessarily what the
     * still showed (rtl starts at C4), and the frame note appears with it. */
    return true;
  }

  /* A sweep that has run its one pass, holding its last frame. */
  if (!s_wig_play) return false;

  const int64_t now = esp_timer_get_time();
  const int64_t period_us = (int64_t)s_wig_period_ms * 1000;
  if (s_wig_next_us == 0) {
    /* Resuming from a pause. Give the frame on screen a full period rather
     * than firing immediately, or dismissing a dialog would jump the swing. */
    s_wig_next_us = now + period_us;
    return false;
  }
  if (now < s_wig_next_us) return false;

  if (s_wig_pos + 1 >= s_wig_len && !s_wig_repeat) {
    /* KDP `sweep` is media's `once` (packages/media/src/playback.ts): one pass,
     * then hold the last frame. Holding rather than snapping back to C1,
     * because the end of the sweep is where the photograph was left. */
    s_wig_play = false;
    return false;
  }
  s_wig_pos = (s_wig_pos + 1) % s_wig_len;

  /* By whole periods, so a late pass does not shorten the next frame. A deadline
   * that has fallen more than a period behind - the loop was busy with a toast
   * or a capture banner - is resynced instead of firing several times in a row
   * to catch up, which would be a stutter rather than a wiggle. */
  s_wig_next_us += period_us;
  if (s_wig_next_us < now) s_wig_next_us = now + period_us;
  return true;
}

/** The pixels the photograph screen should draw: the frame of the swing when
 * one is playing, the still otherwise. Never a buffer whose bit is clear. */
static const uint16_t *photo_pixels(void) {
  if (s_wig_len >= 2) {
    const int frame = s_wig_seq[s_wig_pos];
    if (s_wig_have & (1u << frame)) {
      const uint16_t *px = gallery_frame_pixels(frame);
      if (px != NULL) return px;
    }
  }
  return s_photo_ok ? s_photo : NULL;
}

/*
 * Flip the open photograph's favourite flag, on the card.
 *
 * The same META.JSON rewrite MEDIA_FAVORITE performs, through the same
 * function (kdp_server.h) rather than a second copy of it here - the two would
 * otherwise be free to disagree about the document's shape, and the host and
 * the body would then show different flags for the same photograph.
 *
 * Takes the card, like photo_open() and the delete: this is a write to a
 * directory a capture may be writing into. 2 s, and on a refusal nothing is
 * written and the star does not move, which is the only honest answer - a UI
 * that flips the star and loses the write is worse than one that says no.
 */
/*
 * Send this photograph to the active Roll.
 *
 * A photograph taken ON the Roll was queued by the shutter and the queue
 * refuses to queue it twice (upload_queue_enqueue is the same path). One
 * taken off any Roll - before the body joined one, or with the radio down -
 * is a local photograph, and this is the one way to adopt it: queued for the
 * Roll active now, with whichever frames the card actually holds.
 */
static void photo_send_to_roll(void) {
  if (s_photo_id[0] == '\0') return;
  if (!roll_state_active()) {
    toast("No active roll");
    audio_warning();
    return;
  }
  /* What the card holds for this capture: the thumbnail, and which frames.
   * Asked of the gallery, which owns the card's layout; this file never
   * touches the filesystem itself. Those are FatFs reads, so never from a
   * draw: a tap's handler on this task (#248). */
  assert(!s_in_render && "card read inside a draw");
  bool has_thumb = false;
  uint8_t slots[4];
  const int n = gallery_capture_files(s_photo_id, &has_thumb, slots, 4);
  esp_err_t err = upload_queue_enqueue(s_photo_id, has_thumb);
  if (err == ESP_ERR_INVALID_STATE) {
    roll_state_t roll;
    if (!roll_state_get(&roll) || roll.roll_id[0] == '\0') {
      toast("No active roll");
      audio_warning();
      return;
    }
    if (n <= 0) {
      toast("No pictures on the card to send");
      audio_warning();
      return;
    }
    err = upload_queue_enqueue_slots(s_photo_id, roll.roll_id, slots, n, has_thumb);
  }
  if (err == ESP_OK) {
    toast("Sent to the roll");
    audio_done();
  } else {
    toast("Could not send. Try again later");
    audio_warning();
  }
}

/*
 * Pin the wigglegram where the finger landed (0.4.73).
 *
 * The tap is the pivot: fractions of the picture well, which shows the
 * aiming lens's frame at PH_W x PH_H, so the window the measurement takes
 * is round what was under the finger. The swing stops, the frames are
 * measured again on that window, and come back pinned there - about three
 * seconds, the wait of an open. The pin goes into the capture's META.JSON
 * so the next open, and Studio, pin the same point. A second tap on the
 * pin takes it out, and the face or the centre is the pivot again. A tap
 * on the far wall pins the wall: the subject swings instead, which is the
 * other wigglegram the reference reel makes.
 *
 * The write takes the card like the favourite does, and a photograph with
 * no META.JSON (NOT_FOUND) is pinned for this open only: the swing is the
 * point, the record is a courtesy.
 */
/*
 * Where the aiming lens's frame is in the well: the still while one shows,
 * the aiming lens's own frame of the swing otherwise. The still is fitted
 * and centred, the swing's frames are a crop of theirs, so neither is the
 * well corner to corner and the pin has to go through this both ways. False
 * where no loader recorded a view (the Twin, whose frames fill the well):
 * the well is the frame there.
 */
static bool ph_view(thumb_view_t *v) {
  const uint16_t *shown = photo_pixels();
  if (shown == NULL) return false;
  if (shown != s_photo) {
    const int rc = match_ref();
    const uint16_t *r = (s_wig_have & (1u << rc)) ? gallery_frame_pixels(rc) : NULL;
    if (r != NULL) shown = r;
  }
  return thumb_view_of(shown, v) && v->ow > 0 && v->oh > 0 && v->sw > 0 && v->sh > 0 &&
         v->src_w > 0 && v->src_h > 0;
}

static void photo_pin(int lx, int ly) {
  if (s_photo_id[0] == '\0' || strcmp(s_photo_mode, "wiggle") != 0 || s_photo_frames < 2) return;
  float fx = (float)(lx - ph_well_x()) / (float)PH_W, fy = (float)(ly - PH_TOP) / (float)PH_H;
  thumb_view_t pv;
  if (ph_view(&pv)) {
    const int tx = lx - ph_well_x() - pv.ox, ty = ly - PH_TOP - pv.oy;
    /* The well's own ground beside a fitted picture is not the picture. */
    if (tx < 0 || ty < 0 || tx >= pv.ow || ty >= pv.oh) return;
    fx = ((float)pv.sx + (float)tx * (float)pv.sw / (float)pv.ow) / (float)pv.src_w;
    fy = ((float)pv.sy + (float)ty * (float)pv.sh / (float)pv.oh) / (float)pv.src_h;
  }
  if (fx < 0.0f) fx = 0.0f;
  if (fx > 1.0f) fx = 1.0f;
  if (fy < 0.0f) fy = 0.0f;
  if (fy > 1.0f) fy = 1.0f;
  const bool remove = s_wig_pin && fabsf(fx - s_wig_pin_x) < PH_PIN_NEAR &&
                      fabsf(fy - s_wig_pin_y) < PH_PIN_NEAR;
  if (!ui_card_take(2000)) {
    toast("Card busy. Try again");
    audio_warning();
    return;
  }
  const double pivot[2] = {fx, fy};
  const esp_err_t err = media_pivot_set(s_photo_id, remove ? NULL : pivot);
  storage_release(STORAGE_USER_UI);
  if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
    toast("Could not save the change");
    audio_warning();
    return;
  }
  s_wig_pin = !remove;
  s_wig_pin_x = fx;
  s_wig_pin_y = fy;
  s_wig_pin_gen++;
  s_wig_pin_shown_us = esp_timer_get_time() + PH_PIN_SHOW_US;
  klog("P4", "wiggle %s %s %.2f,%.2f%s", s_photo_id, remove ? "pin removed at" : "pinned at", fx, fy,
       err == ESP_ERR_NOT_FOUND ? " (no META.JSON: this open only)" : "");
  /* The swing stops and the frames are measured again, round the pin. The
   * frame size and the prior are the open's; only the window changes. */
  wiggle_stop();
  s_wig_wait = true;
  /* So the slot behind this screen carries the pin when the photograph is
   * opened again from the same page. A card rescan on the gallery task. */
  if (err == ESP_OK) gallery_refresh();
  toast(remove ? "Pin removed" : "Pinned here");
}

static void photo_toggle_favourite(void) {
  if (s_photo_id[0] == '\0') return;
  if (!ui_card_take(2000)) {
    toast("Card busy. Try again");
    audio_warning();
    return;
  }
  const bool want = !s_photo_fav;
  const esp_err_t err = media_favorite_set(s_photo_id, want);
  storage_release(STORAGE_USER_UI);
  if (err != ESP_OK) {
    /* NOT_FOUND is a capture with no META.JSON, which the gallery can show and
     * this cannot mark. One message for all of them: the user's next move is
     * the same whichever it was. */
    toast("Could not save the change");
    audio_warning();
    return;
  }
  s_photo_fav = want;
  klog("P4", "favourite %s %s", s_photo_id, want ? "on" : "off");
  /* So the tile behind this screen carries the mark when the user goes back.
   * The refresh is a card rescan on the gallery task, not work done here. */
  gallery_refresh();
  toast(want ? "Favourite" : "Not favourite");
}

/*
 * Which slot of the current gallery page the open photograph is, or -1.
 *
 * The page's six slots are what the gallery task has in RAM; the open
 * photograph came from one of them, so this is a string compare per slot and
 * no card. -1 when the page has turned under the screen, or the slot has not
 * been filled yet after a turn.
 */
static int photo_slot(void) {
  if (s_photo_id[0] == '\0') return -1;
  const gallery_item_t *slots = gallery_slots();
  for (int i = 0; i < GALLERY_PAGE; i++) {
    if (slots[i].state != TILE_EMPTY && strcmp(slots[i].id, s_photo_id) == 0) return i;
  }
  return -1;
}

/*
 * The neighbour a step would open: within the page it is a slot, and at the
 * page's ends it is the page beyond. `*slot` is -1 when the step leaves the
 * page. False when there is nothing that way at all.
 */
static bool photo_neighbour(int delta, int *slot) {
  const int at = photo_slot();
  *slot = -1;
  if (at < 0) return false;
  const int want = at + delta;
  const gallery_item_t *slots = gallery_slots();
  if (want >= 0 && want < GALLERY_PAGE && slots[want].state != TILE_EMPTY) {
    *slot = want;
    return true;
  }
  const int pg = gallery_page();
  return delta < 0 ? pg > 0 : pg < gallery_pages() - 1;
}

/*
 * PHOTO 37: the open photograph's place in the gallery, 1 the newest. From its
 * slot while its page is the one in RAM, else the place it was opened at, so
 * the line holds while a step turns the page under it. 0 when neither knows:
 * the review after a shot, before the gallery's page holds it.
 */
static int photo_pos(void) {
  const int at = photo_slot();
  if (at >= 0) return gallery_page() * GALLERY_PAGE + at + 1;
  return s_photo_pos;
}

/*
 * Step to the previous or next photograph.
 *
 * Within the page it opens the neighbour in place, on this screen. Past the
 * page's end it turns the page and stays (#247): the six new slots are ids
 * the gallery task has not read yet, so the photograph on the glass stays up
 * until the near end of the new page has been read, and photo_seek_poll()
 * opens it - NEXT the first, PREV the last. The roll's two ends are the only
 * dead ends. It never starts a move: whatever it opens is a repaint.
 */
static void photo_step(int delta) {
  /* A step already turning the page: the next photograph opens by itself,
   * and a second press would turn a second page under it. */
  if (s_photo_seek != 0) return;
  int slot;
  if (!photo_neighbour(delta, &slot)) {
    toast(photo_slot() < 0 ? "Still reading the card" : (delta < 0 ? "First photo" : "Last photo"));
    return;
  }
  if (slot < 0) {
    gallery_turn(delta);
    s_photo_seek = (int8_t)(delta < 0 ? -1 : 1);
    s_photo_seek_us = esp_timer_get_time();
    return;
  }
  const gallery_item_t *it = &gallery_slots()[slot];
  if (it->id[0] == '\0') {
    toast("Still reading the card");
    return;
  }
  if (!photo_open(it)) {
    toast("Card busy. Try again");
    audio_warning();
  }
}

/*
 * The photograph a step across the page's edge owes, opened once the gallery
 * task has read its slot: the first of the new page after NEXT, the last
 * after PREV. ui_pass() only, never a draw. It waits under a question, which
 * is about the photograph still on the glass. A card that has not answered in
 * PHOTO_SEEK_MAX_US, or a page that came back empty, gets the grid, which is
 * where the reading is shown.
 */
static void photo_seek_poll(void) {
  if (s_photo_seek == 0) return;
  if (s_screen != SCR_PHOTO) {
    s_photo_seek = 0;
    return;
  }
  if (s_dialog != DLG_NONE || anim_active()) return;
  const gallery_item_t *slots = gallery_slots();
  int want = 0;
  if (s_photo_seek < 0) {
    want = -1;
    for (int i = GALLERY_PAGE - 1; i >= 0 && want < 0; i--) {
      if (slots[i].state != TILE_EMPTY) want = i;
    }
  }
  const bool empty = want < 0 || slots[want].state == TILE_EMPTY;
  if (!empty && (slots[want].state == TILE_PENDING || slots[want].id[0] == '\0')) {
    if (esp_timer_get_time() - s_photo_seek_us <= PHOTO_SEEK_MAX_US) return;
  }
  if (empty || slots[want].state == TILE_PENDING || slots[want].id[0] == '\0') {
    s_photo_seek = 0;
    go(SCR_GALLERY, MOTION_BACK_MS);
    return;
  }
  s_photo_seek = 0;
  if (!photo_open(&slots[want])) {
    /* The page under the glass has turned, so the photograph still up has no
     * neighbours here any more: the grid, with the reason. */
    toast("Card busy. Try again");
    audio_warning();
    go(SCR_GALLERY, MOTION_BACK_MS);
    return;
  }
  ui_render(render_screen, NULL);
}

static void draw_photo(void) {
  fill(0, 0, UI_W, UI_H, K_GROUND);

  const int px = ph_well_x(), py = PH_TOP;
  const int col_x = ph_col_x(), fx = col_x + PH_FPAD;
  /* The frame of the swing while one is playing, the still otherwise. Same
   * size, same well, same everything else: the picture moves and no pixel of
   * the chrome around it does. */
  const uint16_t *src = s_quad_ready ? NULL : photo_pixels();
  if (s_quad_ready) {
    /*
     * The quad: all four looks, 2x2, in reading order - C1 top-left, C2
     * top-right, C3 bottom-left, C4 bottom-right, the same order the gallery
     * tile and META count them. Each quadrant is one frame decoded at exactly
     * this size, so nothing is scaled here. A look that did not open is a dark
     * pane in place, so the other three do not move to fill it: a quad with a
     * hole says where the hole is.
     *
     * The pane says which lens with the mark - this lens's cell red (an
     * outline for a lens that was not asked), the others as they opened -
     * and why in one word: MISSING when the file is
     * not on the card, DAMAGED when it is and would not decode. It said "C3",
     * a camera number.
     */
    const int qw = PH_W / 2, qh = PH_H / 2;
    for (int i = 0; i < GALLERY_FRAME_MAX; i++) {
      const int qx = px + (i & 1) * qw, qy = py + (i >> 1) * qh;
      const uint16_t *fp = (s_wig_have & (1u << i)) ? gallery_frame_pixels(i) : NULL;
      if (fp != NULL) {
        blit_rows(fp, qw, qx, qy, qw, qh);
      } else {
        fill(qx, qy, qw, qh, K_GROUND);
        fm_cell_t gst[4];
        for (int k = 0; k < 4; k++) gst[k] = (s_wig_have & (1u << k)) ? FM_ON : FM_OFF;
        /* Red when the lens was asked; an outline when it was never asked. */
        const uint32_t qb = 1u << i;
        const bool asked_short = s_photo_partial && (s_photo_asked & qb);
        gst[i] = ((s_photo_have & qb) || asked_short) ? FM_LOST : FM_ABSENT;
        const int gc = 14, gw = 4 * gc + 3 * FM_GAP;
        const int gy = qy + (qh - (gc + 8 + K_TYPE_CAPTION->line_h)) / 2;
        four_mark(qx + (qw - gw) / 2, gy, gc, gst, true);
        text_mid(K_TYPE_CAPTION, qx + qw / 2, gy + gc + 8,
                 (s_photo_have & (1u << i)) ? "DAMAGED" : "MISSING", K_INK_QUIET);
      }
    }
    /* A 2 px seam in the ground colour between the quadrants, over one edge
     * pixel of each: four pictures touching read as one picture with a crease,
     * and the same tone as the surround makes the grid read as four wells. */
    fill(px + qw - 1, py, 2, PH_H, K_GROUND);
    fill(px, py + qh - 1, PH_W, 2, K_GROUND);
  } else if (src != NULL) {
    blit_rows(src, PH_W, px, py, PH_W, PH_H);
  } else {
    fill(px, py, PH_W, PH_H, K_GROUND);
    text_mid(K_TYPE_LABEL, px + PH_W / 2, py + PH_H / 2 - 12, "NO IMAGE", K_INK_QUIET);
  }
  /* The picture in a well, in the dark chrome's own tones. It was a 1 px
   * keyline, which is the one thing this grammar has no word for: a frame is
   * either raised or sunken, and a photograph is set into the body. */
  outline(px - 1, py - 1, PH_W + 2, PH_H + 2, K_RULE);

  /* The pin, while the frames are measured round it and for a moment after:
   * an open square on the point, ink over ground, so the finger sees what it
   * chose. Not left on the picture - the pinned swing is the thing to look
   * at, and the pin is the one thing in it that does not move. */
  if (s_wig_pin && src != NULL && (s_wig_wait || esp_timer_get_time() < s_wig_pin_shown_us)) {
    int cx = px + (int)(s_wig_pin_x * (float)PH_W), cy = py + (int)(s_wig_pin_y * (float)PH_H);
    thumb_view_t pv;
    if (ph_view(&pv)) {
      cx = px + pv.ox +
           (int)((s_wig_pin_x * (float)pv.src_w - (float)pv.sx) * (float)pv.ow / (float)pv.sw);
      cy = py + pv.oy +
           (int)((s_wig_pin_y * (float)pv.src_h - (float)pv.sy) * (float)pv.oh / (float)pv.sh);
    }
    /* A pin the swing's crop left outside the well is drawn at its edge. */
    if (cx < px + PH_PIN_R + 1) cx = px + PH_PIN_R + 1;
    if (cx > px + PH_W - PH_PIN_R - 1) cx = px + PH_W - PH_PIN_R - 1;
    if (cy < py + PH_PIN_R + 1) cy = py + PH_PIN_R + 1;
    if (cy > py + PH_H - PH_PIN_R - 1) cy = py + PH_H - PH_PIN_R - 1;
    outline(cx - PH_PIN_R - 1, cy - PH_PIN_R - 1, 2 * PH_PIN_R + 2, 2 * PH_PIN_R + 2, K_GROUND);
    outline(cx - PH_PIN_R, cy - PH_PIN_R, 2 * PH_PIN_R, 2 * PH_PIN_R, K_INK);
    outline(cx - PH_PIN_R + 1, cy - PH_PIN_R + 1, 2 * PH_PIN_R - 2, 2 * PH_PIN_R - 2, K_GROUND);
  }

  /* Back: the system button, at the header's own origin. This screen drew a
   * bare chevron and the word BACK straight on the ground, the viewfinder
   * drew a plate at 10,10 and every other screen a 44 px square at
   * hd_btn_x() - three treatments of the one control that is on every screen.
   * It is the same button in the same place everywhere now. */
  {
    const int bx0 = hd_btn_x();
    btn_back(bx0, HD_BTN_Y, s_pressed == IT_BACK);
    if (foc(SCR_PHOTO, IT_BACK)) focus_inset(bx0, HD_BTN_Y, HD_BTN_W, HD_BTN, K_INK);
  }

  /* The caption, one fact per line down the column: when, what kind, and
   * where in the gallery. The frame count was a line too - "4 frames" - and
   * it is the mark below instead: the gallery already says this with
   * four cells and saying it twice in two grammars is how an interface stops
   * having one. */
  /*
   * The facts go in a well, the way every other value on this interface does.
   *
   * This column had two grammars in it: bare type on bare ground at the top,
   * three rounded controls at the foot, and 114 px of nothing between them -
   * which is what makes a screen read as placed rather than composed, and is
   * the reason this one looked unfinished next to LOOK and ABOUT. A well is
   * the container the column never had; it also gives the gap above the
   * buttons an edge to be a gap FROM.
   *
   * The height is computed from the same conditions the drawing below uses,
   * because the well has to be painted before the type that sits on it.
   */
  /* MISSING counts the lenses a partial capture asked and has no file for,
   * from the card, so it is there from the first frame. DAMAGED counts files
   * on the card that would not decode, once the decode has tried them all.
   * One line: a lens missing outranks a frame damaged. */
  int missing = 0, damaged = 0;
  if (s_photo_partial) {
    for (int k = 0; k < 4; k++) missing += (s_photo_asked & (1u << k)) && !(s_photo_have & (1u << k));
  }
  const bool decoded = (s_wig_len >= 2 || s_quad_ready) && s_wig_count > 0;
  if (decoded) {
    for (int k = 0; k < 4; k++) damaged += (s_photo_have & (1u << k)) && !(s_wig_have & (1u << k));
  }
  const bool short_wiggle = missing > 0 || damaged > 0;
  /*
   * The facts, top to bottom (#247): when it was taken, what kind of capture
   * it is, and where it is in the gallery - PHOTO 37. The raw capture number
   * led here and said nothing a person can use: CAP_000039 is a folder name,
   * the same prefix on every capture, and the number in it is not the
   * gallery's count. The date leads in ink; the mode and the place are
   * quiet, the mode in ink once the Roll has it.
   *
   * All three in the caption face. The date does not fit the column in the
   * label face - 170 px for 14 OCT 18:02 against PH_FACT_W - and a date cut
   * to fit is no date. A photograph from before the clock was set reads NO
   * DATE: DATE NOT SET ran to 6 px from the well's right edge.
   */
  char mode[24];
  snprintf(mode, sizeof mode, "%s", s_photo_mode);
  upcase(mode);
  const int pos = photo_pos();
  const int blk_pad = PH_BLK_PAD;
  int blk_h = blk_pad + K_TYPE_CAPTION->line_h;
  if (mode[0] != '\0') blk_h += K_TYPE_CAPTION->line_h;
  if (pos > 0) blk_h += K_TYPE_CAPTION->line_h;
  if (short_wiggle) blk_h += 6 + K_TYPE_CAPTION->line_h;
  blk_h += 18 + K_TYPE_CAPTION->line_h + 6 + 14; /* CAMERAS, then the mark */
  blk_h += blk_pad;
  well(col_x, PH_CAP_Y - blk_pad, PH_COL_W, blk_h);

  int cy = PH_CAP_Y;
  {
    /* A date the clock never set is 1970 plus the uptime: said as such, not
     * printed as 1 JAN. */
    char when[24];
    if (pure_epoch_plausible(s_photo_ms)) date_words(when, sizeof when, s_photo_ms);
    else snprintf(when, sizeof when, "NO DATE");
    char fitted[32];
    text_fit(fitted, sizeof fitted, K_TYPE_CAPTION, when, PH_FACT_W);
    text(K_TYPE_CAPTION, fx, cy, fitted, K_INK);
    cy += K_TYPE_CAPTION->line_h;

    /* The mode, and whether the Roll has it. One space: WIGGLE  SENT with
     * two ran 136 px, over PH_FACT_W. The mode comes from the card's manifest,
     * so it is fitted first and the suffix always shows. */
    if (mode[0] != '\0') {
      char fitmode[24], sub[48];
      text_fit(fitmode, sizeof fitmode, K_TYPE_CAPTION, mode,
               PH_FACT_W - (s_photo_sent ? text_w(K_TYPE_CAPTION, " SENT") : 0));
      snprintf(sub, sizeof sub, "%s%s", fitmode, s_photo_sent ? " SENT" : "");
      text(K_TYPE_CAPTION, fx, cy, sub, s_photo_sent ? K_INK : K_INK_QUIET);
      cy += K_TYPE_CAPTION->line_h;
    }

    if (pos > 0) {
      char place[24];
      snprintf(place, sizeof place, "PHOTO %d", pos);
      text(K_TYPE_CAPTION, fx, cy, place, K_INK_QUIET);
      cy += K_TYPE_CAPTION->line_h;
    }
  }

  /*
   * A photograph short of a lens says so, on the caption's fourth line.
   *
   * It used to be four minus what DECODED, so a one-lens body's photograph
   * read "3 MISSING" for lenses that were never asked, and a frame on the card
   * that would not open read as one that never arrived. Now the two are
   * counted apart (above), from gallery.c's `have` and the decode's mask.
   * Said only when it is short - a complete photograph needs no note.
   *
   * In the column rather than over the picture: the well is a photograph and
   * nothing this firmware has to say belongs inside it.
   */
  if (short_wiggle) {
    char note[24];
    if (missing > 0) snprintf(note, sizeof note, "%d MISSING", missing);
    else snprintf(note, sizeof note, "%d DAMAGED", damaged);
    text(K_TYPE_CAPTION, fx, cy + 6, note, K_INK_QUIET);
    cy += 6 + K_TYPE_CAPTION->line_h;
  }

  /*
   * Which of the four lenses this photograph has, and what the body is
   * running on - in the middle of the column, which was 250 px of nothing
   * between the facts at the top and the buttons at the foot. Two clumps and
   * a hole is what a screen looks like when its content was placed rather
   * than composed.
   *
   * The mark is the gallery's, at the size a column can afford: the one
   * object in this interface that says four cameras, in the one place the
   * user is looking at what four cameras made.
   */
  {
    fm_cell_t st[4];
    /* By lens, as the gallery tile: on the card, lost from a partial
     * capture, or not asked. Once the decode has tried them all, a file on
     * the card that would not open is red too, so DAMAGED says which lens
     * the way MISSING does. */
    for (int k = 0; k < 4; k++) {
      const uint32_t b = 1u << k;
      if (s_photo_have & b) st[k] = (decoded && !(s_wig_have & b)) ? FM_LOST : FM_ON;
      else st[k] = (s_photo_partial && (s_photo_asked & b)) ? FM_LOST : FM_ABSENT;
    }
    /* Flowed from the caption rather than pinned to a constant. PH_FOUR_Y was
     * 132 and the caption grew past it the day the typeface changed, which put
     * "3 OF 4 FRAMES" through the mark. A column reads top to bottom; its
     * geometry should too. */
    /* The word above the mark, not under it. Every other label on this
     * interface sits over the thing it names - CODE over the code, NAME over
     * the name, MODE and FLASH and COLOUR over their values - and this was
     * the one caption written underneath, which is why the column read as
     * two facts and a loose row of squares rather than three labelled
     * things. */
    text(K_TYPE_CAPTION, fx, cy + 18, "CAMERAS", K_INK_QUIET);
    const int fy4 = cy + 18 + K_TYPE_CAPTION->line_h + 6;
    four_mark(fx, fy4, 14, st, true);
    cy = fy4 + 14;
  }
  /* The card and the power source used to be a line at the foot of this well.
   * The page buttons below took its room; the header carries both readings on
   * every other screen and the finder's bar carries them on SHOOT. */

  /*
   * The previous and next photograph, side by side above the stack. Greyed
   * at the roll's two ends rather than hidden, the way the gallery's page
   * buttons are: a control that disappears moves the other one. Within the
   * page a step opens the neighbour here; at the page's edge it turns the
   * page and opens the near end of the next one (photo_seek_poll()). While
   * that page is read both stay live: they were live a moment ago, and a
   * pair that greys for a few hundred milliseconds reads as a fault.
   */
  const int bh = PH_BTN_H, bx = col_x, bw = PH_BTN_W;
  {
    int ignored;
    const bool has_prev = s_photo_seek != 0 || photo_neighbour(-1, &ignored);
    const bool has_next = s_photo_seek != 0 || photo_neighbour(1, &ignored);
    /* Half the column each, not 52 px squares: the pair is one row of the
     * column, on the same two edges as the three buttons under it. */
    const int nx0 = bx + PH_PN_W + PH_BTN_GAP;
    btn_pager(bx, PH_PN_Y, PH_PN_W, PH_PN_H, false, has_prev, s_pressed == P_IT_PREV, K_GROUND);
    btn_pager(nx0, PH_PN_Y, PH_PN_W, PH_PN_H, true, has_next, s_pressed == P_IT_NEXT, K_GROUND);
  }

  /* The three controls, stacked at the foot of the column: DELETE at the top,
   * furthest from where the thumb rests, SEND TO ROLL in the middle and
   * FAVOURITE at the foot. */

  const int dy = PH_BTN_Y(0);
  const bool dd = s_pressed == P_IT_DELETE;
  /* Deleting a photograph is the one destructive thing a finger can reach on
   * this screen, and it is the only red on it. */
  btn_text(bx, dy, bw, bh, dd ? CTL_DANGER_DOWN : CTL_DANGER, K_GROUND, "DELETE", ICON_N);
  /* Through foc(), not the raw array. P_IT_DELETE is 0 and s_focus[] starts
   * zeroed, so reading it directly put a focus ring on DELETE the first time
   * any photograph was opened, on a body whose only input is a finger. */
  if (foc(SCR_PHOTO, P_IT_DELETE)) focus_inset(bx, dy, bw, bh, K_INK);

  /* The star carries the state and the word carries the action, which is why
   * the label does not change between them: a button reading "UNFAVOURITE" on
   * a photograph that IS one, next to a lit star, says the same thing twice
   * and in two different grammars. The chip fills when it is a favourite, the
   * same way a live segment does on every other screen here. */
  const int fy = PH_BTN_Y(2);
  const bool fd = s_pressed == P_IT_FAV;
  /* Pressed is the launch shade; set is the ink, the way a live segment is. */
  btn_text(bx, fy, bw, bh, fd ? CTL_DOWN : s_photo_fav ? CTL_ON : CTL_REST, K_GROUND, "FAVOURITE",
           ICON_STAR);
  if (foc(SCR_PHOTO, P_IT_FAV)) focus_inset(bx, fy, bw, bh, K_INK);

  /* Live while the body is on a Roll; asleep, in the same shape, when it is
   * not - a control that vanishes teaches nothing. Asleep, it does not take
   * the launch shade under a finger (press_dead()). */
  const int ry = PH_BTN_Y(1);
  const bool on_roll = roll_state_active();
  const bool rd = s_pressed == P_IT_ROLL && on_roll;
  btn_text(bx, ry, bw, bh, rd ? CTL_DOWN : on_roll ? CTL_REST : CTL_DEAD, K_GROUND, "SEND TO ROLL",
           ICON_N);
  if (foc(SCR_PHOTO, P_IT_ROLL)) focus_inset(bx, ry, bw, bh, K_INK);
}

/* ------------------------------------------------------------------ */
/* Roll                                                                */
/* ------------------------------------------------------------------ */

/*
 * Draw a QR centred at `cx`, scaled to the largest whole module pitch that
 * fits `box` pixels, with the 4-module quiet zone the spec requires.
 *
 * The quiet zone is not optional and not decoration: without it a phone
 * cannot find the symbol's edges against the surrounding UI, and the failure
 * looks like a camera whose screen "does not scan" rather than a missing
 * margin. Drawn as an explicit white block for the same reason.
 */
#define QR_QUIET 4

static int draw_qr_centred(const qr_t *qr, int cx, int top, int box) {
  const int total = qr->size + 2 * QR_QUIET;
  const int pitch = box / total;
  if (pitch < 1) return 0; /* no room - the caller shows the code as text */

  const int side = total * pitch;
  const int x0 = cx - side / 2;

  /* Dark modules on a light plate, the polarity every reader expects: the
   * plate (symbol and quiet zone together) is K_INK and the modules are
   * K_GROUND, 17.4:1. It was drawn inverted - light modules on a near-black
   * plate - which some phone readers refuse (#176). */
  fill(x0, top, side, side, K_INK);

  const int m0 = x0 + QR_QUIET * pitch;
  const int n0 = top + QR_QUIET * pitch;
  /* The modules are a 1-bit row-major bitmap, most significant bit first,
   * which is draw_bits()'s format - so the symbol is one command in the
   * display list rather than four hundred fills. Same pixels. */
  draw_bits(qr->modules[0], qr->size, qr->size, QR_ROW_BYTES, m0, n0, pitch, K_GROUND);
  return side;
}

/*
 * Only about Roll. The card statistics the old screen carried moved to
 * Settings > Storage, where they belong.
 *
 * Four states, and the difference between them is what a user needs:
 *
 *   no roll   - nothing to show, and how to get one
 *   active    - the QR a guest scans, plus what is waiting
 *   offline   - the same, but honest that nothing is moving
 *   paused    - something is wrong and retrying will not fix it
 *
 * The old screen said "NOT CONNECTED / This body has no radio fitted", which
 * was wrong on both counts: the radio IS fitted, and a Roll assigned from
 * Studio works over USB with no radio at all.
 */
/*
 * Two columns, because the panel is 800 px wide and landscape.
 *
 * The screen used to put the title, a 225 px QR and four lines of statistics
 * down a 220 px strip in the middle, leaving 290 px of bare face grey on each
 * side. That is not a stylistic complaint: the QR's module pitch IS the
 * feature. A guest scans this from wherever they happen to be standing, and
 * pitch is what decides whether that works across a room or only at arm's
 * length. Given the whole height the symbol goes from 225 px to 360 px a side -
 * a 5 px module becomes an 8 px one - and the numbers that used to be 18 px
 * grey text get the other column at a size that reads from a step back.
 *
 * Left column is the symbol and nothing else. Right column is what a host
 * wants: the roll's name, the code to type when scanning fails, what is on the
 * card, what has left it, and whether anything is moving.
 */
#define RL_M PAGE_M                            /* outer margin */
#define RL_QR_COL_W 400                        /* left column */
#define RL_TOP LIST_TOP_DEFAULT
/* The right column's stack, in px: the title at TITLE's 41 px line, the four
 * facts, and under them the bar and two BODY lines (24 px). */
#define RL_TITLE_H (41 + 2 * GRID)
#define RL_FACTS_H (4 * FACT_PITCH + 2 * GRID)
#define RL_TAIL_H (8 + 2 * GRID + 24 + 8 + 24)
/*
 * The caption under the symbol, and the margin under that.
 *
 * This was 34 - an 8 px gap and an 18 px line, with nothing left for the page
 * margin - which was right for the bitmap face and wrong the moment the type
 * became Inter at 24: the address under the QR ended 13 px past the bottom of
 * the panel. 8 + 24 + PAGE_M is what it actually needs. The safe-area audit
 * in the renderer is what will catch the next drift, since a number written
 * down here cannot see the font.
 */
#define RL_CAP_H (8 + 24 + PAGE_M)
#define RL_QR_BOX (UI_H - RL_TOP - RL_CAP_H)
#define RL_QR_CX (RL_M + RL_QR_COL_W / 2)
#define RL_RX (RL_M + RL_QR_COL_W + 3 * GRID)  /* right column */
#define RL_RW (UI_W - RL_M - RL_RX)
/* The symbol has to clear the panel with its caption under it. Checked rather
 * than trusted: RL_QR_BOX is the only number here that a change to HEAD_H
 * silently invalidates, and the failure mode is a QR running off the bottom. */
_Static_assert(RL_TOP + RL_QR_BOX + RL_CAP_H <= UI_H, "the ROLL QR falls off the bottom");
_Static_assert(RL_RW > 300, "the ROLL right column is too narrow for its numbers");
_Static_assert(RL_TOP + RL_TITLE_H + RL_FACTS_H + RL_TAIL_H <= UI_H - PAGE_M,
               "the ROLL right column runs off the page");


static void draw_roll(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_ROLL);

  roll_state_t roll;
  const bool active = roll_state_get(&roll);

  upload_queue_report_t q;
  upload_queue_status(&q);

  const net_status_t net = *net_status();
  const bool online = net_link_can_upload(&net);

  if (!active) {
    /* No Roll. Say how to get one rather than only that there isn't one - and
     * do not offer a CREATE button, because ROLL_CREATE is an HTTP POST this
     * body cannot make. A control that cannot work is the same defect as a
     * shutter that logs instead of capturing. */
    /* This state's whole job is telling someone how to start a roll, so it
     * gets the panel rather than three lines in the top third. */
    /* The heading and its two lines are one block, centred in the space above
     * the card well rather than pinned under the header - pinned, it left a
     * 150 px hole in the middle of the panel with the well at the foot. */
    /*
     * One block, not three things floating.
     *
     * The heading, its two lines and the card fact were spaced by three
     * separate calculations and left 90 px of nothing above the heading and
     * another 95 between the lines and the well - on a screen that was 71%
     * bare ground, which is the most of any in the product. They are measured
     * as one block now and centred as one, the way every other screen's body
     * is.
     */
    const int wh = 76;
    const int lead = K_TYPE_BODY_L->line_h + 4;
    const int block_h = K_TYPE_TITLE->line_h + 22 + 2 * lead + 28 + wh;
    int hy = body_top(block_h);
    text_mid(K_TYPE_TITLE, UI_W / 2, hy, "NO ACTIVE ROLL", K_INK);
    hy += K_TYPE_TITLE->line_h + 22;

    text_mid(K_TYPE_BODY_L, UI_W / 2, hy, "Make a roll in Studio over USB-C.", K_INK);
    text_mid(K_TYPE_BODY_L, UI_W / 2, hy + lead, "It appears here with a code guests scan.", K_INK);
    const int wy = hy + 2 * lead + 28;

    /* The card line, in a well at the foot, and made to mean something. The
     * count alone answers "how many" but not the question someone on this
     * screen is actually asking, which is what becomes of them. Photos on the
     * card are not stranded for want of a roll - they import over USB-C either
     * way - and saying so is the difference between a number and an answer. */
    /* The index's count, exact and from RAM - gallery_total() is the shown
     * list's length, capped, and 0 before the first walk (gallery.h). */
    const int n = gallery_media_count() < 0 ? 0 : gallery_media_count();
    well(RL_M, wy, UI_W - 2 * RL_M, wh);
    if (n > 0) {
      char line[56];
      count_words(line, sizeof line, n, "PHOTO", "PHOTOS", " ON THE CARD");
      text_mid(K_TYPE_LABEL, UI_W / 2, wy + 12, line, K_INK);
      text_mid(K_TYPE_BODY, UI_W / 2, wy + 44,
               "They import over USB-C, and upload if a roll is assigned later.", K_INK_QUIET);
    } else {
      text_mid(K_TYPE_LABEL, UI_W / 2, wy + 12, "NO PHOTOS ON THE CARD", K_INK);
      text_mid(K_TYPE_BODY, UI_W / 2, wy + 44, "Press the shutter to take one.", K_INK_QUIET);
    }
    return;
  }

  /*
   * The QR. This is the point of the screen: a guest scans the camera and is
   * on the Roll, with no laptop involved.
   *
   * Encoded once per Roll and cached, not once per repaint. Two reasons, and
   * the second is the one that matters: the screen repaints every 90 ms while
   * anything is busy, and qr_encode() puts about 1.4 KB of bitfields and
   * codeword buffers on the caller's stack - which here is the UI task's. Nine
   * mask evaluations of a 57x57 grid on every frame would also be pure waste
   * for a symbol that changes only when the Roll does.
   *
   * The cache is keyed on the URL, so a ROLL_LEAVE followed by a new
   * assignment re-encodes and a repaint never does.
   */
  static qr_t s_qr;
  static char s_qr_url[ROLL_GUEST_URL_LEN];
  static bool s_qr_ok;
  if (strcmp(s_qr_url, roll.guest_url) != 0) {
    snprintf(s_qr_url, sizeof s_qr_url, "%s", roll.guest_url);
    s_qr_ok = roll.guest_url[0] != '\0' && qr_encode(roll.guest_url, &s_qr);
    if (!s_qr_ok) {
      klog("P4", "roll guest url did not encode as a QR (%u chars)",
           (unsigned)strlen(roll.guest_url));
    }
  }

  /* ---- left column: the symbol, at whatever pitch the height allows ---- */
  if (s_qr_ok) {
    /* The QR on its own rounded card, with what it is for under it: the
     * guests see this half from across a table, the owner reads the other.
     * The quiet zone is inside draw_qr_centred's box; the card is outside it. */
    fill(RL_M, RL_TOP, RL_QR_COL_W, UI_H - RL_TOP - PAGE_M, K_GROUND);
    frame(RL_M, RL_TOP, RL_QR_COL_W, UI_H - RL_TOP - PAGE_M, 2, K_INK);
    const int side = draw_qr_centred(&s_qr, RL_QR_CX, RL_TOP + 12, RL_QR_BOX - 40);
    if (side > 0) {
      const char *addr = roll.guest_url;
      if (strncmp(addr, "https://", 8) == 0) addr += 8;
      else if (strncmp(addr, "http://", 7) == 0) addr += 7;
      text_mid(K_TYPE_CAPTION, RL_QR_CX, RL_TOP + 12 + side + 10, "SCAN TO JOIN", K_INK);
      if (text_w(K_TYPE_BODY, addr) <= RL_QR_COL_W - 24) {
        /* The quiet voice measured on the card it sits on, not a fixed grey:
         * K_INK_QUIET on the old row was 4.41:1 (#176). */
        text_mid(K_TYPE_BODY, RL_QR_CX, RL_TOP + 12 + side + 10 + K_TYPE_CAPTION->line_h + 2, addr,
                 dim_ink(K_INK, K_GROUND));
      }
    }
  } else {
    /* The URL did not encode, so the column shows the code itself, big. A
     * guest can still type it, which is worth more than a QR-shaped block no
     * phone reads - and at this size it is legible from where the QR would
     * have been scanned from, which is the point of giving it the column. */
    char code[sizeof roll.slug + 4];
    const ui_font_t *cf = fit_face(code, sizeof code, roll.slug, RL_QR_COL_W - 20);
    const int cy = RL_TOP + RL_QR_BOX / 2 - cf->line_h;
    text_mid(cf, RL_QR_CX, cy, code, K_INK);
    text_mid(K_TYPE_BODY, RL_QR_CX, cy + cf->line_h + 16, "Enter this code to join", K_INK_QUIET);
    text_mid(K_TYPE_BODY, RL_QR_CX, cy + cf->line_h + 38,
             "The join link is too long to encode.", K_INK_QUIET);
  }

  /* ---- right column: the roll, and what is happening to it ----
   *
   * Name, code, one word for the connection, one big number for the card,
   * and then only what is useful right now: nothing waiting reads "All
   * uploaded" and when the last one landed; work in flight reads a count, a
   * bar and "Uploading now"; work waiting with no way to send it reads the
   * count and "Saved safely on camera". No queue internals reach a guest at a
   * party. */
  const int64_t now = esp_timer_get_time() / 1000;
  const bool server_quiet = online && q.server_state == UPLOAD_SERVER_UNREACHABLE;
  const bool can_send = online && !server_quiet && !q.halted;
  /* A Roll joined and no server to send to: every upload parks FAILED, and
   * the screen said "Online" and "All uploaded" over it. Gated on the
   * condition alone, not on `failed`: that count also holds captures retired
   * off any Roll, which park whether or not there is a server. Radio builds
   * only raise it. */
  const bool no_server = conditions_has(COND_ROLL_NO_SERVER);
  const int waiting = q.pending + q.card_pending;

  /*
   * The right column in the grammar every other screen uses: the roll's
   * name as the title, then facts in rows - CODE, STATUS, PHOTOS, UPLOADED -
   * and under them one sentence about what is happening and, while it is
   * happening, a bar. It was a stack of five type sizes with a lamp in the
   * middle, and nothing on it lined up with anything else on the camera.
   */
  const char *title = roll.name[0] != '\0' ? roll.name : roll.slug;
  int y = RL_TOP;
  char fitted_title[sizeof roll.name + sizeof roll.slug];
  const ui_font_t *tf = fit_face(fitted_title, sizeof fitted_title, title, RL_RW);
  text(tf, RL_RX, y, fitted_title, K_INK);
  y += tf->line_h + 2 * GRID;

  /* The lamp: ink when online, red when something stops it, and a quiet
   * ring - nothing lit - when offline. */
  const char *word;
  uint16_t lamp;
  bool lamp_ring = false;
  if (q.halted) {
    word = "Paused";
    lamp = K_FAULT;
  } else if (no_server) {
    word = "No server";
    lamp = K_FAULT;
  } else if (server_quiet) {
    word = "KINO not answering";
    lamp = K_FAULT;
  } else if (online) {
    word = "Online";
    lamp = K_INK;
  } else {
    word = "Offline";
    lamp = K_INK_QUIET;
    lamp_ring = true;
  }
  const int total = gallery_media_count();
  char photos[16], sent[32];
  if (total < 0) snprintf(photos, sizeof photos, "-");
  else snprintf(photos, sizeof photos, "%d", total);
  if (total < 0 || !q.scan_complete) {
    snprintf(sent, sizeof sent, "counting");
  } else {
    /* Parked uploads are on the card and not on the Roll: they are not done. */
    int done = total - waiting - q.uploading - q.failed;
    if (done < 0) done = 0;
    snprintf(sent, sizeof sent, "%d of %d", done, total);
  }

  const int ph = FACT_PITCH;
  fact_row(RL_RX, RL_RW, y, ph, "Code", roll.slug, true, false);
  fact_row(RL_RX, RL_RW, y + ph, ph, "Status", word, true, false);
  /* The lamp, left of the status word: colour beside the word, never instead. */
  {
    const int lw = text_w(K_TYPE_BODY_L, word);
    const int lx = RL_RX + RL_RW - lw - 2 * GRID - 10;
    const int ly = y + ph + (ph - 10) / 2;
    fill(lx, ly, 10, 10, lamp);
    if (lamp_ring) fill(lx + 2, ly + 2, 6, 6, K_FACE);
  }
  fact_row(RL_RX, RL_RW, y + 2 * ph, ph, "Photos", photos, true, false);
  fact_row(RL_RX, RL_RW, y + 3 * ph, ph, "Uploaded", sent, true, true);
  y += 4 * ph + 2 * GRID;

  char l1[48] = "", l2[48] = "";
  bool bar = false;
  int bar_done = 0, bar_total = 0;
  if (q.halted) {
    snprintf(l1, sizeof l1, "%d waiting, saved on the camera.", waiting);
    snprintf(l2, sizeof l2, "Check the roll in Studio.");
  } else if (no_server) {
    /* Ahead of every "All uploaded": with nowhere to send, nothing went. */
    snprintf(l1, sizeof l1, "%d saved on the camera.", waiting + q.uploading + q.failed);
    snprintf(l2, sizeof l2, "Set the Roll server in Studio.");
  } else if (waiting > 0 || q.uploading > 0) {
    if (can_send) {
      bar = true;
      bar_done = q.burst_done;
      bar_total = q.burst_done + waiting + q.uploading;
      snprintf(l1, sizeof l1, "%s, %d to go.", q.uploading > 0 ? "Uploading" : "Starting", waiting + q.uploading);
    } else {
      snprintf(l1, sizeof l1, "%d waiting, saved on the camera.", waiting);
      snprintf(l2, sizeof l2, "%s",
               server_quiet ? "They go when KINO answers." : "They go when Wi-Fi returns.");
    }
  } else if (!q.scan_complete) {
    snprintf(l1, sizeof l1, "Counting the card.");
  } else if (q.last_upload_ms > 0) {
    const int64_t ago_s = (now - q.last_upload_ms) / 1000;
    if (ago_s < 60) snprintf(l1, sizeof l1, "All uploaded, %llds ago.", (long long)ago_s);
    else if (ago_s < 3600) snprintf(l1, sizeof l1, "All uploaded, %lldm ago.", (long long)(ago_s / 60));
    else snprintf(l1, sizeof l1, "All uploaded, %lldh ago.", (long long)(ago_s / 3600));
  } else if (can_send) {
    snprintf(l1, sizeof l1, "All uploaded.");
  } else {
    snprintf(l1, sizeof l1, "Nothing waiting.");
    if (!online) snprintf(l2, sizeof l2, "Uploads resume when Wi-Fi returns.");
  }

  if (bar) {
    const int bh = 8;
    round_rect(RL_RX, y, RL_RW, bh, R_PILL(bh), K_RULE);
    if (bar_total > 0) {
      const int fw = (int)((int64_t)RL_RW * bar_done / bar_total);
      if (fw > bh) round_rect(RL_RX, y, fw, bh, R_PILL(bh), K_INK);
    }
    y += bh + 2 * GRID;
  }
  if (l1[0]) y += text_block(K_TYPE_BODY, RL_RX, y, RL_RW, l1, K_INK) + GRID;
  if (l2[0]) text_block(K_TYPE_BODY, RL_RX, y, RL_RW, l2, K_INK_QUIET);
}


static const char *const SET_ROWS[6] = {"Display", "Sound",   "Connection",
                                        "Storage", "About",   "Status"};
static const screen_t SET_DEST[6] = {SCR_DISPLAY, SCR_SOUND, SCR_CONNECTION,
                                     SCR_STORAGE, SCR_ABOUT, SCR_STATUS};

/* The values the DISPLAY and SOUND bands offer, and the words they are drawn
 * with. One table each: the SETTINGS summary reads a setting with the same
 * words its own screen does, and the press writes the same number the band
 * drew. Durations are in capitals like every other value on a band. */
static const int DIM_S[3] = {15, 30, 60};
static const int SLEEP_S[3] = {60, 120, 300};
static const char *const SECS_15[3] = {"15 S", "30 S", "60 S"};
static const char *const SECS_60[3] = {"1 MIN", "2 MIN", "5 MIN"};
static const int VOL_LEVEL[3] = {3, 6, 9};
static const char *const VOL_NAMES[3] = {"LOW", "MEDIUM", "HIGH"};

static int nearest_idx(int v, const int *opts) {
  int best = 0, bd = 1 << 30;
  for (int i = 0; i < 3; i++) {
    const int d = v > opts[i] ? v - opts[i] : opts[i] - v;
    if (d < bd) { bd = d; best = i; }
  }
  return best;
}

/*
 * Six rows when the camera has something to say, five when it does not.
 *
 * The conditions used to be a panel at the foot of this screen, and the panel
 * had room for two of them - so a camera with four things wrong showed two and
 * the words "and 2 more", and there was nowhere in the product to read the
 * rest. D4_INTERACTION.md called that out before it was built: the conditions
 * are a list, and a list belongs on a screen.
 */
static int settings_rows(void) { return conditions_count() > 0 ? 6 : 5; }

/*
 * Five rows, each carrying what it is set to.
 *
 * They were five bare names with a chevron at the far right - five doors, and
 * the only way to learn the camera's state was to open all of them and come
 * back. A settings list that shows its values is the state of the machine on
 * one screen, which is what someone opens SETTINGS to find out: is the sound
 * on, is it on the network, how much card is left.
 *
 * Every value is read the same way its own screen reads it. Nothing here
 * paraphrases a setting or keeps a second copy of one - a summary that drifts
 * from the screen it summarises is worse than no summary.
 */
static void settings_summary(int i, char *out, size_t cap) {
  out[0] = 0;
  if (i == 5) {
    /* The worst one, by name. A count on its own ("3 conditions") is a number
     * a person has to open the screen to understand; the title of the worst
     * of them is the thing they would have opened it to read. */
    const cond_t *w = conditions_at(0);
    const int n = conditions_count();
    if (w == NULL) return;
    if (n > 1) snprintf(out, cap, "%s, and %d more", w->title, n - 1);
    else snprintf(out, cap, "%s", w->title);
    return;
  }
  switch (i) {
    case 0: /* Display: the sleep timeout, which is the one that changes behaviour */
      snprintf(out, cap, "%s", SECS_60[nearest_idx(config_int("body.sleepS", 120), SLEEP_S)]);
      break;
    case 1: { /* Sound: off when both families are, else the volume it is set to */
      const bool shut = config_bool("body.sounds.save", true);
      const bool ui = config_bool("body.sounds.ui", true);
      if (!shut && !ui) snprintf(out, cap, "OFF");
      else snprintf(out, cap, "%s", VOL_NAMES[nearest_idx(config_int("shoot.volume", 6), VOL_LEVEL)]);
      break;
    }
    case 2: { /* Connection: the network it is actually on */
      const net_status_t net = *net_status();
      if (net.state == NET_IP_READY && net.ssid[0]) snprintf(out, cap, "%s", net.ssid);
      else snprintf(out, cap, "Not connected");
      break;
    }
    case 3: { /* Storage: what is left, in the words the header chip uses */
      const storage_status_t sd = *sd_status();
      card_words(out, cap, &sd);
      break;
    }
    default: snprintf(out, cap, "%s", KINO_FW_VERSION); break;
  }
}

/*
 * What is wrong with the camera, under what it is set to.
 *
 * This is the third of the screen that was empty grey, and conditions are the
 * right thing to put in it: a list of settings is where someone goes to find
 * out about the body, and the body's own state was the one thing they could
 * not find out there. No new screen, because a screen needs a baked title
 * bitmap and the baker is a Playwright job with a hard-coded path on somebody
 * else's desktop - which is its own finding, and why this is in the space the
 * list already had rather than behind a sixth row.
 *
 * When nothing is wrong it says so. A status area that is blank when all is
 * well is indistinguishable from one that is broken.
 */

/* ------------------------------------------------------------------ */
/* Status                                                              */
/* ------------------------------------------------------------------ */

/**
 * Everything the camera has to say about itself, in one list.
 *
 * This was two lines and the words "and 2 more" at the foot of SETTINGS, on a
 * panel that had room for two conditions however many there were - so a body
 * with four things wrong could not be read anywhere in the product. The chip
 * in the header has always carried the true count; this is where the count
 * goes when you touch it.
 *
 * Each condition gets a row in the list grammar, its severity as the tone of
 * its mark rather than of the whole row: a screen of red cards reads as a
 * camera on fire, and three of these six are notes.
 */
/*
 * The one thing a person can DO on STATUS: ask for the cameras to be measured
 * again. Calibration runs once, on the first photograph, and nothing on the
 * camera could ask for it a second time - a lens knocked, a body reassembled,
 * and the offsets stayed. This clears the stored result; the next photograph
 * measures, as the first one did. Drawn at the foot, and only while there is
 * a result to clear and room under the list for the row.
 */
#define STS_IT_RESTART_CAMS 0
#define STS_IT_REMEASURE 1
/* The action rows hang from the bottom: RESTART THE CAMERAS always - half of
 * every support call ends with "turn it off and on", and the camera bank
 * cycle is that for the four lenses - and MEASURE AGAIN above it once there
 * is a measurement to redo. Row k's top edge, or -1 when the list above
 * leaves it no room. */
static int sts_action_y(int rows, int k) {
  const int y = UI_H - PAGE_M - (k + 1) * (ROW_H - ROW_GAP) - k * ROW_GAP;
  return LIST_TOP_DEFAULT + rows * ROW_H <= y - 8 ? y : -1;
}
static int sts_action_count(void) { return config_bool("body.calibration.done", false) ? 2 : 1; }
static int64_t s_cams_restart_us; /* when RESTART THE CAMERAS was pressed; the banner's clock */
#define CAMS_RESTART_BANNER_US ((int64_t)MOTION_CAMS_RESTART_BANNER_MS * 1000)
/* RESTART THE CAMERAS, from the STATUS row or a dead pane's button: one
 * action, no confirm from either. Both start the boot grace and re-arm the
 * finder's settle clock, so back on SHOOT the panes wait out the boot instead
 * of offering the restart again. Inside the grace nothing is cycled: the
 * draw hides the pane's button then, and this is the fence for the row.
 * Nor while a photograph is being taken: the cycle cuts all four nodes in
 * the middle of their transfers. The draw hides the button then too; this
 * catches a press that beat the repaint, and the row. */
static void cams_restart(void) {
  if (fw_update_busy() || maint_active()) {
    /* A bank cycle mid-update cuts a node in the middle of its flash write. */
    toast("Updating. Keep the camera on.");
    return;
  }
  if (capture_in_flight()) {
    toast("Wait for the photo to save");
    return;
  }
  if (cams_starting()) {
    toast("The cameras are starting");
    return;
  }
  power_cam_bank_cycle();
  s_cams_restart_us = s_cams_boot_us = s_shoot_since_us = esp_timer_get_time();
  audio_done();
}
static void draw_status_action(int rows) {
  const int n = sts_action_count();
  for (int k = 0; k < n; k++) {
    const int y = sts_action_y(rows, k);
    if (y < 0) continue;
    const bool restart = k == STS_IT_RESTART_CAMS;
    draw_row_at(LIST_X, LIST_W, y, ROW_H - ROW_GAP, k, false, foc(SCR_STATUS, k), s_pressed == k,
                true, restart ? "Restart the cameras" : "Measure cameras again",
                restart ? "Switches the four lenses off and on" : "The next photograph measures them",
                true);
  }
}

static void draw_status(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_STATUS);

  const int n = conditions_count();
  if (n == 0) {
    /* The screen is reachable from the header chip's own count, so it can be
     * opened at the moment the last condition clears. */
    s_list_top = LIST_TOP_DEFAULT;
    text_mid(K_TYPE_TITLE, UI_W / 2, UI_H / 2 - K_TYPE_TITLE->line_h, "NOTHING TO REPORT", K_INK);
    text_mid(K_TYPE_BODY, UI_W / 2, UI_H / 2 + 8, "The camera has no complaints.", K_INK_QUIET);
    draw_status_action(0);
    return;
  }

  const int rows = n < 6 ? n : 6;
  /*
   * From the header, like every other list. Lists used to be centred when
   * they did not fill the page (body_top), which put the first row of POWER
   * and STATUS a third of the way down and the first row of SETTINGS at the
   * top - the same control in a different place on every screen, which is
   * the one thing a thumb cannot learn. A list hangs from the header now,
   * and the room under a short one is room.
   */
  s_list_top = LIST_TOP_DEFAULT;

  for (int i = 0; i < rows; i++) {
    const cond_t *c = conditions_at(i);
    const int y = LIST_Y + i * ROW_H;
    const int h = ROW_H - ROW_GAP;
    round_rect(LIST_X, y, LIST_W, h, UI_R, K_ROW);

    /* The severity twice, in one colour: a bar down the row's edge, which
     * reads across the room, and the word at the right, which reads up
     * close. An alert is not a destination, so no chevron. */
    fill(LIST_X, y + 10, 4, h - 20, sev_ink(c->sev));
    text_right(K_TYPE_CAPTION, LIST_X + LIST_W - INSET_TEXT, y + 12, sev_word(c->sev), sev_ink(c->sev));
    if (c->id == COND_CAMERA_DOWN) {
      /* Which ones: the four cells the SHOOT bar uses, left to right as the
       * lenses are on the body. */
      fm_cell_t st[4];
      for (int k = 0; k < 4; k++) st[k] = (c->mask & (1u << k)) ? FM_LOST : FM_ON;
      const int cell = 12;
      const int mw = 4 * cell + 3 * FM_GAP;
      four_mark(LIST_X + LIST_W - INSET_TEXT - text_w(K_TYPE_CAPTION, sev_word(c->sev)) - 2 * GRID - mw, y + 12, cell,
                st, false);
    }

    char name[48];
    snprintf(name, sizeof name, "%s", c->title);
    upcase(name);
    const int tx = LIST_X + INSET_TEXT;
    text(K_TYPE_LABEL, tx, y + 6, name, K_INK);
    /* What to do about it, which is the only reason to list a condition at
     * all - a fault a person can do nothing about is a log line. */
    char det[64];
    text_fit(det, sizeof det, K_TYPE_BODY, c->detail, LIST_W - 2 * INSET_TEXT - 70);
    text(K_TYPE_BODY, tx, y + 6 + K_TYPE_LABEL->line_h - 4, det, dim_ink(K_INK, K_ROW));
  }
  draw_status_action(rows);
}

static void draw_settings(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_SETTINGS);
  const int rows = settings_rows();
  s_list_top = LIST_TOP_DEFAULT;
  draw_list_frame();
  for (int i = 0; i < rows; i++) {
    char v[40];
    settings_summary(i, v, sizeof v);
    draw_row(i, foc(SCR_SETTINGS, i), s_pressed == i, true, SET_ROWS[i],
             v[0] ? v : NULL, true);
  }
}

/* --- Display ------------------------------------------------------ */

/*
 * Four bands, one table.
 *
 * The screen carried two and wrote its geometry and its item arithmetic out
 * twice - once in the draw, once in the hit test, with the band boundaries as
 * bare 3s and 6s in both. Adding two more rows that way is four more places to
 * get an index wrong, so the rows are a table and the draw and the hit test
 * both walk it. A row moved here moves in both.
 *
 * The item indices are the row bases plus the segment: 0..2 DIM, 3..5 SLEEP,
 * 6..10 AFTER SHOT, 11..13 CAM IDLE. DSP_IT_COUNT is what item_count() returns
 * and what the focus clamp in ui_task bounds against.
 */
#define DSP_ROWS 4
#define DSP_IT_DIM 0
#define DSP_IT_SLEEP 3
#define DSP_IT_SHOT 6
#define DSP_IT_IDLE 11
#define DSP_IT_COUNT 14

/* Label, band, and the pitch between rows. The brightness note sits under the
 * fourth band, so all five have to fit BODY_Y..UI_H with room to read. */
#define DSP_Y0 (BODY_Y + 10)
/* 44, the floor a thumb needs and what every other control here measures;
 * the pitch grew by the same four pixels so the group boxes still clear
 * each other. Four bands and the brightness note's box end at 463 of 480,
 * inside the 16 px page margin. */
#define DSP_PITCH 82
#define DSP_BAND_H 52 /* 6.1 mm on this glass; 44 was 5.2 */
#define DSP_X (PAGE_M + INSET_TEXT)
#define DSP_W (UI_W - 2 * DSP_X)
#define DSP_LABEL_Y(r) (DSP_Y0 + (r) * DSP_PITCH)
#define DSP_BAND_Y(r) (DSP_LABEL_Y(r) + 22)
/* The group box round each band: INSET_TEXT wider than the control on each
 * side, so the band sits on its legend's left edge; it starts on the legend's
 * line, with 6 px of air under the buttons. */
#define DSP_BOX_X (DSP_X - INSET_TEXT)
#define DSP_BOX_W (DSP_W + 2 * INSET_TEXT)
#define DSP_BOX_H (22 + DSP_BAND_H + 6)
/* The brightness note's box, one grid step under the fourth band's box: its
 * legend line, one BODY line (24 px), the box's foot. The assert and the draw
 * both use this height, so the assert checks what is drawn. */
#define DSP_NOTE_H (22 + 24 + 10)
#define DSP_NOTE_Y (DSP_LABEL_Y(DSP_ROWS - 1) + DSP_BOX_H + GRID)

_Static_assert(DSP_BOX_H < DSP_PITCH, "the DISPLAY group boxes overlap each other");
_Static_assert(DSP_NOTE_Y + DSP_NOTE_H <= UI_H - PAGE_M, "the DISPLAY note runs off the page");

/* DIM_S, SLEEP_S and their names sit with SET_ROWS, where the SETTINGS
 * summary reads them too. */

/* shoot.displayAfterShotS, including the -1 that means HOLD - the result
 * screen stays until it is acknowledged. Written as the contract's own values
 * so the row and the setting cannot drift apart. */
static const int SHOT_S[5] = {0, 1, 2, 3, -1};
static const char *const SHOT_NAMES[5] = {"OFF", "1 S", "2 S", "3 S", "HOLD"};

/* body.camIdleTimeoutS: how long before the camera bank is powered down.
 * 0 is NEVER, which is the contract's own encoding, not a sentinel invented
 * here - so NEVER is a value like the other two and not a missing setting. */
static const int IDLE_S[3] = {60, 300, 0};
static const char *const IDLE_NAMES[3] = {"1 MIN", "5 MIN", "NEVER"};

static const struct {
  const char *label;
  const char *const *names;
  const int *values;
  int count;
  int base;
} DSP_ROW[DSP_ROWS] = {
    {"DIM AFTER", SECS_15, DIM_S, 3, DSP_IT_DIM},
    {"SLEEP AFTER", SECS_60, SLEEP_S, 3, DSP_IT_SLEEP},
    {"AFTER SHOT", SHOT_NAMES, SHOT_S, 5, DSP_IT_SHOT},
    {"CAM IDLE", IDLE_NAMES, IDLE_S, 3, DSP_IT_IDLE},
};

/* Exact match, not nearest.
 *
 * nearest_idx() is right for a duration: 45 s stored by a host is honestly
 * shown as the 60 s segment. It is wrong for these two, where the values are
 * not a scale - -1 is further from 3 than 0 is, arithmetically, and 0 means
 * NEVER rather than "the shortest timeout". A value the row does not carry
 * lights nothing, which is what an unrecognised setting should look like. */
static int exact_idx(int v, const int *opts, int count) {
  for (int i = 0; i < count; i++)
    if (opts[i] == v) return i;
  return -1;
}

static int dsp_selected(int row) {
  switch (row) {
    case 0: return nearest_idx(config_int("body.autoDimS", 30), DIM_S);
    case 1: return nearest_idx(config_int("body.sleepS", 120), SLEEP_S);
    case 2: return exact_idx(config_int("shoot.displayAfterShotS", 2), SHOT_S, 5);
    default: return exact_idx(config_int("body.camIdleTimeoutS", 300), IDLE_S, 3);
  }
}

static void draw_display(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_DISPLAY);

  const int f0 = s_focus_shown ? s_focus[SCR_DISPLAY] : -1;
  for (int r = 0; r < DSP_ROWS; r++) {
    /* Four bands that used to sit under four bare words. The frame is what
     * says which band each word names; the words are unchanged. */
    group_box(DSP_BOX_X, DSP_LABEL_Y(r), DSP_BOX_W, DSP_BOX_H, DSP_ROW[r].label, K_INK, NULL);
    draw_segments(DSP_X, DSP_BAND_Y(r), DSP_W, DSP_BAND_H, DSP_ROW[r].names, DSP_ROW[r].count,
                  dsp_selected(r), band_rel(s_pressed, DSP_ROW[r].base, DSP_ROW[r].count),
                  band_rel(f0, DSP_ROW[r].base, DSP_ROW[r].count));
  }

  /* The backlight is a plain GPIO, on or off. A brightness control here would
   * be a slider that moves and changes nothing, so it is greyed-out text on
   * the dialog face - which is exactly how 1998 said "this does not apply".
   * GET_CAPABILITIES says the same thing to Studio as brightnessControl.
   *
   * In a group box like the four live rows, because it is the fifth setting on
   * this screen and not a footnote about the other four. An empty box with one
   * grey sentence in it is also the clearest possible statement that there is
   * nothing here to press. */
  const int ny = DSP_NOTE_Y;
  /* One line, inside the safe area: what the backlight cannot do, and the
   * two things about it a person has to know. */
  group_box(DSP_BOX_X, ny, DSP_BOX_W, DSP_NOTE_H, "BRIGHTNESS AND POWER",
            K_INK_QUIET, NULL);
  text(K_TYPE_BODY, DSP_X, ny + 22,
       "On or off, not dimmable. Tap the screen to wake. Hold the slide to switch off.",
       K_INK_QUIET);
}

/* --- Sound -------------------------------------------------------- */

/* The five sounds audio.c synthesises, then whatever clips are on the card.
 * The ids are the wire values of shoot.shutterSound; the names are what the
 * row shows. The two lists are separate because a built-in cannot be deleted
 * and a clip cannot be compiled in. */
static const char *const SND_BUILTIN_ID[5] = {"click", "cheap-digi", "tiny-beep", "mechanical",
                                              "silent"};
static const char *const SND_BUILTIN_NAME[5] = {"CLICK", "CHEAP DIGI", "TINY BEEP", "MECHANICAL",
                                                "SILENT"};
#define SND_BUILTINS 5

static int snd_count(void) { return SND_BUILTINS + kdp_sounds_count(); }

/**
 * Clip `index` in the picker's flat order: the five built-ins, then the card's.
 *
 * `id` and `name` may each be NULL, which is what kdp_recipes_name() has always
 * documented and this did not honour - it passed both straight to snprintf and
 * then called upcase() on `name` unconditionally. A caller wanting only the id
 * segfaulted on the first CUSTOM clip, and there was no such caller until
 * snd_position() below, which is how the preview found it: the harness renders
 * with two fake card clips, so the crash was immediate and total rather than
 * latent on a card nobody had.
 */
static bool snd_at(int index, char *id, size_t id_cap, char *name, size_t name_cap) {
  if (id != NULL && id_cap > 0) id[0] = '\0';
  if (name != NULL && name_cap > 0) name[0] = '\0';
  if (index < 0) return false;
  if (index < SND_BUILTINS) {
    if (id != NULL && id_cap > 0) snprintf(id, id_cap, "%s", SND_BUILTIN_ID[index]);
    if (name != NULL && name_cap > 0) snprintf(name, name_cap, "%s", SND_BUILTIN_NAME[index]);
    return true;
  }
  if (!kdp_sounds_info(index - SND_BUILTINS, id, id_cap, name, name_cap)) return false;
  if (name != NULL && name_cap > 0) upcase(name);
  return true;
}

static void snd_display(char *out, size_t cap) {
  char cur[KDP_SOUND_ID_MAX];
  config_str_copy("shoot.shutterSound", cur, sizeof cur);
  for (int i = 0, n = snd_count(); i < n; i++) {
    char id[KDP_SOUND_ID_MAX], name[KDP_SOUND_NAME_MAX];
    if (snd_at(i, id, sizeof id, name, sizeof name) && strcmp(id, cur) == 0) {
      snprintf(out, cap, "%s", name);
      return;
    }
  }
  /* A clip named in the config that is no longer on the card. Its id, for the
   * same reason the LOOK picker shows an unknown look's id. */
  snprintf(out, cap, "%s", cur[0] ? cur : SND_BUILTIN_NAME[0]);
  upcase(out);
}

/**
 * Where the selected clip sits in the list, as "3 / 7". Empty when the config
 * names a clip the camera does not have, for the same reason look_position()
 * is: a position in a list you are not in is a number that means nothing.
 *
 * The same treatment as the LOOK picker, because it is the same control with
 * the same complaint - cycling one at a time with no idea how long the list is.
 */
static void snd_position(char *out, size_t cap) {
  out[0] = '\0';
  char cur[KDP_SOUND_ID_MAX];
  config_str_copy("shoot.shutterSound", cur, sizeof cur);
  for (int i = 0, n = snd_count(); i < n; i++) {
    char id[KDP_SOUND_ID_MAX];
    if (snd_at(i, id, sizeof id, NULL, 0) && strcmp(id, cur) == 0) {
      snprintf(out, cap, "%d / %d", i + 1, n);
      return;
    }
  }
}

static void snd_step(int delta) {
  const int n = snd_count();
  char cur[KDP_SOUND_ID_MAX];
  config_str_copy("shoot.shutterSound", cur, sizeof cur);

  int at = -1;
  for (int i = 0; i < n; i++) {
    char id[KDP_SOUND_ID_MAX], name[KDP_SOUND_NAME_MAX];
    if (snd_at(i, id, sizeof id, name, sizeof name) && strcmp(id, cur) == 0) {
      at = i;
      break;
    }
  }
  const int next = at < 0 ? (delta > 0 ? 0 : n - 1) : (((at + delta) % n) + n) % n;

  char id[KDP_SOUND_ID_MAX], name[KDP_SOUND_NAME_MAX];
  if (!snd_at(next, id, sizeof id, name, sizeof name)) return;
  cfg_set_str("shoot.shutterSound", id);
  /* Played, not described. Choosing a shutter sound off a list of names is
   * choosing blind, and this is the one control on the camera whose whole
   * subject is what it sounds like. */
  audio_shutter();
  toast(name);
}

/* Item ranges: the shutter-sound picker 0..1, the two toggles 2 and 3,
 * volume 4..6. */
#define SN_IT_PREV 0
#define SN_IT_NEXT 1
#define SN_IT_SHUTTER 2
#define SN_IT_BUTTON 3
#define SN_IT_VOL 4
#define SN_IT_COUNT 7

/* The picker's two buttons, at the right-hand end of the row. 44, not 36:
 * they were the last two controls on the interface under the thumb floor,
 * and the 58 px row has room for them. */
#define SN_BTN BTN_SQ /* 6.1 mm on this glass, the most a 58 px row holds */
#define SN_VOL_H 52 /* the volume band, at the same floor as DISPLAY's */

/* The picker's two buttons and the value beside them, right-aligned in the
 * row the same way a toggle is. */
static int sn_next_x(void) { return LIST_X + LIST_W - 14 - SN_BTN; }
static int sn_prev_x(void) { return sn_next_x() - 6 - SN_BTN; }
static int sn_btn_y(void) { return LIST_Y + (ROW_H - ROW_GAP - SN_BTN) / 2; }
/* The VOLUME band. The group box starts at sn_vol_y(), the three segments sit
 * 24 px into it, and the draw and the hit test both read them from here - the
 * convention the picker buttons above already keep, and the one this band
 * skipped. */
#define SN_VOL_X (LIST_X + INSET_TEXT) /* on the VOLUME legend's edge, as DISPLAY's bands are */
#define SN_VOL_W (LIST_W - 2 * INSET_TEXT)
static int sn_vol_y(void) { return LIST_Y + 3 * ROW_H + 26; }
static int sn_vol_band_y(void) { return sn_vol_y() + 24; }
static int sn_vol_seg_w(void) { return SN_VOL_W / 3; }
static int sn_vol_seg_x(int i) { return SN_VOL_X + i * sn_vol_seg_w(); }

static void draw_sound(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_SOUND);
  /* Three rows, the volume group below them, and two lines of note. */
  s_list_top = LIST_TOP_DEFAULT;

  const bool shut = config_bool("body.sounds.save", true);
  const bool ui = config_bool("body.sounds.ui", true);

  draw_list_frame();

  /* Which sound the shutter makes, above the two rows that decide whether a
   * sound is made at all. Those two used to be titled "Shutter sound" and
   * "Button sound", which now collides with the picker - they are renamed to
   * what they actually do, which is switch a sound on and off. */
  /*
   * The clip is the row's VALUE, not a second thing laid over the row.
   *
   * The two picker buttons used to sit at the row's vertical centre with the
   * clip name right-aligned beside them, which worked while a row was one
   * line with nothing in the middle of it. A row is two lines now - a name
   * and what it is set to - so the buttons were drawn straight through the
   * word SHUTTER SOUND. The row already has a place for the clip; it goes
   * there, and the buttons take the right-hand end that the chevron would
   * have had.
   */
  char clip[KDP_SOUND_NAME_MAX + 32];
  {
    char name[KDP_SOUND_NAME_MAX];
    snd_display(name, sizeof name);
    char pos[24];
    snd_position(pos, sizeof pos);
    if (pos[0] != '\0') snprintf(clip, sizeof clip, "%s   %s", name, pos);
    else snprintf(clip, sizeof clip, "%s", name);
  }
  draw_row(0, false, false, true, "Shutter sound", clip, false);
  {
    const int by = sn_btn_y(), nx = sn_next_x(), px = sn_prev_x();
    const bool pd = s_pressed == SN_IT_PREV, nd = s_pressed == SN_IT_NEXT;
    picker_pair(px, nx, by, UI_R - 2, K_ROW, true, pd, nd);
    if (foc(SCR_SOUND, SN_IT_PREV)) focus_inset(px, by, SN_BTN, SN_BTN, K_INK);
    if (foc(SCR_SOUND, SN_IT_NEXT)) focus_inset(nx, by, SN_BTN, SN_BTN, K_INK);
  }

  draw_row(1, foc(SCR_SOUND, SN_IT_SHUTTER), s_pressed == SN_IT_SHUTTER, true,
           "Play shutter sound", NULL, false);
  draw_toggle(LIST_X + LIST_W - INSET_TEXT - 52, LIST_Y + ROW_H + (ROW_H - ROW_GAP - 28) / 2, shut, false,
              s_pressed == SN_IT_SHUTTER ? K_PRESS : K_ROW);
  draw_row(2, foc(SCR_SOUND, SN_IT_BUTTON), s_pressed == SN_IT_BUTTON, true,
           "Play button sound", NULL, false);
  draw_toggle(LIST_X + LIST_W - INSET_TEXT - 52, LIST_Y + 2 * ROW_H + (ROW_H - ROW_GAP - 28) / 2, ui, false,
              s_pressed == SN_IT_BUTTON ? K_PRESS : K_ROW);

  const int y = sn_vol_y();
  /* The one control on this screen that sat outside the list well, under a
   * bare word. Same treatment as every other band on the camera, and the box
   * reaches to the window margin the list well uses rather than to the band
   * the band happens to be drawn at. */
  group_box(LIST_X, y, LIST_W, 24 + SN_VOL_H + 6, "VOLUME", K_INK, NULL);
  draw_segments(SN_VOL_X, sn_vol_band_y(), SN_VOL_W, SN_VOL_H, VOL_NAMES, 3,
                nearest_idx(config_int("shoot.volume", 6), VOL_LEVEL), band_rel(s_pressed, SN_IT_VOL, 3),
                band_rel(s_focus_shown ? s_focus[SCR_SOUND] : -1, SN_IT_VOL, 3));

  /*
   * The 155 px below the volume band.
   *
   * Two things the screen had no way to say. First, where the list the picker
   * cycles comes from: five built-ins are compiled in and the rest are on the
   * card, so a picker that gains three entries after a card swap is explained
   * rather than mysterious, and a picker with none of them says the card is
   * why. Second, and more important, whether the audio hardware came up at
   * all - this screen offered a volume band and two toggles without ever
   * consulting audio_ready(), so on a body whose I2S did not start it was three
   * live-looking controls over silence.
   *
   * Below the volume band on purpose: the band is hit-tested at
   * sn_vol_band_y() for SN_VOL_H, so everything here is clear of the only
   * touch targets on the lower half of the screen.
   */
  const int ny = y + 24 + SN_VOL_H + 30;
  char line[72];

  if (!audio_ready()) {
    /* Named as hardware, not as a setting. "Muted" would read as something a
     * user did and can undo from this screen, and it is not. */
    text(K_TYPE_BODY_L, PAGE_M, ny, "No audio output on this body", K_INK);
    text(K_TYPE_BODY, PAGE_M, ny + 30,
         "The settings above are stored, and nothing plays until the amplifier starts.",
         K_INK_QUIET);
    return;
  }

  const int custom = kdp_sounds_count();
  if (custom > 0) {
    snprintf(line, sizeof line, "%d built-in sounds, and %d clip%s from the card.", SND_BUILTINS,
             custom, custom == 1 ? "" : "s");
  } else {
    snprintf(line, sizeof line, "%d built-in sounds. No clips on the card.", SND_BUILTINS);
  }
  /* On the page rule. The notes on this screen, CONNECTION and STORAGE sat
   * at a literal 24 while every card starts at PAGE_M, which put a second
   * left edge 8 px inside the first down the whole lower half of the panel. */
  text(K_TYPE_BODY, PAGE_M, ny, line, K_INK_QUIET);
  text(K_TYPE_BODY, PAGE_M, ny + 20, "Upload your own in Studio over USB-C.", K_INK_QUIET);
}

/* --- Connection --------------------------------------------------- */

/*
 * The radio's real state, not "Not fitted".
 *
 * "Not fitted" was wrong twice over: the ESP32-C6 IS on the Guition module,
 * and what is missing is the P4's route to it, which is a wiring question
 * rather than an absent part. A user reading "Not fitted" goes looking for a
 * component to add. So the screen reports the two facts separately - the chip
 * is there, and the firmware cannot reach it - the same way the capabilities
 * split `flashControl` from `flashHardware`.
 *
 * Every value comes from net_link, so this screen becomes correct on its own
 * once the transport lands. Nothing here is hard-coded to the V1 state.
 */
#define CN_IT_TZ_MINUS 0
#define CN_IT_TZ_PLUS 1
#define CN_IT_COUNT 2
/*
 * The stack, computed from the top: six facts at 42 px, a 16 px gap, the
 * TIME ZONE band with its two 52 px buttons, 8 px, and the one-line note.
 * The facts are 42 px, under the 52 px floor, because a fact is not a
 * target; the two buttons are, and they are 64 x 52. A row added above
 * moves everything below it and the assert says when the note no longer
 * fits the page.
 */
#define CN_FACTS 6
/* The one fact table not at FACT_PITCH (UI-14). Six rows at 46 fit today;
 * with the MAO row ODD-17 adds above them they do not, and a pitch that
 * changes when a row arrives is two layouts. Facts are not targets. */
#define CN_PITCH 42
#define CN_TZ_Y (LIST_TOP_DEFAULT + CN_FACTS * CN_PITCH + 2 * GRID)
#define CN_TZ_H 52
#define CN_TZ_BTN 64
#define CN_NOTE_Y (CN_TZ_Y + CN_TZ_H + GRID)
#define CN_NOTE_H 24 /* K_TYPE_BODY's line; the renderer's safe-area audit checks the drawn box */
_Static_assert(CN_NOTE_Y + CN_NOTE_H <= UI_H - PAGE_M, "the CONNECTION note runs off the page");

/*
 * How many networks are saved, as wifi_saved_refresh() last read it. The count
 * is NVS reads, and NVS waits behind any other task's NVS write: not in a draw
 * (#248). Read when CONNECTION is opened and on the conditions' two-second
 * clock, so a network Studio saves shows within two seconds. PSRAM.
 */
static EXT_RAM_BSS_ATTR unsigned s_wifi_saved;
static void wifi_saved_refresh(void) {
  assert(!s_in_render && "NVS read inside a draw");
  s_wifi_saved = (unsigned)wifi_creds_count();
}

static void draw_connection(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_CONNECTION);
  /* Six facts, the zone band and the line under them, from the header. */
  s_list_top = LIST_TOP_DEFAULT;

  const net_status_t net = *net_status();

  /* Radio: is the part there at all. */
  const char *radio = net.radio_fitted ? "ESP32-C6" : "None";

  /* Link: can this firmware reach it. The distinction the old screen lost. */
  const char *link;
  switch (net.state) {
    case NET_C6_NOT_ROUTED: link = "Not routed"; break;
    case NET_C6_ABSENT: link = "No response"; break;
    case NET_C6_BOOTING: link = "Starting"; break;
    case NET_C6_LINK_READY: link = "Ready"; break;
    case NET_ERROR: link = "Error"; break;
    default: link = "Ready"; break; /* anything past LINK_READY implies it */
  }

  /* Wi-Fi: the SSID and signal when there is one, and otherwise a state a
   * user can act on. Association without an address says "Getting address"
   * rather than "Connected" - claiming connected there is how a camera
   * insists it is online while nothing resolves. */
  char wifi[64];
  switch (net.state) {
    case NET_IP_READY:
      /* The channel goes on this row rather than getting one of its own: it is
       * a property of the association, and net_status_t has carried it since
       * the transport work without anything ever drawing it. */
      snprintf(wifi, sizeof wifi, "%s  ch %d  %d dBm", net.ssid, net.channel, net.rssi);
      break;
    case NET_WIFI_ASSOCIATED:
    case NET_IP_WAIT:
      snprintf(wifi, sizeof wifi, "Getting address");
      break;
    case NET_WIFI_CONNECTING:
      snprintf(wifi, sizeof wifi, "Connecting");
      break;
    case NET_WIFI_SCANNING:
      snprintf(wifi, sizeof wifi, "Scanning");
      break;
    case NET_WIFI_IDLE:
      snprintf(wifi, sizeof wifi, "Disconnected");
      break;
    default:
      /* No radio route: the honest word is unavailable, not disconnected.
       * "Disconnected" implies a connection is available to make. */
      snprintf(wifi, sizeof wifi, "Unavailable");
      break;
  }

  char saved[16];
  snprintf(saved, sizeof saved, "%u", s_wifi_saved);

  /*
   * Six readings at a 42 px pitch.
   *
   * The address in particular is the first thing anyone asks at a bench,
   * and "Online" without one is the state this firmware is careful
   * everywhere else NOT to claim. The coprocessor's firmware version had a
   * row and it read "-" on every body: no version exchange happens on this
   * one, so the row said nothing and is gone.
   *
   * The tighter pitch is legitimate HERE: a fact is not a target. The two
   * TIME ZONE buttons under the facts are, and they are 52 px tall.
   */
  const char *addr = net.ip[0] != '\0' ? net.ip : "-";
  const struct {
    const char *title;
    const char *value;
    bool enabled;
  } ROWS[] = {
      {"Radio", radio, net.radio_fitted},
      {"Link", link, net.radio_routed},
      {"Wi-Fi", wifi, net.radio_routed},
      {"Address", addr, net.ip[0] != '\0'},
      {"Saved networks", saved, true},
      /* KDP traffic in the last 5 s, so the row names the talker, not the
       * port: a charger on the same socket is not "Connected". */
      {"Studio", usb_attached() ? "Connected" : "Not connected", true},
  };
  _Static_assert(sizeof ROWS / sizeof ROWS[0] == CN_FACTS, "CN_FACTS counts the rows drawn");
  const int n = CN_FACTS;
  const int pitch = CN_PITCH;

  fill(0, BODY_Y, UI_W, UI_H - BODY_Y, K_FACE);
  for (int i = 0; i < n; i++) {
    fact_row(LIST_X, LIST_W, LIST_Y + i * pitch, pitch, ROWS[i].title, ROWS[i].value,
             ROWS[i].enabled, i == n - 1);
  }

  /* One line, and it has to say which of the two things is wrong. There is no
   * on-screen keyboard on purpose: a passphrase entered on a 480x800 panel
   * with no physical keys is worse than the USB path, and building a bad one
   * to claim independence from Studio would be the wrong trade. */
  /* One line under the zone band. */
  const int y = CN_NOTE_Y;
  if (!net.radio_fitted) {
    text(K_TYPE_BODY, PAGE_M, y, "No radio on this body. Photos leave over USB-C.", K_INK_QUIET);
  } else if (!net.radio_routed) {
    text(K_TYPE_BODY, PAGE_M, y, "Radio fitted, no route to it yet. Photos leave over USB-C.", K_INK_QUIET);
  } else if (net.state != NET_IP_READY) {
    text(K_TYPE_BODY, PAGE_M, y, "Set up Wi-Fi in Studio over USB-C.", K_INK_QUIET);
  } else {
    text(K_TYPE_BODY, PAGE_M, y, "Captures upload to the active roll.", K_INK_QUIET);
  }

  /* The zone the clock prints with. SNTP gives UTC and nothing else, and a
   * body that never met Studio dated every photograph an ocean away; two
   * buttons in half-hour steps is the whole of what a person needs. */
  {
    const int off = clock_offset_min();
    char zone[32];
    snprintf(zone, sizeof zone, "TIME ZONE   UTC%c%02d:%02d", off < 0 ? '-' : '+', abs(off) / 60,
             abs(off) % 60);
    round_rect(LIST_X, CN_TZ_Y, CN_TZ_BTN, CN_TZ_H, UI_R,
               s_pressed == CN_IT_TZ_MINUS ? K_OFF : K_ROW);
    text_mid(K_TYPE_BODY_L, LIST_X + CN_TZ_BTN / 2, CN_TZ_Y + (CN_TZ_H - K_TYPE_BODY_L->line_h) / 2, "-",
             K_INK);
    round_rect(LIST_X + LIST_W - CN_TZ_BTN, CN_TZ_Y, CN_TZ_BTN, CN_TZ_H, UI_R,
               s_pressed == CN_IT_TZ_PLUS ? K_OFF : K_ROW);
    text_mid(K_TYPE_BODY_L, LIST_X + LIST_W - CN_TZ_BTN / 2, CN_TZ_Y + (CN_TZ_H - K_TYPE_BODY_L->line_h) / 2,
             "+", K_INK);
    text_mid(K_TYPE_CAPTION, UI_W / 2, CN_TZ_Y + (CN_TZ_H - K_TYPE_CAPTION->line_h) / 2, zone,
             clock_offset_known() ? K_INK : K_INK_QUIET);
  }
}

/* --- Storage ------------------------------------------------------ */

/* The two live rows on the storage screen, in the order they are drawn. DELETE
 * ALL PHOTOS is above FORMAT CARD because it is the one someone actually
 * wants: it clears the pictures and leaves the sounds, the looks, the config
 * and the upload queue alone, where FORMAT takes everything. */
#define ST_IT_DELETE_ALL 0
#define ST_IT_FORMAT 1
#define ST_IT_COUNT 2

/*
 * Three facts, the gauge with its two readings under them, then the two rows
 * that act. The facts and the gauge are one group - what the card is and how
 * full it is - and the actions are another; the gauge used to sit under the
 * action rows, 150 px from the numbers it illustrated.
 */
#define ST_FACT_H FACT_PITCH
#define ST_GAUGE_H 18     /* the capacity bar */
#define ST_READ_GAP GRID  /* gauge to its two readings */
#define ST_READ_H 24      /* K_TYPE_BODY's line, which _Static_assert cannot read */
#define ST_GAUGE_Y_AT(top) ((top) + 3 * ST_FACT_H + 2 * GRID)
#define ST_ACT_Y_AT(top, i) \
  (ST_GAUGE_Y_AT(top) + ST_GAUGE_H + ST_READ_GAP + ST_READ_H + 3 * GRID + (i) * ROW_H)
#define ST_GAUGE_Y ST_GAUGE_Y_AT(LIST_Y)
/* The action rows, from the readings' baseline down. Draw and hit test both
 * read this. */
#define ST_ACT_Y(i) ST_ACT_Y_AT(LIST_Y, i)
_Static_assert(ST_ACT_Y_AT(LIST_TOP_DEFAULT, ST_IT_COUNT - 1) + ROW_H - ROW_GAP <= UI_H - PAGE_M,
               "the STORAGE action rows run off the page");

static void draw_storage(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_STORAGE);
  /*
   * Five rows, then the gauge and its two readings.
   *
   * The three gaps and the gauge height are named because their sum is the
   * only thing keeping the last line off the bottom of the panel, and for a
   * while it was not keeping it off: 320 of rows plus 28 + 26 + 8 + 24 is
   * 406 px of content in a 401 px body, so body_top() gave up on centring,
   * pinned the list to the top, and the two readings ended 1 px past the
   * bottom edge with their descenders in the bezel. Nobody saw it on a
   * screenshot - a clipped descender looks like a font - and the renderer's
   * safe-area audit is what found it.
   *
   * The 5 px came off the gauge and the gaps rather than off the margin: the
   * bar is a capacity ratio, and 18 px reads that as well as 26 did while
   * sitting closer to the rhythm of the rows above it.
   */
  /* This list fills the body, so body_top() always pinned it here anyway; the
   * renderer's safe-area audit is what guards the last line. */
  s_list_top = LIST_TOP_DEFAULT;

  const storage_status_t sd = *sd_status();
  char freeb[24], capb[24], cnt[16];
  human_bytes(freeb, sizeof freeb, sd.free_bytes);
  human_bytes(capb, sizeof capb, sd.capacity_bytes);
  /*
   * The card's own count, not the gallery screen's.
   *
   * gallery_total() is how many captures the gallery LIST holds, capped at
   * MAX_SCAN (240) and zero until the first walk has published. On a card of
   * hundreds it under-reports, and before the walk it reads 0 - which is what
   * put "0" on this row over a card holding a thousand photographs and, worse,
   * disabled Delete All along with it. storage_media_count_cached() counts
   * capture directories holding a committed META.JSON, exhaustively, and
   * remembers the answer so this draw path pays nothing.
   */
  /*
   * From the gallery's index, not a card walk.
   *
   * storage_media_count_cached() walks the card, and calling it from this draw
   * path was the 0.4.39 regression: every shutter invalidates the count, so on
   * a 1,325-directory card the walk ran on every redraw holding the card lock
   * and grouped captures went from 4 s to 75 s. The index answers from RAM.
   * The storage counter remains for reconciliation and recovery.
   */
  const int media = gallery_media_count();
  if (media < 0) snprintf(cnt, sizeof cnt, "-");
  else snprintf(cnt, sizeof cnt, "%d", media);

  /* While the wipe runs, the Photos row counts down instead of the label
   * saying nothing for the minute a card of 500 captures takes. One line, in
   * the row that owns the number, because the alternative is a progress dialog
   * that has to be dismissed before the camera is usable again. */
  char busy[24] = "";
  if (gallery_deleting()) {
    int done = 0, total = 0;
    gallery_delete_progress(&done, &total);
    snprintf(busy, sizeof busy, "DELETING %d OF %d", done, total);
  }
  const bool wiping = busy[0] != '\0';

  draw_list_frame();
  fact_row(LIST_X, LIST_W, LIST_Y, ST_FACT_H, "Card", sd.mounted ? capb : "None", true, false);
  /* Low space is said where the number is, not discovered at a failed
   * shutter. 512 MB is about 650 four-camera captures at the bench median of
   * 0.77 MB per capture; below it the row appends LOW. */
  char freerow[40];
  const bool low = sd.mounted && sd.free_bytes < (512ull << 20);
  snprintf(freerow, sizeof freerow, "%s%s", sd.mounted ? freeb : "-", low ? "  LOW" : "");
  fact_row(LIST_X, LIST_W, LIST_Y + ST_FACT_H, ST_FACT_H, "Free space", freerow, true, false);
  fact_row(LIST_X, LIST_W, LIST_Y + 2 * ST_FACT_H, ST_FACT_H, "Photos", wiping ? busy : cnt, true,
           true);
  /* Both destructive rows are live only with a card mounted, and neither is
   * live while the other is running: a FORMAT pressed into a running wipe
   * would be two things deleting the same directory. */
  draw_row_at(LIST_X, LIST_W, ST_ACT_Y(0), ROW_H - ROW_GAP, 3, false,
              foc(SCR_STORAGE, ST_IT_DELETE_ALL), s_pressed == ST_IT_DELETE_ALL,
              sd.mounted && !wiping && media > 0, "Delete all photos", NULL, true);
  /* Live with a card in the slot, mounted or not: a card the camera cannot
   * read is the one this row exists for. storage_format() mounts an
   * unreadable card by formatting it. */
  draw_row_at(LIST_X, LIST_W, ST_ACT_Y(1), ROW_H - ROW_GAP, 4, false,
              foc(SCR_STORAGE, ST_IT_FORMAT), s_pressed == ST_IT_FORMAT, sd.present && !wiping,
              "Format card",
              sd.mounted ? "Erases every photo"
                         : (sd.present ? "The card cannot be read" : "No card in the slot"),
              true);

  /*
   * The 145 px under the list.
   *
   * Everything here was already in storage_status_t and none of it was drawn:
   * the filesystem, the write test, the mount attempt count and the last error.
   * The bar is not decoration either - it is the used/capacity ratio, which is
   * the one thing "28.5 GB free" does not tell you at a glance, and the
   * question this screen exists to answer is whether there is room for tonight.
   *
   * Strictly BELOW the five rows. The two destructive rows are hit-tested at
   * LIST_Y + (3 + i) * ROW_H, so a row added above them would move both
   * rectangles away from what is drawn and put FORMAT CARD under the finger
   * aiming at DELETE ALL. Nothing here is a target and nothing here moved the
   * list.
   */
  const int by = ST_GAUGE_Y;

  if (!sd.mounted) {
    /* Why, not just that. `present` separates "no card in the slot" from
     * "a card the driver has tried and failed to mount", which are different
     * problems and the screen used to show the same "None" for both. An empty
     * slot and a pulled card both read not present, and storage.c sets an
     * error for both, so presence is asked first: "take the card out" under
     * "No card in the slot" would name a card that is not there. */
    text(K_TYPE_BODY_L, PAGE_M, by, sd.present ? "The card cannot be read" : "No card in the slot",
         K_INK);
    char detail[80];
    if (!sd.present) {
      /* storage_watch tries the slot every 10 s, so a card put in mounts
       * without a press. */
      snprintf(detail, sizeof detail, "Put a microSD card in. KINO finds it.");
    } else if (sd.last_error != NULL && strcmp(sd.last_error, "NO_FILESYSTEM") == 0) {
      snprintf(detail, sizeof detail,
               "Cards over 32 GB come in a format KINO does not read. FORMAT CARD fixes it.");
    } else if (sd.last_error != NULL && sd.last_error[0] != '\0') {
      /* The error code goes to the log and the KDP status, not the glass. */
      snprintf(detail, sizeof detail, "Tried %u time%s. Take the card out and put it back.",
               (unsigned)sd.mount_attempts, sd.mount_attempts == 1 ? "" : "s");
    } else {
      /* A card in the slot that has not mounted and has not failed yet. The
       * attempt count stays in the log and the KDP status. */
      snprintf(detail, sizeof detail, "Take the card out and put it back.");
    }
    text(K_TYPE_BODY, PAGE_M, by + 30, detail, K_INK_QUIET);
    return;
  }

  /* The gauge. A track and a fill, both with the product's corner on them.
   * The fill is ink, like every reading; it turns red under 5 % free, where
   * the card is the next thing that will stop a photograph. */
  const int bx = PAGE_M, bw = UI_W - 2 * PAGE_M, bh = ST_GAUGE_H;
  const uint64_t total_b = sd.capacity_bytes;
  const uint64_t used = total_b > sd.free_bytes ? total_b - sd.free_bytes : 0;
  fill(bx, by, bw, bh, K_GROUND);
  frame(bx, by, bw, bh, 2, K_INK);
  if (total_b > 0) {
    /* 64-bit before the divide: a 32 GB card times bw overflows 32 bits. */
    int fw = (int)((used * (uint64_t)(bw - 6)) / total_b);
    /* A card with anything at all on it shows at least one pixel: a bar that
     * is empty at 40 MB used looks like a bar that is not working. */
    if (fw < bh - 6 && used > 0) fw = bh - 6;
    const bool nearly_full = sd.free_bytes < total_b / 20;
    round_rect(bx + 3, by + 3, fw, bh - 6, R_PILL(bh - 6), nearly_full ? K_FAULT : K_INK);
  }

  char usedb[24];
  human_bytes(usedb, sizeof usedb, used);
  char line[80];
  snprintf(line, sizeof line, "%s used", usedb);
  text(K_TYPE_BODY, bx, by + bh + ST_READ_GAP, line, K_INK_QUIET);
  /* The write test is the only thing here that says the card can be WRITTEN
   * to, which is the property a capture depends on and free space is not. */
  snprintf(line, sizeof line, "%s, write test %s", sd.filesystem != NULL ? sd.filesystem : "-",
           sd.write_test != NULL ? sd.write_test : "none");
  text_right(K_TYPE_BODY, bx + bw, by + bh + ST_READ_GAP, line, K_INK_QUIET);
}

/* --- About -------------------------------------------------------- */

/*
 * What this unit is and what it is running.
 *
 * The screen used to be three rows and 240 px of face grey, and the third row -
 * Device, the serial - was BLANK on hardware. It read `config_str("device",
 * "-")`, and `device` is a key nothing in this firmware ever writes; the only
 * reason it ever looked right was that the preview harness faked a value. So
 * the row that mattered most was the one that never worked.
 *
 * It now comes from kdp_device_serial(), which is the same string
 * GET_DEVICE_INFO answers as `serial` - so a support question asked from the
 * panel and one asked from Studio name the same camera. Around it goes the rest
 * of what someone on this screen is actually trying to establish, and nothing
 * that is not already a fact the firmware holds.
 *
 * Two columns, because per-camera node firmware cannot fit any other way: eight
 * full-width 52 px rows need 416 px and there are 405 px below the header. The
 * left column is the body, the right column is the four cameras.
 */
#define AB_LX LIST_X
#define AB_LW 470
#define AB_RX (AB_LX + AB_LW + 2 * GRID)
#define AB_RW (UI_W - AB_RX - LIST_X)
#define AB_ROW FACT_PITCH      /* seven of these fit where six of ROW_H do */
/* The four camera rows are the second exception to FACT_PITCH (UI-14). At 46
 * the help QR under them drops from 3 px modules to 2, and at 2 px it does
 * not decode from a render, let alone through a phone's lens. The help URL
 * is a version-5 symbol at level M, 37 modules and a 4-module quiet zone each side:
 * 45 x 3 = 135 px. */
#define AB_CAM_ROW (5 * GRID)
#define AB_QR_MIN 135
/* Eight body rows when a name is set; the cameras' heading, four rows and the
 * help QR at 3 px a module with its 18 px caption on the right. */
_Static_assert(LIST_TOP_DEFAULT + 8 * AB_ROW <= UI_H - PAGE_M, "the ABOUT body rows run off the page");
_Static_assert(LIST_TOP_DEFAULT + AB_ROW + 4 * AB_CAM_ROW + GRID + AB_QR_MIN + 18 + 6 <= UI_H - PAGE_M,
               "the ABOUT help QR has no room for 3 px modules under the cameras");

/**
 * Refill s_cams, at most every two seconds, or within 100 ms of a camera
 * answering or dropping. ui_pass() only, never a draw.
 *
 * camlink_get_info_ch() bounds its wait at 20 ms per channel and then reads
 * unlocked anyway (cam_link.c), so four channels is up to 80 ms of contention
 * on the channel locks. A capture keeps running under any screen and
 * request() holds a channel lock across a whole round trip, so this runs
 * between frames, where a wait delays a pass and not a picture.
 *
 * Two seconds because nothing on these rows moves faster than that. Node
 * firmware and the sensor model do not change while someone reads a screen,
 * and `online` going stale by two seconds is still news by the time it is
 * shown.
 *
 * Except when `online` itself has changed. camlink_online_mask() is one
 * atomic byte and costs nothing to ask every pass. When it disagrees with
 * the copy, the copy is read again now: a start cut by a finger lands the
 * menu with the lenses heard so far, and the rest must fill as they answer,
 * not two seconds later. Held to once per 100 ms so a link that flaps cannot
 * put the channel-lock waits on every pass.
 */
static void cams_refresh(void) {
  assert(!s_in_render && "camlink lock inside a draw");
  static int64_t s_when_us;
  const int64_t now = esp_timer_get_time();
  uint8_t had = 0;
  for (int i = 0; i < 4; i++)
    if (s_cams[i].online) had |= (uint8_t)(1u << i);
  const int64_t gap_us = (camlink_online_mask() & 0xFu) != had ? 100000 : 2000000;
  /* A clock behind the last read is host_preview starting a scene at 0. */
  if (s_when_us != 0 && now >= s_when_us && now - s_when_us <= gap_us) return;
  s_when_us = now;
  for (int i = 0; i < 4; i++) camlink_get_info_ch(i, &s_cams[i]);
}

/** "3h 12m", or "4m" under the hour. Boot-relative, which is what uptime is. */
static void about_uptime(char *out, size_t cap) {
  const int64_t s = esp_timer_get_time() / 1000000;
  int h = (int)(s / 3600);
  const int m = (int)((s / 60) % 60);
  /* Clamped so the formatter has a bound the compiler can see. 99999 hours is
   * eleven years of uptime; a board that reaches it has a more interesting
   * problem than a clipped About row. */
  if (h > 99999) h = 99999;
  if (h > 0) snprintf(out, cap, "%dh %dm", h, m);
  else snprintf(out, cap, "%dm", m);
}

static void draw_about(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_ABOUT);

  /* body.name, and only when someone has set one.
   *
   * Copied rather than held: config_str() hands back a slot in a four-deep
   * ring shared by every task, and any second read is free to land in the same
   * slot. 24 characters is the limit SET_CONFIG enforces; 32 is room for it and
   * the NUL with margin. */
  char name[32];
  config_str_copy("body.name", name, sizeof name);
  const bool named = name[0] != '\0';

  const storage_status_t sd = *sd_status();

  /* card is sized off human_bytes's two 24-byte outputs plus the joining
   * words, not off what a 32 GB card happens to format to. */
  char card[64], up[16], proto[16];
  if (sd.mounted) {
    char freeb[24], capb[24];
    human_bytes(freeb, sizeof freeb, sd.free_bytes);
    human_bytes(capb, sizeof capb, sd.capacity_bytes);
    snprintf(card, sizeof card, "%s free of %s", freeb, capb);
  } else {
    snprintf(card, sizeof card, "%s", sd.present ? "Not mounted" : "None");
  }
  about_uptime(up, sizeof up);
  snprintf(proto, sizeof proto, "KDP %d", KDP_PROTOCOL_VERSION);

  /* The serial. Still shown when a name is set: the name is what a person
   * calls the camera, the serial is what a support question needs, and neither
   * substitutes for the other. Empty only if the KDP server has not started,
   * which cannot happen from this screen - app_main() starts it long before
   * ui_start() - so a dash here would be a state nobody can reach. */
  const char *serial = kdp_device_serial();

  /* ---- left column: the body ----
   *
   * The name first, when someone has set one: it is the row a person put
   * there, and it goes where a person looks first. It was a box of its own
   * under the table. */
  typedef struct {
    const char *title;
    const char *value;
  } ab_row_t;
  ab_row_t ROWS[8];
  int n = 0;
  if (named) ROWS[n++] = (ab_row_t){"Name", name};
  ROWS[n++] = (ab_row_t){"Model", "KINO D4"};
  ROWS[n++] = (ab_row_t){"Hardware", KDP_HARDWARE_REV};
  ROWS[n++] = (ab_row_t){"Firmware", KINO_FW_VERSION};
  ROWS[n++] = (ab_row_t){"Serial", serial[0] != '\0' ? serial : "-"};
  ROWS[n++] = (ab_row_t){"Protocol", proto};
  ROWS[n++] = (ab_row_t){"Card", card};
  ROWS[n++] = (ab_row_t){"Uptime", up};

  s_list_top = LIST_TOP_DEFAULT;
  for (int i = 0; i < n; i++) {
    fact_row(AB_LX, AB_LW, LIST_Y + i * AB_ROW, AB_ROW, ROWS[i].title, ROWS[i].value, true,
             i == n - 1);
  }

  /* ---- right column: the four cameras ----
   *
   * CAMERAS was a bare grey word sitting above a well, which on a two-column
   * screen is ambiguous about which column it names. It is the legend of a
   * group box now, and the box encloses the well AND the two lines of note
   * under it - the note is about these four rows and nothing else, and there
   * was no mark on the screen that said so. */
  text(K_TYPE_CAPTION, AB_RX, LIST_Y + (AB_ROW - K_TYPE_CAPTION->line_h) / 2, "CAMERAS", K_INK_QUIET);
  fill(AB_RX, LIST_Y + AB_ROW - 1, AB_RW, 1, K_RULE);
  const int cy0 = LIST_Y + AB_ROW;
  const int ch = 4 * AB_CAM_ROW;
  const int note_y = cy0 + ch + GRID;

  for (int i = 0; i < 4; i++) {
    /* By pointer, not by value: the struct is about 128 bytes and this loop
     * runs four times in a draw path with 10 KB of stack. */
    const camlink_info_t *info = &s_cams[i];

    char label[8];
    snprintf(label, sizeof label, "CAM%d", i + 1);

    /* Firmware and sensor when the node answered; "No answer" when it did not.
     * NOT "not fitted": camlink cannot tell an empty header from a node that
     * is wedged, and the two want different things done about them. */
    char val[40]; /* firmware[16] + sensor[16] + the two spaces */
    if (info->online) {
      snprintf(val, sizeof val, "%s  %s", info->firmware,
               info->sensor[0] != '\0' ? info->sensor : "no sensor");
    } else {
      snprintf(val, sizeof val, "No answer");
    }
    fact_row(AB_RX, AB_RW, cy0 + i * AB_CAM_ROW, AB_CAM_ROW, label, val, info->online, i == 3);
  }

  /* Node firmware is per camera and the four can differ - a node reflashed on
   * its own is the normal way that happens - which is the whole reason this is
   * four rows and not one summary line. */
  /* Help in one scan: the serial and the firmware, prefilled into a new
   * issue, so support never asks "which version". Encoded once; the struct is
   * 4 KB and lives in PSRAM, not in the .bss the C6 reserve is paid from. */
  {
    static qr_t *qr;
    static bool encoded;
    if (qr == NULL) qr = heap_caps_calloc(1, sizeof *qr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (qr != NULL && !encoded) {
      char url[160];
      snprintf(url, sizeof url, "https://github.com/b5463/kino-d4/issues/new?title=%s+%s",
               serial[0] != '\0' ? serial : "KD4", KINO_FW_VERSION);
      encoded = qr_encode(url, qr);
    }
    const int room = UI_H - PAGE_M - note_y - K_TYPE_CAPTION->line_h - 6;
    const int box = room < AB_RW ? room : AB_RW;
    if (encoded && qr != NULL && box >= 64) {
      /* Flush right in the column, plate edge on the rows' right edge, so
       * the maker has the left of it. The caption centres under the plate
       * unless that would cross the page margin. */
      const int total = qr->size + 2 * QR_QUIET;
      const int side = box / total * total;
      const int qx = AB_RX + AB_RW - side;
      draw_qr_centred(qr, qx + side / 2, note_y, box);
      const int cw = text_w(K_TYPE_CAPTION, "SCAN FOR HELP");
      const int ccx = qx + side / 2 + cw / 2 > AB_RX + AB_RW ? AB_RX + AB_RW - cw / 2 : qx + side / 2;
      text_mid(K_TYPE_CAPTION, ccx, note_y + box + 4, "SCAN FOR HELP", K_INK_QUIET);
    }
  }

  /* The maker. ODD JOBS made this camera, and its symbol signs the screen
   * that says what the camera is: the carrier's traced outline, baked to
   * coverage by tools/mkmask.mjs and drawn in ink like every mark. Set on
   * the column's left edge, top-aligned with the QR plate beside it. */
  text(K_TYPE_CAPTION, AB_RX, note_y, "MADE BY", K_INK_QUIET);
  const int mark_y = note_y + K_TYPE_CAPTION->line_h + GRID;
  mask_blit(UI_MARK_ODD_JOBS_40, UI_MARK_ODD_JOBS_40_W, UI_MARK_ODD_JOBS_40_H, UI_MARK_ODD_JOBS_40_W,
            AB_RX, mark_y, K_MARK);
  text(K_TYPE_LABEL, AB_RX, mark_y + UI_MARK_ODD_JOBS_40_H + GRID, "ODD JOBS", K_INK);
}

/* ------------------------------------------------------------------ */
/* Power                                                               */
/* ------------------------------------------------------------------ */

/* The two rows, in item order. */
#define PW_IT_RESTART 0
#define PW_IT_SHUTDOWN 1
#define PW_IT_RESET 2
#define PW_IT_COUNT 3

/*
 * POWER: the one thing it can do, the one thing it cannot, and the reset.
 *
 * It was three rows floating in the middle of the panel: a dead SHUT DOWN
 * row at the top, RESTART under it, and CANCEL - which is Back, already on
 * the header of every screen. Now the list hangs from the header like every
 * other list, RESTART is first because it is the row that does something, and
 * the shut-down instruction keeps its row so the body's one physical control
 * is written down where someone looks for it.
 *
 * There was a RUNNING ON group under the rows, USB or BATTERY. The board has
 * no sense pin that tells a charger from the cells, and the reading behind it
 * was KDP traffic, so a camera on a charger said "On the cells". It is gone,
 * and the room under the list stays empty: there is no true power reading on
 * this board to put there.
 */
static void draw_power(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_POWER);
  s_list_top = LIST_TOP_DEFAULT;
  draw_list_frame();
  draw_row(PW_IT_RESTART, foc(SCR_POWER, PW_IT_RESTART), s_pressed == PW_IT_RESTART, true,
           "Restart", "Opens the menu after", true);
  /* Drawn disabled: power.c controls the backlight and the camera bank and
   * has no power-off at all, and there is no soft latch in the pin map for
   * one. The slide is the switch. */
  draw_row(PW_IT_SHUTDOWN, foc(SCR_POWER, PW_IT_SHUTDOWN), s_pressed == PW_IT_SHUTDOWN, false,
           "Shut down", "Hold the power slide", false);
  draw_row(PW_IT_RESET, foc(SCR_POWER, PW_IT_RESET), s_pressed == PW_IT_RESET, true,
           "Factory reset", "Settings, networks, roll", true);
}

/* ------------------------------------------------------------------ */
/* Dialog                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
  const char *title;
  const char *body;
  const char *sub;
  const char *go;
  bool destructive;
} dlg_spec_t;

_Static_assert(MOTION_UNDO_MS == 30000, "the DELETE dialog says the undo lasts 30 s");

/*
 * The open photograph's gallery tile, or NULL when its page is not the one in
 * RAM or the tile has not decoded. The DELETE question shows it, and nothing
 * is decoded for it: no tile, no picture, and the question as it was.
 */
static const uint16_t *photo_thumb(void) {
  const int at = photo_slot();
  if (at < 0) return NULL;
  const gallery_item_t *it = &gallery_slots()[at];
  return it->state == TILE_READY ? it->pixels : NULL;
}

static void dialog_spec(dlg_spec_t *d) {
  static char sub[64];
  switch (s_dialog) {
    case DLG_RESTART:
      /* Where it lands, said as it is: a boot opens the menu (s_screen's
       * first value), not SHOOT. The old line promised SHOOT. */
      *d = (dlg_spec_t){"RESTART", "Restart the camera?", "KINO restarts and opens the menu.", "RESTART", false};
      break;
    case DLG_DELETE:
      /* The delete goes to the trash and the toast offers UNDO for
       * MOTION_UNDO_MS. "This cannot be undone" above a thirty-second undo
       * was a warning the next screen contradicted. The photograph itself is
       * on the question (dlg_thumb_on(), #247), and the safe answer says what
       * it does to it (dlg_safe_word()). */
      count_words(sub, sizeof sub, s_photo_frames, "frame", "frames", ". Undo for 30 s after.");
      *d = (dlg_spec_t){"DELETE", "Delete this photo?", sub, "DELETE", true};
      break;
    case DLG_DELETE_ALL:
      /* How many, large (dlg_count()), because that is the number a person
       * checks before pressing this (#247). It says nothing about sounds, looks or
       * settings on purpose: they are not touched, and listing what survives
       * a destructive action reads as a warning about them. */
      *d = (dlg_spec_t){"DELETE ALL", "Delete every photo?", "This cannot be undone.", "DELETE ALL", true};
      break;
    case DLG_UPDATED:
      snprintf(sub, sizeof sub, "Now on %s. Nothing to do.", KINO_FW_VERSION);
      *d = (dlg_spec_t){"UPDATED", "KINO has been updated.", sub, "OK", false};
      break;
    case DLG_FORMAT:
      /* The count is large here too (dlg_count()): a format takes every
       * photograph DELETE ALL would. */
      *d = (dlg_spec_t){"FORMAT CARD", "Erase the card?", "Every photo on it is deleted.", "FORMAT", true};
      break;
    case DLG_FACTORY:
      /* Photos are not listed as surviving, for the reason DELETE ALL gives:
       * a list of what stays reads as a warning about it. */
      *d = (dlg_spec_t){"FACTORY RESET", "Reset the camera?", "Settings, networks and roll are erased.", "RESET", true};
      break;
    case DLG_WELCOME:
      /* Shown once, on a body that has never been through a first boot: what
       * to do first, and where the rest is written down. */
      /* Short lines: the box is 460 px and the body face runs 10 px a letter.
       * The first wording ran 110 px past the box's edge. */
      *d = (dlg_spec_t){"FIRST START", "Take a photograph first.",
                        "It measures the cameras. See STATUS.", "GOT IT", false};
      break;
    default:
      /* DLG_NONE, which draw_dialog() is never called with. It used to be a
       * SHUT DOWN question no row opens; an empty spec cannot put a line on
       * the glass that nothing else documents. */
      *d = (dlg_spec_t){"", "", NULL, "OK", false};
      break;
  }
}

/* The safe answer, the lower row. On DELETE it says what it does to the
 * photograph on the question: KEEP, not a CANCEL that names nothing. */
static const char *dlg_safe_word(void) {
  if (s_dialog == DLG_DELETE) return "Keep";
  return "Cancel";
}

/*
 * Open a question. Its shape is decided here, once, and not again until it
 * closes: draw and hit test both read it, and the gallery state behind it
 * moves while it is up - a tile decodes or is dropped, the card's count
 * arrives. A question that grew under a resting thumb moved its rows about
 * half the growth down in the hit test while the glass still showed the old
 * frame, so the top of KEEP or CANCEL pressed DELETE or FORMAT.
 */
static void dialog_open(dialog_t d) {
  s_dialog = d;
  s_dlg_focus = 0;
  s_dlg_thumb = d == DLG_DELETE && photo_thumb() != NULL;
}

/* DELETE's room for the photograph: kept from the open (dialog_open()). */
static bool dlg_thumb_on(void) { return s_dialog == DLG_DELETE && s_dlg_thumb; }

/* The two erasures, which keep a line for the count they take. */
static bool dlg_erasure(void) { return s_dialog == DLG_DELETE_ALL || s_dialog == DLG_FORMAT; }

/* The count an erase takes, set large under the title (#247): DELETE ALL and
 * FORMAT CARD. False on every other question, and while the gallery has no
 * answer yet - a guessed number is worse than none. Its line is kept either
 * way (dlg_extra_h()), so a count that arrives fills it and moves nothing. */
static bool dlg_count(int *n) {
  if (!dlg_erasure()) return false;
  *n = gallery_media_count();
  return *n >= 0;
}

/*
 * A question, and its answers as ROWS.
 *
 * The answers were two chips side by side in a card - which is what a dialog
 * looks like in most interfaces, and which is exactly the problem: nothing
 * else on this camera asks you to choose between two things laid out that
 * way. Every other choice on the product is a list of full-width rows, and a
 * confirm is the most consequential list there is. Giving the card the same
 * corner as everything else made it a rounded outsider; building it out of
 * draw_row_at(), the same function the settings list is made of, makes it a
 * member.
 *
 * Which also fixes the reachability problem two chips had: a 148 px target
 * beside another 148 px target, on a panel held one-handed, against a
 * full-width row.
 */
#define DLG_W 460
/* Centred, like every other device's confirm. It sat on the hand's side for
 * a while and read as a panel that had slid in, not a question. */
static int dlg_x(void) { return (UI_W - DLG_W) / 2 - 3 * GRID; }
#define DLG_PAD (3 * GRID)
#define DLG_ROW_H (ROW_H - ROW_GAP)
#define DLG_ROW_GAP 8
#define DLG_TOP (3 * GRID)
/* The photograph on DELETE: its gallery tile at half size. */
#define DLG_THUMB_W (GALLERY_TILE_W / 2)
#define DLG_THUMB_H (GALLERY_TILE_H / 2)
/* What a question carries between its title and its sentence: the
 * photograph (dlg_thumb_on()), or the count (dlg_erasure()), or nothing.
 * Fixed while the question is up: it reads no live gallery state. */
static int dlg_extra_h(void) {
  if (dlg_thumb_on()) return DLG_THUMB_H + GRID;
  if (dlg_erasure()) return K_TYPE_TITLE->line_h;
  return 0;
}
/* Title, the extra, question, optional line, then the two rows and the
 * bottom pad. */
#define DLG_H(sub) (DLG_TOP + K_TYPE_CAPTION->line_h + GRID + dlg_extra_h() + K_TYPE_BODY_L->line_h + \
                    ((sub) ? K_TYPE_BODY->line_h + GRID : 0) + 3 * GRID + 2 * DLG_ROW_H + DLG_ROW_GAP + \
                    DLG_PAD)
_Static_assert(GALLERY_TILE_W / 2 <= DLG_W - 2 * DLG_PAD, "the photograph is wider than the question");
#define DLG_Y(sub) ((UI_H - DLG_H(sub)) / 2)
#define DLG_ROW_X (dlg_x() + DLG_PAD)
#define DLG_ROW_W (DLG_W - 2 * DLG_PAD)
/* Row POSITION `i`, top to bottom. The item at a position is dlg_item_at(). */
#define DLG_ROW_Y(sub, i) \
  (DLG_Y(sub) + DLG_H(sub) - DLG_PAD - (2 - (i)) * DLG_ROW_H - (1 - (i)) * DLG_ROW_GAP)
/*
 * Cancel is the BOTTOM row. A thumb coming up from its rest at the foot of
 * the panel reaches the bottom row first, and the row it reaches first has to
 * be the one a person who misread the question can press without loss. Item
 * 0 is still Cancel and item 1 the action, so nothing that commits moves.
 */
static int dlg_item_at(int pos) { return pos == 0 ? 1 : 0; }

static void draw_dialog(void) {
  /* Scrim over whatever is behind, so the decision is the only live thing.
   * Heavy enough that the screen underneath reads as unavailable rather than
   * merely tinted - a half-lit list still invites a press. */
  scrim(0, 0, UI_W, UI_H, K_GROUND, 205);

  dlg_spec_t d;
  dialog_spec(&d);
  const bool sub = d.sub != NULL;
  const int y0 = DLG_Y(sub);

  const int dx = dlg_x();
  fill(dx + 12, y0 + 12, DLG_W, DLG_H(sub), K_ACCENT_MARK);
  fill(dx, y0, DLG_W, DLG_H(sub), K_GROUND);
  frame(dx, y0, DLG_W, DLG_H(sub), 2, K_INK);

  /* The title in the technical caps every screen titles things in, coloured
   * by what is about to happen; then the question, then the one line that
   * says what it costs. */
  int ty = y0 + DLG_TOP;
  text(K_TYPE_CAPTION, dx + DLG_PAD, ty, d.title, d.destructive ? K_FAULT_INK : K_TITLE);
  ty += K_TYPE_CAPTION->line_h + GRID;
  /* What the question is about, before the question (#247): DELETE shows
   * the photograph, the two erasures how many photographs they take, in the
   * TITLE face, because that number is the one a person checks. The room
   * is fixed at the open (dialog_open()): a tile dropped since leaves the
   * gallery's waiting tone in it, a count not in yet leaves its line empty,
   * and dlg_content_poll() repaints when either changes. */
  int n;
  if (dlg_thumb_on()) {
    const uint16_t *thumb = photo_thumb();
    if (thumb != NULL) blit_half(thumb, GALLERY_TILE_W, dx + DLG_PAD, ty, DLG_THUMB_W, DLG_THUMB_H);
    else fill(dx + DLG_PAD, ty, DLG_THUMB_W, DLG_THUMB_H, K_OFF);
    ty += DLG_THUMB_H + GRID;
  } else if (dlg_erasure()) {
    if (dlg_count(&n)) {
      char big[24];
      count_words(big, sizeof big, n, "PHOTO", "PHOTOS", "");
      text(K_TYPE_TITLE, dx + DLG_PAD, ty, big, K_INK);
    }
    ty += K_TYPE_TITLE->line_h;
  }
  text(K_TYPE_BODY_L, dx + DLG_PAD, ty, d.body, K_INK);
  ty += K_TYPE_BODY_L->line_h;
  if (sub) text(K_TYPE_BODY, dx + DLG_PAD, ty + GRID, d.sub, K_INK_QUIET);

  /*
   * The answers, as rows.
   *
   * Same function, same shape and same rhythm as the settings list, because
   * a confirm is a list of two things you can do and there is no reason for
   * it to be a different kind of object. Both answers are dark at rest: the
   * destructive one says so in red words and turns red under the finger; the
   * safe one is a list row, and Cancel sits one step lighter on K_OFF.
   *
   * The action is the top row and Cancel the bottom one: see dlg_item_at().
   */
  draw_row_face(DLG_ROW_X, DLG_ROW_W, DLG_ROW_Y(sub, 0), DLG_ROW_H, 1, false, s_dlg_focus == 1,
                s_pressed == 1, true, d.go, NULL, true, d.destructive ? ROW_DANGER : ROW_PLAIN);
  /* One step lighter than a list row: the dialog's own face is close to the
   * row tone, and Cancel has to read as a row on it. KEEP on DELETE. */
  draw_row_face(DLG_ROW_X, DLG_ROW_W, DLG_ROW_Y(sub, 1), DLG_ROW_H, 0, false, s_dlg_focus == 0,
                s_pressed == 0, true, dlg_safe_word(), NULL, false, ROW_CANCEL);
}

/* ------------------------------------------------------------------ */
/* Capture feedback and toast                                          */
/* ------------------------------------------------------------------ */

/**
 * What the shutter is doing, over whatever screen is up.
 *
 * Deliberately a strip and not a screen: the camera must be ready for the
 * next photograph immediately, and a full review application after every
 * press is what stops that.
 */
/**
 * The capture, told with the four-frame mark.
 *
 * The cells are driven by the capture's real stages rather than by a timer:
 * one lights when the shutter fires, two when the frames are coming back,
 * three while they are going to the card, and all four land in the launch
 * shade when they are on it, then settle to ink. It is honest progress and
 * it happens to have exactly four steps, which is the whole reason the mark
 * works here.
 *
 * The wording is the camera's, not an operating system's: 4/4 SAVED, and a
 * count rather than an apology when a camera missed.
 */
/*
 * The strip: four cells, a word, an accent down the left edge.
 *
 * The camera's one way of saying something is happening. A capture uses it,
 * and so does the first photograph's calibration - one object rather than
 * two, because the two were a dark strip and a centred grey dialog and
 * nothing about the difference between them was a difference in what the
 * camera was doing.
 *
 * Full width everywhere. There is nothing in the bottom of the shoot screen
 * to protect - it is all picture, and a report about the photograph is
 * allowed to sit over the photograph for a moment.
 */
/*
 * The camera working: the four, and one line about what they are doing.
 *
 * A card on the page margin, where the viewfinder's own status panels sit,
 * and it replaces them for as long as it is up. It used to be a full-bleed
 * strip with a square corner, a hairline across the top and a five-pixel tab
 * down its left edge - which is a status bar from an interface made of
 * rectangles, sitting on a screen where everything else is a card with the
 * same corner. The accent stays, as a bar at the card's left end: it is the
 * one thing that says which KIND of work this is, and a colour with no shape
 * to hold it is a stripe.
 *
 * On PHOTO it is a card inside the photo well, one grid step in from its
 * edges, at PH_STRIP_Y. The column beside the well holds FAVOURITE, SEND TO
 * ROLL and DELETE; drawn across the page, the strip covered the foot of
 * FAVOURITE.
 */
#define PH_STRIP_Y (PH_TOP + PH_H - GRID - SH_PN_H)
static void draw_strip(const fm_cell_t *st, const char *line, uint16_t accent, int gap) {
  AUDIT_CHROME(true);
  int h = SH_PN_H, y = SH_PN_Y, x = PAGE_M, w = UI_W - 2 * PAGE_M;
  if (s_screen == SCR_PHOTO) {
    x = ph_well_x() + GRID;
    w = PH_W - 2 * GRID;
    y = PH_STRIP_Y;
  }
  /* #280: the page with an ink frame; the accent is a bar down its edge. */
  fill(x, y, w, h, K_GROUND);
  frame(x, y, w, h, 2, K_INK);
  fill(x, y, 6, h, accent);

  const int cell = 12;
  const int mx = x + 18;
  four_mark_gap(mx, y + (h - cell) / 2, cell, st, gap);
  text(K_TYPE_CAPTION, mx + 4 * (cell + FM_GAP) + 12, y + (h - K_TYPE_CAPTION->line_h) / 2, line, K_INK);
  AUDIT_CHROME(false);
}

/** The camera at work on something that is not a capture. All four cells
 *  lit, because this is about the four and not about one of them. */
/*
 * What the lenses see, as a word on the finder.
 *
 * lid.c reads a mean off every finder pane to know where the cover is. Its
 * thresholds are unmeasured (lid.h says so, and gates the sleep on
 * lid_acting() for that reason), and on the bench a body facing the desk
 * read "closed" with the cover off - so nothing here trusts an absolute
 * level. Both hints are transitions seen while on SHOOT: the panes were lit
 * and then all went dark (the cover went on), or one pane was lit and went
 * dark while the others stayed lit (a finger, a cap on one lens). A body
 * switched on in a dim room, or a lens that is dark from the start, says
 * nothing; those are STATUS matters, not a word over the picture. Polled
 * every half second, two polls before it is said, cleared the moment the
 * panes disagree with it.
 */
static char s_lens_hint[40];
static void lens_hint_poll(void) {
  static int64_t last_us;
  static bool seen_lit;      /* every pane lit at some point this SHOOT session */
  static bool was_lit[4];    /* this pane lit at some point this SHOOT session */
  static int dark_cand = -1, dark_n, cover_n;
  const int64_t now = esp_timer_get_time();
  if (now - last_us < 500000) return;
  last_us = now;
  char next[40] = "";
  if (s_screen != SCR_SHOOT) {
    seen_lit = false;
    memset(was_lit, 0, sizeof was_lit);
    dark_cand = -1;
    dark_n = cover_n = 0;
  } else if (!anim_active()) {
    lid_state_t l;
    lid_get(&l);
    int hi = 0, answered = 0, lit = 0, dark = -1, ndark = 0;
    for (int i = 0; i < 4; i++) {
      if (l.mean[i] < 0) continue;
      answered++;
      if (l.mean[i] > hi) hi = l.mean[i];
      if (l.mean[i] >= 40) {
        lit++;
        was_lit[i] = true;
      }
    }
    if (answered >= 3 && lit == answered) seen_lit = true;
    for (int i = 0; i < 4; i++) {
      if (l.mean[i] < 0 || !was_lit[i]) continue;
      if (hi >= 60 && l.mean[i] * 3 < hi) {
        dark = i;
        ndark++;
      }
    }
    if (seen_lit && l.state == PURE_LID_CLOSED) {
      cover_n++;
      if (cover_n >= 2) snprintf(next, sizeof next, "TAKE THE LENS COVER OFF");
    } else {
      cover_n = 0;
      if (ndark == 1 && dark == dark_cand) dark_n++;
      else dark_n = 0;
      dark_cand = ndark == 1 ? dark : -1;
      if (ndark == 1 && dark_n >= 2) {
        static const char *const POS[4] = {"FIRST", "SECOND", "THIRD", "FOURTH"};
        snprintf(next, sizeof next, "CHECK THE %s LENS", POS[dark]);
      }
    }
  }
  if (strcmp(next, s_lens_hint) != 0) {
    snprintf(s_lens_hint, sizeof s_lens_hint, "%s", next);
    ui_render(render_screen, NULL);
  }
}

/*
 * The card pill: a card that will cost the next photograph, said over the
 * finder in the lens hint's slot, before the press instead of after it. From
 * the pass's cached sd_status(), so no card access in a draw, and in the
 * words of the STATUS conditions.
 *
 * It states and never gates. capture.c stays the one gate on the shutter.
 * With no card mounted or no room, a press is refused there with its own
 * strip line and audio_warning, as before, and the pill pulses
 * (s_pill_pulse_us). A card that failed its write test still shoots; the
 * pill only says to change it, and pulses if the write then fails. So FULL is
 * capture.c's own test, not the 6 MB a photograph the bars count in: the
 * reserve pure_capture_reserve_bytes() bounds a capture at, for four frames
 * at the configured size. With a lens out a capture needs one frame less, so
 * the pill can say FULL up to one frame's bound before the refusal does.
 * COND_CARD_LOW at WARN is not a fault and gets no pill: the bar says it.
 */
static const char *sh_card_pill(const storage_status_t *sd) {
  if (!sd->mounted) {
    if (sd->removed) return "CARD OUT. PUT IT BACK";
    if (sd->present) return "CARD CANNOT BE READ";
    return "NO CARD. PUT ONE IN";
  }
  if (sd->write_test != NULL && strcmp(sd->write_test, "fail") == 0)
    return "CARD FAILED. CHANGE THE CARD";
  uint32_t w = 0, h = 0;
  /* capture.c's default too. Unparseable reserves for the largest frame,
   * as there. */
  if (!pure_parse_resolution(config_str("wiggle.resolution", "1600x1200"), &w, &h)) w = h = 0;
  if (sd->free_bytes < pure_capture_reserve_bytes(4, w, h)) return "CARD FULL. DELETE PHOTOS IN GALLERY";
  return NULL;
}

/*
 * First use (#247): nobody has found the shutter yet. True while the card
 * holds no photograph (gallery_media_count() is 0, not "not counted yet")
 * and none was taken this boot, and nothing is being taken now. The hint
 * pill says where the shutter is; it yields to the self-timer and the card
 * pill, and outranks the lens hint, because a covered lens costs one
 * picture and a person who cannot find the shutter takes none.
 */
static bool sh_first_use(void) {
  return gallery_media_count() == 0 && capture_count() == 0 && capture_stage() == CAPTURE_IDLE;
}
/* The hint is on the glass: first use, and the slot is not taken above it. */
static bool sh_first_use_shown(void) {
  return s_screen == SCR_SHOOT && !timer_counting() && sh_card_pill(sd_status()) == NULL &&
         sh_first_use();
}
/* When a refusal for the card last landed on SHOOT; 0 for none. */
static int64_t s_pill_pulse_us;
/* How far the pill stands out at this moment of its pulse, in px a side. One
 * float a frame, none a pixel. */
static int pill_pulse_px(void) {
  if (s_pill_pulse_us == 0) return 0;
  const int64_t ms = (esp_timer_get_time() - s_pill_pulse_us) / 1000;
  if (ms < 0 || ms >= MOTION_PILL_PULSE_MS) return 0;
  const float k = ms < MOTION_PILL_PULSE_UP_MS
                      ? motion_smooth((float)ms / MOTION_PILL_PULSE_UP_MS)
                      : 1.0f - motion_smooth((float)(ms - MOTION_PILL_PULSE_UP_MS) /
                                             MOTION_PILL_PULSE_BACK_MS);
  return (int)(k * MOTION_PILL_PULSE_PX + 0.5f);
}
/* Whether that pulse is running, so ui_pass paces SHOOT for it. */
static bool pill_pulsing(void) {
  return s_pill_pulse_us != 0 &&
         esp_timer_get_time() - s_pill_pulse_us < (int64_t)MOTION_PILL_PULSE_MS * 1000;
}

/*
 * The self-timer: with TIMER 10 S on SHOOT's bar, a shutter press starts ten
 * seconds, counted down on the finder with a tick a second and four a second
 * for the last three; either key or a tap on the picture during it cancels
 * (key_acts, ui_pass), and so does leaving the finder. The camera is for groups, and the person holding it wants to be in
 * the picture.
 *
 * It used to be a long press. Every key acts on its down edge, so a held
 * shutter took a photograph and then armed the timer 600 ms later: a second
 * photograph ten seconds on that nobody asked for. A long press does nothing
 * now (key_acts).
 */
#define TIMER_S 10
static int64_t s_timer_end_us;
static int s_timer_last_s;
static int s_timer_last_q; /* quarter-seconds left, for the last three seconds' ticks */
/*
 * The countdown's ring: ten dots on 300 degrees round the digit, the open
 * 60 at the foot, over the caption. Offsets from the digit's centre at radius
 * TIMER_RING_R, clockwise from the gap's left end; dot j goes out in the
 * (j + 1)th second. A table, so the draw does no trigonometry.
 */
#define TIMER_RING_R 56
#define TIMER_DOT 8
static const int8_t TIMER_RING[TIMER_S][2] = {
    {-28, 48}, {-50, 25}, {-56, -7}, {-43, -36}, {-16, -54},
    {16, -54}, {43, -36}, {56, -7},  {50, 25},   {28, 48},
};
static bool s_shot_queued; /* a second press while saving: fired when the report lands */
static bool capture_in_flight(void) {
  const capture_stage_t c = capture_stage();
  return (c != CAPTURE_IDLE && c != CAPTURE_DONE) || s_shot_queued;
}

static bool timer_counting(void) { return s_timer_end_us != 0; }

static void timer_cancel(const char *why) {
  if (s_timer_end_us == 0) return;
  s_timer_end_us = 0;
  if (why != NULL) toast(why);
  ui_render(render_screen, NULL);
}

/*
 * Going to sleep: the mark and the line under it, faded in from the ground,
 * held, and faded out again, on one continuous timeline (ui_pass, the
 * MOTION_SLEEP_* lengths) - and then the light goes. A screen that shows one
 * thing and cuts to black reads as a crash; one that visibly winds down reads
 * as sleep.
 *
 * The mark and its line at visibility `k` (0 = the dark ground alone,
 * 255 = full), drawn over whatever is there. draw_screen() puts it over the
 * picture while a called-off sleep's mark leaves.
 */
static void draw_sleep_mark(int k) {
  leave_mark(k);
  text_mid(K_TYPE_CAPTION, UI_W / 2, UI_H - PAGE_M - K_TYPE_CAPTION->line_h, "GOING TO SLEEP.  TAP TO WAKE",
           fade_in(K_INK_QUIET, k));
}

/* One frame of the sleep's fade-in and fade-out: `ctx` is the visibility. */
static void render_sleep(void *ctx) {
  const int k = ctx != NULL ? *(const int *)ctx : 255;
  fill(0, 0, UI_W, UI_H, K_GROUND);
  draw_sleep_mark(k);
}

static void draw_working_banner(const char *line) {
  const fm_cell_t st[4] = {FM_ON, FM_ON, FM_ON, FM_ON};
  draw_strip(st, line, K_INK, FM_GAP);
}

/*
 * The update banner's line while a firmware update session is open (#242):
 * the body's own image, or which lens, and the whole percent received. False
 * when no session is open. Ink, like every working banner: an update is a
 * state, not an event. Redrawn per percent by update_poll(), not per chunk.
 */
static bool update_line(char *out, size_t cap) {
  fw_target_t target = FW_T_P4;
  int pct = 0;
  if (!fw_update_progress(&target, &pct)) {
    /* In maintenance between two images, or before the first: the body is
     * still set aside, so the strip stays, without a number (#242). */
    if (!maint_active()) return false;
    snprintf(out, cap, "UPDATING");
    return true;
  }
  char done[8];
  snprintf(done, sizeof done, "%d%%", pct);
  if (target == FW_T_P4) snprintf(out, cap, "UPDATING %s", done);
  else snprintf(out, cap, "UPDATING CAMERA %d %s", (int)target - FW_T_CAM1 + 1, done);
  return true;
}

/*
 * The landing: colour arrives, does its job and leaves.
 *
 * The cells that reached the card, and the bar at the strip's end, are in
 * the launch shade for MOTION_LAND_HOLD_MS, then return to K_INK over
 * MOTION_LAND_BACK_MS on smootherstep - 300 ms in all, MAO's LAND rule. A lost
 * cell and a failed strip stay K_FAULT for as long as the strip is up: a
 * lost frame is a fact, not an event.
 *
 * `t_us` is the time since the strip was first on the glass with no move
 * pending (s_land_us). Pure: ui_pass calls it once per pass through
 * land_step(), and host_preview calls it with chosen times to draw the
 * frames of the move.
 */
static uint16_t land_ink(int64_t t_us) {
  const int64_t t_ms = t_us / 1000;
  if (t_ms < MOTION_LAND_HOLD_MS) return K_ACCENT_MARK;
  if (t_ms >= MOTION_LAND_MS) return K_INK;
  const float k = ease_ui((float)(t_ms - MOTION_LAND_HOLD_MS) / (float)MOTION_LAND_BACK_MS);
  return mix(K_ACCENT_MARK, K_INK, (int)(k * 255.0f + 0.5f));
}

/*
 * The strip's gap `t_ms` into the landing of a full four-lens shot: the four
 * close on a point and open again, inside the same 300 ms the colour takes.
 * FM_GAP to 0 over MOTION_LAND_HOLD_MS on a quadratic ease-out, shut while
 * the shade turns, and open again over the last LAND_REOPEN_MS on
 * smoothstep: at rest the mark is four cells. Whole pixels, integer only,
 * one call a pass. Pure: host_preview calls it with chosen times.
 */
#define LAND_REOPEN_MS 120
static int close_gap(int32_t t_ms) {
  if (t_ms <= 0 || t_ms >= MOTION_LAND_MS) return FM_GAP;
  if (t_ms < MOTION_LAND_HOLD_MS) {
    const int u = 256 - (int)(t_ms * 256 / MOTION_LAND_HOLD_MS); /* left to close */
    return (FM_GAP * u * u + 32768) / 65536;
  }
  const int32_t open_at = MOTION_LAND_MS - LAND_REOPEN_MS;
  if (t_ms < open_at) return 0;
  const int u = (int)((t_ms - open_at) * 256 / LAND_REOPEN_MS);
  return (FM_GAP * (u * u * (768 - 2 * u) / 256) + 32768) / 65536;
}

/*
 * The report has just been seen. The landed cells go into the shade now,
 * before anything on this pass draws.
 *
 * The default AFTER SHOT opens the review on this same pass, and that move
 * stashes both screens straight away and owns the panel for 420 ms; ui_pass
 * returns before land_step() while it runs. Timed from here, the 300 ms were
 * spent behind the move and the strip was stashed in ink: a good shot never
 * showed the shade. So the stash carries the shade, and the clock starts on
 * the first pass with no move pending (land_step).
 */
static void land_start(void) {
  s_shot_seen_us = esp_timer_get_time();
  s_land_us = 0;
  s_land_ink = K_ACCENT_MARK;
  s_strip_gap = FM_GAP;
}

/* Advance the landing for this pass. True while it is still moving, so the
 * loop keeps its 20 ms cadence until the colour has gone. ui_pass calls it
 * below its anim_active() return, so the first call after land_start() is
 * the first pass the strip is on the glass without a move. */
static bool land_step(void) {
  if (s_shot_seen_us == 0) {
    s_land_us = 0;
    s_land_ink = K_INK;
    s_strip_gap = FM_GAP;
    return false;
  }
  const int64_t now = gfx_due_us();
  if (s_land_us == 0) {
    s_land_us = now;
    ramp_begin(RAMP_LAND);
  }
  const int64_t t = now - s_land_us;
  s_land_ink = land_ink(t);
  s_strip_gap = (uint8_t)close_gap((int32_t)(t < (int64_t)MOTION_LAND_MS * 1000 ? t / 1000 : MOTION_LAND_MS));
  if (t >= (int64_t)MOTION_LAND_MS * 1000) ramp_end(RAMP_LAND);
  return t < (int64_t)MOTION_LAND_MS * 1000;
}

/*
 * A frame crossing in: its cell goes from K_OFF to K_INK over IN_EASE_MS on
 * a quadratic ease-out, `t_ms` after its bit was first seen. Integer only,
 * one call per cell per pass. Pure: host_preview calls it with chosen times.
 */
#define IN_EASE_MS 120
static uint16_t in_ink(int32_t t_ms) {
  if (t_ms <= 0) return K_OFF;
  if (t_ms >= IN_EASE_MS) return K_INK;
  const int u = 256 - (int)(t_ms * 256 / IN_EASE_MS); /* 256 .. 1 left to go */
  return mix(K_OFF, K_INK, 256 - (u * u) / 256);
}

/*
 * Step a running capture's cells for this pass, from capture_frames_in().
 * True while a cell is still easing in. ui_pass paces at 20 ms for it only
 * from SAVING (CAPTURE_WRITING), when every link is idle; while the frames
 * cross, the cells step on the slower pass so no extra presents land there.
 *
 * The frames-in word only grows during a capture and is cleared at the
 * trigger, so a bit that went away is the next capture starting: the queued
 * shot can go from DONE to TRIGGERING between two passes.
 */
static bool in_step(capture_stage_t cs) {
  if (cs != CAPTURE_TRIGGERING && cs != CAPTURE_READING && cs != CAPTURE_WRITING) {
    s_in_prev = 0;
    for (int i = 0; i < 4; i++) s_in_ink[i] = K_INK;
    return false;
  }
  const int32_t now = (int32_t)(esp_timer_get_time() / 1000);
  const uint8_t in = (uint8_t)(capture_frames_in() & 0xFu);
  if ((in & s_in_prev) != s_in_prev) s_in_prev = 0;
  const uint8_t fresh = (uint8_t)(in & ~s_in_prev);
  s_in_prev = in;
  bool easing = false;
  for (int i = 0; i < 4; i++) {
    if (fresh & (1u << i)) s_in_at_ms[i] = now;
    if (!(in & (1u << i))) {
      /* The ease's first value, so a cell is never left at a stale K_INK. */
      s_in_ink[i] = K_OFF;
      continue;
    }
    s_in_ink[i] = in_ink(now - s_in_at_ms[i]);
    if (now - s_in_at_ms[i] < IN_EASE_MS) easing = true;
  }
  return easing;
}

/*
 * The capture strip. Cell i is lens i, in slot order, for the whole capture:
 *
 *   running  - not asked: an outline, as on the menu card. Asked: K_OFF.
 *              Its frame across the link and through the CRC: eases to K_INK.
 *   DONE     - from r.cam[i]. On the card: the launch shade, then ink.
 *              Asked and lost: red. Not asked: an outline.
 *
 * It used to count stages - one cell for SHOOTING, two for READING, three for
 * SAVING - so two lit cells read as two dead lenses; and at DONE every cell
 * past `stored` was red, so a body with one lens online showed three red
 * cells beside SAVED on every good shot.
 */
static void draw_capture_banner(void) {
  const capture_stage_t cs = capture_stage();
  if (cs == CAPTURE_IDLE) return;

  capture_report_t r;
  capture_last(&r);

  fm_cell_t st[4];
  char line[64];
  uint16_t accent = K_INK;
  int gap = FM_GAP;
  switch (cs) {
    case CAPTURE_TRIGGERING:
    case CAPTURE_READING:
    case CAPTURE_WRITING: {
      /* 0 until the probe has decided: every lens counts as asked until then. */
      const uint32_t asked_raw = capture_asked_cams();
      const uint32_t asked = asked_raw != 0 ? asked_raw : 0xFu;
      /* Only the frames in_step() has seen, and that are still in: a frame
       * that lands after in_step(), or a render before it this pass, stays
       * K_OFF until its ease starts; a bit left from the last capture of a
       * queued pair is gone from the live word and is not drawn. */
      const uint32_t in = (uint32_t)s_in_prev & capture_frames_in();
      for (int i = 0; i < 4; i++) {
        const uint32_t b = 1u << i;
        st[i] = !(asked & b) ? FM_ABSENT : (in & b) ? FM_IN : FM_OFF;
      }
      /* The exposure is over once the frames are on the links: from there it
       * is TAKEN, and the rest is the card. */
      if (cs == CAPTURE_TRIGGERING) snprintf(line, sizeof line, "SHOOTING");
      else snprintf(line, sizeof line, "%s", s_shot_queued ? "TAKEN. NEXT ONE QUEUED" : "TAKEN. SAVING");
      break;
    }
    default: {
      /* With nothing asked - a refusal before the probe, no card - the cells
       * are empty rather than outlined: no lens was left out. */
      bool any = false;
      for (int i = 0; i < 4; i++) any = any || r.cam[i].attempted;
      for (int i = 0; i < 4; i++) {
        if (!r.cam[i].attempted) st[i] = any ? FM_ABSENT : FM_OFF;
        /* A failed report has nothing on the card, even for a lens whose
         * frame arrived: the half-made folder is removed. */
        else if (r.cam[i].ok && r.ok) st[i] = FM_SPARK;
        else st[i] = FM_LOST;
      }
      if (!r.ok) {
        /* The reason a person can act on, not the contract code. "Needs
         * 4096 KB, 812 KB free" was computed for every failure and never
         * drawn; SD_FULL was. The code stays in the log and the KDP reply. */
        snprintf(line, sizeof line, "%.60s",
                 r.err_msg[0] ? r.err_msg : (r.err_code[0] ? r.err_code : "NO PHOTO"));
        accent = K_FAULT;
      } else {
        if (r.stored == r.online) snprintf(line, sizeof line, "SAVED");
        else
          snprintf(line, sizeof line, "SAVED, %d CAMERA%s MISSED", r.online - r.stored,
                   r.online - r.stored == 1 ? "" : "S");
        accent = r.stored == r.online ? s_land_ink : K_FAULT;
        /* Four lenses, four frames on the card: the four close into one bar
         * as the shade lands, and open again. Nothing short of that closes. */
        int on_card = 0;
        for (int i = 0; i < 4; i++) on_card += st[i] == FM_SPARK;
        if (on_card == 4) gap = s_strip_gap;
      }
      break;
    }
  }

  draw_strip(st, line, accent, gap);
}

/* How long a toast stays. Expiry is decided in ui_pass, once per pass, and
 * never inside a draw: a draw runs once per tile of a frame, and a toast that
 * expired between two tiles would be half on the screen. */
static bool toast_expired(void) {
  return s_toast[0] != '\0' && esp_timer_get_time() - s_toast_us > (int64_t)(s_toast_long ? (int64_t)MOTION_UNDO_MS : MOTION_TOAST_MS) * 1000;
}

static void toast_rect(int *ox, int *oy, int *ow, int *oh) {
  const int w = text_w(K_TYPE_CAPTION, s_toast) + 40, h = 36;
  int y = UI_H - 14 - h;
  if (s_screen == SCR_SHOOT) y = SH_BAR_Y - h - 10;
  int x = (UI_W - w) / 2;
  if (s_screen == SCR_MENU) {
    /* Over the plate's status line: on the menu it is that line's message. */
    y = 3;
    x = MZ_PAD - 8;
  }
  if (s_screen == SCR_PHOTO) {
    x = ph_well_x() + (PH_W - w) / 2;
    /* Above the capture strip while it is up, as on SHOOT, not over it. */
    if (capture_stage() != CAPTURE_IDLE) y = PH_STRIP_Y - h - 10;
  }
  *ox = x; *oy = y; *ow = w; *oh = h;
}

static void draw_toast(void) {
  if (s_toast[0] == '\0' || toast_expired()) return;
  /*
   * A dark chip with an edge, floating.
   *
   * A remark is not an event, so it carries no colour: the surface, the
   * edge every control has, and the ink. It was a mint plate, the one cool
   * colour in the set, kept so a remark could not be mistaken for a
   * selection; with selection in ink and a press in the launch shade, the
   * plain chip is already neither.
   *
   * Where it rests matters more than what it looks like. It floated 44 px off
   * the bottom on every screen, which on the menu put it across the SETTINGS
   * row's label - a message covering the control it was raised by, which is
   * the exact failure. So it sits clear of the last row on a list screen,
   * above the finder's status bar where the controls are, and centred on the
   * photograph's own well rather than the panel, because every message there
   * is about the picture and the panel's centre straddles the button column.
   */
  int x, y, w, h;
  toast_rect(&x, &y, &w, &h);
  /* #280: the inverted chip, square. */
  fill(x, y, w, h, K_ON);
  text_mid(K_TYPE_CAPTION, x + w / 2, y + (h - K_TYPE_CAPTION->line_h) / 2, s_toast, K_ON_INK);
}


/*
 * The four being measured against each other, while it happens.
 *
 * The search is a few hundred milliseconds on this task, and a screen that
 * stops without a word for that long is a camera that has hung. This is drawn
 * and presented before the arithmetic starts, so the frame someone is looking
 * at during the wait is one that says what the wait is.
 *
 * IN THE BANNER, NOT IN A MODAL. It was a centred grey dialog, and laid out
 * beside the rest of the product that is the fault: the camera already has an
 * object for "something is happening right now" - the strip along the bottom,
 * four cells and a word, which is what a capture uses and what a toast uses -
 * and this was a second one that blocked the whole screen for a state nobody
 * has to answer. The rule the set now keeps: a strip when the camera is
 * working, a modal only when it is asking, because a modal is a question and
 * this is not one.
 */
static bool s_formatting;

/*
 * The first photograph's measurement, on its own task.
 *
 * It ran on this task behind a MEASURING THE CAMERAS banner, and the screen
 * and the shutter froze for the second it took - which on a first photograph
 * is the one moment the camera is being judged. The search is arithmetic on
 * four 160x120 tiles and has no business on the UI task; it gets a task with
 * its stack in PSRAM, which is free, and reports back through s_calib_result.
 * The store stays here: an NVS write runs with the flash cache off, and a
 * task with an external stack must not be the one calling it.
 */
static volatile int s_calib_result; /* 0 nothing to report, >0 measured, <0 not */
static bool s_calib_busy;
/* The measuring task, from its creation until calib_poll() has deleted it. */
static TaskHandle_t s_calib_task;
static char s_calib_dir[128];
static char s_calib_id[48];
static pure_cam_offset_t s_calib_off[PURE_WIGGLE_FRAMES_MAX];

static void calib_task(void *arg) {
  (void)arg;
  const char *const v = config_str("shoot.viewfinder", "cam2");
  const int ref = (v[3] >= '1' && v[3] <= '4') ? v[3] - '1' : 1;
  int n = 0;
  if (storage_acquire(STORAGE_USER_UI, 5000)) {
    n = calib_measure(s_calib_dir, ref, NULL, NULL, NULL, s_calib_off, NULL, NULL);
    storage_release(STORAGE_USER_UI);
  }
  s_calib_result = n > 0 ? n : -1;
  /*
   * Parked, and deleted from the UI task by calib_poll().
   *
   * A task made by xTaskCreateWithCaps() must go through vTaskDeleteWithCaps()
   * or its TCB and stack are never freed: the plain vTaskDelete(NULL) this
   * did leaked the TCB, which is in internal SRAM, and the 8 KB PSRAM stack
   * on every attempt. vTaskDeleteWithCaps(NULL) does work on 5.5.1,
   * but only by creating a cleanup task in internal RAM and aborting the
   * chip when that allocation fails - on the pool this board runs out of
   * first. IDF recommends deleting from another task; the UI task polls for
   * the result anyway, so it waits for the park and deletes from there, once
   * this stack is no longer in use. On the host this returns at once.
   */
  vTaskSuspend(NULL);
}

static void calib_start(const char *dir, const char *id) {
  if (s_calib_busy || s_calib_result != 0 || s_calib_task != NULL) return;
  snprintf(s_calib_dir, sizeof s_calib_dir, "%s", dir);
  snprintf(s_calib_id, sizeof s_calib_id, "%s", id);
  s_calib_busy = true;
#ifdef ESP_PLATFORM
  if (xTaskCreateWithCaps(calib_task, "calib", 8192, NULL, 3, &s_calib_task, MALLOC_CAP_SPIRAM) !=
      pdPASS) {
    s_calib_task = NULL;
    klog("P4", "no task for the calibration; next photograph tries again");
    s_calib_busy = false;
  }
#else
  calib_task(NULL);
#endif
}

/* The result, on the UI task: free the task, store, say so. */
static void calib_poll(void) {
  const int res = s_calib_result;
  if (res == 0) return;
  if (s_calib_task != NULL) {
    /* The result is written a few instructions before the park. Until the
     * task is suspended its stack is still in use; the next pass looks again. */
    if (eTaskGetState(s_calib_task) != eSuspended) return;
    vTaskDeleteWithCaps(s_calib_task);
    s_calib_task = NULL;
  }
  s_calib_result = 0;
  s_calib_busy = false;
  if (res > 0 && calib_store(s_calib_off, s_calib_id) == ESP_OK) {
    klog("P4", "calibrated %d cameras off %s: %+d,%+d %+d,%+d %+d,%+d %+d,%+d", res, s_calib_id,
         (int)s_calib_off[0].x, (int)s_calib_off[0].y, (int)s_calib_off[1].x,
         (int)s_calib_off[1].y, (int)s_calib_off[2].x, (int)s_calib_off[2].y,
         (int)s_calib_off[3].x, (int)s_calib_off[3].y);
    /* "Landed: one soft mid tone, for a transfer that finished and anything
     * else that completes." A calibration that only ever finishes once in a
     * body's life is exactly that. */
    audio_done();
    toast("Cameras measured");
  } else {
    /* Not a failure worth a warning sound: the photograph is on the card and
     * plays the way every photograph has played until now. The condition
     * list keeps saying they are unmeasured, and the next photograph tries
     * again. */
    klog("P4", "calibration measured nothing off %s", s_calib_id);
    toast("Not measured. Aim at a busier scene");
  }
  ui_render(render_screen, NULL);
}

static void draw_screen(void) {
  /*
   * The body's top, reset before every screen.
   *
   * A screen that wants its content centred says so; one that says nothing
   * gets the default rather than whatever the last screen happened to leave
   * behind. Without this ABOUT, DISPLAY and ROLL - which read the value and
   * never set it - would have drawn at the previous screen's offset, and the
   * hit test with them.
   */
  s_list_top = LIST_TOP_DEFAULT;
  /* The hand, once per frame. The hit test reads the flag the draw used, so
   * the two cannot disagree about a side within one press. */
  s_right_hand = strcmp(config_str("body.hand", "right"), "left") != 0;

  switch (s_screen) {
    case SCR_MENU: draw_menu(); break;
    case SCR_SHOOT: draw_shoot(); break;
    case SCR_LOOK: draw_look(); break;
    case SCR_GALLERY: draw_gallery(); break;
    case SCR_PHOTO: draw_photo(); break;
    case SCR_ROLL: draw_roll(); break;
    case SCR_SETTINGS: draw_settings(); break;
    case SCR_STATUS: draw_status(); break;
    case SCR_DISPLAY: draw_display(); break;
    case SCR_SOUND: draw_sound(); break;
    case SCR_CONNECTION: draw_connection(); break;
    case SCR_STORAGE: draw_storage(); break;
    case SCR_ABOUT: draw_about(); break;
    case SCR_POWER: draw_power(); break;
    default: break;
  }
  draw_capture_banner();
  if (s_screen == SCR_SHOOT && s_timer_end_us != 0) {
    /*
     * The countdown, over the finder: the one number that matters for the
     * next ten seconds, the ring that drains with it, and how to stop it, on
     * one plate centred on the panes' cross. The caption used to sit on the
     * bare picture under a plate only as wide as the digit.
     */
    char n[8];
    snprintf(n, sizeof n, "%d", s_timer_last_s);
    const char *const cap = "SELF-TIMER.  PRESS TO CANCEL";
    const int cap_h = K_TYPE_CAPTION->line_h;
    /* The plate: 18 px over the ring, the caption 20 px under its lowest
     * reach, 14 px under the caption. Centred on the cross as a whole. */
    const int top = TIMER_RING_R + TIMER_DOT / 2 + 18;
    const int cap_dy = TIMER_RING_R + 20;
    const int foot = cap_dy + cap_h + 14;
    const int cx = UI_W / 2, cy = UI_H / 2 - (foot - top) / 2;
    const int pw = text_w(K_TYPE_CAPTION, cap) + 48;
    scrim(cx - pw / 2, cy - top, pw, top + foot, K_GROUND, 160);
    /*
     * The ring. The dot for the second being spent eases from ink to the
     * off tone across that second on motion_smooth, so the ring drains
     * clockwise and never steps. One float a frame. Monochrome: a countdown
     * is a state, not an event.
     */
    const int64_t left = s_timer_end_us - esp_timer_get_time();
    const int secs = left <= 0 ? 0 : (int)((left + 999999) / 1000000);
    const int spent = TIMER_S - secs; /* dots already out */
    int fade = 255;
    if (secs > 0) {
      const float into = 1.0f - (float)(left - (int64_t)(secs - 1) * 1000000) / 1000000.0f;
      fade = (int)(motion_smooth(into) * 255.0f + 0.5f);
    }
    for (int j = 0; j < TIMER_S; j++) {
      const uint16_t c = j < spent ? K_OFF : j == spent ? mix(K_INK, K_OFF, fade) : K_INK;
      /* A circle from the corner table: no square root a pixel. */
      round_rect(cx + TIMER_RING[j][0] - TIMER_DOT / 2, cy + TIMER_RING[j][1] - TIMER_DOT / 2,
                 TIMER_DOT, TIMER_DOT, TIMER_DOT / 2, c);
    }
    text_mid(K_TYPE_TITLE, cx, cy - K_TYPE_TITLE->line_h / 2, n, K_INK);
    text_mid(K_TYPE_CAPTION, cx, cy + cap_dy, cap, K_INK);
  } else if (s_screen == SCR_SHOOT) {
    /* One slot, four claimants: the self-timer above, then the card, then
     * the first-use hint, then the lens hint. A covered lens costs one
     * picture; the card costs all of them. */
    const char *pill = sh_card_pill(sd_status());
    const int g = pill != NULL ? pill_pulse_px() : 0;
    /* Until the first photograph exists, where the shutter is (#247). In
     * ink, not red: nothing is wrong, the person has not found it yet. */
    bool teach = false;
    if (pill == NULL && sh_first_use()) {
      pill = "PRESS THE SHUTTER ON TOP";
      teach = true;
    }
    if (pill == NULL && s_lens_hint[0] != '\0') pill = s_lens_hint;
    if (pill != NULL) {
      const int w = text_w(K_TYPE_CAPTION, pill) + 32, h = 30;
      /* The ground's ink on the red, 5.1:1; K_INK on it is 3.4:1 (#176).
       * The pulse grows the pill round its words, which stay put. */
      round_rect((UI_W - w) / 2 - g, 12 - g, w + 2 * g, h + 2 * g, UI_R + g, teach ? K_INK : K_FAULT);
      text_mid(K_TYPE_CAPTION, UI_W / 2, 12 + (h - K_TYPE_CAPTION->line_h) / 2, pill, K_GROUND);
    }
  }
  char update[32];
  if (update_line(update, sizeof update)) draw_working_banner(update);
  else if (s_formatting) draw_working_banner("FORMATTING THE CARD");
  else if (s_cams_restart_us != 0 && esp_timer_get_time() - s_cams_restart_us < CAMS_RESTART_BANNER_US)
    draw_working_banner("RESTARTING THE CAMERAS");
  draw_toast();
  if (s_dialog != DLG_NONE) draw_dialog();
  /* The software dim, last, over everything - it is the room going quiet,
   * not a layer of the interface. */
  if (s_dim_k > 0) scrim(0, 0, UI_W, UI_H, K_GROUND, s_dim_k);
  /* A called-off sleep's mark, leaving over the ground the scrim has made
   * of the picture, before the picture comes up (lift_at). */
  if (s_lift_mark > 0) draw_sleep_mark(s_lift_mark);
}

/* ------------------------------------------------------------------ */
/* Navigation                                                          */
/* ------------------------------------------------------------------ */

static void fire_shutter(void);
static void shutter_now(void);

/* MOTION_OPEN_MS and MOTION_BACK_MS are in ui_motion.h, included at the
 * top: the photograph screen's page step starts a move and is declared long
 * before this section. */


/**
 * A row becoming a screen.
 *
 * The row IS the screen's header, from the first frame.
 *
 * That sentence is the whole design and it took three wrong answers to find.
 * The first slid two finished frames past each other, which is all a
 * compositor can do, so the word on the card could not grow with it. The
 * second drew the move here and flew the word to where the title would be -
 * better, and still wrong, because for most of the move the screen was a
 * large empty rectangle of the pressed row's orange with a small label in the
 * corner of it, and a big flat field of accent is the loudest thing an
 * interface can put on a panel.
 *
 * What the reference actually does is simpler than either. The destination is
 * revealed INSIDE the growing card, cropped to it and anchored to its top
 * edge - so at the first frame the row's rectangle is filled with the top
 * 50 px of the screen it opens, which is that screen's header, with its title
 * in it. The header then rises and unrolls into the whole page. Nothing has
 * to travel and nothing has to be retypeset: the title was always in the
 * right place, because the card's top edge is where the header lives.
 *
 * Two things sell it:
 *
 *   the row's colour   washes off over the first third, so the card visibly
 *                      starts as the thing that was touched and becomes the
 *                      thing that was opened
 *   the list parts     everything above lifts and everything below drops, as
 *                      two rigid blocks on the card's own curve
 *
 * The blocks were staggered per row once. It tore: a near row starting before
 * a far one overtook it, so the card clipped the menu's own card and the gaps
 * between rows went uneven for the length of the move. A stagger is a
 * flourish and this is a single gesture; it moves as one thing now.
 *
 * The caller stashes the frame the card holds - see go() for why it cannot be
 * stashed here.
 */
/*
 * One frame of the open move, at phase `t` (0 = the row, 1 = the screen).
 *
 * Lifted out of the loop so the renderer can price it. A transition's cost is
 * not one number: this frame draws five sliding cards and a blit-plus-scrim
 * whose area grows from one row to the whole panel, so the last frame does
 * several times the work of the first. Time-based interpolation over a cost
 * curve like that is what "choppy" actually means - the frames are not late
 * on average, they are late at the end, and the end is where the eye is.
 */
/**
 * Draw something through a view: its own (0, 0) lands at canvas (dx, dy), and
 * only the canvas rectangle (cx, cy, cw, ch) is drawn. Nested inside the
 * current target's window, so it works on the whole canvas and on one tile
 * alike, and the drawing code needs to know nothing about either.
 */
static void draw_placed(void (*draw)(void), int dx, int dy, int cx, int cy, int cw, int ch) {
  const gfx_target_t *t = gfx_target();
  int x0 = cx > t->x0 ? cx : t->x0, y0 = cy > t->y0 ? cy : t->y0;
  int x1 = cx + cw < CV_X1(t) ? cx + cw : CV_X1(t);
  int y1 = cy + ch < CV_Y1(t) ? cy + ch : CV_Y1(t);
  if (x0 >= x1 || y0 >= y1) return;
  if (s_dl.rec) {
    /* Recording: the view becomes each command's shift and clip. */
    const int16_t sx = s_dl.sx, sy = s_dl.sy, cx0 = s_dl.cx0, cy0 = s_dl.cy0, cx1 = s_dl.cx1,
                  cy1 = s_dl.cy1;
    s_dl.sx = (int16_t)dx; s_dl.sy = (int16_t)dy;
    s_dl.cx0 = (int16_t)x0; s_dl.cy0 = (int16_t)y0; s_dl.cx1 = (int16_t)x1; s_dl.cy1 = (int16_t)y1;
    draw();
    s_dl.sx = sx; s_dl.sy = sy; s_dl.cx0 = cx0; s_dl.cy0 = cy0; s_dl.cx1 = cx1; s_dl.cy1 = cy1;
    return;
  }
  const gfx_target_t view = {cv_ptr(t, x0, y0), x0 - dx, y0 - dy, x1 - x0, y1 - y0, t->stride};
  gfx_target_view(&view);
  draw();
  gfx_target_view(NULL);
}

/* The screen inside the card, whichever it is, drawn as that screen. */
static void draw_card_screen(void) {
  const screen_t keep = s_screen;
  s_screen = s_anim.card;
  draw_screen();
  s_screen = keep;
}
/* The card as the picture of its screen taken at the start of the move. */
static void draw_stash_copy(void) { blit_rows(gfx_stash_px(), UI_W, 0, 0, UI_W, UI_H); }

/*
 * One frame of a row becoming a screen, or a screen becoming a row again.
 *
 * DRAWN, not composited. This used to blit the two ends of the move out of
 * retained copies in PSRAM - the menu from one, the arriving screen from
 * another - which cost a read of most of the screen on every frame, on the
 * bus that is this board's limit, and two whole renders plus a rotate before
 * the first frame could show. Now the menu's columns and the screen inside
 * the card are drawn with their own screen code through a moved, clipped
 * view (draw_placed), straight into the tile being rendered. Nothing is read
 * back, nothing is prepared, and a frame costs what its pixels cost to draw.
 */
/*
 * One frame of the start (#245), at `*ctx` ms from its first frame.
 *
 * Two clocks: ms from the first frame for the mark and the cells, and the
 * build's own `b` from the frame it began, in the full build's ms however
 * long this one runs (a finger shortens it, every beat in step). Pure:
 * everything it reads anim_tick() wrote before the frame, and a cell is
 * filled from st_fill[], never from the link.
 *
 * The last frame of the build is the menu, pixel for pixel: the rows at
 * rest, the card's face, its words in K_ACCENT_INK and the cells where
 * menu_words() puts the four-mark. host_preview checks it on both hands.
 */
static void render_start(void *ctx) {
  const int32_t ms = *(const int32_t *)ctx;
  const float b = s_anim.st_exit < 0 ? -1.0f
                                     : (float)(ms - s_anim.st_exit) * (float)MOTION_START_BUILD_MS /
                                           (float)start_build_ms();
  fill(0, 0, UI_W, UI_H, K_GROUND);

  int cx, cy, cw, ch;
  menu_rect(0, &cx, &cy, &cw, &ch);

  /* The mark: up out of the ground, and away again, lifting, as the build
   * starts. */
  float mk = span01((float)ms, 0.0f, (float)MOTION_START_MARK_IN_MS);
  int rise = 0;
  if (b >= 0.0f) {
    const float r = span01(b, 0.0f, (float)MOTION_START_RECEDE_MS);
    mk *= 1.0f - r;
    rise = lerpi(0, MOTION_START_RISE_PX, r);
  }
  const int mk8 = (int)(mk * 255.0f + 0.5f);
  if (mk8 > 0) odd_mark(-rise, fade_in(K_INK, mk8));

  /* Where the four are under the mark, and where the card's four-mark is. */
  const int g0 = 2 * ST_CELL0 + ST_GAP0;
  const int gx0 = UI_W / 2 - g0 / 2, gy0 = ST_MARK_Y + ST_MARK_H + ST_MARK_GAP;
  int gx1, gy1;
  card_mark_at(cx, cy, cw, &gx1, &gy1);

  /* The colour event, in two halves so the cells always stand out from what
   * is under them. First their box turns from the ground to the shade and
   * grows a gap's width out past the grid, while the cells stay cream: cream
   * on a pink frame. Then, on full pink, the cells turn to the card's ink.
   * The two never run at once, so cells and gaps never meet in one mauve.
   * Then the box travels out to the card and the cells to its four-mark. */
  const float gk = b >= 0.0f ? span01(b, 0.0f, (float)MOTION_START_INK_MS * 0.5f) : 0.0f;
  const float ck = b >= 0.0f ? span01(b, (float)MOTION_START_INK_MS * 0.5f, (float)MOTION_START_INK_MS) : 0.0f;
  const int gk8 = (int)(gk * 255.0f + 0.5f), ck8 = (int)(ck * 255.0f + 0.5f);
  const float tv = b >= 0.0f ? span01(b, (float)MOTION_START_TRAVEL_FROM_MS,
                                       (float)(MOTION_START_TRAVEL_FROM_MS + MOTION_START_TRAVEL_MS))
                             : 0.0f;
  const uint16_t gnd = mix_even(K_GROUND, K_ACCENT, gk8);
  int band_foot = 0; /* the band's lower edge; the rows stay under it */
  if (gk8 > 0) {
    /* The frame is whole before the travel starts (ui_motion.h), so the
     * travel always leaves from the padded box. */
    const int pad = lerpi(0, ST_GAP0, gk);
    /* #280: a band, not a box. It opens across the glass from the cells in
     * the first 2/5 of the travel and then climbs to the plate at full
     * width, over the mark; the box that grew to the plate on a diagonal
     * spent the middle of the build as a small card adrift on the page. */
    const float tw = span01(b, (float)MOTION_START_TRAVEL_FROM_MS,
                            (float)MOTION_START_TRAVEL_FROM_MS + 0.4f * (float)MOTION_START_TRAVEL_MS);
    const int fx = lerpi(gx0 - pad, cx, tw), fy = lerpi(gy0 - pad, cy, tv);
    const int fw = lerpi(g0 + 2 * pad, cw, tw), fh = lerpi(g0 + 2 * pad, ch, tv);
    int r = UI_R;
    if (r > fw / 2) r = fw / 2;
    if (r > fh / 2) r = fh / 2;
    round_rect(fx, fy, fw, fh, r, gnd);
    band_foot = fy + fh;
  }

  /* The five rows, wiped in where they stand behind a hard edge, the bottom
   * row first: they follow the band up the glass, and none shows above the
   * band's foot. They flew in from the right, top row first, and the band
   * crossed them half arrived (#280). Half the span is one row's wipe and
   * the other half the stagger between the first and the last. */
  if (b > (float)MOTION_START_ROWS_FROM_MS) {
    float t = (b - (float)MOTION_START_ROWS_FROM_MS) / (float)MOTION_START_ROWS_MS;
    if (t > 1.0f) t = 1.0f;
    const float travel = 0.5f, step = (1.0f - travel) / 4.0f;
    for (int i = 1; i < 6; i++) {
      float local = (t - step * (float)(5 - i)) / travel;
      if (local <= 0.0f) continue;
      if (local > 1.0f) local = 1.0f;
      int x, y, w, h;
      menu_rect(i, &x, &y, &w, &h);
      const int wipe = (int)(ease_ui(local) * (float)w);
      const int top = y > band_foot ? y : band_foot;
      if (wipe <= 0 || top >= y + h) continue;
      draw_placed(draw_menu, 0, 0, x, top, wipe > w ? w : wipe, y + h - top);
    }
  }
  const float wk = b >= 0.0f ? span01(b, (float)MOTION_START_WORDS_FROM_MS,
                                       (float)(MOTION_START_WORDS_FROM_MS + MOTION_START_WORDS_MS))
                             : 0.0f;
  if (wk > 0.0f) {
    menu_words(0, cx, cy, cw, ch, mix_even(K_ACCENT, K_ACCENT_INK, (int)(wk * 255.0f + 0.5f)), true, false);
  }

  /* The four, CAM1 top left. A filled cell is a camera that answered; an
   * outline in K_INK_QUIET one not yet heard; an outline in K_INK one given
   * up on at MOTION_START_WAIT_MS. Outlines land as the card's 3 px outline
   * cells, filled cells as its filled ones. */
  const int cell = lerpi(ST_CELL0, MZ_MARK_CELL, tv), gap = lerpi(ST_GAP0, MZ_MARK_GAP, tv);
  const int gx = lerpi(gx0, gx1, tv), gy = lerpi(gy0, gy1, tv);
  const int kl = lerpi(ST_KEY0, MZ_MARK_KEY, tv);
  const uint16_t ink = mix_even(K_INK, K_ACCENT_INK, ck8);
  const uint16_t quiet = mix_even(K_INK_QUIET, K_ACCENT_INK, ck8);
  const float slots = span01((float)ms, (float)MOTION_START_SLOTS_FROM_MS,
                             (float)(MOTION_START_SLOTS_FROM_MS + MOTION_START_SLOTS_IN_MS));
  const int slots8 = (int)(slots * 255.0f + 0.5f);
  const float lost_k = span01((float)ms, (float)MOTION_START_WAIT_MS,
                              (float)(MOTION_START_WAIT_MS + MOTION_START_MISSING_MS));
  for (int k = 0; k < 4; k++) {
    const float fk = start_cell_k(k, ms);
    if (fk <= 0.0f && slots8 <= 0) continue;
    const int x = gx + (k % 2) * (cell + gap), y = gy + (k / 2) * (cell + gap);
    const float lost = (s_anim.st_missing >> k) & 1u ? lost_k : 0.0f;
    const float edge = fk > lost ? fk : lost;
    /* On the ground, up through the greys; on the card's box, straight. */
    const int fk8 = (int)(fk * 255.0f + 0.5f);
    if (fk8 > 0) fill(x, y, cell, cell, gk8 == 0 ? fade_in(ink, fk8) : mix_even(gnd, ink, fk8));
    const uint16_t edge_ink = mix_even(quiet, ink, (int)(edge * 255.0f + 0.5f));
    const uint16_t line = gk8 == 0 ? fade_in(edge_ink, slots8) : mix_even(gnd, edge_ink, slots8);
    fill(x, y, cell, kl, line);
    fill(x, y + cell - kl, cell, kl, line);
    fill(x, y + kl, kl, cell - 2 * kl, line);
    fill(x + cell - kl, y + kl, kl, cell - 2 * kl, line);
  }
}

/*
 * The row move's curve at p, the card's progress toward the full screen (1)
 * from the row (0). Opening, p is the move's time; going back it is 1 - time.
 *
 * By hand the curve is applied to the time and flipped for the direction, so
 * a back move leaves fast and settles into the row. motion_by_hand(p) going
 * back would start dead and slam the card into the row at the end. Untouched,
 * smootherstep, which is symmetric and needs no flip.
 */
static float move_ease(float p) {
  if (!s_anim.by_hand) return ease_ui(p);
  return s_anim.opening ? motion_by_hand(p) : 1.0f - motion_by_hand(1.0f - p);
}

static void open_frame(int row, float t) {
  int rx, ry, rw, rh;
  menu_rect(row, &rx, &ry, &rw, &rh);
  /* The colour the card wears while the wash is on it: the pressed face on
   * the way in, the RESTING face on the way back - so the last frame of a
   * back move is the row as it will sit, and the settled menu that follows
   * changes nothing. It landed on the pressed colour before, and snapped. */
  const uint16_t tint = menu_face(row, s_anim.opening);

  const float e = move_ease(t);
  int ox = lerpi(rx, 0, e), oy = lerpi(ry, 0, e);
  int ow = lerpi(rw, UI_W, e), oh = lerpi(rh, UI_H, e);
  if (ox < 0) ox = 0;
  if (oy < 0) oy = 0;
  if (ow > UI_W - ox) ow = UI_W - ox;
  if (oh > UI_H - oy) oh = UI_H - oy;

  /*
   * The ground, only where it will still be ground.
   *
   * This cleared the whole canvas and then drew the growing card over most
   * of it. The card's rectangle is drawn whole by draw_card_screen() below,
   * so only the four bands round it need the ground - nothing at the start
   * of the move, everything but a shrinking frame as it goes.
   */
  fill(0, 0, UI_W, oy, K_GROUND);
  fill(0, oy + oh, UI_W, UI_H - oy - oh, K_GROUND);
  fill(0, oy, ox, oh, K_GROUND);
  fill(ox + ow, oy, UI_W - ox - ow, oh, K_GROUND);

  /*
   * The menu, parting - drawn through moved views of the menu's own drawing.
   *
   * Everything that is not the touched item is a rigid block: it translates
   * and nothing about it changes, so each block is the menu drawn with its
   * origin moved and clipped to where the block now is.
   *
   * Two columns, so two kinds of parting. Opening the card, the rows column
   * leaves as one block toward its own edge. Opening a row, the card leaves
   * toward ITS edge while the rows above lift and the rows below drop - the
   * list still parts around the row, and the card gets out of the way
   * sideways, which is the direction it has.
   */
  {
    int cx0, cy0, cw0, ch0;
    menu_rect(0, &cx0, &cy0, &cw0, &ch0);
    int r1x, r1y, r1w, r1h, r5x, r5y, r5w, r5h;
    menu_rect(1, &r1x, &r1y, &r1w, &r1h);
    menu_rect(5, &r5x, &r5y, &r5w, &r5h);
    (void)cx0; (void)cw0; (void)r1x; (void)r1w; (void)r1h; (void)r5x; (void)r5w;
    /* #280: one column, so one kind of parting. Everything above the touched
     * item lifts off the top and everything below it drops off the foot, the
     * plate with the rows above. Opening the plate, the five rows drop. */
    const int travel = (int)(e * (float)UI_H);
    const int top_h = ry - cy0;
    if (top_h > 0) draw_placed(draw_menu, 0, -travel, 0, cy0 - travel, UI_W, top_h);
    const int bot_y = ry + rh;
    const int bot_h = (r5y + r5h) - bot_y;
    if (bot_h > 0) draw_placed(draw_menu, 0, travel, 0, bot_y + travel, UI_W, bot_h);
    (void)ch0; (void)r1y;
  }

  /* The screen, drawn into the card and hung from its top edge: its row 0 at
   * the card's row oy, its columns where they are, cut to the card. */
  draw_placed(s_anim.snap ? draw_stash_copy : draw_card_screen, 0, oy, ox, oy, ow, oh);

  /*
   * The row's colour, washing off - and the row's own words with it.
   *
   * The first frame used to paint the card in the pressed colour and the
   * label was simply gone: it had been on the row and now the row was a
   * plate. The words are drawn over the wash in an ink that fades with it,
   * so they dissolve into the screen arriving beneath them. On the way back
   * they condense out of it, in the resting ink, onto the resting face.
   *
   * By hand the card outruns the clock: on the move's time the wash would
   * still sit on a card 71 % of the way out, and a back move would land and
   * then turn back into a row. So it follows the card. On an open it is gone
   * by the time the card is halfway out: a fifth, as on the untouched move,
   * was two frames on the fast start of the curve, and the pink cut out.
   * Going back it condenses over the card's last fifth, where the curve is
   * slow, and is whole on the frame the card lands.
   */
  const float wash = 1.0f - (s_anim.by_hand ? span01(e, 0.0f, s_anim.opening ? 0.5f : 0.22f)
                                            : span01(t, 0.0f, 0.34f));
  if (wash > 0.01f) {
    const int k = (int)(wash * 255.0f);
    scrim(ox, oy, ow, oh, tint, k);
    menu_words(row, rx, ry, rw, rh, mix(tint, menu_ink(row, s_anim.opening), k), true, true);
  }

  cut_corners(ox, oy, ow, oh, (float)UI_R * (1.0f - e), K_GROUND);

  /* The rest of an undim or a wake, carried by the move (go()): over
   * everything, as draw_screen() lays the dim. */
  if (s_anim.scrim_k > 0) scrim(0, 0, UI_W, UI_H, K_GROUND, s_anim.scrim_k);
}

static void open_anim(int row, bool opening, screen_t card, int ms) {
  anim_start_open(row, opening, card, ms);
}

/** Which menu row leads to `s`, or -1 if none does. */
static int menu_item_of(screen_t s) {
  for (int i = 0; i < 6; i++) {
    if (MENU_DEST[i] == s) return i;
  }
  return -1;
}

/*
 * Going somewhere, and the motion that says so.
 *
 * Two sentences, and which one is true depends on what you touched:
 *
 *   you opened this row          the screen unfolds out of the row
 *   you went one level deeper    the screen pushes in from the right
 *
 * The first is the better sentence wherever it is available, because the menu
 * is a list of things that open rather than a stack of screens: the row you
 * touched becomes the thing you are looking at, and going back puts it away
 * where you found it. The push is what is left over - the moves between
 * screens with no row behind them - and it carries the tree's one direction,
 * deeper is rightward.
 *
 * A dissolve would say neither. It says "this changed", which is all it can
 * say, and on a device with one screen and no window chrome the thing you
 * most need to know is where you are and how to get back.
 */
/*
 * Whether the scrim on the glass is on its way off: a lift running, or the
 * stage back to AWAKE with no sleep pending while a scrim is still drawn - a
 * press on a dimmed or a sleeping screen, which this pass would answer with
 * a lift. power_activity() sets the stage on the task that saw the press,
 * before the key reaches this one.
 */
static bool scrim_leaving(void) {
  if (s_lift_us != 0) return true;
  if (s_dim_k <= 0 && s_lift_mark <= 0) return false;
  power_state_t p;
  power_get(&p);
  return p.stage == POWER_AWAKE && !power_sleep_pending();
}

/*
 * A pending move takes the scrim at `k`, to finish over `ms` of the move,
 * and nothing else lifts it: the pass skips lift_step while a move runs. Only
 * a row move draws it (open_frame); a slide carries its scrim in the
 * snapshot. Never lowers what the move already carries.
 */
static void move_takes_scrim(int k, int32_t ms) {
  s_lift_us = 0;
  s_dim_k = 0;
  s_lift_mark = 0;
  if (s_anim.kind != ANIM_OPEN || k <= s_anim.scrim0) return;
  s_anim.scrim0 = k;
  s_anim.scrim_k = k;
  s_anim.scrim_ms = ms;
}

static void go(screen_t s, int ms) {
  if (s == SCR_GALLERY) gallery_refresh();
  if (s == SCR_CONNECTION) wifi_saved_refresh(); /* before the move draws it */
  /* The panes' settling clock: see SH_SETTLE_US. */
  if (s == SCR_SHOOT && s_screen != SCR_SHOOT) s_shoot_since_us = esp_timer_get_time();
  if (s_screen == SCR_PHOTO && s != SCR_PHOTO) photo_release();

  const screen_t from = s_screen;
  /* LOOK opened from the finder returns to the finder: that is a step back
   * too, and the slide has to say so. */
  const bool back = SCREEN_PARENT[from] == s || (from == SCR_LOOK && s == SCR_SHOOT) ||
                    (from == SCR_PHOTO && s == SCR_SHOOT && s_review_from_shot);
  /* The row this move is about: the one being opened, or the one being put
   * back. Either way it is the menu row for whichever end is not the menu. */
  const int row = from == SCR_MENU ? menu_item_of(s) : (back && s == SCR_MENU ? menu_item_of(from) : -1);

  const bool opening = from == SCR_MENU;

  /* Read before the leaving screen is drawn: it goes into the snapshot with
   * the scrim the glass is showing. */
  const bool leaving = scrim_leaving();

  /*
   * A row move is drawn from state and needs nothing prepared: its first
   * frame follows the release by one pass. The push between two screens
   * with no row behind them still composites, so it gets the screen being
   * left into the canvas - while s_screen still names it and the pressed
   * control is still pressed - and the snapshot it starts from.
   */
  if (row < 0) {
    gfx_render_canvas(render_screen, NULL);
    gfx_snapshot();
  }

  /*
   * A scrim on its way off ends here, and the move carries what is left of
   * it. The pass skips lift_step while a move runs, so a lift left going
   * would land after the move as one step, and a lift started on this pass
   * would draw the landed frame dark and cut on the next.
   *
   * The slide carries it in its snapshot: the leaving screen was drawn above
   * with the scrim, the arriving one is drawn clear below. The row move has
   * no snapshot - open_frame() draws the menu and the card from state - so it
   * takes the level as s_anim.scrim0 and finishes it over MOTION_UNDIM_MS
   * (MOTION_WAKE_MS from darker than a dim: a wake) through s_anim.scrim_k.
   * A dim still arriving or a sleep winding down keeps its scrim.
   */
  const int carry = leaving ? s_dim_k : 0;
  if (leaving) {
    s_lift_us = 0;
    s_dim_k = 0;
    s_lift_mark = 0;
  }

  if (from == SCR_LOOK && s != SCR_LOOK) s_look_from_shoot = false;
  if (from == SCR_PHOTO && s != SCR_PHOTO) s_review_from_shot = false;
  s_screen = s;
  s_pressed = -1;

  if (row >= 0) {
    /* Inside the card: the screen arriving when a row opens, the screen being
     * left when it closes. */
    open_anim(row, opening, opening ? s : from, ms);
    if (carry > 0) move_takes_scrim(carry, carry > DIM_SCRIM_K ? MOTION_WAKE_MS : MOTION_UNDIM_MS);
  } else {
    /* Beside the parent, not out of a row: the drawn slide (anim_start_slide).
     * The leaving screen is on the canvas and in the snapshot from above. */
    anim_start_slide(s, !back, ms);
  }
}

static void go_back(void) {
  /* One level up, deterministically. Back on the viewfinder and back on the
   * menu both land on the menu, which is the camera's home. Two routes
   * remember where they came from, and both go back to the finder: LOOK
   * opened off the finder's own bar, and the review after a shot. */
  if ((s_screen == SCR_LOOK && s_look_from_shoot) || (s_screen == SCR_PHOTO && s_review_from_shot)) {
    go(SCR_SHOOT, MOTION_BACK_MS);
    return;
  }
  go(SCREEN_PARENT[s_screen], MOTION_BACK_MS);
}

/* Number of focusable items on a screen. */
static int item_count(screen_t s) {
  switch (s) {
    case SCR_MENU: return 6;
    case SCR_SHOOT: return 3;
    /* The TARGET row is the last band, so WIGGLE simply stops short of it
     * and every index below keeps its meaning in both modes. */
    case SCR_LOOK: return mode_is_quad() ? LK_IT_COUNT : LK_IT_TARGET;
    case SCR_GALLERY: return gallery_pages() > 1 ? 8 : GALLERY_PAGE;
    case SCR_PHOTO: return 3;
    case SCR_SETTINGS: return settings_rows();
    case SCR_DISPLAY: return DSP_IT_COUNT;
    case SCR_CONNECTION: return CN_IT_COUNT;
    case SCR_SOUND: return SN_IT_COUNT;
    case SCR_STORAGE: return ST_IT_COUNT;
    case SCR_POWER: return PW_IT_COUNT;
    case SCR_STATUS: {
      const int n = conditions_count();
      int count = 0;
      for (int k = 0; k < sts_action_count(); k++)
        if (sts_action_y(n < 6 ? n : 6, k) >= 0) count++;
      return count;
    }
    default: return 0;
  }
}

/* ------------------------------------------------------------------ */
/* Hit testing                                                         */
/* ------------------------------------------------------------------ */

static bool in(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static int hit_dialog(int x, int y) {
  dlg_spec_t d;
  dialog_spec(&d);
  const bool sub = d.sub != NULL;
  for (int i = 0; i < 2; i++) {
    if (in(x, y, DLG_ROW_X, DLG_ROW_Y(sub, i), DLG_ROW_W, DLG_ROW_H)) return dlg_item_at(i);
  }
  return -1;
}

/*
 * The header band. The whole of it goes back - a band is a bigger target
 * than any button - except the page pair on the gallery, whose targets run
 * the band's full height and split down the gap between them, with half a
 * cluster gap of slop on either side so a thumb landing on a bevel turns the
 * page rather than leaving the screen.
 */
static int hit_header(screen_t s, int x) {
  if (hd_paging(s)) {
    const int px = hd_prev_x(), nx = hd_next_x();
    const int lo = (px < nx ? px : nx), hi = (px < nx ? nx : px) + HD_BTN_W;
    if (x >= lo - HD_BTN_GAP / 2 && x < hi + HD_BTN_GAP / 2) {
      const int split = lo + HD_BTN_W + G_PG_GAP / 2;
      const int left_item = px < nx ? G_IT_PREV : G_IT_NEXT;
      const int right_item = px < nx ? G_IT_NEXT : G_IT_PREV;
      return x < split ? left_item : right_item;
    }
  }
  return IT_BACK;
}

/* A drawn button, its slop, and the run from it to the hand's edge: on the
 * two screens whose chrome sits on picture, the margin outside the button is
 * a target too, because nothing else is there. */
static bool hit_hand_button(int x, int y, int bx, int by, int bw, int bh) {
  if (in(x, y, bx - HIT_SLOP, by - HIT_SLOP, bw + 2 * HIT_SLOP, bh + 2 * HIT_SLOP)) return true;
  if (y < by - HIT_SLOP || y >= by + bh + HIT_SLOP) return false;
  return s_right_hand ? x >= bx + bw : x < bx;
}

/*
 * A control drawn dead takes no press: no launch shade under the finger and
 * no tick, because the shade says the camera is about to do it. The release
 * still answers, with the toast that says why. SEND TO ROLL off a Roll is the
 * one: it showed the shade and ticked, then refused.
 */
static bool press_dead(int item) {
  return s_dialog == DLG_NONE && s_screen == SCR_PHOTO && item == P_IT_ROLL && !roll_state_active();
}

static int hit_test(int x, int y) {
  /* A dialog takes every press on the glass, wherever it lands. One line
   * here rather than a guard on every control, because a guard that has to be
   * remembered on every new control is a guard that will be forgotten on
   * one. */
  if (s_dialog != DLG_NONE) return hit_dialog(x, y);

  switch (s_screen) {
    case SCR_MENU:
      /* From menu_rect(), the same function that drew them: the card and the
       * five rows are different sizes now and a fixed W/H hit map would land
       * a press on the wrong one. */
      for (int i = 0; i < 6; i++) {
        int tx, ty, tw, th;
        menu_rect(i, &tx, &ty, &tw, &th);
        if (in(x, y, tx, ty, tw, th)) return i;
      }
      return -1;

    case SCR_SHOOT:
      /* The plate, its slop, and the corner beyond it to the hand's edge:
       * every part of that looks pressable because it is, and the picture
       * under it is the one part of the finder nobody frames with. */
      if (hit_hand_button(x, y, sh_back_x(), SH_BACK_Y, SH_BACK_W, SH_BACK_H)) return SH_IT_BACK;
      /* The view button, at the far top corner. */
      if (in(x, y, sh_view_x(), SH_VIEW_Y, SH_VIEW_W, SH_VIEW_H)) return SH_IT_VIEW;
      /* The decisions group on the bar, as one control. Its extent was set
       * by the draw. */
      if (y >= UI_H - SH_LOOK_HIT_H && x >= s_sh_set_x0 && x < s_sh_set_x1) return SH_IT_LOOK;
      /* The timer panel, in the same 52 px band and out to the hand's edge:
       * the margin beyond it is nothing else's. */
      if (y >= UI_H - SH_LOOK_HIT_H && (s_right_hand ? x >= s_sh_set_x1 : x < s_sh_set_x0))
        return SH_IT_TIMER;
      /* A dead pane's button, on the panes the draw put one on: the face
       * only, from the layout the draw used. */
      for (int i = 0; i < 4; i++) {
        if (!(s_sh_dead & (1u << i))) continue;
        int ly, bx, by;
        sh_dead_layout(i, &ly, &bx, &by);
        if (in(x, y, bx, by, SH_DEAD_BTN_W, SH_DEAD_BTN_H)) return SH_IT_PANE0 + i;
      }
      return -1;

    case SCR_PHOTO: {
      if (hit_hand_button(x, y, hd_btn_x(), HD_BTN_Y, HD_BTN_W, HD_BTN)) return IT_BACK;
      /* The same PH_BTN_Y/PH_BTN_W the draw uses. */
      const int cx = ph_col_x();
      if (in(x, y, cx, PH_BTN_Y(0), PH_BTN_W, PH_BTN_H)) return P_IT_DELETE;
      if (in(x, y, cx, PH_BTN_Y(1), PH_BTN_W, PH_BTN_H)) return P_IT_ROLL;
      if (in(x, y, cx, PH_BTN_Y(2), PH_BTN_W, PH_BTN_H)) return P_IT_FAV;
      if (in(x, y, cx, PH_PN_Y, PH_PN_W, PH_PN_H)) return P_IT_PREV;
      if (in(x, y, cx + PH_PN_W + PH_BTN_GAP, PH_PN_Y, PH_PN_W, PH_PN_H)) return P_IT_NEXT;
      return -1;
    }

    default: break;
  }

  /* Every other screen has the standard header, and the whole of it goes
   * back: a 26 px chevron is a smaller target than a thumb is wide. The
   * gallery's page pair is the exception, and hit_header() carries it. */
  if (y < HEAD_H) return hit_header(s_screen, x);

  switch (s_screen) {
    case SCR_LOOK: {
      /* The same three helpers the drawing uses, so a block moved there moves
       * here. This screen has had a hit map outlive its layout twice. */
      const bool quad = mode_is_quad();

      /* The picker, at the hero card's foot on the hand's side. */
      const int by = lk_pick_y(quad);
      if (in(x, y, lk_prev_x(), by, LK_PICK_BTN, LK_PICK_BTN)) return LK_IT_PREV;
      if (in(x, y, lk_next_x(), by, LK_PICK_BTN, LK_PICK_BTN)) return LK_IT_NEXT;

      /* The columns under it, in the order the draw put them. With no flash
       * there are two and no FLASH item can be hit. */
      const int ty = lk_trio_y(quad) + LK_CAP_H;
      static const int BASE[3] = {LK_IT_MODE, LK_IT_FLASH, LK_IT_COLOR};
      static const int COUNT[3] = {2, 3, 2};
      if (y >= ty && y < ty + LK_CTL_H) {
        for (int c = 0; c < lk_cols(); c++) {
          const int g = lk_group_of_col(c);
          const int cx = lk_col_x(c);
          const int cw = lk_col_w() / COUNT[g];
          for (int i = 0; i < COUNT[g]; i++) {
            if (in(x, y, cx + i * cw, ty, cw, LK_CTL_H)) return BASE[g] + i;
          }
        }
      }

      /* And the target row, in QUAD. */
      if (quad) {
        const int gy = lk_tgt_y(quad) + LK_CAP_H;
        if (y >= gy && y < gy + LK_CTL_H) {
          const int cw = LK_W / 5;
          for (int i = 0; i < 5; i++) {
            if (in(x, y, PAGE_M + i * cw, gy, cw, LK_CTL_H)) return LK_IT_TARGET + i;
          }
        }
      }
      return -1;
    }
    case SCR_GALLERY: {
      if (gallery_total() == 0) return -1;
      for (int i = 0; i < GALLERY_PAGE; i++) {
        int gx, gy;
        gal_origin(i, &gx, &gy);
        /* The tile itself: the facts are on it now, not in a strip under it. */
        if (in(x, y, gx, gy, G_TILE_W, G_TILE_H)) return i;
      }
      /* PREV and NEXT are in the header and were tested above, before the
       * band's own back target. */
      return -1;
    }
    case SCR_SETTINGS: {
      const int rows = settings_rows();
      for (int i = 0; i < rows; i++)
        if (in(x, y, LIST_X, LIST_Y + i * ROW_H, LIST_W, ROW_H)) return i;
      return -1;
    }

    case SCR_DISPLAY: {
      /* The same table the draw walks, and the same cw arithmetic
       * draw_segments() uses, so a band with five segments is tested at five
       * segments rather than at the three the old literal assumed. */
      for (int r = 0; r < DSP_ROWS; r++) {
        const int by = DSP_BAND_Y(r);
        if (y < by || y >= by + DSP_BAND_H) continue;
        const int cw = DSP_W / DSP_ROW[r].count;
        for (int i = 0; i < DSP_ROW[r].count; i++) {
          if (in(x, y, DSP_X + i * cw, by, cw, DSP_BAND_H)) return DSP_ROW[r].base + i;
        }
      }
      return -1;
    }
    case SCR_SOUND: {
      /* The picker's buttons before the row they sit in, or the row would
       * swallow them. The rest of row 0 is not a target - the row is a label
       * and a value, and only the arrows do anything. */
      const int by = sn_btn_y();
      if (in(x, y, sn_prev_x(), by, SN_BTN, SN_BTN)) return SN_IT_PREV;
      if (in(x, y, sn_next_x(), by, SN_BTN, SN_BTN)) return SN_IT_NEXT;
      if (in(x, y, LIST_X, LIST_Y + ROW_H, LIST_W, ROW_H)) return SN_IT_SHUTTER;
      if (in(x, y, LIST_X, LIST_Y + 2 * ROW_H, LIST_W, ROW_H)) return SN_IT_BUTTON;
      for (int i = 0; i < 3; i++)
        if (in(x, y, sn_vol_seg_x(i), sn_vol_band_y(), sn_vol_seg_w(), SN_VOL_H))
          return SN_IT_VOL + i;
      return -1;
    }
    case SCR_STORAGE:
      /* Rows 0..2 are readings and take no press. The two that act are drawn
       * at 3 and 4, so the item number is the row minus three - one place, so
       * the draw and the hit test cannot disagree about which of two
       * destructive rows was pressed. */
      for (int i = 0; i < ST_IT_COUNT; i++)
        if (in(x, y, LIST_X, ST_ACT_Y(i), LIST_W, ROW_H)) return i;
      return -1;

    case SCR_STATUS: {
      const int n = conditions_count();
      for (int k = 0; k < sts_action_count(); k++) {
        const int ay = sts_action_y(n < 6 ? n : 6, k);
        if (ay >= 0 && in(x, y, LIST_X, ay, LIST_W, ROW_H - ROW_GAP)) return k;
      }
      return -1;
    }

    case SCR_CONNECTION:
      if (in(x, y, LIST_X, CN_TZ_Y, CN_TZ_BTN, CN_TZ_H)) return CN_IT_TZ_MINUS;
      if (in(x, y, LIST_X + LIST_W - CN_TZ_BTN, CN_TZ_Y, CN_TZ_BTN, CN_TZ_H)) return CN_IT_TZ_PLUS;
      return -1;

    case SCR_POWER:
      for (int i = 0; i < PW_IT_COUNT; i++)
        if (in(x, y, LIST_X, LIST_Y + i * ROW_H, LIST_W, ROW_H)) return i;
      return -1;

    default: return -1;
  }
}

/* ------------------------------------------------------------------ */
/* Activation                                                          */
/* ------------------------------------------------------------------ */

static void dialog_commit(void) {
  const dialog_t d = s_dialog;
  s_dialog = DLG_NONE;
  switch (d) {
    case DLG_RESTART:
      config_save();
      /* What the camera is doing, not a farewell. It said GOOD NIGHT and
       * then came straight back up, which reads as a shutdown that failed. */
      ui_render(render_restarting, NULL);
      vTaskDelay(pdMS_TO_TICKS(MOTION_RESTARTING_MS));
      power_down_anim();
      esp_restart();
      break;
    case DLG_DELETE: {
      char dir[128];
      snprintf(dir, sizeof dir, "%s/%s", CAPTURES_DIR, s_photo_id);
      /* Unlinking four JPEGs and a META.JSON is a card operation like any
       * other and went through no arbiter at all - so a delete could land in
       * the middle of a capture writing to the same directory tree. Same 2 s
       * budget as the gallery; on a timeout nothing is deleted and the
       * screen does not move, which is the only safe answer for an
       * irreversible operation. */
      if (!ui_card_take(2000)) {
        toast("Card busy. Try again");
        audio_warning();
        break;
      }
      /* Queue first, files second, as Delete All does: a job left behind
       * re-reads a missing asset to the retry cap and parks FAILED. */
      upload_queue_forget(s_photo_id);
      /* Into the trash, not gone: thirty seconds of UNDO on the toast. A
       * rename that fails (a card with no room for a folder entry) falls
       * back to the delete it always was. */
      const bool trashed = storage_capture_trash(s_photo_id) == ESP_OK;
      if (!trashed) storage_capture_delete(dir);
      storage_release(STORAGE_USER_UI);
      if (trashed) {
        snprintf(s_undo_id, sizeof s_undo_id, "%s", s_photo_id);
        s_undo_ms = s_photo_ms;
        s_undo_until_us = esp_timer_get_time() + (int64_t)MOTION_UNDO_MS * 1000;
      }
      photo_release();
      /* Told, not discovered, and before the refresh: the gallery's order
       * index still names this capture, and the only other way it would find
       * out is a tile failing to open its META.JSON - which costs a full walk
       * of the card. Non-blocking; the gallery task does the work. */
      gallery_note_removed(s_photo_id);
      gallery_refresh();
      toast(trashed ? "Deleted.  TAP TO UNDO" : "Deleted");
      s_toast_long = trashed;
      /* The review after a shot ends where it started, on the finder, with
       * the same thirty seconds of UNDO. */
      go(s_review_from_shot ? SCR_SHOOT : SCR_GALLERY, MOTION_BACK_MS);
      return;
    }
    case DLG_DELETE_ALL:
      /* Runs on the gallery task, not here. This handler is the UI task
       * inside a touch handler: deleting 500 folders on it would freeze the
       * screen for the whole minute it takes, and the shutter with it. The
       * gallery task takes the card in bursts and yields per folder, so a
       * photograph taken during the wipe still wins. */
      gallery_delete_all();
      toast("Deleting photos");
      break;
    case DLG_FORMAT: {
      /* On this task, behind the working banner: a format is a few seconds,
       * and the card is locked for all of them - the gallery, the upload
       * worker and a capture all wait, which is the one correct order for
       * an operation that removes what they would be reading. */
      if (!ui_card_take(5000)) {
        toast("Card busy. Try again");
        audio_warning();
        break;
      }
      s_formatting = true;
      ui_render(render_screen, NULL);
      const esp_err_t err = storage_format();
      s_formatting = false;
      storage_release(STORAGE_USER_UI);
      gallery_refresh();
      if (err == ESP_OK) {
        audio_done();
        toast("Card formatted");
      } else {
        audio_warning();
        toast("The card could not be formatted");
      }
      break;
    }
    case DLG_FACTORY:
      ui_render(render_restarting, NULL);
      factory_reset_erase();
      vTaskDelay(pdMS_TO_TICKS(MOTION_RESTARTING_MS));
      power_down_anim();
      esp_restart();
      break;
    case DLG_WELCOME:
    case DLG_UPDATED:
      /* Read, and dismissed. These two fell through to the default and
       * GOT IT on the first-start note toasted the shutdown line. */
      break;
    default:
      /* DLG_NONE: nothing was asked, so nothing is said. */
      break;
  }
  ui_render(render_screen, NULL);
}

static void activate(int item) {
  if (s_dialog != DLG_NONE) {
    if (item == 1) dialog_commit();
    else {
      s_dialog = DLG_NONE;
      ui_render(render_screen, NULL);
    }
    return;
  }

  if (item == IT_BACK) { go_back(); return; }

  switch (s_screen) {
    case SCR_MENU:
      if (item >= 0 && item < 6) {
        s_focus[SCR_MENU] = item;
        go(MENU_DEST[item], MOTION_OPEN_MS);
      }
      return;

    case SCR_SHOOT:
      if (item == SH_IT_BACK) { go_back(); return; }
      if (item == SH_IT_LOOK) {
        s_look_from_shoot = true;
        go(SCR_LOOK, MOTION_OPEN_MS);
        return;
      }
      if (item == SH_IT_TIMER) {
        /* OFF and 10 S, nothing else, and no toast: the panel's own words
         * change under the thumb. Turned off while it counts is a cancel,
         * said the way every other cancel is. */
        s_timer_on = !s_timer_on;
        if (!s_timer_on) timer_cancel("Timer cancelled");
        break;
      }
      if (item == SH_IT_VIEW) {
        /* The next view, and no toast: the button's own words change. The
         * last measurement is dropped so a stale box is not drawn on a view
         * that has not measured yet. */
        cfg_set_str("shoot.finder", FINDER_WORDS[(finder_view() + 1) % 3]);
        s_fm.valid = false;
        break;
      }
      if (item >= SH_IT_PANE0 && item < SH_IT_PANE0 + 4) {
        /* A press that beat the repaint which took the button away: the
         * count is cancelled, as a tap on the picture would, and nothing is
         * cycled. */
        if (timer_counting()) {
          timer_cancel("Timer cancelled");
          return;
        }
        cams_restart();
        return;
      }
      break;

    case SCR_LOOK:
      if (item < LK_IT_FLASH) {
        cfg_set_str("mode", item == 1 ? "quad" : "wiggle");
        toast(item == 1 ? "QUAD" : "WIGGLE");
        /* WIGGLE has fewer items than QUAD, so a focus parked on the TARGET
         * row has just stopped existing. Left alone it draws nowhere and the
         * next key press acts on nothing. */
        if (s_focus[SCR_LOOK] >= item_count(SCR_LOOK)) s_focus[SCR_LOOK] = 0;
      } else if (item < LK_IT_PREV) {
        /* Never reached with no flash: the column is not drawn or hit. */
        if (capture_has_flash()) cfg_set_str("shoot.flashMode", FLASH_ORDER_BY_INDEX[item - LK_IT_FLASH]);
      } else if (item <= LK_IT_NEXT) {
        look_step(item == LK_IT_NEXT ? 1 : -1);
      } else if (item < LK_IT_TARGET) {
        look_set_mono(item == LK_IT_COLOR + 1);
        toast(item == LK_IT_COLOR + 1 ? "B&W" : "COLOUR");
      } else if (item < LK_IT_COUNT) {
        /* Which camera the next look lands on. Nothing is written here: it
         * changes what the picker above is describing, and pressing it must
         * not overwrite four slots by itself. The item is a drawn position;
         * the value is what that position means for this hand. */
        s_look_target = lk_target_of_seg(item - LK_IT_TARGET);
      }
      break;

    case SCR_GALLERY:
      if (item == G_IT_PREV) { gallery_turn(-1); break; }
      if (item == G_IT_NEXT) { gallery_turn(1); break; }
      if (item >= 0 && item < GALLERY_PAGE) {
        const gallery_item_t *slots = gallery_slots();
        if (slots[item].state == TILE_EMPTY) break;
        /* The card was busy, so nothing was decoded. Stay on the gallery and
         * say why rather than opening an empty photograph screen that looks
         * like a lost capture. */
        if (!photo_open(&slots[item])) {
          toast("Card busy. Try again");
          audio_warning();
          break;
        }
        s_focus[SCR_PHOTO] = P_IT_DELETE;
        go(SCR_PHOTO, MOTION_OPEN_MS);
        return;
      }
      break;

    case SCR_PHOTO:
      if (item == P_IT_DELETE) {
        dialog_open(DLG_DELETE);
      } else if (item == P_IT_FAV) {
        photo_toggle_favourite();
      } else if (item == P_IT_ROLL) {
        photo_send_to_roll();
      } else if (item == P_IT_PREV || item == P_IT_NEXT) {
        photo_step(item == P_IT_NEXT ? 1 : -1);
      }
      break;

    case SCR_SETTINGS:
      if (item >= 0 && item < settings_rows()) { go(SET_DEST[item], MOTION_OPEN_MS); return; }
      break;

    case SCR_DISPLAY: {
      /* One table again, and one write. The setting each row owns is named
       * beside the row rather than in a chain of index ranges here, so the
       * four cannot get out of step with the four bands that were drawn. */
      static const char *const DSP_PATH[DSP_ROWS] = {"body.autoDimS", "body.sleepS",
                                                     "shoot.displayAfterShotS",
                                                     "body.camIdleTimeoutS"};
      for (int r = 0; r < DSP_ROWS; r++) {
        const int rel = band_rel(item, DSP_ROW[r].base, DSP_ROW[r].count);
        if (rel < 0) continue;
        cfg_set_int(DSP_PATH[r], DSP_ROW[r].values[rel]);
        break;
      }
      break;
    }

    case SCR_SOUND:
      if (item == SN_IT_PREV || item == SN_IT_NEXT) snd_step(item == SN_IT_NEXT ? 1 : -1);
      else if (item == SN_IT_SHUTTER)
        cfg_set_bool("body.sounds.save", !config_bool("body.sounds.save", true));
      else if (item == SN_IT_BUTTON)
        cfg_set_bool("body.sounds.ui", !config_bool("body.sounds.ui", true));
      else if (item >= SN_IT_VOL && item < SN_IT_COUNT)
        cfg_set_int("shoot.volume", VOL_LEVEL[item - SN_IT_VOL]);
      break;

    case SCR_STORAGE:
      /* Both go through the same confirm as FORMAT and RESTART: focus starts
       * on CANCEL, and the go button is the destructive one. A wipe already
       * running takes neither press - there is nothing useful a second
       * DELETE ALL could mean. */
      if (gallery_deleting()) break;
      if (item == ST_IT_DELETE_ALL) {
        if (gallery_media_count() <= 0) {
          toast("No photos on the card");
          break;
        }
        dialog_open(DLG_DELETE_ALL);
      }
      if (item == ST_IT_FORMAT) {
        if (!sd_status()->present) {
          toast("No card in the slot");
          break;
        }
        dialog_open(DLG_FORMAT);
      }
      break;

    case SCR_CONNECTION:
      if (item == CN_IT_TZ_MINUS || item == CN_IT_TZ_PLUS) {
        clock_set_offset(clock_offset_min() + (item == CN_IT_TZ_PLUS ? 30 : -30));
      }
      break;

    case SCR_STATUS:
      if (item == STS_IT_REMEASURE) {
        /* Clear the result; the next photograph measures, exactly as the first
         * did. The condition comes back on the next scan, which is the
         * screen's own way of saying it took. */
        cfg_set_bool("body.calibration.done", false);
        toast("The next photo measures the cameras");
      }
      if (item == STS_IT_RESTART_CAMS) cams_restart();
      break;

    case SCR_POWER:
      if (item == PW_IT_RESTART) { s_dialog = DLG_RESTART; s_dlg_focus = 0; break; }
      if (item == PW_IT_SHUTDOWN) toast("Hold the power slide to switch off");
      if (item == PW_IT_RESET) { s_dialog = DLG_FACTORY; s_dlg_focus = 0; break; }
      break;

    default: break;
  }

  s_pressed = -1;
  ui_render(render_screen, NULL);
}

/* ------------------------------------------------------------------ */
/* The shutter                                                         */
/* ------------------------------------------------------------------ */

/**
 * One shutter, whichever thing pressed it.
 *
 * The physical key fires on SHOOT and on the untouched review after a shot
 * (handle_button). Anywhere else it opens the finder first. The capture strip
 * reports a running capture over whatever is on the glass. With TIMER 10 S on
 * the bar the press starts the count instead, and the count's end is the
 * capture (timer_poll).
 */
static void fire_shutter(void) {
  if (s_timer_end_us != 0) {
    /* Any press while the timer runs is "no". key_acts() says it first;
     * this keeps a second count from starting over the first. */
    timer_cancel("Timer cancelled");
    return;
  }
  if (s_timer_on) {
    s_timer_end_us = esp_timer_get_time() + (int64_t)TIMER_S * 1000000;
    s_timer_last_s = TIMER_S;
    s_timer_last_q = TIMER_S * 4;
    /* The count's ticks are UI sounds: SOUND's UI OFF silences them too. */
    if (config_bool("body.sounds.ui", true)) audio_tick();
    ui_render(render_screen, NULL);
    return;
  }
  shutter_now();
}

/* The capture itself, with no timer in front of it: a press with the timer
 * off, the count reaching zero, and the press queued behind a save. The
 * report still up is acknowledged here, on the capture path, whichever of
 * the three it is. */
static void shutter_now(void) {
  /*
   * The shutter sound is the capture's, not the key's: it plays only once the
   * pipeline has taken the press (LAND, ui_motion.h). It used to play first,
   * so a refused press sounded like a photograph and then warned, and a press
   * queued behind a save played two shutters for one picture. Refused: the
   * warning alone. Queued: silent now, one shutter when it fires (ui_pass
   * calls back in here). Ignored: silent.
   */
  if (capture_stage() == CAPTURE_DONE) {
    /* The last report is still up (AFTER SHOT is 2 s by default). It is
     * acknowledged here, before the next request: capture.c goes from DONE
     * straight to TRIGGERING, ui_pass never sees IDLE in between, and a
     * stale s_shot_seen_us made the next report play no sound and open no
     * review. */
    capture_ack();
    s_shot_seen_us = 0;
    s_shot_hold = false;
  }
  if (capture_request("shutter")) {
    if (config_bool("body.sounds.save", true)) audio_shutter();
    /* The undo toast belongs to the photograph before; it does not sit over
     * the finder through the next ones. The undo itself runs out on its own
     * clock, as it would have. */
    if (s_toast_long) {
      s_toast[0] = '\0';
      s_toast_long = false;
    }
  } else {
    if (fw_update_busy() || maint_active()) {
      /* The shutter waits for the update: capture.c refuses while a session
       * is open, and maintenance holds the capture lock (#242). Said, because
       * a silent shutter reads as broken. */
      toast("Updating. Keep the camera on.");
      audio_warning();
      klog("P4", "shutter refused - an update is running");
      ui_render(render_screen, NULL);
    } else if (!capture_ready()) {
      /* Not "a capture is already running", which is what this used to say to
       * a body whose capture pipeline never started (#210). */
      toast("Cameras did not start. Restart KINO");
      audio_warning();
      klog("P4", "shutter refused - the capture pipeline did not start");
      ui_render(render_screen, NULL);
    } else if (capture_stage() != CAPTURE_IDLE && !s_shot_queued) {
      /* A second press while saving is not a mistake to swallow: it fires
       * the moment the report lands, and the banner says so meanwhile. */
      s_shot_queued = true;
      klog("P4", "shutter while saving - next shot queued");
      ui_render(render_screen, NULL);
    } else {
      klog("P4", "shutter ignored - a capture is already running");
    }
  }
}

static void timer_poll(void) {
  if (s_timer_end_us == 0) return;
  if (s_screen != SCR_SHOOT) {
    /* Said, not silent: the person walking into the picture has to learn
     * from the screen that nothing is coming. */
    timer_cancel("Timer cancelled");
    return;
  }
  const int64_t left = s_timer_end_us - esp_timer_get_time();
  if (left <= 0) {
    s_timer_end_us = 0;
    shutter_now();
    return;
  }
  const int secs = (int)((left + 999999) / 1000000);
  const int q = (int)((left + 249999) / 250000);
  /* A tick a second, then four a second for the last three. */
  const bool tick = secs != s_timer_last_s || (secs <= 3 && q != s_timer_last_q);
  s_timer_last_q = q;
  if (tick) {
    s_timer_last_s = secs;
    if (config_bool("body.sounds.ui", true)) audio_tick();
    ui_render(render_screen, NULL);
  }
}

/**
 * Acknowledge a held capture report.
 *
 * shoot.displayAfterShotS = -1 means the report stays until a person dismisses
 * it, so a touch or a key press is the acknowledgement and does nothing else -
 * the same rule the wake gesture follows, for the same reason: the input that
 * clears something off the screen must not also act on what was under it.
 *
 * Returns true when there was a held report, so the caller can swallow the
 * press it just consumed.
 */
static bool shot_hold_ack(void) {
  if (!s_shot_hold) return false;
  s_shot_hold = false;
  capture_ack();
  s_shot_seen_us = 0;
  if (s_screen == SCR_GALLERY) gallery_refresh();
  ui_render(render_screen, NULL);
  return true;
}

/* ------------------------------------------------------------------ */
/* Physical keys, handed to the UI task rather than acted on            */
/*                                                                      */
/* buttons.c calls the handler from its own task - priority 5, no core   */
/* affinity. Everything a press does touches state the UI task owns: go()*/
/* redraws the canvas, takes a gfx_snapshot() and runs a gfx_dissolve(), */
/* which the ui task is doing at the same moment on CPU1. Two writers on */
/* one canvas and two callers into the compositor is a torn frame at     */
/* best and a PPA transaction started from under another one at worst.   */
/*                                                                      */
/* It has never been seen because board_d4v1.h assigns no button pins, so*/
/* buttons.c reads nothing and the handler is never called. But that     */
/* header promises the opposite: "assign a real pin and the control comes*/
/* alive with no other change". So the fault ships armed, and the first  */
/* harness with a shutter wired to it is what fires it. A queue is the   */
/* whole fix - the press is recorded on the buttons task and acted on by */
/* the task that owns the screen.                                        */
/* ------------------------------------------------------------------ */

typedef struct {
  button_id_t id;
  bool long_press;
} btn_event_t;

/* Length 4: a finger cannot outrun the UI loop's 20 ms period by more than
 * that, and a backlog of stale presses is worse than a dropped one. */
static QueueHandle_t s_btn_q;

/* Runs on the buttons task. Records and returns - no drawing, no capture,
 * no config, nothing that reaches the canvas. */
static void on_button(button_id_t id, bool long_press) {
  if (s_btn_q == NULL) return;
  const btn_event_t ev = {.id = id, .long_press = long_press};
  /* Never blocks. The buttons task is above the UI in priority, so waiting
   * here would hold the debouncer off the pins for as long as the UI is busy
   * presenting a frame. */
  (void)xQueueSend(s_btn_q, &ev, 0);
}

/* From the menu, the shutter opens the viewfinder rather than taking a
 * photograph of the inside of a bag. From the viewfinder it captures. That is
 * the safest camera-like reading of a single-stage button. On the review after
 * a shot, while its clock runs, it captures and the finder slides back in.
 *
 * Called only from ui_task, via the queue above, through handle_button(). */
/* #282: the shutter held SHUTTER_OFF_MS sleeps the body. Armed on a down
 * edge that did not take a photograph; a press on the finder has spent itself
 * on one, and a hold after it is somebody holding the camera still. */
#define SHUTTER_OFF_MS 2000
static bool s_off_armed;
static int64_t s_off_down_us;
static volatile bool s_off_host; /* UI_KEY shutter long, from the bench */

static void shutter_off_check(void) {
  if (!s_off_armed) {
    s_off_host = false;
    return;
  }
  const bool held = button_held(BTN_SHUTTER);
  if (!held && !s_off_host) {
    /* Let go, unless the down edge is still inside the debounce of a real
     * key: a host press has no key under it at all. */
    if (esp_timer_get_time() - s_off_down_us > 100000) s_off_armed = false;
    return;
  }
  if (s_off_host || esp_timer_get_time() - s_off_down_us >= (int64_t)SHUTTER_OFF_MS * 1000) {
    s_off_armed = false;
    s_off_host = false;
    power_sleep_force();
  }
}

static void key_acts(const btn_event_t *ev) {
  /* A long press does nothing. Every key acts on its down edge, so by the
   * time buttons.c reports the hold at 600 ms the press has been spent.
   * Acting on it again took a photograph and then armed the self-timer,
   * opened SHOOT and then armed it there, cleared a held report and then
   * armed it, or stepped the flash twice. */
  if (ev->long_press) return;
  if (ev->id == BTN_SHUTTER) {
    s_off_armed = s_screen != SCR_SHOOT && s_screen != SCR_PHOTO;
    s_off_down_us = esp_timer_get_time();
  }
  /* A physical key was used: from here on the focus ring is drawn. This is
   * the only place that flips it, matching the contract at s_focus_shown. */
  s_focus_shown = true;
  /* While the self-timer counts, any key is "no", FN included: the caption
   * says PRESS TO CANCEL. Before the held report's ack, so under HOLD a report
   * that landed during the count does not eat the cancel; the report stays up
   * for the next key. */
  if (s_timer_end_us != 0) {
    timer_cancel("Timer cancelled");
    return;
  }
  /* A held report is dismissed by the next key, and that key does nothing
   * else. Before the FN and shutter branches, so a press cannot both clear the
   * report and fire the next photograph. */
  if (shot_hold_ack()) return;
  if (ev->id == BTN_FN) {
    flash_cycle();
    return;
  }
  if (ev->id != BTN_SHUTTER) return;
  if (s_screen == SCR_PHOTO && s_review_from_shot && s_first_review_us != 0 && s_review_span_us != 0 &&
      s_dialog == DLG_NONE) {
    /*
     * The review after a shot, still on its clock and untouched: the shutter
     * is the next photograph, not only a way back to the finder. It fires
     * first, so the press is as quick as one on SHOOT and anything it says
     * is drawn before the move owns the panel; then the finder slides back
     * in. HOLD (span 0) keeps its rule: the first press acknowledges, the
     * next opens the finder. A finger on the review clears the clock, and
     * the press goes back to only opening the finder. With TIMER 10 S on,
     * the press starts the count, and it runs on the finder it slides to.
     */
    s_first_review_us = 0;
    fire_shutter();
    go(SCR_SHOOT, MOTION_BACK_MS);
    return;
  }
  if (s_screen != SCR_SHOOT) {
    /* No present here: go() starts the move, it does not run it, and the
     * canvas is holding the destination the move is about to reveal. Pushing
     * it to the panel now would show the end of the transition before its
     * first frame. */
    go(SCR_SHOOT, MOTION_OPEN_MS);
    return;
  }
  fire_shutter();
}

/* A key is a person: a move it starts runs on motion_by_hand(). */
static void handle_button(const btn_event_t *ev) {
  s_by_hand = true;
  key_acts(ev);
  s_by_hand = false;
}

/* Drained once per loop iteration, before anything reads the touch panel: a
 * key press and a tap in the same 20 ms should resolve in the order they
 * arrived, and the key got there first. */
static void drain_buttons(void) {
  if (s_btn_q == NULL) return;
  btn_event_t ev;
  while (xQueueReceive(s_btn_q, &ev, 0) == pdTRUE) handle_button(&ev);
}

/* ------------------------------------------------------------------ */
/* Task                                                                */
/* ------------------------------------------------------------------ */

/*
 * The UI task's own pulse. See ui_liveness() in ui.h for why it exists at all.
 *
 * uint32 milliseconds, not the int64 microseconds everything else in this file
 * uses: the reader is another task, a 32-bit aligned load is one instruction on
 * RV32 and an int64 is two, and a torn read of the high word would report an
 * age of days on a perfectly healthy camera. Wraps at 49.7 days of uptime; a
 * body up that long has other problems and other diagnostics.
 *
 * Single writer (ui_task), many readers, no lock. volatile is enough: the only
 * hazard a lock would remove is a reader seeing the pass counter one newer than
 * the timestamp, which changes an age by one loop period.
 */
static volatile uint32_t s_ui_pass;
static volatile uint32_t s_ui_pass_ms;
static volatile bool s_ui_stalled;

void ui_liveness(uint32_t *passes, uint32_t *age_ms, bool *stalled) {
  const uint32_t stamp = s_ui_pass_ms;
  if (passes != NULL) *passes = s_ui_pass;
  if (stalled != NULL) *stalled = s_ui_stalled;
  if (age_ms != NULL) {
    /* 0 rather than the whole uptime before the first pass: a camera whose UI
     * has not started yet must not read as a UI that has been gone since boot. */
    *age_ms = stamp == 0 ? 0 : (uint32_t)(esp_timer_get_time() / 1000) - stamp;
  }
}

/* The boot, once: the start, which lands on the menu (anim_tick()). */
static void ui_boot(void) {
  scrim_pie_check();
  anim_start_boot();
}

/*
 * The one thing a fresh body says on its own: what to do first. A camera out
 * of the box boots to a menu with "Cameras not measured" three screens deep
 * in STATUS; this puts the first step in front of the person holding it,
 * once. `body.firstRunSeen` is a firmware-only config key like `body.hand`.
 */
static void first_start_note(void) {
  if (!config_bool("body.firstRunSeen", false)) {
    cfg_set_bool("body.firstRunSeen", true);
    cfg_set_str("body.lastVersion", KINO_FW_VERSION);
    s_dialog = DLG_WELCOME;
    s_dlg_focus = 0;
    ui_render(render_screen, NULL);
    return;
  }
  /* The first boot after an update says so, once. body.lastVersion is a
   * firmware-only key like firstRunSeen; a body that never had it is on its
   * first updated boot, which is true. */
  if (strcmp(config_str("body.lastVersion", ""), KINO_FW_VERSION) != 0) {
    cfg_set_str("body.lastVersion", KINO_FW_VERSION);
    s_dialog = DLG_UPDATED;
    s_dlg_focus = 0;
    ui_render(render_screen, NULL);
  }
}

/*
 * Every photograph plays back as the wiggle it is, for the AFTER SHOT time.
 * The review hold used to show a still, and a still of a four-lens
 * photograph shows nothing of what was bought; one loop of the motion does.
 * Then back to SHOOT on its own (HOLD stays until a finger moves it), unless
 * a finger got there first.
 */
static void first_review_open(const capture_report_t *r) {
  gallery_item_t it;
  memset(&it, 0, sizeof it);
  snprintf(it.id, sizeof it.id, "%s", r->uuid);
  snprintf(it.label, sizeof it.label, "%s", r->id);
  snprintf(it.mode, sizeof it.mode, "%s", r->mode);
  it.frames = r->stored;
  /* What gallery.c would read back from the card for this capture: a lens
   * whose frame was stored has its file, and META says partial when fewer
   * were stored than were online. Left at zero, PHOTO drew every lens of a
   * good shot as not asked. */
  it.partial = r->stored < r->online;
  for (int i = 0; i < CAPTURE_CAMS && i < 4; i++)
    if (r->ok && r->cam[i].ok) it.have |= (uint8_t)(1u << i);
  it.captured_ms = r->captured_at_ms;
  if (!photo_open(&it)) return; /* the card is still busy with it; a still it is */
  /* The lenses this shot asked, which the card does not keep: a lens left
   * out is an outline here as on the strip, and only a lens asked and short
   * counts as MISSING. */
  s_photo_asked = 0;
  for (int i = 0; i < CAPTURE_CAMS && i < 4; i++)
    if (r->cam[i].attempted) s_photo_asked |= (uint8_t)(1u << i);
  s_focus[SCR_PHOTO] = P_IT_DELETE;
  s_first_review_us = esp_timer_get_time();
  s_review_from_shot = true;
  go(SCR_PHOTO, MOTION_OPEN_MS);
}
static void first_review_poll(void) {
  if (s_first_review_us == 0) return;
  if (s_screen != SCR_PHOTO) {
    s_first_review_us = 0;
    return;
  }
  if (s_review_span_us == 0) return; /* HOLD: a finger ends it */
  /* A question on the glass is never carried off to another screen. */
  if (s_dialog != DLG_NONE) return;
  if (esp_timer_get_time() - s_first_review_us < s_review_span_us) return;
  s_first_review_us = 0;
  go(SCR_SHOOT, MOTION_BACK_MS);
}

/* The undo: the folder back where it was, the gallery told, the toast
 * answered. Thirty seconds after the delete, or at the next boot, the trash
 * is emptied for good. */
static void undo_delete(void) {
  if (s_undo_id[0] == '\0' || esp_timer_get_time() > s_undo_until_us) return;
  if (!ui_card_take(2000)) {
    toast("Card busy. Try again");
    return;
  }
  const esp_err_t err = storage_capture_untrash(s_undo_id);
  storage_release(STORAGE_USER_UI);
  if (err == ESP_OK) {
    gallery_note_added(s_undo_id, s_undo_ms > 0 ? (uint64_t)s_undo_ms : 0);
    gallery_refresh();
    toast("Restored");
    audio_done();
  } else {
    toast("Could not restore it");
    audio_warning();
  }
  s_undo_id[0] = '\0';
  ui_render(render_screen, NULL);
}
static void undo_poll(void) {
  if (s_undo_id[0] == '\0' || esp_timer_get_time() <= s_undo_until_us) return;
  if (!ui_card_take(0)) return; /* next pass */
  storage_trash_purge();
  storage_release(STORAGE_USER_UI);
  s_undo_id[0] = '\0';
}
static bool undo_hit(int x, int y) {
  if (s_undo_id[0] == '\0' || s_toast[0] == '\0' || toast_expired()) return false;
  int tx, ty, tw, th;
  toast_rect(&tx, &ty, &tw, &th);
  return in(x, y, tx - 8, ty - 8, tw + 16, th + 16);
}

/* What the card watcher saw, said on the screen it happened under. */
static void storage_events_poll(void) {
  storage_event_t ev;
  while (storage_watch_take(&ev)) {
    /* The mount read the figures already (card_mount()); this task does not
     * wait on the card for them (#248). */
    storage_status_t sd;
    storage_get_status_cached(&sd);
    gallery_refresh();
    if (ev == STORAGE_EV_MOUNTED) {
      /* In a sentence, not the bars' capitals: "Card ready, 4871 SHOTS". */
      const int left = (int)(sd.free_bytes / COND_SHOT_BYTES);
      char line[48];
      if (left > 0) snprintf(line, sizeof line, "Card ready, %d left", left);
      else snprintf(line, sizeof line, "Card full. Delete photos");
      toast(line);
      audio_done();
    } else {
      toast("Card taken out. Photos cannot be saved");
      audio_warning();
    }
    conditions_scan(s_cams, lens_grace());
    ui_render(render_screen, NULL);
  }
}

/* The figures a boot leaves in the ring for the bench: what internal SRAM is
 * left, and - with UI_BOOT_BENCH - what each screen costs to draw. */
#ifndef UI_BOOT_BENCH
#define UI_BOOT_BENCH 0
#endif
static void boot_bench(void) {
  /* Internal SRAM is the pool this board runs out of first (#162). The
   * recovery reserve's 2/2 says whether it fitted; this says by how much. */
  klog("P4", "internal heap: %lu KB free, %lu KB minimum since boot",
       (unsigned long)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
       (unsigned long)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));

#if UI_BOOT_BENCH
  /* What each screen costs to draw through the tile pass, for the ring. The
   * moves are drawn from these, so a slow one here is a slow move. Nothing
   * is shown; the menu is already up. */
  {
    const screen_t keep = s_screen;
    char line[160];
    int n = 0;
    for (int i = 0; i < 6; i++) {
      s_screen = MENU_DEST[i];
      const int64_t r0 = esp_timer_get_time();
      dl_begin();
      render_screen(NULL);
      const bool ok = dl_end();
      const uint32_t rec = (uint32_t)(esp_timer_get_time() - r0);
      const uint32_t us = ok ? gfx_measure_draw_us(dl_replay, NULL) : gfx_measure_draw_us(render_screen, NULL);
      if (i == 3) { klog("P4", "tile draw ms (record+replay/cmds): %s", line); n = 0; }
      n += snprintf(line + n, sizeof line - (size_t)n, "%s%s %lu.%lu+%lu.%lu/%d", i && i != 3 ? ", " : "",
                    MENU_LABEL[i], (unsigned long)(rec / 1000), (unsigned long)(rec / 100 % 10),
                    (unsigned long)(us / 1000), (unsigned long)(us / 100 % 10), s_dl.n);
    }
    s_screen = keep;
    klog("P4", "tile draw ms (record+replay/cmds): %s", line);
#if UI_DRAW_PROFILE
    s_screen = SCR_MENU;
    dl_profile("menu", render_screen, NULL);
    s_screen = SCR_GALLERY;
    dl_profile("gallery", render_screen, NULL);
    s_screen = SCR_LOOK;
    dl_profile("look", render_screen, NULL);
    s_screen = keep;
#endif
    s_anim.row = 2;
    s_anim.card = SCR_GALLERY;
    s_anim.opening = true;
    n = 0;
    for (int i = 0; i < 3; i++) {
      float t = i == 0 ? 0.15f : i == 1 ? 0.5f : 0.9f;
      const int64_t r0 = esp_timer_get_time();
      dl_begin();
      render_open(&t);
      const bool ok = dl_end();
      const uint32_t rec = (uint32_t)(esp_timer_get_time() - r0);
      const uint32_t us = ok ? gfx_measure_draw_us(dl_replay, NULL) : gfx_measure_draw_us(render_open, &t);
      n += snprintf(line + n, sizeof line - (size_t)n, "%st=%d.%02d %lu.%lu+%lu.%lu/%d", i ? ", " : "",
                    (int)t, (int)(t * 100) % 100, (unsigned long)(rec / 1000),
                    (unsigned long)(rec / 100 % 10), (unsigned long)(us / 1000),
                    (unsigned long)(us / 100 % 10), s_dl.n);
    }
    klog("P4", "open GALLERY frame draw ms: %s", line);
#if UI_DRAW_PROFILE
    float t15 = 0.15f;
    dl_profile("open t=0.15", render_open, &t15);
#endif
    /* The start, from the state it left: a frame of the hold under the mark
     * and one half way through the build, the busiest the start draws. */
    {
      const int16_t keep_exit = s_anim.st_exit;
      const bool keep_quick = s_anim.st_quick;
      if (s_anim.st_exit < 0) s_anim.st_exit = 1500;
      s_anim.st_quick = false;
      int32_t at[2] = {s_anim.st_exit - 300, s_anim.st_exit + 600};
      n = 0;
      for (int i = 0; i < 2; i++) {
        const int64_t r0 = esp_timer_get_time();
        dl_begin();
        render_start(&at[i]);
        const bool ok = dl_end();
        const uint32_t rec = (uint32_t)(esp_timer_get_time() - r0);
        const uint32_t us = ok ? gfx_measure_draw_us(dl_replay, NULL) : gfx_measure_draw_us(render_start, &at[i]);
        n += snprintf(line + n, sizeof line - (size_t)n, "%s%s %lu.%lu+%lu.%lu/%d", i ? ", " : "",
                      i ? "build" : "hold", (unsigned long)(rec / 1000), (unsigned long)(rec / 100 % 10),
                      (unsigned long)(us / 1000), (unsigned long)(us / 100 % 10), s_dl.n);
      }
      klog("P4", "start frame draw ms: %s", line);
#if UI_DRAW_PROFILE
      dl_profile("start hold", render_start, &at[0]);
      dl_profile("start build", render_start, &at[1]);
#endif
      s_anim.st_exit = keep_exit;
      s_anim.st_quick = keep_quick;
    }
    /* SETTINGS -> STORAGE, the slide, reported like a move. On 2026-09-21 the
     * compositor loop it replaced measured 28 fps here and the same frames
     * drawn through the tiles 41. */
    {
      s_screen = SCR_SETTINGS;
      gfx_render_canvas(render_screen, NULL);
      gfx_snapshot();
      s_screen = SCR_STORAGE;
      anim_start_slide(SCR_STORAGE, true, 400);
      while (anim_active()) anim_tick();
      s_screen = keep;
    }
  }
#endif
}

/*
 * After a sleep, a safe place to wake to (#247).
 *
 * A camera that went to sleep in a bag on FORMAT's question, or on LOOK with a
 * thumb near QUAD, woke on the same question under a thumb that only meant to
 * wake it. So when the panel goes dark: an open dialog closes with its safe
 * answer - the cancel row, never dialog_commit() - and the SETTINGS subtree,
 * POWER and LOOK go back to the menu, with the menu's focus on the row that
 * led there. SHOOT, MENU, GALLERY, PHOTO and ROLL stay: they are where a
 * person picks up from. The two notes stay open: they ask nothing, the wake
 * touch presses nothing (power_wake_gesture()), and first_start_note() has
 * already marked them seen, so a note closed here would never come back - a
 * fresh camera put down unread would lose its first step. A note over a
 * screen that moves stays over the menu. Done while the panel is dark, so
 * the wake's lift is the first frame of the new place and nothing moves on
 * the glass.
 */
static void sleep_safe_state(void) {
  const dialog_t d = s_dialog;
  const bool note = d == DLG_WELCOME || d == DLG_UPDATED;
  if (!note) {
    s_dialog = DLG_NONE;
    s_dlg_focus = 0;
  }
  const screen_t from = s_screen;
  screen_t top = from;
  while (SCREEN_PARENT[top] != SCR_MENU && SCREEN_PARENT[top] != top) top = SCREEN_PARENT[top];
  const bool home = top == SCR_SETTINGS || top == SCR_POWER || top == SCR_LOOK;
  if (home) {
    const int row = menu_item_of(top);
    if (row >= 0) s_focus[SCR_MENU] = row;
    s_look_from_shoot = false;
    s_screen = SCR_MENU;
  }
  s_pressed = -1;
  if ((d != DLG_NONE && !note) || home)
    klog("P4", "sleep: dialog %d closed, screen %d -> %d", (int)(note ? DLG_NONE : d), (int)from, (int)s_screen);
}

/*
 * The loop's carry-over state, which used to be ui_task's locals.
 *
 * One pass of the loop is a function, ui_pass(), and the task below is the
 * trivial `for (;;) vTaskDelay(ui_pass())`. That is what lets a host drive
 * the same pass from its own scheduler: KINO Twin runs this file's real
 * screens in a browser (firmware/p4/twin_ui) the way host_preview renders
 * them, and a task that never returns cannot be stepped. Nothing about the
 * camera changed: the body, its ordering and its sleeps are exactly what they
 * were, and every `continue` became `return <the delay it used to sleep>`.
 * The names are kept so the body reads as it did.
 */
static int held = -1;
static int64_t s_ui_report_us = 0;
static uint32_t s_ui_last_frames = 0;
static ui_health_t health = {0};
static int64_t wake_since_us = 0;
static bool was_asleep = false;
/* True from the touch that dismissed a held report until that finger lifts,
 * so the dismissal does not also press whatever was underneath it. Also set
 * by the palm rules below, for the same reason. */
static bool swallow_touch = false;
/* Whether the last pass saw a contact, so a contact that lands can be told
 * from one that was already resting (the self-timer cancel). */
static bool s_touch_was_down = false;
/* Where and when the current contact landed, for the drift and hold rules
 * (pure_tap_check()). */
static int s_down_x, s_down_y;
static int64_t s_down_us;
#define TOUCH_DRIFT 40
/* A contact that landed on PHOTO's well, watched as a swipe until it lifts
 * (#247): where it landed and where it was last seen. While it is down it
 * presses nothing, so a swipe that ends over a button fires no tap. */
static struct {
  bool on;
  int16_t x0, y0, x, y;
} s_swipe;
/* The camera's mark is on the panel because sleep is coming (power.c asked).
 * Touches are swallowed while it is, and the screen is redrawn when the sleep
 * is called off or over. */
static bool s_sleep_mark = false;
static int s_sleep_stage; /* the mark's visibility last drawn, -1 before the first */
static int s_sleep_dim0;  /* the dim level the wind-down started from */
static int64_t s_sleep_mark_us;
#define SLEEP_DARK_K 245     /* the picture's scrim at the end of its darkening: the ground */
#define SLEEP_OUT_US (MOTION_SLEEP_OUT_MS * 1000)   /* the picture darkening */
#define SLEEP_IN_US (MOTION_SLEEP_IN_MS * 1000)     /* the mark fading in */
#define SLEEP_HOLD_US (MOTION_SLEEP_HOLD_MS * 1000) /* the mark and the line, still */
#define SLEEP_FADE_US (MOTION_SLEEP_FADE_MS * 1000) /* the mark fading out; power.c cuts the light at SLEEP_WIND_MS */

/*
 * The scrim and the sleep mark `t_us` into a lift (s_lift_*). Pure: ui_pass
 * steps it, host_preview draws frames from it.
 *
 * The scrim comes off on motion_ease_out, from k0 to 0. With a mark still on
 * the glass (mark0 > 0, a sleep called off after its mark came up) the mark
 * leaves first, over MOTION_WAKE_MARK_MS with the picture still under the
 * full scrim, and the picture comes up in what is left - so neither the mark
 * nor the picture ever appears or goes in one frame.
 */
static void lift_at(int64_t t_us, int32_t span_ms, int k0, int mark0, int *k, int *mark) {
  float t = span_ms > 0 ? (float)t_us / ((float)span_ms * 1000.0f) : 1.0f;
  if (t < 0.0f) t = 0.0f;
  if (t > 1.0f) t = 1.0f;
  *mark = 0;
  if (mark0 > 0) {
    const float split = (float)MOTION_WAKE_MARK_MS / (float)MOTION_WAKE_MS;
    if (t < split) {
      *mark = mark0 - (int)(motion_ease_out(t / split) * (float)mark0 + 0.5f);
      *k = k0;
      return;
    }
    t = (t - split) / (1.0f - split);
  }
  *k = k0 - (int)(motion_ease_out(t) * (float)k0 + 0.5f);
}

/* Start a lift from scrim `k0`, and from a sleep mark at `mark0` (0: none). */
static void lift_start(int k0, int mark0, int32_t span_ms) {
  s_lift_us = gfx_due_us();
  if (s_lift_us == 0) s_lift_us = 1;
  ramp_begin(span_ms == MOTION_UNDIM_MS ? RAMP_UNDIM : RAMP_WAKE);
  s_lift_ms = span_ms;
  s_lift_k0 = k0;
  s_lift_mark0 = mark0;
  s_dim_k = k0;
  s_lift_mark = mark0;
}

/* Advance a lift by one pass. Repaints when the frame changed and sets *drew,
 * so the SHOOT tail does not draw the same frame twice. True while the lift
 * is still running, so the pass comes straight back. */
static bool lift_step(bool *drew) {
  if (s_lift_us == 0) return false;
  const int64_t t = gfx_due_us() - s_lift_us;
  int k, m;
  lift_at(t, s_lift_ms, s_lift_k0, s_lift_mark0, &k, &m);
  if (k != s_dim_k || m != s_lift_mark) {
    s_dim_k = k;
    s_lift_mark = m;
    ui_render(render_screen, NULL);
    *drew = true;
  }
  if (t >= (int64_t)s_lift_ms * 1000) {
    s_lift_us = 0;
    s_dim_k = 0;
    s_lift_mark = 0;
    ramp_end(s_lift_ms == MOTION_UNDIM_MS ? RAMP_UNDIM : RAMP_WAKE);
    return false;
  }
  return true;
}

/*
 * Whether the dim scrim is drawn now, for power.c's stage `p`.
 *
 * Everywhere but SHOOT it follows the DIM stage. On SHOOT someone is framing
 * and waiting for the moment, and the scrim saves no current (the backlight is
 * a GPIO), so it only took the finder's contrast. There it waits for
 * pure_shoot_dim_due(): PURE_SHOOT_DIM_LEAD_S before the sleep, never with
 * sleep off. power.c still reports DIM at body.autoDimS, so KDP says "dim"
 * while SHOOT draws none.
 */
static bool dim_drawn(const power_state_t *p) {
  if (p->stage != POWER_DIM) return false;
  if (s_screen != SCR_SHOOT) return true;
  return pure_shoot_dim_due(p->idle_s, config_int("body.autoDimS", 30), config_int("body.sleepS", 120));
}

/** One pass of the UI loop. Returns how long the task sleeps before the next. */
/* The update banner, repainted when its percent or its target changes and
 * once more when the session closes. SHOOT repaints on its own clock; a
 * finger, a move or the sleep own the frame, and the next pass catches up. */
static void update_poll(void) {
  static int drawn = -1;
  fw_target_t target = FW_T_P4;
  int pct = 0;
  const int key = fw_update_progress(&target, &pct) ? (int)target * 1000 + pct
                  : maint_active()                    ? -2
                                                      : -1;
  if (key == drawn) return;
  if (s_screen == SCR_SHOOT) {
    drawn = key;
    return;
  }
  power_state_t ps;
  power_get(&ps);
  if (held != -1 || anim_active() || s_sleep_mark || power_sleep_pending() ||
      ps.stage == POWER_ASLEEP)
    return;
  drawn = key;
  ui_render(render_screen, NULL);
}

/* An open question's content, repainted when it changes (#247): DELETE's
 * tile decoded or dropped, an erasure's count arriving or going. The room was
 * fixed at the open (dialog_open()), so the repaint fills it and moves no row.
 * Nothing is repainted on the pass a question opens: the open drew it. A
 * finger, a move or the sleep own the frame, and the next pass catches up. */
static void dlg_content_poll(void) {
  static int open = DLG_NONE;
  static int drawn;
  int n = 0;
  const int key = s_dialog == DLG_DELETE ? (dlg_thumb_on() && photo_thumb() != NULL)
                  : dlg_count(&n)        ? n
                                         : -1;
  if ((int)s_dialog != open) {
    open = (int)s_dialog;
    drawn = key;
    return;
  }
  if (s_dialog == DLG_NONE || key == drawn) return;
  power_state_t ps;
  power_get(&ps);
  if (held != -1 || anim_active() || s_sleep_mark || power_sleep_pending() ||
      ps.stage == POWER_ASLEEP)
    return;
  drawn = key;
  ui_render(render_screen, NULL);
}

/* ------------------------------------------------------------------ */
/* The screen over KDP (#246): the UI task's half                      */
/* ------------------------------------------------------------------ */

/* The sleep's mark counts only while its wind-down runs. s_sleep_mark stays
 * set through the sleep itself, until the wake clears it; a body asleep is
 * still, and its render is the screen under SLEEP_DARK_K. */
bool ui_screen_moving(void) {
  return anim_active() || (s_sleep_mark && power_sleep_pending()) || s_lift_us != 0;
}

uint32_t ui_shot_ask(void) {
  uint32_t t = __atomic_load_n(&s_kdp.shot_asked, __ATOMIC_RELAXED) + 1;
  if (t == 0) t = 1;
  __atomic_store_n(&s_kdp.shot_asked, t, __ATOMIC_RELEASE);
  return t;
}

ui_shot_state_t ui_shot_poll(uint32_t ticket, ui_shot_t *out) {
  if (__atomic_load_n(&s_kdp.shot_done, __ATOMIC_ACQUIRE) != ticket) return UI_SHOT_WAITING;
  if (out != NULL) *out = s_kdp.shot;
  return (ui_shot_state_t)s_kdp.shot_state;
}

int ui_tap_post(int x, int y, int hold_ms) {
  const uint32_t head = s_kdp.tap_head;
  const uint32_t tail = __atomic_load_n(&s_kdp.tap_tail, __ATOMIC_ACQUIRE);
  if (head - tail >= UI_TAP_Q) return 0;
  s_kdp.taps[head % UI_TAP_Q] = (ui_tap_t){(int16_t)x, (int16_t)y, (uint16_t)hold_ms};
  __atomic_store_n(&s_kdp.tap_head, head + 1, __ATOMIC_RELEASE);
  return (int)(head + 1 - tail);
}

bool ui_key_post(bool shutter, bool long_press) {
  if (s_btn_q == NULL) return false;
  /* What buttons.c does on a down edge: activity, which wakes a dark panel,
   * and the press is not swallowed - a shutter press means a photograph. */
  power_activity();
  const btn_event_t down = {.id = shutter ? BTN_SHUTTER : BTN_FN, .long_press = false};
  if (xQueueSend(s_btn_q, &down, 0) != pdTRUE) return false;
  if (long_press) {
    const btn_event_t hold = {.id = down.id, .long_press = true};
    (void)xQueueSend(s_btn_q, &hold, 0);
    if (shutter) s_off_host = true;
  }
  klog("P4", "host key %s%s", shutter ? "SHUTTER" : "FN", long_press ? " held" : "");
  return true;
}

void ui_plate_post(bool on) {
  s_kdp.plate_want = on ? 1 : 0;
  __atomic_store_n(&s_kdp.plate_asked, s_kdp.plate_asked + 1, __ATOMIC_RELEASE);
}

/*
 * The touch panel, or the host's tap. Every touch read in ui_pass() comes
 * through here, so a tap from UI_TAP meets the same palm edge, drift and
 * hold rules and the same wake as a finger. Touch is in panel space; the tap
 * is turned back into it with the inverse of the quarter turn ui_pass()
 * applies (lx = ty, ly = DISPLAY_H_RES - 1 - tx).
 */
static bool ui_touch(uint16_t *tx, uint16_t *ty) {
  const int64_t now = esp_timer_get_time();
  if (s_kdp.tap_until_us == 0 && now - s_kdp.tap_up_us >= UI_TAP_GAP_US) {
    const uint32_t tail = s_kdp.tap_tail;
    if (__atomic_load_n(&s_kdp.tap_head, __ATOMIC_ACQUIRE) != tail) {
      s_kdp.tap_now = s_kdp.taps[tail % UI_TAP_Q];
      __atomic_store_n(&s_kdp.tap_tail, tail + 1, __ATOMIC_RELEASE);
      s_kdp.tap_until_us = now + (int64_t)s_kdp.tap_now.hold_ms * 1000;
      if (s_kdp.tap_until_us == 0) s_kdp.tap_until_us = 1;
      klog("P4", "host tap %d,%d held %d ms", s_kdp.tap_now.x, s_kdp.tap_now.y, s_kdp.tap_now.hold_ms);
      /* touch.c reports a contact as activity on its own task; this one did
       * not pass through it. */
      power_activity();
    }
  }
  if (s_kdp.tap_until_us != 0) {
    if (now < s_kdp.tap_until_us) {
      *tx = (uint16_t)(DISPLAY_H_RES - 1 - s_kdp.tap_now.y);
      *ty = (uint16_t)s_kdp.tap_now.x;
      return true;
    }
    /* The lift: this read sees no contact, which is what fires the press. */
    s_kdp.tap_until_us = 0;
    s_kdp.tap_up_us = now;
    return false;
  }
  return touch_ready() && touch_get(tx, ty);
}

static void plate_set(bool on, const char *why) {
  if (on == s_kdp.plate_on) return;
  s_kdp.plate_on = on;
  s_kdp.plate_since_us = esp_timer_get_time();
  klog("P4", "screen plate %s: %s", on ? "on" : "off", why);
  if (on) {
    viewfinder_run(false);
    power_activity();
  }
  s_pressed = -1;
  held = -1;
  ui_render(render_screen, NULL);
}

/*
 * The plate, asked for or dropped, and its rules while it is up. True while
 * it owns the panel: the pass ends there, so nothing under it is pressed and
 * no screen paints over it. It holds the panel awake, and ends on a touch, a
 * key, SCREEN_PLATE off, a sleep asked for (the lens cover closing), or after
 * UI_PLATE_MAX_US. The press that ends it does nothing else.
 */
static bool plate_pass(void) {
  const uint32_t asked = __atomic_load_n(&s_kdp.plate_asked, __ATOMIC_ACQUIRE);
  /* Not while a move, the wind-down or a lift runs: lift_step() does not run
   * while the plate owns the pass, so a lift under it would never end. A body
   * asleep takes it: plate_set() wakes it, and the wake's lift runs when the
   * plate drops. */
  if (asked != s_kdp.plate_seen && !ui_screen_moving()) {
    s_kdp.plate_seen = asked;
    plate_set(s_kdp.plate_want != 0, "asked over KDP");
  }
  if (!s_kdp.plate_on) return false;
  if (power_sleep_pending()) {
    plate_set(false, "sleep");
    return false;
  }
  if (esp_timer_get_time() - s_kdp.plate_since_us >= UI_PLATE_MAX_US) {
    plate_set(false, "5 minutes up");
    return false;
  }
  bool ended = false;
  btn_event_t ev;
  while (s_btn_q != NULL && xQueueReceive(s_btn_q, &ev, 0) == pdTRUE) ended = true;
  uint16_t tx, ty;
  if (ui_touch(&tx, &ty)) {
    /* Held until the finger lifts, so the lift presses nothing under it. */
    swallow_touch = true;
    ended = true;
  }
  if (ended) {
    plate_set(false, "a press");
    return true;
  }
  /* A sleep asked for (the lens cover closing, power_sleep_now()) only ages
   * the idle clock, and power.c acts on it on its next 500 ms poll. This
   * pass refreshes the clock every 20 ms, so it would cancel that ask nearly
   * every time and power_sleep_pending() would never go true. While the
   * plate is up nothing else can age the clock past body.sleepS: let go of
   * the panel and leave the clock aged. */
  power_state_t ps;
  power_get(&ps);
  const int sleep_s = config_int("body.sleepS", 120);
  if (sleep_s > 0 && ps.idle_s >= (uint32_t)sleep_s) {
    plate_set(false, "sleep asked");
    return false;
  }
  power_activity();
  return true;
}

/*
 * A GET_SCREEN render, on this task, into the canvas, between two passes.
 * The canvas is only a transition's scratch: no move is running (they are
 * refused), and every move draws its own first frame into it before it reads
 * it. The finder's panes, the toast, the dim scrim and a held press are drawn
 * as the glass shows them, because render_screen() is what the glass shows.
 */
static void shot_pass(void) {
  const uint32_t asked = __atomic_load_n(&s_kdp.shot_asked, __ATOMIC_ACQUIRE);
  if (asked == s_kdp.shot_done) return;
  if (ui_screen_moving() || power_sleep_pending()) {
    s_kdp.shot_state = UI_SHOT_BUSY;
  } else {
    gfx_render_canvas(render_screen, NULL);
    s_kdp.shot.gen = gfx_canvas_gen();
    s_kdp.shot.screen = (uint8_t)s_screen;
    s_kdp.shot.plate = s_kdp.plate_on;
    s_kdp.shot_state = UI_SHOT_DONE;
  }
  __atomic_store_n(&s_kdp.shot_done, asked, __ATOMIC_RELEASE);
}

static uint32_t ui_pass(void) {
  {
    /* The pulse, first thing and unconditionally. Several branches below
     * return early, and a stamp that some passes skip reads as a wedge on a
     * loop that is merely swallowing a wake press. */
    s_ui_pass++;
    s_ui_pass_ms = (uint32_t)(esp_timer_get_time() / 1000);

    /* A thumb resting on the finder is someone framing, and keeps the camera
     * awake for PURE_REST_CONTACT_S. Anywhere else a still contact stops
     * counting after PURE_STILL_CONTACT_S (touch.c). Here, before any early
     * return. */
    touch_rest_counts(s_screen == SCR_SHOOT);

    /* The camera snapshot every draw reads (s_cams), before anything draws.
     * Not during a move, which should not wait on a channel lock between two
     * frames: the start reads camlink_online_mask() and tells s_cams what it
     * drew (start_tell()). */
    if (!anim_active()) cams_refresh();

    /* The screen over KDP (#246): a render the host asked for, before
     * anything this pass draws, and the test plate, which owns the pass
     * while it is up. */
    shot_pass();
    if (plate_pass()) return 20;

    /*
     * A move in flight gets the pass, and nothing else in this function runs.
     *
     * Deliberately before the button drain and the touch read: a transition
     * is short and a press landing in the middle of one is almost always the
     * user pressing again because the first press has not visibly done
     * anything yet. Servicing it would start a second move from inside the
     * first. The press is not swallowed - it stays in its queue and is read
     * on the pass after the move ends.
     *
     * The start is the exception. A finger on the glass or a key going down
     * during it is somebody who wants the camera, not the picture
     * (start_input()). A key lands the menu on the spot and fires on this
     * same pass. A finger runs the rest of the build in MOTION_START_CUT_MS
     * and is swallowed until it lifts, because the thing it landed on was
     * drawn after it landed.
     */
    if (anim_active()) {
      if (s_anim.kind != ANIM_START) return anim_tick();
      uint16_t sx = 0, sy = 0;
      const bool finger = !s_anim.st_quick && ui_touch(&sx, &sy);
      const bool key = s_btn_q != NULL && uxQueueMessagesWaiting(s_btn_q) > 0;
      if (finger) swallow_touch = true;
      if (!start_input(finger, key)) return anim_tick();
    }

    /* Physical keys first: they were recorded on the buttons task and this
     * is the task that owns the canvas and the compositor. */
    drain_buttons();
    shutter_off_check();

    /*
     * The conditions, on a slow schedule of their own.
     *
     * Never in a draw: the chip these feed is on every screen at every
     * repaint. The cameras come from s_cams, refreshed at the top of this
     * pass. Two seconds is as fast as any of this changes - a node does not
     * come back, a card does not fill and a clock does not get set between
     * two frames.
     */
    {
      static int64_t scan_us;
      const int64_t now_us = esp_timer_get_time();
      if (scan_us == 0 || now_us - scan_us > 2000000) {
        scan_us = now_us;
        conditions_scan(s_cams, lens_grace());
        wifi_saved_refresh();
        /* Above the warm line the finder drops to a few frames a second: the
         * four nodes and the PPA are most of the heat. STATUS says why. */
        viewfinder_throttle(conditions_has(COND_WARM));
      }
    }

    /*
     * A camera that drops or comes back repaints the screen.
     *
     * The menu card's four-mark, its line and ABOUT read s_cams, and an idle
     * screen presents only when something changes. Without this a node that
     * dropped kept its filled cell until the next touch. The rescan puts the
     * card line in the same frame as the cells. Not on SHOOT, which repaints
     * on its own clock; not under a finger, a move or the sleep's wind-down,
     * which own the frame. A change while asleep is drawn by the wake. So
     * does the start's wait running out (lens_grace()): a lens still silent
     * then is called down on that pass, not on the next slow scan.
     *
     * The LOOK screen's numbers for a custom look are read here too, off the
     * card and outside any draw (#248), and a read that changed them repaints
     * LOOK the same way.
     */
    {
      static uint8_t drawn_on = 0xFF;
      static bool drawn_grace;
      const bool grace = lens_grace();
      uint8_t on = 0;
      for (int i = 0; i < 4; i++)
        if (s_cams[i].online) on |= (uint8_t)(1u << i);
      const bool cams_moved = on != drawn_on || grace != drawn_grace;
      const bool look_read = !anim_active() && look_capture_refresh() && s_screen == SCR_LOOK;
      if (cams_moved) {
        drawn_on = on;
        drawn_grace = grace;
        conditions_scan(s_cams, grace);
      }
      if (cams_moved || look_read) {
        power_state_t ps;
        power_get(&ps);
        if (s_screen != SCR_SHOOT && held == -1 && !anim_active() && !s_sleep_mark &&
            !power_sleep_pending() && ps.stage != POWER_ASLEEP)
          ui_render(render_screen, NULL);
      }
    }
    calib_poll();
    /* The review clock and a page turn's owed photograph both repaint or start
     * a move, so neither runs under the sleep's wind-down or while the body
     * is asleep: s_sleep_mark holds until the wake clears it. Whatever is owed
     * runs on the first pass after the wake. */
    if (!s_sleep_mark && !power_sleep_pending()) {
      first_review_poll();
      photo_seek_poll();
    }
    dlg_content_poll();
    storage_events_poll();
    lens_hint_poll();
    timer_poll();
    undo_poll();
    /* Maintenance's deadline: here and on kdp_server's loop (maint.h). */
    maint_poll();
    update_poll();
    if (s_cams_restart_us != 0 && esp_timer_get_time() - s_cams_restart_us >= CAMS_RESTART_BANNER_US) {
      s_cams_restart_us = 0;
      ui_render(render_screen, NULL);
    }

    uint16_t tx = 0, ty = 0;
    int region = -1;
    const bool down = ui_touch(&tx, &ty);
    /* True on the first pass of a contact only. A thumb resting on the
     * picture when the count starts never sets `held`, so without this every
     * pass would read it as a new tap. */
    const bool landed = down && !s_touch_was_down;
    s_touch_was_down = down;

    /* A touch that wakes a sleeping screen wakes it and does nothing else.
     * Reaching into a bag for a camera whose backlight has timed out and
     * having it fire whatever tile the thumb landed on is the worst possible
     * answer, and it is what the naive version does. */
    /* Repaint the moment the panel comes back, before anything else.
     *
     * Nothing else in the loop presents a frame while the menu is idle - it
     * has no reason to, the picture has not changed - so after a sleep the
     * screen depends entirely on the framebuffer having survived with the
     * backlight off. If it did not, for any reason, the camera comes back
     * showing nothing and every press lands on a screen the user cannot
     * read, which is indistinguishable from a device that has stopped
     * responding. One redraw makes that impossible. */
    power_state_t pst;
    power_get(&pst);
    const bool asleep_now = pst.stage == POWER_ASLEEP;
    if (was_asleep && !asleep_now) {
      /* The panel was left on the ground by the sleep's fade, so the repaint
       * starts there - the picture under a full scrim - and the scrim lifts
       * over MOTION_WAKE_MS. It was one frame from dark to the whole screen. */
      ESP_LOGI(TAG, "woke: repainting");
      klog("P4", "woke, repainting");
      s_sleep_mark = false;
      if (anim_active()) {
        /* The press that woke it started a move: the move lifts the scrim
         * (go()), and nothing presents before its first frame. */
        move_takes_scrim(255, MOTION_WAKE_MS);
      } else {
        lift_start(255, 0, MOTION_WAKE_MS);
        ui_render(render_screen, NULL);
      }
    }
    if (asleep_now && !was_asleep) {
      /* The timer setting does not outlive the session it was set in. */
      s_timer_on = false;
      s_timer_end_us = 0;
      sleep_safe_state();
    }
    was_asleep = asleep_now;

    /*
     * Dim, in software. The backlight is a GPIO with no PWM, so power.c's
     * DIM stage changed nothing a person could see: the screen sat at full
     * brightness for the whole idle time and then, at the sleep, went out.
     * The dim is drawn instead - a scrim over whatever is on the screen,
     * eased in over MOTION_DIM_MS so it reads as the camera settling, not as
     * a fault - and lifted over MOTION_UNDIM_MS the moment a touch or the
     * shutter brings the stage back to AWAKE. The lift was a cut. SHOOT
     * holds it back to just before the sleep (dim_drawn()).
     */
    bool lifting = false, lift_drew = false;
    {
      const bool dim_now = dim_drawn(&pst) && !power_sleep_pending() && !asleep_now;
      if (dim_now && s_dim_since_us == 0) {
        s_dim_since_us = gfx_due_us();
        ramp_begin(RAMP_DIM);
      }
      if (!dim_now) s_dim_since_us = 0;
      if (power_sleep_pending() || s_sleep_mark) {
        s_lift_us = 0; /* the sleep's wind-down owns the scrim from here */
        s_lift_mark = 0;
      } else if (dim_now) {
        /* Eased over MOTION_DIM_MS on the frame clock, so the room goes quiet
         * rather than stepping down. */
        s_lift_us = 0;
        s_lift_mark = 0;
        const int64_t up = gfx_due_us() - s_dim_since_us;
        float t = (float)up / (float)(MOTION_DIM_MS * 1000);
        if (t > 1.0f) t = 1.0f;
        const int k = (int)(ease_ui(t) * (float)DIM_SCRIM_K + 0.5f);
        if (k != s_dim_k) {
          s_dim_k = k;
          ui_render(render_screen, NULL);
          /* Straight back round, like a lift: on the 20 ms pass a frame
           * landed every third or fourth refresh (#248). A pass that drew
           * nothing sleeps as before, so the slow ends of the curve do not
           * spin the task. */
          lift_drew = true;
          lifting = true;
        }
        if (t >= 1.0f) ramp_end(RAMP_DIM);
      } else if (anim_active()) {
        /* A press on this pass started a move: the move takes the undim. */
        move_takes_scrim(s_dim_k, MOTION_UNDIM_MS);
      } else {
        if (s_lift_us == 0 && (s_dim_k > 0 || s_lift_mark > 0)) {
          lift_start(s_dim_k, s_lift_mark, MOTION_UNDIM_MS);
        }
        lifting = lift_step(&lift_drew);
      }
    }

    /*
     * Going to sleep: the mark, then the dark.
     *
     * power_task has decided to sleep and is holding the backlight for this
     * (power_sleep_pending). The camera's own mark goes up - the same one a
     * shutdown and a restart leave on the screen - and power.c is told it is
     * there. If the sleep is then called off by a touch, or it is over and
     * the panel is back, the screen underneath is redrawn.
     */
    if (power_sleep_pending() && !s_sleep_mark) {
      /* One continuous timeline from the dimmed picture to the dark, so
       * there is no cut anywhere in it: the picture under its dim scrim
       * darkens to the ground (SLEEP_OUT_US), the mark fades in from the
       * ground (SLEEP_IN_US), holds (SLEEP_HOLD_US), fades out
       * (SLEEP_FADE_US) - and then power.c cuts the light. The first frame
       * is the screen exactly as it was, so nothing jumps. */
      s_sleep_stage = -1;
      s_sleep_dim0 = s_dim_k;
      s_sleep_mark_us = gfx_due_us();
      power_sleep_shown();
      s_sleep_mark = true;
      klog("P4", "sleep: wind-down from dim %d on screen %d", s_dim_k, (int)s_screen);
      ramp_begin(RAMP_SLEEP_DARK);
    } else if (s_sleep_mark && power_sleep_pending() && !asleep_now) {
      const int64_t up = gfx_due_us() - s_sleep_mark_us;
      /* The wind-down's three parts, each reported (ramp_end() ignores a
       * part already ended); the hold between the last two draws nothing. */
      if (up >= SLEEP_OUT_US && s_ramp.what == RAMP_SLEEP_DARK) {
        ramp_end(RAMP_SLEEP_DARK);
        ramp_begin(RAMP_SLEEP_IN);
      }
      if (up >= SLEEP_OUT_US + SLEEP_IN_US) ramp_end(RAMP_SLEEP_IN);
      if (up >= SLEEP_OUT_US + SLEEP_IN_US + SLEEP_HOLD_US + SLEEP_FADE_US) ramp_end(RAMP_SLEEP_OUT);
      else if (up >= SLEEP_OUT_US + SLEEP_IN_US + SLEEP_HOLD_US && s_ramp.what == NULL) ramp_begin(RAMP_SLEEP_OUT);
      if (up < SLEEP_OUT_US) {
        const float t = (float)up / (float)SLEEP_OUT_US;
        const int k = s_sleep_dim0 + (int)((float)(SLEEP_DARK_K - s_sleep_dim0) * ease_ui(t) + 0.5f);
        if (k != s_dim_k) {
          s_dim_k = k;
          ui_render(render_screen, NULL);
          lift_drew = true; /* paced like the dim, above */
          lifting = true;
        }
      } else {
        const int64_t u = up - SLEEP_OUT_US;
        int k;
        if (u < SLEEP_IN_US) {
          k = (int)(ease_ui((float)u / (float)SLEEP_IN_US) * 255.0f + 0.5f);
        } else if (u < SLEEP_IN_US + SLEEP_HOLD_US) {
          k = 255;
        } else {
          float t = (float)(u - SLEEP_IN_US - SLEEP_HOLD_US) / (float)SLEEP_FADE_US;
          if (t > 1.0f) t = 1.0f;
          k = 255 - (int)(ease_ui(t) * 255.0f + 0.5f);
        }
        if (k != s_sleep_stage) {
          s_sleep_stage = k;
          ui_render(render_sleep, &s_sleep_stage);
          lift_drew = true;
          lifting = true;
        }
      }
    } else if (s_sleep_mark && !power_sleep_pending() && !asleep_now) {
      /* Called off by a touch: the screen comes back over MOTION_WAKE_MS,
       * from wherever the wind-down had got to. Still darkening: the scrim
       * lifts from its level. The mark up: the mark leaves first, then the
       * picture comes up from the ground (lift_at). It was one frame. */
      s_sleep_mark = false;
      if (anim_active()) {
        /* Called off by a key that started a move: the move lifts it. */
        move_takes_scrim(s_sleep_stage >= 0 ? 255 : s_dim_k, MOTION_WAKE_MS);
      } else {
        if (s_sleep_stage >= 0) lift_start(255, s_sleep_stage, MOTION_WAKE_MS);
        else lift_start(s_dim_k, 0, MOTION_WAKE_MS);
        ui_render(render_screen, NULL);
        lifting = true;
      }
    }

    if (!down) {
      power_end_wake_gesture();
      wake_since_us = 0;
    }
    if (power_wake_gesture()) {
      /* Swallow the press that woke the screen - but only for as long as a
       * press can plausibly last.
       *
       * The flag is cleared by the finger lifting, which is normally the
       * next thing that happens. If anything stops that being seen - a
       * dropped read on the bus the codec shares, or a stage that got put
       * back to sleep underneath the wake - the UI would go permanently
       * deaf, which is the worst failure this screen has. A ceiling costs
       * nothing and makes that impossible. */
      const int64_t now = esp_timer_get_time();
      if (wake_since_us == 0) wake_since_us = now;
      if (now - wake_since_us < 1200000) {
        /* The wake's lift runs under this press: straight back while it does,
         * or its 240 ms would be a frame every 40 ms. */
        return lifting ? 0 : 20;
      }
      power_end_wake_gesture();
      wake_since_us = 0;
      klog("P4", "wake gesture outlived a press - releasing the UI");
    }

    /*
     * A held report is dismissed by the touch that lands on it, wherever it
     * lands, and that touch does nothing else.
     *
     * Handled at the DOWN edge and swallowed until the finger lifts, rather
     * than at the release, because a tap on empty screen never reaches the
     * release path at all - hit_test() returns -1, `held` stays -1, and the
     * branch below is skipped. A report on the SHOOT screen covers nothing but
     * picture, so "tap anywhere" is the only gesture that always works.
     */
    if (!down) swallow_touch = false;
    const bool counting = s_timer_end_us != 0 && s_screen == SCR_SHOOT;
    if (down && s_shot_hold && !swallow_touch && (!counting || landed)) {
      /* Under HOLD a report can land while the self-timer counts. The count
       * owns the finder: a tap that lands during it cancels it, and the
       * report waits for the next one, as it does for a key (key_acts). A
       * thumb that was already resting is not a tap: the report stays held
       * and shutter_now() clears it when the count ends. Once per contact: a
       * finger already swallowed - this one, a palm, a drift - is not a
       * second tap. */
      if (counting) timer_cancel("Timer cancelled");
      else shot_hold_ack();
      swallow_touch = true;
    }
    if (swallow_touch) {
      s_swipe.on = false;
      return lifting ? 0 : 20;
    }

    if (down) {
      /* Touch reports in panel space, so the same quarter turn applies in
       * reverse: touch y is the logical x. */
      const int lx = ty;
      const int ly = DISPLAY_H_RES - 1 - tx;

      /* A swipe under way: follow it, press nothing. Judged on the lift. */
      if (s_swipe.on && !landed) {
        s_swipe.x = (int16_t)lx;
        s_swipe.y = (int16_t)ly;
        return 20;
      }
      s_swipe.on = false;

      /*
       * The palm.
       *
       * With the chrome on the hand's side, the base of the thumb rests where
       * the controls now are. Three rules keep a rest from being a press: a
       * contact that begins on the hand's edge is not a finger, and a contact
       * that travels more than TOUCH_DRIFT px from where it landed, or stays
       * down longer than PURE_TAP_MAX_MS, is not a tap - it is released with
       * nothing fired and ignored until it lifts. A tap rocks by a millimetre
       * or two; 40 px is 4.7 mm. The release happens while the finger is
       * still down, so the pressed paint goes and the person sees the press
       * drop rather than finding out at the lift.
       */
      if (held == -1 && (at_hand_edge(lx) || s_sleep_mark)) {
        /* A palm on the edge, or a tap on the going-to-sleep mark: the
         * latter has already called the sleep off through power_activity()
         * and must not also press whatever the mark is covering. */
        swallow_touch = true;
        return 20;
      }
      if (held != -1) {
        const int64_t held_ms = (esp_timer_get_time() - s_down_us) / 1000;
        const pure_tap_t tap = pure_tap_check(lx - s_down_x, ly - s_down_y, TOUCH_DRIFT, held_ms);
        if (tap != PURE_TAP_OPEN) {
          /* One line per contact: swallow_touch holds until the lift. */
          if (tap == PURE_TAP_DRIFTED) {
            klog("P4", "touch drifted %d,%d from %d,%d - not a tap", lx, ly, s_down_x, s_down_y);
          } else {
            klog("P4", "touch held %d ms at %d,%d - not a tap", (int)held_ms, s_down_x, s_down_y);
          }
          s_pressed = -1;
          held = -1;
          swallow_touch = true;
          ui_render(render_screen, NULL);
          return 20;
        }
      } else {
        s_down_x = lx;
        s_down_y = ly;
        s_down_us = esp_timer_get_time();
      }
      /* A finger on the review after a shot: the person is looking at it.
       * It is not pulled back to the finder from under them, and the shutter
       * goes back to only opening the finder. BACK still goes there. */
      if (s_screen == SCR_PHOTO) s_first_review_us = 0;
      region = undo_hit(lx, ly) ? IT_UNDO : hit_test(lx, ly);
      if (landed && held == -1 && region < 0 && s_screen == SCR_SHOOT && s_timer_end_us != 0) {
        /* A tap on the picture while it counts is the cancel the caption
         * asks for. Only a contact that lands during the count: a thumb
         * already resting on the picture when it starts is the framing grip.
         * MENU, LOOK and TIMER keep their own answers, and each ends the
         * count too: MENU and LOOK leave SHOOT (timer_poll), TIMER OFF
         * cancels in activate(). */
        timer_cancel("Timer cancelled");
        swallow_touch = true;
        return 20;
      }
      if (landed && held == -1 && region < 0 && ly < SH_BAR_Y && sh_first_use_shown() &&
          (s_sh_live & (1u << sh_pane_at(lx, ly)))) {
        /* Before the first photograph, a tap on the picture is someone
         * looking for the shutter on the glass (#247). The pill says where
         * it is; the toast says it under the finger. */
        toast("Press the shutter on top.");
        swallow_touch = true;
        ui_render(render_screen, NULL);
        return 20;
      }
      if (landed && held == -1 && region < 0 && s_screen == SCR_PHOTO && s_dialog == DLG_NONE &&
          in(lx, ly, ph_well_x(), PH_TOP, PH_W, PH_H)) {
        /* On the photograph itself: nothing there is a target, so the
         * contact is watched as a swipe instead (#247). A tap that does not
         * travel still stops the review's clock, above, and does nothing
         * else, as it always did. */
        s_swipe.on = true;
        s_swipe.x0 = s_swipe.x = (int16_t)lx;
        s_swipe.y0 = s_swipe.y = (int16_t)ly;
        return 20;
      }
    }

    if (!down && s_swipe.on) {
      s_swipe.on = false;
      const int dir = pure_swipe_dir(s_swipe.x - s_swipe.x0, s_swipe.y - s_swipe.y0,
                                     PURE_SWIPE_TRAVEL_PX, PURE_SWIPE_OFF_AXIS_PX);
      if (dir != 0 && s_screen == SCR_PHOTO && s_dialog == DLG_NONE) {
        /* Leftwards brings the next photograph in, the way a page turns,
         * whichever hand holds the camera: reading order does not mirror. */
        photo_step(-dir);
        ui_render(render_screen, NULL);
      } else if (dir == 0 && s_screen == SCR_PHOTO && s_dialog == DLG_NONE &&
                 (esp_timer_get_time() - s_down_us) / 1000 <= PURE_TAP_MAX_MS) {
        /* A tap that stayed put is the pin (0.4.73). A finger that rested
         * on the picture longer than a tap is a grip, and pins nothing. */
        photo_pin(s_swipe.x0, s_swipe.y0);
        ui_render(render_screen, NULL);
      }
      return 20;
    }

    if (down && region != s_pressed) {
      /* Press paints; activation waits for the release, so a finger that
       * lands on the wrong thing can be slid off it. */
      s_pressed = region;
      held = region;
      if (region >= 0 && !press_dead(region) && config_bool("body.sounds.ui", true)) audio_tick();
      ui_render(render_screen, NULL);
    } else if (!down && held != -1) {
      const int fired = (s_pressed == held) ? held : -1;
      s_pressed = -1;
      held = -1;
      if (fired == IT_UNDO) {
        undo_delete();
      } else if (fired != -1) {
        /* Touch sets focus as well as acting, so the two input models never
         * disagree about what is selected. */
        if (s_dialog != DLG_NONE) s_dlg_focus = fired;
        else if (fired != IT_BACK && fired < item_count(s_screen)) s_focus[s_screen] = fired;
        s_by_hand = true;
        activate(fired);
        s_by_hand = false;
      } else {
        ui_render(render_screen, NULL);
      }
    }

    /*
     * A press or a key above may have started a move. Nothing below this line
     * may present while it is pending.
     *
     * Opening SHOOT is the case that showed it: go() drew the viewfinder onto
     * the canvas and stashed it for the card to grow into, and then this same
     * pass reached the SHOOT tail below - `s_screen` was already SCR_SHOOT and
     * nothing was held - which presented the finished screen at full size.
     * The next pass played the open move from the card, and the pass after
     * that arrived at the same screen again. Seen from the glass: the
     * destination flashes, snaps back to a card, and grows. The move owns the
     * panel from the pass that starts it; the viewfinder gets it back when the
     * move has landed.
     */
    if (anim_active()) return 0;

    /* The nodes are only asked for frames while the viewfinder is up. Left
     * running behind a menu it would be four sensors and four UARTs burning
     * battery to fill a buffer nobody reads. */
    viewfinder_run(s_screen == SCR_SHOOT);
    finder_measure_poll();

    const capture_stage_t cstage = capture_stage();
    if (cstage == CAPTURE_DONE) {
      if (s_shot_seen_us == 0) {
        /* The first pass on which the report exists, which is the only place
         * the UI learns that a capture failed or came back short. The strip
         * has said so since draw_capture_banner() was written; a strip in the
         * corner of a viewfinder someone has already lowered says it to
         * nobody. land_start() puts the landed cells in the shade before the
         * review below can stash them. */
        land_start();
        capture_report_t r;
        capture_last(&r);
        /* A full or absent card arrives here too - it is a failed report with
         * a STORAGE err_code, not a separate path - so this one call covers
         * both halves of the requirement. */
        if (!r.ok || r.stored < r.online) {
          audio_warning();
          /* capture.c refused it for the card (an SD_ code). If the pill
           * already said so, it pulses: the answer is where it was. */
          if (!r.ok && strncmp(r.err_code, "SD_", 3) == 0 && s_screen == SCR_SHOOT &&
              sh_card_pill(sd_status()) != NULL)
            s_pill_pulse_us = esp_timer_get_time();
        } else {
          /*
           * The sound the body has always had for this and has never made.
           *
           * audio.h describes audio_sync() as "two short pitched taps, 45 ms
           * apart, as the four marks on the screen close on a point. The UI
           * fires it at that moment" - and the UI fired it nowhere. Five
           * voices, three used, and the two unused ones were both the ones
           * that mean it worked: the camera warned five ways when something
           * went wrong and was silent when four cameras landed a photograph.
           *
           * This is that moment: the pass on which the report first exists,
           * which is the pass the banner first draws the marks on.
           */
          audio_sync();
        }

        /*
         * The first photograph is the one that measures the four cameras
         * against each other.
         *
         * ui.c has said for as long as the wigglegram player has existed that
         * step 2 of the offset rule - the live device calibration - does not
         * exist on this body, so every capture on every card plays untouched.
         * This is where it starts existing, and the first frame someone
         * actually takes is better data than any calibration card: it is
         * pointed at something with structure in it, at a distance they
         * chose, at the exposure they wanted.
         *
         * Started here, at the moment the report is up; measured on its own
         * task (calib_task), stored and announced by calib_poll() below.
         */
        if (r.ok && r.stored >= 2 && !config_bool("body.calibration.done", false)) {
          calib_start(r.dir, r.id);
        }
        if (s_shot_queued) {
          /* The press taken while saving: the next photograph starts now,
           * review or none, with no timer in front of it - a timed press
           * was queued at the count's end. shutter_now() acknowledges the
           * report and clears s_shot_seen_us, so the queued shot's own
           * report is seen when it lands. */
          s_shot_queued = false;
          shutter_now();
        } else if (r.ok && r.stored >= 2 && s_screen == SCR_SHOOT && s_timer_end_us == 0) {
          /* Not while the self-timer counts: the review would leave SHOOT and
           * cancel the count (timer_poll). The count owns the finder; the
           * report stays on SHOOT's banner, acknowledged by its own clock or
           * by shutter_now() at the count's end. */
          const int hold_s = config_int("shoot.displayAfterShotS", 2);
          if (hold_s != 0) {
            /* One loop of the wiggle is about three seconds with the load;
             * a shorter AFTER SHOT still gets the loop, HOLD gets no clock. */
            s_review_span_us = hold_s < 0 ? 0
                                          : (int64_t)(hold_s < MOTION_REVIEW_MIN_S ? MOTION_REVIEW_MIN_S : hold_s) * 1000000 +
                                                (int64_t)MOTION_REVIEW_TAIL_MS * 1000;
            first_review_open(&r);
          }
        }
      }
      /*
       * -1 is HOLD: keep the report up until someone acknowledges it.
       *
       * It used to be multiplied straight into the deadline, so -1 gave a
       * deadline one second in the PAST and the report was acknowledged on the
       * first pass - hold behaved exactly like 0, which is the one value it
       * is supposed to be the opposite of. 0 still means no hold at all: the
       * comparison below is > 0 microseconds elapsed, which the next pass
       * satisfies.
       */
      const int hold_s = config_int("shoot.displayAfterShotS", 2);
      if (s_shot_seen_us == 0) {
        /* shutter_now() above handed the report to the queued shot: there
         * is nothing left to hold or to time out. */
      } else if (hold_s < 0) {
        s_shot_hold = true;
      } else if (esp_timer_get_time() - s_shot_seen_us > (int64_t)hold_s * 1000000) {
        capture_ack();
        s_shot_seen_us = 0;
        if (s_screen == SCR_GALLERY) gallery_refresh();
        ui_render(render_screen, NULL);
      }
    } else if (cstage == CAPTURE_IDLE) {
      s_shot_seen_us = 0;
      s_shot_hold = false;
    }

    /* A capture in progress, a gallery still decoding, and a toast on its way
     * out all change the screen without anyone touching anything. */
    /* The wipe is the fourth: DELETE ALL PHOTOS runs on the gallery task for
     * up to a minute on a full card, and the DELETING n OF m line on the
     * storage screen is the only thing that says it is still going. */
    /* A toast that has run its time leaves here, between frames, and the
     * repaint below is what takes it off the screen. */
    if (toast_expired()) s_toast[0] = '\0';
    /* Both stepped on every pass. A cell easing in keeps the 20 ms pace the
     * landing does only once every transfer has ended (SAVING): before that
     * the other lenses can still be receiving, and a present every 20 ms puts
     * the compositor's cache writeback in the UART window (#158). There the
     * cells step on the pass that runs anyway, 60 ms on SHOOT, 90 elsewhere. */
    const bool arriving = in_step(cstage);
    const bool landing = land_step() || (arriving && cstage == CAPTURE_WRITING);
    const bool busy = cstage != CAPTURE_IDLE ||
                      (s_screen == SCR_GALLERY && gallery_loading()) ||
                      (s_screen == SCR_STORAGE && gallery_deleting()) || s_toast[0] != '\0';

    /*
     * The wigglegram advances here, above the busy branch rather than in the
     * tail, so that a toast or a capture banner over the photograph does not
     * freeze the picture underneath it. It is a state step and not a draw: it
     * moves the frame index and says whether the screen owes a repaint.
     *
     * It is asked only on the screen that has one, and only with no finger
     * down - a press repaints on its own edge, and stepping a frame under a
     * held button would fight it for the canvas.
     */
    const bool wig_moved = (s_screen == SCR_PHOTO && held == -1) ? wiggle_tick() : false;

    if (held == -1 && s_screen != SCR_SHOOT && (busy || wig_moved)) {
      if (!lift_drew || wig_moved) ui_render(render_screen, NULL);
      /*
       * 90 ms is the busy cadence; a wiggle frame that is only waiting for its
       * own deadline goes back round at the loop's own 20 ms so the next
       * deadline is not missed by 70.
       *
       * A PLAYING wigglegram keeps the 20 ms pass even while something is busy.
       * #160 could take the 90 ms here because its deadline was a whole frame
       * period, 66..200 ms; a crossfade sub-step is ~33 ms, so 90 ms would make
       * the swing run at a third speed for as long as a toast was up - and a
       * toast is exactly what FAVOURITE raises on this screen.
       */
      const bool wig_pacing = s_screen == SCR_PHOTO && s_wig_play;
      /* And a capture landing: its colour leaves over 180 ms, and at 90 ms a
       * pass that is two frames, a step and not a fade. With the links idle
       * it goes straight back round, as on SHOOT. */
      if (lifting) return 0;
      if (landing && cstage != CAPTURE_TRIGGERING && cstage != CAPTURE_READING) return 0;
      return (busy && !wig_pacing && !landing) ? 90 : 20;
    }

    /*
     * Once a second: was a frame DUE, and did one come out?
     *
     * A stuck preview has three quite different causes and they are
     * indistinguishable from the outside. The pump is known to keep running -
     * measured at 5-6.7 fps while the screen looked frozen - so the question is
     * what the UI is doing. If frames advance, the compositor is running and
     * the panel is stale; if they stop while a frame was owed, the UI is
     * looping without presenting; if the loop stops entirely, ui_liveness()
     * says so to a host, because nothing running on this task can.
     *
     * "Was a frame due" is the whole of issue #140. The test used to be "did a
     * frame come out", which an idle screen legitimately fails - it presents
     * only when something changes - so the line fired every second forever and
     * emptied the klog ring of the boot evidence someone needed. The decision
     * lives in ui_health_step() (pure.c, host-tested) together with the
     * reasoning and the rejected alternatives; this block supplies the two
     * facts and prints the edges.
     *
     * `present_due` is the tail of this pass, below: the SHOOT screen with
     * nothing latched is the one path that presents unconditionally. The busy
     * path presents and returns before reaching here, and a latched press
     * means no repaint is owed - which is why the latch is watched separately
     * rather than folded into the stall.
     */
    {
      const int64_t ui_now_us = esp_timer_get_time();
      if (ui_now_us - s_ui_report_us >= 1000000) {
        s_ui_report_us = ui_now_us;
        uint32_t ui_frames = 0;
        gfx_stats(&ui_frames, NULL);
        const bool frames_advanced = ui_frames != s_ui_last_frames;
        /* A playing wigglegram is the second screen that owes frames, and it
         * has to be counted or a photograph that stopped moving would read as
         * a settled screen. It is stated as "playback is running" rather than
         * "a frame is due on THIS pass", which is the only truthful form at
         * this resolution: the check is once a second, a frame falls every
         * 66-200 ms, and sampling the deadline would answer false on five
         * passes out of six while the screen was in fact painting eight times
         * a second. A photograph that is NOT playing - still loading, one
         * frame, a quad - owes nothing and says so. */
        /* A playing wigglegram owes frames only while it is actually stepping.
         * Under a DELETE dialog or an in-flight capture wiggle_tick() pauses -
         * s_wig_play stays set so the swing resumes in place, but nothing is due
         * and nothing comes out, so a paused photo must read as owing nothing or
         * the health watch calls the pause a stall (#161: paused owes none). */
        const bool wig_presenting = s_screen == SCR_PHOTO && s_wig_play &&
                                    s_dialog == DLG_NONE && cstage == CAPTURE_IDLE;
        const bool present_due = held == -1 && (s_screen == SCR_SHOOT || wig_presenting);
        const bool latched = held != -1 || s_pressed != -1;
        switch (ui_health_step(&health, present_due, frames_advanced, latched)) {
          case UI_HEALTH_STALLED:
            klog("P4", "ui STALLED on screen %d - a frame was due, frames stuck at %lu",
                 (int)s_screen, (unsigned long)ui_frames);
            break;
          case UI_HEALTH_PRESENTING:
            klog("P4", "ui presenting again on screen %d, frames %lu", (int)s_screen,
                 (unsigned long)ui_frames);
            break;
          case UI_HEALTH_STALL_ENDED:
            klog("P4", "ui stall over on screen %d without a frame - nothing owed now",
                 (int)s_screen);
            break;
          case UI_HEALTH_LATCH_STUCK:
            klog("P4", "ui press latched %d s on screen %d (held %d pressed %d) - no lift",
                 PURE_UI_LATCH_TICKS, (int)s_screen, held, s_pressed);
            break;
          case UI_HEALTH_LATCH_CLEARED:
            klog("P4", "ui press released on screen %d", (int)s_screen);
            break;
          case UI_HEALTH_QUIET:
            break;
        }
        /* Published for ui_liveness(), so a host reading GET_RUNTIME_STATS gets
         * the same latched answer as the klog rather than having to find the
         * line in a ring that may already have rolled past it. */
        s_ui_stalled = health.stalled;
        s_ui_last_frames = ui_frames;
      }
    }

    /* The viewfinder repaints on the link's clock, not the panel's: it is the
     * one screen that presents with nothing having been touched. */
    if (s_screen == SCR_SHOOT && held == -1) {
      /* Not over the sleep's mark: the wind-down draws it, and the finder
       * drawn after it on the same pass took it off the glass again. */
      if (!lift_drew && !(s_sleep_mark && s_sleep_stage >= 0)) ui_render(render_screen, NULL);
      /* Paced against the link, not the panel: new frames arrive a few times
       * a second at best. A landing capture is paced against the panel
       * instead, so its 180 ms return is a fade and not three steps, and so
       * is the card pill's pulse, whose 140 ms out would be two frames at
       * 60, and the countdown's ring, which eases every frame. A lift goes
       * straight back round so it is one too. The ring gives up its 20 ms
       * while a capture's frames cross the links (TRIGGERING, READING): a
       * count can start under a transfer, and a present every 20 ms there
       * puts the compositor's cache writeback in the UART window (#158). It
       * eases on the 60 ms pass until SAVING. The pill's pulse gives up its
       * 20 ms there too: a card refusal can raise it on the pass that starts
       * a queued shot, and even a refused capture probes the nodes. The stage
       * is read again here: that shot started after cstage was taken. */
      if (lifting) return 0;
      const capture_stage_t st = capture_stage();
      const bool links_busy = st == CAPTURE_TRIGGERING || st == CAPTURE_READING;
      const bool ring_paced = s_timer_end_us != 0 && !links_busy;
      /* The landing and the pill's pulse are short, so with the links idle
       * they go straight back round, a frame a refresh: on the 20 ms pass
       * they were a frame every other one, 33 fps (#248). The countdown's
       * ring keeps the 20 ms pass: it runs for seconds, and a finder drawn
       * back to back for that long starves the panes' own decode. */
      if ((landing || pill_pulsing()) && !links_busy) return 0;
      return (landing || ring_paced) ? 20 : 60;
    }
    /* A lift (undim, wake, a sleep called off) repaints every pass it runs;
     * at the loop's 20 ms on top of the draw it would be a frame every 40. */
    return lifting ? 0 : 20;
  }
}

static void ui_task(void *arg) {
  (void)arg;
  ui_boot();
  for (;;) vTaskDelay(pdMS_TO_TICKS(ui_pass()));
}

esp_err_t ui_start(void) {
  if (!display_ready()) return ESP_ERR_INVALID_STATE;
  if (!s_launch_set) ui_set_launch_index(0);

  esp_err_t err = gfx_init();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "compositor unavailable: %s", esp_err_to_name(err));
    return err;
  }
  /* The queue exists before the handler is registered, or a press arriving
   * between the two would be dropped by on_button's NULL guard. */
  s_btn_q = xQueueCreate(4, sizeof(btn_event_t));
  if (s_btn_q == NULL) {
    /* Not fatal: the touch panel is the primary input and a camera with no
     * physical keys is what this body already is. Said out loud because a
     * silently dead shutter pin is exactly the ambiguity this fix removes. */
    ESP_LOGE(TAG, "no room for the button queue - physical keys will do nothing");
  }
  buttons_on_press(on_button);

  ESP_LOGI(TAG, "UI_READY %dx%d landscape via PPA", UI_W, UI_H);
  TaskHandle_t ui_h = NULL;
  /* 8192, not 6144. The ROLL screen calls qr_encode(), which puts roughly
   * 1.4 KB of bitfields and codeword buffers on this stack - two 456-byte
   * module grids plus 562 bytes of codewords - on top of whatever the draw
   * path already uses. That figure is CALCULATED from the sizes in qr.c, not
   * measured on a board, so the margin is deliberate: an overflow here would
   * land on a repaint and read as a display or touch fault rather than as a
   * QR encoder. Confirm against GET_RUNTIME_STATS on the first bench run that
   * opens the ROLL screen with a Roll assigned - that is what the per-task
   * high-water figure is for. */
  /*
   * Pinned to CPU1, away from the link interrupts.
   *
   * gfx_present() does a blocking PPA rotate and a DPI handoff over two
   * 768 KB PSRAM framebuffers, and the cache maintenance underneath runs
   * inside a critical section - interrupts off on the running core for 1-2 ms
   * while it writes back up to 256 KB of L2. The UART RX FIFO is 128 bytes,
   * with its full threshold at 32 (cam_link.c), so the ISR has 96 bytes of
   * headroom: about 320 us at the 3 Mbaud the link runs at
   * (NL_BAUD_PREFERRED), about 1.04 ms at the 921600 fallback. A present that
   * lands on the core owning the link ISRs overruns the FIFO and the frame in
   * flight is lost.
   *
   * That is what made captures fail while CAMERA_TEST passed over the same
   * wire: capture_fire sets s_stage, the loop below treats a capture as
   * "busy" and presents every 60-90 ms for the whole transfer, and
   * CAMERA_TEST - which never touches s_stage - presents nothing at all. The
   * arithmetic matches what the bench saw: 14-73 bytes lost past a 128-byte
   * FIFO is a 1.5-2.2 ms window, far too short for a flash erase and exactly
   * a cache writeback.
   *
   * camlink_init() runs from app_main on CPU0, so the link ISRs are there.
   * Keeping the compositor on CPU1 lets both run at full rate instead of
   * trading the preview against the shutter.
   */
  /* Checked, like capture.c does. A UI task that was never created leaves a
   * board that boots, logs UI_READY and then stays dark for ever - which
   * reads as a display or touch fault rather than as an out-of-memory. */
  if (xTaskCreatePinnedToCore(ui_task, "ui", TASK_STACK_UI, NULL, UI_PRIO, &ui_h, 1) != pdPASS) {
    ESP_LOGE(TAG, "no room for the ui task");
    return ESP_ERR_NO_MEM;
  }
  taskmon_register_sized("ui", ui_h, TASK_STACK_UI);

  return ESP_OK;
}
