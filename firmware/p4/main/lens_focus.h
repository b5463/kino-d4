// One focus across the lenses of an autofocus bank (#319).
#ifndef KINO_LENS_FOCUS_H
#define KINO_LENS_FOCUS_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * A node with an OV5640 autofocus module can search for focus and can park
 * its lens on a position (NL_CMD_FOCUS). The body decides when.
 *
 *   party-auto   a press never waits for a search. The lenses search after
 *                each shot and after the bank wakes, all at once, and are
 *                then parked together on the median of what they found, so
 *                the four frames share one focus. Since 2026-12-29 the
 *                lenses first agree on a subject (lfr_agree): those within
 *                70 of 255 of each other keep what their own searches
 *                found, the rest go to that group's median. A press that arrives
 *                during a search ends it and shoots at the last median.
 *                A search that finds nothing leaves the last median in
 *                place. While a host holds the focus (CAMERA_FOCUS lock)
 *                nothing searches. Measured on KD4-D121BC, 2026-12-28: one
 *                search took from under 1.7 s to never, which is why it is
 *                not in front of the trigger.
 *   party-fixed  no search: each lens parked on its stored position
 *                (body.focus.camN, written by CAMERA_FOCUS store-fixed).
 *                With nothing stored the lens is released to its rest,
 *                which is far focus.
 *   manual       each lens parked where CAMERA_FOCUS set last put it.
 *
 * `wiggle.focusMode` holds the mode. Positions on this interface are the
 * contract's 0..255; the node's drive is 0..1023 and the body divides by 4.
 *
 * Nothing here runs on a bank of OV3660 nodes: lensfocus_fitted() is false
 * and every entry returns at once.
 */

#define LENSFOCUS_CAMS 4
/* party-fixed: no lens moves unless a position was stored for it. A search
 * takes up to 4 s in a dark room and the finder's lens cannot search while
 * it serves the finder (focus.c on the node), so party-auto is a choice, not
 * the default (#319). */
#define LENSFOCUS_DEFAULT_MODE "party-fixed"

typedef struct {
  bool fitted;          /* this lens has a focus drive and its program is loaded */
  char state[12];       /* idle | searching | locked | failed (the contract's FocusState) */
  int position;         /* 0..255, -1 until the lens has been driven */
  bool locked;
} lensfocus_cam_t;

/** Any online lens with a focus drive. */
bool lensfocus_fitted(void);
/** "party-auto", "party-fixed" or "manual". */
const char *lensfocus_mode(void);
/** What is known of one lens, from the last exchange with it. */
void lensfocus_cam(int cam, lensfocus_cam_t *out);

/** What a press did about focus, for the capture's log and reply. */
typedef struct {
  bool ran;                       /* a focus step was taken at all */
  uint32_t ms;                    /* what it cost the press */
  uint32_t searched, focused;     /* bit per lens */
  int position[LENSFOCUS_CAMS];   /* 0..255, -1 for a lens not driven */
  int found_at[LENSFOCUS_CAMS];   /* 0..255, where a lens's own search stopped; -1 if it found nothing */
} lensfocus_report_t;

/** Once, from capture_init(). */
void lensfocus_init(void);
/** After a shot is stored and after the bank wakes: asks for a search in
 * the background. Returns at once. */
void lensfocus_kick(void);

/** Before the trigger, with the capture lock held. `ask` is the lenses in
 * this capture. Never fails a capture: a lens that cannot be focused shoots
 * where it stands. */
void lensfocus_before_capture(uint32_t ask, lensfocus_report_t *out);

/** CAMERA_FOCUS trigger: a search on every fitted lens, and the result held
 * until lensfocus_hold(false). ESP_ERR_NOT_FOUND when no lens is reachable. */
esp_err_t lensfocus_search_all(lensfocus_report_t *out);
/** CAMERA_FOCUS lock: keep the lenses where they are across presses. */
void lensfocus_hold(bool hold);
bool lensfocus_held(void);
/** CAMERA_FOCUS set: park one lens, 0..255. `code` gets the refusal. */
esp_err_t lensfocus_set(int cam, int position, const char **code);
/** CAMERA_FOCUS store-fixed: each lens's position becomes party-fixed's.
 * After searches from the host that is the middle of what the lens's own
 * searches found (up to the last 8), otherwise where it stands. Returns a
 * bit per lens stored; 0 when no lens holds a position. */
uint32_t lensfocus_store_fixed(void);

#endif
