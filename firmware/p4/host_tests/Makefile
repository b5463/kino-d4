# Host tests for the P4 firmware. Same shape as
# firmware/components/kdp_core/host_tests: plain compiler, no framework.
#
#   make -C firmware/p4/host_tests test        # pure logic, no dependencies
#   make -C firmware/p4/host_tests test-queue  # Roll upload queue, no deps
#   make -C firmware/p4/host_tests test-meta   # JSON mappings, needs cJSON
#   make -C firmware/p4/host_tests test-net    # C6 state model + credentials
#   make -C firmware/p4/host_tests test-report # the radio seam net_hosted uses
#   make -C firmware/p4/host_tests test-qr     # QR encoder vs. reference data
#   make -C firmware/p4/host_tests test-store  # UPLOAD.JSON record, needs cJSON
#   make -C firmware/p4/host_tests test-pins   # board_d4v1.h vs the JP1 header
#   make -C firmware/p4/host_tests test-hwv    # hwv_rules.c, the validation predicates
#   make -C firmware/p4/host_tests test-bench  # bench_c6.c, the bench-only C6 reset request
#   make -C firmware/p4/host_tests test-recovery # radio_recovery.c, recovery after a C6 reset
#   make -C firmware/p4/host_tests test-sched  # cam_sched.c, shutter over background node probes
#   make -C firmware/p4/host_tests test-index  # gallery_index.c, the on-card capture order
#   make -C firmware/p4/host_tests test-faces  # faces.c, the face detector the player pins with
#   make -C firmware/p4/host_tests test-theme  # the on-glass palette's contrast and colour rules
#   make -C firmware/p4/host_tests test-config # config_store.c, two writers and a reader, needs cJSON
#   make -C firmware/p4/host_tests test-fw     # fw_rules.c, what a firmware update refuses
#   make -C firmware/p4/host_tests test-capture # capture_rules.c, which frame is believed
#   make -C firmware/p4/host_tests test-link   # link_rules.c, the camera link's reply matching
#   make -C firmware/p4/host_tests test-upload # upload_rules.c, the upload worker's decisions
#   make -C firmware/p4/host_tests test-all    # all of them
#
# Several targets because they have different dependencies, not because the
# later ones are optional:
#
#   test       pure.c has no ESP-IDF dependency at all - that is why it exists
#              as its own translation unit. Runs anywhere a C compiler does.
#
#   test-queue roll_queue.c is the Roll upload queue's state machine, held to
#              the same no-ESP-IDF rule for the same reason. It is currently
#              the ONLY proof any of the queue behaves: the C6 transport is
#              not routed on this carrier (firmware/C6_HARDWARE_MAP.md), so no
#              upload has ever run on hardware.
#
#   test-qr    qr.c has no ESP-IDF dependency either, and this is the only
#              place its correctness is established: a QR with one wrong module
#              looks right on the panel and scans on nothing. The references it
#              compares against come from the `qrcode` npm package, so the test
#              is not the encoder agreeing with itself.
#
#   test-store upload_store.c is the UPLOAD.JSON record - the on-card half of
#              the upload queue, and the only half that touches a parser. Same
#              cJSON rule as test-meta below, for the same reason: a record
#              read back through a different parser than the device uses would
#              leave exactly the gap this test exists to close. A record
#              believed when it should not be uploads a frame twice.
#
#   test-pins  board_d4v1.h is macros only, no ESP-IDF. The test compiles the
#              header plus board_d4v1_checks.h (the _Static_asserts) and checks
#              the camera/SYNC pins against the JP1 table at runtime.
#              `./test_board_pins --dump` prints the map as JSON lines for
#              packages/hardware-profiles to cross-check against.
#
#   test-meta  meta.c needs cJSON. Rather than vendor a copy that could drift
#              from the one the firmware links, this compiles against ESP-IDF's
#              own: $(IDF_PATH)/components/json/cJSON. So it runs inside the
#              espressif/idf container (where CI already builds the firmware)
#              or anywhere IDF_PATH is set. Testing the mapping against a
#              DIFFERENT cJSON than the device uses would leave exactly the
#              gap these tests exist to close.
#
# Locally, without a local IDF:
#   docker run --rm -v "$PWD:/project" -w /project/firmware/p4/host_tests \
#     espressif/idf:v5.5.1 make test-all
CC ?= cc
CFLAGS ?= -std=c99 -Wall -Wextra -Werror -O2
MAIN = ../main
# One header, so it cannot shadow ESP-IDF's real cJSON.h - see shim/esp_err.h.
SHIM = shim

IDF_PATH ?= /opt/esp/idf
CJSON_DIR ?= $(IDF_PATH)/components/json/cJSON

PURE_SRC = $(MAIN)/pure.c test_pure.c
QUEUE_SRC = $(MAIN)/roll_queue.c test_roll_queue.c
# net_link.c reaches esp_err.h and nothing else from ESP-IDF - shim/ has it,
# the same one meta.c needs. Time is injected, so there is no esp_timer here.
# Its mutex is behind __has_include("freertos/FreeRTOS.h"), and shim/ has no
# freertos/ directory on purpose: that absence is what compiles the locks out.
NET_SRC = $(MAIN)/net_link.c $(MAIN)/pure.c test_net_link.c
# The same net_link.c with a stub radio driver registered, which is the state
# machine the radio build runs. Separate from NET_SRC because test_net_link.c
# asserts what the camera reports with NO radio in the build, and that suite has
# to keep asserting exactly that, unchanged - it is what ships.
REPORT_SRC = $(MAIN)/net_link.c test_net_report.c
QR_SRC = $(MAIN)/qr.c test_qr.c
PINS_SRC = test_board_pins.c
# hwv_rules.c reaches nothing from ESP-IDF, deliberately: the conditions for
# marking a validation row must be provable with the false states fed in.
HWV_SRC = $(MAIN)/hwv_rules.c test_hwv_rules.c
# bench_c6.c is the bench-only C6 reset decision, no ESP-IDF: one pulse when
# built in, nothing when not, never a P4 restart.
BENCH_SRC = $(MAIN)/bench_c6.c test_bench_c6.c
# radio_recovery.c decides what the P4 does when the C6 goes away under a live
# link, no ESP-IDF: teardown, reset, re-enumeration, version gate, Wi-Fi,
# address - bounded, backed off, generation-guarded, never a P4 reboot.
RECOVERY_SRC = $(MAIN)/radio_recovery.c test_radio_recovery.c
# cam_sched.c decides who may start a transaction on a camera node - the
# shutter or the background probe sweep - no ESP-IDF: a real capture wins,
# a probe defers, and the only BUSY left is a capture already running.
SCHED_SRC = $(MAIN)/cam_sched.c test_cam_sched.c
# meta.c reaches capture.h -> cam_link.h -> esp_err.h, and nothing else from
# ESP-IDF. shim/ provides exactly that one header.
META_SRC = $(MAIN)/meta.c $(MAIN)/pure.c test_meta.c $(CJSON_DIR)/cJSON.c
# upload_store.c reaches nothing from ESP-IDF except cJSON - no FreeRTOS, no
# storage.h, no clock. That is the whole point of the split; see upload_store.h.
STORE_SRC = $(MAIN)/upload_store.c $(MAIN)/roll_queue.c test_upload_store.c             $(CJSON_DIR)/cJSON.c

test_pure: $(PURE_SRC) $(MAIN)/pure.h
	$(CC) $(CFLAGS) -I$(MAIN) $(PURE_SRC) -o $@

test_meta: $(META_SRC) $(MAIN)/meta.h $(MAIN)/capture.h
	$(CC) $(CFLAGS) -I$(MAIN) -I$(SHIM) -I$(CJSON_DIR) $(META_SRC) -o $@ -lm

# fsync()/fileno() are POSIX, not C99, and -std=c99 hides them. The firmware
# gets them from ESP-IDF's default gnu dialect; here they have to be asked for.
test_upload_store: $(STORE_SRC) $(MAIN)/upload_store.h $(MAIN)/roll_queue.h
	$(CC) $(CFLAGS) -D_POSIX_C_SOURCE=200809L -I$(MAIN) -I$(CJSON_DIR) $(STORE_SRC) -o $@ -lm

test_roll_queue: $(QUEUE_SRC) $(MAIN)/roll_queue.h
	$(CC) $(CFLAGS) -I$(MAIN) $(QUEUE_SRC) -o $@

test_net_link: $(NET_SRC) $(MAIN)/net_link.h $(MAIN)/pure.h
	$(CC) $(CFLAGS) -I$(MAIN) -I$(SHIM) $(NET_SRC) -o $@

test_net_report: $(REPORT_SRC) $(MAIN)/net_link.h
	$(CC) $(CFLAGS) -I$(MAIN) -I$(SHIM) $(REPORT_SRC) -o $@

test_qr: $(QR_SRC) $(MAIN)/qr.h
	$(CC) $(CFLAGS) -I$(MAIN) $(QR_SRC) -o $@

# -std=c11: board_d4v1_checks.h is _Static_assert, which is C11.
test_hwv_rules: $(HWV_SRC) $(MAIN)/hwv_rules.h
	$(CC) $(CFLAGS) -I$(MAIN) $(HWV_SRC) -o $@

test_bench_c6: $(BENCH_SRC) $(MAIN)/bench_c6.h
	$(CC) $(CFLAGS) -I$(MAIN) $(BENCH_SRC) -o $@

test_radio_recovery: $(RECOVERY_SRC) $(MAIN)/radio_recovery.h
	$(CC) $(CFLAGS) -I$(MAIN) $(RECOVERY_SRC) -o $@

test_cam_sched: $(SCHED_SRC) $(MAIN)/cam_sched.h
	$(CC) $(CFLAGS) -I$(MAIN) $(SCHED_SRC) -o $@

test_board_pins: $(PINS_SRC) $(MAIN)/board_d4v1.h $(MAIN)/board_d4v1_checks.h
	$(CC) $(filter-out -std=c99,$(CFLAGS)) -std=c11 -I$(MAIN) $(PINS_SRC) -o $@

.PHONY: test test-queue test-net test-report test-qr test-meta test-store test-pins test-hwv test-bench test-recovery test-sched test-recipes test-wav test-index test-theme test-config test-faces test-fw test-capture test-link test-upload test-all clean
test: test_pure
	./test_pure

test-queue: test_roll_queue
	./test_roll_queue

test-net: test_net_link
	./test_net_link

test-report: test_net_report
	./test_net_report

test-qr: test_qr
	./test_qr

test-meta: test_meta
	./test_meta

test-store: test_upload_store
	./test_upload_store

test-pins: test_board_pins
	./test_board_pins

test-hwv: test_hwv_rules
	./test_hwv_rules

test-bench: test_bench_c6
	./test_bench_c6

test-recovery: test_radio_recovery
	./test_radio_recovery

test-sched: test_cam_sched
	./test_cam_sched

test-all: test test-queue test-net test-report test-qr test-meta test-store test-pins test-hwv test-bench test-recovery test-sched test-recipes test-wav test-index test-theme test-config test-faces test-fw test-capture test-link test-upload test-focus

clean:
	rm -f test_pure test_roll_queue test_net_link test_net_report test_qr test_meta test_upload_store test_board_pins test_hwv_rules test_bench_c6 test_radio_recovery test_cam_sched test_recipe_rules test_wav_probe test_gallery_index test_theme test_config_store test_faces test_fw_rules test_capture_rules test_link_rules test_upload_rules test_lens_focus_rules

# recipe_rules.c is the look validator: cJSON only, no ESP-IDF. Same container
# rule as test-meta, for the same reason - it must agree with the cJSON the
# device links, because a look Studio accepts and the camera refuses is the
# failure this test exists to prevent.
RECIPES_SRC = $(MAIN)/recipe_rules.c test_recipe_rules.c $(CJSON_DIR)/cJSON.c

test_recipe_rules: $(RECIPES_SRC) $(MAIN)/recipe_rules.h
	$(CC) $(CFLAGS) -I$(MAIN) -I$(CJSON_DIR) $(RECIPES_SRC) -o $@

test-recipes: test_recipe_rules
	./test_recipe_rules

# wav_probe.c reads a RIFF/WAVE header. Pure C, runs anywhere.
WAV_SRC = $(MAIN)/wav_probe.c test_wav_probe.c

test_wav_probe: $(WAV_SRC) $(MAIN)/wav_probe.h
	$(CC) $(CFLAGS) -I$(MAIN) $(WAV_SRC) -o $@

test-wav: test_wav_probe
	./test_wav_probe

# gallery_index.c is the on-card order index the gallery reads instead of ~500
# META.JSON files. No ESP-IDF and no cJSON - it is a text file by design, so
# this is a plain target and not a container one. It runs here because the file
# lives on a removable card: every name it hands back is snprintf'd into a path
# and opened, and a truncated or hand-edited index must be rejected rather than
# half-believed. The power-cut case (a header count that disagrees with the
# lines present) can only be tested here, because it only happens when the
# device has stopped.
INDEX_SRC = $(MAIN)/gallery_index.c test_gallery_index.c
# faces.c has no ESP-IDF dependency either. The test reads the real cascade
# from packages/media/assets, the one copy the firmware embeds and Studio
# fetches, so run it from this directory.
FACES_SRC = $(MAIN)/faces.c test_faces.c

test_gallery_index: $(INDEX_SRC) $(MAIN)/gallery_index.h
	$(CC) $(CFLAGS) -I$(MAIN) $(INDEX_SRC) -o $@

test_faces: $(FACES_SRC) $(MAIN)/faces.h
	$(CC) $(CFLAGS) -I$(MAIN) $(FACES_SRC) -o $@

test-faces: test_faces
	./test_faces

test-index: test_gallery_index
	./test_gallery_index

# The on-glass palette (ui_theme.h + the generated ui_palette.h), measured with
# ui.c's own rel_lum(): every K_PAIRS pair per launch shade, the launch arc's
# floors, no yellow, code-neutral greys, no shade on a palette code. Headers
# only, no ESP-IDF.
THEME_SRC = test_theme.c

test_theme: $(THEME_SRC) $(MAIN)/ui_theme.h $(MAIN)/ui_palette.h
	$(CC) $(CFLAGS) -I$(MAIN) $(THEME_SRC) -o $@ -lm

test-theme: test_theme
	./test_theme

# config_store.c, the settings document, against two writer threads and a
# reader (#242): saves commit in revision order, GET_CONFIG's snapshot is
# always a whole document, config_flush() writes nothing while saves are
# immediate. Real config_store.c, meta.c and pure.c over the container's cJSON.
#
# shim_config/ has its own esp_err.h, a pthread-backed freertos/semphr.h and
# an nvs.h the test implements. Its own directory, not shim/: shim/ must have
# no freertos/ directory, because net_link.c compiles its locks out when
# freertos/FreeRTOS.h is absent and test_net_link asserts that build.
# host_compat.h is force-included for strlcpy, which ESP-IDF's newlib has and
# not every host libc does.
CONFIG_SHIM = shim_config
CONFIG_SRC = $(MAIN)/config_store.c $(MAIN)/meta.c $(MAIN)/pure.c test_config_store.c              $(CJSON_DIR)/cJSON.c

test_config_store: $(CONFIG_SRC) $(MAIN)/config_store.h $(wildcard $(CONFIG_SHIM)/*.h)
	$(CC) $(CFLAGS) -D_POSIX_C_SOURCE=200809L -include $(CONFIG_SHIM)/host_compat.h 	  -I$(MAIN) -I$(CONFIG_SHIM) -I$(CJSON_DIR) $(CONFIG_SRC) -o $@ -lm -lpthread

test-config: test_config_store
	./test_config_store

# The rules modules: decisions lifted out of fw_update.c, capture.c, cam_link.c
# and upload_queue.c, which cannot run off the device. No ESP-IDF, no cJSON.
FW_SRC = $(MAIN)/fw_rules.c test_fw_rules.c
# -std=c11: capture_rules.h holds a _Static_assert on the chunk budget.
CAPTURE_SRC = $(MAIN)/capture_rules.c test_capture_rules.c
LINK_SRC = $(MAIN)/link_rules.c test_link_rules.c
UPLOAD_SRC = $(MAIN)/upload_rules.c $(MAIN)/roll_queue.c test_upload_rules.c

test_fw_rules: $(FW_SRC) $(MAIN)/fw_rules.h
	$(CC) $(CFLAGS) -I$(MAIN) $(FW_SRC) -o $@

test_capture_rules: $(CAPTURE_SRC) $(MAIN)/capture_rules.h
	$(CC) $(filter-out -std=c99,$(CFLAGS)) -std=c11 -I$(MAIN) $(CAPTURE_SRC) -o $@

test_link_rules: $(LINK_SRC) $(MAIN)/link_rules.h
	$(CC) $(CFLAGS) -I$(MAIN) $(LINK_SRC) -o $@

test_upload_rules: $(UPLOAD_SRC) $(MAIN)/upload_rules.h $(MAIN)/roll_queue.h
	$(CC) $(CFLAGS) -I$(MAIN) $(UPLOAD_SRC) -o $@

test-fw: test_fw_rules
	./test_fw_rules

test-capture: test_capture_rules
	./test_capture_rules

test-link: test_link_rules
	./test_link_rules

test-upload: test_upload_rules
	./test_upload_rules

# lens_focus_rules.h is header-only: the focus mode names, the node-to-contract
# state and position maps, and the median the lenses are parked on (#319).
test_lens_focus_rules: test_lens_focus_rules.c $(MAIN)/lens_focus_rules.h
	$(CC) $(CFLAGS) -I$(MAIN) test_lens_focus_rules.c -o $@

.PHONY: test-focus
test-focus: test_lens_focus_rules
	./test_lens_focus_rules
