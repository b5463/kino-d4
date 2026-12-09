# KINO Twin's device screen: the P4 firmware's own ui.c, compiled to
# WebAssembly and stepped from the browser.
#
#   make WASI_SDK=/path/to/wasi-sdk-34.0-arm64-macos        -> kino-ui.wasm
#
# One artifact. There were two, because the menu used to be six tiles of
# Windows 98 shell artwork that could not be redistributed - so the public
# build got stand-in icons and anyone with the real files got a second wasm.
# The interface no longer has any baked artwork in it at all, and the variant
# went with it.
#
# Same idea as ../host_preview: ui.c is #included by twin_ui.c so its static
# drawing functions and module state are reachable without adding test hooks
# to the firmware, and qr.c and pure.c are compiled for real. The difference is what happens around draw_screen(): the harness
# steps ui_pass() (ui.c's loop body) once per host tick, feeds it a touch
# point and the simulator's state, and hands every frame it presents back to
# the page with the virtual time it was presented at.
#
# Toolchain: wasi-sdk (https://github.com/WebAssembly/wasi-sdk/releases),
# pinned in ../../../scripts/bake-twin-ui.mjs, which is how the artifact in
# apps/twin is (re)built and checked.
WASI_SDK ?= $(error set WASI_SDK to a wasi-sdk root, e.g. WASI_SDK=$$HOME/wasi-sdk-34.0-arm64-macos)
# Quoted: the checkout path may contain spaces (a scratch workspace does).
CC := "$(WASI_SDK)/bin/clang"

MAIN := ../main
KDP_CORE := ../../components/kdp_core/include
HOST_SHIM := ../host_preview/shim
VERSION := $(shell tr -d '\r\n' < ../../VERSION)

# -DKINO_RADIO=1: the Twin rehearses the image that ships, and the STATUS row
# for a Roll with no server is behind that flag (#198, #203).
CFLAGS := --target=wasm32-wasip1 -O2 -std=gnu11 -Wall -Wno-unused-function \
	-DKINO_RADIO=1 \
          -mexec-model=reactor \
          -I shim -I $(HOST_SHIM) -I $(MAIN) -I $(KDP_CORE) \
          -DKINO_FW_VERSION=\"$(VERSION)\" -DKINO_TWIN_UI=1
# The canvas, a snapshot for dissolves, the frame ring and the gallery tiles
# are the bulk of the memory; 64 MB leaves room for the photograph frames.
LDFLAGS := -Wl,--no-entry -Wl,--initial-memory=33554432 -Wl,--max-memory=134217728 -Wl,--export=__heap_base -lm

SRCS := twin_ui.c $(MAIN)/qr.c $(MAIN)/pure.c $(MAIN)/faces.c
DEPS := $(SRCS) $(MAIN)/ui.c $(wildcard $(MAIN)/ui_*.inc.c) $(MAIN)/ui.h \
        $(MAIN)/ui_font.h $(MAIN)/ui_mark_odd_jobs.h \
        $(MAIN)/ui_theme.h $(MAIN)/ui_palette.h $(MAIN)/ui_motion.h \
        $(MAIN)/conditions.h $(MAIN)/calibrate.h \
        $(MAIN)/meta.h $(MAIN)/qr.h $(MAIN)/net_link.h \
        $(MAIN)/wifi_creds.h $(MAIN)/roll_state.h $(MAIN)/upload_queue.h \
        $(MAIN)/roll_queue.h $(MAIN)/gallery.h $(MAIN)/audio.h \
        $(MAIN)/kdp_server.h $(MAIN)/kdp_recipes.h $(MAIN)/pure.h \
        $(MAIN)/fw_update.h $(MAIN)/maint.h \
        $(KDP_CORE)/kdp/protocol.h \
        $(wildcard shim/*.h shim/freertos/*.h) Makefile ../../VERSION

kino-ui.wasm: $(DEPS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(SRCS)

clean:
	rm -f kino-ui.wasm

.PHONY: clean
