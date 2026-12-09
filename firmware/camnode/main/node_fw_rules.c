#include "node_fw_rules.h"

#include <string.h>

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool nfw_hex32(const char *hex, uint8_t out[32]) {
  if (hex == NULL || strlen(hex) != 64) return false;
  for (int i = 0; i < 32; i++) {
    const int hi = hex_val(hex[i * 2]);
    const int lo = hex_val(hex[i * 2 + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (uint8_t)((hi << 4) | lo);
  }
  return true;
}

nfw_begin_t nfw_begin_check(bool size_is_number, double size, const char *sha_hex,
                            bool frame_held, uint8_t want[32]) {
  /* Written so a NaN fails it. */
  if (!size_is_number || !(size >= 1 && size <= (double)NFW_MAX_IMAGE)) return NFW_BEGIN_BAD_SIZE;
  if (!nfw_hex32(sha_hex, want)) return NFW_BEGIN_BAD_SHA;
  if (frame_held) return NFW_BEGIN_BUSY;
  return NFW_BEGIN_OK;
}

uint32_t nfw_chunk_offset(const uint8_t *payload) {
  return (uint32_t)payload[0] | ((uint32_t)payload[1] << 8) | ((uint32_t)payload[2] << 16) |
         ((uint32_t)payload[3] << 24);
}

nfw_chunk_t nfw_chunk_check(bool open, size_t payload_len, uint32_t offset, uint32_t received,
                            uint32_t size, size_t n, uint32_t crc, uint32_t last_len,
                            uint32_t last_crc) {
  if (!open) return NFW_CHUNK_NO_SESSION;
  if (payload_len < 5) return NFW_CHUNK_TOO_SHORT;
  if (offset != received) {
    if (offset < received && received - offset == n && n == last_len && crc == last_crc) {
      return NFW_CHUNK_REPEAT;
    }
    return NFW_CHUNK_BAD_OFFSET;
  }
  if (received > size || n > (size_t)(size - received)) return NFW_CHUNK_BAD_SIZE;
  return NFW_CHUNK_WRITE;
}

nfw_end_t nfw_end_ready(bool open, uint32_t received, uint32_t size) {
  if (!open) return NFW_END_NO_SESSION;
  if (received < size) return NFW_END_SHORT;
  return NFW_END_VERIFY;
}

bool nfw_idle(bool open, int64_t touch_us, int64_t now_us) {
  return open && now_us - touch_us >= NFW_IDLE_ABANDON_US;
}
