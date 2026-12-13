/* MEDIA_LIST, MEDIA_READ, MEDIA_THUMB, MEDIA_INFO, MEDIA_DELETE,
 * MEDIA_FAVORITE and MEDIA_PIVOT, each run under kdp_with_card(). The card
 * reads and META.JSON rewrites behind them are kdp_media_store.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "kdp_server_internal.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "gallery.h"
#include "gallery_index.h"
#include "klog.h"
#include "storage.h"
#include "upload_queue.h"
#include "upload_store.h"

static const char *TAG = "kdp_server";

/* How long a MEDIA_* command waits for the card before answering BUSY. A
 * capture holds it for a few seconds; an upload chunk yields within one chunk
 * read. Longer than the latter, shorter than a host's request timeout. */
#define MEDIA_CARD_WAIT_MS 3000

/**
 * Run a MEDIA_* handler holding the card as the UI user.
 *
 * These six handlers opened FAT directly. Capture and upload were serialised
 * through storage_acquire(), so the gallery reads and META.JSON rewrites a
 * host issues were the remaining traffic that could land on the SDMMC bus
 * while four frames were being written. Nothing corrupts - FATFS has its own
 * lock - but the frame spread widens and a MEDIA_READ mid-capture stalls
 * behind the writes anyway. Taking the lock says so up front: BUSY, retry.
 */
/*
 * Whether kdp_with_card still holds the card for the handler now running.
 *
 * A file static because the KDP server dispatches one command at a time on
 * one task - the same rule s_meta_buf relies on.
 */
static bool s_media_card_held;

/**
 * "I am finished with the card." Releases it early; idempotent.
 *
 * Every MEDIA_* handler emitted its reply while still holding the card, and a
 * reply costs up to TX_LOCK_TIMEOUT_MS 2000 waiting for the TX lock plus
 * RESPONSE_WRITE_TIMEOUT_MS 1500 writing - 3.5 s of a host not reading, with
 * the card held the whole time. A capture pressing the shutter in that window
 * waited for a USB write. The card work and the write have nothing to do with
 * each other, so the handlers call this between them.
 *
 * kdp_with_card() calls it again after the handler returns, which covers the
 * argument-validation early returns - those touch no card at all.
 */
static void media_card_done(void) {
  if (!s_media_card_held) return;
  s_media_card_held = false;
  storage_release(STORAGE_USER_UI);
}

/*
 * The file the last MEDIA_READ or MEDIA_THUMB read, kept open.
 *
 * A host reads a photograph 8 KiB at a time and every chunk used to fopen()
 * the file again. An open by path scans the CAPTURES directory from its start:
 * with 990 captures on the card one chunk measured 200 ms, nearly all of it
 * the scan, and a 2.4 MB wigglegram took a minute to open in Studio
 * (KD4-D121BC, 2026-12-11). The next chunk of the same file now reads from
 * the handle it already has.
 *
 * One handle, read-only, touched by the KDP task alone. It is closed when a
 * different file is asked for, before any other card command, on a read
 * error, and by kdp_media_idle() once nothing has read it for SLICE_KEEP_MS,
 * so it does not outlive the transfer it serves.
 */
#define SLICE_KEEP_MS 1500
static FILE *s_slice_file;
static char s_slice_path[200];
static int64_t s_slice_used_us;

static void slice_close(void) {
  if (s_slice_file != NULL) fclose(s_slice_file);
  s_slice_file = NULL;
  s_slice_path[0] = '\0';
}

void kdp_media_idle(void) {
  if (s_slice_file == NULL) return;
  if (esp_timer_get_time() - s_slice_used_us > (int64_t)SLICE_KEEP_MS * 1000) slice_close();
}

void kdp_with_card(uint8_t cmd, uint32_t seq, const cJSON *req, kdp_media_handler_t fn) {
  if (!storage_acquire(STORAGE_USER_UI, MEDIA_CARD_WAIT_MS)) {
    /* Whoever is actually holding it, not "a capture".
     *
     * This said "Card is busy with a capture" on every timeout. At the bench
     * the holder was the gallery's own index rebuild and the message sent a
     * session looking for a capture that was not running. storage.c owns the
     * phrasing now - the same text reached six sites by copy, which is how it
     * stayed wrong in all six. */
    char msg[96];
    storage_card_busy_message(msg, sizeof msg);
    kdp_send_nack(cmd, seq, "BUSY", msg);
    return;
  }
  s_media_card_held = true;
  /* A list, a delete or a metadata write: nothing stays open across it. */
  if (cmd != KDP_CMD_MEDIA_READ && cmd != KDP_CMD_MEDIA_THUMB) slice_close();
  /*
   * The yield, polled before any card work starts.
   *
   * storage_acquire's lock is priority-ordered but it does not preempt: a
   * capture that asked for the card while this command was queueing gets the
   * grant only when this handler is done. Nothing here checked, so a MEDIA_*
   * command that arrived a millisecond before a shutter press ran its whole
   * directory walk first. Answering BUSY costs the host one retry; the
   * shutter cannot retry.
   */
  if (storage_yield_requested(STORAGE_USER_UI)) {
    media_card_done();
    char msg[96];
    storage_card_busy_message(msg, sizeof msg);
    kdp_send_nack(cmd, seq, "BUSY", msg);
    return;
  }
  fn(seq, req);
  media_card_done();
}

/*
 * Which files inside a capture folder a host may ask for.
 *
 * An allow-list, not a sanitiser. kdp_media_id_ok() has already pinned the id to
 * a UUID, but the file name is attacker-chosen too and "..\\" or a device
 * name on a FAT volume would walk out of the folder just as effectively.
 *
 * The names are STORAGE_CAPTURE_FILES, the same array storage.c deletes a
 * capture with. There used to be a second copy here, and a seventh file added
 * to a capture would have been written by one list and unreachable through
 * the other.
 */
static bool media_file_allowed(const char *name) {
  for (int i = 0; i < STORAGE_CAPTURE_FILE_COUNT; i++) {
    if (strcmp(name, STORAGE_CAPTURE_FILES[i]) == 0) return true;
  }
  /* The upload record beside the capture. Readable so a bench can back up and
   * audit the queue over KDP before touching it; it is not a capture file, so
   * it stays out of STORAGE_CAPTURE_FILES and out of the delete path. */
  return strcmp(name, UPLOAD_STORE_RECORD) == 0;
}

/* One response carries at most this much file. KDP_MAX_PAYLOAD is 16 KB and
 * the frame's own header and CRC have to fit alongside it. */
#define MEDIA_READ_MAX 8192

/* The reply buffer for MEDIA_READ and MEDIA_THUMB, in PSRAM (#244). Up to
 * MEDIA_READ_MAX, so a plain malloc put it in internal SRAM for every MEDIA_READ
 * a client sends. It is filled by fread and copied into the frame by kdp_send_raw;
 * the P4's SDMMC DMA reaches PSRAM when the buffer is cache-line aligned, so
 * whole-sector reads stay on the direct path. Internal only if PSRAM is
 * exhausted. Free with free(). */
static uint8_t *media_buf_alloc(size_t n) {
  uint8_t *buf = heap_caps_aligned_alloc(64, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return buf != NULL ? buf : malloc(n);
}

/* Upper bound for a read offset. fseek() takes a long, which is 32-bit here,
 * and FAT32 caps a file at 4 GB anyway; 2^31-1 is exactly representable as a
 * double, so clamping to it cannot round past LONG_MAX on the way back. */
#define MEDIA_OFFSET_MAX 2147483647.0

/* One slice of one capture file as a binary reply: the request's offset and
 * length, clamped. MEDIA_READ and MEDIA_THUMB differ only in the file they
 * name and in what they say when it is not there. */
static void media_send_slice(uint8_t cmd, uint32_t seq, const cJSON *req, const char *path,
                             const char *not_found) {
  FILE *f = s_slice_file;
  if (f == NULL || strcmp(s_slice_path, path) != 0) {
    slice_close();
    f = fopen(path, "rb");
    if (f == NULL) {
      kdp_send_nack(cmd, seq, "NOT_FOUND", not_found);
      return;
    }
    s_slice_file = f;
    strlcpy(s_slice_path, path, sizeof s_slice_path);
  }
  s_slice_used_us = esp_timer_get_time();
  const long offset = kdp_clamp_num(cJSON_GetObjectItem(req, "offset"), 0, MEDIA_OFFSET_MAX, 0);
  const long length =
      kdp_clamp_num(cJSON_GetObjectItem(req, "length"), 1, MEDIA_READ_MAX, MEDIA_READ_MAX);
  if (fseek(f, offset, SEEK_SET) != 0) {
    slice_close();
    kdp_send_nack(cmd, seq, "BAD_REQUEST", "Offset is past the end of the file");
    return;
  }
  uint8_t *buf = media_buf_alloc((size_t)length);
  if (buf == NULL) {
    kdp_send_nack(cmd, seq, "BUSY", "Out of memory");
    return;
  }
  const size_t got = fread(buf, 1, (size_t)length, f);
  /* A short read is the end of the file or a card that went away. Either
   * way the handle is done; the next request opens the file again. */
  if (got < (size_t)length) slice_close();
  /* The bytes are in RAM; the card is not needed to put them on the wire, and
   * the wire can take 3.5 s. See media_card_done(). */
  media_card_done();
  /* A zero-length reply is the honest answer for a read that starts exactly
   * at the end of the file, and is how a client knows it has everything. */
  kdp_send_raw(cmd, KDP_FLAG_RESPONSE | KDP_FLAG_BINARY, seq, buf, got);
  free(buf);
}

/**
 * Stream bytes out of one file in a capture.
 *
 * The reply is raw file bytes with KDP_FLAG_BINARY set - no JSON envelope,
 * because a 300 KB JPEG through base64 would cost a third again in transfer
 * for nothing. The caller asked for an offset and a length, so it already
 * knows what it is looking at; a short reply means end of file. Errors come
 * back as JSON with the ERROR flag, so the two are never ambiguous.
 */
void kdp_handle_media_read(uint32_t seq, const cJSON *req) {
  const cJSON *jid = cJSON_GetObjectItem(req, "id");
  const cJSON *jfile = cJSON_GetObjectItem(req, "file");
  if (!cJSON_IsString(jid) || !kdp_media_id_ok(jid->valuestring)) {
    kdp_send_nack(KDP_CMD_MEDIA_READ, seq, "BAD_REQUEST", "Expected a capture id");
    return;
  }
  const char *file = (cJSON_IsString(jfile) && jfile->valuestring) ? jfile->valuestring : "C1.JPG";
  if (!media_file_allowed(file)) {
    kdp_send_nack(KDP_CMD_MEDIA_READ, seq, "BAD_REQUEST", "Not a file a capture contains");
    return;
  }

  char path[200];
  snprintf(path, sizeof path, "%s/%s/%s", CAPTURES_DIR, jid->valuestring, file);
  media_send_slice(KDP_CMD_MEDIA_READ, seq, req, path, "No such capture file");
}

/* THUMB.JPG is written at capture time, so this is a read with a fixed name
 * rather than a decode-and-scale on demand. A capture taken by firmware older
 * than this one has no thumbnail and says so instead of inventing one. */
void kdp_handle_media_thumb(uint32_t seq, const cJSON *req) {
  const cJSON *jid = cJSON_GetObjectItem(req, "id");
  if (!cJSON_IsString(jid) || !kdp_media_id_ok(jid->valuestring)) {
    kdp_send_nack(KDP_CMD_MEDIA_THUMB, seq, "BAD_REQUEST", "Expected a capture id");
    return;
  }
  char path[200];
  snprintf(path, sizeof path, "%s/%s/THUMB.JPG", CAPTURES_DIR, jid->valuestring);
  media_send_slice(KDP_CMD_MEDIA_THUMB, seq, req, path,
                   "This capture has no thumbnail; read C1.JPG instead");
}

void kdp_handle_media_list(uint32_t seq, const cJSON *req) {
  storage_status_t sd;
  storage_get_status(&sd);
  if (!sd.mounted) {
    kdp_send_nack(KDP_CMD_MEDIA_LIST, seq, "NO_CARD", "No card mounted");
    return;
  }

  const cJSON *jc = cJSON_GetObjectItem(req, "cursor");
  const cJSON *jl = cJSON_GetObjectItem(req, "limit");
  const int cursor = (int)kdp_clamp_num(jc, 0, MEDIA_INDEX_MAX, 0);
  /* 100 is maxGalleryPageSize in GET_CAPABILITIES. */
  const int limit = (int)kdp_clamp_num(jl, 1, 100, 50);

  /*
   * FAST PATH: the persisted order index. RECOVERY PATH: the card walk.
   *
   * Normal listing must never walk the card - that is what took 81.7 s on a
   * 1,325-capture card and timed every client out. The walk stays for the case
   * the index cannot answer: missing, unreadable, or no usable header, which
   * happens on a card written by an older firmware, one edited in a PC, or
   * before the gallery has ever built the index.
   */
  gidx_entry_t *page = heap_caps_malloc(sizeof *page * (size_t)limit, MALLOC_CAP_SPIRAM);
  if (page == NULL) {
    kdp_send_nack(KDP_CMD_MEDIA_LIST, seq, "BUSY", "Out of memory");
    return;
  }
  int total = 0;
  bool stale = false;
  const int from_index = kdp_media_index_page(cursor, limit, page, &total, &stale);

  if (from_index >= 0) {
    cJSON *json = cJSON_CreateObject();
    /*
     * `total` is every valid capture the index holds - photographs, counted,
     * not directory entries. kdp_media_scan's old figure counted anything readdir
     * returned and reported 1325 where the photograph count was lower.
     */
    cJSON_AddNumberToObject(json, "total", total);
    cJSON *items = cJSON_AddArrayToObject(json, "items");
    for (int i = 0; i < from_index; i++) {
      cJSON_AddItemToArray(items, kdp_media_summary(page[i].name));
    }
    const int next = cursor + from_index;
    if (next < total) cJSON_AddNumberToObject(json, "nextCursor", next);
    else cJSON_AddNullToObject(json, "nextCursor");
    cJSON_AddBoolToObject(json, "hasMore", next < total);
    /* Beyond the Studio interface, and only when true: the index is readable
     * but disagrees with its own header, so the gallery owes a rebuild. A
     * host that ignores it sees a correct list either way. */
    if (stale) cJSON_AddBoolToObject(json, "indexStale", true);
    heap_caps_free(page);
    media_card_done(); /* the document is built; the write is not card work */
    kdp_send_json(KDP_CMD_MEDIA_LIST, seq, json);
    return;
  }
  heap_caps_free(page);

  ESP_LOGW(TAG, "no usable order index; falling back to the card walk");
  klog("P4", "media list: no order index, walking the card");

  char (*names)[64] = calloc(MEDIA_MAX_LIST, 64);
  if (names == NULL) {
    kdp_send_nack(KDP_CMD_MEDIA_LIST, seq, "BUSY", "Out of memory");
    return;
  }
  int on_card = 0;
  const int listable = kdp_media_scan(names, MEDIA_MAX_LIST, &on_card);

  cJSON *json = cJSON_CreateObject();
  /*
   * `on_card` now applies the product's eligibility rule inside kdp_media_scan -
   * a capture-shaped directory holding a committed META.JSON - so it is a
   * photograph count rather than a directory-entry count.
   */
  cJSON_AddNumberToObject(json, "total", on_card);
  cJSON *items = cJSON_AddArrayToObject(json, "items");
  int sent = 0;
  for (int i = cursor; i < listable && sent < limit; i++, sent++) {
    cJSON_AddItemToArray(items, kdp_media_summary(names[i]));
  }
  const int next = cursor + sent;
  if (next < listable) cJSON_AddNumberToObject(json, "nextCursor", next);
  else cJSON_AddNullToObject(json, "nextCursor");
  cJSON_AddBoolToObject(json, "hasMore", next < listable);
  free(names);
  media_card_done();
  kdp_send_json(KDP_CMD_MEDIA_LIST, seq, json);
}

void kdp_handle_media_info(uint32_t seq, const cJSON *req) {
  const cJSON *jid = cJSON_GetObjectItem(req, "id");
  if (!cJSON_IsString(jid) || !kdp_media_id_ok(jid->valuestring)) {
    kdp_send_nack(KDP_CMD_MEDIA_INFO, seq, "BAD_REQUEST", "Expected a capture id");
    return;
  }
  const char *id = jid->valuestring;

  char dir[160];
  snprintf(dir, sizeof dir, "%s/%s", CAPTURES_DIR, id);
  struct stat st;
  if (stat(dir, &st) != 0) {
    kdp_send_nack(KDP_CMD_MEDIA_INFO, seq, "NOT_FOUND", "No such capture");
    return;
  }

  cJSON *json = kdp_media_summary(id);
  cJSON *files = cJSON_AddArrayToObject(json, "files");
  static const char *FILES[4] = {"C1.JPG", "C2.JPG", "C3.JPG", "C4.JPG"};
  for (int i = 0; i < 4; i++) {
    const long sz = kdp_media_file_size(id, FILES[i]);
    if (sz < 0) continue;
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "name", FILES[i]);
    cJSON_AddNumberToObject(f, "sizeBytes", (double)sz);
    /* sha256 is in the contract and is not computed here: hashing four
     * multi-megabyte JPEGs on request would block the link for seconds. The
     * field is omitted rather than filled with a wrong or empty digest. */
    cJSON_AddItemToArray(files, f);
  }
  cJSON *meta = kdp_media_meta(id);
  if (meta) cJSON_AddItemToObject(json, "meta", meta);
  kdp_send_json(KDP_CMD_MEDIA_INFO, seq, json);
}

void kdp_handle_media_delete(uint32_t seq, const cJSON *req) {
  const cJSON *jid = cJSON_GetObjectItem(req, "id");
  if (!cJSON_IsString(jid) || !kdp_media_id_ok(jid->valuestring)) {
    kdp_send_nack(KDP_CMD_MEDIA_DELETE, seq, "BAD_REQUEST", "Expected a capture id");
    return;
  }
  char dir[160];
  snprintf(dir, sizeof dir, "%s/%s", CAPTURES_DIR, jid->valuestring);
  struct stat st;
  if (stat(dir, &st) != 0) {
    kdp_send_nack(KDP_CMD_MEDIA_DELETE, seq, "NOT_FOUND", "No such capture");
    return;
  }
  /* Queue first, files second - the same order as Delete All. A job left
   * behind re-read a missing asset to the retry cap and parked FAILED, and
   * that number then sat in UPLOAD_QUEUE_STATUS until a reboot. */
  upload_queue_forget(jid->valuestring);
  storage_capture_remove(jid->valuestring);
  /* Told, after the delete and only after it. The gallery's order index would
   * otherwise still name this capture, and the first evidence would be a tile
   * that cannot find its META.JSON - which costs a full rebuild of the order.
   * Non-blocking, so it is safe on the KDP server task; the mutation happens
   * on the gallery task. */
  gallery_note_removed(jid->valuestring);
  klog("P4", "media delete %s", jid->valuestring);
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "id", jid->valuestring);
  cJSON_AddBoolToObject(json, "deleted", true);
  kdp_send_json(KDP_CMD_MEDIA_DELETE, seq, json);
}

void kdp_handle_media_pivot(uint32_t seq, const cJSON *req) {
  const cJSON *jid = cJSON_GetObjectItem(req, "id");
  const cJSON *jp = cJSON_GetObjectItem(req, "pivot");
  double pivot[2] = {0, 0};
  bool has = false;
  if (cJSON_IsObject(jp)) {
    const cJSON *jx = cJSON_GetObjectItem(jp, "x");
    const cJSON *jy = cJSON_GetObjectItem(jp, "y");
    if (!cJSON_IsNumber(jx) || !cJSON_IsNumber(jy)) {
      kdp_send_nack(KDP_CMD_MEDIA_PIVOT, seq, "BAD_REQUEST", "Expected pivot {x, y}");
      return;
    }
    pivot[0] = jx->valuedouble;
    pivot[1] = jy->valuedouble;
    has = true;
  } else if (jp != NULL && !cJSON_IsNull(jp)) {
    kdp_send_nack(KDP_CMD_MEDIA_PIVOT, seq, "BAD_REQUEST", "Expected {id, pivot}");
    return;
  }
  if (!cJSON_IsString(jid) || !kdp_media_id_ok(jid->valuestring)) {
    kdp_send_nack(KDP_CMD_MEDIA_PIVOT, seq, "BAD_REQUEST", "Expected {id, pivot}");
    return;
  }
  const char *id = jid->valuestring;
  const esp_err_t err = media_pivot_set(id, has ? pivot : NULL);
  if (err == ESP_ERR_INVALID_ARG) {
    kdp_send_nack(KDP_CMD_MEDIA_PIVOT, seq, "BAD_REQUEST", "A pivot is two fractions of the frame");
    return;
  }
  if (err == ESP_ERR_NOT_FOUND) {
    kdp_send_nack(KDP_CMD_MEDIA_PIVOT, seq, "NOT_FOUND", "No metadata for that capture");
    return;
  }
  if (err == ESP_ERR_NO_MEM) {
    kdp_send_nack(KDP_CMD_MEDIA_PIVOT, seq, "STORAGE_ERROR", "Out of memory");
    return;
  }
  if (err != ESP_OK) {
    kdp_send_nack(KDP_CMD_MEDIA_PIVOT, seq, "STORAGE_ERROR", "Could not rewrite META.JSON");
    return;
  }
  klog("P4", "media pivot %s %s", id, has ? "set" : "removed");
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "id", id);
  if (has) {
    cJSON *p = cJSON_AddObjectToObject(json, "pivot");
    cJSON_AddNumberToObject(p, "x", pivot[0]);
    cJSON_AddNumberToObject(p, "y", pivot[1]);
  } else {
    cJSON_AddNullToObject(json, "pivot");
  }
  kdp_send_json(KDP_CMD_MEDIA_PIVOT, seq, json);
}

void kdp_handle_media_favorite(uint32_t seq, const cJSON *req) {
  const cJSON *jid = cJSON_GetObjectItem(req, "id");
  const cJSON *jfav = cJSON_GetObjectItem(req, "favorite");
  if (!cJSON_IsString(jid) || !kdp_media_id_ok(jid->valuestring) || !cJSON_IsBool(jfav)) {
    kdp_send_nack(KDP_CMD_MEDIA_FAVORITE, seq, "BAD_REQUEST", "Expected {id, favorite}");
    return;
  }
  const char *id = jid->valuestring;
  const bool fav = cJSON_IsTrue(jfav);
  const esp_err_t err = media_favorite_set(id, fav);
  if (err == ESP_ERR_NOT_FOUND) {
    kdp_send_nack(KDP_CMD_MEDIA_FAVORITE, seq, "NOT_FOUND", "No metadata for that capture");
    return;
  }
  if (err == ESP_ERR_NO_MEM) {
    kdp_send_nack(KDP_CMD_MEDIA_FAVORITE, seq, "STORAGE_ERROR", "Out of memory");
    return;
  }
  if (err != ESP_OK) {
    kdp_send_nack(KDP_CMD_MEDIA_FAVORITE, seq, "STORAGE_ERROR", "Could not rewrite META.JSON");
    return;
  }

  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "id", id);
  cJSON_AddBoolToObject(json, "favorite", fav);
  kdp_send_json(KDP_CMD_MEDIA_FAVORITE, seq, json);
}
