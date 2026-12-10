/* STORAGE_BENCH, STORAGE_SELF_TEST, C6_RESET_BENCH and SYNC_BENCH. */
#include <stdio.h>
#include <string.h>

#include "kdp_server_internal.h"

#include "bench_c6.h"
#include "cam_link.h"
#include "capture.h"
#include "freertos/task.h"
#include "hardware_validation.h"
#include "net_hosted.h"
#include "pure.h"
#include "storage.h"

/** One measured pass, as additive detail alongside the contract fields. */
static void bench_pass_json(cJSON *dst, const storage_bench_pass_t *p) {
  cJSON_AddNumberToObject(dst, "bytes", p->bytes);
  cJSON_AddNumberToObject(dst, "writeMs", p->write_ms);
  cJSON_AddNumberToObject(dst, "readMs", p->read_ms);
  cJSON_AddNumberToObject(dst, "writeBytesPerSec", p->write_bytes_per_sec);
  cJSON_AddNumberToObject(dst, "readBytesPerSec", p->read_bytes_per_sec);
  /* CRCs as hex strings, the same convention the capture path uses for
   * checksums, so a mismatch can be compared by eye against a capture. */
  char hex[12];
  snprintf(hex, sizeof hex, "%08lx", (unsigned long)p->crc_written);
  cJSON_AddStringToObject(dst, "crc32Written", hex);
  snprintf(hex, sizeof hex, "%08lx", (unsigned long)p->crc_read);
  cJSON_AddStringToObject(dst, "crc32Read", hex);
  cJSON_AddBoolToObject(dst, "crcMatch", p->crc_match);
  cJSON_AddNumberToObject(dst, "chunkBytes", p->chunk_bytes);
  cJSON_AddNumberToObject(dst, "chunks", p->chunks);
  cJSON_AddNumberToObject(dst, "worstWriteChunkUs", p->worst_write_chunk_us);
  cJSON_AddNumberToObject(dst, "bestWriteChunkUs", p->best_write_chunk_us);
  cJSON_AddNumberToObject(dst, "meanWriteChunkUs", p->mean_write_chunk_us);
  cJSON_AddNumberToObject(dst, "p95WriteChunkUs", p->p95_write_chunk_us);
}

/**
 * STORAGE_BENCH (0x4c) — sustained throughput and per-block write latency.
 *
 * `benchDiagnostics` has advertised this command since Milestone 1B while the
 * dispatcher had no handler for it, so a host that trusted the flag got a
 * NACK. That is the one state the contract forbids: advertised-but-unsupported.
 *
 * The response carries the five fields StorageBenchResult requires
 * (writeMBs, readMBs, worstBlockMs, p95BlockMs, bytes) from the sustained run,
 * plus additive optional detail. No required field changed shape or unit.
 */
void kdp_handle_storage_bench(uint32_t seq, const cJSON *req) {
  /* Shares the capture lock with CAMERA_TEST and the soak run: a megabyte of
   * card traffic during a capture would corrupt both measurements. */
  if (!capture_lock(0)) {
    kdp_send_nack(KDP_CMD_STORAGE_BENCH, seq, "BUSY", "A capture or soak run is active");
    return;
  }

  /* StorageBenchRequest: sizeMB, blockKB, passes. sizeMB is the contract's
   * unit; sizeKB is accepted additionally so a caller can ask for the 64 KiB
   * size STORAGE_SELF_TEST uses, which a whole number of megabytes cannot
   * express. Absent means the defaults storage_bench() documents. */
  const cJSON *jsize_mb = cJSON_GetObjectItem(req, "sizeMB");
  const cJSON *jsize_kb = cJSON_GetObjectItem(req, "sizeKB");
  const cJSON *jblock = cJSON_GetObjectItem(req, "blockKB");
  const cJSON *jpasses = cJSON_GetObjectItem(req, "passes");

  uint32_t size_kb = 0;
  /* Clamped before each cast; storage_bench() applies its own limits after. */
  if (cJSON_IsNumber(jsize_kb) && jsize_kb->valuedouble > 0) {
    size_kb = (uint32_t)pure_num_i64(jsize_kb->valuedouble, 0, UINT32_MAX);
  } else if (cJSON_IsNumber(jsize_mb) && jsize_mb->valuedouble > 0) {
    size_kb = (uint32_t)pure_num_i64(jsize_mb->valuedouble * 1024.0, 0, UINT32_MAX);
  }
  const uint32_t block_kb =
      cJSON_IsNumber(jblock) ? (uint32_t)pure_num_i64(jblock->valuedouble, 0, UINT32_MAX) : 0;
  const uint32_t passes =
      cJSON_IsNumber(jpasses) ? (uint32_t)pure_num_i64(jpasses->valuedouble, 0, UINT32_MAX) : 0;

  /* The card as well as the cameras, for the same reason the self-test takes
   * it: the card watcher writes its own files on a card that has just
   * mounted, and a megabyte of bench traffic across that is two measurements
   * of each other (#210). */
  if (!storage_acquire(STORAGE_USER_UI, 3000)) {
    capture_unlock();
    kdp_send_nack(KDP_CMD_STORAGE_BENCH, seq, "BUSY", "The card is busy");
    return;
  }
  storage_bench_result_t r;
  storage_bench(size_kb, block_kb, passes, &r);
  storage_release(STORAGE_USER_UI);
  capture_unlock();

  if (!r.ok) {
    /* The failing phase is the diagnostic. "Slow" and "did not finish" are
     * different problems and a bare BENCH_FAILED conflates them. */
    char msg[96];
    snprintf(msg, sizeof msg, "Benchmark stopped at %s after %lu ms",
             storage_bench_phase_str(r.failed_phase), (unsigned long)r.total_ms);
    kdp_send_nack(KDP_CMD_STORAGE_BENCH, seq, storage_bench_phase_str(r.failed_phase), msg);
    return;
  }

  /* A verified round trip on this card, at a megabyte rather than 64 KB. */
  hwv_mark_validated(HWV_SD_LDO_CH4, "bench read-back CRC verified");

  cJSON *json = cJSON_CreateObject();

  /* ---- StorageBenchResult, exactly as typed ---- */
  const storage_bench_pass_t *s = &r.sustained;
  /* MB/s as the contract names it. Computed from bytes and milliseconds rather
   * than from the bytes-per-sec figure, so the two cannot drift. */
  const double write_mbs =
      s->write_ms > 0 ? ((double)s->bytes / 1048576.0) / ((double)s->write_ms / 1000.0) : 0.0;
  const double read_mbs =
      s->read_ms > 0 ? ((double)s->bytes / 1048576.0) / ((double)s->read_ms / 1000.0) : 0.0;
  cJSON_AddNumberToObject(json, "writeMBs", write_mbs);
  cJSON_AddNumberToObject(json, "readMBs", read_mbs);
  /* worstBlockMs / p95BlockMs are milliseconds per the contract, measured in
   * microseconds and converted here. Sub-millisecond blocks therefore report
   * as fractional rather than as zero — a card whose worst block is 400 us
   * should not read as 0. */
  cJSON_AddNumberToObject(json, "worstBlockMs", (double)s->worst_write_chunk_us / 1000.0);
  cJSON_AddNumberToObject(json, "p95BlockMs", (double)s->p95_write_chunk_us / 1000.0);
  cJSON_AddNumberToObject(json, "bytes", s->bytes);

  /* ---- additive, optional ---- */
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddNullToObject(json, "failedPhase");
  cJSON_AddNumberToObject(json, "passes", r.passes);
  cJSON_AddNumberToObject(json, "totalMs", r.total_ms);
  cJSON_AddBoolToObject(json, "cleanupOk", r.cleanup_ok);
  bench_pass_json(cJSON_AddObjectToObject(json, "sustained"), &r.sustained);
  /* The 64 KiB run, directly comparable with STORAGE_SELF_TEST on this card. */
  bench_pass_json(cJSON_AddObjectToObject(json, "small"), &r.small);

  kdp_send_json(KDP_CMD_STORAGE_BENCH, seq, json);
}

void kdp_handle_storage_self_test(uint32_t seq) {
  if (!capture_lock(0)) {
    kdp_send_nack(KDP_CMD_STORAGE_SELF_TEST, seq, "BUSY", "A capture or soak run is active");
    return;
  }
  /*
   * And the card itself, which capture_lock() says nothing about.
   *
   * storage_watch.c runs this same self-test on a card that has just mounted,
   * under storage_acquire(); this path only excluded captures. Run the Studio
   * test inside that window and both tasks write, verify and unlink the one
   * fixed path through one shared static buffer - and the loser reports
   * VERIFY_FAILED on a healthy card, latches s_write_test to "fail", and the
   * camera tells its owner the card cannot hold a photograph (#210).
   */
  if (!storage_acquire(STORAGE_USER_UI, 3000)) {
    capture_unlock();
    kdp_send_nack(KDP_CMD_STORAGE_SELF_TEST, seq, "BUSY", "The card is busy");
    return;
  }
  storage_selftest_result_t result;
  storage_self_test(&result);
  storage_release(STORAGE_USER_UI);
  capture_unlock();

  if (result.ok) {
    char detail[40];
    snprintf(detail, sizeof detail, "self-test pass, %lu KB verified",
             (unsigned long)(result.bytes_tested / 1024));
    hwv_mark_validated(HWV_SD_LDO_CH4, detail);
  }

  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", result.ok);
  if (result.ok) cJSON_AddNullToObject(json, "failedPhase");
  else cJSON_AddStringToObject(json, "failedPhase",
                               storage_selftest_phase_str(result.failed_phase));
  cJSON_AddNumberToObject(json, "durationMs", result.duration_ms);
  cJSON_AddNumberToObject(json, "bytesTested", result.bytes_tested);
  kdp_send_json(KDP_CMD_STORAGE_SELF_TEST, seq, json);
}

/* Bench only: reset the C6 and nothing else. The decision is bench_c6.c,
 * host-tested; the pulse is net_hosted.c's own. Built in only with
 * -DKINO_C6_RESET_BENCH=1 on a radio build; otherwise the actuator is NULL
 * and the request is refused before anything is called. */
#if KINO_RADIO && KINO_C6_RESET_BENCH
static void c6_bench_pulse(void) { (void)net_hosted_bench_c6_reset(); }
#define C6_RESET_BENCH_BUILT true
#define C6_RESET_BENCH_PULSE c6_bench_pulse
#else
#define C6_RESET_BENCH_BUILT false
#define C6_RESET_BENCH_PULSE NULL
#endif

void kdp_handle_c6_reset_bench(uint32_t seq) {
  const bench_c6_ops_t ops = {.pulse = C6_RESET_BENCH_PULSE, .reboot = NULL};
  if (bench_c6_reset_request(C6_RESET_BENCH_BUILT, &ops) != BENCH_C6_DONE) {
    kdp_send_nack(KDP_CMD_C6_RESET_BENCH, seq, "UNSUPPORTED_COMMAND",
              "C6_RESET_BENCH is bench-only and not in this build");
    return;
  }
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddStringToObject(json, "target", "C6");
  kdp_send_json(KDP_CMD_C6_RESET_BENCH, seq, json);
}

/*
 * SYNC_BENCH (0x46): the edge-integrity instrument.
 *
 * Fires N SYNC_OUT pulses with nothing else attached - no camera is asked for
 * a frame, nothing is stored - and holds every node to exactly one accepted
 * edge per pulse. The counters come from the nodes themselves over
 * NL_CMD_STATUS: `seq` is edges the node accepted, `raw` every rising edge its
 * pin produced, `rejected` those its dead time refused. A miss and a duplicate
 * are therefore distinguishable rather than both reading as "wrong count":
 *
 *   accepted delta  < pulses  ->  the node missed pulses
 *   accepted delta  > pulses  ->  extra edges got through the dead time
 *   raw delta       > pulses  ->  the line rang; the filter absorbed it
 *
 * With `poll` (the default) every node is read after every pulse, so the first
 * bad pulse is reported by index instead of only as a total. That costs four
 * STATUS round trips per pulse, which is why `pulses` is bounded per call - a
 * thousand-pulse run is ten calls, and the bench script adds them up.
 *
 * `gapMs` is held at or above twice the node dead time so a bench run cannot
 * itself be filtered.
 */
#define SYNC_BENCH_MAX_PULSES 200
#define SYNC_BENCH_MIN_GAP_MS 20
#define SYNC_BENCH_MAX_GAP_MS 1000

void kdp_handle_sync_bench(uint32_t seq, const cJSON *req) {
  int pulses = 100;
  int gap_ms = 100;
  bool poll = true;
  const cJSON *jp = cJSON_GetObjectItem(req, "pulses");
  if (cJSON_IsNumber(jp)) pulses = (int)pure_num_i64(jp->valuedouble, INT32_MIN, INT32_MAX);
  const cJSON *jg = cJSON_GetObjectItem(req, "gapMs");
  if (cJSON_IsNumber(jg)) gap_ms = (int)pure_num_i64(jg->valuedouble, INT32_MIN, INT32_MAX);
  const cJSON *jpoll = cJSON_GetObjectItem(req, "poll");
  if (cJSON_IsBool(jpoll)) poll = cJSON_IsTrue(jpoll);
  if (pulses < 1 || pulses > SYNC_BENCH_MAX_PULSES) {
    kdp_send_nack(KDP_CMD_SYNC_BENCH, seq, "INVALID_ARGUMENT",
              "pulses must be 1..200; a longer run is several calls");
    return;
  }
  if (gap_ms < SYNC_BENCH_MIN_GAP_MS || gap_ms > SYNC_BENCH_MAX_GAP_MS) {
    kdp_send_nack(KDP_CMD_SYNC_BENCH, seq, "INVALID_ARGUMENT",
              "gapMs must be 20..1000, at least twice the node dead time");
    return;
  }
  if (capture_busy()) {
    kdp_send_nack(KDP_CMD_SYNC_BENCH, seq, "BUSY", "A capture is running");
    return;
  }

  camlink_sync_t start[CAMLINK_CAMS], prev[CAMLINK_CAMS], now[CAMLINK_CAMS];
  bool watched[CAMLINK_CAMS] = {false};
  int first_bad[CAMLINK_CAMS];
  int missed[CAMLINK_CAMS] = {0};
  int extra[CAMLINK_CAMS] = {0};
  bool monotonic[CAMLINK_CAMS];
  for (int c = 0; c < CAMLINK_CAMS; c++) {
    first_bad[c] = -1;
    monotonic[c] = true;
    if (camlink_sync_ch(c, &start[c]) == ESP_OK && start[c].present) watched[c] = true;
    prev[c] = start[c];
  }

  int fired = 0;
  int refused = 0;
  for (int i = 0; i < pulses; i++) {
    if (capture_sync_pulse() != ESP_OK) {
      refused++;
      break; /* a capture took the cameras: stop rather than report a hole */
    }
    fired++;
    vTaskDelay(pdMS_TO_TICKS(gap_ms));
    if (!poll) continue;
    for (int c = 0; c < CAMLINK_CAMS; c++) {
      if (!watched[c]) continue;
      if (camlink_sync_ch(c, &now[c]) != ESP_OK || !now[c].present) continue;
      const int32_t d = (int32_t)(now[c].seq - prev[c].seq);
      if (d != 1) {
        if (first_bad[c] < 0) first_bad[c] = i + 1;
        if (d < 1) {
          missed[c] += 1 - d;
        } else {
          extra[c] += d - 1;
        }
      }
      if (now[c].seq > prev[c].seq && now[c].edge_us <= prev[c].edge_us) monotonic[c] = false;
      prev[c] = now[c];
    }
  }

  cJSON *json = cJSON_CreateObject();
  if (json == NULL) {
    kdp_send_nack(KDP_CMD_SYNC_BENCH, seq, "INTERNAL_ERROR", "Could not build the reply");
    return;
  }
  cJSON_AddBoolToObject(json, "ok", true);
  cJSON_AddNumberToObject(json, "pulses", fired);
  cJSON_AddNumberToObject(json, "gapMs", gap_ms);
  cJSON_AddBoolToObject(json, "polled", poll);
  cJSON_AddNumberToObject(json, "refusedByCapture", refused);
  cJSON_AddNumberToObject(json, "pulseWidthUs", CAPTURE_TRIGGER_PULSE_US);
  cJSON *cams = cJSON_AddArrayToObject(json, "cameras");
  for (int c = 0; c < CAMLINK_CAMS && cams != NULL; c++) {
    cJSON *e = cJSON_CreateObject();
    if (e == NULL) break;
    char name[8];
    snprintf(name, sizeof name, "cam%d", c + 1);
    cJSON_AddStringToObject(e, "cam", name);
    cJSON_AddBoolToObject(e, "watched", watched[c]);
    if (watched[c]) {
      camlink_sync_t end;
      const bool read_ok = camlink_sync_ch(c, &end) == ESP_OK && end.present;
      cJSON_AddBoolToObject(e, "inputReady", end.input_ready);
      cJSON_AddNumberToObject(e, "deadtimeUs", (double)end.deadtime_us);
      cJSON_AddNumberToObject(e, "seqBefore", (double)start[c].seq);
      cJSON_AddNumberToObject(e, "seqAfter", read_ok ? (double)end.seq : 0);
      const int32_t acc = read_ok ? (int32_t)(end.seq - start[c].seq) : 0;
      const int32_t raw = read_ok ? (int32_t)(end.raw - start[c].raw) : 0;
      cJSON_AddNumberToObject(e, "acceptedEdges", acc);
      cJSON_AddNumberToObject(e, "rawEdges", raw);
      cJSON_AddNumberToObject(e, "rejectedEdges",
                              read_ok ? (double)(end.rejected - start[c].rejected) : 0);
      cJSON_AddNumberToObject(e, "expected", fired);
      cJSON_AddNumberToObject(e, "shortBy", fired - acc);
      cJSON_AddNumberToObject(e, "extraRaw", raw - fired);
      if (poll) {
        cJSON_AddNumberToObject(e, "polledMissed", missed[c]);
        cJSON_AddNumberToObject(e, "polledExtra", extra[c]);
        if (first_bad[c] >= 0) {
          cJSON_AddNumberToObject(e, "firstBadPulse", first_bad[c]);
        } else {
          cJSON_AddNullToObject(e, "firstBadPulse");
        }
        cJSON_AddBoolToObject(e, "edgeMonotonic", monotonic[c]);
      }
      cJSON_AddBoolToObject(e, "clean", read_ok && acc == fired);
    }
    cJSON_AddItemToArray(cams, e);
  }
  kdp_send_json(KDP_CMD_SYNC_BENCH, seq, json);
}
