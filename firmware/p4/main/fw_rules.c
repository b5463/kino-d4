#include "fw_rules.h"

#include <stdio.h>
#include <string.h>

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool fwr_hex_to_bytes(const char *hex, uint8_t *out, size_t n) {
  if (hex == NULL || out == NULL || strlen(hex) != n * 2) return false;
  for (size_t i = 0; i < n; i++) {
    const int hi = hex_val(hex[i * 2]);
    const int lo = hex_val(hex[i * 2 + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (uint8_t)((hi << 4) | lo);
  }
  return true;
}

fwr_begin_t fwr_begin_args(int target, int target_count, const char *sha256_hex, uint32_t size,
                           uint32_t max_size, uint8_t want[32]) {
  if (target < 0 || target >= target_count) return FWR_BEGIN_BAD_TARGET;
  uint8_t digest[32];
  if (!fwr_hex_to_bytes(sha256_hex, digest, sizeof digest)) return FWR_BEGIN_BAD_SHA;
  if (size == 0 || size > max_size) return FWR_BEGIN_BAD_SIZE;
  if (want != NULL) memcpy(want, digest, sizeof digest);
  return FWR_BEGIN_OK;
}

fwr_begin_t fwr_begin_gate(bool session_open, bool rebooting, bool maint, bool capture_busy) {
  if (session_open || rebooting) return FWR_BEGIN_BUSY;
  if (!maint && capture_busy) return FWR_BEGIN_CAPTURE;
  return FWR_BEGIN_OK;
}

fwr_chunk_t fwr_chunk_check(bool open, uint32_t open_id, uint32_t id, uint32_t received,
                            uint32_t size, uint32_t offset, size_t len) {
  if (!open) return FWR_CHUNK_NO_SESSION;
  if (id != open_id) return FWR_CHUNK_BAD_SESSION;
  if (offset != received) return FWR_CHUNK_BAD_OFFSET;
  /* received <= size always; the subtraction cannot wrap and the sum is never
   * formed, so a length near 4 GB cannot wrap past the check either. */
  if (len == 0 || received > size || len > (size_t)(size - received)) return FWR_CHUNK_BAD_SIZE;
  return FWR_CHUNK_OK;
}

size_t fwr_node_piece(size_t len, size_t at, size_t node_max) {
  if (at >= len || node_max == 0) return 0;
  const size_t left = len - at;
  return left < node_max ? left : node_max;
}

bool fwr_node_chunk_resend(bool timed_out, int resends_done) {
  return timed_out && resends_done < FWR_NODE_CHUNK_RESENDS;
}

fwr_end_t fwr_end_ready(bool open, uint32_t received, uint32_t size) {
  if (!open) return FWR_END_NO_SESSION;
  if (received < size) return FWR_END_SHORT;
  return FWR_END_VERIFY;
}

bool fwr_digest_equal(const uint8_t a[32], const uint8_t b[32]) {
  uint8_t diff = 0;
  for (int i = 0; i < 32; i++) diff |= (uint8_t)(a[i] ^ b[i]);
  return diff == 0;
}

bool fwr_node_probe_due(int64_t elapsed_ms) { return elapsed_ms >= FWR_NODE_QUIET_MS; }

fwr_node_t fwr_node_watch(int64_t elapsed_ms, bool answered, bool version_ok, bool bank_cycled) {
  if (answered) {
    if (version_ok) return FWR_NODE_READY;
    /* Answering with the old version: rolled back, or the image never took.
     * Not an error until the node has had its time to restart twice. */
    return elapsed_ms > FWR_NODE_BACK_MS ? FWR_NODE_WRONG_VERSION : FWR_NODE_WAIT;
  }
  if (elapsed_ms > FWR_NODE_BACK_MS && !bank_cycled) return FWR_NODE_CYCLE_BANK;
  if (elapsed_ms > FWR_NODE_GIVEUP_MS) return FWR_NODE_LOST;
  return FWR_NODE_WAIT;
}

size_t fwr_sig_message(char *out, size_t cap, bool node_target, uint32_t size,
                       const char *sha256_hex) {
  uint8_t digest[32];
  if (out == NULL || !fwr_hex_to_bytes(sha256_hex, digest, sizeof digest)) return 0;
  char lower[65];
  for (int i = 0; i < 32; i++) snprintf(lower + i * 2, 3, "%02x", digest[i]);
  const int n = snprintf(out, cap, "KINO firmware image v1\ntarget=%s\nsize=%lu\nsha256=%s\n",
                         node_target ? "camnode" : "p4", (unsigned long)size, lower);
  if (n <= 0 || (size_t)n >= cap) return 0;
  return (size_t)n;
}

fwr_sig_t fwr_sig_check(const uint8_t (*keys)[FWR_PUBKEY_LEN], int key_count, const char *sig_hex,
                        bool node_target, uint32_t size, const char *sha256_hex,
                        fwr_verify_fn verify) {
  if (keys == NULL || key_count <= 0) return FWR_SIG_NOT_REQUIRED;
  if (sig_hex == NULL || sig_hex[0] == '\0') return FWR_SIG_MISSING;
  uint8_t sig[FWR_SIG_LEN];
  if (!fwr_hex_to_bytes(sig_hex, sig, sizeof sig)) return FWR_SIG_MALFORMED;
  char msg[FWR_SIG_MSG_MAX];
  const size_t len = fwr_sig_message(msg, sizeof msg, node_target, size, sha256_hex);
  /* No message, or no verifier in the build: nothing can be shown valid. */
  if (len == 0 || verify == NULL) return FWR_SIG_INVALID;
  if (key_count > FWR_SIG_KEYS_MAX) key_count = FWR_SIG_KEYS_MAX;
  for (int i = 0; i < key_count; i++) {
    if (verify(keys[i], sig, (const uint8_t *)msg, len)) return FWR_SIG_VALID;
  }
  return FWR_SIG_INVALID;
}

bool fwr_sig_allows_apply(fwr_sig_t at_begin) {
  return at_begin == FWR_SIG_NOT_REQUIRED || at_begin == FWR_SIG_VALID;
}
