/* GET_CAMERA_INFO, CAMERA_STATUS, CAMERA_LINK_STATS(_RESET),
 * CAMERA_CAPTURE with EVT_CAPTURE, and SET_LINK_BAUD. */
#include <string.h>

#include "kdp_server_internal.h"

#include "cam_link.h"
#include "capture.h"
#include "config_store.h"
#include "fw_update.h"
#include "maint.h"
#include "esp_heap_caps.h"
#include "kdp/packet.h"
#include "klog.h"
#include "node_link/node_link.h"
#include "power.h"
#include "pure.h"
#include "viewfinder.h"

static const char *kdp_camera_state(const camlink_info_t *info) {
  if (!info->online) return "offline";
  /* A node that answers with no sensor cannot take a photograph, whatever
   * state word it sends: a node up to 0.4.2x said "ready" after a probe
   * failure (#157, `Camera probe failed 0x106` after a console reset), and
   * this reply passed it on, so Studio counted a lens that could not shoot.
   * Newer nodes say "error" themselves; the body does not depend on it. */
  if (!info->sensor_detected) return "error";
  if (strcmp(info->state, NL_STATE_ERROR) == 0) return "error";
  if (strcmp(info->state, NL_STATE_EXPOSING) == 0) return "capturing";
  if (strcmp(info->state, NL_STATE_JPEG_READY) == 0 ||
      strcmp(info->state, NL_STATE_TRANSFERRING) == 0) {
    return "busy";
  }
  return "ready";
}

static cJSON *build_camera_info(int index) {
  static const char *ids[] = {"cam1", "cam2", "cam3", "cam4"};
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "id", ids[index]);

  /*
   * Every channel answers for itself.
   *
   * This was `if (index == 0)`, with cam2-4 hardcoded offline behind the
   * comment "CAM2-4 links land in milestone 2; reported offline, never
   * faked". The faking is exactly what it was doing by the time anyone wired
   * a second camera: camlink_init() brings up all four UARTs on their real
   * pins, the sweep hellos each one, capture.c runs four workers and the
   * viewfinder pumps four channels - so a wired CAM2 could take a photograph
   * that this reply insisted was impossible, and every reader (Studio, the
   * ROLL screen, the SHOOT bar's n/4 LIVE, the conformance suite) believed
   * the reply. Same defect as GET_MODES' hardcoded availability (D21), found
   * the same way: a constant that outlived the reason for it.
   *
   * An unwired channel still reports offline - that is now measured by the
   * sweep getting no answer, not asserted by a branch.
   */
  {
    camlink_info_t info;
    camlink_get_info_ch(index, &info);
    camlink_stats_t stats;
    camlink_get_stats_ch(index, &stats);
    cJSON_AddBoolToObject(json, "online", info.online);
    if (info.online && info.sensor_detected) {
      cJSON_AddStringToObject(json, "sensor", info.sensor);
    } else {
      cJSON_AddNullToObject(json, "sensor");
    }
    cJSON_AddBoolToObject(json, "sensorDetected", info.online && info.sensor_detected);
    cJSON_AddStringToObject(json, "firmware", info.firmware);
    cJSON_AddStringToObject(json, "state", kdp_camera_state(&info));
    cJSON_AddNumberToObject(json, "latencyMs", info.latency_ms);
    cJSON_AddNumberToObject(json, "uartErrors", stats.crc_errors + stats.timeouts);
    // Node identity for the bench (passthrough fields, benchDiagnostics).
    if (info.online) {
      cJSON *node = cJSON_AddObjectToObject(json, "node");
      cJSON_AddStringToObject(node, "session", info.session);
      cJSON_AddStringToObject(node, "resetReason", info.reset_reason);
      if (info.chip_revision >= 0) cJSON_AddNumberToObject(node, "chipRevision", info.chip_revision);
      if (info.heap_kb >= 0) cJSON_AddNumberToObject(node, "heapKB", info.heap_kb);
      if (info.psram_kb >= 0) cJSON_AddNumberToObject(node, "psramKB", info.psram_kb);
      if (info.stack_free_b >= 0) cJSON_AddNumberToObject(node, "stackFreeB", info.stack_free_b);
      if (info.sensor_pid[0] != '\0') cJSON_AddStringToObject(node, "sensorPid", info.sensor_pid);
      cJSON_AddBoolToObject(node, "autofocus", info.autofocus);
      cJSON_AddNumberToObject(node, "baud", (double)camlink_baud_ch(index));
    }
  }
  /*
   * What the viewfinder made of this camera, including the frames it threw
   * away.
   *
   * Here rather than in CAMERA_LINK_STATS, where viewfinderFpsX10 already sits
   * and where these arguably belong by kind - a preview frame is a capture, a
   * chunked read and a release over one UART, so a dropped one is a link
   * measurement. The deciding fact is reach: that handler NACKs CAMERA_OFFLINE
   * for anything but cam1, because camlink's stats are still one global set
   * from Milestone 1B, so a per-camera drop counter put there would answer for
   * one camera out of four and hide exactly the "which pane is dropping"
   * question it exists to answer. build_camera_info() is per camera for all
   * four and GET_CAMERA_INFO returns the whole set in one request, which is the
   * shape a bench actually asks in.
   *
   * Outside the index == 0 branch on purpose: the pumps run on all four
   * channels whatever the link driver reports, so cam2-4 have real counters
   * here rather than the faked zeroes that branch has to emit for fields it
   * cannot know.
   */
  {
    vf_status_t vf;
    viewfinder_status(index, &vf);
    cJSON *v = cJSON_AddObjectToObject(json, "viewfinder");
    cJSON_AddNumberToObject(v, "frames", vf.frames);
    cJSON_AddNumberToObject(v, "fpsX10", vf.fps_x10);
    cJSON *drops = cJSON_AddObjectToObject(v, "drops");
    for (int r = 0; r < VF_DROP_REASONS; r++) {
      /* Keyed by vf_drop_str(), the same word the klog line uses, so a line in
       * the ring and a field on the wire cannot drift apart. */
      cJSON_AddNumberToObject(drops, vf_drop_str((vf_drop_t)r), vf.drops[r]);
    }
  }
  /* Present only on a lens with a focus drive (#319): absent means this
   * camera has no focus to report, as the contract's CameraStatus says. */
  {
    cJSON *focus = kdp_focus_object(index);
    if (focus != NULL) cJSON_AddItemToObject(json, "focus", focus);
  }
  cJSON_AddNullToObject(json, "lastCapture"); /* no synchronized captures yet */
  return json;
}

void kdp_handle_camera_info(uint32_t seq) {
  cJSON *json = cJSON_CreateObject();
  cJSON *cameras = cJSON_AddArrayToObject(json, "cameras");
  for (int i = 0; i < 4; i++) cJSON_AddItemToArray(cameras, build_camera_info(i));
  kdp_send_json(KDP_CMD_GET_CAMERA_INFO, seq, json);
}

int kdp_cam_index_from_request(cJSON *req) {
  const cJSON *cam = cJSON_GetObjectItem(req, "cam");
  if (!cJSON_IsString(cam)) return -1;
  static const char *ids[] = {"cam1", "cam2", "cam3", "cam4"};
  for (int i = 0; i < 4; i++) {
    if (strcmp(cam->valuestring, ids[i]) == 0) return i;
  }
  return -1;
}

void kdp_handle_camera_status(uint32_t seq, cJSON *req) {
  int index = kdp_cam_index_from_request(req);
  if (index < 0) {
    kdp_send_nack(KDP_CMD_CAMERA_STATUS, seq, "INVALID_ARGUMENT", "cam must be cam1..cam4");
    return;
  }
  kdp_send_json(KDP_CMD_CAMERA_STATUS, seq, build_camera_info(index));
}

/*
 * CAMERA_PREVIEW: one 320x240 JPEG from one lens, as a binary reply.
 *
 * A host's live view is this command in a loop. The frame comes straight off
 * the node at the finder's own size and quality; the body decodes nothing.
 * It does not take the capture lock: a press on the shutter while a host is
 * looking must make a photograph. viewfinder_grab() parks the finder for one
 * frame and a capture waits that frame out. During a capture, a bench run or
 * an update this answers BUSY and the host asks again.
 *
 * 12 KiB: a finder frame measures about 10 KB and one KDP frame carries
 * 16 KiB with its header. viewfinder_grab() asks coarser when a frame is
 * larger.
 *
 * It counts as activity. A person turned live view on, and a dark lens bank
 * has no picture to send: the request wakes the bank and the host's next
 * try, 1 to 2 s later, gets a frame.
 */
#define PREVIEW_MAX 12288u
_Static_assert(PREVIEW_MAX <= KDP_MAX_PAYLOAD, "a preview frame is one KDP frame");

void kdp_handle_camera_preview(uint32_t seq, cJSON *req) {
  /* CAM2 when the host names no lens: it is the finder's and the meter's. */
  int index = 1;
  if (cJSON_GetObjectItem(req, "cam") != NULL) {
    index = kdp_cam_index_from_request(req);
    if (index < 0) {
      kdp_send_nack(KDP_CMD_CAMERA_PREVIEW, seq, "INVALID_ARGUMENT", "cam must be cam1..cam4");
      return;
    }
  }
  power_state_t p;
  power_get(&p);
  power_activity();
  if (!p.cam_bank_on) {
    kdp_send_nack(KDP_CMD_CAMERA_PREVIEW, seq, "CAM_OFFLINE", "The lenses are waking");
    return;
  }
  static uint8_t *buf;
  if (buf == NULL) {
    buf = heap_caps_aligned_alloc(64, PREVIEW_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf == NULL) {
      kdp_send_nack(KDP_CMD_CAMERA_PREVIEW, seq, "OUT_OF_MEMORY", "No memory for a preview frame");
      return;
    }
  }
  size_t len = 0;
  const esp_err_t err =
      capture_busy() ? ESP_ERR_INVALID_STATE : viewfinder_grab(index, buf, PREVIEW_MAX, &len);
  if (err == ESP_ERR_INVALID_STATE) {
    kdp_send_nack(KDP_CMD_CAMERA_PREVIEW, seq, "BUSY", "A capture is active");
    return;
  }
  if (err == ESP_ERR_TIMEOUT) {
    kdp_send_nack(KDP_CMD_CAMERA_PREVIEW, seq, "CAM_OFFLINE", "The lens did not answer");
    return;
  }
  if (err != ESP_OK) {
    kdp_send_nack(KDP_CMD_CAMERA_PREVIEW, seq, "HARDWARE_ERROR",
                  err == ESP_ERR_INVALID_SIZE ? "The preview frame is too large"
                                              : "The preview frame did not arrive whole");
    return;
  }
  kdp_send_raw(KDP_CMD_CAMERA_PREVIEW, KDP_FLAG_RESPONSE | KDP_FLAG_BINARY, seq, buf, len);
}

void kdp_handle_link_stats(uint32_t seq, cJSON *req) {
  int index = kdp_cam_index_from_request(req);
  if (index < 0) {
    kdp_send_nack(KDP_CMD_CAMERA_LINK_STATS, seq, "INVALID_ARGUMENT", "cam must be cam1..cam4");
    return;
  }
  camlink_info_t info;
  camlink_get_info_ch(index, &info);
  camlink_stats_t stats;
  camlink_get_stats_ch(index, &stats);

  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "cam", kdp_cam_id_str(index));
  /* The channel's own rate, not the default as a constant: the constant
   * hid a body at 3 Mbaud talking to a rebooted node at 921600 for a whole
   * bench day. */
  cJSON_AddNumberToObject(json, "baud", (double)camlink_baud_ch(index));
  cJSON_AddBoolToObject(json, "connected", info.online);
  cJSON_AddNumberToObject(json, "rxFrames", stats.rx_frames);
  cJSON_AddNumberToObject(json, "txFrames", stats.tx_frames);
  cJSON_AddNumberToObject(json, "rxBytes", stats.rx_bytes);
  cJSON_AddNumberToObject(json, "txBytes", stats.tx_bytes);
  cJSON_AddNumberToObject(json, "crcErrors", stats.crc_errors);
  cJSON_AddNumberToObject(json, "decoderResyncs", stats.resyncs);
  cJSON_AddNumberToObject(json, "timeouts", stats.timeouts);
  cJSON_AddNumberToObject(json, "retries", stats.retries);
  cJSON_AddNumberToObject(json, "duplicateFrames", stats.duplicates);
  cJSON_AddNumberToObject(json, "lastSequence", stats.last_sequence);
  cJSON_AddNumberToObject(json, "latencyMaxMs", stats.latency_max_ms);
  if (info.reset_reason[0] != '\0') {
    cJSON_AddStringToObject(json, "lastNodeBootReason", info.reset_reason);
  } else {
    cJSON_AddNullToObject(json, "lastNodeBootReason");
  }
  if (stats.last_error[0] != '\0') cJSON_AddStringToObject(json, "lastError", stats.last_error);
  else cJSON_AddNullToObject(json, "lastError");
  /* The viewfinder's own rate on this channel, tenths of a frame per second.
   * Every preview frame is a capture, a chunked read and a release over this
   * UART, so the finder's frame rate IS a link measurement and belongs here
   * rather than in a UI-only counter nothing outside the device can read. */
  cJSON_AddNumberToObject(json, "viewfinderFpsX10", viewfinder_fps_x10(index));
  kdp_send_json(KDP_CMD_CAMERA_LINK_STATS, seq, json);
}

void kdp_handle_link_stats_reset(uint32_t seq, cJSON *req) {
  int index = kdp_cam_index_from_request(req);
  if (index < 0) {
    kdp_send_nack(KDP_CMD_CAMERA_LINK_STATS_RESET, seq, "INVALID_ARGUMENT", "cam must be cam1..cam4");
    return;
  }
  camlink_reset_stats_ch(index);
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  kdp_send_json(KDP_CMD_CAMERA_LINK_STATS_RESET, seq, json);
}

/**
 * Take the picture the product exists to take.
 *
 * This blocks the dispatcher for as long as the slowest link needs, the same
 * way CAMERA_TEST does, because there is nothing useful to answer in the
 * meantime and an async job would mean a second protocol for the one command
 * every host issues.
 *
 * A capture the shutter started is already running when this arrives; saying
 * BUSY is right, because the alternative is two photographs of a moment
 * someone asked to photograph once.
 */
void kdp_handle_camera_capture(uint32_t seq, cJSON *req) {
  /* CAMERA_CAPTURE carries an action. `timing-test` asks for the three skews
   * in one synchronized capture, and this body cannot measure any of them:
   * the nodes expose when their command arrives rather than on the trigger
   * edge, and their rolling shutters free-run. Taking a photograph and
   * returning made-up microseconds would be far worse than saying no - the
   * numbers would be filed as evidence. `vsyncTelemetry: false` says the same
   * thing in GET_CAPABILITIES; this is what happens if a client asks anyway. */
  const cJSON *action = cJSON_GetObjectItem(req, "action");
  if (cJSON_IsString(action) && action->valuestring != NULL &&
      strcmp(action->valuestring, "timing-test") == 0) {
    kdp_send_nack(KDP_CMD_CAMERA_CAPTURE, seq, "UNSUPPORTED_COMMAND",
              "No exposure timing on this body: nodes fire on command arrival, not the "
              "trigger edge, and the shutters free-run");
    return;
  }

  capture_report_t r;
  const esp_err_t err = capture_fire("host", &r);
  if (err == ESP_ERR_INVALID_STATE) {
    /* capture_fire() refuses for an update too (capture.c). Say which: a host
     * told "a capture is already running" for ten minutes after an abandoned
     * update went looking for a capture (KD4-D121BC, 2026-12-11). The words are
     * the glass's own (DEVICE_COPY.md). */
    kdp_send_nack(KDP_CMD_CAMERA_CAPTURE, seq, "BUSY",
                  power_heat_resting()                 ? "The lenses are cooling. Wait."
                  : fw_update_busy() || maint_active() ? "Updating. Keep the camera on."
                                                     : "A capture is already running");
    return;
  }
  if (!r.ok) {
    kdp_send_nack(KDP_CMD_CAMERA_CAPTURE, seq, r.err_code, r.err_msg);
    return;
  }

  cJSON *json = cJSON_CreateObject();
  /* `ok` first, because that is the whole reply as far as the established
   * contract is concerned; everything after it is additive. Unlike the
   * reference mock this answers when the frames are on the card rather than
   * when the capture starts - a host-triggered shot that acks before it is
   * stored has told the host something it does not yet know. EVT_CAPTURE
   * still fires, for the hosts that only listen. */
  cJSON_AddBoolToObject(json, "ok", true);
  capture_meta_json(&r, json);
  cJSON_AddStringToObject(json, "dir", r.dir);
  cJSON_AddNumberToObject(json, "bytes", r.bytes);
  cJSON_AddNumberToObject(json, "totalMs", r.total_ms);
  cJSON_AddNumberToObject(json, "camerasOnline", r.online);
  /* Gate F: the shutter's view of the rest of the body. Additive, reply-only;
   * META.JSON does not carry it. */
  cJSON *bench = cJSON_CreateObject();
  cJSON_AddNumberToObject(bench, "sdWaitMs", r.sd_wait_ms);
  cJSON_AddNumberToObject(bench, "probeWaitMs", r.probe_wait_ms);
  cJSON_AddStringToObject(bench, "radioState", r.radio_state);
  cJSON_AddStringToObject(bench, "radioDetail", r.radio_detail);
  cJSON_AddBoolToObject(bench, "uploadActive", r.upload_active);
  cJSON_AddNumberToObject(bench, "uploadPending", r.upload_pending);
  cJSON_AddNumberToObject(bench, "internalFreeKB", r.internal_free_kb);
  cJSON_AddNumberToObject(bench, "largestDmaKB", r.largest_dma_kb);
  cJSON_AddNumberToObject(bench, "lockYields", r.lock_yields);
  cJSON_AddNumberToObject(bench, "lockTimeouts", r.lock_timeouts);
  cJSON_AddNumberToObject(bench, "workerStackMin", r.worker_stack_min);
  cJSON *retries = cJSON_CreateArray();
  cJSON *crc_ok = cJSON_CreateArray();
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    if (!r.cam[i].attempted) continue;
    cJSON_AddItemToArray(retries, cJSON_CreateNumber(r.cam[i].chunk_retries));
    cJSON_AddItemToArray(crc_ok, cJSON_CreateBool(r.cam[i].crc_match));
  }
  cJSON_AddItemToObject(bench, "chunkRetries", retries);
  cJSON_AddItemToObject(bench, "crcMatch", crc_ok);
  /* What the press did about focus (#319): absent on a bank with no focus
   * drive. Positions are the contract's 0..255, null for a lens not driven. */
  if (r.focus.ran) {
    cJSON *focus = cJSON_AddObjectToObject(bench, "focus");
    cJSON_AddNumberToObject(focus, "ms", r.focus.ms);
    cJSON_AddNumberToObject(focus, "searched", __builtin_popcount(r.focus.searched));
    cJSON_AddNumberToObject(focus, "found", __builtin_popcount(r.focus.focused));
    cJSON *at = cJSON_AddArrayToObject(focus, "position");
    for (int i = 0; i < LENSFOCUS_CAMS; i++) {
      cJSON_AddItemToArray(at, r.focus.position[i] >= 0 ? cJSON_CreateNumber(r.focus.position[i])
                                                        : cJSON_CreateNull());
    }
  }
  cJSON_AddItemToObject(json, "bench", bench);
  kdp_send_json(KDP_CMD_CAMERA_CAPTURE, seq, json);
}

/** EVT_CAPTURE, so a host attached while someone pressed the shutter learns
 * about the picture without polling MEDIA_LIST for one. */
void kdp_on_capture_done(const capture_report_t *r) {
  if (r == NULL || !r->ok) return;
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "id", r->id);
  cJSON_AddStringToObject(json, "kind", r->mode);
  /* Beyond CaptureEvent and additive: a host that only knows the two
   * contract fields ignores these, and one that reads them can show a
   * partial capture as partial instead of discovering it on download. */
  cJSON_AddStringToObject(json, "captureUuid", r->uuid);
  cJSON_AddStringToObject(json, "status", r->status);
  cJSON_AddNumberToObject(json, "frameCount", r->stored);
  cJSON_AddStringToObject(json, "triggeredBy", r->source);
  kdp_send_event(KDP_EVT_CAPTURE, json);
}

/*
 * SET_LINK_BAUD - move the camera link to a different speed.
 *
 * The measured cost of a shutter is the largest JPEG divided by the line rate
 * (#218). This is the lever on that, and the only one that does not trade
 * picture quality for time.
 *
 *   -> {baud, cam?}   cam omitted means all four
 *   <- {baud, cams: [{cam, ok, baud, error?}]}
 *
 * Every channel is reported, including the ones that stayed where they were,
 * because a link where two nodes are at different rates is the state worth
 * seeing immediately rather than discovering during a capture.
 *
 * Under capture_lock(): switching a channel mid-transfer loses the frame, and
 * both ends treat a switch as provisional with a revert on a timer, so this
 * must not overlap a shutter.
 */
void kdp_handle_set_link_baud(uint32_t seq, cJSON *req) {
  const cJSON *baud_node = cJSON_GetObjectItem(req, "baud");
  if (!cJSON_IsNumber(baud_node)) {
    kdp_send_nack(KDP_CMD_SET_LINK_BAUD, seq, "INVALID_ARGUMENT", "baud must be a number");
    return;
  }
  const uint32_t baud = (uint32_t)pure_num_i64(baud_node->valuedouble, 0, UINT32_MAX);

  int only = -1;
  if (cJSON_GetObjectItem(req, "cam") != NULL) {
    only = kdp_cam_index_from_request(req);
    if (only < 0) {
      kdp_send_nack(KDP_CMD_SET_LINK_BAUD, seq, "INVALID_ARGUMENT", "cam must be cam1..cam4");
      return;
    }
  }

  if (!capture_lock(2000)) {
    kdp_send_nack(KDP_CMD_SET_LINK_BAUD, seq, "BUSY", "A capture is running");
    return;
  }
  /*
   * And the finder, which talks to the same four channels and is not a
   * capture.
   *
   * capture_lock() excludes a shutter; it does not stop the preview pumps.
   * A pump that sent a request at the old rate while the node had already
   * switched would time out, fail the HELLO behind it, and trigger a revert
   * that nothing was wrong with. viewfinder_hold() also waits for a pump
   * already in flight, which is the half that matters.
   */
  (void)viewfinder_hold(VF_HOLD_MS);

  cJSON *json = cJSON_CreateObject();
  cJSON *cams = cJSON_CreateArray();
  if (json == NULL || cams == NULL) {
    if (json != NULL) cJSON_Delete(json);
    if (cams != NULL) cJSON_Delete(cams);
    viewfinder_release();
    capture_unlock();
    kdp_send_nack(KDP_CMD_SET_LINK_BAUD, seq, "INTERNAL_ERROR", "Out of memory");
    return;
  }

  bool all_ok = true;
  for (int cam = 0; cam < CAMLINK_CAMS; cam++) {
    if (only >= 0 && cam != only) continue;
    const esp_err_t err = camlink_set_baud_ch(cam, baud);
    if (err != ESP_OK) all_ok = false;
    cJSON *entry = cJSON_CreateObject();
    if (entry == NULL) continue;
    cJSON_AddStringToObject(entry, "cam", kdp_cam_id_str(cam));
    cJSON_AddBoolToObject(entry, "ok", err == ESP_OK);
    cJSON_AddNumberToObject(entry, "baud", (double)camlink_baud_ch(cam));
    if (err != ESP_OK) cJSON_AddStringToObject(entry, "error", esp_err_to_name(err));
    cJSON_AddItemToArray(cams, entry);
  }
  viewfinder_release();
  capture_unlock();

  /*
   * A rate every channel took is worth keeping.
   *
   * Stored only on a clean sweep: a partial switch is a state to get out of,
   * not one to come back to after a restart. cam_probe_task() reads this at
   * boot and brings the nodes to it (#221).
   */
  /*
   * A bench that walks the rates should not change what this body comes up
   * at. `persist` defaults to true, because a person asking for a rate
   * usually means it; kino-baud-ramp.mjs passes false so its own tidy-up at
   * the end does not quietly demote the body it was measuring.
   */
  const cJSON *persist = cJSON_GetObjectItem(req, "persist");
  const bool store_it = !cJSON_IsBool(persist) || cJSON_IsTrue(persist);
  if (all_ok && only < 0 && store_it) {
    cJSON *store = cJSON_CreateObject();
    cJSON *body_obj = store != NULL ? cJSON_CreateObject() : NULL;
    if (body_obj != NULL) {
      cJSON_AddNumberToObject(body_obj, "linkBaud", (double)baud);
      /* store owns body_obj from here; one Delete covers both. */
      cJSON_AddItemToObject(store, "body", body_obj);
      if (config_merge(store) == ESP_OK) (void)config_save();
    }
    if (store != NULL) cJSON_Delete(store);
  }

  /* `ok` and `baud` are the shape firmware-contract/commands.md documents;
   * `cams` is added beside them because one channel at a different rate from
   * the other three is the state worth seeing at once rather than during the
   * next capture. `ok` is false unless every channel asked for made it. */
  cJSON_AddBoolToObject(json, "ok", all_ok);
  cJSON_AddNumberToObject(json, "baud", (double)baud);
  cJSON_AddItemToObject(json, "cams", cams);
  klog("P4", "link baud %lu asked for", (unsigned long)baud);
  kdp_send_json(KDP_CMD_SET_LINK_BAUD, seq, json);
}
