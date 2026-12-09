// Firmware update decisions with no ESP-IDF in them: what FW_BEGIN, FW_CHUNK
// and FW_END refuse, how a host chunk is cut for a node, when a node that
// restarted is back or lost, and what an image signature must say. fw_update.c
// does the flash and the links and asks here; host_tests/test_fw_rules.c
// holds every answer.
#ifndef KINO_FW_RULES_H
#define KINO_FW_RULES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** `hex` is exactly 2n hex characters: n bytes out. False otherwise. */
bool fwr_hex_to_bytes(const char *hex, uint8_t *out, size_t n);

/* ---- FW_BEGIN ---------------------------------------------------- */

typedef enum {
  FWR_BEGIN_OK = 0,
  FWR_BEGIN_BAD_TARGET, /* INVALID_ARGUMENT */
  FWR_BEGIN_BAD_SHA,    /* INVALID_ARGUMENT */
  FWR_BEGIN_BAD_SIZE,   /* BAD_SIZE */
  FWR_BEGIN_BUSY,       /* BUSY: a session is open or the restart is pending */
  FWR_BEGIN_CAPTURE,    /* INVALID_STATE: a capture holds the links */
} fwr_begin_t;

/** The argument checks, in the order the NACKs are given. `want` gets the
 *  32 digest bytes on FWR_BEGIN_OK. */
fwr_begin_t fwr_begin_args(int target, int target_count, const char *sha256_hex, uint32_t size,
                           uint32_t max_size, uint8_t want[32]);

/** The state checks, taken under the session lock. In maintenance the capture
 *  lock is maintenance's own, so `capture_busy` does not refuse. */
fwr_begin_t fwr_begin_gate(bool session_open, bool rebooting, bool maint, bool capture_busy);

/* ---- FW_CHUNK ---------------------------------------------------- */

typedef enum {
  FWR_CHUNK_OK = 0,
  FWR_CHUNK_NO_SESSION,  /* NO_SESSION */
  FWR_CHUNK_BAD_SESSION, /* BAD_SESSION */
  FWR_CHUNK_BAD_OFFSET,  /* BAD_OFFSET: chunks arrive in order */
  FWR_CHUNK_BAD_SIZE,    /* BAD_SIZE: empty, or past the size named at BEGIN */
} fwr_chunk_t;

fwr_chunk_t fwr_chunk_check(bool open, uint32_t open_id, uint32_t id, uint32_t received,
                            uint32_t size, uint32_t offset, size_t len);

/** The piece of a `len`-byte host chunk sent to a node at `at`: at most
 *  `node_max` bytes, 0 when `at` is at or past the end. */
size_t fwr_node_piece(size_t len, size_t at, size_t node_max);

/* A node chunk that times out is sent once more at the same offset: the
 * usual cause is a lost ACK, and the node acknowledges a repeat without
 * writing it twice. One resend only, because the host allows 8 s a chunk and
 * each try can take 4. A refusal is final. */
#define FWR_NODE_CHUNK_RESENDS 1
bool fwr_node_chunk_resend(bool timed_out, int resends_done);

/* ---- FW_END ------------------------------------------------------ */

typedef enum {
  FWR_END_VERIFY = 0, /* every byte is in: compare the digest */
  FWR_END_NO_SESSION, /* NO_SESSION */
  FWR_END_SHORT,      /* SHORT_IMAGE */
} fwr_end_t;

fwr_end_t fwr_end_ready(bool open, uint32_t received, uint32_t size);

/** Digest compare that reads all 32 bytes whatever they hold. */
bool fwr_digest_equal(const uint8_t a[32], const uint8_t b[32]);

/* ---- A node after FW_END ----------------------------------------- */

/* A node is not asked anything for this long after FW_END: it is writing
 * otadata and resetting. */
#define FWR_NODE_QUIET_MS 3000
/* A node that does not answer HELLO this long after FW_END gets the camera
 * bank cycled once, which makes its bootloader roll back an image that never
 * confirmed itself. Silent past the second figure it is an error. */
#define FWR_NODE_BACK_MS 40000
#define FWR_NODE_GIVEUP_MS 95000

typedef enum {
  FWR_NODE_WAIT = 0,      /* ask again on the next FW_STATUS */
  FWR_NODE_READY,         /* answering with the version sent */
  FWR_NODE_WRONG_VERSION, /* answering with another version past BACK_MS: error */
  FWR_NODE_CYCLE_BANK,    /* silent past BACK_MS: the one power cycle */
  FWR_NODE_LOST,          /* silent past GIVEUP_MS: error */
} fwr_node_t;

/** True when it is time to send the node a HELLO at all. */
bool fwr_node_probe_due(int64_t elapsed_ms);

/**
 * What a HELLO `elapsed_ms` after FW_END means. `answered`: it came back.
 * `version_ok`: no version was named at BEGIN, or the node reports it.
 * `bank_cycled`: the power cycle has been spent.
 */
fwr_node_t fwr_node_watch(int64_t elapsed_ms, bool answered, bool version_ok, bool bank_cycled);

/* ---- Image signature (docs/RELEASE_TRUST.md) --------------------- */

#define FWR_SIG_LEN 64    /* Ed25519 signature */
#define FWR_PUBKEY_LEN 32 /* Ed25519 public key */
#define FWR_SIG_KEYS_MAX 2 /* the current key and the next one, for a rotation */
#define FWR_SIG_MSG_MAX 128

/**
 * The bytes a release key signs for one image, written to `out`:
 *
 *   KINO firmware image v1\n
 *   target=<p4|camnode>\n
 *   size=<decimal bytes>\n
 *   sha256=<64 lowercase hex>\n
 *
 * The digest and the size are the ones FW_BEGIN names, and FW_END refuses an
 * image whose received bytes do not hash to that digest, so a signature over
 * this text covers every byte of the image. `target` keeps a node image from
 * being offered as a body image. Returns the length, or 0 when the digest is
 * not 64 hex characters or `cap` is too small. No terminator is counted.
 */
size_t fwr_sig_message(char *out, size_t cap, bool node_target, uint32_t size,
                       const char *sha256_hex);

typedef enum {
  FWR_SIG_NOT_REQUIRED = 0, /* no key in this build: checksum only, as before */
  FWR_SIG_VALID,
  FWR_SIG_MISSING,   /* a key is configured and FW_BEGIN carried no signature */
  FWR_SIG_MALFORMED, /* not 128 hex characters */
  FWR_SIG_INVALID,   /* no configured key verifies it */
} fwr_sig_t;

/** Ed25519 verify of `sig` over `msg` with `pubkey`. True when valid. */
typedef bool (*fwr_verify_fn)(const uint8_t pubkey[FWR_PUBKEY_LEN], const uint8_t sig[FWR_SIG_LEN],
                              const uint8_t *msg, size_t len);

/**
 * The signature rule for FW_BEGIN. `keys` are the public keys compiled in
 * (`key_count` 0: signing is off and any signature sent is ignored).
 * `sig_hex` is the request's `signature`, NULL when absent. A signature is
 * accepted when any one key verifies it over fwr_sig_message().
 */
fwr_sig_t fwr_sig_check(const uint8_t (*keys)[FWR_PUBKEY_LEN], int key_count, const char *sig_hex,
                        bool node_target, uint32_t size, const char *sha256_hex,
                        fwr_verify_fn verify);

/** FW_END applies an image only when FW_BEGIN's answer was one of these. */
bool fwr_sig_allows_apply(fwr_sig_t at_begin);

#endif
