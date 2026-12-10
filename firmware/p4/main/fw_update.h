// Firmware update: the P4's own image, and the four camera nodes' images
// through the P4 (contract FW_* 0x61..0x65, M8).
//
// One session at a time. A host sends FW_BEGIN naming a target, streams the
// image in FW_CHUNK frames, and sends FW_END; the target verifies the whole
// image against the SHA-256 the host named before anything is switched. For
// the P4 the bytes go into the OTA slot that is not running and the device
// restarts into it; for a node they go down its UART as NL_CMD_FW_* frames
// and the node restarts itself. Both sides boot with rollback armed: an image
// that does not reach a healthy state (the P4 45 s up with a frame drawn, or
// answering a host HELLO; a node answering HELLO) is rolled back by the bootloader on the next reset, which the P4 forces on
// a node by cycling the camera bank.
#ifndef KINO_FW_UPDATE_H
#define KINO_FW_UPDATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "pure.h"

typedef enum {
  FW_T_P4 = 0,
  FW_T_CAM1,
  FW_T_CAM2,
  FW_T_CAM3,
  FW_T_CAM4,
  FW_T_COUNT,
} fw_target_t;

/** A refusal in the contract's words: a reason code and one sentence. */
typedef struct {
  const char *code;
  const char *message;
} fw_refusal_t;

/** "p4", "cam1".."cam4" -> target; false for anything else (including "c6"). */
bool fw_update_target_parse(const char *s, fw_target_t *out);
const char *fw_update_target_name(fw_target_t t);

/**
 * Open a session. `sha256_hex` is 64 hex characters of the whole image;
 * `version` is what the target should report afterwards (may be "").
 * `signature_hex` is the request's Ed25519 signature, 128 hex characters, or
 * NULL: required and verified only when fw_update_signed(), ignored
 * otherwise (fw_rules.h, fwr_sig_check). On ESP_OK, *session_id and
 * *chunk_size are set; otherwise *why says what to NACK with.
 */
esp_err_t fw_update_begin(fw_target_t t, uint32_t size, const char *sha256_hex,
                          const char *version, const char *signature_hex,
                          uint32_t *session_id, uint32_t *chunk_size, fw_refusal_t *why);

/** True when this build carries a release public key and refuses an image
 *  without a valid signature. False: checksum only. FW_QUERY reports it. */
bool fw_update_signed(void);

/** One in-order slice of the image. */
esp_err_t fw_update_chunk(uint32_t session_id, uint32_t offset, const uint8_t *data, size_t len,
                          fw_refusal_t *why);

/**
 * Verify and apply. On the P4 the reply goes out first and the restart
 * follows a moment later; *verified is true only when the hash matched and
 * the image validated. A node target moves to "rebooting" and is watched by
 * fw_update_state().
 */
esp_err_t fw_update_end(bool *verified, fw_refusal_t *why);

/** Drop the open session, if any. Nothing is switched. */
void fw_update_abort(void);

/** True while a session is open, and from a verified P4 image until the
 *  restart it causes: the shutter is refused and a second BEGIN waits. */
bool fw_update_busy(void);

/**
 * Why a restart would cut something now, or PURE_RESTART_OK: an update
 * session or the restart after one, maintenance, or a photograph between its
 * trigger and its META.JSON (30 s stage rule). `force` lifts the capture
 * refusal only (pure_restart_gate). Any task; ask right before esp_restart().
 */
pure_restart_gate_t restart_gate(bool force);

/** restart_gate(false) == PURE_RESTART_OK. */
bool restart_safe_now(void);

/**
 * End a session no chunk has reached for PURE_FW_IDLE_MS (60 s), through the
 * same teardown as FW_ABORT; the target reports "error" with the reason.
 * Also confirms a new running image when it is due (fw_update_note_hello).
 * Called on kdp_server's 100 ms read loop, never from an esp_timer, so a host
 * that vanished mid-update cannot hold the shutter off for ever (#242).
 */
void fw_update_poll(void);

/**
 * While a session is open: true, the target, and the whole percent received.
 * For the glass. Lock-free on purpose: the UI task must not wait behind a
 * flash write, so the answer is true at the instant it is read.
 */
bool fw_update_progress(fw_target_t *target, int *percent);

/** The contract's FwTargetState for a target: idle | receiving | verifying |
 *  applying | rebooting | ready | error. Polling a rebooting node is what
 *  moves it on, so call this from FW_STATUS. */
const char *fw_update_state(fw_target_t t);
/** The last error for a target, or "" when there is none. */
const char *fw_update_error(fw_target_t t);

/**
 * A host HELLO was answered. A new image is confirmed (rollback cancelled) on
 * the next fw_update_poll() after this, or without it once the body is 45 s
 * up with a frame on the panel; a body with no panel needs only the 45 s
 * (pure_fw_confirm_due). There is no other way to confirm an image.
 */
void fw_update_note_hello(void);

#endif
