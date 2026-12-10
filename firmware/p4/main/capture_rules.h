// Capture decisions with no ESP-IDF in them: whether a node's frame is
// believed, when a chunk is asked for again, and what a set of frames adds up
// to. capture.c runs the lenses and the card and asks here;
// host_tests/test_capture_rules.c holds every answer.
#ifndef KINO_CAPTURE_RULES_H
#define KINO_CAPTURE_RULES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* How long one chunk read waits. A lost chunk tail never arrives, so this is
 * the price of every retry: twice the ~120 ms a healthy 8192 B chunk takes
 * under four-way load at 921600 baud, the slowest rate the link runs at. */
#define CR_CHUNK_READ_TIMEOUT_MS 250

/* Attempts after the first. A READ is addressed by offset and the node holds
 * the frame until release, so a chunk that lost bytes is simply asked for
 * again. Five attempts bound a bad chunk at 1250 ms: two retries were not
 * enough on the first shot after start-up, when the radio coming up drops
 * bytes on every link at once. */
#define CR_CHUNK_RETRIES 4

/* Budget for one frame's transfer. The finder and the shutter are held for
 * all of it, so a transfer that has spent this long is failed. 12 s is the
 * largest measured frame (458 KB, ~7 s with four lenses streaming at 921600
 * baud) plus a run of retries; 8 s cut three of twenty such sets at 96-99 %. */
#define CR_XFER_BUDGET_MS 12000

/* One bad chunk's whole worst case must stay a small part of the frame
 * budget: 1000 ms x 3 against 8000 ms is what the four-lens bench failed on. */
_Static_assert((CR_CHUNK_RETRIES + 1) * CR_CHUNK_READ_TIMEOUT_MS <= CR_XFER_BUDGET_MS / 4,
               "a single chunk's retries must stay well inside the frame budget");

/* The largest frame a node is believed about. A busy scene measured 458 KB;
 * 1 MiB is twice that, and a node claiming more describes a buffer it does
 * not have. */
#define CR_MAX_JPEG (1024u * 1024u)

/* The JPEG end marker is looked for in this many trailing bytes, not pinned
 * to the last two: drivers pad the tail and the strict test refused good
 * frames. */
#define CR_EOI_WINDOW 64u

/** True when a node's reported frame size can be staged at all. The upper
 *  bound is what keeps cr_staged_size() from wrapping. */
bool cr_size_plausible(uint32_t size);

/* One byte per 80 pixels: under it a frame cannot hold every MCU of its size
 * (the node's NPH_PIXELS_PER_MIN_BYTE, node_photo_rules.h, says why). */
#define CR_PIXELS_PER_MIN_BYTE 80u

/**
 * True when `size` bytes can be a whole frame at `resolution` ("2048x1536").
 * A frame under the floor is a scan the sensor closed early under a valid
 * header and EOI, and the lens is failed rather than stored. A node from
 * 0.4.82 refetches such a frame itself; this is the body's own check, for an
 * older node. An unparsable resolution refuses nothing.
 */
bool cr_size_whole_for(uint32_t size, const char *resolution);

/** `size` rounded up to 64 bytes: the staging buffer is handed to the JPEG
 *  decoder, which checks the cache line on the address and the length. */
size_t cr_staged_size(uint32_t size);

/** Bytes to ask for at `offset` of a `size`-byte frame: at most `chunk_max`. */
size_t cr_chunk_want(uint32_t size, uint32_t offset, size_t chunk_max);

/** A chunk read counts only when the link said OK and bytes came. */
bool cr_chunk_ok(bool read_ok, size_t got);

/** True when attempt `attempt` (0 is the first) may be followed by another. */
bool cr_chunk_retry(int attempt);

/**
 * True when a frame found held on the node after a lost CAPTURE reply is the
 * frame that CAPTURE made, and may be transferred as if the reply had arrived.
 *
 * The node must name the CAPTURE seq that made the frame and it must be the
 * seq the body sent, with a CRC to check the transfer against and a size that
 * can be staged. Anything else - a node too old to say, a finder frame whose
 * reply was also lost, a frame from before a node restart - is refused, and
 * the lens fails as it did before recovery existed.
 */
bool cr_adopt_held(bool held, uint32_t held_size, bool has_seq, uint32_t frame_seq,
                   uint32_t want_seq, bool has_crc);

/** True when a transfer `elapsed_ms` old is over budget and must be failed. */
bool cr_xfer_over_budget(uint32_t elapsed_ms);

typedef enum {
  CR_FRAME_OK = 0,
  CR_FRAME_CRC,    /* TRANSFER_CRC_MISMATCH: the link changed the bytes, or the node sent no CRC */
  CR_FRAME_NO_SOI, /* JPEG_INVALID: does not start FF D8 */
  CR_FRAME_NO_EOI, /* JPEG_INVALID: no FF D9 in the last CR_EOI_WINDOW bytes */
} cr_frame_t;

/**
 * Whether a transferred frame goes to the card. `transfer_crc` is the CRC-32
 * of the bytes that arrived; `node_crc_hex` is the node's own, eight
 * lowercase hex characters. A node that sent no CRC is a frame nothing
 * checked, and is refused. SOI alone is not enough: a truncated frame keeps
 * its SOI and loses its EOI.
 */
cr_frame_t cr_frame_accept(const uint8_t *jpeg, uint32_t size, uint32_t transfer_crc,
                           const char *node_crc_hex);

/** The cameras a shot asks: online and with a worker to read them. Bit per
 *  camera. */
uint32_t cr_ask_mask(uint32_t online_mask, uint32_t workers_ready);

/**
 * The camera whose frame becomes THUMB.JPG: the one `shoot.viewfinder` names
 * ("cam1".."camN") when it was asked, else the lowest asked. -1 when none was
 * asked.
 */
int cr_thumb_cam(const char *wanted, uint32_t ask, int cams);

typedef enum {
  CR_SHOT_FAILED = 0, /* no frame reached the card: nothing is kept */
  CR_SHOT_PARTIAL,    /* some asked lenses stored a frame: kept, labelled "partial" */
  CR_SHOT_COMPLETE,   /* every asked lens did */
} cr_shot_t;

/** The partial-capture rule. `stored` frames on the card of `asked` lenses. */
cr_shot_t cr_shot_outcome(int stored, int asked);
/** "failed" / "partial" / "complete", as META.JSON and KDP carry it. */
const char *cr_shot_status(cr_shot_t s);

/**
 * Which camera explains a shot that stored nothing: the first one that was
 * attempted and has a reason. With one lens fitted, lens 1's "no link" says
 * less than the lens that was asked and failed. -1 when none has a reason.
 */
int cr_failure_cam(const bool *attempted, const bool *has_reason, int cams);

/** Latest minus earliest dispatch among the asked cameras, 0 for none. */
uint32_t cr_fire_spread(const int32_t *fire_us, uint32_t ask, int cams);

#endif
