/**
 * The KINO Roll upload queue: state machine, resume decisions, retry policy
 * and response classification.
 *
 * Pure logic, in the sense pure.h means it: C99, no ESP-IDF headers, no
 * allocation, no I/O, no globals. The upload task in roll_upload.c does the
 * HTTP and the SD writes and asks this module what to do next; the host tests
 * in firmware/p4/host_tests exercise it directly.
 *
 * That split is deliberate. `docs/roll/ROLL_DEVICE_CONTRACT.md` puts it
 * plainly: "the queue is the hard part, not the HTTP". The hard part is the
 * part that has to be right after a power cut in the middle of frame three,
 * and it is the only part that can be tested without a radio, a card or a
 * server.
 *
 * ## The durability model
 *
 * The SD capture is the truth. A job carries no bytes: it names a capture
 * UUID, and every step re-reads from `/sdcard/KINO/CAPTURES/<uuid>/`. So the
 * queue never holds anything a reboot could lose, and re-reading is also
 * exactly what a 422 CHECKSUM_MISMATCH asks for.
 *
 * Job state lives in `UPLOAD.JSON` inside the capture's own directory,
 * written the same way META.JSON is: to a temp name, then renamed. One file
 * per capture rather than one queue file, for three reasons:
 *
 *   - a corrupt record costs one capture, not the queue;
 *   - the job cannot outlive or precede the capture it describes;
 *   - reconciliation is a directory scan, not a cross-check between two
 *     files that can disagree.
 *
 * A committed capture (it has META.JSON) with no UPLOAD.JSON has never been
 * queued. A capture with an UPLOAD.JSON that is not COMPLETE has work left.
 * There is no third state, which is what makes rq_reconcile_action() total.
 *
 * ## Idempotency
 *
 * Per the contract, the identity of a unit of work is
 * `captureUuid + role + frameIndex`. Every step is safe to repeat, so resume
 * never needs to know how far a step got — only which steps have been
 * confirmed done. That is why progress is a set of completion flags and not a
 * byte offset: a byte offset would be a second source of truth about the
 * server's state, and it would be wrong exactly when it mattered.
 *
 * ## Which frames
 *
 * `frameIndex` is the camera: C3.JPG is camera 3 is frameIndex 3, whatever
 * else the set holds. A capture with a dark camera is stored as the frames
 * that exist - C1/C3/C4 when the second camera was off - and META.JSON's
 * `frames` is the list. The job carries that list (frame_slot[]) and walks
 * it; `frame_count` is its length and decides nothing on its own. The queue
 * that counted instead of listing asked such a set for C2.JPG twelve times
 * and parked a good photograph (#164, bench 2026-09-03).
 */
#ifndef P4_ROLL_QUEUE_H
#define P4_ROLL_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Frames one capture can hold. Four cameras; the extra headroom keeps a
 * future six-lens body from needing a queue-format version. */
#define RQ_MAX_FRAMES 8

/** Longest capture UUID text plus terminator (36 + 1, rounded). */
#define RQ_UUID_LEN 40
/** Server-assigned capture id. Generous: the server's format is its own. */
#define RQ_CAPTURE_ID_LEN 64
/** Longest error detail retained for the display and UPLOAD_QUEUE_STATUS. */
#define RQ_ERROR_LEN 96
/** The API's own `code` field — "UPLOAD_NOT_OPEN", "CHECKSUM_MISMATCH". Room
 * for every code in ROLL_DEVICE_CONTRACT.md's error table and then some; a
 * longer one is not read at all, which means it matches nothing and is
 * classified on its status alone. Never persisted: it lives for one step. */
#define RQ_ERROR_CODE_LEN 40

/** On-card format version for UPLOAD.JSON. Bump only on a breaking change;
 * rq_job_load() must keep reading every version it has ever written. */
#define RQ_FORMAT_VERSION 1

/**
 * Where a job is. Not a set of booleans: "uploaded: true" cannot distinguish
 * a capture whose thumb landed from one whose originals did, and the
 * difference is what the guest sees on the phone.
 *
 * The order matters — rq_next_step() relies on it being monotonic, so a job
 * can only ever move forward or to RETRY_WAIT/FAILED.
 */
typedef enum {
  RQ_QUEUED = 0,            /* on the card, nothing sent */
  RQ_REGISTERING,           /* POST .../captures — creates or replays */
  RQ_THUMB_UPLOADING,       /* thumb asset in flight */
  RQ_THUMB_READY,           /* thumb confirmed; guest tile is live */
  RQ_ORIGINALS_UPLOADING,   /* C1..CN in flight */
  RQ_VERIFYING,             /* POST .../complete */
  RQ_COMPLETE,              /* server holds every frame we hold */
  RQ_RETRY_WAIT,            /* transient failure, backoff running */
  RQ_FAILED,                /* parked: repeating this cannot help */
} rq_state_t;

/** What the upload task should do next. Returned by rq_next_step(). */
typedef enum {
  RQ_STEP_NOTHING = 0,      /* COMPLETE or FAILED — job is done with */
  RQ_STEP_REGISTER,         /* POST /api/device/rolls/{rollId}/captures */
  RQ_STEP_UPLOAD_THUMB,     /* asset role "thumb" */
  RQ_STEP_UPLOAD_FRAME,     /* asset role "original-frame", see frame_index */
  RQ_STEP_COMPLETE_CAPTURE, /* POST /api/device/captures/{id}/complete */
  RQ_STEP_WAIT_BACKOFF,     /* RETRY_WAIT and the timer has not expired */
} rq_step_kind_t;

/** How a response or transport outcome should be treated. */
typedef enum {
  RQ_DISP_OK = 0,      /* step succeeded */
  RQ_DISP_RETRY,       /* transient: keep the job, back off, resume */
  RQ_DISP_REREAD,      /* stored bytes rejected: re-read from SD, bounded */
  RQ_DISP_PARK,        /* this job can never succeed; the queue continues */
  RQ_DISP_HALT,        /* credentials or association are wrong; stop the queue */
  /* The step did not run: a capture held the card and the upload yielded, as
   * it is designed to. Nothing was judged, so nothing is counted - a yield
   * costs no attempt. Gate F bench 2026-08-30: a good photograph parked
   * FAILED because twelve consecutive yields under a burst of shutters were
   * booked as transient failures. Appended so no other value moves. */
  RQ_DISP_YIELD,
  /* The upload session the last step addressed is gone: 409 UPLOAD_NOT_OPEN,
   * which means the server considers it `complete` or `aborted`. The part PUT
   * and the session `complete` both name an uploadId that will never accept
   * anything again, so repeating the step gets the same 409 - twelve attempts
   * at 1 s doubling to a 30 s cap, then a parked photograph. Run the asset
   * again from `init` instead, at once: that is one request and it is the one
   * that can succeed. Bounded by the same counter as RQ_DISP_REREAD, because
   * it asks for the same thing. Appended so no other value moves. */
  RQ_DISP_REINIT,
} rq_disposition_t;

/**
 * One queued capture. Mirrors UPLOAD.JSON exactly; nothing here is derived at
 * load time, so a record means the same thing before and after a reboot.
 */
typedef struct {
  char uuid[RQ_UUID_LEN];              /* captureUuid — the idempotency key */
  char capture_id[RQ_CAPTURE_ID_LEN];  /* server id; "" until registered */
  char roll_id[RQ_CAPTURE_ID_LEN];     /* the Roll this job belongs to */
  rq_state_t state;
  int frame_count;                     /* entries in frame_slot[]; never an enumeration */
  bool thumb_present;                  /* a THUMB.JPG exists on the card */
  bool thumb_done;                     /* server confirmed the thumb asset */
  /*
   * Which camera each queued frame came from: the 1-based camera slot, in
   * upload order, one per position 0..frame_count-1. Position i and slot
   * frame_slot[i] name one file, C<slot>.JPG, and one wire asset,
   * frameIndex = slot. frame_done[] is indexed by the same POSITION, so a
   * record that says slots [1,3,4] with done [true,false,false] resumes at
   * camera 3 - never at a "frame 2" that was never taken.
   *
   * This is the field the 2026-09-03 bench found missing (#164): with only a
   * count, the queue asked a set stored as C1/C3/C4 for C1, C2, C3, and a
   * photograph with the second camera dark could never leave the camera. A
   * slot of 0 means the record predates the field; rq_job_has_slots() says
   * so and the reconciler recovers the list from META.JSON.
   */
  uint8_t frame_slot[RQ_MAX_FRAMES];
  bool frame_done[RQ_MAX_FRAMES];      /* per-position confirmation, see frame_slot */
  uint32_t attempts;                   /* consecutive transient failures */
  uint32_t reread_attempts;            /* bounded 422 re-reads */
  int64_t next_attempt_ms;             /* monotonic deadline while RETRY_WAIT */
  char last_error[RQ_ERROR_LEN];       /* never a credential — see rq_redact */
} rq_job_t;

/** The step rq_next_step() chose. */
typedef struct {
  rq_step_kind_t kind;
  /** The camera slot (1-based) for RQ_STEP_UPLOAD_FRAME, else 0. It is the
   * wire `frameIndex` and it names the file, C<frame_index>.JPG. It is NOT a
   * position in the upload sequence: the third frame of a set stored as
   * C1/C3/C4 is frame_index 4. */
  int frame_index;
} rq_step_t;

/* ------------------------------------------------------------------ */
/* Policy                                                             */
/* ------------------------------------------------------------------ */

/** Transient failures after which a job is parked instead of retried
 * forever. The contract asks for bounded retry; "do not hammer the API". */
#define RQ_MAX_ATTEMPTS 12
/** Re-reads allowed for one asset after CHECKSUM_MISMATCH before parking. */
#define RQ_MAX_REREADS 2
/** Backoff ceiling, from the contract's "1 s → 30 s cap". */
#define RQ_BACKOFF_CAP_MS 30000

/**
 * Backoff for the given number of consecutive failures: 1 s, 2 s, 4 s ...
 * capped at 30 s. `attempts` is the count *including* the one that just
 * failed, so the first retry waits 1 s.
 *
 * Mirrors backoffMs() in apps/twin/src/roll/bridge.ts, which is the reference
 * implementation of this contract.
 */
uint32_t rq_backoff_ms(uint32_t attempts);

/**
 * Classify an HTTP status. `status` of 0 means the request never got a
 * response (DNS, TLS, connection, timeout, or the C6 link dropping).
 *
 * The contract splits these two ways and they have to be reconciled:
 *
 *   - its queue section calls 400/401/403/404/422 "drop-status responses ...
 *     do not retry the same bytes; log and park";
 *   - its error table says 422 CHECKSUM_MISMATCH means "re-read the file from
 *     SD and re-upload".
 *
 * Both hold: the prohibition is on retrying *the same bytes*. A re-read is a
 * fresh read of the card, which is the one thing that can fix a checksum
 * mismatch. So 422 is RQ_DISP_REREAD, bounded by RQ_MAX_REREADS, and parks
 * after that rather than looping.
 *
 * 401/403 are RQ_DISP_HALT rather than RQ_DISP_PARK: a wrong token or a lost
 * association fails every job identically, so parking them one at a time
 * would walk the whole queue into FAILED for a fault the user can fix.
 *
 * The status alone. Equivalent to rq_classify_response(status, NULL), which is
 * the honest answer when the reply body could not be read: two 409s need
 * opposite cures and only the body tells them apart.
 */
rq_disposition_t rq_classify_status(int status);

/**
 * Classify a status together with the API's `code` from the reply body, or
 * NULL when there was none to read.
 *
 * One status needs the code and the rest do not: 409. `UPLOAD_IN_PROGRESS` is
 * a genuine race and retries; `UPLOAD_NOT_OPEN` is a session that will never
 * accept another byte and re-inits. See RQ_DISP_REINIT.
 */
rq_disposition_t rq_classify_response(int status, const char *code);

/** A step result with the yield flag folded in: yielded wins over any status,
 * because a step that never ran has no status worth reading. `code` may be
 * NULL. */
rq_disposition_t rq_classify_step(int status, const char *code, bool card_yielded);

/**
 * rq_classify_step() for a job, with the roll it belongs to and the roll the
 * camera is on now (#326).
 *
 * One answer changes. A 403 that would halt, on a job whose roll is not the
 * joined one, parks that job instead: the server is refusing a roll the
 * camera has left, which says nothing about the roll it is on, and a halt
 * there stopped every upload for the new roll behind one capture from the
 * old one. The job stays on the card as FAILED and UPLOAD_QUEUE_RETRY takes
 * it again if the camera goes back.
 *
 * Still a halt: a 403 for the joined roll (the host removed this camera), a
 * 403 on a job with no roll recorded, and every 401, which is the token and
 * fails every roll alike. `joined_roll_id` NULL or empty is no roll joined.
 */
rq_disposition_t rq_classify_job_step(int status, const char *code, bool card_yielded,
                                      const char *job_roll_id, const char *joined_roll_id);

/**
 * The API's `{"code": "..."}` out of a JSON error body, into `out`.
 *
 * A scanner rather than a parser, deliberately: this runs on a body that may
 * be truncated at the buffer bound, may be a proxy's HTML, and is read on the
 * failure path where allocating a document is the last thing wanted. The first
 * `"code"` key wins, which is the API's own field order.
 *
 * Only A-Z and underscore are accepted, because that is what every code in
 * ROLL_DEVICE_CONTRACT.md's table is made of. Anything else - an escape, a
 * space, a lowercase word from a `message` - means this is not the field, and
 * false with `out` emptied is the right answer: an unread code classifies on
 * the status alone, which is the behaviour that shipped.
 */
bool rq_error_code(const char *body, char *out, size_t cap);

/**
 * True when a job in RETRY_WAIT is ready to run again. Split out so the
 * upload task never compares clocks itself, and so the test can.
 */
bool rq_retry_due(const rq_job_t *job, int64_t now_ms);

/* ------------------------------------------------------------------ */
/* Heartbeat cadence                                                  */
/* ------------------------------------------------------------------ */

/*
 * `POST /api/device/rolls/{rollId}/heartbeat` exists so a host dashboard can
 * tell three things apart that all look identical from the server side: the
 * camera is off, the camera is on and nobody is shooting, and the camera is on
 * with a worker that has stopped moving. A timestamp with the queue's counts
 * beside it answers all three; the body is optional to the last field, so the
 * arrival is most of the message.
 *
 * The cadence lives here, with the rest of the queue's timing policy, because
 * it is arithmetic with no I/O in it and this is the file the host tests
 * compile. upload_queue.c owns the clock and the request.
 */

/** Ordinary period while a Roll is joined and the network is up. Well inside
 * the device read budget of 120 requests per minute per token. */
#define RQ_HEARTBEAT_PERIOD_MS 45000
/** Floor between two heartbeats, whatever changed. A queue thrashing between
 * empty and busy must not turn into a request per step. */
#define RQ_HEARTBEAT_MIN_GAP_MS 10000

/** What one heartbeat says, and the only facts a change of which is worth
 * sending early. `pending` is what the ROLL screen calls waiting: the RAM
 * window plus the durable remainder on the card, so the body and the display
 * cannot disagree. */
typedef struct {
  int pending;
  int uploading;
  int failed;
  /**
   * The queue is stopped on a credential this server refused (401/403) - what
   * the ROLL screen calls UPLOAD PAUSED. It travels with the other counts so
   * the heartbeat reads it off upload_queue.c's own report and never keeps a
   * second flag of its own.
   *
   * Deliberately NOT a fact rq_heartbeat_due() reads. A halted camera is the
   * one whose silence a host is most likely to misread as an idle camera, so
   * the cadence stays exactly what it is with the queue running: a halt
   * neither suppresses a heartbeat nor brings one early.
   */
  bool halted;
  /** upload_server_state_t, widened so this file needs no ESP-IDF header. */
  int server_state;
} rq_hb_facts_t;

/** What the last heartbeat said and when. Zeroed at boot means "none yet". */
typedef struct {
  bool sent;
  int64_t sent_ms;
  rq_hb_facts_t sent_facts;
} rq_hb_state_t;

/**
 * True when a heartbeat should go out now.
 *
 * Never with no Roll joined - there is no rollId to address and no host to
 * tell - and never with the transport down, where the request would only
 * burn a connect timeout on the worker. Otherwise: the first one as soon as
 * both are true, then every RQ_HEARTBEAT_PERIOD_MS, and early when the queue
 * crosses between having work and having none or the server's reachability
 * changes - but never inside RQ_HEARTBEAT_MIN_GAP_MS of the last one.
 */
bool rq_heartbeat_due(const rq_hb_state_t *st, const rq_hb_facts_t *now_facts, bool joined,
                      bool net_up, int64_t now_ms);

/** Record that one went out (or was attempted). Called whether or not the
 * server answered: a failed heartbeat must not become a retry loop, and the
 * next period is the retry. */
void rq_heartbeat_sent(rq_hb_state_t *st, const rq_hb_facts_t *facts, int64_t now_ms);

/* ------------------------------------------------------------------ */
/* Resume                                                             */
/* ------------------------------------------------------------------ */

/**
 * The next step for this job, from its state and its completion flags alone.
 *
 * This is the whole of the resume logic. It does not care whether the process
 * has just booted or has been draining for an hour, which is the property
 * that makes "reboot mid-queue" and "carry on" the same code path.
 *
 * Order follows the contract: register, then thumb, then originals in frame
 * order, then complete. Thumb before originals is not an optimisation, it is
 * what puts a tile on the guest's phone before four full JPEGs travel.
 */
rq_step_t rq_next_step(const rq_job_t *job, int64_t now_ms);

/**
 * Apply the outcome of `step` to `job`, in place. Returns true when the job
 * changed in a way that has to be written back to the card before the next
 * network operation — the caller must not skip that write, or a reboot can
 * lose the fact that a frame landed and upload it twice.
 *
 * `detail` may be NULL; when given it is copied into last_error, truncated,
 * for RETRY_WAIT/FAILED. Callers must pass rq_redact()-safe text.
 */
bool rq_apply(rq_job_t *job, rq_step_t step, rq_disposition_t disp, const char *detail);

/**
 * Initialise a fresh job for a capture whose frames are the cameras in
 * `slots` (1-based camera numbers, upload order, `count` of them). This is the
 * constructor the shutter and the reconciler use: the list comes from the
 * capture report or from META.JSON's `frames`, never from a count. An invalid
 * list (see rq_slots_valid) produces an empty job - zero frames, which the
 * queue completes rather than guesses at - and returns false.
 */
bool rq_job_init_slots(rq_job_t *job, const char *uuid, const char *roll_id,
                       const uint8_t *slots, int count, bool thumb_present);

/**
 * Initialise a fresh job for a capture of `frame_count` CONTIGUOUS frames,
 * cameras 1..frame_count. Kept for callers and tests that build a full set
 * by construction; anything that learned its frames from the card must use
 * rq_job_init_slots(), because a count cannot say which cameras they were.
 */
void rq_job_init(rq_job_t *job, const char *uuid, const char *roll_id, int frame_count,
                 bool thumb_present);

/**
 * True when `slots` is a usable frame list: `count` in 0..RQ_MAX_FRAMES, every
 * slot in 1..max_slot, no slot twice. Order is not constrained - META writes
 * ascending camera order and the queue uploads in the order given.
 */
bool rq_slots_valid(const uint8_t *slots, int count, int max_slot);

/** True when every position of the job names its camera (no zero slots). A
 * record written before frame_slot existed answers false. */
bool rq_job_has_slots(const rq_job_t *job);

/**
 * Give a record that predates frame_slot[] its camera list, from META.JSON.
 *
 * The old record's frameDone[i] was written by a queue that believed position
 * i WAS camera i+1: that is the file it opened and the frameIndex it sent. So
 * the confirmation for camera n, if any, sits at old index n-1, and that is
 * where it is read from - position by camera, not position by position. A
 * camera whose old index lies past the old count was never attempted and
 * starts not-done. At worst a frame is offered to the server again, which the
 * idempotent asset init answers `alreadyComplete`; a frame is never skipped.
 *
 * Returns false and leaves the job untouched when `slots` is invalid or the
 * job already has slots.
 */
bool rq_job_adopt_slots(rq_job_t *job, const uint8_t *slots, int count);

/** True when the job needs no further network work. */
bool rq_job_settled(const rq_job_t *job);

/* ------------------------------------------------------------------ */
/* Reconciliation                                                     */
/* ------------------------------------------------------------------ */

/** What startup should do with one capture directory found on the card. */
typedef enum {
  RQ_REC_IGNORE = 0,   /* not a committed capture, or already COMPLETE */
  RQ_REC_ENQUEUE,      /* committed, never queued — queue it now */
  RQ_REC_RESUME,       /* has a job with work left — resume it */
  RQ_REC_REPAIR,       /* record unreadable or from a newer format — rebuild */
  RQ_REC_RETIRE,       /* the record names a Roll the capture never claimed — park it, never upload */
  /**
   * META.JSON is there and could not be read, so no decision is possible.
   *
   * Never returned by rq_reconcile_action(), which is given what META said;
   * upload_store_inspect_ex() returns it when the read itself failed. The
   * caller must leave the directory exactly as it found it and count it: this
   * is the state that used to masquerade as RETIRE and park a photograph with
   * a reason that was not true.
   */
  RQ_REC_UNREADABLE,
} rq_reconcile_t;

/**
 * Decide what to do with one capture directory at startup.
 *
 * `has_meta`   — META.JSON exists, so the capture is committed. Without it
 *                the folder is an interrupted commit and storage.c's sweep
 *                owns it, not the queue.
 * `has_job`    — UPLOAD.JSON exists.
 * `job_valid`  — it parsed, and its format version is one we understand.
 * `job`        — the parsed job, or NULL when !job_valid.
 *
 * The unreadable-record case is REPAIR rather than IGNORE deliberately. A
 * corrupt job file must not silently strand a photograph: the capture is
 * still on the card, the server is idempotent on its UUID, so rebuilding the
 * record and re-running the procedure costs one redundant registration and
 * cannot produce a duplicate capture.
 */
/*
 * `meta_roll_id` is the Roll the capture's own META.JSON names ("" or NULL when
 * it names none). It is the only provenance the queue believes: a job that
 * names a different Roll - or any Roll when META names none - was stamped by a
 * later boot with whatever Roll was current, and is retired rather than
 * uploaded into a Roll the photograph was never taken on.
 */
rq_reconcile_t rq_reconcile_action(bool has_meta, const char *meta_roll_id, bool has_job,
                                   bool job_valid, const rq_job_t *job);

/*
 * A job read back from the card at boot. next_attempt_ms is a deadline on the
 * boot's monotonic clock, and that clock stopped at the reset: a RETRY_WAIT
 * job would otherwise sit until the new uptime passes a number the old boot
 * wrote down - 27 minutes on the bench, hours after a long session. The job is
 * due now. Attempts are kept: the history is real, only the clock is not.
 * Jobs in any other state are untouched.
 */
void rq_job_boot_resume(rq_job_t *job);

/*
 * The network came back after having been down (the radio recovered from a
 * C6 reset, or the link returned). A RETRY_WAIT deadline set while it was
 * down was a guess about a server that could not be reached; now that it
 * can, the job is due. Attempts are kept - this is not a fresh budget, only
 * the end of a wait that no longer means anything. Other states untouched.
 */
void rq_job_network_restored(rq_job_t *job);


/* ------------------------------------------------------------------ */
/* Reconciliation coverage                                             */
/* ------------------------------------------------------------------ */

/**
 * Where the next reconciliation pass should start, and whether one is owed.
 *
 * The card is the durable queue and the RAM list is a bounded window onto it.
 * A pass therefore has to be able to stop - because the window filled, or
 * because a capture wanted the card - and the next pass has to carry on rather
 * than start again at the beginning. Without that, a pass with a work bound is
 * a pass over a PREFIX of the card: on the bench, 788 capture directories
 * against a 512-directory bound meant the newest 276 were never examined and a
 * capture that missed the window at the shutter was never uploaded (#167).
 *
 * The cursor is positional - "skip this many capture directories" - and
 * deliberately not a name or a timestamp:
 *
 *   - readdir order is the filesystem's business. FatFs returns directory
 *     entries in slot order, which is neither creation order nor sorted, and
 *     nothing in the API promises either. A positional cursor needs only that
 *     the order be STABLE between two passes, which slot order is for a
 *     directory nobody is deleting from.
 *   - when it is not stable - a capture is deleted, or a new one fills a freed
 *     slot - a positional cursor can skip an entry for one cycle. It cannot
 *     lose it: the cursor wraps to zero at the end of every walk, so the next
 *     cycle sees it. "Eventually discoverable" is the promise, and wrapping is
 *     what keeps it.
 *
 * Four integers, so this costs nothing and can be tested on a host.
 */
typedef struct {
  uint32_t cursor;      /* capture directories the next pass skips */
  uint32_t seen_cycle;  /* eligible-but-unadmitted counted in this cycle so far */
  uint32_t card_pending;/* the same, from the last cycle that reached the end */
  bool cycle_complete;  /* the LAST pass reached the end of the directory */
  /**
   * A cycle is owed because the card changed under the window.
   *
   * Separate from `card_pending` because that is a count and this is not:
   * a new capture means the last cycle's answer is about a different card,
   * and inventing a count to say so would put a number in
   * UPLOAD_QUEUE_STATUS that no pass measured.
   */
  bool owed;
} rq_scan_t;

void rq_scan_init(rq_scan_t *s);

/** Capture directories the next pass must skip before it does any work. */
uint32_t rq_scan_skip(const rq_scan_t *s);

/**
 * Book a finished pass.
 *
 * `visited`    capture directories examined after the skip.
 * `unadmitted` of those, the eligible ones the RAM window had no room for.
 * `reached_end` readdir returned NULL - the walk saw the whole directory.
 *
 * A pass that reached the end closes the cycle: the cursor returns to zero and
 * `card_pending` becomes what that whole cycle found. A pass that stopped early
 * advances the cursor by what it visited, so the next pass resumes there.
 */
void rq_scan_pass_done(rq_scan_t *s, uint32_t visited, uint32_t unadmitted, bool reached_end);

/**
 * A capture directory has appeared or changed since the last pass.
 *
 * Called for every enqueue, successful or refused. Clears `cycle_complete` and
 * marks a cycle owed, so `scan_complete` cannot answer "the whole card has
 * been seen and nothing is owed" about a card that has grown since it was
 * seen. Without this the flag was sticky: on the bench, 42 captures taken
 * faster than the queue could drain left 13 with work on their records while
 * the queue reported nothing owed, because no pass was scheduled to find them.
 */
void rq_scan_card_changed(rq_scan_t *s);

/* ------------------------------------------------------------------ */
/* A photograph was deleted locally                                    */
/* ------------------------------------------------------------------ */

/** What upload_queue_forget() should do with the job for a deleted capture. */
typedef enum {
  RQ_FORGET_NONE = 0,   /* no job in the list: nothing to drop */
  RQ_FORGET_NOW,        /* idle job: drop it from the list at once */
  RQ_FORGET_AFTER_STEP, /* the worker is mid-step on it: drop when the step returns */
} rq_forget_t;

/**
 * Deleting a photograph locally must not leave a job pointing at files that
 * are gone. Before this the job stayed, every step re-read a missing asset,
 * and the capture parked FAILED after the retry cap - a count telling the
 * user to retry a photograph they had just chosen to delete.
 *
 * `in_list` is whether the RAM window holds a job for the uuid; `active`
 * whether the worker is inside a step on that very job. Pure and tested;
 * upload_queue.c supplies the two facts and acts on the answer.
 */
rq_forget_t rq_forget_action(bool in_list, bool active);

/**
 * A job parked because the NETWORK kept failing, as opposed to one the
 * server refused or whose bytes will not verify.
 *
 * RQ_FAILED is one state for two different histories. A 4xx (PARK) and an
 * exhausted re-read (REREAD) mean repeating cannot help, and only the user
 * can decide about them. A run of RQ_MAX_ATTEMPTS transient failures means
 * the server was not there - a routed radio with the API down for an evening
 * parks every capture in exactly this way (bench 2026-09-05: 105 of them).
 * Those photographs owe nobody a button: when the server answers again they
 * should go. This is the predicate that separates the two, from fields the
 * record already persists.
 */
bool rq_park_is_transient(const rq_job_t *job);

/**
 * Put a parked or waiting job back in play: attempts cleared, due now,
 * RETRY_WAIT so rq_next_step() re-enters from the completion flags. What
 * UPLOAD_QUEUE_RETRY has always done to every job; now also what the queue
 * does by itself to a transient park when the server comes back.
 */
void rq_job_revive(rq_job_t *job);



/**
 * True when another pass is owed: the cursor is mid-cycle, the card changed
 * since the last cycle, or the last complete cycle found eligible work the
 * window could not take AND `room` says the RAM list now has a free slot.
 *
 * `room` is the worker's question, "can a pass admit anything". Without it a
 * full window and cardPending > 0 owed a pass for ever, and every pass admitted
 * nothing (#248: no Roll API base, 28 jobs backing off and 4 parked in RAM, 60
 * on the card, passes back to back holding the FatFs volume lock). A slot that
 * frees makes it true again. Reporting asks with room=true: "is durable work
 * owed at all".
 */
bool rq_scan_more(const rq_scan_t *s, bool room);

/**
 * After a reconciliation pass: go straight round the worker's loop, or sleep
 * on its notification until a wake or the idle timeout.
 *
 * Straight on only when the pass had the card and admitted work: those jobs
 * have steps due now. A pass that admitted nothing changed nothing the next
 * pass would find sooner, and a pass straight after it is the spin #248
 * measured. A refused card was always a sleep. So the worker runs at most one
 * pass that admits nothing per wake, whatever the card holds.
 */
bool rq_scan_run_on(bool got_card, uint32_t admitted);

/* ------------------------------------------------------------------ */
/* Naming and safety                                                  */
/* ------------------------------------------------------------------ */

/** Human-readable state, for UPLOAD_QUEUE_STATUS and the ROLL screen. */
const char *rq_state_name(rq_state_t state);

/**
 * Copy `src` into `dst` with anything that looks like a bearer token or a
 * Wi-Fi password removed.
 *
 * Error text reaches three places that outlive the device — KDP responses,
 * `GET_LOGS`, and a crash dump — and a URL or header echoed into an error
 * message is the ordinary way a device token ends up in all three. Callers
 * pass every network error detail through here; the tests assert a `kdt_`
 * token cannot survive it.
 *
 * Returns dst.
 */
char *rq_redact(char *dst, size_t dst_size, const char *src);

/**
 * Copy `src` into `dst` with every byte that cannot appear in a JSON string
 * made safe: control bytes (below 0x20, and 0x7f) and any byte that is not
 * part of a valid UTF-8 sequence each become one `?`.
 *
 * The input is bytes off a socket. An error body from a proxy, a gzip page
 * answered to a 502, or an SSID echoed back can all put control bytes and
 * invalid sequences into an error detail, and that detail ends up in a job's
 * `last_error`, which upload_store.c writes through cJSON. cJSON escapes one
 * control byte as six characters, so 95 of them are 570 bytes inside a record
 * bounded at UPLOAD_STORE_MAX_BYTES — the record then exceeds the bound and is
 * refused for the rest of its life, so the job it described can never be read
 * back. Invalid UTF-8 is the other half: cJSON emits it verbatim and the KDP
 * reply carrying it is then a document Studio cannot parse.
 *
 * Never longer than its input, so a caller can sanitise in place of a copy it
 * was making anyway. A multi-byte sequence that would be cut in half by the
 * end of `dst` is dropped whole rather than truncated, because half a sequence
 * is the exact thing this removes.
 *
 * Returns dst.
 */
char *rq_sanitise_detail(char *dst, size_t dst_size, const char *src);

#endif /* P4_ROLL_QUEUE_H */
