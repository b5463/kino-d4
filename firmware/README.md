# KINO D4 firmware

Production firmware for the KINO D4 camera: one ESP32-P4 main controller
(`p4/`), one ESP32-S3 binary shared by all four camera nodes (`camnode/`), and
the ESP32-C6 radio coprocessor image (`c6/`).
The P4 and the camera node implement the contract in [`firmware-contract/`](../firmware-contract/README.md).
The version is in [`VERSION`](VERSION); body and node images carry the same
number. The bench record is [`HARDWARE_VALIDATION.md`](HARDWARE_VALIDATION.md).
The screen spec is [`UI_DIRECTION.md`](UI_DIRECTION.md) and every line the
screen says is in [`../docs/DEVICE_COPY.md`](../docs/DEVICE_COPY.md).

The bench unit is KD4-D121BC: the P4 module on the D1 dev carrier with four
XIAO nodes in sockets ([`../hardware/README.md`](../hardware/README.md)).
Bench tools that talk KDP to it (`npm run bench`, `bench:ui`, `bench:mem`,
`scripts/kino-fw-update.mjs`) are in [`../scripts/`](../scripts/).

Dated records, not current state, are under [`docs/history/`](docs/history/):
the original tree plan ([`FIRMWARE_START_PLAN.md`](docs/history/FIRMWARE_START_PLAN.md))
and Milestone 1B, which is closed: its plan
([`MILESTONE_1B_PLAN.md`](docs/history/MILESTONE_1B_PLAN.md)), bench procedure
([`BENCH_M1B.md`](docs/history/BENCH_M1B.md)) and report
([`MILESTONE_1B_REPORT.md`](docs/history/MILESTONE_1B_REPORT.md)).
[`FIRMWARE_ROADMAP.md`](docs/history/FIRMWARE_ROADMAP.md) is a historical plan from 0.3.0.

## Layout

| Path | Contents |
|---|---|
| `components/kdp_core/` | Portable C99 KDP framing: CRC-32, encoder, stream decoder. No ESP-IDF dependency |
| `components/kdp_core/host_tests/` | Contract-fixture tests, run under plain gcc |
| `p4/host_tests/` | 22 host test binaries for P4 logic that needs no board, among them pure helpers, the Roll upload queue, the C6 state model, the radio report seam, the QR encoder, the META.JSON and UPLOAD.JSON mappings, `board_d4v1.h` against the measured JP1 header, the hardware-validation predicates and the rules modules below. The Makefile header lists every target. To recount, count the prerequisites of `test-all`: `grep '^test-all:' firmware/p4/host_tests/Makefile \| tr ' ' '\n' \| grep -vc ':'` |
| `camnode/host_tests/` | Two host test binaries, `test_node_fw_rules` and `test_node_photo_rules`: `make -C firmware/camnode/host_tests test` |
| `p4/host_preview/` | Renders the P4's UI screens to PPM on the host, so layout and the QR can be looked at without a panel. The screen renders in the root README come from it |
| `components/node_link/` | P4↔XIAO command namespace on the same framing |
| `p4/main/ui.c` + `ui_*.inc.c` | The device UI, one translation unit: `ui.c` includes the parts in order. A screen lives in `ui_screen_<name>.inc.c`; the part list is in [`UI_DIRECTION.md`](UI_DIRECTION.md) |
| `p4/` | ESP-IDF app, target `esp32p4` — Guition JC4880P443C-I-W |
| `camnode/` | ESP-IDF app, target `esp32s3` — XIAO ESP32-S3 Sense |
| `c6/` | ESP-IDF app, target `esp32c6` — the radio coprocessor on the Guition carrier. Espressif's official ESP-Hosted coprocessor image, not KINO networking code: the C6 is a radio, not a second application brain. Flashed and running on `KD4-D121BC` since 2026-08-29 — read [`c6/README.md`](c6/README.md) before writing C6 flash on any other board |
| `uvc-preview/` | Bench tool, target `esp32s3` — makes one XIAO a USB webcam so a camera module can be judged before any harness exists. Never ships in a camera |
| `VERSION` | The firmware version, checked by `npm run version:check` |
| `C6_HARDWARE_MAP.md` | The P4↔C6 routing, its evidence chain, and what is still unmeasured |
| `C6_BRINGUP.md` | The order to bring the radio up in, and the recovery drills that get skipped |

### Rules modules

Decisions lifted out of code that only runs on the board. Each module has no ESP-IDF dependency; the caller does the I/O and asks the module. A change to one of these decisions goes into the module and its host test, not into the caller.

| Module | Decides | Caller | Host test |
|---|---|---|---|
| `p4/main/capture_rules.c` | Whether a node's frame is believed, when a chunk is read again (250 ms per read, 4 retries, 12 s per frame), what a set of frames adds up to | `capture.c` | `p4/host_tests/test_capture_rules.c` (`make test-capture`) |
| `p4/main/link_rules.c` | Which received frame is the awaited reply, what a finished request amounts to, when a silent channel's UART driver is reinstalled, the order baud rates are tried to find a node | `cam_link.c` | `p4/host_tests/test_link_rules.c` (`make test-link`) |
| `p4/main/fw_rules.c` | What `FW_BEGIN`, `FW_CHUNK` and `FW_END` refuse, how a host chunk is cut for a node, when a restarted node is back or lost, what an image signature must say | `fw_update.c` | `p4/host_tests/test_fw_rules.c` (`make test-fw`) |
| `p4/main/upload_rules.c` | When the upload worker runs, how long a job waits before its next try, which parked job leaves the RAM window, what a step's reply says about the server. Per-job steps are `roll_queue.c` | `upload_queue.c` | `p4/host_tests/test_upload_rules.c` (`make test-upload`) |
| `p4/main/hwv_rules.c` | When a hardware-validation row may be marked VALIDATED: the evidence that separates the thing itself from a step near it | `net_wifi.c`, `net_time.c`, `net_hosted.c`, `roll_client.c`, `roll_http.c`, `upload_queue.c` | `p4/host_tests/test_hwv_rules.c` (`make test-hwv`) |
| `p4/main/recipe_rules.c` | What a look document must pass before the camera stores it; the same cases as Studio and the mock | `kdp_recipes.c` | `p4/host_tests/test_recipe_rules.c` (`make test-recipes`, cJSON, IDF container) |
| `camnode/main/node_fw_rules.c` | What the node's `FW_BEGIN`, `FW_CHUNK` and `FW_END` refuse, which repeated chunk is acknowledged without a second write, when an idle session (60 s) is dropped | `node_fw.c` | `camnode/host_tests/test_node_fw_rules.c` (`make -C firmware/camnode/host_tests test`) |
| `camnode/main/node_photo_rules.c` | How much coarser than asked a photograph is taken (steps of 2 and 6, at most 20, against 384 KB and 512 KB), and how long after an encoding change a photograph may start (130 ms) | `node_capture.c` | `camnode/host_tests/test_node_photo_rules.c` (same command) |

Pin maps live in exactly two files: `p4/main/board_d4v1.h` and
`camnode/main/board_xiao_s3.h`. (`p4/main/kino_carrier_a02.h` is an unused
reference for the A0.2 carrier, which was never ordered; nothing includes it.) `c6/` declares none — the C6's SDIO slave pads
are fixed in silicon and its own transport config comes from the ESP-Hosted
component, so a second copy would only be somewhere to drift. `uvc-preview` includes the latter rather than
declaring pins of its own — a bench tool that disagreed with the product
firmware about a GPIO would be worse than no bench tool. Assignments are PROVISIONAL until issue #2
locks them electrically.

## Build

Toolchain: ESP-IDF v5.5.1. Building needs no local install — the Docker image
is the canonical build environment (run from the repo root):

```
docker run --rm -v "$PWD:/project" -w /project/firmware/p4      espressif/idf:v5.5.1 idf.py build
docker run --rm -v "$PWD:/project" -w /project/firmware/camnode espressif/idf:v5.5.1 idf.py build

# The radio coprocessor image. Flashed and running on KD4-D121BC since
# 2026-08-29 — see the table above and c6/README.md. Read c6/README.md before
# writing C6 flash on any OTHER board: the module's flash size is not known
# for every carrier, and an oversized FLASHSIZE flashes and then fails to boot.
docker run --rm -v "$PWD:/project" -w /project/firmware/c6      espressif/idf:v5.5.1 idf.py build

# Bench tool, same container (see uvc-preview/README.md before flashing it: the
# USB-C port becomes a webcam, so reflashing needs BOOT + RESET).
docker run --rm -v "$PWD:/project" -w /project/firmware/uvc-preview espressif/idf:v5.5.1 idf.py build
```

On Linux add `--user "$(id -u):$(id -g)"` or `build/` ends up root-owned.
Add `-e IDF_COMPONENT_CHECK_NEW_VERSION=0` for the P4: the component
manager's new-version check reads the newest esp_hosted manifest, whose
rules need Kconfig symbols the pinned 3.0.6 lacks, and the configure step
then runs twice and rewrites `dependencies.lock` with local paths. CI sets
the variable; `main/Kconfig.projbuild` carries a build that forgot it. Never
commit a lock with `type: local` entries.
Studio can drive the same build through `npm run firmware:daemon`
(docs/FIRMWARE_BUILDER.md).

`p4` and `camnode` build at `-O2` (`CONFIG_COMPILER_OPTIMIZATION_PERF`). For a
debugger-friendly `-Og` image add the overlay; nothing else differs:

```
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.debug" build
```

A `sdkconfig` generated before firmware 0.4.2 keeps `-Og` until it is
regenerated (`idf.py fullclean`, or delete `sdkconfig`). Timing measured on a
debug build is not product timing; say which one a bench record came from. The
same applies to the partition table: a `sdkconfig` generated before 0.4.9 still
selects the old built-in single-app table. Since 0.4.10 the build refuses that
state (`CONFIG_PARTITION_TABLE_CUSTOM` guard in `p4/main/CMakeLists.txt`)
instead of silently putting the app in a `factory` partition. Delete
`sdkconfig` after pulling the repartition and rebuild.

`camnode` pulls `espressif/esp32-camera` (pinned 2.1.7, resolved versions in
the committed `dependencies.lock`) from the component registry on first build
(network required once; `managed_components/` is git-ignored).

## Flashing the P4

Flashing DOES need a local ESP-IDF (or esptool) install — the container
cannot reach the serial port on Windows/macOS. From a machine with the board
attached and IDF v5.5.1 installed:

```
idf.py -p <port> flash monitor
```

or with a standalone esptool: `esptool.py --chip esp32p4 -p <port> write_flash
"@build/flash_args"` from `firmware/p4/build`.

### Offsets

`firmware/p4/partitions.csv` (16 MB part) puts four images on the chip:

| Offset     | Image                                   |
|------------|-----------------------------------------|
| `0x2000`   | `bootloader/bootloader.bin`             |
| `0x8000`   | `partition_table/partition-table.bin`   |
| `0xa000`   | `ota_data_initial.bin`                  |
| `0x10000`  | `kino-p4.bin`                           |

Written out, from `firmware/p4/build`:

```
esptool.py --chip esp32p4 -p <port> write_flash \
  0x2000 bootloader/bootloader.bin \
  0x8000 partition_table/partition-table.bin \
  0xa000 ota_data_initial.bin \
  0x10000 kino-p4.bin
```

`0xa000` is new. The old built-in table had no `otadata`; the new one has two
OTA slots and the bootloader reads `otadata` to pick between them.
`ota_data_initial.bin` is 8 KB of `0xff` — "neither slot selected", which makes
the bootloader fall through to `ota_0`. Skip it on a unit that has been flashed
before and the bootloader reads whatever bytes were already at `0xa000` (on
this board, old NVS) and may refuse to boot.

The app offset did not change. `ota_0` starts at `0x10000`, where the old
`factory` partition started, so a `kino-p4.bin` built before the repartition
still flashes and boots there.

### Updating over KDP, and the nodes' one-time flash

Since 0.4.58 the P4 writes its own updates (`FW_BEGIN`..`FW_END`, `main/fw_update.c`)
and forwards a node's image down its UART. From the bench:

```
npx tsx scripts/kino-fw-update.mjs --port COM8 --target p4 --image firmware/p4/build-radio/kino-p4.bin
npx tsx scripts/kino-fw-update.mjs --port COM8 --target cam2 --image firmware/camnode/build/kino-camnode.bin
```

Both images boot with rollback armed; the P4 confirms itself once the panel and the
host link are up, a node when it answers its first HELLO. `--corrupt` flips a byte
after hashing: `FW_END` must answer `CHECKSUM_FAILED` and the old slot keeps booting.

A node can only be updated over the link once it is on `camnode/partitions.csv` (two
OTA slots; the app moves from `0x10000` to `0x20000`). That first flash is over the
node's own USB, from `firmware/camnode/build`:

```
esptool.py --chip esp32s3 -p <port> write_flash   0x0 bootloader/bootloader.bin   0x8000 partition_table/partition-table.bin   0x10000 ota_data_initial.bin   0x20000 kino-camnode.bin
```

A node still on the single-app table refuses `FW_BEGIN` with `HARDWARE_ERROR`, and the
P4 relays that verbatim.

### A partition table change erases NVS

Not a warning about what might happen — it is what happens. The old table put
NVS at `0x9000`; the new one puts `phy_init` and `otadata` there and NVS at
`0x610000`. Everything the camera had stored is gone:

- **config** — the whole config document (`kino` namespace), plus the boot and
  capture counters.
- **hwv rows** — all 56 validation items, both keys each (`hwv`).
- **saved Wi-Fi networks** — up to 8 SSIDs and passphrases (`kino_wifi`).
- **the Roll device credential** — the identity this unit registered with on
  the LAN backend (`kino_roll`).
- **the clock** — last known epoch and UTC offset (`clock`). The unit comes up
  without a wall clock until something sets it.

What brings each back:

- config, sounds and recipes: Studio's backup/restore. Take the backup BEFORE
  flashing; there is no way to read it off the unit afterwards.
- hwv rows: re-earned, not restored. Each item is a measurement and has to be
  taken again on the bench. Record the session in `HARDWARE_VALIDATION.md`.
- Wi-Fi: `NETWORK_SET` per network. Passphrases are not in the Studio backup by
  design (`main/wifi_creds.h`), so have them to hand.
- Roll: the unit re-registers with the LAN backend on its next connection and
  gets a new device credential. The old registration is stale on the backend
  side; clean it up there.

### Does it need a full erase?

`erase_flash` is not required by ESP-IDF. Writing the four images above is the
complete set: the new NVS region at `0x610000` was never addressed by the old
table so it reads as erased, and `nvs_flash_init()` in `main.c` already erases
and re-initialises on `ESP_ERR_NVS_NO_FREE_PAGES`.

Do it anyway on the first unit. The old NVS occupied `0x9000`–`0xf000`, which
is now `phy_init` and `otadata`. `ota_data_initial.bin` covers `0xa000`, but
nothing in the four-image set writes `0x9000`, so `phy_init` would be left
holding stale NVS bytes. That is recoverable — the PHY checks the format
version and the MAC in its stored calibration and recalibrates on a mismatch —
but NVS is lost either way, so the erase costs nothing that was not already
gone and removes the question:

```
esptool.py --chip esp32p4 -p <port> erase_flash
```

then the four-image write above.

## Protocol tests

Runs on the host with make + gcc (Windows: inside WSL), from the repo root:

```
make -C firmware/components/kdp_core/host_tests test
```

Runs the framing contract fixtures (HELLO CRC `0x149bdd86`, minimum-frame CRC
`0x82d816e4`), split/coalesced frames, boot spew, CRC corruption, oversized
length, and trailing-magic resync cases under plain gcc.

## P4 host tests

The same shape, one level up: P4 logic that needs no board, 22 binaries.

```
make -C firmware/p4/host_tests test-all
```

Four targets compile against ESP-IDF's own cJSON, not a vendored copy that
could drift from the one the firmware links: `test-meta`, `test-store`,
`test-recipes` and `test-config`. They want `IDF_PATH` set — run them inside the
`espressif/idf:v5.5.1` container, which is where CI builds the firmware.
The other eighteen need only a C compiler. The Makefile header says what each target covers and why it is its
own target.

`firmware/p4/host_preview/` is next to them and is half a test: `make -C
firmware/p4/host_preview && ./preview out/` renders the camera's
pictures with the firmware's own drawing code - every failure state, and the
frames of every transition - once for each hand: `out/` is the right-handed
body, `out/left/` the left. A layout, a join QR or a move can be looked at
without a panel.

The half that IS a test is the audit, which runs on every render:

- **Safe area.** The run exits non-zero if any screen sets type outside the
  page margin, naming the string and the screen. Clipping is the obvious
  fault, but the one an interface actually has is a sentence ending two pixels
  from the bezel - it does not look broken, it looks cheap.
- **Hand side.** Every screen's hit map is swept; chrome that `from_hand()`
  places (back buttons, the menu card, the photo column, the page and look
  pickers) must sit on the hand's half, for both hands. A failure exits
  non-zero.
- **Contrast.** Every string's ink is measured against the pixels it lands on,
  4.5:1 (3:1 for XL, the only face over 18 pt on this glass); strings set on a
  photograph or the finder are skipped.
- **Touch targets.** Any target under 52 px either way (6.1 mm at 8.5 px/mm).

Contrast and targets fail the run like the structural checks, for both hands
(#234 closed #176's list). `make check` / `make approve` compare every PPM with a local
`golden.sha256`, which proves a refactor drew nothing different. The hashes
are per toolchain and are not committed.

## Firmware state

Milestone 1B (issue #66) is closed; its records are under `docs/history/`.

This file carries no command count and no capability count.
[`firmware-contract/README.md`](../firmware-contract/README.md),
deviation D17, holds the command allocation, and `GET_CAPABILITIES` on a body says what
that body can do.

Served by the dispatcher: the config store, the whole `MEDIA_*` group,
`CAMERA_CAPTURE`, the `SOUND_*` group, the eleven `0xa0`–`0xaa` network and
Roll commands, and since 0.4.58 `FW_BEGIN`..`FW_STATUS`. Commands it does not
implement are NACKed from its default case. All four camera nodes are wired
and answer; captures land in `/KINO/CAPTURES/<uuid>/` with a `kino.capture`
META.JSON, and since 0.4.4 they reach a Roll from the body itself.

The bench diagnostics group, gated by the `benchDiagnostics` capability, is
`CAMERA_TEST` (measured stages, three agreeing CRC-32 checksums, memory
stats), `STORAGE_SELF_TEST`, `STORAGE_BENCH`, `CAMERA_LINK_STATS(_RESET)`,
`CAMERA_SOAK_TEST` (async job) and `GET_HW_VALIDATION` (per-unit runtime
registry, 56 items, persisted in NVS). `GET_RUNTIME_STATS` (real on-chip
temperatures or null, live protocol counters), `GET_LOGS`/`CLEAR_LOGS` + `LOG`
events (200-entry structured ring) and a six-check `SELF_TEST` with events are
implemented outside that gate.

Much of this is bench-validated. [`HARDWARE_VALIDATION.md`](HARDWARE_VALIDATION.md)
is the record and the only authority on which row is which; as of 2026-08-29 it
carries the panel, touch, I²C bus and audio codec; the whole CAM1 path from
`CAM1_TX_GPIO52`/`CAM1_RX_GPIO51` at 921600 through sensor detect, capture,
JPEG transfer and SD write with matching CRCs; the SD card on slot 0; KDP over
USB-Serial-JTAG; and the C6 transport — SDIO enumeration, the `GPIO54` enable
line on the meter, the version gate at 3.0.6, Wi-Fi scan, association, DHCP,
DNS and SNTP, and `ROLL_CREATE` against a real backend.

What stays **UNVALIDATED**: inter-camera
exposure skew and everything else behind the sync gate, `SYNC_TRIGGER_GPIO32`
(driven, and since node firmware 0.4.30 the nodes DO count edges and report
`syncSeq`/`syncEdgeUs`, which `handle_sync_bench` polls — what no node does is
*arm* on the edge), `FLASH_EN_GPIO28` (no longer routed at all:
`board_d4v1.h` leaves `BOARD_FLASH_EN` as `BOARD_GPIO_NONE` and gives
GPIO28/JP1-21 to `BOARD_BTN_SHUTTER` under ECN-0003, so probing that pin for a
flash enable finds a button), the shutter and Fn buttons (no switch fitted),
`C6_TLS` (the API is not deployed) and `SD_C6_COEXIST`.

CAM2–CAM4 came off that list: all four nodes are wired and answer. The record
below has a pre-check reading 4x READY, grouped shutters carrying all four
frames, and a controlled-loss test that powers CAM2 down mid-session and
brings it back — which is also what proved nothing is hard-coded to camera 2,
because the same test on CAM3 leaves a different hole with the same result.

`C6_ROLL_UPLOAD` is no longer in that list: 0.4.4 is the first firmware whose
photographs reached a Roll from the body, 0.4.6 closed the local gate
(**LOCAL ROLL E2E GO**, **GATE F GO** for the connected single-camera path),
and every ROLL session since has uploaded.

These are per-unit runtime rows, so what a given body has validated is what
`GET_HW_VALIDATION` says about that body. Read the validation file, or the
camera, rather than this paragraph before making a claim.
