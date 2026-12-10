#include "node_photo_rules.h"

int nph_step_after_cut(int step) {
  if (step < 0) step = 0;
  step += NPH_STEP_OVERFLOW;
  return step > NPH_STEP_MAX ? NPH_STEP_MAX : step;
}

int nph_step_after_photo(int step, uint32_t len) {
  if (step < 0) step = 0;
  if (len > NPH_BYTES_HIGH) {
    step += NPH_STEP_NEAR;
    return step > NPH_STEP_MAX ? NPH_STEP_MAX : step;
  }
  if (len < NPH_BYTES_LOW && step > 0) return step - 1;
  return step;
}

int64_t nph_must_start_after(int64_t cmd_us, int64_t encoding_us, int64_t loop_us) {
  const int64_t changed_us = loop_us > encoding_us ? loop_us : encoding_us;
  const int64_t settled_us = changed_us + NPH_ENCODE_SETTLE_US;
  return settled_us > cmd_us ? settled_us : cmd_us;
}

uint32_t nph_min_whole_bytes(uint32_t width, uint32_t height) {
  return (uint32_t)(((uint64_t)width * height) / NPH_PIXELS_PER_MIN_BYTE);
}

bool nph_whole_enough(uint32_t len, uint32_t width, uint32_t height) {
  return len >= nph_min_whole_bytes(width, height);
}
