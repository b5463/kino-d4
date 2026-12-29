// The lens drive of an autofocus module (OV5640 with a voice coil), #319.
#ifndef CAMNODE_FOCUS_H
#define CAMNODE_FOCUS_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * The OV5640 carries a small processor that runs the focus search. Its
 * program is not in the sensor: the host writes it over SCCB after every
 * power-on, byte by byte, and that takes longer than the body waits for a
 * node to answer. So the load runs on its own task, after the link is up,
 * and focus is "loading" until it ends. A fixed-focus OV5640 takes the same
 * program and reports the same states; nothing moves. The node cannot tell
 * the two modules apart.
 */

/** Start the load. Does nothing on a sensor without the focus processor. */
void camfocus_start(void);

typedef struct {
  /* "none" no focus processor on this sensor, "loading", "load-failed",
   * "idle" lens released to its rest, "searching", "focused", "failed" the
   * last search ended without focus, "held" lens parked on a written
   * position, "busy" anything else (see raw). */
  const char *state;
  int raw;      /* the processor's status byte, -1 when not read */
  int position; /* lens drive 0..1023, -1 when not read */
} camfocus_status_t;

void camfocus_status(camfocus_status_t *out);

/** One search. Returns once the processor has taken the command; the search
 * itself is watched through camfocus_status(). ESP_ERR_INVALID_STATE until
 * the program is loaded. */
esp_err_t camfocus_trigger(void);
/** Lens back to its rest position, search stopped. */
esp_err_t camfocus_release(void);
/** Park the lens on `position` (0..1023), search stopped. */
esp_err_t camfocus_set_position(int position);

/** esp_timer time the lens was last told to move, 0 when never. */
int64_t camfocus_moved_us(void);

#endif
