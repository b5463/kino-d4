/* ------------------------------------------------------------------ */
/* Media                                                               */
/*                                                                     */
/* Captures live at /sdcard/KINO/CAPTURES/<uuid>/ with C1.JPG and       */
/* META.JSON inside, which storage.c already writes. The card is the    */
/* only index there is - no database is kept, deliberately: a card      */
/* pulled and edited on a laptop is a normal thing to do to a camera,   */
/* and an index would then be a lie that survives reboots.              */
/* ------------------------------------------------------------------ */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "kdp_server_internal.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "gallery.h"
#include "gallery_index.h"
#include "klog.h"
#include "meta.h"
#include "pure.h"
#include "storage.h"

static const char *TAG = "kdp_server";

/* Directory names, sorted, so paging is stable between calls. A capture id
 * sorts lexicographically the same way it sorts by time because the sequence
 * is zero-padded, so this is also newest-last. */
/*
 * When a capture was taken, straight out of its META.JSON.
 *
 * The obvious key is the directory mtime, and it does not work here: stat()
 * on both the folder and its META.JSON came back with times that sorted every
 * capture equal, so the list stayed in readdir order - which for UUID names is
 * meaningless. capturedAtMs is written by the capture itself and is visibly
 * correct in MEDIA_LIST output, so it is the key that actually orders.
 *
 * Read with a bounded fread and a strstr rather than a cJSON parse: this runs
 * once per capture on the card just to sort them, and the page a client
 * actually receives still gets a full parse. 512 bytes covers it - the key
 * sits in the first hundred or so of every META.JSON this firmware writes.
 */
static char s_taken_path[200];
static char s_taken_head[512];

static uint64_t capture_taken_ms(const char *dir_name) {
  /* .bss, same reason as kdp_media_meta above: one command at a time on one task. */
  char *const path = s_taken_path;
  snprintf(path, sizeof s_taken_path, "%s/%s/META.JSON", CAPTURES_DIR, dir_name);
  FILE *f = fopen(path, "rb");
  if (f == NULL) return 0;
  char *const head = s_taken_head;
  const size_t got = fread(head, 1, sizeof s_taken_head - 1, f);
  fclose(f);
  head[got] = '\0';
  const char *k = strstr(head, "\"capturedAtMs\"");
  if (k == NULL) return 0;
  k = strchr(k, ':');
  if (k == NULL) return 0;
  return strtoull(k + 1, NULL, 10);
}

/**
 * Fill `names` with the newest `cap` capture directories, newest first.
 *
 * Returns how many rows were written; `*on_card` gets how many capture
 * directories the walk actually saw, which is the larger number past
 * MEDIA_MAX_LIST. The caller needs both and they are not the same figure:
 * MEDIA_LIST reports the walked count as `total` and pages over the returned
 * rows. Returning only the row count made `total` the page bound, so a card
 * holding 700 captures reported 512 and a client that trusted `total` stopped
 * asking there.
 */
int kdp_media_scan(char (*names)[64], int cap, int *on_card) {
  *on_card = 0;
  DIR *d = opendir(CAPTURES_DIR);
  if (d == NULL) return 0;
  /*
   * Timestamps collected during the walk, not after it, so a full card can
   * evict its oldest instead of dropping whatever readdir happened to hand
   * over last. This used to stop dead at `cap`, which meant that past
   * MEDIA_MAX_LIST captures the NEWEST could be the ones omitted - the exact
   * failure the sort was added to fix. gallery.c solved the same problem the
   * same way.
   */
  /* PSRAM first (#244): 4 KB at MEDIA_MAX_LIST, CPU-only, one task. A NULL
   * here is already handled below - the sort falls back to names. */
  uint64_t *when = heap_caps_calloc((size_t)cap, sizeof *when, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (when == NULL) when = calloc((size_t)cap, sizeof *when);
  int count = 0;
  int total = 0;
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    if (e->d_name[0] == '.') continue;
    /* The gallery's order index lives in this directory, so readdir hands it
     * back here too. Listed as a capture it would make MEDIA_LIST report one
     * more photograph than the card holds, and MEDIA_INFO on it would answer
     * with an empty summary. */
    if (gidx_is_index_file(e->d_name)) continue;
    /* Anything that will not fit is not one of ours: capture directories are
     * UUID-shaped and well under this. Skipping is better than truncating,
     * which would produce an id that maps to no directory. */
    const size_t len = strlen(e->d_name);
    if (len == 0 || len >= 64) continue;
    /*
     * TODO(#media-count): `total` counts every entry readdir returns, so a
     * card carrying stray folders or interrupted commits reports more
     * photographs than it holds - 1325 measured on the bench card. The
     * eligibility rule belongs here, but adding a stat() per entry to a walk
     * that already opens META.JSON per entry pushed this command from 83 s to
     * over 150 s and it timed out. MEDIA_LIST needs the gallery's persisted
     * order index (gallery_index.h) instead of re-reading the card, and that
     * is the change this figure waits on. The UI's Photos row and Delete All
     * no longer depend on it - they use gallery_media_count().
     */
    total++;

    if (count < cap) {
      memcpy(names[count], e->d_name, len + 1);
      if (when != NULL) when[count] = capture_taken_ms(e->d_name);
      count++;
      continue;
    }
    if (when == NULL) continue; /* no timestamps: keep the first `cap`, as before */

    const uint64_t taken = capture_taken_ms(e->d_name);
    int oldest = 0;
    for (int i = 1; i < cap; i++) {
      if (when[i] < when[oldest]) oldest = i;
    }
    if (taken > when[oldest]) {
      memcpy(names[oldest], e->d_name, len + 1);
      when[oldest] = taken;
    }
  }
  closedir(d);

  /*
   * Newest first, by directory mtime.
   *
   * This sorted by strcmp on the folder name, and the names are UUIDs, so the
   * list came back alphabetical: 007f5d03, 049c0c3e, 05089a35. A client asking
   * for the first page got the oldest pictures on the card, and a shot just
   * taken could be a hundred entries down. Sorting by name is stable and
   * meaningless; a gallery wants the last thing photographed at the top.
   *
   * capturedAtMs from each META.JSON, read with a bounded fread rather than a
   * full parse. Directory mtime was tried first and sorted everything equal.
   */

  /* Insertion sort: a card holds hundreds of captures, not millions, and this
   * avoids dragging qsort's comparator indirection in for it. Falls back to
   * name order if the mtime allocation failed - a wrong order beats no list. */
  for (int i = 1; i < count; i++) {
    char key[64];
    memcpy(key, names[i], 64);
    const uint64_t key_when = when != NULL ? when[i] : 0;
    int j = i - 1;
    /* memcpy, not snprintf: the source and destination are rows of the same
     * array, and snprintf is not defined for overlapping objects. */
    while (j >= 0 && (when != NULL ? when[j] < key_when : strcmp(names[j], key) > 0)) {
      memcpy(names[j + 1], names[j], 64);
      if (when != NULL) when[j + 1] = when[j];
      j--;
    }
    memcpy(names[j + 1], key, 64);
    if (when != NULL) when[j + 1] = key_when;
  }
  free(when);
  if (total > count) {
    klog("P4", "media list: %d captures on the card, returning the newest %d", total, count);
  }
  *on_card = total;
  return count;
}

/* Read <dir>/META.JSON. Returns NULL when absent or unparseable - a capture
 * whose metadata is gone is still listed, just with less to say about it. */
/*
 * Scratch in .bss, not on the stack.
 *
 * 160 + 1024 bytes of locals sat on the deepest branch this task has:
 * kdp_handle_media_list -> kdp_media_summary -> kdp_media_meta -> cJSON_Parse, once per
 * item for up to 100 items, with the fopen chain and cJSON's recursion on top
 * - about 3.4 KB of the 8192 this task gets. That is the same shape as the
 * frame that just overflowed the UI task's 8192 opening the gallery, so it is
 * moved for the same reason, before it becomes the same bug.
 *
 * Safe as file statics because the KDP server dispatches one command at a
 * time on one task, and nothing outside this file calls these.
 */
static char s_meta_path[160];
/*
 * 4 KB, not 1 KB, and it is the third time this project has been bitten by a
 * fixed buffer smaller than a four-camera META.JSON.
 *
 * A four-camera document measured 2301 B on the bench card (three cameras is
 * 1916 B). At 1024 the fread returned a truncated object, cJSON refused it,
 * kdp_media_meta() answered NULL, and every four-camera capture listed as
 * `status: unknown, frameCount: 0, capturedAt: ""` - a gallery of blanks over
 * photographs that are perfectly intact on the card. #168 was the same
 * mistake in the Roll-provenance reader at 2048 B, and upload_store.c's
 * META_READ_MAX is the 4096 both frame-list and roll-id readers now share.
 *
 * Kept in .bss with the path for the reason below; 4 KB is affordable there
 * and would not be on this task's 8 KB stack.
 */
#define MEDIA_META_MAX 4096
static char s_meta_buf[MEDIA_META_MAX];

cJSON *kdp_media_meta(const char *id) {
  char *const path = s_meta_path;
  char *const buf = s_meta_buf;
  snprintf(path, sizeof s_meta_path, "%s/%s/META.JSON", CAPTURES_DIR, id);
  errno = 0;
  FILE *f = fopen(path, "rb");
  if (f == NULL && errno == ENOENT) {
    /* A rewrite whose rename failed left the document as a whole META.TMP
     * (media_meta_write). Put it back now, not at the next boot. */
    char dir[160];
    snprintf(dir, sizeof dir, "%s/%s", CAPTURES_DIR, id);
    if (storage_meta_tmp_restore(dir)) {
      klog("SD", "capture %.8s: META.JSON restored from META.TMP", id);
      f = fopen(path, "rb");
    }
  }
  if (f == NULL) return NULL;
  const size_t got = fread(buf, 1, sizeof s_meta_buf - 1, f);
  fclose(f);
  buf[got] = '\0';
  /* Off the card, so not ours to trust: see pure_json_depth_ok. */
  if (!pure_json_depth_ok(buf, PURE_JSON_MAX_DEPTH)) return NULL;
  return cJSON_Parse(buf);
}

long kdp_media_file_size(const char *id, const char *name) {
  char path[160];
  snprintf(path, sizeof path, "%s/%s/%s", CAPTURES_DIR, id, name);
  struct stat st;
  if (stat(path, &st) != 0) return -1;
  return (long)st.st_size;
}

/* One CaptureSummary. Fields the metadata does not carry are reported as the
 * contract's own neutral values rather than guessed at. */
cJSON *kdp_media_summary(const char *id) {
  cJSON *meta = kdp_media_meta(id);
  cJSON *item = cJSON_CreateObject();
  cJSON_AddStringToObject(item, "id", id);

  /* The META.JSON -> CaptureSummary mapping lives in meta.c so it can be
   * host-tested. This read keys the document never contained and reported
   * every capture as a wiggle at the epoch; the tests in
   * firmware/p4/host_tests now pin it. */
  meta_capture_summary(meta, item);

  /* From the document when it has the sizes (meta.h: the stat calls were
   * 8.6 s a page on a full card); from the card only when it does not. */
  long total = meta_frames_bytes(meta);
  if (total < 0) {
    total = 0;
    static const char *FILES[4] = {"C1.JPG", "C2.JPG", "C3.JPG", "C4.JPG"};
    for (int i = 0; i < 4; i++) {
      const long sz = kdp_media_file_size(id, FILES[i]);
      if (sz > 0) total += sz;
    }
  }
  cJSON_AddNumberToObject(item, "totalKB", (double)(total / 1024));

  if (meta) cJSON_Delete(meta);
  return item;
}

/*
 * Whether a host-supplied capture id may be pasted into a path.
 *
 * Every MEDIA_* handler builds "/sdcard/KINO/CAPTURES/<id>/..." from this
 * string. MEDIA_INFO, MEDIA_DELETE and MEDIA_FAVORITE only rejected '/', so
 * {"id":".."} named the CAPTURES directory itself and MEDIA_DELETE walked it:
 * storage_capture_delete() unlinked C1..C4.JPG and META.JSON out of the
 * parent of every capture on the card.
 *
 * So all six ask the same question, and it is the strict one the orphan sweep
 * already uses: a v4 UUID, exactly the shape storage.c writes. ".." fails it
 * on the first character. pure.c is host-tested (test_pure.c) precisely so
 * this check has a test that runs on every build.
 */
bool kdp_media_id_ok(const char *id) { return id != NULL && pure_is_capture_dirname(id); }

/*
 * MEDIA_LIST's fast path: the persisted order index.
 *
 * The walk below it opens META.JSON once per capture directory to sort by
 * capture time, and on the bench card of 1,325 that measured 81.7 s - long
 * past any client's timeout, which is how a card of photographs reached a UI
 * as nothing at all. gallery.c already maintains INDEX.TXT for exactly this
 * reason: capture times and names, newest first, written once per change to
 * the card.
 *
 * So: read that one file and page it. The whole index for 4096 entries is
 * about 200 KB, read into PSRAM in one fread, and gidx_page() counts every
 * valid line while copying only the requested window.
 *
 * Returns the number of items written to `out`, or -1 when the index is
 * missing, unreadable or has no usable header - which is the caller's signal
 * to fall back to the exhaustive walk. `*total` is every valid capture in the
 * index; `*stale` says the header disagreed with its own body, which means the
 * index wants rebuilding even though this read succeeded.
 */
int kdp_media_index_page(int cursor, int limit, gidx_entry_t *out, int *total, bool *stale) {
  if (total != NULL) *total = 0;
  if (stale != NULL) *stale = false;

  FILE *f = fopen(CAPTURES_DIR "/" GIDX_FILE, "rb");
  if (f == NULL) return -1;

  const size_t cap = gidx_max_bytes(MEDIA_INDEX_MAX) + 1;
  char *text = heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
  if (text == NULL) {
    fclose(f);
    return -1;
  }
  const size_t got = fread(text, 1, cap - 1, f);
  fclose(f);
  text[got] = '\0';

  gidx_header_t hdr;
  int counted = 0, skipped = 0;
  const int n = gidx_page(text, cursor, limit, out, &hdr, &counted, &skipped);
  heap_caps_free(text);
  if (n < 0) return -1;

  /*
   * An index shorter than the card it describes.
   *
   * `total_seen` is what the walk that wrote this file counted on the card;
   * `entries` is what it could store. When the second is smaller the file is
   * honest but incomplete - written by a firmware whose cap was lower - and
   * reporting `counted` would under-report the card. So report the card's own
   * figure and ask the gallery to rebuild, which it can now do because this
   * build's cap fits.
   */
  if (counted < hdr.total_seen && hdr.total_seen <= MEDIA_INDEX_MAX) {
    ESP_LOGI(TAG, "order index holds %d of %d captures; asking for a rebuild", counted,
             hdr.total_seen);
    gallery_refresh();
    if (total != NULL) *total = hdr.total_seen;
    if (stale != NULL) *stale = true;
    return n;
  }

  if (total != NULL) *total = counted;
  if (stale != NULL) *stale = counted != hdr.entries;
  if (counted != hdr.entries) {
    /* Not fatal and not silent: the file is readable and every line in it is
     * good, but it does not hold what its own header claims - a write cut
     * short, or a card edited elsewhere. The count reported is the one the
     * lines support. */
    ESP_LOGW(TAG, "order index header claims %d captures, body holds %d", hdr.entries, counted);
  }
  if (skipped > 0) ESP_LOGW(TAG, "order index: %d unreadable lines skipped", skipped);
  return n;
}

/* Favourite is a flag inside META.JSON, so it travels with the capture when
 * the card is moved - which is the whole point of keeping no index.
 *
 * The read and the rewrite live here rather than inside the command handler
 * because the body's photograph screen sets the same flag (issue #144) and two
 * implementations of "rewrite META.JSON with favorite flipped" is one too
 * many. This file already owns kdp_media_meta() and the CAPTURES_DIR path, so
 * moving them into gallery.c would have dragged that with them.
 *
 * BOTH REQUIRE THE CALLER TO HOLD THE CARD, storage_acquire(STORAGE_USER_UI).
 * That is not only about the SD bus: kdp_media_meta() parses into file statics
 * that are safe precisely because every path that touches them holds the one
 * card mutex. The KDP side gets that from kdp_with_card(); the UI side takes it
 * around the call.
 */
/* The rewrite itself: META.JSON replaced whole from the parsed document,
 * which this takes over and deletes.
 *
 * Written to META.TMP and renamed over, as storage_capture_commit() does. It
 * was written in place: fopen "wb" cut the old document to nothing first, so
 * a full card or a pulled one during a favourite tap left a truncated
 * META.JSON - a capture whose mode, frame count and label are gone for good.
 * Now a failed write leaves the old document whole. What remains is the gap
 * between the unlink and the rename, two directory updates: a power cut or a
 * failed rename there leaves a whole META.TMP and no META.JSON. It is put
 * back by the retry below, by the next kdp_media_meta() of this capture, or by
 * the boot sweep (storage_meta_tmp_restore); none of them deletes a folder
 * that holds a whole META.TMP. */
static esp_err_t media_meta_write(const char *id, cJSON *meta) {
  char path[160], tmp[160];
  snprintf(path, sizeof path, "%s/%s/META.JSON", CAPTURES_DIR, id);
  snprintf(tmp, sizeof tmp, "%s/%s/META.TMP", CAPTURES_DIR, id);
  char *text = cJSON_PrintUnformatted(meta);
  cJSON_Delete(meta);
  if (text == NULL) return ESP_ERR_NO_MEM;

  FILE *f = fopen(tmp, "wb");
  if (f == NULL) {
    cJSON_free(text);
    return ESP_FAIL;
  }
  const size_t len = strlen(text);
  const size_t wrote = fwrite(text, 1, len, f);
  /* fclose is where FatFs commits the file and where a full card reports. */
  const int closed = fclose(f);
  cJSON_free(text);
  if (wrote != len || closed != 0) {
    unlink(tmp);
    return ESP_FAIL;
  }
  unlink(path); /* FAT rename will not replace */
  if (rename(tmp, path) != 0 && rename(tmp, path) != 0) {
    /* The only copy is META.TMP now. The sweep's own step, at once. */
    char dir[160];
    snprintf(dir, sizeof dir, "%s/%s", CAPTURES_DIR, id);
    if (storage_meta_tmp_restore(dir)) return ESP_OK;
    klog("SD", "META.JSON for %.8s: rename failed (errno %d); the document waits in META.TMP",
         id, errno);
    return ESP_FAIL;
  }
  return ESP_OK;
}

esp_err_t media_pivot_set(const char *id, const double *pivot) {
  if (id == NULL || !kdp_media_id_ok(id)) return ESP_ERR_INVALID_ARG;
  if (pivot != NULL &&
      !(pivot[0] >= 0.0 && pivot[0] <= 1.0 && pivot[1] >= 0.0 && pivot[1] <= 1.0)) {
    return ESP_ERR_INVALID_ARG;
  }
  cJSON *meta = kdp_media_meta(id);
  if (meta == NULL) return ESP_ERR_NOT_FOUND;
  cJSON_DeleteItemFromObject(meta, "pivot");
  if (pivot != NULL) {
    cJSON *p = cJSON_AddObjectToObject(meta, "pivot");
    if (p == NULL) {
      cJSON_Delete(meta);
      return ESP_ERR_NO_MEM;
    }
    /* Three decimals: a thousandth of the frame is under a sensor pixel. */
    cJSON_AddNumberToObject(p, "x", (double)((int)(pivot[0] * 1000.0 + 0.5)) / 1000.0);
    cJSON_AddNumberToObject(p, "y", (double)((int)(pivot[1] * 1000.0 + 0.5)) / 1000.0);
  }
  return media_meta_write(id, meta);
}

esp_err_t media_favorite_set(const char *id, bool fav) {
  if (id == NULL || !kdp_media_id_ok(id)) return ESP_ERR_INVALID_ARG;
  cJSON *meta = kdp_media_meta(id);
  if (meta == NULL) return ESP_ERR_NOT_FOUND;

  cJSON_DeleteItemFromObject(meta, "favorite");
  cJSON_AddBoolToObject(meta, "favorite", fav);
  return media_meta_write(id, meta);
}
