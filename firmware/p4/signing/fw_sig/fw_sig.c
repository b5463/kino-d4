#include "fw_sig.h"

#include "sodium.h"

_Static_assert(crypto_sign_ed25519_BYTES == 64, "an Ed25519 signature is 64 bytes");
_Static_assert(crypto_sign_ed25519_PUBLICKEYBYTES == 32, "an Ed25519 public key is 32 bytes");

bool fw_sig_ed25519_verify(const uint8_t pubkey[32], const uint8_t sig[64], const uint8_t *msg,
                           size_t len) {
  if (pubkey == NULL || sig == NULL || msg == NULL) return false;
  /* Verification needs no randomness and no sodium_init(). libsodium refuses
   * a non-canonical S and a small-order public key itself. */
  return crypto_sign_ed25519_verify_detached(sig, msg, (unsigned long long)len, pubkey) == 0;
}
