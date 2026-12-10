// The node's firmware-update decisions with no ESP-IDF in them: what FW_BEGIN,
// FW_CHUNK and FW_END refuse, the repeated chunk that is acknowledged without
// being written twice, and the idle abandon. node_fw.c does the flash and asks
// here; firmware/camnode/host_tests/test_node_fw_rules.c holds every answer.
#ifndef KINO_NODE_FW_RULES_H
#define KINO_NODE_FW_RULES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NFW_MAX_IMAGE (4u * 1024u * 1024u)
/* A session with no BEGIN and no chunk for this long is dropped: the body
 * gives its own session the same 60 s (p4 fw_update.c), and a live one sends
 * a chunk every few milliseconds. */
#define NFW_IDLE_ABANDON_US (60 * 1000000LL)

/** 64 hex characters to 32 bytes. False for anything else. */
bool nfw_hex32(const char *hex, uint8_t out[32]);

typedef enum {
  NFW_BEGIN_OK = 0,
  NFW_BEGIN_BAD_SIZE, /* BAD_SIZE: not a number, under 1 byte or over 4 MB */
  NFW_BEGIN_BAD_SHA,  /* INVALID_ARGUMENT */
  NFW_BEGIN_BUSY,     /* BUSY: a frame is held */
} nfw_begin_t;

/** FW_BEGIN's checks, in the order the NACKs are given. `sha_hex` is NULL
 *  when the field is absent or not a string. */
nfw_begin_t nfw_begin_check(bool size_is_number, double size, const char *sha_hex,
                            bool frame_held, uint8_t want[32]);

/** The chunk's offset: the first four payload bytes, little-endian. */
uint32_t nfw_chunk_offset(const uint8_t *payload);

typedef enum {
  NFW_CHUNK_WRITE = 0,  /* in order and in range: write it */
  NFW_CHUNK_REPEAT,     /* the last chunk again: acknowledge, do not write */
  NFW_CHUNK_NO_SESSION, /* NO_SESSION */
  NFW_CHUNK_TOO_SHORT,  /* INVALID_ARGUMENT: no data after the offset */
  NFW_CHUNK_BAD_OFFSET, /* BAD_OFFSET */
  NFW_CHUNK_BAD_SIZE,   /* BAD_SIZE: runs past the image */
} nfw_chunk_t;

/**
 * What to do with a chunk of `n` data bytes at `offset` whose CRC-32 is
 * `crc`. A chunk that ends exactly where the session stands and matches the
 * last one written in length and CRC is that chunk again, its ACK lost on the
 * way to the body: REPEAT. `payload_len` is the whole payload, offset
 * included.
 */
nfw_chunk_t nfw_chunk_check(bool open, size_t payload_len, uint32_t offset, uint32_t received,
                            uint32_t size, size_t n, uint32_t crc, uint32_t last_len,
                            uint32_t last_crc);

typedef enum {
  NFW_END_VERIFY = 0,
  NFW_END_NO_SESSION, /* NO_SESSION */
  NFW_END_SHORT,      /* SHORT_IMAGE */
} nfw_end_t;

nfw_end_t nfw_end_ready(bool open, uint32_t received, uint32_t size);

/** True when an open session has been idle for NFW_IDLE_ABANDON_US. */
bool nfw_idle(bool open, int64_t touch_us, int64_t now_us);

#endif
