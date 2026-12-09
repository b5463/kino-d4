# Ed25519 verification for signed firmware updates (docs/RELEASE_TRUST.md).
#
# This directory is outside ../components on purpose: it is added to the build
# only when SDKCONFIG_DEFAULTS names an sdkconfig.signed fragment
# (firmware/p4/CMakeLists.txt). A default build never sees this manifest, so
# it fetches nothing and its dependencies.lock does not change.
#
# The verifier is libsodium's, from Espressif's registry component. ESP-IDF
# 5.5.1 itself ships no Ed25519: its mbedTLS 3.6.4 has Curve25519 for ECDH
# only, and no EdDSA.
idf_component_register(SRCS "fw_sig.c" INCLUDE_DIRS "include" PRIV_REQUIRES libsodium)
target_compile_options(${COMPONENT_LIB} PRIVATE -Werror)
