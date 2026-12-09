/* ui.c, part: layout: grid, header and button metrics, from_hand(), list and photo-well geometry. Included by ui.c only. */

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
