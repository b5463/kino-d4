# The default build. No radio source, no esp_hosted, no esp_wifi_remote, and no
# pin driven toward the C6 — see firmware/p4/main/net_hosted.h for why that is a
# safety property and not an omission.
set(kino_srcs
  "main.c" "usb_link.c" "storage.c" "cam_link.c" "kdp_server.c" "hardware_validation.c"
    "kdp_server_tx.c" "kdp_cmd_bench.c" "kdp_cmd_camera.c" "kdp_cmd_camera_test.c" "kdp_cmd_focus.c" "lens_focus.c"
    "kdp_cmd_config.c" "kdp_cmd_device.c" "kdp_cmd_diag.c" "kdp_cmd_fw.c" "kdp_cmd_media.c"
    "kdp_cmd_network.c" "kdp_cmd_soak.c" "kdp_media_store.c"
    "hwv_rules.c"
  "klog.c" "display.c" "touch.c" "ui.c" "gfx.c" "board_i2c.c"
  "audio.c" "config_store.c" "power.c" "lid.c" "viewfinder.c" "buttons.c" "clock.c" "capture.c"
  "pure.c" "faces.c" "taskmon.c" "meta.c" "thumb.c" "gallery.c" "gallery_index.c" "net_link.c"
    "wifi_creds.c"
  "roll_queue.c" "upload_queue.c" "upload_store.c" "roll_state.c" "kdp_net.c" "qr.c"
  "roll_api.c" "roll_client.c" "roll_pair.c" "bench_c6.c" "radio_recovery.c" "cam_sched.c"
  "kdp_recipes.c" "kdp_sounds.c" "kdp_ui.c" "recipe_rules.c" "wav_probe.c" "isr_watch.c"
  "fw_update.c" "maint.c" "safe_mode.c" "factory_reset.c" "storage_watch.c"
  # Decisions with no ESP-IDF in them, each held by a host suite.
  "fw_rules.c" "capture_rules.c" "link_rules.c" "upload_rules.c")

set(kino_reqs kdp_core node_link json nvs_flash fatfs sdmmc esp_driver_sdmmc
              esp_driver_uart esp_driver_usb_serial_jtag esp_driver_tsens esp_timer
              esp_driver_gptimer
              esp_lcd esp_driver_gpio esp_lcd_st7701 esp_lcd_touch_gt911 esp_driver_i2c
              esp_driver_i2s esp_codec_dev esp_driver_ppa esp_driver_jpeg esp_mm
  espcoredump # the last panic, read from the coredump partition at boot (main.c)
  esp_app_format # esp_app_get_elf_sha256, to tell whose dump the coredump is (main.c)
  app_update esp_partition mbedtls # firmware update: OTA slots and the image hash (fw_update.c)
)

# The radio variant:
#
#   idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.radio" build
#
# The switch is read from SDKCONFIG_DEFAULTS rather than from CONFIG_ESP_HOSTED,
# and that is not a shortcut. ESP-IDF processes a component's CMakeLists twice —
# once to expand REQUIRES, once to build — and CONFIG_* is not populated in the
# first pass. A `if(CONFIG_ESP_HOSTED)` around `list(APPEND kino_reqs ...)`
# therefore compiles the radio sources with NONE of their include directories:
# measured, and it presents as `esp_crt_bundle.h: No such file or directory`
# with every other component resolving fine. SDKCONFIG_DEFAULTS is a cache
# variable and is visible in both passes.
#
# The two are cross-checked after registration, so a build that sets one and not
# the other fails loudly instead of half-linking.
set(KINO_RADIO_BUILD 0)
if(SDKCONFIG_DEFAULTS MATCHES "sdkconfig\.radio")
  set(KINO_RADIO_BUILD 1)
endif()

# The signed variant:
#
#   idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.radio;<path>/sdkconfig.signed" build
#
# The fragment sets CONFIG_KINO_FW_SIGN_PUBKEY (scripts/kino-fw-keygen.mjs
# writes one beside the key it makes). Read from SDKCONFIG_DEFAULTS for the
# reason given above for the radio: fw_sig must be in REQUIRES in the first
# pass. Cross-checked against the Kconfig value after registration.
set(KINO_SIGNED_BUILD 0)
if(SDKCONFIG_DEFAULTS MATCHES "sdkconfig\\.signed")
  set(KINO_SIGNED_BUILD 1)
  list(APPEND kino_reqs fw_sig)
endif()

# `esp_wifi_remote` is NOT a REQUIRES name — requiring it fails with "Failed to
# resolve component". It is a managed dependency in idf_component.yml and it
# provides `esp_wifi` for targets with no radio of their own, which is why
# esp_wifi is what appears below. Espressif's own combined example does the same
# thing (REQUIRES fatfs esp_wifi, deps in idf_component.yml).
if(KINO_RADIO_BUILD)
  list(APPEND kino_srcs "net_hosted.c" "net_wifi.c" "net_time.c" "roll_http.c")
  list(APPEND kino_reqs esp_hosted esp_wifi esp_netif esp_event lwip
                        esp_http_client esp-tls mbedtls)
endif()

# The eleven factory looks, compiled into the image as a NUL-terminated blob
# (EMBED_TXTFILES, not EMBED_FILES) so kdp_recipes.c hands the symbol straight
# to cJSON_Parse. It is a data file rather than a C table because
# packages/test-fixtures/src/factoryRecipes.ts is the other copy and a vitest
# deep-compares the two: a JSON document can be compared, a C initialiser
# cannot.
#
# The face cascade the wigglegram player pins its subject with (faces.c,
# #230): Nenad Markus's pico facefinder, MIT, 240 KB of flash. Read from the
# one copy under packages/media/assets so the camera and Studio find the same
# faces; the symbol is _binary_facefinder_start/_end. THIRD_PARTY_NOTICES.md
# says whose it is.
idf_component_register(SRCS ${kino_srcs} INCLUDE_DIRS "." REQUIRES ${kino_reqs}
                       EMBED_TXTFILES "factory_recipes.json"
                       EMBED_FILES "${CMAKE_CURRENT_LIST_DIR}/../../../packages/media/assets/facefinder")

# The partition table must be OURS, and a stale sdkconfig is how it stops being.
#
# sdkconfig.defaults sets CONFIG_PARTITION_TABLE_CUSTOM=y with partitions.csv
# (issue #143). But a project sdkconfig already on disk WINS over the defaults
# file, so a checkout whose sdkconfig predates that change keeps building the
# built-in SINGLE_APP_LARGE table - silently, with a normal-looking build and a
# flash layout the firmware does not expect. This checkout was in exactly that
# state when the audit found it.
#
# Same idiom and the same reason as the radio guards below: fail the configure
# rather than ship a plausible wrong image. CONFIG_* is only populated in the
# build pass, which is why this sits after idf_component_register - the
# expansion pass returns inside that call and never reaches here.
if(NOT CONFIG_PARTITION_TABLE_CUSTOM)
  message(FATAL_ERROR
          "CONFIG_PARTITION_TABLE_CUSTOM is not set, so this build would use "
          "ESP-IDF's built-in table instead of firmware/p4/partitions.csv. An "
          "sdkconfig from before issue #143 is the usual cause: delete "
          "firmware/p4/sdkconfig and build again so sdkconfig.defaults is read.")
endif()

# App rollback, same failure mode (#242). sdkconfig.defaults sets it, a stale
# sdkconfig can still have it off, and an image built that way boots an update
# straight to VALID: a bad image written over KDP can no longer be rolled
# back. 16 of 21 local build dirs were in that state when the audit counted.
if(NOT CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE)
  message(FATAL_ERROR
          "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE is not set, so an update "
          "written over KDP could not be rolled back. Delete the build's "
          "sdkconfig and build again so sdkconfig.defaults is read.")
endif()

# The coredump partition is written only when the panic handler is told to.
# Off, a crash after an update leaves nothing to read back (main.c reads the
# last dump at boot).
if(NOT CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH)
  message(FATAL_ERROR
          "CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH is not set, so a panic is not "
          "recorded. Delete the build's sdkconfig and build again so "
          "sdkconfig.defaults is read.")
endif()

# Image signing: the fragment and the key must agree, both ways. A key with no
# verifier would be an image that reports signed and checks nothing; a
# verifier with no key would refuse every update.
string(LENGTH "${CONFIG_KINO_FW_SIGN_PUBKEY}" kino_pubkey_len)
string(LENGTH "${CONFIG_KINO_FW_SIGN_PUBKEY_NEXT}" kino_pubkey_next_len)
if(KINO_SIGNED_BUILD)
  if(NOT kino_pubkey_len EQUAL 64 OR NOT CONFIG_KINO_FW_SIGN_PUBKEY MATCHES "^[0-9a-fA-F]+$")
    message(FATAL_ERROR
            "sdkconfig.signed was named but CONFIG_KINO_FW_SIGN_PUBKEY is not 64 hex "
            "characters. Check the fragment and delete the build's sdkconfig.")
  endif()
  if(NOT kino_pubkey_next_len EQUAL 0 AND
     (NOT kino_pubkey_next_len EQUAL 64 OR
      NOT CONFIG_KINO_FW_SIGN_PUBKEY_NEXT MATCHES "^[0-9a-fA-F]+$"))
    message(FATAL_ERROR
            "CONFIG_KINO_FW_SIGN_PUBKEY_NEXT must be empty or 64 hex characters.")
  endif()
  target_compile_definitions(${COMPONENT_LIB} PRIVATE KINO_FW_SIGNING=1)
  message(STATUS "KINO: signed image, updates need an Ed25519 signature")
elseif(NOT kino_pubkey_len EQUAL 0 OR NOT kino_pubkey_next_len EQUAL 0)
  message(FATAL_ERROR
          "CONFIG_KINO_FW_SIGN_PUBKEY is set but no sdkconfig.signed fragment is in "
          "SDKCONFIG_DEFAULTS, so the verifier is not in this build. Name the "
          "fragment, or delete the build's sdkconfig.")
endif()

if(KINO_RADIO_BUILD)
  # The two halves of the opt-in must agree. Failing here beats discovering it
  # as a link error, or worse as a radio build with no radio in it.
  if(NOT CONFIG_ESP_HOSTED)
    message(FATAL_ERROR
            "sdkconfig.radio was named but CONFIG_ESP_HOSTED is not y. "
            "Check SDKCONFIG_DEFAULTS and delete build/ before retrying.")
  endif()

  # One derived symbol, so no source file has to know the component's name and
  # net_link.c stays free of sdkconfig.h — it is host-tested and must build
  # against nothing but shim/esp_err.h.
  target_compile_definitions(${COMPONENT_LIB} PRIVATE KINO_RADIO=1)

  # Where the Roll API is. No default: this repository records no public KINO
  # API hostname, and a plausible wrong one compiled into a binary is worse than
  # a refusal that says the address is missing.
  #
  #   idf.py -DKINO_ROLL_API_BASE=https://... -DSDKCONFIG_DEFAULTS=... build
  if(KINO_ROLL_API_BASE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
                               KINO_ROLL_API_BASE="${KINO_ROLL_API_BASE}")
  endif()
  # Whether an `http://` Roll API base is accepted. The default in
  # roll_http.c is 0 - https only - because `network.apiBase` lives in NVS and
  # survives a reflash, so a permissive default ships on any unit that was
  # ever benched, with the device bearer token in cleartext.
  #
  # This define was documented in roll_http.c and forwarded by nothing, so the
  # header default was the only value any build could have. A LAN bench has no
  # certificate and must opt in by hand:
  #
  #   idf.py -DKINO_ALLOW_HTTP_API_BASE=1 ... build
  if(KINO_ALLOW_HTTP_API_BASE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
                               KINO_ALLOW_HTTP_API_BASE=1)
    message(WARNING
            "KINO_ALLOW_HTTP_API_BASE=1: this image will accept an http:// "
            "Roll API base and send the device bearer token in cleartext. "
            "Bench builds only.")
  endif()

  if(KINO_SNTP_SERVER)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
                               KINO_SNTP_SERVER="${KINO_SNTP_SERVER}")
  endif()

  # Bench only: hold the C6 enable long enough to read on a multimeter.
  #
  # The product asserts EN for EN_HOLD_MS (20 ms), which is correct for the
  # chip and invisible to a meter. Setting this runs a few slow, announced
  # assert/release cycles before the real bring-up so the CHIP_PU transition
  # can be observed by hand. It changes no product timing: leave it unset and
  # not one instruction of it is compiled.
  #
  #   idf.py -DKINO_C6_EN_BENCH_MS=3000 ... build
  if(KINO_C6_EN_BENCH_MS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE
                               KINO_C6_EN_BENCH_MS=${KINO_C6_EN_BENCH_MS})
  endif()

  # Bench only: the coprocessor-recovery image. One announced GPIO54 pulse so
  # the operator can hold C6_IO9 low across it, then the P4 leaves the C6
  # alone entirely - no SDIO, no ESP-Hosted, no second reset. Unset, not one
  # instruction of it is compiled.
  #
  #   idf.py -DKINO_C6_RECOVERY=1 ... build
  # Bench only: a KDP command (C6_RESET_BENCH, 0x4d) that pulses the C6 enable
  # line once and leaves the P4 running, so the upload queue can be watched
  # surviving a radio reboot (ROLL-C test 3). Unset, the command is refused
  # with UNSUPPORTED_COMMAND and the pulse is not compiled.
  #
  #   idf.py -DKINO_C6_RESET_BENCH=1 ... build
  if(KINO_C6_RESET_BENCH)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE KINO_C6_RESET_BENCH=1)
  endif()

  if(KINO_C6_RECOVERY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE KINO_C6_RECOVERY=1)
  endif()
elseif(CONFIG_ESP_HOSTED)
  # The other direction, and the dangerous one: ESP-Hosted enabled without the
  # fragment means the component's constructor drives GPIO14-19 and GPIO54
  # before app_main() while none of this firmware's radio code is even compiled.
  message(FATAL_ERROR
          "CONFIG_ESP_HOSTED is y but sdkconfig.radio was not used. That build "
          "would drive the C6 pins with no driver behind them. See "
          "firmware/C6_BRINGUP.md step 4.")
endif()

# Bench switch: the interrupt-blackout watch (#158, isr_watch.c). A gptimer
# firing every 1000 us with a handler that is deliberately NOT IRAM-safe -
# that is the whole measurement - so it adds ~1,000 interrupts per second to
# the exact budget #158 exists to protect. capture.c armed it unconditionally,
# in every image, including the ones whose link timing it perturbs.
#
#   idf.py -DKINO_ISR_WATCH=1 ... build
#
# Unset, isr_watch_init() is never called: no timer, no ISR, and
# isr_watch_take() reports zero gaps.
if(KINO_ISR_WATCH)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE KINO_ISR_WATCH=1)
endif()

# Bench switches: what the UI costs to draw, in the log ring at boot (#177).
#
#   idf.py -DUI_BOOT_BENCH=1 ... build      record and tile-replay time of each
#                                           menu destination and an open move
#   idf.py -DUI_DRAW_PROFILE=1 ... build    the same, plus the time per display-
#                                           list op type (dl_profile in ui.c)
#
# UI_DRAW_PROFILE turns UI_BOOT_BENCH on: the profile lines are printed from
# the boot bench and nowhere else. Both were #ifndef defaults in ui.c with no
# forward here, so neither could be set from idf.py. Off, not one instruction
# of either is compiled.
if(UI_BOOT_BENCH OR UI_DRAW_PROFILE)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE UI_BOOT_BENCH=1)
endif()
if(UI_DRAW_PROFILE)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE UI_DRAW_PROFILE=1)
endif()

file(READ "${CMAKE_CURRENT_LIST_DIR}/../../VERSION" KINO_FW_VERSION)
string(STRIP "${KINO_FW_VERSION}" KINO_FW_VERSION)
# file(READ) happens at configure time and nothing re-ran the configure when
# only VERSION changed, so an existing build dir kept the old string - the
# 0.4.12 bench flash reported 0.4.11 with 0.4.12's code inside. This makes a
# VERSION edit re-run the configure like any source edit re-runs the compile.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_LIST_DIR}/../../VERSION")
target_compile_definitions(${COMPONENT_LIB} PRIVATE KINO_FW_VERSION="${KINO_FW_VERSION}")

# Our own code compiles clean, and stays that way: a warning here is a build
# failure rather than a line in a log nobody reads. Three of the defects the
# September hygiene pass removed had been in every build log for days - two
# dead functions and a NUL byte in a literal - because nothing failed on them.
# Scoped to this component on purpose: managed_components is not ours to fix.
target_compile_options(${COMPONENT_LIB} PRIVATE -Werror)

