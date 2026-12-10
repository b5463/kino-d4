// What the node server's files share and nothing else may use. Everything here
// runs on the server task, one request at a time, so none of it locks.
#ifndef CAMNODE_NODE_INTERNAL_H
#define CAMNODE_NODE_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "esp_camera.h"

/* ---- replies (node_server.c) ---- */

/** Send `json` as the reply to `seq` and free it. NULL sends INTERNAL_ERROR. */
void node_send_json(uint8_t type, uint32_t seq, cJSON *json);
void node_send_nack(uint8_t type, uint32_t seq, const char *code, const char *message);

/* ---- the held frame (node_server.c) ---- */

bool node_frame_held(void);
/** Give the held frame back to the driver, if one is held. */
void node_frame_drop(void);
/** Hold `fb` as the frame READ serves. Returns its id. */
uint32_t node_frame_hold(camera_fb_t *fb);
/** Record which CAPTURE made the held frame, its CRC and its freshness, so
 *  STATUS can repeat them when the CAPTURE reply is lost on the way. */
void node_frame_describe(uint32_t seq, const char *crc_hex, bool fresh);

uint32_t node_heap_kb(void);
uint32_t node_psram_kb(void);

/** Drop what the UART and the decoder hold: bytes from before a rate change. */
void node_link_drop_rx(void);

/* ---- sync edge (node_sync.c) ---- */

/** Arm the SYNC_IN edge counter. False when the input could not be armed. */
bool node_sync_init(void);
void node_sync_snapshot(uint32_t *seq, int64_t *edge_us, uint32_t *raw, uint32_t *rejected);
void node_sync_add_json(cJSON *json);

/* ---- capture (node_capture.c) ---- */

void node_handle_capture(uint32_t seq, cJSON *req);

/* ---- firmware update (node_fw.c) ---- */

void node_fw_confirm_running(void);
void node_fw_idle_poll(void);
void node_handle_fw_begin(uint32_t seq, cJSON *req);
void node_handle_fw_chunk(uint32_t seq, const uint8_t *payload, size_t len);
void node_handle_fw_end(uint32_t seq);
void node_handle_fw_abort(uint32_t seq);

/* ---- link speed (node_baud.c) ---- */

/** The rate the UART is at now. */
uint32_t node_baud(void);
/** A request decoded at the current rate: the switch is no longer provisional. */
void node_baud_confirm(void);
/** Put the link back on the default once a switch has gone unconfirmed. */
void node_baud_poll(void);
void node_handle_set_baud(uint32_t seq, const cJSON *req);

#endif
