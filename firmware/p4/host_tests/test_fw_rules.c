/*
 * Host tests for fw_rules.c - what a firmware update refuses and when.
 *
 *   make -C firmware/p4/host_tests test-fw
 *
 * fw_update.c cannot run off the device (OTA slots, the node links). Its
 * decisions can: the FW_BEGIN/CHUNK/END refusals, the node chunk cut and its
 * one resend, the node watch after FW_END, and the signature rule.
 */
#include "fw_rules.h"

#include <stdio.h>
#include <string.h>

static int fails = 0;
static int checks = 0;

#define CHECK(cond, ...)                          \
  do {                                            \
    checks++;                                     \
    if (!(cond)) {                                \
      fails++;                                    \
      printf("FAIL %s:%d: ", __FILE__, __LINE__); \
      printf(__VA_ARGS__);                        \
      printf("\n");                               \
    }                                             \
  } while (0)

#define SHA_A "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"
#define SHA_A_UPPER "00112233445566778899AABBCCDDEEFF00112233445566778899AABBCCDDEEFF"
#define MAX (4u * 1024u * 1024u)

static void test_hex(void) {
  uint8_t out[4];
  CHECK(fwr_hex_to_bytes("00ff10Ab", out, 4), "eight hex characters are four bytes");
  CHECK(out[0] == 0x00 && out[1] == 0xff && out[2] == 0x10 && out[3] == 0xab, "the bytes read back");
  CHECK(!fwr_hex_to_bytes("00ff10", out, 4), "a short string is refused");
  CHECK(!fwr_hex_to_bytes("00ff10abcd", out, 4), "a long string is refused");
  CHECK(!fwr_hex_to_bytes("00ff10ag", out, 4), "a non-hex character is refused");
  CHECK(!fwr_hex_to_bytes(NULL, out, 4), "NULL is refused");
}

static void test_begin(void) {
  uint8_t want[32] = {0};
  CHECK(fwr_begin_args(0, 5, SHA_A, 1, MAX, want) == FWR_BEGIN_OK, "one byte to the p4 is accepted");
  CHECK(want[1] == 0x11 && want[31] == 0xff, "the digest is handed back");
  CHECK(fwr_begin_args(4, 5, SHA_A, MAX, MAX, want) == FWR_BEGIN_OK, "4 MB to cam4 is accepted");
  CHECK(fwr_begin_args(5, 5, SHA_A, 1, MAX, want) == FWR_BEGIN_BAD_TARGET, "target 5 of 5 is refused");
  CHECK(fwr_begin_args(-1, 5, SHA_A, 1, MAX, want) == FWR_BEGIN_BAD_TARGET, "a negative target is refused");
  CHECK(fwr_begin_args(0, 5, "abc", 1, MAX, want) == FWR_BEGIN_BAD_SHA, "a short digest is refused");
  CHECK(fwr_begin_args(0, 5, NULL, 1, MAX, want) == FWR_BEGIN_BAD_SHA, "a missing digest is refused");
  CHECK(fwr_begin_args(0, 5, SHA_A, 0, MAX, want) == FWR_BEGIN_BAD_SIZE, "an empty image is refused");
  CHECK(fwr_begin_args(0, 5, SHA_A, MAX + 1, MAX, want) == FWR_BEGIN_BAD_SIZE, "4 MB + 1 is refused");
  /* The order the NACKs are given in: target, digest, size. */
  CHECK(fwr_begin_args(9, 5, "abc", 0, MAX, want) == FWR_BEGIN_BAD_TARGET, "the target is named first");
  CHECK(fwr_begin_args(0, 5, "abc", 0, MAX, want) == FWR_BEGIN_BAD_SHA, "the digest is named before the size");

  CHECK(fwr_begin_gate(false, false, false, false) == FWR_BEGIN_OK, "an idle body opens a session");
  CHECK(fwr_begin_gate(true, false, false, false) == FWR_BEGIN_BUSY, "a second session is BUSY");
  CHECK(fwr_begin_gate(false, true, false, false) == FWR_BEGIN_BUSY, "BEGIN while the restart is pending is BUSY");
  CHECK(fwr_begin_gate(false, false, false, true) == FWR_BEGIN_CAPTURE, "BEGIN during a capture is refused");
  CHECK(fwr_begin_gate(false, false, true, true) == FWR_BEGIN_OK, "in maintenance the held capture lock does not refuse");
  CHECK(fwr_begin_gate(true, false, true, true) == FWR_BEGIN_BUSY, "maintenance does not open a second session");
}

static void test_chunk(void) {
  CHECK(fwr_chunk_check(true, 100, 100, 0, 1000, 0, 500) == FWR_CHUNK_OK, "the first chunk is taken");
  CHECK(fwr_chunk_check(true, 100, 100, 500, 1000, 500, 500) == FWR_CHUNK_OK, "the chunk that ends the image is taken");
  CHECK(fwr_chunk_check(false, 100, 100, 0, 1000, 0, 500) == FWR_CHUNK_NO_SESSION, "no session, no chunk");
  CHECK(fwr_chunk_check(true, 100, 99, 0, 1000, 0, 500) == FWR_CHUNK_BAD_SESSION, "a stale session id is refused");
  CHECK(fwr_chunk_check(true, 100, 100, 500, 1000, 0, 500) == FWR_CHUNK_BAD_OFFSET, "a repeated offset is refused");
  CHECK(fwr_chunk_check(true, 100, 100, 500, 1000, 600, 100) == FWR_CHUNK_BAD_OFFSET, "a skipped offset is refused");
  CHECK(fwr_chunk_check(true, 100, 100, 500, 1000, 500, 0) == FWR_CHUNK_BAD_SIZE, "an empty chunk is refused");
  CHECK(fwr_chunk_check(true, 100, 100, 500, 1000, 500, 501) == FWR_CHUNK_BAD_SIZE, "one byte past the image is refused");
  CHECK(fwr_chunk_check(true, 100, 100, 1000, 1000, 1000, 1) == FWR_CHUNK_BAD_SIZE, "a chunk after the last byte is refused");
  /* received + len would wrap a 32-bit sum; the check must not. */
  CHECK(fwr_chunk_check(true, 1, 1, 0xFFFFFF00u, 0xFFFFFFFFu, 0xFFFFFF00u, 0x200) == FWR_CHUNK_BAD_SIZE,
        "a length that wraps the 32-bit sum is refused");

  CHECK(fwr_node_piece(8192, 0, 4096) == 4096, "a full node piece");
  CHECK(fwr_node_piece(8192, 4096, 4096) == 4096, "the second full piece");
  CHECK(fwr_node_piece(8192, 8192, 4096) == 0, "nothing past the end");
  CHECK(fwr_node_piece(5000, 4096, 4096) == 904, "the tail piece is what is left");
  CHECK(fwr_node_piece(10, 0, 4096) == 10, "a short chunk is one piece");
  CHECK(fwr_node_piece(10, 0, 0) == 0, "a zero piece size cannot loop for ever");
  size_t sent = 0;
  int pieces = 0;
  for (size_t n; (n = fwr_node_piece(8192 + 17, sent, 4096)) > 0; sent += n) pieces++;
  CHECK(sent == 8192 + 17 && pieces == 3, "the pieces cover the chunk exactly, got %u in %d", (unsigned)sent, pieces);

  CHECK(FWR_NODE_CHUNK_RESENDS == 1, "one resend, because the host allows 8 s a chunk");
  CHECK(fwr_node_chunk_resend(true, 0), "a timeout is sent once more");
  CHECK(!fwr_node_chunk_resend(true, 1), "a second timeout is final");
  CHECK(!fwr_node_chunk_resend(false, 0), "a refusal is never resent");
}

static void test_end(void) {
  CHECK(fwr_end_ready(false, 0, 0) == FWR_END_NO_SESSION, "END with no session");
  CHECK(fwr_end_ready(true, 999, 1000) == FWR_END_SHORT, "END one byte short is SHORT_IMAGE");
  CHECK(fwr_end_ready(true, 0, 1000) == FWR_END_SHORT, "END with nothing received is SHORT_IMAGE");
  CHECK(fwr_end_ready(true, 1000, 1000) == FWR_END_VERIFY, "END with every byte goes to the digest");

  uint8_t a[32], b[32];
  memset(a, 0x5a, sizeof a);
  memcpy(b, a, sizeof b);
  CHECK(fwr_digest_equal(a, b), "equal digests are equal");
  for (int i = 0; i < 32; i++) {
    b[i] ^= 0x01;
    CHECK(!fwr_digest_equal(a, b), "a one-bit difference in byte %d is seen", i);
    b[i] ^= 0x01;
  }
}

static void test_node_watch(void) {
  CHECK(!fwr_node_probe_due(0), "no HELLO at once after END");
  CHECK(!fwr_node_probe_due(FWR_NODE_QUIET_MS - 1), "no HELLO inside the quiet time");
  CHECK(fwr_node_probe_due(FWR_NODE_QUIET_MS), "HELLO from the quiet time on");

  CHECK(fwr_node_watch(5000, true, true, false) == FWR_NODE_READY, "back on the right version is ready");
  CHECK(fwr_node_watch(90000, true, true, true) == FWR_NODE_READY, "ready however late it comes");
  CHECK(fwr_node_watch(5000, true, false, false) == FWR_NODE_WAIT, "the old version early is not yet an error");
  CHECK(fwr_node_watch(FWR_NODE_BACK_MS, true, false, false) == FWR_NODE_WAIT, "nor at exactly 40 s");
  CHECK(fwr_node_watch(FWR_NODE_BACK_MS + 1, true, false, false) == FWR_NODE_WRONG_VERSION,
        "the old version past 40 s is an error");
  CHECK(fwr_node_watch(5000, false, false, false) == FWR_NODE_WAIT, "silent early: wait");
  CHECK(fwr_node_watch(FWR_NODE_BACK_MS + 1, false, false, false) == FWR_NODE_CYCLE_BANK,
        "silent past 40 s: cycle the bank");
  CHECK(fwr_node_watch(FWR_NODE_BACK_MS + 1, false, false, true) == FWR_NODE_WAIT, "the bank is cycled once only");
  CHECK(fwr_node_watch(FWR_NODE_GIVEUP_MS, false, false, true) == FWR_NODE_WAIT, "not lost at exactly 95 s");
  CHECK(fwr_node_watch(FWR_NODE_GIVEUP_MS + 1, false, false, true) == FWR_NODE_LOST, "silent past 95 s: lost");
  CHECK(fwr_node_watch(FWR_NODE_GIVEUP_MS + 1, false, false, false) == FWR_NODE_CYCLE_BANK,
        "the cycle is tried before giving up");
  CHECK(FWR_NODE_BACK_MS < FWR_NODE_GIVEUP_MS, "the node has time to come back after the cycle");
}

/* ---- the signature rule ----------------------------------------- */

static const uint8_t KEY_A[FWR_PUBKEY_LEN] = {0xA1, 1, 2, 3};
static const uint8_t KEY_B[FWR_PUBKEY_LEN] = {0xB2, 9, 8, 7};
static int verify_calls;
static char seen_msg[FWR_SIG_MSG_MAX];

/* A stand-in verifier: "valid" means the signature's first byte equals the
 * key's first byte. The real one is libsodium's, on the device. */
static bool fake_verify(const uint8_t pk[FWR_PUBKEY_LEN], const uint8_t sig[FWR_SIG_LEN],
                        const uint8_t *msg, size_t len) {
  verify_calls++;
  const size_t n = len < sizeof seen_msg ? len : sizeof seen_msg - 1;
  memcpy(seen_msg, msg, n);
  seen_msg[n] = '\0';
  return sig[0] == pk[0];
}

static void sig_hex(char out[129], uint8_t first) {
  snprintf(out, 3, "%02x", first);
  for (int i = 1; i < 64; i++) snprintf(out + i * 2, 3, "%02x", i);
}

static void test_signature(void) {
  char msg[FWR_SIG_MSG_MAX];
  size_t n = fwr_sig_message(msg, sizeof msg, false, 984320, SHA_A);
  const char *want_p4 = "KINO firmware image v1\ntarget=p4\nsize=984320\nsha256=" SHA_A "\n";
  CHECK(n == strlen(want_p4) && memcmp(msg, want_p4, n) == 0, "the p4 message is the documented text");
  n = fwr_sig_message(msg, sizeof msg, true, 1, SHA_A_UPPER);
  const char *want_node = "KINO firmware image v1\ntarget=camnode\nsize=1\nsha256=" SHA_A "\n";
  CHECK(n == strlen(want_node) && memcmp(msg, want_node, n) == 0,
        "a node image says camnode, and the digest is lowercased");
  CHECK(fwr_sig_message(msg, sizeof msg, false, 4294967295u, SHA_A) > 0, "the largest size fits the buffer");
  CHECK(fwr_sig_message(msg, sizeof msg, false, 1, "abc") == 0, "no message for a bad digest");
  CHECK(fwr_sig_message(msg, 20, false, 1, SHA_A) == 0, "no message into a buffer too small");

  uint8_t keys[2][FWR_PUBKEY_LEN];
  memcpy(keys[0], KEY_A, FWR_PUBKEY_LEN);
  memcpy(keys[1], KEY_B, FWR_PUBKEY_LEN);
  const uint8_t (*k)[FWR_PUBKEY_LEN] = (const uint8_t (*)[FWR_PUBKEY_LEN])keys;
  char good_a[129], good_b[129], bad[129];
  sig_hex(good_a, 0xA1);
  sig_hex(good_b, 0xB2);
  sig_hex(bad, 0x00);

  /* No key in the build: today's behaviour, whatever the host sends. */
  verify_calls = 0;
  CHECK(fwr_sig_check(NULL, 0, NULL, false, 100, SHA_A, fake_verify) == FWR_SIG_NOT_REQUIRED,
        "no key: no signature needed");
  CHECK(fwr_sig_check(NULL, 0, bad, false, 100, SHA_A, fake_verify) == FWR_SIG_NOT_REQUIRED,
        "no key: a signature sent is ignored");
  CHECK(fwr_sig_check(k, 0, good_a, false, 100, SHA_A, fake_verify) == FWR_SIG_NOT_REQUIRED,
        "a key count of 0 is no key");
  CHECK(verify_calls == 0, "nothing is verified when signing is off");

  /* A key in the build. */
  CHECK(fwr_sig_check(k, 1, NULL, false, 100, SHA_A, fake_verify) == FWR_SIG_MISSING,
        "a key and no signature: refused");
  CHECK(fwr_sig_check(k, 1, "", false, 100, SHA_A, fake_verify) == FWR_SIG_MISSING,
        "an empty signature is a missing one");
  CHECK(fwr_sig_check(k, 1, "abcd", false, 100, SHA_A, fake_verify) == FWR_SIG_MALFORMED,
        "a short signature is malformed");
  good_a[5] = 'z';
  CHECK(fwr_sig_check(k, 1, good_a, false, 100, SHA_A, fake_verify) == FWR_SIG_MALFORMED,
        "a non-hex signature is malformed");
  sig_hex(good_a, 0xA1);
  CHECK(fwr_sig_check(k, 1, good_a, false, 100, SHA_A, fake_verify) == FWR_SIG_VALID,
        "a signature the key verifies is valid");
  CHECK(strcmp(seen_msg, "KINO firmware image v1\ntarget=p4\nsize=100\nsha256=" SHA_A "\n") == 0,
        "the verifier is given the message for this size, target and digest");
  (void)fwr_sig_check(k, 1, good_a, true, 100, SHA_A, fake_verify);
  CHECK(strstr(seen_msg, "target=camnode\n") != NULL, "a node target is verified as camnode");
  CHECK(fwr_sig_check(k, 1, bad, false, 100, SHA_A, fake_verify) == FWR_SIG_INVALID,
        "a signature the key refuses is invalid");
  CHECK(fwr_sig_check(k, 1, good_b, false, 100, SHA_A, fake_verify) == FWR_SIG_INVALID,
        "the next key does not count unless it is configured");
  CHECK(fwr_sig_check(k, 2, good_b, false, 100, SHA_A, fake_verify) == FWR_SIG_VALID,
        "in a rotation either key verifies");
  CHECK(fwr_sig_check(k, 2, good_a, false, 100, SHA_A, fake_verify) == FWR_SIG_VALID,
        "the current key still verifies in a rotation");
  CHECK(fwr_sig_check(k, 2, bad, false, 100, SHA_A, fake_verify) == FWR_SIG_INVALID, "neither key: invalid");
  CHECK(fwr_sig_check(k, 1, good_a, false, 100, SHA_A, NULL) == FWR_SIG_INVALID,
        "a key with no verifier fails closed");
  CHECK(fwr_sig_check(k, 1, good_a, false, 100, "abc", fake_verify) == FWR_SIG_INVALID,
        "no message, nothing valid");

  CHECK(fwr_sig_allows_apply(FWR_SIG_NOT_REQUIRED), "an unsigned build applies on the digest");
  CHECK(fwr_sig_allows_apply(FWR_SIG_VALID), "a valid signature applies");
  CHECK(!fwr_sig_allows_apply(FWR_SIG_MISSING), "a missing signature never applies");
  CHECK(!fwr_sig_allows_apply(FWR_SIG_MALFORMED), "a malformed signature never applies");
  CHECK(!fwr_sig_allows_apply(FWR_SIG_INVALID), "an invalid signature never applies");
}

int main(void) {
  test_hex();
  test_begin();
  test_chunk();
  test_end();
  test_node_watch();
  test_signature();
  if (fails == 0) {
    printf("p4 fw-rules tests: %d checks passed\n", checks);
    return 0;
  }
  printf("p4 fw-rules tests: %d of %d checks FAILED\n", fails, checks);
  return 1;
}
