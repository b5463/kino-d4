// Ed25519 signature verification, libsodium behind one function. Built only
// into a signed image (see this component's CMakeLists.txt). The rule for
// what is signed and when it is required is fw_rules.h's fwr_sig_check().
#ifndef KINO_FW_SIG_H
#define KINO_FW_SIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** True when `sig` (64 bytes) is a valid Ed25519 signature of `msg` under
 *  `pubkey` (32 bytes). Matches fwr_verify_fn. */
bool fw_sig_ed25519_verify(const uint8_t pubkey[32], const uint8_t sig[64], const uint8_t *msg,
                           size_t len);

#endif
