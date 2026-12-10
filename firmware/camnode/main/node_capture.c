// NL_CMD_CAPTURE: fetch one frame inside a budget, fresh for a photograph,
// and hold it for READ.
#include <stdio.h>

#include "camera.h"
#include "cJSON.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "kdp/crc32.h"
#include "node_internal.h"
#include "node_link/node_link.h"
#include "node_photo_rules.h"
#include "node_server.h"

static const char *TAG = "node_capture";

/* A photograph must start ENCODE_SETTLE_US after the last encoding change:
 * one frame period at the slowest photograph size, with margin. The number is
 * NPH_ENCODE_SETTLE_US in node_photo_rules.h. See the freshness gate in
 * node_handle_capture(). */

/*
 * Everything one CAPTURE may spend chasing a fresh frame, including the first
 * fetch.
 *
 * The P4's product path gives a CAPTURE 4000 ms (capture.c,
 * NODE_CAPTURE_TIMEOUT_MS) and its bench default gives 12000 (cam_link.c,
 * CAPTURE_TIMEOUT_MS). Whatever this node spends has to fit the SMALLER of
 * those, with room left for the CRC over the JPEG and the cJSON print - a few
 * hundred milliseconds for 240 KB at -O2. 3000 ms leaves ~1000 ms of the
 * 4000 for that and the wire.
 *
 * Sized as a deadline rather than as a retry count because a retry count does
 * not know what a fetch costs: at esp32-camera's FB_GET_TIMEOUT of 4000 ms,
 * three retries plus the first fetch plus the discard is 20 s.
 */
#define CAPTURE_BUDGET_MS 3000

/* Second bound, for the case where fetches are fast and the sensor simply
 * never produces a frame armed after the command. Unchanged at 3; the
 * deadline above is what makes the worst case finite. */
#define FRESHNESS_RETRIES_MAX 3
/* What a retry needs left in the budget: one frame period (112 ms measured
 * at 1600x1200) with margin. */
#define FRESHNESS_RETRY_MIN_US 150000

/*
 * How much coarser than asked a photograph is taken, in the sensor's quality
 * units (larger is coarser). 0 until a scene's frames grow towards the size
 * that stops arriving; the sizes and steps are in node_photo_rules.h (#274).
 * RAM only: a node that powers up (a body reset cuts the camera rail) starts
 * at 0 again, so the fallback below has to work inside one press.
 */
#define PHOTO_FETCH_SLICE_US 450000 /* four frame periods at 2048x1536 */
static int s_quality_step;

/*
 * One photograph fetch inside the budget, in slices of a few frame periods,
 * not in one wait to the end of the budget (#274). When a slice ends with
 * frames queued and none whole, the scene's frames are too large to arrive,
 * and the answer is to go coarser now and fetch again while the press can
 * still be saved. The caller's freshness gate waits out the frame the quality
 * write lands on.
 *
 * Every photograph fetch goes through here, the freshness retries included.
 * Until 0.4.81 only the first fetch did: a retry waited to the end of the
 * budget in one call. With the finder running every photograph changes size,
 * so its first frame always fails the freshness gate and the retry is the
 * fetch that matters. In a dark scene its frames had no end marker, the retry
 * sat out the budget, and the node answered FRAME_DISCARDED without ever
 * stepping the quality: every press failed the same way until a capture with
 * the finder off moved the step (bench 2026-12-10, 1/4 and 2/4 eight times
 * in a row after a body reset had power-cycled the nodes).
 */
static camera_fb_t *fetch_photo(int64_t budget_end_us, uint32_t *duration_ms,
                                camsensor_timing_t *timing, uint32_t *short_frames) {
  for (;;) {
    int64_t slice_end_us = esp_timer_get_time() + PHOTO_FETCH_SLICE_US;
    if (slice_end_us > budget_end_us) slice_end_us = budget_end_us;
    const uint32_t discards_at = camsensor_fetch_discards();
    camera_fb_t *fb = camsensor_capture_by(slice_end_us, true, duration_ms, timing);
    /*
     * A scan the sensor closed early: SOI, the full header and an EOI, and
     * only the top rows between them. The whole-JPEG check below passes it,
     * because the markers are all there, and it was stored as a photograph
     * (0.4.81 and before). Too few bytes to hold every MCU of its size is the
     * test (node_photo_rules.h); the next frame is taken instead, inside the
     * same budget. Not a size problem, so no quality step.
     */
    if (fb != NULL && !nph_whole_enough((uint32_t)fb->len, (uint32_t)fb->width,
                                        (uint32_t)fb->height)) {
      ESP_LOGW(TAG, "short frame: %u B for %ux%u, a whole one is %lu B at least; taking the next",
               (unsigned)fb->len, (unsigned)fb->width, (unsigned)fb->height,
               (unsigned long)nph_min_whole_bytes((uint32_t)fb->width, (uint32_t)fb->height));
      camsensor_release(fb);
      fb = NULL;
      (*short_frames)++;
      if (esp_timer_get_time() >= budget_end_us) return NULL;
      continue;
    }
    if (fb != NULL || esp_timer_get_time() >= budget_end_us) return fb;
    if (camsensor_fetch_discards() != discards_at) {
      const int step = nph_step_after_cut(s_quality_step);
      if (step != s_quality_step) {
        s_quality_step = step;
        camsensor_set_quality_coarser(s_quality_step);
        ESP_LOGW(TAG, "no whole frame in %d ms: this photograph is %d coarser",
                 (int)(PHOTO_FETCH_SLICE_US / 1000), s_quality_step);
      }
    }
  }
}

void node_handle_capture(uint32_t seq, cJSON *req) {
  if (!camsensor_detected()) {
    node_send_nack(NL_CMD_CAPTURE, seq, "HARDWARE_ERROR", "No sensor detected");
    return;
  }
  /*
   * Everything this CAPTURE may spend, measured from here.
   *
   * From the top of the handler, not from just before the first fetch: the
   * resolution change and its drain are part of what a CAPTURE costs, and
   * leaving them outside the budget is what let one run past the P4's
   * NODE_CAPTURE_TIMEOUT_MS (#205).
   */
  const int64_t budget_end_us = esp_timer_get_time() + (int64_t)CAPTURE_BUDGET_MS * 1000;

  /*
   * The previous held frame goes first, before the resolution changes.
   *
   * With fb_count = 2 a held frame leaves exactly one buffer for the DMA, so
   * the drain inside camsensor_set_resolution() could not return until the
   * in-flight frame finished - a frame period added to every alternation
   * between a preview and a photograph, inside the budget above.
   */
  node_frame_drop();
  /* Nothing is held from here, so a refusal below must not leave STATUS
   * saying jpeg-ready. */
  node_server_set_state(NL_STATE_READY);

  const cJSON *res = cJSON_GetObjectItem(req, "resolution");
  if (cJSON_IsString(res) && camsensor_set_resolution(res->valuestring) != ESP_OK) {
    node_send_nack(NL_CMD_CAPTURE, seq, "INVALID_ARGUMENT", "Unsupported resolution");
    return;
  }
  const cJSON *quality = cJSON_GetObjectItem(req, "quality");
  /* A finder frame, as against a photograph. A request that names no
   * resolution is a photograph. The quality step (#274), the discard and the
   * freshness gate below apply to photographs only. */
  const bool preview = cJSON_IsString(res) && res->valuestring != NULL &&
                       camsensor_is_preview_resolution(res->valuestring);
  if (cJSON_IsNumber(quality) && camsensor_set_quality(quality->valueint) != ESP_OK) {
    node_send_nack(NL_CMD_CAPTURE, seq, "INVALID_ARGUMENT", "Quality not accepted");
    return;
  }
  /* The preview's sensor clock, and the driver's own for anything else: a
   * request that does not name it, and every photograph. A value the sensor
   * refuses leaves the clock where it was, and the frame is still a frame. */
  const cJSON *pll = cJSON_GetObjectItem(req, "pll");
  const bool pll_ok = cJSON_IsNumber(pll) && preview;
  if (camsensor_set_preview_pll(pll_ok ? pll->valueint : 0) != ESP_OK) {
    ESP_LOGW(TAG, "preview pll %d not taken", pll_ok ? pll->valueint : 0);
  }

  node_server_set_state(NL_STATE_EXPOSING);
  /*
   * Photographs get a fresh frame; previews take whatever is queued.
   *
   * The driver keeps capturing, so it can already be holding a frame exposed
   * right after the last release; without this a stored capture is a picture
   * of the moment after the PREVIOUS readout (SYNC_FEASIBILITY.md, "Stale
   * frames"; confirmed on the bench). camsensor_discard_queued only fetches
   * when the driver says a frame is queued, so this costs the readout of one
   * waiting frame and never a whole empty-queue wait. It is paid only on the
   * sizes a capture is stored at: a viewfinder frame a hundred milliseconds
   * old is what a viewfinder shows anyway, and paying a frame period per
   * preview would halve its rate. A request that names no resolution is
   * treated as a photograph.
   */
  const uint32_t discard_ms = preview ? 0 : camsensor_discard_queued();
  uint32_t duration_ms = 0;
  camsensor_timing_t timing;
  /* The sync edge as it stands when this command is acted on: taken before the
   * capture so a pulse for the NEXT shutter, arriving during a slow transfer,
   * cannot be booked against this frame. */
  uint32_t sync_seq;
  int64_t sync_edge_us;
  uint32_t sync_raw;
  node_sync_snapshot(&sync_seq, &sync_edge_us, &sync_raw, NULL);
  const int64_t cmd_us = esp_timer_get_time();
  const uint32_t discards_before = camsensor_fetch_discards();
  uint32_t short_frames = 0; /* closed-early scans thrown away; see fetch_photo() */
  /* A photograph is fetched in slices with the quality fallback (fetch_photo);
   * a preview takes whatever comes inside the budget. */
  camera_fb_t *fb = preview ? camsensor_capture_by(budget_end_us, false, &duration_ms, &timing)
                            : fetch_photo(budget_end_us, &duration_ms, &timing, &short_frames);
  /* Whether the sensor gave a whole frame at all. The fetches below only run
   * on one, so this is the last place the answer can change to yes. */
  const bool had_frame = fb != NULL;
  /*
   * A preview that comes back photograph-sized is the frame the sensor was
   * exposing when the mode changed: camsensor_set_resolution drains the
   * queue, but the buffer the DMA was filling at that moment lands after the
   * drain, at the old size. The P4 refused it by size and blinked the pane.
   * Take the next one instead, once - it is the first frame at the new size.
   */
  if (preview && fb != NULL && fb->len > NL_PREVIEW_MAX_BYTES) {
    ESP_LOGI(TAG, "preview frame is %u B, the photograph's size; taking the next", (unsigned)fb->len);
    camsensor_release(fb);
    fb = camsensor_capture_by(budget_end_us, false, &duration_ms, &timing);
  }
  /*
   * A photograph must be armed AFTER the command that asked for it, and encoded
   * wholly under the settings that were just applied. One predicate, two
   * reasons, because the remedy for both is the same: release the frame and
   * take the next one.
   *
   * The encoding half: the sensor encodes while it free-runs, so the frame in
   * flight when NL_CMD_SENSOR rewrote quality has its bottom quantised under
   * the wrong tables (bench CAP_000611/612: valid EOI, matching CRC, bottom
   * 15% noise). discard_queued above cannot help - it drains what is FINISHED,
   * and the damaged frame finishes after the drain.
   *
   * The freshness half, added after the 0.4.37 sync baseline measured it: with
   * the live viewfinder running, 0 of 397 frames started before their own
   * shutter's sync edge; with the finder idle, 385 of 393 did. The sensor
   * streams unconditionally either way, so what differs is whether the P4's
   * preview pump has drained the one-deep frame queue by shutter time. When it
   * has not, discard_queued() drops the finished frame and the next one to
   * complete was ALREADY IN FLIGHT when the discard ran - armed before the
   * command, and by up to a frame period. One discard is one frame short of a
   * guarantee, and the missing drain was being supplied, incidentally, by
   * whether a UI happened to be asking for previews. That is not a property to
   * rest a photograph on, so the requirement moves here where it can be stated:
   * the frame must have been armed after cmd_us.
   *
   * Cost is paid only when it is owed. Finder live: the queue was already empty,
   * the first frame is fresh, no retry. Finder idle: one extra frame period
   * (~112 ms), which is what it costs to photograph the moment asked for
   * instead of the one before it. Bounded at 3 and by the budget, so a sensor
   * that never produces a fresh frame gets a labelled stale photograph
   * rather than a blocked node. Previews
   * still skip the whole thing on purpose - a preview frame a hundred
   * milliseconds old is what a viewfinder shows anyway.
   */
  bool frame_fresh = true;
  uint32_t freshness_retries = 0;
  if (!preview) {
    /*
     * One full frame period after the encoding change, not merely after it.
     *
     * "Armed after the write" was the gate, and it let through the frame
     * whose DMA armed in the same frame period as the resolution and quality
     * writes: the sensor latches a mode at a frame boundary, and the frame
     * that starts at the first boundary after the writes is produced under
     * settings that are only partly in. Bench KD4-D121BC, 2026-12-01,
     * CAP_001647 with the finder at 320x240 between 1600x1200 captures: the
     * two frames armed 40 ms after the command came back a third the size,
     * the scan ended early under a correct header, half the picture blank
     * and the colours shifted; the two armed 250 ms after were whole.
     * Whether a capture lands on the near or the far side of the boundary
     * is the sensor's frame phase, so it was a coin toss per camera (3 of
     * 8, 2 of 4, 1 of 4, then 0 of 20 while nothing changed size).
     *
     * ENCODE_SETTLE_US is one period at the slowest photograph size this
     * node is asked for, with margin: 112 ms measured at 1600x1200, so a
     * frame that starts 130 ms or more after the change had a whole frame
     * boundary pass between the writes and its own start. Paid only when
     * the capture changed size or quality (every capture with the finder
     * running, none without it), and at most one extra frame period.
     */
    /* A loop lock or release lands on the next frame the same way (#263).
     * Asked again after every fetch: a quality step taken inside fetch_photo()
     * is an encoding change, and the frame it landed on is not a photograph. */
    int64_t must_start_after = nph_must_start_after(cmd_us, camsensor_encoding_changed_us(),
                                                    camsensor_loop_changed_us());
    /*
     * Bounded by the CLOCK, not only by a retry count.
     *
     * This was `retry < 3` against esp32-camera's FB_GET_TIMEOUT of 4000 ms
     * per fb_get, so the worst case was the first fetch plus three retries
     * plus the discard: five fb_gets, 20 s. The P4's product path allows
     * NODE_CAPTURE_TIMEOUT_MS 4000 (capture.c) and its default allows
     * CAPTURE_TIMEOUT_MS 12000 (cam_link.c). The node could therefore spend
     * 20 s on a capture the P4 abandoned at 4, and go on holding the frame -
     * which is the state that made a camera read offline on the NEXT capture.
     *
     * A retry count cannot bound this because it does not know what a fetch
     * costs. A deadline can - and it has to be one deadline for the whole
     * handler, not one for this loop. It was the latter until #205: the first
     * fetch and the mode-change drain both sat outside it and both could block
     * for the driver's 4000 ms, so the worst case was two to three times the
     * figure this comment claimed. budget_end_us is taken at the top of
     * node_handle_capture() and every fetch is bounded by it.
     *
     * The P4's 4000 ms has to cover that plus the CRC over the JPEG and the
     * cJSON print, so 3000 leaves ~1000 ms of the product path's budget for
     * the reply and the wire. The retry cap stays as a second bound for the
     * case where fetches are fast and the sensor simply never produces a fresh
     * frame.
     *
     * Do not raise the P4 side to make room here: the audit that found this
     * requires a node-side p99 before that number moves.
     */
    while (fb != NULL && timing.frame_start_us <= must_start_after) {
      if (freshness_retries >= FRESHNESS_RETRIES_MAX) break;
      /* Released only while the budget still holds a frame period. With
       * less, the next fetch times out, and a whole photograph was thrown
       * away to answer HARDWARE_ERROR on a healthy sensor. Kept, it goes out
       * labelled frameFresh:false, which is what the note below promises. */
      if (budget_end_us - esp_timer_get_time() < FRESHNESS_RETRY_MIN_US) break;
      camsensor_release(fb);
      fb = fetch_photo(budget_end_us, &duration_ms, &timing, &short_frames);
      freshness_retries++;
      must_start_after = nph_must_start_after(cmd_us, camsensor_encoding_changed_us(),
                                              camsensor_loop_changed_us());
    }
    /*
     * Whether the guarantee actually held, SAID OUT LOUD.
     *
     * The loop used to fall out after three attempts and the reply was
     * ok:true either way, with nothing set - so a photograph armed before its
     * own shutter was indistinguishable from a good one, on the wire and on
     * the card. It is still ok:true, deliberately: the frame is a real
     * photograph and throwing it away would lose the moment outright. It is
     * now labelled.
     */
    frame_fresh = fb != NULL && timing.frame_start_us > must_start_after;
    if (!frame_fresh && fb != NULL) {
      ESP_LOGW(TAG,
               "frame not fresh: DMA armed %lld us before the command, after %lu retries",
               (long long)(must_start_after - timing.frame_start_us),
               (unsigned long)freshness_retries);
    }
  }
  if (fb == NULL) {
    /*
     * Frames were there and the driver kept every one: none had its end
     * marker inside the budget (#274). That is what a JPEG too large to
     * arrive whole looks like. The sensor is healthy, so the node stays
     * READY, says so inside the body's timeout, and takes the next
     * photograph coarser.
     */
    if (!preview && camsensor_fetch_discards() != discards_before) {
      ESP_LOGW(TAG, "no whole frame in the budget, %d coarser", s_quality_step);
      node_server_set_state(NL_STATE_READY);
      node_send_nack(NL_CMD_CAPTURE, seq, "FRAME_DISCARDED", "No whole frame from the sensor");
      return;
    }
    /* Only closed-early scans in the whole budget: the lens is lost for this
     * press and says why; the sensor works, so the node stays READY. */
    if (!preview && short_frames > 0) {
      ESP_LOGW(TAG, "only short frames in the budget (%lu)", (unsigned long)short_frames);
      node_server_set_state(NL_STATE_READY);
      node_send_nack(NL_CMD_CAPTURE, seq, "FRAME_SHORT", "Only part of a frame from the sensor");
      return;
    }
    /* ERROR is for a sensor that gave nothing in the whole budget. One that
     * gave a frame and then no fresher one in time is working. */
    node_server_set_state(had_frame ? NL_STATE_READY : NL_STATE_ERROR);
    node_send_nack(NL_CMD_CAPTURE, seq, "HARDWARE_ERROR", "Capture failed");
    return;
  }
  /*
   * The frame is a whole JPEG, checked HERE, before the CRC is taken over it.
   *
   * Nothing on this node validated what the driver returned - no format
   * check, no SOI, no EOI, no length sanity - and the CRC below is computed
   * over whatever it was, so a partially encoded frame reached the P4 with a
   * matching checksum: "verified" truncation. The P4 checks SOI (capture.c)
   * and nothing checked EOI, which is the marker a truncated encode loses.
   *
   * NACKed rather than sent: the P4 retries a whole capture, and a frame that
   * is not a JPEG cannot be repaired downstream.
   */
  const char *bad = NULL;
  if (!camsensor_jpeg_valid(fb, &bad)) {
    ESP_LOGE(TAG, "capture rejected: %s (%u B)", bad != NULL ? bad : "invalid",
             (unsigned)fb->len);
    camsensor_release(fb);
    node_server_set_state(camsensor_detected() ? NL_STATE_READY : NL_STATE_ERROR);
    node_send_nack(NL_CMD_CAPTURE, seq, "JPEG_INVALID", bad != NULL ? bad : "not a whole JPEG");
    return;
  }
  /*
   * Keep the photograph inside the buffer before it gets out (#274).
   *
   * A frame that does not arrive whole cannot be mended when it happens, so
   * the size of each photograph steers the next. Over PHOTO_BYTES_HIGH the
   * quality goes two steps coarser; under PHOTO_BYTES_LOW, with a step in
   * hand, it comes one step back. The band between is the hysteresis. The
   * reply's sensor block goes on naming the quality asked for (camera.c says
   * why); the step itself is only in this node's log.
   */
  if (!preview) {
    const int step = nph_step_after_photo(s_quality_step, (uint32_t)fb->len);
    if (step != s_quality_step) {
      if (step > s_quality_step) {
        ESP_LOGW(TAG, "photograph %u B: the next is %d coarser", (unsigned)fb->len, step);
      }
      s_quality_step = step;
      camsensor_set_quality_coarser(s_quality_step);
    }
  }
  const uint32_t frame_id = node_frame_hold(fb);
  node_server_set_state(NL_STATE_JPEG_READY);

  // JPEG integrity: the node's checksum is the reference the P4 verifies
  // the transfer and the stored file against.
  char crc_hex[12];
  snprintf(crc_hex, sizeof crc_hex, "%08lx", (unsigned long)kdp_crc32(fb->buf, fb->len));
  node_frame_describe(seq, crc_hex, frame_fresh);

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddNumberToObject(json, "frameId", frame_id);
  cJSON_AddNumberToObject(json, "size", (double)fb->len);
  cJSON_AddNumberToObject(json, "durationMs", duration_ms);
  /* What the discard-fetch above cost. Non-zero means a stale frame WAS
   * waiting and was thrown away; zero means the queue was empty (or this was
   * a preview, which does not discard). Either way durationMs is the returned
   * frame's own cost. */
  cJSON_AddNumberToObject(json, "discardMs", discard_ms);
  /* The freshness verdict and what it cost. `frameFresh` false means this
   * frame's DMA began before the command that asked for it and the bounded
   * retry above could not get a later one - a photograph of the instant
   * before the shutter, labelled rather than hidden. Always true for a
   * preview, which does not ask for freshness. */
  cJSON_AddBoolToObject(json, "frameFresh", frame_fresh);
  cJSON_AddNumberToObject(json, "freshnessRetries", (double)freshness_retries);
  /* Closed-early scans thrown away before this frame (0.4.82). */
  cJSON_AddNumberToObject(json, "shortFrames", (double)short_frames);
  /* Stale-frame diagnostics. All microseconds in THIS node's esp_timer domain,
   * which shares no epoch with the P4 or with any other node - only
   * differences within one node are meaningful. See camsensor_timing_t.
   *
   * `frameStartUs` is the driver's DMA-arm timestamp for the returned frame.
   * It is NOT exposure time and must never be reported as one. */
  cJSON_AddNumberToObject(json, "cmdUs", (double)cmd_us);
  cJSON_AddNumberToObject(json, "fbGetStartUs", (double)timing.fb_get_start_us);
  cJSON_AddNumberToObject(json, "fbGetEndUs", (double)timing.fb_get_end_us);
  cJSON_AddNumberToObject(json, "fbGetUs", (double)timing.fb_get_us);
  cJSON_AddNumberToObject(json, "frameStartUs", (double)timing.frame_start_us);
  /* frame_start - cmd: negative means the frame's DMA began BEFORE this
   * command arrived, which is the stale-frame signature stated directly
   * rather than left for a reader to subtract. */
  cJSON_AddNumberToObject(json, "frameAgeUs", (double)(cmd_us - timing.frame_start_us));
  /*
   * The common edge, and this frame against it (#165). syncSeq is the number
   * of rising edges this node has seen since boot - the generation the P4
   * attributes this reply to. syncEdgeUs is the last one, node esp_timer, null
   * until the first edge ever arrives (a node with no sync wire says null for
   * ever, never 0). syncToCmdUs = cmd - edge: how long after the pulse this
   * command was acted on. syncToFrameUs = frameStart - edge: where this
   * frame's DMA arm sits relative to the pulse - NEGATIVE means the frame was
   * already in flight when the pulse came, which with a free-running sensor
   * is the expected case, and the P4 marks such a frame stale for timing.
   * None of these is exposure time.
   */
  cJSON_AddNumberToObject(json, "syncSeq", (double)sync_seq);
  cJSON_AddNumberToObject(json, "syncRawEdges", (double)sync_raw);
  if (sync_seq > 0) {
    cJSON_AddNumberToObject(json, "syncEdgeUs", (double)sync_edge_us);
    cJSON_AddNumberToObject(json, "syncToCmdUs", (double)(cmd_us - sync_edge_us));
    cJSON_AddNumberToObject(json, "syncToFrameUs", (double)(timing.frame_start_us - sync_edge_us));
  } else {
    cJSON_AddNullToObject(json, "syncEdgeUs");
    cJSON_AddNullToObject(json, "syncToCmdUs");
    cJSON_AddNullToObject(json, "syncToFrameUs");
  }
  cJSON_AddStringToObject(json, "crc32", crc_hex);
  cJSON_AddNumberToObject(json, "heapKB", node_heap_kb());
  cJSON_AddNumberToObject(json, "psramKB", node_psram_kb());
  node_send_json(NL_CMD_CAPTURE, seq, json);
}
