/**
 * One shutter press, every fitted camera, one folder on the card.
 *
 * This is the product path. `run_capture()` in kdp_server.c is the bench one:
 * a single camera, exhaustively instrumented, answering "does CAM1 work".
 * This answers "did the camera take the picture", which is a different
 * question with different failure rules — a dead CAM3 must cost you CAM3, not
 * the shot.
 *
 * ## Why the frames are fetched concurrently
 *
 * The node link runs at 921600 baud at its slowest, about 92 KB/s (5 Mbaud is
 * preferred, NL_BAUD_PREFERRED). A UXGA JPEG is 200-400 KB,
 * so pulling one frame takes two to four seconds. Done in turn, four cameras
 * would be twelve seconds and the last frame would be a different moment, a
 * different pose and possibly a different room. Each camera has its own UART,
 * so they are fetched at the same time by four workers and the whole capture
 * costs about what one frame costs.
 *
 * ## What the trigger wire does, and does not, do
 *
 * BOARD_SYNC_OUT is pulsed at the start of every capture. The camera nodes do
 * not yet arm on that edge — they capture when their NL_CMD_CAPTURE arrives —
 * so today the pulse coordinates nothing. It is driven, timed and recorded
 * anyway so the wire is proven and the node-side arm is a node change alone.
 *
 * Until that exists, the frames are separated by however long it takes to
 * wake four workers and put four commands on four UARTs. `spread_us` measures
 * exactly that and META.JSON reports it. What it is *not* is any of the three
 * skews in `kino.capture.timing`: those stay null with a reason, because a
 * free-running rolling shutter's exposure has no fixed relationship to when
 * its command arrived (04 §14). Reporting dispatch spread as exposure skew
 * would be the single most misleading number this firmware could produce.
 */
#ifndef KINO_CAPTURE_H
#define KINO_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>

#include "cam_link.h"
#include "lens_focus.h"
#include "esp_err.h"

#define CAPTURE_CAMS CAMLINK_CAMS

/** What became of one camera's frame. */
typedef struct {
  bool attempted;      /* the camera was online, so a frame was asked for */
  bool ok;             /* bytes are on the card and the CRC matched */
  uint32_t bytes;
  uint32_t node_ms;    /* the node's own capture duration */
  uint32_t transfer_ms;
  /* Chunk reads that failed on this frame, counted on every failed attempt.
   * Zero is the healthy case; a non-zero count that still produced a good CRC
   * is the link being unreliable and the capture surviving it anyway, which is
   * worth seeing on the bench. A frame that died counts the attempt that killed
   * it too, so three here against CHUNK_RETRIES 2 is one chunk that was never
   * going to arrive. */
  uint32_t chunk_retries;
  uint32_t write_ms;
  int32_t fire_us;     /* when the command went out, relative to the trigger */
  /* CRC-32 of the bytes that crossed the link, which after a successful write
   * and fsync is also the CRC of the file on the card. It was read back off
   * the card until the read-back cost 40-75 ms per frame inside the shutter
   * for a value the transfer already had; see store_frame. */
  uint32_t crc;
  bool crc_match;      /* the frame agrees with the node's own CRC */
  char err[48];        /* "" when ok; a reason a person can act on when not */

  /* When the command actually went out, on the P4's monotonic clock. fire_us
   * above is the same instant expressed relative to the trigger; this is the
   * absolute stamp, so a log line and a frame can be lined up. */
  int64_t dispatch_us;

  /*
   * Node-side timing, in the NODE's own esp_timer domain - no epoch shared
   * with the P4 or with the other nodes. Zero means the node did not report
   * it. Copied straight from camlink_capture_result_t; see cam_link.h for why
   * these exist and what they are not.
   */
  int64_t node_fb_get_us;      /* time the node spent inside esp_camera_fb_get() */
  int64_t node_frame_start_us; /* node esp_timer at this frame's DMA arm */
  int64_t node_frame_age_us;   /* command arrival minus frame start; >0 = stale */

  /*
   * This frame against the common SYNC_OUT edge, as the node measured it
   * (#165). sync_class says whether the node's reply can be attributed to
   * THIS shutter's pulse (pure_sync_classify): PURE_SYNC_OK means the node's
   * edge counter advanced by exactly the number of pulses fired since that
   * camera last answered and the edge preceded the command within the window;
   * anything else is not a
   * measurement of this shutter and the bench must not average it in.
   * sync_to_frame_us is node frame DMA arm minus node edge time - comparable
   * across nodes, negative when the frame was already in flight at the pulse
   * (frame_before_edge). None of this is exposure timing.
   */
  int sync_class;              /* pure_sync_class_t */
  uint32_t sync_seq;           /* node's edge count at this capture */
  int64_t sync_edge_us;        /* node esp_timer at the edge, 0 when none */
  int64_t sync_to_cmd_us;      /* node command time minus edge */
  int64_t sync_to_frame_us;    /* node frame DMA arm minus edge */
  bool frame_before_edge;      /* sync_to_frame_us < 0: stale for timing */

  /*
   * What the node reported the sensor ACCEPTED, from the NL_CMD_SENSOR reply -
   * never what was asked for.
   *
   * The two differ whenever the node clamps or snaps: a look's gainLimit of 12
   * is written as 8X, an exposureBias past the slider is clamped to -2. A
   * photograph whose META.JSON recorded the request would then describe an
   * exposure the sensor never had, which is the one thing this field exists to
   * prevent. All flags false means no setting has ever reached this node's
   * sensor, and META.JSON omits the object rather than writing zeros.
   *
   * Carried per frame, not per capture, because the four cameras are set
   * independently: that is the whole point of a QUAD slot.
   */
  camlink_sensor_t sensor;

  /*
   * The node's freshness verdict for this frame (#7).
   *
   * false means the node could not get a frame whose DMA began after the
   * command that asked for it, ran out of its budget, and answered anyway.
   * That is a photograph of the instant BEFORE the shutter press, and until
   * this field existed it was indistinguishable from a good one - the reply
   * was ok:true either way and nothing was recorded.
   *
   * true for a node too old to report it, which is the honest default: those
   * nodes ran the same bounded loop and marking all their frames suspect
   * would say more than is known.
   */
  bool frame_fresh;
  uint32_t freshness_retries; /* frames the node discarded getting there */

  /*
   * Which KDP error code this frame's failure is, when it failed.
   *
   * NULL on success and on a failure with no more specific name. A static
   * string literal only - the report outlives the worker's stack.
   *
   * It exists because the capture-level failure used to be reported as
   * CAPTURE_FAILED for every cause: a transfer that timed out, a CRC that did
   * not match, a frame that was not a JPEG and a card that would not take the
   * write all arrived at Studio under one name, while
   * firmware-contract/commands.md:519-520 defines TRANSFER_TIMEOUT,
   * TRANSFER_CRC_MISMATCH, JPEG_INVALID and SD_WRITE_FAILED for exactly those
   * four.
   */
  const char *fail_code;
} capture_frame_t;

/** What became of the press. */
typedef struct {
  bool ok;                /* at least one frame is on the card */
  char id[16];            /* "CAP_000042" */
  char uuid[40];
  char dir[72];
  char mode[12];          /* wiggle | quad | single */
  char resolution[16];
  char captured_at[40];   /* ISO 8601; read clock_source alongside it */
  /* The Roll this photograph was taken on, snapshotted at the shutter and
   * carried into META.JSON and the upload record. "" when the camera was not
   * on a Roll. This is the backend rollId ("roll_..."), the identifier every
   * device-side API path takes; the public code (slug) is not stored here.
   * 64 == ROLL_ID_LEN in roll_state.h; capture.c asserts they agree. */
  char roll_id[64];
  int64_t captured_at_ms; /* the same instant, for consumers that sort */
  const char *clock_source;
  const char *status;     /* complete | partial | failed — kino.capture states */
  /* What fired it: "shutter", "shutter-hold", "button" or "host".
   *
   * Copied, not pointed at. The async path fills this from a buffer on the
   * capture task's stack, and the report outlives the call - capture_last()
   * hands it out for as long as the camera is on. A pointer here read fine
   * for exactly as long as nothing else used that stack. */
  char source[16];
  /* The looks this photograph was taken under, snapshotted at the shutter
   * like roll_id: wiggle carries one (wiggle.recipeId), quad one per slot in
   * cam order, duplicates kept so index i is cam i+1's look. "" entries are
   * skipped at serialisation. 49 == KDP_RECIPE_ID_MAX (kdp_recipes.h);
   * capture.c asserts they agree rather than including that header here. */
  char recipe_ids[4][49];
  int recipe_id_count;
  int online;             /* cameras that answered a status probe */
  int stored;             /* frames that reached the card intact */
  uint32_t bytes;
  uint32_t total_ms;
  /*
   * How far apart the four capture COMMANDS went out, on the P4's clock.
   *
   * A scheduler and UART-queueing metric. It is NOT exposure skew, not
   * synchronization, and not comparable with anything a sensor did: the nodes
   * expose when their command arrives rather than on the trigger edge, and
   * their rolling shutters free-run. firmware/docs/history/SYNC_FEASIBILITY.md establishes
   * that exposure timing has to be measured separately and photographically.
   * The name stays one that cannot be mistaken for skew.
   */
  uint32_t spread_us;

  /* Phase timings for first-day diagnosis. Milliseconds unless named _us.
   * request_us is on the P4's monotonic clock and anchors the rest. */
  int64_t request_us;      /* capture request accepted */
  uint32_t probe_ms;       /* deciding which cameras are online */
  uint32_t thumbnail_ms;   /* decode + scale + encode + write THUMB.JPG */
  uint32_t meta_commit_ms; /* build META.JSON and fsync the capture */
  capture_frame_t cam[CAPTURE_CAMS];
  char err_code[24];      /* §14 code when !ok */
  char err_msg[96];

  /* Gate F bench telemetry: what else the body was doing at the shutter, and
   * what the capture had to wait for. Not written to META.JSON (the portable
   * schema is versioned); the CAMERA_CAPTURE reply carries it as `bench`. */
  uint32_t sd_wait_ms;         /* waiting for STORAGE_USER_CAPTURE */
  uint32_t probe_wait_ms;      /* waiting for an in-flight node probe to end (cam_sched.h) */
  uint32_t lock_yields;        /* storage_lock_stats() after the capture */
  uint32_t lock_timeouts;
  char radio_state[20];        /* net_state_name() at the shutter */
  char radio_detail[48];       /* net_link detail at the shutter, redacted */
  bool upload_active;          /* the upload worker had a job in flight */
  int upload_pending;
  uint32_t internal_free_kb;   /* MALLOC_CAP_INTERNAL free at the shutter */
  uint32_t largest_dma_kb;     /* largest INTERNAL|DMA block at the shutter */
  uint32_t worker_stack_min;   /* smallest high-water mark of the workers that ran, bytes */

  /* The loops (#263): which camera metered the frame (-1: none, each on its
   * own), which cameras took its loops, and the loops themselves. */
  int loop_from;
  uint32_t loop_locked;
  camlink_loop_t loop;

  /* What the press did about focus (#319). Not in META.JSON; the
   * CAMERA_CAPTURE reply carries it under `bench`. */
  lensfocus_report_t focus;
} capture_report_t;

/** Progress, so a UI can say something true while three seconds pass. */
typedef enum {
  CAPTURE_IDLE = 0,
  CAPTURE_TRIGGERING, /* trigger asserted, commands going out */
  CAPTURE_READING,    /* frames coming back over the links */
  CAPTURE_WRITING,    /* frames going to the card */
  CAPTURE_DONE,       /* a report is waiting in capture_last() */
} capture_stage_t;

/** `device_id` is stamped into every META.JSON, so a card that ends up in the
 * wrong bag still says which body took the pictures. */
esp_err_t capture_init(const char *device_id);

/**
 * Take a picture and return when it is on the card.
 *
 * Blocks for as long as the slowest link takes — seconds, not milliseconds.
 * Call it from the KDP task or the capture task, never from the draw loop.
 * Returns ESP_ERR_INVALID_STATE if a capture is already running.
 */
esp_err_t capture_fire(const char *source, capture_report_t *out);

/** Queue a capture and return immediately. The UI and the physical button use
 * this; watch capture_stage() and read capture_last() when it reaches DONE.
 * Returns false when one is already running, so a double-press is ignored
 * rather than queued — nobody wants their second press two shots later.
 * Also false while a firmware update session is open (fw_update_busy()),
 * and capture_fire() answers ESP_ERR_INVALID_STATE then too (#242). */
bool capture_request(const char *source);

/**
 * Whether the capture pipeline came up at all.
 *
 * False when capture_init() failed part way: some workers created, the queue
 * created, and no capture task to drain it. Nothing downstream could see that
 * - capture_request() queued into a queue nobody reads and returned true - so
 * the first press was swallowed, every later one was refused as "a capture is
 * already running", and the shutter was dead with nothing said (#210).
 *
 * The shutter asks so it can tell the person what happened instead of
 * inventing a reason.
 */
bool capture_ready(void);

capture_stage_t capture_stage(void);

/** esp_timer time the current stage was entered. REBOOT reads it to tell a
 * running capture from a hung one. */
int64_t capture_stage_since_us(void);

/**
 * Bitmask of cameras that have a capture worker behind them, bit 0 = CAM1.
 *
 * capture_init() returns on the first worker it fails to create and main.c only
 * logs that and carries on, so a body can be running with fewer workers than
 * cameras. capture_fire() already drops such cameras from the mask it asks
 * (a camera in `ask` with no worker never sets its done bit, and the wait for
 * those bits is portMAX_DELAY) - this exports the same fact so a caller can
 * answer "could this camera shoot" without shooting.
 *
 * Exported for GET_MODES, which used to answer that question with a hardcoded
 * "no capture pipeline in this build". A predicate that reads the real mask is
 * the difference between reporting the pipeline's state and remembering it.
 *
 * 0 before capture_init(). Set once per worker at init and never cleared, so no
 * lock: a single aligned word, written before the KDP server exists.
 */
uint32_t capture_ready_cams(void);

/**
 * Progress a screen can show while a capture runs: the cameras this capture
 * asked (0 until the probe has decided), and the ones whose frame has crossed
 * the link and passed its CRC so far. Both are bit 0 = CAM1, both are cleared
 * at the trigger, and both are plain reads of a word the workers write - true
 * at the instant they are read and never a promise about the next one. This
 * is what the four-camera event on the display is driven by, in place of a
 * timer pretending to be progress.
 */
uint32_t capture_asked_cams(void);
uint32_t capture_frames_in(void);

/**
 * Whether a capture or a bench command holds the pipeline, RIGHT NOW.
 *
 * Advisory, and for display only. It is a try-lock sample: it takes the capture
 * lock, gives it straight back, and reports what it saw - so by the time the
 * caller reads the answer, the lock may be held by someone else or may have
 * been let go. It is exclusion for exactly zero instructions.
 *
 * It is also a pure READ, and that had to be fixed to be true. It went
 * through capture_lock(0), which also runs cam_sched_capture_admit() and
 * increments capture_waits and probes_deferred (cam_sched.c) - so polling
 * this from GET_RUNTIME_STATS moved the very numbers the #132 gate is judged
 * on. It now takes the capture semaphore directly and touches no counter.
 *
 * Never use it to protect a sequence. cam_probe_task did, and then greeted four
 * channels for up to twelve seconds inside the window it thought it had
 * checked - a HELLO landing between two chunk reads of a live capture, with a
 * uart_flush_input() in front of it. Anything that needs the pipeline to itself
 * takes capture_lock() and holds it.
 */
bool capture_busy(void);

/**
 * The one capture lock, for the bench paths that drive a camera or the card
 * outside capture_fire(): CAMERA_TEST, the soak job, STORAGE_SELF_TEST and
 * STORAGE_BENCH in kdp_server. Holding it makes capture_fire() answer
 * ESP_ERR_INVALID_STATE (BUSY to the host, ignored press on the body), and a
 * running capture makes this return false - so a diagnostic capture can no
 * longer replace the single frame a node is holding for a product capture.
 *
 * Holding it also tells the node scheduler (cam_sched.h) that a capture owns
 * the cameras, so no background probe begins until it is released. The node
 * sweep does NOT take this lock any more: maintenance is not a capture, and
 * taking it made CAMERA_CAPTURE answer BUSY with nothing running (bench
 * 2026-08-30, 14 of 20 idle requests). It uses capture_probe_begin() below.
 *
 * Binary semaphore semantics: may be released from a different task than the
 * one that took it (the soak job does). `timeout_ms` 0 is a try-lock. */
bool capture_lock(uint32_t timeout_ms);
void capture_unlock(void);

/**
 * Background node maintenance asks for one bounded transaction on `cam`
 * (0..CAMLINK_CAMS-1) - a HELLO into a socket that may be empty. False means
 * deferred: a capture is admitted or running, or that channel is already
 * being probed. Ask again later; nothing is queued. True means go: run
 * exactly one request and call capture_probe_end() the moment it returns.
 * The channel's own UART mutex (cam_link.c) still serialises the wire; this
 * decides only who may START. */
bool capture_probe_begin(int cam);
void capture_probe_end(int cam);

/** Scheduler counters since boot, for GET_RUNTIME_STATS: probes that ran,
 * probes deferred to a capture, captures that waited for a probe boundary. */
void capture_sched_stats(uint32_t *probes_run, uint32_t *probes_deferred,
                         uint32_t *capture_waits);

/** Clears CAPTURE_DONE back to CAPTURE_IDLE. The UI calls this when it has
 * finished showing the result, so the stage says "there is something to
 * show" rather than merely "the last capture ended". */
void capture_ack(void);

/** The most recent report, complete or failed. `ok` is false and `id` empty
 * before the first capture of this boot. */
void capture_last(capture_report_t *out);

/** Captures committed since boot, for the status screen. */
uint32_t capture_count(void);

/**
 * Whether this body has a flash to fire: BOARD_FLASH_EN names a pin.
 *
 * False on D4-V1. ECN-0003 gave GPIO28 to the shutter and dropped the built-in
 * flash; the external module that replaces it has no P4 pin and no interface
 * yet, so nothing listens. The UI draws no flash control while this is false
 * (#247). A compile-time fact, so it answers before the first capture.
 */
bool capture_has_flash(void);

/**
 * Convert the host-facing quality percentage to the sensor's scale.
 *
 * `jpegQuality` is documented as 60..95 across the contract and Studio's
 * sliders, where higher is better. esp32-camera's `set_quality` takes 5..63
 * where *lower* is better. Nothing converted between them, so asking for the
 * best quality Studio offers produced the worst JPEG the sensor can make —
 * silently, since both numbers are in range for the other scale.
 */
int capture_quality_to_sensor(int percent);

/** Fill a cJSON object with a `kino.capture` v1 document for this report.
 * Declared as void* so callers that do not use cJSON need not include it. */
void capture_meta_json(const capture_report_t *r, void *cjson_object);

/** Called on the capture task once a report is final, however it ended.
 * kdp_server uses it to emit EVT_CAPTURE so a host learns about a picture
 * someone took on the camera without having to poll for it. */
typedef void (*capture_done_cb_t)(const capture_report_t *r);
/** Registers a listener. Up to CAPTURE_MAX_LISTENERS of them; a listener runs
 * on the capture task, so it must not block. */
#define CAPTURE_MAX_LISTENERS 4
void capture_on_done(capture_done_cb_t cb);

/**
 * Fire one SYNC_OUT pulse and nothing else - the edge-integrity bench (#165).
 *
 * Identical to the pulse a grouped shutter emits, from the same code, and it
 * advances the same pulse counter the sync attribution uses, so a bench run
 * cannot make the next capture look like a missed generation. Refused with
 * ESP_ERR_INVALID_STATE while a capture holds the cameras, and with
 * ESP_ERR_INVALID_STATE when the GPIO was never armed. No camera is asked for
 * anything; nothing is stored.
 */
esp_err_t capture_sync_pulse(void);

/** Width of that pulse, so a bench reply can state what it fired. */
#define CAPTURE_TRIGGER_PULSE_US 200

/** RFC 4122 v4, from the hardware RNG. */
void capture_uuid4(char *out, size_t cap);

/**
 * Parse a "WIDTHxHEIGHT" resolution string.
 *
 * Returns false and leaves the outputs untouched on anything it does not fully
 * understand — trailing junk, a missing dimension, a zero, or a value larger
 * than this firmware advertises. Callers use the failure to fall back to a
 * conservative bound rather than to a zero, because a zero would size a
 * space reservation to nothing.
 *
 * Pure, host-tested.
 */
bool capture_parse_resolution(const char *s, uint32_t *width, uint32_t *height);

#endif
