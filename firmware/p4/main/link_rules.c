#include "link_rules.h"

lr_frame_t lr_reply_classify(uint8_t version, uint8_t want_version, bool is_response,
                             uint8_t type, uint8_t want_cmd, uint32_t seq, uint32_t want_seq,
                             bool already_got) {
  if (version != want_version) return LR_FRAME_BAD_VERSION;
  if (!is_response) return LR_FRAME_BAD_TYPE;
  if (type != want_cmd) return LR_FRAME_BAD_TYPE;
  if (seq != want_seq || already_got) return LR_FRAME_DUPLICATE;
  return LR_FRAME_DELIVER;
}

size_t lr_reply_take(size_t payload_len, size_t cap, bool *truncated) {
  const bool cut = payload_len > cap;
  if (truncated != NULL) *truncated = cut;
  return cut ? cap : payload_len;
}

lr_result_t lr_request_result(bool got, bool truncated, bool nack) {
  if (!got) return LR_RESULT_TIMEOUT;
  if (truncated) return LR_RESULT_TRUNCATED;
  if (nack) return LR_RESULT_NACK;
  return LR_RESULT_OK;
}

bool lr_timeout_log_due(uint32_t timeout_run, int64_t now_us, int64_t logged_us) {
  return timeout_run == 1 || now_us - logged_us >= LR_TIMEOUT_LOG_QUIET_US;
}

bool lr_heal_due(bool bank_dark, bool installed, uint32_t timeout_run, int64_t now_us,
                 int64_t installed_us) {
  if (bank_dark) return false;
  if (!installed) return true;
  if (timeout_run < LR_SELF_HEAL_TIMEOUTS) return false;
  return now_us - installed_us >= LR_SELF_HEAL_MIN_AGE_US;
}

uint32_t lr_resync_rate(const uint32_t *supported, int n, uint32_t wanted, int step) {
  if (step < 0) return 0;
  if (step == 0) return wanted;
  int k = 0;
  for (int i = 0; i < n; i++) {
    if (supported[i] == wanted) continue;
    if (++k == step) return supported[i];
  }
  return 0;
}
