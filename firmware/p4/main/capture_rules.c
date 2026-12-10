#include "capture_rules.h"

#include <stdio.h>
#include <string.h>

bool cr_size_plausible(uint32_t size) { return size >= 4 && size <= CR_MAX_JPEG; }

bool cr_size_whole_for(uint32_t size, const char *resolution) {
  unsigned w = 0, h = 0;
  char tail = 0;
  if (resolution == NULL || sscanf(resolution, "%ux%u%c", &w, &h, &tail) != 2) return true;
  if (w > 65535u || h > 65535u) return true;
  return size >= (uint32_t)(((uint64_t)w * h) / CR_PIXELS_PER_MIN_BYTE);
}

size_t cr_staged_size(uint32_t size) { return ((size_t)size + 63u) & ~(size_t)63u; }

size_t cr_chunk_want(uint32_t size, uint32_t offset, size_t chunk_max) {
  if (offset >= size) return 0;
  const size_t left = (size_t)(size - offset);
  return left < chunk_max ? left : chunk_max;
}

bool cr_chunk_ok(bool read_ok, size_t got) { return read_ok && got > 0; }

bool cr_chunk_retry(int attempt) { return attempt >= 0 && attempt < CR_CHUNK_RETRIES; }

bool cr_xfer_over_budget(uint32_t elapsed_ms) { return elapsed_ms > CR_XFER_BUDGET_MS; }

bool cr_adopt_held(bool held, uint32_t held_size, bool has_seq, uint32_t frame_seq,
                   uint32_t want_seq, bool has_crc) {
  if (!held || !has_seq || !has_crc || !cr_size_plausible(held_size)) return false;
  return frame_seq == want_seq;
}

cr_frame_t cr_frame_accept(const uint8_t *jpeg, uint32_t size, uint32_t transfer_crc,
                           const char *node_crc_hex) {
  char hex[12];
  snprintf(hex, sizeof hex, "%08lx", (unsigned long)transfer_crc);
  if (node_crc_hex == NULL || node_crc_hex[0] == '\0' || strcmp(hex, node_crc_hex) != 0) {
    return CR_FRAME_CRC;
  }
  if (jpeg == NULL || size < 2 || jpeg[0] != 0xFF || jpeg[1] != 0xD8) return CR_FRAME_NO_SOI;
  const size_t back = size < CR_EOI_WINDOW ? size : CR_EOI_WINDOW;
  for (size_t i = size - back; i + 1 < size; i++) {
    if (jpeg[i] == 0xFF && jpeg[i + 1] == 0xD9) return CR_FRAME_OK;
  }
  return CR_FRAME_NO_EOI;
}

uint32_t cr_ask_mask(uint32_t online_mask, uint32_t workers_ready) {
  return online_mask & workers_ready;
}

int cr_thumb_cam(const char *wanted, uint32_t ask, int cams) {
  if (wanted != NULL && wanted[0] == 'c' && wanted[1] == 'a' && wanted[2] == 'm') {
    const int cam = wanted[3] - '1';
    if (cam >= 0 && cam < cams && (ask & (1u << cam))) return cam;
  }
  for (int i = 0; i < cams; i++) {
    if (ask & (1u << i)) return i;
  }
  return -1;
}

cr_shot_t cr_shot_outcome(int stored, int asked) {
  if (stored <= 0) return CR_SHOT_FAILED;
  return stored == asked ? CR_SHOT_COMPLETE : CR_SHOT_PARTIAL;
}

const char *cr_shot_status(cr_shot_t s) {
  switch (s) {
    case CR_SHOT_COMPLETE: return "complete";
    case CR_SHOT_PARTIAL: return "partial";
    case CR_SHOT_FAILED:
    default: return "failed";
  }
}

int cr_failure_cam(const bool *attempted, const bool *has_reason, int cams) {
  for (int i = 0; i < cams; i++) {
    if (attempted[i] && has_reason[i]) return i;
  }
  return -1;
}

uint32_t cr_fire_spread(const int32_t *fire_us, uint32_t ask, int cams) {
  bool have = false;
  int32_t first = 0, last = 0;
  for (int i = 0; i < cams; i++) {
    if ((ask & (1u << i)) == 0) continue;
    const int32_t at = fire_us[i];
    if (!have) {
      first = last = at;
      have = true;
    } else {
      if (at < first) first = at;
      if (at > last) last = at;
    }
  }
  return have ? (uint32_t)(last - first) : 0;
}
