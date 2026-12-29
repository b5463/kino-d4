#ifndef P4_KDP_SERVER_H
#define P4_KDP_SERVER_H

#include <stdbool.h>

#include "esp_err.h"

typedef struct {
  char serial[16];    /* "KD4-3A2B1C" — stable, from the factory MAC */
  char device_id[16]; /* "kino-3a2b1c" */
  char session_id[16];/* "boot-N" — new every boot */
} kdp_identity_t;

/**
 * The hardware revision GET_DEVICE_INFO reports as `hardware`.
 *
 * A define rather than a literal in the handler because the About screen now
 * shows the same string, and two literals are how the display and the host
 * would eventually disagree about which board this is.
 */
#define KDP_HARDWARE_REV "V1"

esp_err_t kdp_server_start(const kdp_identity_t *identity);

/** Move a device token that an earlier firmware saved into the config
 * document (Studio provisioning, <= 0.4.22) into roll_state, and blank it
 * there. Call once after roll_state_init(). No-op when there is none. */
void kdp_server_import_roll_credential(void);

/**
 * Run `fn` on the network worker, the task that carries ROLL_CREATE for a
 * host: for the camera's own calls that reach the network (roll_pair.c). No
 * wait; false when the worker is not running or its queue is full.
 */
bool kdp_net_job_run(void (*fn)(void));

/**
 * The serial GET_DEVICE_INFO answers, as `kdp_server_start()` was handed it.
 *
 * Exists for the About screen, which used to read `config_str("device", "-")` -
 * a config key nothing in the firmware ever writes, so on hardware the row was
 * blank. The serial is derived from the factory MAC in `app_main()`; deriving it
 * a third time here would be a third copy of an invariant, so this hands back
 * the one the host is already being told.
 *
 * Never NULL. Empty until `kdp_server_start()` runs, which in `app_main()` is
 * well before `ui_start()` - but a caller that might run earlier should still
 * treat "" as "not known yet" rather than as the serial.
 */
const char *kdp_device_serial(void);

/**
 * The P4 die temperature, from the sensor GET_RUNTIME_STATS reports. False
 * before the server is up or when the sensor would not install.
 */
bool kdp_p4_temp_c(float *out);

/**
 * The favourite flag inside a capture's META.JSON, as MEDIA_FAVORITE writes it.
 *
 * Exposed so the body's own photograph screen can set the same flag the host
 * sets, through the same code. The alternative was a second META.JSON rewrite
 * in ui.c, which is how the two would eventually have disagreed about the
 * document's shape.
 *
 * THE CALLER MUST HOLD THE CARD - storage_acquire(STORAGE_USER_UI, ...) - for
 * the whole call. These read and rewrite a file on the SD bus, and they parse
 * through buffers whose only protection is that one lock.
 *
 * Returns ESP_ERR_INVALID_ARG for an id that is not a capture id,
 * ESP_ERR_NOT_FOUND when the capture has no META.JSON, ESP_ERR_NO_MEM, or
 * ESP_FAIL for a write that did not complete. There is deliberately no
 * media_favorite_get: readers take the flag from the gallery item or from
 * MEDIA_INFO, both of which come off the same META read that already happens.
 */
esp_err_t media_favorite_set(const char *id, bool fav);

/**
 * Write, or with `pivot` NULL remove, the capture's `pivot` block: the point
 * its wigglegram is pinned on, two fractions of the frame (0..1). The same
 * rules as media_favorite_set: the caller holds the card, and the errors
 * mean the same things. ESP_ERR_INVALID_ARG for a pin outside the frame.
 */
esp_err_t media_pivot_set(const char *id, const double *pivot);

#endif
