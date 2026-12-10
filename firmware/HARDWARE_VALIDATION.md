# D4-V1 hardware validation record

The source of truth for what has actually been bench-proven on physical D4-V1
hardware. The firmware keeps a live per-unit registry of the same items
(`p4/main/hardware_validation.[ch]`, readable over KDP with
`GET_HW_VALIDATION`); this file is the human record across units and time.

Rules:

- `VALIDATED` means the operation ran on our physical board and was observed.
  A datasheet, a community field note, or a compiling `#define` is never
  validation.
- Firmware auto-marks only `UNVALIDATED → VALIDATED`, from real events. It
  never auto-marks `FAILED` — software cannot tell a wrong pin from an empty
  SD slot or an unplugged harness. A failure is diagnosed at the bench and
  recorded here with the measured replacement.
- Do not rewrite history. A failed assumption keeps its row, marked `FAILED`,
  with the replacement in a new row.

## Status — updated 2026-12-10, firmware 0.4.78 to 0.4.81: four lenses every shot, and one defect open

Unit KD4-D121BC, each image flashed and shot at the bench (#283). Figures are from the commit messages and `CHANGELOG.md` for each
version.

- Link rate: 3 Mbaud by default again from 0.4.78, not 5 Mbaud;
  `body.linkBaud` still takes 4 or 5 Mbaud. From 0.4.79 a body that cannot
  hold 3 Mbaud steps to 2 Mbaud before the 921600 default.
- 0.4.78 (a CAPTURE reply that arrives short is recovered through node
  STATUS `frameId` / `frameSize`; a chunk is asked for five times, not
  three). Shots 4.5 s after a restart. On 0.4.77: 5 Mbaud 23 of 24 sets
  complete, 3 Mbaud 36 of 36 (one chunk retried), 921600 24 of 24. On
  0.4.78: 48 of 48 at 5 Mbaud, 30 of 30 at 3 Mbaud.
- 0.4.79 (the first shot after power-on waits for the boot sweep, 8 s at
  most; lost-reply recovery bound to the CAPTURE seq, CRC-checked end to
  end): 24 of 24 sets 4 of 4 with the shot 1.5 s and 4.5 s after a restart,
  against 1 short set in 20 on 0.4.78. ATTACHED LIGHT: one tap at (726, 223)
  took a 4 of 4 set.
- 0.4.80 (screen code only): boots; the ATTACHED LIGHT button took 4 of 4
  sets.
- 0.4.81 (finder-on freshness retries fetch in 450 ms slices and step the
  JPEG coarser): dark room, finder on, nodes power-cycled. 0.4.80 took 7 of
  15 sets 4 of 4 after a P4 reset, one lens failing 5 in a row. 0.4.81 took
  22 of 22 after a P4 reset and 10 of 10 after `REBOOT`; the ATTACHED LIGHT
  button took 4 of 4.
- **Open defect:** a cut frame of 7 to 8 KB can be stored in a set counted
  4 of 4 (`CAP_002468`, `CAP_002481`, `CAP_002482`, `CAP_002488`,
  `CAP_002489`). A 4 of 4 count does not prove four whole frames. Fix in
  progress.

## Status — updated 2026-12-01 (evening), firmware 0.4.65 to 0.4.68: the same stack, the body's memory and the picture

Later the same day on the same unit, each flashed over the link and measured:

- 0.4.65: a node that answers with no sensor reports `error` (#157).
- 0.4.66: audio and gallery stacks in PSRAM, kdp_server 14 KB, ui 10 KB, c6link
  6 KB (#259). Raising all four in internal SRAM had cut the largest internal
  DMA block from 23 KB to 7 KB, the range where the links starve; the shipped
  image reads 76 KB free, 69 KB min, 23 to 31 KB largest DMA, every task 2 KB
  or more of stack headroom. The #244 gate (210 Hz GET_CONFIG for 60 s, a
  capture, the overview mix) did not move the low-water mark.
- 0.4.67: the nodes' picture, contrast and saturation one step up, lens
  shading and gamma on. A/B against untouched nodes in the same capture: the
  same neutral balance once the loops had settled, about 10 % more luma
  spread. The first frames after any node boot are green and off in exposure
  for about a minute: the loops converging, on every node alike.
- 0.4.68: the loops can be locked across the four from the metering lens.
  The registers land every capture (exposure 12544, gain 212, AWB
  1199/1024/1834 under the bench lamp); the four frames then spread 5 to 8
  luma points and 7 to 9 in green-minus-red, against within 1 and 2 to 4
  with the loops on their own. The modules differ in sensitivity and colour;
  the lock is off by default until a per-lens trim scales it (#263).
- 0.4.69: the idle camera cut (`body.camIdleTimeoutS`, 300 s) had bypassed the
  link layer. On the dark bank every probe timed out (the ring was all
  TIMEOUT lines), ports came back deaf after a wake (a lone lens dead for
  minutes), and a node update was refused CAM_UNREACHABLE: every update
  right after a P4 restart worked, every one after five idle minutes did
  not. `GET_POWER_STATUS` showed `cameraBankPowered: false`, `displayStage:
  asleep`, `idleSeconds: 2031`. The cut now goes through camlink_bank_off/on
  and FW_BEGIN wakes the bank; a P4 restart power-cycles the bank (GPIO31),
  which is why a restart had cured it every time. Bench with the timeout at
  60 s: the cut logged with its idle time and no TIMEOUT line after it; a
  node update from the dark bank woke it and finished (the node back 3.0 s
  after the wake); a capture from the dark bank completed in 3.4 s with four
  frames. The capture and the update ask the booting lenses themselves: the
  sweep's probes yield to a capture, and its rate search visits a silent
  socket only every fifth pass (11 s for one lens, measured).
- 0.4.70 (2026-12-03, bench KD4-D121BC, the carrier out and the nodes unpowered): the finder's soft SHOOT button, tapped at (732, 244) through KDP, took the key's path: `host tap 732,244 held 80 ms`, `vf held in 596ms`, then `capture failed - CAMERA_OFFLINE: No lens answered. Try a restart.` with the PROBLEM strip on the glass. The refusal is the nodes' absence; the button is wired to the same path as the switch.
- The unit shoots 2048x1536 at q95 since this day; a four-camera capture
  completes in 1.5 to 1.9 s, 165 to 195 KB a frame.

## Status — updated 2026-12-01, firmware 0.4.64: the first stacked bench on the D1 carrier

The four nodes on the D1 dev carrier (#250), the carrier on the P4's JP1, the
first time the whole stack has run as one unit (KD4-D121BC, nodes at the
socketed height). Every row below was measured on it.

- Power: the carrier's rail from its own USB-C; the P4 from its own USB-C, the
  two kept apart by U1001 as designed. A node's 5 V passes through its LINK
  header: four empty LINK footprints were four dead nodes with PWR and CAM lit.
- Links: all four nodes answer, lifted to 3 Mbaud by the boot ladder, a
  four-camera 1600x1200 capture complete in 1.52 s. The dead-link mechanism
  that cost the day: a node that reboots (its own update, or the camera bank
  pulse) comes up at 921600 while its channel stayed at 3 Mbaud, and
  CAMERA_LINK_STATS reported the default rate as a constant. Fixed in 0.4.64
  by a resync wherever a node goes silent; the stats report the real rate.
  Verified: three nodes rebooted in turn through link updates, each back and
  lifted within the first sample, no bank pulse fired.
- Camera bank pulse: GPIO31 low does cut the nodes' power (every node reports
  a power-on boot after it). 1500 ms off now; 400 ms left nodes hung.
- Nodes on the carrier: the OV3660 image is upside down and NOT mirrored
  (vflip alone); CAM 1 sits at the shooter's right (the P4 maps positions to
  sockets). Short frames after a reboot (a third the size, the right half
  blank) were the frame armed inside the frame period of the resolution and
  quality writes; with the 130 ms settle gate, 36 of 36 frames whole across
  three node reboots.
- P4 memory: an image from main booted with 59 KB internal free, 45 KB minimum
  and a 15 KB largest DMA block, and at 7 KB (with 2048x1536 configured) the
  links starved and uploads were refused ESP_ERR_NO_MEM; the ui/next-245
  head built the same way boots with 73, 69 and 31 (#257). 0.4.64 is built on
  the UI branch for that reason.
- P4 update over the link: FW_BEGIN erasing the 3 MB slot at once held the
  KDP task past the host's timeout and twice the unit answered nothing until a
  reset over the serial lines; the erase is per chunk now, and the restart
  after a verified update is forced 3 s behind the orderly one (one verified
  update was followed by no restart).
- Still PROVISIONAL: `camHeadScatter`, `combSetFloat` (the body); the 3 Mbaud
  link's margin through the carrier's 2.2k series resistors is measured only
  by a day of clean captures, not by an eye diagram.

## Status — updated 2026-09-02, firmware 0.4.28

One D4 shutter produces a truthful, durable four-frame set: 20 of 20 grouped
captures complete 4/4 on the fixed image, every frame CRC-checked to the card,
unique per set, correctly named, with the partial-status invariant holding
("One shutter, four frames", below). A four-way transfer defect found there -
the largest frame abandoned to 1000 ms tail-loss retry stalls - is fixed in
e08fb47. Two things block a full four-camera transport GO: C6 reset now panics
the P4 (issue #162, a radio internal-DMA regression, not the capture path), and
the connected/upload/Roll sections need an operator re-provision after a
partition-table reflash wiped NVS. The 0.4.19 status paragraph follows.

All four camera nodes are wired and proven: each XIAO+OV3660 answers on its
own UART, captures a checksummed 1600x1200 frame to the card individually,
and all four stay visible together across 23 discovery sweeps with zero link
errors - the basic four-camera hardware proof ("Four nodes on four wires",
below). The grouped shutter (#132) and exposure quality (#156) remain open.

0.4.11-0.4.13 landed in one bench day. 0.4.11 gives the gallery a persisted
order index and DELETE ALL PHOTOS; its first session on the 527-capture card
found three interleaving defects no host test could reach, fixed in 0.4.12
("The quality flip", below, carries the session). The same session surfaced
the real defect behind a "glitched, horrid" photograph: a quality register
write landing mid-readout corrupts the bottom of the frame the sensor is
encoding at that moment - present since the sensor path went live at 0.4.9,
invisible until someone looked at the pixels. 0.4.13 fixes it on the node:
a photograph is served only from a frame armed after the last encoding
register change. Reproduced and verified end to end over KDP, no hands on
the unit. The P4 on the bench runs 0.4.12 (no P4 code changed in 0.4.13);
the CAM1 node runs 0.4.13.

## Status — updated 2026-08-30, firmware 0.4.9

0.4.9 makes the settings real: per-camera exposure, gain and look quality
reach the sensors over `NL_CMD_SENSOR` and META records what was applied,
including the `recipeIds` nothing had ever stamped ("The sensor obeys the
slot", below); previewQuality, hold-after-shot, the warning tone, favourites
on the body, `body.name` and the new DISPLAY rows all act. The custom
partition table (#143) is in the repository and both variants build against
it; it is deliberately on no unit yet, because flashing it erases NVS.

0.4.8 holds looks and custom sounds on the card and answers every recipe and
sound command Studio sends; proving it on the bench found and fixed the
reason no KDP reply over 4 KB had ever reached a host ("Looks and sounds on
the card", below).

0.4.7 is the first firmware with a physical shutter: GPIO28 on JP1 21, the
pin ECN-0003 took back from the flash, validated on the bench the same day
with two photographs taken by the button ("The shutter has a pin", below).
0.4.7 also takes the background node sweep off the shutter's lock: 200 idle
`CAMERA_CAPTURE` requests, 0 false BUSY, a genuine second capture still
refused ("Shutter availability", below).

0.4.4 is the first firmware whose photographs have reached a Roll on a real
backend: capture, thumbnail-first upload, byte-identical original, worker jobs
settled, one row per photograph - on the repository's own API over the LAN, not
the production host. The session is recorded below ("The first photographs reach
a Roll"). Two application defects were found and fixed on the way; both are
measured there. 0.4.5 added a bench-only C6 reset and with it the finding
that a C6 reset was not recovered without a P4 reboot; 0.4.6 recovers it -
five times in a row on the bench, and under a pending upload - and closes
the local Roll gate: **LOCAL ROLL E2E GO** ("The radio recovers from a C6
reset", below). The same day, 0.4.6 was measured against Gate F on the one
camera attached: capture timing and CRC unchanged within noise with the
radio idle, uploading, draining a backlog and recovering, every accepted
photograph byte-identical on the card, in the object store and in the
database - **GATE F GO for the connected single-camera path** ("Gate F -
photography wins", below), with the four-camera case, the radio-off
baseline and current draw still unmeasured. Two upload-queue defects that
parked good photographs were found and fixed on the way. The 0.4.0
paragraph that follows is history.

## Status — updated 2026-08-27, firmware 0.4.0

0.4.0 added the network, Roll and upload-queue surface. It earned **no rows**:
the ESP32-C6 has no recorded transport route from the P4, so nothing in it has
been exercised on hardware. The rows it owes are listed in
[`C6_HARDWARE_MAP.md`](C6_HARDWARE_MAP.md) so they exist before the bench run
rather than after it. The live bench session below is 0.3.0's and is unaffected.

**Nothing below was inferred from code.** A row moves on an observed event on a
physical unit, and the firmware auto-marks only `UNVALIDATED → VALIDATED`. The
registry grew from 23 to 41 items in 0.3.0 (CAM2–4, sync trigger, `FLASH_EN`,
shutter) so the four-camera bring-up has somewhere to record its answers; all
18 new rows are `UNVALIDATED` and will stay so until the harness exists.

### The one thing to read first

**No camera node has ever been connected to a P4.** Everything in the camera
column below is either standalone-module evidence or unvalidated. The entire
capture pipeline — four-camera coordination, CRC verification, card write,
thumbnails, gallery, `EVT_CAPTURE`, `MEDIA_READ` — is `CODE DONE` and has never
photographed anything.

### Firmware 0.2.0 / 0.3.0 evidence, recorded late

The 0.1.0 sections below were written at the time. The display and touch runs
were recorded only in commit messages and are transcribed here now; that gap
was itself a process failure, since this file is the declared source of truth
and it sat two minor versions behind the firmware.

| Subsystem | Evidence | Source | Status |
|---|---|---|---|
| ST7701S panel over MIPI-DSI | *"First light… five colour bands on the screen, confirmed on hardware"* — after three faults each hiding the next: PSRAM at 20 MHz (DPI underrun), 800 async draw calls, and a panel-specific init table | commit `b8dff7a` | **VALIDATED** |
| Backlight GPIO23 | Driven with the panel; plain GPIO, not LEDC | commit `b8dff7a` | **VALIDATED** |
| GT911 touch | *"GT911 touch and a first on-screen UI, both verified on hardware"* | commit `8b4ddf3` | **VALIDATED** |
| Shared I²C bus | Scan reported 0x14, 0x18, 0x5d; codec must be brought up before the touch poll or every transaction NACKs | commit `8b4ddf3` | **VALIDATED** |
| ES8311 codec + NS4150 amp | Answered at 0x18; amp enable GPIO11 drives a speaker. Shutter/tick levels chosen from measured output | 0.2.0 audio work | **VALIDATED** |
| MSM381 microphone | reg 0x44 `ADCDAT_SEL` = 5 is a digital DAC loopback, not the mic; a volume sweep produced bit-identical output. Analog front end unconfigured | 0.2.0 audio work | **FAILED — not usable** |
| `CAM_PWR_EN` GPIO31 | Pin driven both ways for the camera bank. Whether the AO4407 channels downstream follow it is still a scope job | 0.2.0 power work | ~~VALIDATED (pin only)~~ **VOID** — GPIO31 is not a JP1 header pin (silkscreen check, commit `944b68e`). Toggling it proved the GPIO cell works and nothing about the camera bank, which was never connected. `CAM_PWR_EN` is now `BOARD_GPIO_NONE`; registry row `CAM_PWR_EN_GPIO31`, UNVALIDATED |
| Config persistence | A setting survived a real power cycle over the live link | 0.2.0 | **VALIDATED** |
| UI on the panel | 8 screens render on hardware; boot dissolve measured at 26 frames in 452 ms (≈57 fps) via the PPA | 0.2.0/0.3.0 | **VALIDATED** |
| Icon expansion | 575 ms for six icons, streamed; icons ready at t=2984 ms against a boot dissolve at t=4974 | commit `5768d3c` | **VALIDATED** |

### First camera on the wire, 2026-08-28

A XIAO ESP32-S3 (MAC `68:EE:8F:47:0B:6C` — a different unit from the module in
the 0.1.0 section) with an OV3660, wired to CAM1 on the measured header:
GND on JP1 5, `CAM1_TX` GPIO52 on JP1 7 to the node's D7, `CAM1_RX` GPIO51 on
JP1 9 from the node's D6. Both boards on their own USB; ground shared through
the single GND wire. `SYNC_OUT`, `FLASH_EN` and `CAM_PWR_EN` unwired.

| Item | Evidence | Status |
|---|---|---|
| `CAM1_TX_GPIO52` / `CAM1_RX_GPIO51` (JP1 7/9) | First traffic on the link: `rxBytes` 285, `crcErrors` 0, `decoderResyncs` 0, `connected: true`. The pins the per-pin scan measured are the pins a node answers on | **VALIDATED** |
| `CAM1_BAUD_921600` | The whole session ran at 921600 with 0 CRC errors and 0 resyncs | **VALIDATED** |
| `CAM1_NODE_LINK` | The P4 read the node's own session, firmware 0.4.1, reset reason, heap 8076 KB, PSRAM 7808 KB and chip revision across the UART | **VALIDATED** |
| `CAM1_SENSOR_DETECT` | `sensorPid 0x3660`, `sensor: OV3660`, `state: ready`, reported through the P4 rather than from the node's own console | **VALIDATED** |
| `CAM1_CAPTURE` | `CAMERA_TEST` repeatedly returns a frame; UXGA at quality 95 measured 108,567 B | **VALIDATED** |
| `CAM1_JPEG_TRANSFER` | Node CRC == transfer CRC on every completed capture, 5/5 in a controlled run | **VALIDATED** |
| `CAM1_SD_WRITE` | Stored-file CRC read back off the card == node CRC, 5/5. `MEDIA_READ` then reassembled 49,740 B host-side, SOI/EOI intact, and the image opened as a correct coherent scene | **VALIDATED** |

Node standalone before wiring: `Detected OV3660 camera`, SCCB `0x3c`, 8 MB
octal PSRAM at 80 MHz with `SPI SRAM memory test OK`, and the driver's own PLL
report — `VCO 128 MHz, PLLCLK 128 MHz, SYSCLK 32 MHz, PCLK 8 MHz` — which is
the arithmetic the Phase 1 audit derived from source and the driver's own
"40MHz SYSCLK / 10MHz PCLK" comment contradicts. The silicon agrees with the
audit.

### THUMB.JPG is written, 2026-08-29

`thumb_write` had never once succeeded in this project. It does now, at both
capture sizes, and `MEDIA_THUMB` reads the file back off the card in ~13.7 ms.

**Why it never worked.** `ppa_do_scale_rotate_mirror` checks the destination
against the cache line and rejects both a misaligned pointer and a size that
is not a multiple of it:

    ((uint32_t)out.buffer & 63) == 0 && (out.buffer_size & 63) == 0

The scale target came from `jpeg_alloc_encoder_mem(..., JPEG_ENC_ALLOC_INPUT_BUFFER)`,
and IDF's input branch is a plain `heap_caps_calloc` - no alignment, no
rounding, because the encoder only ever READS that buffer. The PPA writes it.
A PSRAM block lands on 64 about one time in sixteen, so the call returned
`ESP_ERR_INVALID_ARG` almost always. `thumb_load` had worked all along because
its destination is a gallery tile allocated with `heap_caps_aligned_calloc(64,
...)` and sized by `THUMB_TILE_BYTES`.

This is the third time PPA alignment has cost this project a bug. The rule is
now in one place: `ensure_ppa_dst()`.

**The second fault, behind the first.** With the scale fixed, the encoder step
ran for the first time. It is configured `JPEG_DOWN_SAMPLING_YUV420`, whose MCU
is 16x16, and IDF neither validates nor pads the dimensions. 2048x1536 reduces
to 256x192 and is whole; 1600x1200 reduces to 300x225 and is whole in neither
axis.

Trimming the output to a multiple of 16 alone does not work, and the bench said
so: 2048x1536 wrote and 1600x1200 did not. The PPA also checks the SCALED
source block against the destination picture - `(uint32_t)(scale_x *
in.block_w) <= out.pic_w` - and a full 1600-wide block at 3/16 still scales to
300, which no longer fits the 288 the rounding left. The source block is now
cropped to match the trimmed output, satisfying both rules.

| Capture size | reduction | thumbnail |
|---|---|---|
| 2048x1536 | 2/16 -> 256x192 | **written, readable** |
| 1600x1200 | 3/16 -> 300x225, trimmed to 288x224 | **written, readable** |

A `MEDIA_THUMB` immediately after a capture can time out; the device is
finishing its gallery refresh. Re-read a moment later and it is 13.5-13.8 ms.

### Capture works: the compositor was blacking out the link ISR, 2026-08-29

The product capture path is **VALIDATED**. It had never completed reliably.

| Configuration | Result |
|---|---|
| `CAMERA_CAPTURE`, 1600x1200 | **5/5**, 1.7-2.5 s, zero retries |
| `CAMERA_CAPTURE`, 2048x1536 (sensor native) | **6/6**, 2.5-3.5 s, zero retries |
| `CAMERA_TEST`, 1600x1200 (control) | 12/12, zero read timeouts |

**The fault.** A capture lost 14-73 bytes out of nearly every chunk, with zero
CRC errors, while `CAMERA_TEST` moved the same frame over the same wire
perfectly. The arithmetic identified it: past a 128-byte FIFO at 921600 baud,
losing that many bytes means interrupts were off for **1.5-2.2 ms**. Far too
short for a flash erase, which would have cost thousands of bytes, and exactly
the length of a cache writeback.

`capture_fire` sets `s_stage`; `run_capture` never does. `ui_task` treats a
non-idle capture stage as busy and repaints and presents every 60-90 ms for the
whole transfer, where `CAMERA_TEST` leaves it idle presenting nothing.
`gfx_present` does a blocking PPA rotate and a DPI handoff across two 768 KB
PSRAM framebuffers, and the cache maintenance under it runs in a critical
section - interrupts off on the running core. Tasks were unpinned and
`camlink_init` runs from `app_main` on CPU0, so about half the presents landed
on the core owning the link interrupts. The retry landed in a different phase
on a different core and succeeded, which is why every chunk after the first
failed exactly once.

Pinning `ui_task` to CPU1 fixes it with no trade-off: preview and shutter both
run at full rate.

Two contributing faults were fixed with it. `cam_probe` greets cam0..cam3
serially at 3000 ms each holding the channel mutex, walks the same order
`capture_fire` does so the two could lockstep, and slipped HELLO frames -
each opening with `uart_flush_input` - between chunk reads; it now stands down
while a capture runs. And `camlink_get_info_ch` read a cached struct under that
same mutex with `portMAX_DELAY`, turning "which cameras are online" into a
multi-second wait on the shutter path.

### Tried and rejected, so it is not tried again

Everything below was measured, not reasoned about, and none of it is kept.
Several were measured while the compositor fault was still present, which is
the honest reason they looked inconclusive at the time.

| Change | Result |
|---|---|
| `CONFIG_UART_ISR_IN_IRAM=y` | **Made it worse.** 0/5 with, 12/12 without. The stated reason in `sdkconfig.defaults` was later shown wrong; the measurement stands, the explanation does not |
| UART driver event queue | Added to name the overrun, which it did; more ISR work is the wrong direction and it is removed |
| Capture workers at priority 8 instead of 5 | No change. Task starvation cannot lose bytes - the RX ring is 33 KB, about 360 ms of wire. Only an ISR blackout can |
| `NL_CHUNK_MAX` 8192 -> 2048 | Worse: overruns track request turnarounds, not bytes. 4 overruns became 30 |
| `NL_DEFAULT_BAUD` 921600 -> 460800 | Fewer overruns, not zero, and doubles every transfer |
| `LINK_RX_BUF` 33 KB -> 66 KB | No change. This is what ruled out the reader being outrun |
| Node `fb_count` 2 -> 1 | No change to the link; brings back the preview beat |
| Drain-to-silence after a timeout | Markedly worse; written for a cascade the measurements contradicted |
| `CHUNK_READ_TIMEOUT_MS` 800 | Captures failed. Sized against a link that was already broken |

Budgets after the fix, sized for the wire rather than the fault: chunk timeout
1000 ms (eleven times a chunk's 89 ms), 2 retries, 8000 ms per frame.

### Capture at 2048x1536, and the UART overrun that limits it, 2026-08-29

One camera on CAM1, stills at the sensor's native 2048x1536 - the largest size
the OV3660 produces without interpolation, so the largest that does not cost
image quality. Frames measured 91-170 KB.

The product capture path completes where it previously never did: **2 of 5**,
about 20 s each, carried over lost chunks by retries. The remaining failures
are all one fault.

| Configuration tried | Overruns per capture | Result |
|---|---|---|
| 8 KB chunks, 921600, 4000 ms | 4-5 (good runs), ~30 (bad) | **2/5 pass** — kept |
| 8 KB chunks, 921600, 800 ms | same | 0/4 — budget too short for a retry to be worth taking |
| 2 KB chunks, 460800 | ~30 | 1/4 — four times the requests, four times the overruns |
| 8 KB chunks, 460800 | 1-4 | 0/4 — fewer overruns, still fatal |
| RX ring 33 KB -> 66 KB | unchanged | no effect |

**The fault.** `UART_FIFO_OVF` on the P4's link UART. The RX FIFO is 128 bytes,
which at 921600 baud is 1.39 ms of tolerance, and the ESP-IDF driver resets the
FIFO when it overflows - so the entire frame in flight is lost, not corrupted.
A whole 8210-byte chunk dies to one momentary window. The link carried 452 KB
with **zero CRC errors** across the same session, so this is not signal
integrity and not the cable.

Two measurements pin down what it is not:

- Doubling the driver's ring buffer changed nothing, which rules out the reader
  being outrun and leaves the ISR being held off.
- Overruns scale with the number of request/response turnarounds rather than
  with bytes carried: quartering the chunk size quadrupled the request count
  and took a capture from 4 overruns to 30.

`CONFIG_UART_ISR_IN_IRAM=y` is set and did help - it moved the first failure
from chunk 0 to chunk 1 - so a disabled flash cache was part of it but is not
the whole story. Roughly a fifth of chunk requests still lose bytes.

**Hardware flow control is not available.** It would end this outright, but JP1
has twelve free GPIOs and eleven are committed (eight CAM TX/RX, `SYNC_OUT`,
`FLASH_EN`, `CAM_PWR_EN`). The twelfth is GPIO35, a boot strapping pin that
must stay unconnected. There is no room for four RTS/CTS pairs, so the four-
camera rig should not be wired differently on account of this.

The remaining lead is UART DMA. The ESP32-P4 has UHCI, which moves UART RX into
a DMA descriptor chain and removes the per-byte ISR deadline that this fault is
made of. That is the fix worth trying next; everything above only manages the
symptom.

### No camera attached at all, 2026-08-28

The state every unit boots into on a bench, and the one most likely to be met
by someone who has not wired anything yet. P4 alone on COM8, no node on any
channel.

| Check | Result |
|---|---|
| `CAMERA_CAPTURE` with nothing attached | NACK `CAMERA_OFFLINE` "No camera answered" in **1.7 s**, plus a `LOG` event. Refused, not hung |
| Sanity sweep — `HELLO`, `GET_DEVICE_INFO`, `GET_CAPABILITIES`, `GET_STORAGE_STATUS`, `GET_RUNTIME_STATS`, `GET_HW_VALIDATION`, `GET_LOGS` | 7/7 OK, 1.1–9.3 ms each |
| Framing across the session | 8 frames, **0 CRC failures, 0 resyncs** |
| Task watchdog | None. `resetReason: power-on`, uptime 75 s, free heap 23408 KB |
| `taskmon` | 18 tasks, `tasksUnmeasured: 0` |
| Host clock | `clock set to 2026-08-28T22:02:46+02:00 by host (moved +88865 s)`, `t` a real epoch — the clock unification holding |

Four channels each cost `DEFAULT_TIMEOUT_MS` on the probe, serialised, so a
full probe round with nothing attached is about 12 s and repeats. It starves
nothing since the poll was fixed, but it is a lot of link time spent proving
absence, and it delays boot.

Note for the open `xfer` jitter question: the runtime reports **eight**
camera-related tasks, `cap1`–`cap4` in cam_link and `vf_cam1`–`vf_cam4` in the
viewfinder, not the four assumed when the priority-3 round-robin was proposed
as the cause. Whatever that contention is, there is twice as much of it.

### C6 recovery no longer panics the P4 - #162 fixed, 2026-09-02

**The regression.** On 0.4.20, `C6_RESET_BENCH` panicked the P4 every time -
`assert eh_host_mcu_transport_process_init_event init_event.c:358 (probe)` in
`sdio_process_rx` - so the C6-recovery gate (GO on 0.4.6) was broken.

**Root cause, from the component source.** esp_hosted 3.0.6's init handler, on
SW_AGGR, probes a DMA-capable buffer of `max(e2h_bufsz, h2e_bufsz)` and asserts
if it cannot be allocated ("no silent degrade"). Both negotiate to 31 x
`EH_SDIO_CFG_BUF_BLOCK` (512 B) = **15,872 B** on this carrier. The recovery
reserve (`net_hosted.c`) exists to guarantee that block across a reset, but was
sized **16,384 B** - a round-up that fit at first boot on 0.4.6 and no longer
does: internal RAM grew across 0.4.7-0.4.20, the largest free internal-DMA
block fell to 15,872 B, the 16,384 B reserve held 0/2, and every re-init
asserted. `net_hosted.c`/`radio_recovery.c`/esp_hosted are unchanged since
0.4.6; the regression is memory headroom, not recovery logic.

**The fix (`06ccdc0`).** `DMA_RESERVE_BYTES` 16384 -> 15872, the size the
component actually allocates. Not an assertion change - the assert is the
component's, untouched; this stops the reserve asking the heap for more than
either direction ever uses. Honest telemetry added: `dma_reserve_take()` logs
WARN when partial, `net_hosted_recovery_ready()` and `GET_RUNTIME_STATS`
`recoveryReady` expose whether the full reserve is held, so a boot never
silently claims recoverability. Nodes, C6, grouped capture, the UART protocol,
the Roll queue, the scheduler and the 8192-byte camera stacks are untouched.

**Image.** Clean archive of `06ccdc0`, `kino-p4.bin` 1,531,184 B, SHA-256
`c8abf842741c6c8a1c75e46893476ce00c8dec914b1bb798328a1882bd8aeae1`, two passes
identical, P4 only, C6 and nodes untouched, boot-11.

**Three-cycle recovery test (KD4-D121BC, no credentials - NVS still wiped).**

| cycle | P4 session | panic | transport re-init | cams after | internalFree / largestDMA KB |
|---|---|---|---|---|---|
| 1 | boot-11 | no | yes -> C6_BOOTING/WIFI_IDLE | 4x ready | 50 -> 82 / 7 -> 23 |
| 2 | boot-11 | no | yes | 4x ready | 65 / 23 |
| 3 | boot-11 | no | yes | 4x ready | 65 / 23 |

Session unchanged through all three; **0 panic, 0 P4 reboot, 0 memory leak**
(largest free internal-DMA block *defragments* to 23 KB after the first cycle).
The panic is fixed.

**Reserve margin, reported honestly.** At boot the reserve holds **1/2**
(`largest free 7680 B` after taking one 15,872 B block - internal DMA is
fragmented into one ~15,872 B hole and the rest <=7,680 B), so
`recoveryReady=False` and the WARN fires. Recovery still succeeds because the
teardown frees ESP-Hosted's own two buffers before re-init. Two paths to a full
2/2: (a) a *completed* (credentialed) recovery re-takes the reserve from the
post-cycle defragmented heap (largest 23 KB) - untestable until Wi-Fi is
re-provisioned, because a no-credentials recovery stops at WIFI_IDLE and never
reaches the RECOVERED re-take; (b) reclaim boot-time internal-DMA headroom
consumed by 0.4.7-0.4.20 features. The panic being gone does not depend on
either; the full guarantee does. Tracked on #162.

**Status.** C6 RECOVERY MECHANISM PASS (no panic, three cycles, session
stable, cameras healthy, no leak). **ROLL-C3 NOT RETESTED - reprovision
required** (no Wi-Fi credentials / Roll token since the partition-table
reflash wiped NVS). The four-camera transport connected sections remain blocked
on the same reprovision.

### Provisioning from Studio actually provisions - 0.4.24, 2026-09-02

**Why this was needed.** The partition-table reflash earlier in the day wiped
NVS: no Wi-Fi network, no Roll device token (`WIFI_IDLE / NO_CREDENTIALS`,
`tokenStatus no-credential`). Re-provisioning by the intended path - register
at `/api/studio/devices/register` with the provisioning token (the existing
`KD4-D121BC` row rotates its token and keeps its id, `DEVICE_REGISTRATION_MODE`
rotate), `SET_CONFIG roll.credentials` + `SAVE_CONFIG`, `NETWORK_SET`,
`ROLL_JOIN` - found two breaks on that path. The same calls Studio makes were
driven from the bench because Studio's Web Serial and the bench cannot share
COM8; no secret was printed, logged or written to the transcript.

**Break 1 - the credential never reached the HTTP client.** `SET_CONFIG`
merged `roll.credentials.{deviceId,deviceToken}` into the config document and
nothing read it there: `roll_http` takes its bearer token from `roll_state`'s
NVS record, which only the dev-only self-registration in `roll_client.c` ever
wrote. Measured: `GET_CONFIG` answered `hasDeviceToken: true` while
`ROLL_STATUS` said `tokenStatus: no-credential`, and the token sat in the
4000-byte config envelope on the card. Fix: `SET_CONFIG` hands the pair to
`roll_state_set_credential()` and blanks `deviceToken` in what it merges
(write-only by contract); `GET_CONFIG`'s `hasDeviceToken` reports
`roll_state_has_credential()`; a token a firmware up to 0.4.22 already saved
into config is imported once after `roll_state_init()` and blanked there
(`kdp_server_import_roll_credential()`). The parser
(`meta_take_roll_credential`, beside `meta_merge_into`) is host-tested with
cJSON: absent, present-and-scrubbed, token-without-id, oversized, empty.

**Break 2 - a saved network was never joined.** `NETWORK_SET` stored the
network (`NETWORK_LIST`: `BRCD`, `hasPassword`, `autoJoin`) and the radio
stayed `WIFI_IDLE / NO_CREDENTIALS` indefinitely: the auto-join decision ran at
bring-up only, so a camera provisioned after boot needed a reboot. Fix: a saved
auto-join network is joined at once when the radio is idle; an association or
recovery in progress is not interrupted.

**Image.** Clean archive of `9f0e59e` (0.4.24), `kino-p4.bin` 1,536,928 B,
SHA-256 `31b7d754f87a0eb1399002970bb68ed7a89c5128debe5d8655bc1adc4b645cf9`, two
passes identical, bench flags, working-tree `dependencies.lock` overlaid, P4
only, C6 and nodes untouched. Host suites: 4,000+ checks, 0 failures (meta 166
with the new credential cases); bench AND default configs compiled (the
default build is the one that catches config-guard breaks).

**Verification on the bench.** Boot-18 on 0.4.24: the boot import found the token a 0.4.22 SET_CONFIG had saved into config, moved it into roll_state and blanked it - `ROLL_STATUS tokenStatus: ok`, `GET_CONFIG hasDeviceToken: true` (now answered by roll_state), `network.apiBase http://10.20.99.57:3000`. The saved `BRCD` network joined at bring-up: `IP_READY`, 10.20.80.181, clock trusted from the network. One grouped capture, CAP_000056 (complete 4/4, 480,158 B, 2,787 ms, spread 257 us, 1 recovered chunk retry, CRC 4/4), uploaded within 15 s of the shutter: one `captures` row (`cap_F1A2_6GU2jCKQ15J6GIkow`, roll `roll__Mg6PTKzfodtJ7zxCjBoNA` = RRG8AZ) with four `original-frame` assets, frame_index 1-4 (123,590 / 91,731 / 106,136 / 158,701 B) and a thumb - the four-frame set as one logical capture. The join-on-save path (break 2) was not separately exercised on this boot because bring-up joined first; it is the same `net_link_connect` the bring-up uses. Beside the question: this image boots with the recovery reserve at **0/2** ("largest free 15872 B" - exactly the block size, so the 64-aligned allocation cannot fit) and `recoveryReady=False`; the memory landscape moved again with 0.4.23. Whether a C6 reset now survives is what the ROLL-C3 pass below measures.

**ROLL-C3 restoration (Phase 3).** On 0.4.24 and 0.4.25 the ROLL-C3 rerun did not pass: the 0.4.24 boot held the reserve 0/2 and `C6_RESET_BENCH` panicked the P4 in the re-init probe (session changed, the pending job survived on the card); on 0.4.25 the radio never left `C6_BOOTING / C6_LINK_LOST` for 153 s after the reset (no panic, no recovery, `pending=4` never drained). Both are the internal-RAM exhaustion recorded in the 0.4.27 section below, where ROLL-C3 passes: two 4/4 sets, radio back at IP_READY +20 s, queue drained in 13 s, session unchanged.

### Internal RAM, not the reserve, was the #162 problem - 0.4.27, 2026-09-02

**What 0.4.25 did.** After the reprovision, the reserve on 0.4.24 held 1/2 or
0/2 at bring-up and `C6_RESET_BENCH` again panicked in `init_event.c:358`.
0.4.25 (`1dff180`) took the reserve at the top of `app_main`, from the
first-boot heap. It held 2/2 - and the board boot-looped. The 25 s console
capture after the flash holds two different panics on consecutive boots:

- boot 1, 5.2 s, right after `eh_auto_init: initialising 'wifi'`:
  `assert failed: sdio_tx_aggregate_iter eh_host_bus_sdio.c:786 (sdio_tx_aggr_buf)`.
  The bus allocates its 15,872 B TX aggregate buffer lazily on the first frame
  it sends; with the reserve holding 2 x 15,872 B across the component's first
  init, that allocation failed.
- boot 2, 11.7 s, first NVS write after `upload transport up`:
  `assert failed: spi_flash_disable_interrupts_caches_and_other_cpu cache_utils.c:127
  (esp_task_stack_is_sane_cache_disabled())`, SP `0x30100dc0`, TCB `0x30101220`.
  The `upqueue` task was created at 5.8 s, when the largest free internal block
  was 2,688 B; its 8 KB stack landed in the 8 KB TCM at `0x30100000`, which is
  an INTERNAL heap region but not DRAM, and the first flash write from that
  task tripped the cache-off stack check.

**The measurement underneath.** `GET_RUNTIME_STATS` on 0.4.25: internal free
**9 KB**, minimum **2 KB**, largest internal-DMA block **1-3 KB**, with the
post-bring-up reserve line reading `2/2 held; largest free 2688 B`. Internal
SRAM was exhausted; the reserve only decided which allocation starved.

**Where internal SRAM goes (ELF `1dff180`, `riscv32-esp-elf-size`/`nm`).**
Static: `.dram0.data` 13.7 KB, `.dram0.bss` 53 KB, `.dram1.bss` 84 KB, IRAM
text 90 KB. Largest statics: `cam_link.c s_ch` 36,384 B, `klog.c s_ring`
24,000 B, `upload_queue.c s_jobs` 9,728 B, `net_hosted.c s_hostlog` 6,144 B.
Runtime: four UART rings of `LINK_RX_BUF` = 4 x 8,256 B = 33 KB each (132 KB;
the driver uses `MALLOC_CAP_DEFAULT` because `UART_ISR_IN_IRAM` is off, and
caps-malloc still prefers internal), ~143 KB of task stacks across 20 tasks
(taskmon: the four `vf_cam` tasks keep 7.6 KB of their 8 KB free), ESP-Hosted's
SDIO buffers. PSRAM carries no `MALLOC_CAP_DMA` on the P4, so none of the DMA
users can move; the task-only statics can.

**The fix (0.4.27).** `net_hosted_reserve_early()` removed; the reserve is
taken after bring-up as on 0.4.6, sized 15,872 B as on 0.4.24, `recoveryReady`
kept. `EXT_RAM_BSS_ATTR` on `s_ch`, `s_ring` and `s_jobs` with
`CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y`: all three are touched only from
tasks with the cache on, never from an ISR or during a flash write. Linker:
`.ext_ram.bss` 70,112 B, internal `.dram` bss 137 KB -> 67 KB. Nodes, C6,
grouped capture, UART protocol, Roll queue, scheduler and stacks untouched.
Builds in all three configurations (bench, default, radio without bench).

**Image.** HEAD `1dff180` plus only this change's seven files and the
uncommitted `dependencies.lock`, `VERSION` 0.4.27: `kino-p4.bin` 1,537,184 B,
SHA-256 `60fde04edcd157586a64340aaf2a9dc1fce629ae37d5b6a7668b4cdf09848725`.
Not a pure-commit build; the committed tree is that tree.

**Boot (KD4-D121BC, boot-111, provisioned, Roll `RRG8AZ`).** No panic.
`recovery reserve: 2/2 x 15872 B internal DMA held; largest free 32768 B`.
`wifi up` at 10.9 s. Internal free **70 KB**, minimum **59 KB**, largest DMA
**31 KB**, `recoveryReady=True`; unchanged 20 s later. Cameras 4x ready.

**Three-cycle recovery, credentialed (each `C6_RESET_BENCH` with the radio at IP_READY).**

| cycle | P4 session | panic | back to IP_READY | cams | internalFree / largestDMA KB after |
|---|---|---|---|---|---|
| 1 | boot-111 | no | +19 s | 4x ready | 79 / 15 -> 96 / 22 |
| 2 | boot-111 | no | +19 s | 4x ready | 97 / 31 |
| 3 | boot-111 | no | +8 s | 4x ready | 96 / 31 |

Session unchanged; `recoveryReady=True` before and after every cycle; internal
free rises 70 -> 96 KB across the cycles (teardown returns what the first init
took) and holds. **0 panic, 0 P4 reboot, 0 leak.**

**Camera link, before and after (the PSRAM channel table was the one
performance question).** `CAMERA_LINK_STATS` cam1-4: 0 CRC errors, 0 timeouts,
0 retries, 0 duplicates, latencyMax 4-5 ms both before the cycles (7-8 frames
each) and after (20 frames each). ROLL-C3's two grouped sets below: 4/4
complete, 3,342 ms and 3,357 ms, one chunk retry each, against 3,164-4,096 ms
and 0-5 retries on 0.4.25. No regression.

**ROLL-C3 (four-camera), rerun.** API stopped; set 1 (`CAP_000171`, 720,564 B,
4/4) queued; `C6_RESET_BENCH`; set 2 (`CAP_000172`, 4/4) shot during the
recovery; radio back at IP_READY **+20 s**; API restored; queue drained to
pending 0 in 13 s; session unchanged; backend one row per UUID, four originals
each, same Roll. **PASS.** Internal minimum during the run 31 KB.

**Status.** #162 FIXED on 0.4.27: automatic C6 recovery, no P4 panic,
credentialed, three cycles plus ROLL-C3, with the reserve fully held from
real headroom. The 0.4.24/0.4.25 reserve changes stand as history: 15,872 B
is the right size, and taking it early was wrong. A related finding from the
#158 session the same night: on the P4, IRAM and internal DRAM are one pool,
so `CONFIG_UART_ISR_IN_IRAM=y` costs 10-20 KB of this same budget and panicked
a 0.4.24-based image at boot; it stays off. Next: the four-camera transport
connected sections (Phase 5-8) on this headroom.

### Four-camera transport, connected - phases 5-8 on 0.4.28, 2026-09-02/03

**Question.** One logical shutter produces a complete, truthful, durable
four-frame set while the connected stack - SD, Roll queue, uploads, C6
recovery - is doing its work. Not the sync gate: SYNC_OUT (JP1 19 / GPIO32) and
FLASH_EN (JP1 21 / GPIO28) stayed disconnected, and nothing here measures
exposure, rolling shutter or skew.

**Images.** Phases 5 (idle/upload/offline/drain), 6 and 8 ran on the peer
session's 0.4.28 = `54cad08` (my 0.4.27 headroom fix plus #158's RX threshold
32 and card writes after the transfers), the image the board carried when the
port came back. That image was built without `KINO_C6_RESET_BENCH`, so its
"recovery" scenario did not reset the C6 (`C6_RESET_BENCH` answered
`UNSUPPORTED_COMMAND`); those five sets are counted as a sixth idle run and the
recovery scenario was rerun on a bench image of the same commit: clean archive
of `54cad08`, working-tree `dependencies.lock` overlaid, bench flags
(`kino-p4.bin` 1,545,584 B, SHA-256 `4258b3148c554ae81f92e4806c4fd95f4d4c9c98fb64d5ca1198d3a83afbdb1a`). Provisioned (Roll `RRG8AZ`), Wi-Fi `BRCD`, API on
10.20.99.57:3000. The C6 UART console witness (COM10) was not plugged in
tonight; a reset is evidenced from the P4 side (radio state cycle, transport
error count).

**Phase 5 - the shutter under the connected stack (5 sets per scenario, boot-113).**

| scenario | sets | 4/4 complete | partial | BUSY | totalMs min / median / max | sdWait max | chunk retries | shutters with an upload in flight |
|---|---|---|---|---|---|---|---|---|
| idle (queue drained) | 5 | 5 | 0 | 0 | 2,973 / 3,000 / 3,021 | 0 | 0 | 0 |
| upload (back-to-back, previous set uploading) | 5 | 5 | 0 | 0 | 2,975 / 3,017 / 3,240 | 1 | 1 | 3 |
| offline (API stopped; Wi-Fi up) | 5 | 5 | 0 | 0 | 2,970 / 3,040 / 3,044 | 0 | 0 | 4 |
| drain (API back; 5 queued sets uploading while shooting) | 5 | 5 | 0 | 0 | 3,002 / 3,072 / 3,114 | 55 | 0 | 3 |
| recovery-as-run (no reset happened; see above) | 5 | 5 | 0 | 0 | 2,872 / 2,915 / 3,105 | 24 | 0 | 4 |

25 requests, 25 accepted, 25 complete 4/4, 0 partial, 0 BUSY, CRC 4/4 on
every set, one recovered chunk retry in 100 frames. Offline: the five sets
queued (`pending=4 uploading=1`, `lastError ... ESP_ERR_HTTP_CONNECT`) and
nothing was marked failed; drain: the API came back and the queue emptied to
`pending=0` while five more sets were shot, `failed` unchanged at 22 (all
pre-dating this run). Heap across the five scenarios: internal free 93 -> 93
KB, minimum 30 -> 28 KB, largest DMA 30 -> 28 KB, `recoveryReady=True`
throughout.

**Phase 5 - recovery, rerun with a real C6 reset.** Bench image of `54cad08`, boot-114, reserve `2/2 held; largest free 31744 B`, internal free 98 KB. `C6_RESET_BENCH` at T0: radio `C6_BOOTING / C6_LINK_LOST` ("recovery: ESP-Hosted transport init") -> `WIFI_CONNECTING` -> `IP_READY` within the first three reads (under 15 s), transport errors 0 -> 1, no panic, session unchanged, `recoveryReady=True` before and after. **The five shutters during this recovery could not be measured: all four camera nodes had gone silent on this boot** (`GET_CAMERA_INFO` 4x offline, `CAMERA_LINK_STATS` 88 HELLOs / 0 bytes received per channel) and every `CAMERA_CAPTURE` answered `CAMERA_OFFLINE`. The nodes answered on the same P4 image family until 21:49 and on the peer's burst after; reflashing the 0.4.27 radio image that had all four ready at 21:11 still showed 4x offline with 0 bytes received, so the loss is on the node side (power or cabling at the bench), not in the P4 image. A shutter during recovery *is* on record once on 0.4.27: ROLL-C3 set 2 (4/4, 3,357 ms) shot mid-recovery, uploaded after. The five-set version stays open until the nodes are back.

**Phase 6 - the backend holds what the card holds.** For all 25 phase-5 sets:
`captures` has exactly one row per UUID (duplicate UUIDs in the table: 0), the
row's `roll_id` is the Roll the camera was on, and four `original-frame` assets
exist. For one set per scenario all four frames were pulled from the card over
KDP, the object fetched from MinIO and the row read from Postgres: **SD SHA-256
= object SHA-256 = `assets.sha256`** for 20 of 20 frames.

**Phase 7 - Roll provenance.** Not proven tonight, for two reasons found on the way. (1) Contract behaviour the script did not model: `ROLL_CREATE` answers `INVALID_STATE "Already on roll RRG8AZ"` while a Roll is active, and once it succeeds it *auto-joins* the Roll it made; `ROLL_JOIN` is then refused the same way. A switch is always `ROLL_LEAVE` then `ROLL_JOIN`, which is what Studio does. The run created Roll B (`KWP8GJ`, `roll_rmCXPNoeUSbGTg50sThSdw`, name `bench-roll-b`, left on the server) and the body was put back on `RRG8AZ` afterwards. (2) The two shutters (`rs_A`, `rs_B`) hit the same `CAMERA_OFFLINE` as above. The script now leaves before every join; the rerun needs the nodes.

**Phase 8 - queue pressure.** 12 grouped sets at the shutter's own pace (5.8 s
per set, 70 s), API up, uploads competing for the card: 12 accepted, 12
complete 4/4, 8,386,563 B, sdWait up to 98 ms, 0 chunk retries, 0 BUSY. Queue
peaked at `pending=9 uploading=1` and drained to 0 in 60 s after the last
shutter; uploaded +12, failed +0. Card: 10 MB for 12 sets. Backend: 12 rows,
12 with four originals, hashes SD = object = DB on 8 of 8 sampled frames.
Photography starved upload, as designed; nothing was lost.

**Verdict.** **GO for what was measured, not yet the full stamp.** One logical shutter gave a complete, truthful, durable four-frame set in 37 of 37 attempts under the connected stack - idle, mid-upload, API down, API returning with a backlog draining, and a 12-set burst - with 0 partial sets, 0 BUSY, 1 chunk retry in 148 frames, every set one backend row with four originals on the right Roll, and SD = object = DB hashes on 28 of 28 sampled frames. C6 recovery itself is fixed and measured (0.4.27 section; one grouped set shot mid-recovery on ROLL-C3). Three items stay open and none is a firmware finding: the five-shutter recovery scenario and Roll provenance need the camera nodes back on the bench, and the physical partial-failure test (power off CAM4, expect a truthful `partial` 3/4 set) needs an operator. SYNC_OUT and FLASH_EN untouched; nothing here starts the sync gate.

### MEDIA_LIST answers from the index: 81.7 s to 4.3 s, and `total` is photographs - 0.4.41, 2026-09-04

**Architecture.** One source of truth, the persisted order index gallery.c
already maintains (`INDEX.TXT`, `gallery_index.h`):

- **FAST PATH** - `MEDIA_LIST` reads the index into PSRAM in one fread and
  pages it with `gidx_page()`, a pure function that COUNTS every valid line and
  COPIES only the requested window, so `total` is exact and memory is bounded
  by the page. The Photos row reads `gallery_media_count()`, index state
  already in RAM, so the draw path touches no card at all - the 0.4.39 class
  of regression cannot recur from there.
- **RECOVERY PATH** - the exhaustive card walk, kept for an index that is
  missing, unreadable or has no usable header, logged when it runs. `gidx_page`
  also reports a header that disagrees with its own body, which is the
  half-written-index signature; `MEDIA_LIST` marks that `indexStale` and asks
  the gallery to rebuild rather than trusting either number.

The index used to cap at 240 entries because it only fed a screen. It is now
also what `total` and the Photos row report, so the cap is 4096 with every
array in PSRAM (`EXT_RAM_BSS_ATTR`, the #162 precedent) and nothing new in
internal SRAM. A firmware that raises the cap finds an index that is honest but
short - `entries` below `total_seen` - and that case now triggers a rebuild
where every other check passed; without it the bench card read `total=240`
over 1,434 photographs after the upgrade.

**Real card, 1,434 photographs**, four-camera transport live, Roll queue
retrying against a stopped API in the background:

| | before (0.4.39) | after (0.4.41) |
|---|---|---|
| `MEDIA_LIST` page 1, queue idle | 81.7 s | **4.3 s** |
| `MEDIA_LIST` page 1, queue retrying uploads | - | 13.7 s |
| `MEDIA_LIST` last page (cursor 1429) | - | **1.26 s** |
| `total` | 1325, directory entries | **1434, counted valid photographs** |
| `indexStale` | - | absent (index rebuilt and consistent) |
| items page 1 / page 2 / last | - | 20 / 20 (distinct) / **5, hasMore=false** |
| summaries | `unknown` / 0 | `complete` / 4 |
| grouped capture during the run | 4-5 s baseline | **4,901 ms**, dispatch 224 us |
| HELLO | - | 1.16 s |

The remaining per-page cost is `media_summary()` opening one META.JSON per
item; the 13.7 s figure is that contended by the upload queue holding the
card, and it falls to 4.3 s when the queue is idle. Both are inside a client
timeout where 81.7 s was not.

Resources: internal 85 KB free, 49 KB minimum, largest DMA 31 KB, reserve 2/2,
`transportErrors=0`, card `lastError` empty. **Gallery task stack minimum
1,328 B** - not lower than before this change, but thin, and recorded as a
watch item. Host suites: gallery-index 78 -> 173 checks (totals at 0, 1, 31,
32, 33, 239, 240, 241, 511, 512, 513, 788, 1000, 1325; page windows;
counted-not-trusted total; missing, empty, no-header, future-version and
corrupt-line recovery), fourteen suites green.

**LOCAL MEDIA COUNT: PASS.** Device index, `MEDIA_LIST` total and the Photos
row read the same figure by construction; the device side measures 1,434, and
the operator confirmed the Storage screen on the camera itself: **Photos =
1434, Delete All enabled** (2026-09-04). The three counts agree.

**MEDIA_LIST: PASS.** Prompt, paginated, exact total, correct summaries, no
regression in capture latency.

**DELETE ALL: not reached.** The gate is un-hooked from the stale count, but
its enumeration has not been moved onto the index and no test matrix exists
for it yet. No destructive operation was run; the card is intact.

### Standing rule, from 2026-09-05: acceptance includes the physical shutter

Every release acceptance on this bench fires the physical shutter at least
three times on the image under test and records the capture task's minimum
free stack afterwards. Host-driven `CAMERA_CAPTURE` runs on another task with
twice the stack and proved nothing about the product path for a whole day.
Camnode provenance for the 0.4.47 bundle: `git diff da16bc5..HEAD --
firmware/camnode firmware/components firmware/VERSION` is the version line
only; the nodes run 0.4.38 and the 0.4.47 node image differs from it by that
string. Bundles from this tree are private (Windows 98 icons, #134); they are
not to be published.

### ROLL screen for a guest - 0.4.48, 2026-09-06

Operator brief: keep QR left and roll right, add the join address, one lamp
word, one big count, upload lines only when useful, no internals. Six states
rendered by the host preview before the flash (roll_active, roll_uploading,
roll_offline, roll_counting, roll_server_quiet, roll_paused) and read against
the brief: caught up shows "All uploaded / Last upload 8s ago"; uploading
shows "3 waiting to upload", a bar filled 5 of 9, "Uploading now"; Wi-Fi off
shows OFFLINE, "3 waiting to upload / Saved safely on camera / They go when
Wi-Fi returns."; server silent shows KINO NOT ANSWERING with the same two
lines and "Wi-Fi is up."; a card not yet counted shows COUNTING THE CARD
alone; a credential fault shows UPLOAD PAUSED and "Check the roll in Studio."
The queue report gained last_upload_ms and burst_done for the bar.

First flash, a069d590, did NOT carry the screen: the build overlay list had
been written from PowerShell with CR line endings, the build script matched
no file and built the committed 0.4.47 sources under a 0.4.48 label. The
operator saw the old screen and said so. The script now strips CR; the ROLL
work was committed (c60b087) and rebuilt from HEAD 1709553 with no overlay:
**a75ca1087e2d481e** (bench), release configuration a414ccc698136d38. Boot-161:
order index verified 5, queue clean, internal 88 KB, capture 9,876 B, ui
3,884 B, gallery 2,708 B minimum free. Visual acceptance on the panel (W)
remains the operator's.

**0.4.49, spacing.** Operator on the panel: too tight at the top, empty at
the bottom. Blocks respaced (26 to 30 px), rendered on the host, flashed
cc4a68db (bench; release 1fa9bbe1). Boot-162, index verified 5, capture
9,876 B, ui 3,884 B.
### SINGLE DELETE: PASS, and the shutter fix proven - 0.4.45, 2026-09-05 late

**0.4.50, the pictures get the panel.** Operator on the body after 0.4.49: the gallery and photograph images "so small and so much wasted space". Gallery 3x2 tiles 208x156 -> 252x189 with the caption on the tile and paging moved into the header (no footer); photograph well 464x348 -> 600x450, which is the first size that is an exact sixteenth (6/16) of a 1600x1200 frame - 464x348 had been showing a 400x300 picture with a mat. Controls in a left column, BACK where it was. Bench image `53af8a71fe6b` flashed to the app slot; partition table and NVS untouched. Operator check pending: gallery tiles, tap a tile, PREV/NEXT in the header on a multi-page card, the photograph with DELETE and FAVOURITE in the column, a quad, a wiggle playing.

**0.4.52, the camera reports itself.** Heartbeat to the Roll server every 45 s while a roll is joined, and an immediate re-init on `409 UPLOAD_NOT_OPEN` instead of twelve doomed retries. Bench image `cd844ee9640e` flashed to the app slot; partition table and NVS untouched; booted as session boot-165. Built in all three configurations (bench, default, radio) with no warnings, which is the only check that covers `roll_http.c` and the radio half of `roll_api.c` - the host suites cannot compile them. Operator check pending, and it needs a reachable server: that heartbeats land every 45 s and one appears within a second or two of the queue emptying, that a swept upload recovers in one re-init rather than parking, and that the extra 1 KiB reply buffer in `roll_http_put_file` costs nothing measurable on the 8 KiB worker task at the first drain.

**0.4.54, a halted queue still reports.** The heartbeat carries `uploadPaused` off the queue's own `halted` flag, and the call moved above the upload worker's eligibility gate - on 0.4.52 a halted queue sent nothing, so the one fault that never self-clears was invisible to the host. Bench image `3814a2217cb1` flashed to the app slot; partition table and NVS untouched; booted as session boot-167. Bench, default and radio all build without warnings, which is the only check that covers `roll_api.c` and `upload_queue.c` - the host suites cannot compile them. Host suites green, roll-queue 1483 checks. Operator check pending, and `uploadPaused: true` needs a genuinely refused credential on a body with a working radio, which no board here has yet: what can be checked without one is that heartbeats still arrive every 45 s and that the queue's own screen and the dashboard agree.

Operator at the body, host on telemetry only. 0.4.45 flashed (capture task
10 KB, last-panic boot line).

- Boot line on 0.4.45 read the stored dump: `last panic: task capture pc
  0x400edeaa mcause 0x1b mtval 0x00000000 ra 0x400e57f0 sp 0x4ff46410`.
- Three shutter presses: CAP_001541, 001542, 001543, all 4/4, 764/753/769 KB,
  3.8 to 4.1 s, spread 206 to 289 us, **no panic**, session boot-154 held.
  Capture task minimum free **4,048 B on 10 KB**: the shutter path needs about
  6.2 KB, so the 6 KB stack had no chance and the bench's host-driven
  captures never used it. Fix proven.
- One photograph deleted through the gallery. Index: 3 folders already on
  the card (the second panicked shot now counted) + 3 - 1 = **5**; MEDIA_LIST
  total 5, the deleted id absent; queue pending 0, failed 0, cardPending 0,
  scanComplete true, uploaded 2 - the deleted capture's job was forgotten
  before it uploaded and left nothing behind. SD errors 0.
- Reboot (boot-155): total 5, same five ids, queue clean, scanComplete true,
  SD errors 0, reserve held. **Deletion durable. SINGLE DELETE: PASS.**
- Not exercised: unrelated files on the card (none placed); a delete of a
  capture mid-upload (the deleted one had not started).

**0.4.47, 2026-09-06 13:10.** Flashed `dbc22d5a…` (bench). Boot-158 log:
`boot 0.4.47`, `last panic: task capture pc 0x400edeaa mcause 0x1b ...` (the
dump is still in flash), then **`order index verified: 5 captures`** - the
boot-time verify running for the first time. MEDIA_LIST total 5, reserve
held, DMA 31 KB, capture task 9,876 B free, gallery 2,712 B, SD errors 0.

0.4.46 adds nothing but KDP-log lines for the gallery's rebuild, verify and
index-write outcomes, because those were ESP_LOGW on a console nobody can
read since 0.4.43 moved it to UART0; the boot-verify question above was only
answerable by inference.

### The shutter path overflowed its stack, twice - 0.4.43, 2026-09-05 evening

**What happened.** After the Delete All run and a reboot, the operator pressed
the shutter on the emptied card: panic. A KDP `CAMERA_CAPTURE` from the host
then worked (4/4, no panic). The operator pressed the shutter again: panic,
same place.

**Coredumps** (partition 0x650000, read with esptool, decoded against the
reproduced 0.4.43 bench ELF - the build is byte-reproducible, so the ELF
matched the dump's app SHA): crashed task `capture`, PC 0x400edeaa in the
prologue of newlib `__ssprint_r` (`sw s5,20(sp)`), frames `sprintf("%d")` <-
cJSON `print_number` <- `print_array` (frameSlots) <- `cJSON_PrintUnformatted`
<- `encode_raw` <- `upload_store_encode` <- `upload_store_save` <-
`upload_queue_enqueue_slots` <- `on_capture_done` <- `capture_fire("shutter")`
<- `capture_task`. Both dumps identical. gdb on the second: TCB `pxStack`
0x4ff46440, crashed `sp` 0x4ff46410 - **48 bytes below the stack base**. The
dump's "1,584 free" was the painted high-water mark; the guard fired before
the write. The 0.4.44 boot line then read the stored dump: `last panic: task
capture pc 0x400edeaa mcause 0x1b mtval 0x00000000` - 0x1b is the RISC-V
stack protection fault. Also in the second dump: the capture task at priority
22/5, inherited from esp_timer waiting on a lock it held.

**Why the bench never saw it.** Every capture the bench fires is KDP
`CAMERA_CAPTURE`, and `kdp_server.c` calls `capture_fire()` on its own task
with 12 KB of stack. The physical shutter runs `capture_task` with 6 KB and
runs `on_capture_done()` on it. 100 captures on 0.4.43 today, none by hand.
The task monitor's 5,780 B minimum free for `capture` was true: the task had
never run the deep chain. **A soak that fires the shutter over KDP does not
exercise the shutter.** The 0.4.45 soak below presses it.

**Data.** Nothing lost. Both crashes came after `META.JSON` was committed;
the queue's boot reconciliation found both folders without `UPLOAD.JSON`,
rebuilt the records and uploaded them (backend: four originals each, same
Roll). The gallery index did not know them until a verify pass ran - the
Photos count read 2 with 3 folders on the card - which is why 0.4.45
verifies the index at boot.

**Fix (0.4.45).** `capture_task` stack 6 KB -> 10 KB; `log_last_panic()` in
main.c. The boot-time index verify intended for the same image never reached
gallery.c (found on 2026-09-06 when 0.4.46 booted without its line); it ships
in 0.4.47. Result recorded below after the flash.

### DELETE ALL: PASS on the 1540-capture card - 0.4.43, 2026-09-05 evening

The operator declared the historical card expendable (every capture on it was
bench test material) and ran Delete All from the STORAGE screen with its
confirm dialog. Telemetry only from the host; no delete command was issued
over KDP.

- Start 18:58, "delete all photos: 1540 captures". Free space climbed from
  28,653 MB in steps while KDP reads were refused BUSY by the gallery holding
  the card between batches; SD errors 0 throughout; internal RAM steady at
  105 KB; gallery task minimum unchanged at 2,224 B.
- 19:14:47 "delete all photos done: 1540 removed", no "remain that were not
  indexed" line: the index held exactly what the card held. About 16 minutes
  for 1,540 folders, 32 per turn, yielding between batches.
- Before reboot: MEDIA_LIST total 0 in 1.2 s, no stale flag; queue pending 0,
  uploading 0, failed 0, cardPending 0, scanComplete true - the eight jobs
  queued when the wipe began were forgotten with their folders, none left
  dangling; free space 29,812 of 29,812 MB.
- After reboot (boot-148): MEDIA_LIST total 0, queue clean, scanComplete
  true, SD errors 0. Nothing came back. The recovery reserve was held again
  after the reboot (DMA block 31 KB), confirming the 15 KB reading earlier was
  a long session, not a code change.
- Second press: at zero photographs the Delete All row is dimmed by design.
- Not exercised: unrelated files on the card (none had been placed).

**DELETE ALL: PASS.** Single delete follows on fresh captures.

### Release closure: C6 reset resume, renders, resources - 0.4.43, 2026-09-05 evening

**C6 RESET RESUME: PASS (bench).** Boot-147, uptime 3.5 h, 100 captures and
154 uploads behind it. Dev API killed; one grouped capture (4/4) queued;
`C6_RESET_BENCH`. +9 s C6_BOOTING, **+17 s IP_READY**, same P4 session, no
panic. A grouped capture during the recovery: 4/4. API back: the pending
upload went by itself (uploaded 89 -> 91), then pending 0 / cardPending 0 /
scanComplete true / failed 0. `serverState` read unreachable while the API was
down and reachable one poll after it returned. A second cycle straight after,
with the reserve NOT held (below): +18 s to IP_READY, capture 4/4, recoveries
2, transportErrors 2 (one per reset, as expected).

**Resource flag, not a fault.** After the first recovery `recoveryReady`
read false and stayed false: largest DMA-capable internal block 15 KB, below
what the two reserve blocks need; internal free 106 KB, minimum 35 KB. The
0.4.27 three-cycle record had the reserve held before and after every cycle
with the DMA block back at 31 KB, but those cycles ran minutes after a boot.
This one ran after 3.5 h of uploads and captures, so the difference is heap
fragmentation over a session, not a code change in the recovery path; the
recovery itself worked twice without the reserve. A reboot re-arms it (boot
readings this morning: reserve held, DMA 31 KB). Watch item for #162: measure
the reserve after long sessions on the next release, do not redesign.

**Stacks at 3.5 h:** capture 5,780, cap1-4 5,824-5,836, kdp_server 1,864,
gallery 2,224 (5 KB stack), ui 2,568, upqueue 2,492, c6link 1,956, audio
1,472, touch 2,064, icons 2,280, power 2,088 B minimum free.

**Host renders of the 0.4.43 screens** (`firmware/p4/host_preview`, rebuilt
after its stubs had drifted and CI could not build it): ROLL shows the index
count, "COUNTING THE CARD" only while the scan is incomplete, UPLOADING NOW,
ONLINE; STORAGE shows Delete all photos live and Format card dimmed with
"Not available"; SHOOT shows "4/4 SAVED". The renderer draws with the
firmware's own ui.c, so these are the strings the panel draws; the operator
glance at the real panel is still the visual acceptance.

**Icons.** Operator decision 2026-09-05: the Windows 98 shell icons stay.
The project is not sold or published; builds are for the owner's own units.
The notices and the REUSE override keep stating that no licence is held, and
the release stop-gate in `docs/RELEASING.md` applies only if a binary is ever
distributed (#134).

**Release artifacts (private builds).** camnode 0.4.43 built from HEAD in the
IDF 5.5.1 container: `01fe896a8a371569f1868936176baf4546f2bf0a746097b47bc7d4ae57505884`
(the nodes still run 0.4.38; the source between them changed only the version
string). P4: the bench image flashed and proven is `7e17f206ab4d…` (radio
config + `KINO_C6_RESET_BENCH=1`); the release candidate is the radio config
without the bench command, sha recorded in `dist/release/release.json` and
`SHA256SUMS` when built. `npm run release` runs version, licence, lint and
build gates and records `source.dirty`; the tree carries another session's
uncommitted hardware CAD files, so `dirty: true` is expected and stated.

**Not run here (operator):** Delete All and single delete on an expendable
card; the visual acceptance on the panel; mobile PWA; production deployment
and the real production E2E (kino.acronym.sk answers 404 - nothing deployed).

### Queue truth, automatic resume, and a console off the KDP endpoint - 0.4.43, 2026-09-05

Software-completion phase. Bench: KD4-D121BC on COM8, four nodes on camnode
0.4.38, dev API on the LAN (Docker Desktop had been off overnight, so the
device had parked 105 captures as failed by the time the API came back - the
outage was real, not staged).

**USB integrity.** 0.4.42 showed `discardedBytes: 92` on one KDP call; that is
console text on the KDP endpoint (`CONFIG_ESP_CONSOLE_SECONDARY_USB_SERIAL_JTAG`
was set by IDF default). 0.4.43 with `CONFIG_ESP_CONSOLE_SECONDARY_NONE`:
**0 discarded bytes, 0 resyncs over 39 calls** including GET_LOGS, MEDIA_INFO,
ROLL_STATUS polling and a grouped capture. The reply-loss item that has been
open since the first four-camera session is closed at its cause.

**Automatic resume.** Before the flash: pending 0, failed 105, cardPending 0,
scanComplete true, serverReachable true (with the API up again). After the
flash, on 0.4.43: link-up revive found nothing (the card had not been counted
yet); the first pass adopted 4 parked into RAM, counted 101 on the card; at
+10 min the probe woke one, the server answered, "3 parked job(s) back in
play, 101 more on the card", the pass adopted 32, and the queue drained in
waves of 32 at 3 to 4 uploads per 20 s: uploaded 4 -> 103, failed 101 -> 0,
by 14:36. No button was pressed. The ten-minute wait at boot is closed in the
same image by the first-complete-pass revive (code, unproven on the bench:
by the time it was flashed nothing was parked). Backend: 80 rows in 40 min,
80 distinct UUIDs, one Roll, 411 original frames for 103 captures, thumbs and
stills present, **0 duplicate (rollId, captureUuid) pairs** over the whole
table. Capture status columns read `processing` until a guest read converges
them (lazy by design; the PWA feed does it).

**serverState.** `unknown` at boot until the first exchange, `reachable`
after; `serverReachable` now false when the server does not answer.

**META commit.** A grouped capture on 0.4.43: 4/4, MEDIA_INFO shows the
committed META with the Roll id, written through META.TMP and rename.

**Resources.** Boot on 0.4.43: internal 93 KB free, minimum 83 KB, DMA 31 KB,
reserve held; gallery task 4,564 B minimum free on the new 5 KB stack (was
1,324 B idle and 1,248 B under the drain on 4 KB). Stack budget cost 1 KB of
internal RAM.

**Long offline test (Phase 16), 14:47 to 15:04.** Queue idle and card counted
(MEDIA_LIST total 1448). Dev API process killed, Wi-Fi left up: 40 grouped
captures, all accepted locally (4/4). During the outage `serverReachable`
read false and `serverState` unreachable; the queue held 31 pending plus one
in flight, parked nothing in the 60 s it was watched, spun on nothing. API
restarted: `serverState` reachable within one poll, drain 1 to 2 uploads per
16 s, the first window of 32 empty by 14:58, the remaining 8 adopted by 15:03
and done by 15:04 (the five-minute gap is the pass cadence while the window
sits empty and is the one latency worth trimming later). Final: pending 0,
uploading 0, failed 0, cardPending 0, scanComplete true, uploaded 40.
Backend: 40 rows for 40 UUIDs, 0 duplicates, every row on RRG8AZ with frames
1,2,3,4. **OFFLINE HOLD and RECONNECT AUTO SEND: PASS.** MEDIA_LIST returned
BUSY while the 40 captures were being written (the gallery held the card for
its index writes) - expected contention, not a count error.

**Roll switch during offline (Phase 17), 15:05 to 15:12.** ROLL_CREATE while
on a Roll is refused (INVALID_STATE "Already on roll RRG8AZ"): the contract
is leave, then create or join. ROLL_LEAVE (local, works offline) then
ROLL_CREATE "prov-b-43" -> A9C3F8, joined. API killed; 6 captures on B while
offline, `serverState` unreachable; ROLL_JOIN back to RRG8AZ while on B is
refused with the same truthful message - switching needs the server, and the
body says which Roll it is on. API back; LEAVE; JOIN RRG8AZ; 3 captures.
Drain to pending 0, failed 0, cardPending 0, scanComplete true, uploaded 49.
Backend: the 6 B captures are 6 rows on roll_eJ2j2cD75ARdpS8vViNNtw, the 3
A captures are 3 rows on roll__Mg6PTKzfodtJ7zxCjBoNA, frames 1,2,3,4 each,
0 duplicates, nothing relabelled by reconciliation. **ROLL SWITCH PROVENANCE:
PASS.** The device is back on RRG8AZ (bench-local).

**Soak (Phase 18), 15:12 to 15:20.** 40 grouped captures back to back on
0.4.43 while the queue uploaded behind them: 40 of 40 complete 4/4, 2.9 to
3.2 s per set (0.4.42 measured 3.8 s; the log text is off the USB link and
the queue no longer fights the gallery for the card on every draw). Node
deltas over the run: frames 0 (finder idle), shortRead 0, decode 0, UART
errors 0, CRC 0, resyncs 0, timeouts 0; all four node sessions unchanged
since 13:04 (boot-91, 20, 21, 17, power-on). Day total on this bench: 100
grouped captures (10 on 0.4.42, 90 on 0.4.43) and 154 automatic uploads.

**Closing snapshot, 15:20.** Internal 85 KB free, minimum 47 KB, largest DMA
31 KB, recovery reserve held. Stacks: capture 5,780, kdp_server 1,864, ui
2,568, gallery 2,224 B minimum free on the 5 KB stack (the 4 KB stack would
have been at about 1.2 KB; #162 budget intact). MEDIA_LIST 3.3 s, total
1537 = 1448 + 40 + 6 + 3 + 40, exact. Net: 0 transport errors, 0 reconnects,
0 recoveries. Card 28,653 MB free, no error. Queue still draining the soak
set (pending 23, uploading 1, failed 0) when the snapshot was taken.

**Not seen from here.** The ROLL screen strings (WAITING TO UPLOAD, STILL
COUNTING, NOT UPLOADED PARKED, SERVER NOT ANSWERING, UPLOADED SINCE POWER ON)
and the LOW suffix on the Storage screen are drawn by code the host cannot
read back; an operator glance at the ROLL screen during a drain is the visual
confirmation still owed.

### Delete All removes what the index holds, and tells the queue first - 0.4.42, 2026-09-05

**DELETE ALL CODE READY - DESTRUCTIVE TEST PENDING.** The wipe was reworked on
the index and proven only non-destructively; the 1,434-photograph bench card
was NOT wiped, and no Delete All was issued to the device at any point.

What changed. `gallery.c` lost its readdir wipe (`wipe_pass`, the count pass
that sized it, and the `WIPE_YIELDED` state). The new `wipe_step()` iterates
the index list in RAM - the same names the Photos row counts and `MEDIA_LIST`
pages - 32 items per turn under one `STORAGE_USER_UI` acquire, yielding to a
shutter between items. For each item it calls `upload_queue_forget(uuid)` BEFORE
`storage_capture_delete()`, so no job outlives its files: `rq_forget_action()`
is a pure rule (not in the list: nothing; the job in flight: drop after the
step returns, do not persist its result; otherwise: drop now), and every branch
re-arms the card-changed cursor so the parked-off-list recount stays truthful
(#167). When the last indexed item is gone the list is published empty,
`INDEX.TXT` is written at once (retried through `s_index_dirty` if a capture
holds the card), and a count pass looks for folders the index never held; if
any remain, a rebuild is owed and a second Delete All removes them. Progress
reads `gallery_media_count()`, so "DELETING n OF 1434" and "Photos 1434" cannot
disagree. Scope: the local card only - `STORAGE_CAPTURE_FILES` plus
`UPLOAD.JSON` and its temp, `rmdir` refuses a folder holding anything else, and
nothing on the remote Roll is touched. Lock order: the queue takes the storage
lock before its list lock and never the reverse; the wipe takes storage then
the list lock, so the call into the queue from inside the wipe cannot invert.

Host matrix. roll-queue 1,393 -> 1,407 checks (forget matrix over the three
list states, and shape-blindness across queue positions); gallery-index
173 -> 188 (SIZES now includes 1434, 1435 and 4096, the card and the cap);
fourteen suites green. Bench, default and radio configurations build.

A gate tried and withdrawn, measured. The first 0.4.42 image also required a
committed `META.JSON` before the walk counted a folder (one `stat()` per entry,
before the known-name check). On this card it held the card for about 3.5
minutes after a boot that rebuilt: `MEDIA_LIST` was refused `BUSY: the camera UI
(task gallery) holds it` from 18:57 to 19:00:06. A `stat()` is a linear lookup in
a 1,435-entry FAT directory, and the gate paid it for every folder on every pass,
where the 0.4.41 walk read one `META.JSON` per UNKNOWN name only. The verify
count pass did not share the gate, so the two totals could disagree and force a
rebuild on every boot. Withdrawn; the shipped 0.4.42 walk is the 0.4.41 walk.
Same card, same sequence (boot, one capture within 15 s, upload queue scanning):
the gallery held the card about one minute (02:37:0x to 02:38:02), `MEDIA_LIST`
answered in 2.7-4.3 s once released, and the total went 1436 -> 1437 as the
index write for the new capture landed - the file lags one capture until the
queue lets the write through, then agrees. Husks (folders without META) stay
the boot sweep's business, and Delete All removes them too.

Non-destructive verification on the shipped image (boot-141+, COM8, nodes on
camnode 0.4.38): firmware reads 0.4.42; grouped captures 3,567 ms and 3,867 ms,
4/4 frames, no regression; `MEDIA_LIST` 3.2 s at +4 s from boot with the queue
scanning; internal RAM 86 KB free, minimum 51-72 KB, DMA 31 KB, recovery reserve
held; stacks unchanged except the gallery task at 1,324 B minimum free (the
0.4.41 watch item was 1,328 B; still a watch item, not a fault).

What the destructive test must show, on a card that can be lost: Photos and
`MEDIA_LIST` total go to 0; `INDEX.TXT` header reads `0 0`; the upload queue
reports no pending, uploading or failed job for a wiped capture; non-capture
files on the card survive; a second Delete All on the empty card is a no-op;
power off mid-wipe leaves a card whose next boot rebuilds to exactly the
survivors. Not run here.

### The fresh-frame predicate closes the finder-idle stale frame - 0.4.40, 2026-09-04

The half of the 0.4.38 proof that was owed. Operator put the body off the SHOOT
screen; the pump being stopped was verified rather than assumed - preview frame
counters static at 0 and `fpsX10` 0 on all four - and re-verified after the
P4 reflash, because a reboot could have put the UI back on SHOOT.

| | frameBeforeEdge | node fb_get, median | per-set totalMs, median |
|---|---|---|---|
| 0.4.31 finder idle, no predicate | **385 of 393 (98%)** | 56 ms | 3,125 |
| 0.4.38 finder live, predicate | 0 of 396 | 112 ms | 3,257 |
| **0.4.40 finder idle, predicate** | **0 of 423 (0%)** | **112 ms** | 2,880 |

**98% to 0%.** The node's `fb_get` now sits at exactly one frame period where it
used to return in 56 ms - half a period, the signature of handing back a frame
already in flight. That is the predicate firing, and 112 ms is what it costs to
photograph the moment asked for instead of the one before it. Per-set time did
not rise: the four-camera transfer dominates.

100 of 100 accepted, 99 sets with four frames, **zero** shortRead on any
channel, no CRC, no node reset (sessions 90/19/20/16 unchanged), node heap
7,242 KB unchanged, P4 internal 86 KB free with a 65 KB minimum and the reserve
held, `transportErrors=0`.

The 423 frames span 108 sets rather than 100: eight sets came from an aborted
run earlier the same hour, also finder-idle with the predicate on camnode
0.4.38, so they measure the same condition and are included rather than
silently dropped.

**Verdict: FRESH FRAME PREDICATE PASS.** Finder-idle stale frames are
eliminated and finder-live behaviour is unchanged.

### The sensors were phase-aligned to 5 ms, by accident, and it held

Not looked for, and it is the most useful thing this run produced.

`syncToFrameUs` across each set, taken circularly so a set straddling a frame
boundary is not read as a near-full-period spread:

```
set   2   spread 5306 us    cam1=51819 cam2=52938 cam3=57125 cam4=56136
set  25   spread 5101 us
set  50   spread 4895 us
set  75   spread 4851 us
set 100   spread 4881 us

99 sets: median 4895 us   p95 5179   max 5306   min 1240
4 of 99 sets straddled a frame boundary
```

**Median 4.9 ms where the same measurement gave 85.9 ms on 0.4.31 and 37.6 ms
on 0.4.38** - and stable across eight minutes, with the same camera ordering
every set and the spread shrinking about 425 us over the run, which is 0.9 ppm
and agrees with the 1.6 ppm relative rate measured independently.

Why: reflashing the P4 cuts node power, so all four nodes took a power-on reset
together and ran `esp_camera_init()` within milliseconds of each other. Their
sensor streams therefore started together, and the residual 4.9 ms is the
spread in node boot and init time.

**What this means for V2, stated carefully.** It is an accidental demonstration
of the phase-alignment concept: a simultaneous sensor start aligns frame phase,
and at 1.6 ppm the alignment holds for a long time. It also reframes every
earlier spread figure in this document - 42 ms and 85.9 ms were measured with
sensors that had started at *different* times, so they are a property of
unaligned start rather than of the architecture.

It does not mean synchronization is solved. This is frame START, not exposure;
4.9 ms is still more than twice `gradeSkew()`'s 2 ms usable threshold and sits
at the edge of its 5-10 ms motion-contaminated band; and the alignment
mechanism here - node boot timing - is the crudest one available, with tens of
milliseconds of jitter in principle. The proposed edge-triggered restart
replaces it with an ISR and an SCCB write, which should do far better. V2-C
remains unrun.

### The card said zero photographs - 0.4.39, 2026-09-04

The reported defect: the camera shows 0 pictures over a card holding well over
a thousand, and Delete All is greyed out because of it. Four separate faults,
found by audit and then measured on the card.

**1. Delete All is gated on the gallery screen's count.** `ui.c` drew the
Photos row from `gallery_total()` and enabled Delete All on
`gallery_total() > 0`. That figure is the gallery LIST's length: capped at
`MAX_SCAN` (240) and **zero until the first walk has published**. So a card of
1,300 photographs reads 240 at best and 0 before the walk finishes - and the
zero disables the only way to clear the card.

**2. Four-camera captures listed as blanks.** `media_meta()` in kdp_server.c
read META.JSON into `s_meta_buf[1024]`. A four-camera document is 2,301-2,313 B
on this card. The fread truncated it, cJSON refused it, and every four-camera
capture came back `status: unknown, frameCount: 0`. **Measured before and after
on the same five captures:**

```
before   1de2d441  status=unknown   frames=0
after    1de2d441  status=complete  frames=4
after    ccec72d2  status=complete  frames=3   (a truthful degraded set)
```

This is the third time a fixed buffer smaller than a four-camera META has cost
this project a defect - #168 was the Roll-provenance reader at 2048 B. The
buffer is now 4096, the same bound upload_store.c settled on.

**3. `MEDIA_LIST` takes 81.7 s on this card**, because `media_scan()` opens
META.JSON for every one of ~1,325 directories to sort by capture time. Any
client times out, which is the other way the count reaches a UI as nothing.
Unfixed: it needs the gallery's persisted order index (`gallery_index.h`)
rather than re-reading the card, and that is too large a change to land
untested. A TODO marks it in place.

**4. `total` counts directory entries, not photographs.** `media_scan` counts
everything readdir returns that is not a dotfile and not the index file - no
capture-name check, no META requirement - so it reported **1325** where the
photograph count is lower. Applying the eligibility rule there was tried and
reverted: a `stat()` per entry pushed the command from 81.7 s past the 150 s
client timeout. It belongs in the index-based rewrite with the rest.

**The fix that did land.** `storage_media_count()` in storage.c: one
authoritative walk, the product's eligibility rule - a capture-shaped directory
holding a committed META.JSON is one photograph, whatever it holds inside -
exhaustive with no scan horizon, and bounded memory because it counts rather
than collects. `storage_media_count_cached()` serves the draw path and
`storage_media_count_invalidate()` is called from `gallery_note_added()`,
`gallery_note_removed()` and `gallery_delete_all()`. The Photos row and the
Delete All gate now read it instead of `gallery_total()`.

One bug worth recording from writing it: the first version called
`storage_acquire()`, but `MEDIA_LIST` already runs inside `with_card()` holding
the same non-recursive lock, so the count timed out after two seconds and
silently answered -1. `storage_acquire_unless_held()` exists for exactly this
and is what it uses.

**Status: LOCAL MEDIA COUNT NOT PROVEN.** The device-side count is implemented
and the summaries are fixed and measured, but the Photos row is on the camera's
own screen and this session cannot see it, and `MEDIA_LIST`'s `total` still
reports directory entries. Delete All's enumeration was not reworked and no
destructive test was run - the bench card's photographs are intact.

### The preview collapse is the upload queue's card scan, not the cameras - 0.4.38, #159, 2026-09-04

Three runs of the same script on the same hardware, separated only by what the
Roll queue was doing. Preview drops over ten minutes of pure streaming, no
captures:

| queue state at start | run | cam1 | cam2 | cam3 | cam4 |
|---|---|---|---|---|---|
| settled, `scanComplete=true` | 22:51 | 0 | 0 | 0 | 0 |
| **cycle owed, `scanComplete=false`** | 00:18 | **451** | **406** | **339** | 22 |
| settled, `scanComplete=true` | 02:03 | 3 | 0 | 0 | 0 |

In the middle run preview throughput also halved - about 3,500-4,400 frames per
channel against roughly 8,000 in the clean runs - while `nodeMs`, the time a
node spends inside `fb_get` for a capture, stayed at **112 ms in every run**.
The sensors never changed rate and the capture JPEG sizes never moved, so this
is not the sensors, the light, or the links. It is the P4: with a
reconciliation cycle owed, the queue worker walks 800+ capture directories,
holds the storage lock and floods the SD bus, and the preview pump loses whole
transfers to it (`shortRead`, `crcErrors` zero throughout).

**CAM4's apparent immunity in the middle run was a symptom, not a property.**
It took 22 drops while its siblings took hundreds; with the queue settled all
four read zero. Nothing about CAM4's wiring explains it and nothing needs to.

**And the per-channel outlier moved.** Under capture load in the 02:03 run -
9 captures, 9 accepted, 8 with four frames - `shortRead` was cam1 194, cam2 27,
cam3 **0**, cam4 8. CAM3, the channel this bench has called hardware-suspect
four times, was the cleanest. Whatever the load-dependent drop mechanism is, it
does not live on CAM3.

### CAM1 power integrity after the reseat - inconclusive, 10 minutes

The operator reseated CAM1's power path, then disconnected and reconnected all
four cameras. Every node came back with its session counter advanced by exactly
one and reason `power-on` - cam1 88->89, cam2 17->18, cam3 18->19, cam4 14->15 -
so each took one explained reset and, because those NVS counters are per-board
fingerprints, **no node changed position**.

A 10-minute run then showed **zero node session changes** on any channel.

**Classification: NOT REPRODUCED, and that is weak.** At the observed rate of
roughly one spontaneous reset per node per few hours, ten minutes has very
little chance of catching one; absence here is not evidence the reseat worked.
The hour-long soak this needs was stopped at ten minutes when the operator
disconnected the cameras. `NODE_POWER_ISOLATION.md` holds the procedure.

**Two instrument artefacts to score against, both found the hard way.** A
single `online`/`sensorDetected` false sample taken while that channel is
transferring a capture is not an outage - the frame counter keeps advancing;
only sustained offline with a frozen counter counts. And a session field that
reads back empty is not a reset - a reset reads `boot-N -> boot-N+1`, never
`boot-N -> ""`. Both produced false alarms in this session's logs before being
guarded.

### A photograph is armed after the command that asked for it - camnode 0.4.38, 2026-09-04

The freshness gap recorded in `SYNC_FEASIBILITY.md` closed in the node's own
capture predicate. One line of condition, no new state, no protocol change.

`node_server.c` already released and re-took any frame armed before the last
encoding change, bounded at three retries. The reference instant now also
includes the command:

```c
const int64_t encoding_us = camsensor_encoding_changed_us();
const int64_t must_start_after = encoding_us > cmd_us ? encoding_us : cmd_us;
```

so freshness is a property of the capture path rather than a side effect of
whether a UI happens to be draining the node's one-deep preview queue.

**Finder-live regression run**, 100 grouped captures, all four nodes on 0.4.38,
against the 0.4.37 finder-live baseline of the same size:

| | 0.4.37 | 0.4.38 |
|---|---|---|
| sets accepted | 100 of 100 | 100 of 100 |
| sets with four frames | 99 | **100** |
| frames carrying an error | 1 (cam3) | **none** |
| **frameBeforeEdge** | 0 of 397 | **0 of 396** |
| per-set totalMs, median | 3,994 | **3,257** |
| per-set totalMs, p95 | 4,426 | 3,379 |
| dispatch spread, median / max | 212 / 412 us | 167 / 380 us |
| frame-start spread, median | 42.0 ms | 37.6 ms |

The predicate **never fired**, which is the intended result in this condition:
the preview pump had already drained the queue, so the first frame was already
armed after the command. Per-set time did not rise - it fell by about 740 ms,
which is the burst running without the one dropped frame and the one refused
camera the 0.4.37 run carried, not an effect of this change. Frame-start spread
is unchanged in distribution; it is dominated by random sensor phase and this
change does not touch that.

Node health across the run: no reset on any node (session counters 87/17/18/13
unchanged start to end), heap 7,242 KB unchanged on all four, sensors detected
throughout. P4: 88 KB internal free, 28 KB minimum, reserve 2/2, no reset,
`transportErrors=0`, `reconnects=0`. Queue took the 100 new captures and
reported `scanComplete=false` while they drained, as #167 requires.

**Half proven, and the other half needs one touch on the device.** The
finder-idle case - where 385 of 393 frames started before their own shutter
edge on 0.4.37 - cannot be produced from the bench: `ui.c` calls
`viewfinder_run(s_screen == SCR_SHOOT)`, so the preview pump runs exactly while
the body is on the SHOOT screen and nothing over KDP changes that. With the
body on any other screen, re-run

```powershell
& fresh38.ps1 -Scenario 'fresh38idle' -Shots 100
```

and `frameBeforeEdge` should read 0 where 0.4.37 read 98%, with per-set time
about one frame period (~112 ms) higher because the retry now fires. That is
the number this fix exists to move, and it is the one still owed.

### CAM1's node has power-cycled 85 times; the others 11 to 16 - 0.4.37, #159, 2026-09-03

> **Corrected 2026-09-04: the counter is a LIFETIME total, not a rate.**
> `main.c`'s `next_boot_count()` keeps the count in NVS under key `boot`,
> incrementing every boot and surviving an app-only flash, so it counts every
> power-up the node has ever had including bring-up and every reflash. CAM1
> was the first node wired on this bench ("First camera on the wire,
> 2026-08-28"), so a higher lifetime count has an innocent explanation and the
> 85-against-11 differential is a weak prior rather than evidence of a current
> fault. `resetReason` is sticky in the same way: it describes the last reset
> whenever that was, so a node reads `power-on` indefinitely after one power
> cycle.
>
> What survives from this section: CAM1 took **one observed spontaneous
> power-on reset in session** - the recovery from its 9-minute wedge at about
> 23:47 - and CAM4 took one between 23:56 and 00:15. Only a DELTA measured
> over a controlled window establishes a rate, which is what the CAM1
> power-integrity soak exists to do.

The number that names the fault. Read from `GET_CAMERA_INFO`'s per-camera
`node` object immediately before the 0.4.38 node flash, with nothing having
been written to any node in this session:

| cam | node session | node reset reason | uartErrors | latency ms |
|---|---|---|---|---|
| **cam1** | **boot-85** | **power-on** | 847 | 52 |
| cam2 | boot-15 | usb | 703 | 6 |
| cam3 | boot-16 | usb | 923 | 49 |
| cam4 | boot-11 | usb | 444 | 44 |

Every node runs the same image from the same build, has been powered for the
same time and been flashed the same number of times by this bench. CAM1 has
taken roughly seventy more resets than its siblings, and its reason is
`ESP_RST_POWERON` - the node maps `ESP_RST_BROWNOUT` to "brownout" separately
(`node_server.c:74`), so this is not the brownout detector firing: the rail
went below the power-on-reset threshold and came back.

**This is the mechanism behind the operator's original report** of CAM3
"shutting down and disconnecting" and behind tonight's CAM1 outage. It is a
node **power integrity** fault - a marginal supply or connector on that
channel - and not a sensor, ribbon or UART-signal fault.

**It also clears CAM3 of this particular charge.** CAM3's node is on boot-16,
beside cam2's 15 and cam4's 11. CAM3 is not power-cycling abnormally; its
load-dependent `shortRead` excess is a separate and much milder problem, still
unresolved.

**The outage, in sequence.** CAM1 read `online=False state=offline
sensorDetected=False` with its preview counter frozen at 46,518 for at least
nine minutes, while the link layer stayed alive (rx creeping, timeouts
climbing, `crcErrors=2` - the first CRC on any channel). Its boot reason at
that point was still `usb`. It then recovered by itself, and the reason had
changed to `power-on`: the node power-cycled to escape the wedge rather than
being recovered. While it was wedged the other three channels accumulated
`shortRead` drops fast (cam2 53 -> 529, cam3 297 -> 708, cam4 94 -> 177); once
CAM1 was back, a 122 s window measured **zero** drops of any kind on all four
at about 1,400 preview frames each. So **one wedged channel degrades the whole
preview bank**, which matters for every future measurement: a run taken while
any channel is down is contaminated.

The P4 was healthy throughout - 88 KB internal free, 28 KB minimum, reserve
2/2, no reset, `transportErrors=0`, `reconnects=0` - so this is not P4 supply
or P4 software.

**Next action is hands-on and it is first in the swap matrix now:** CAM1's
power path. Its USB feed and its JP1 supply and ground, reseated and then
measured over a soak. A reset counter differential of 85 against 11 is
diagnosable by substitution in one step.

### CAM1 went offline after 2.6 hours of streaming - 0.4.37, #159, 2026-09-03

Recorded because it happened while nothing was being written to any node, and
because it is a different and more serious failure than the CAM3 outlier this
session set out to isolate.

**State**, sampled six times over 90 s from `GET_CAMERA_INFO` and
`CAMERA_LINK_STATS`:

```
cam1 online=False state=offline sensorDetected=False frames=46518 (frozen)
     link connected=False  rx=146,578->146,585  timeouts 685->720  crcErrors=2
     lastNodeBootReason=usb  lastError=TIMEOUT
cam2/cam3/cam4 online=True state=ready sensorDetected=True, frames climbing
     (51,936 / 54,684 / 57,127)
```

**What it is not.** The node did **not** reboot - `lastNodeBootReason` is
unchanged and rx still creeps up, so the link layer is alive and answering
occasionally. No node USB console was opened at any point in this session's V2
work, no node was reflashed, and no sensor register was written; the only
traffic was read-only KDP queries. So this is not the console-reset artefact
recorded earlier in this document.

**What it looks like.** The node is running but its camera pipeline has
stopped: `sensorDetected` false and the preview frame counter frozen while the
other three climb. `crcErrors=2` is the first CRC on any channel this session -
every earlier fault was `shortRead` with CRC zero - so this is a different
signature.

Preceded by about 2.6 hours of continuous four-channel viewfinder streaming
plus roughly 250 grouped captures and 242 uploads. Internal SRAM on the P4 was
88 KB free with a 28 KB minimum and the reserve held 2/2, so the P4 side is not
starved.

**Not recovered, deliberately.** There is no KDP camera-reset command
(`CAMERA_STATUS`, `ARM`, `TEST`, `CAPTURE`, `PREVIEW`, `CALIBRATE`, `PHASE`,
`FOCUS`, `LINK_STATS`, `LINK_STATS_RESET` - none re-initialises a node's
sensor), so recovery needs a node power cycle, which is a hands-on action. The
state was preserved and reported rather than cleared, because clearing it
destroys the only evidence.

**Consequences for the plan.** CAM1 was the node nominated for the V2-A/B
single-node experiment as the known-healthy channel; it is now the least
healthy. Two channels have now shown distinct faults - CAM3 load-dependent
`shortRead` with no CRC, CAM1 a hard stop with CRC - which makes the hands-on
swap matrix in `CAM3_SWAP_MATRIX.md` more urgent and suggests widening it to
CAM1 rather than treating CAM3 as the single suspect.

### CAM3 is not a streaming outlier - reliability bench C0, 0.4.37, #159, 2026-09-03

The channel that has been called hardware-suspect four times, measured properly
for the first time: 10 minutes of live viewfinder with no captures, then 100
grouped captures, one command per configuration
(`cam_reliability.ps1 -Config <name>`). Per-camera counters come from
`GET_CAMERA_INFO`, which carries `viewfinder.frames` and `viewfinder.drops`
keyed by reason for all four channels, plus `CAMERA_LINK_STATS` per channel.
**No node USB console was opened**: on a native-USB XIAO that is a reset, and a
reset is indistinguishable from the fault being hunted.

**Phase 1, streaming only, 10 minutes.**

| cam | preview frames | shortRead | oversize | noLink | decode | timeout | retries | CRC |
|---|---|---|---|---|---|---|---|---|
| cam1 | 7,962 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| cam2 | 8,054 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| cam3 | 7,935 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| cam4 | 7,835 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

Zero of everything on all four, about 8,000 frames each, zero offline samples,
no node reset. **Under pure streaming CAM3 is not an outlier at all** - it is
within 1.5% of cam1 on frame count.

**Phase 2, 100 grouped captures with the finder still live.** 100 of 100
accepted, 99 sets with four frames, 0 refused. Counts are over the phase, and
the shortRead column is preview frames dropped while the captures ran.

| cam | capture frames | frame errors | shortRead | timeout | retries | CRC |
|---|---|---|---|---|---|---|
| cam1 | 100 | 0 | 0 | 2 | 0 | 0 |
| cam2 | 100 | 0 | 0 | 4 | 0 | 0 |
| cam3 | 99 | 0 | 4 | 8 | 0 | 0 |
| cam4 | 100 | 0 | 1 | 3 | 0 | 0 |

Node boot reason unchanged on all four, every rx counter monotonic, no CRC
error anywhere, internal SRAM minimum 28 KB with viewfinder, captures and
uploads together, reserve 2/2.

**What this establishes, and what it does not.** CAM3's excess is real but
**load-dependent and small**: nothing at all when only streaming, roughly two
to four times the others under capture load, on counts of 4 against 0, 0 and 1.
Every failure is recovered by a retry and no photograph was lost. The
CAM3-specific mode is `shortRead` - a transfer that begins and is truncated -
with `crcErrors` zero, so the bytes that arrive are sound and simply stop.

The lifetime figure that started this hunt, 297 shortReads on cam3 against
53-94 on the others, is **contaminated** and should not be quoted: part of that
count was accumulated during the operator error recorded above, where opening
the four node USB consoles reset three nodes and put the links into a timeout
storm. The clean numbers are the two tables here.

**Root cause: NOT ISOLATED.** Distinguishing the P4 UART channel from the XIAO,
the OV3660 module, the ribbon and the connector needs physical swaps, one
variable at a time, which this session cannot perform. The bench above is the
comparable measurement each configuration needs; the procedure is in
`firmware/docs/history/CAM3_SWAP_MATRIX.md`.

### The viewfinder is the sync variable - finder-live baseline, 0.4.37, #165, 2026-09-03

100 grouped shutters with the live viewfinder running on all four channels, on
0.4.37. **Nothing in the sync path changed since 0.4.31**: same node image
(camnode 0.4.31), same 200 us `SYNC_OUT` pulse in `capture_fire()`, same
generation attribution, same 10 ms dead time. The only variable is the
viewfinder, which was uncontrolled between the 0.4.30 and 0.4.31 runs and made
them non-comparable. This run closes that.

`syncToFrameUs = frameStartUs - syncEdgeUs` is the only cross-node comparable
quantity: each node measures its own frame start against the same physical
edge, with no shared clock. Distributions, not averages.

| | 0.4.30 finder LIVE | 0.4.31 finder IDLE | 0.4.37 finder LIVE |
|---|---|---|---|
| sets | 100 | 100 | 100 |
| sets with four usable frames | 91 | 96 | **98** |
| frame-start spread, median | 46.6 ms | 85.9 ms | **42.0 ms** |
| spread p95 | 105.8 ms | 99.9 ms | 102.8 ms |
| spread max | 109.7 ms | 101.0 ms | 108.0 ms |
| spread min | 10.1 ms | 47.0 ms | 14.4 ms |
| frames that started BEFORE the edge | 0 of 391 | **385 of 393 (98%)** | 0 of 397 |
| edge -> command, median | 18.6 ms | 2.1 ms | 17.1 ms |
| stale-generation | 6 | 0 | 1 |

**0.4.37 finder-live reproduces 0.4.30 finder-live**, which is the result that
matters for comparability: median spread 42.0 against 46.6 ms, freshness 0%
stale in both, command landing 17.1 against 18.6 ms after the edge. The queue
work of this session did not perturb the sync path, and the 0.4.31 numbers were
a different experiment rather than a regression.

**What the viewfinder does, at n=100 each.** Running, it costs 15 ms of command
latency (the node is mid-stream when the trigger arrives) and buys freshness:
every returned frame started after the shutter's own edge, and the spread
halves, 85.9 -> 42.0 ms. Idle, the command lands in 2.1 ms and 98% of returned
frames started BEFORE the edge - the driver hands over the buffer it already
had, so the photograph predates the shutter that asked for it. For a
photograph, freshness is not optional, so the finder-live condition is the one
the product ships in and the one to measure against.

**Dispatch is not the problem, and has not been since it was first measured.**
Command dispatch spread across the four channels: **median 212 us, max 412 us**
over 100 shutters, against the 100-400 us trigger-distribution target in
`docs/HARDWARE.md`. Frame-start spread is 100 to 500 times that, and is bounded
by the 112.4 ms frame period. The dominant term is free-running sensor phase.

**Against the target.** `gradeSkew()` in `packages/kdp/src/protocol/timing.ts`
calls under 2 ms usable and over 10 ms "not a synchronized capture", for
*effective exposure*. Frame-start spread alone is a median of 42 ms and a p95
of 103 ms. `firmware/docs/history/SYNC_FEASIBILITY.md` already records that the V1 exposure
target is unreachable on free-running OV3660s; this run measures the gap at
n=100 under the shipping condition rather than inferring it.

**Verdict: SYNC BASELINE MEASURED.** Not met, and not measurable as exposure -
frame start is what the instrument can see. What it is measured against is now
one condition, stated, with 100 sets on each side.

**Delivery and the links, during the same run.** All four cameras answered all
100 shutters; 99 sets stored four frames and one stored three (`cam3`, one `no
answer in 4000 ms`). Per-set total 3,994 ms median. No node rebooted at any
point - `lastNodeBootReason` unchanged on all four and every rx counter
monotonic. Internal SRAM minimum fell to **28 KB** with the viewfinder, the
captures and the uploads all running, the lowest yet seen; the recovery reserve
held 2/2 throughout. The queue took the 100 new captures as they landed and
reported `pending=0` with **`scanComplete=false`** while 26 were still on the
card - the #167 invariant doing exactly what it was added for.

**CAM3's channel is worse than the other three, and it is not a reboot.** Over
67 s of viewfinder streaming with no captures: cam3 took 23 new timeouts
against 4, 6 and 5 on cam1, cam2 and cam4, and the P4's log names the mechanism
- `cam3 vf dropped shortRead, 3652B frame (68 since boot)`. Every one is
recovered by a retry, so no photograph was lost. A `connected=false` sample was
also caught on cam1 and was back inside 12 s: the flag is momentary between
frames after a timeout, so a single reading of it is not a disconnection. CAM3
stays hardware-suspect on its wiring and connector, which is the fourth
distinct incident on that channel; nothing was changed to chase it here.

### The card is the queue - 0.4.36, #167 #168 #166, 2026-09-03

KD4-D121BC, one 32 GB card holding 788 capture directories from every bench
session since 0.4.0, Roll RRG8AZ, four nodes on camnode 0.4.31 (unchanged - no
node, C6, capture, UART, SYNC or FLASH_EN behaviour is touched by any of this).
FLASH_EN stays physically disconnected.

**What the queue said before.** `pending=0 uploading=0 uploaded=0 failed=4`,
and by that reading the camera was done. It was not: capture
`cf9df964-5691-41e8-bd53-d974397067c9` held a `QUEUED` record with `attempts=0`,
`frameSlots [1,2,3,4]`, a `META.JSON` naming Roll `roll__Mg6PTKzfodtJ7zxCjBoNA`,
four frames and a thumb on the card (C1 158,319 B, C4 197,257 B, THUMB 13,548 B,
sizes matching its own META), and no row in the backend. Two full
reconciliation cycles and an `UPLOAD_QUEUE_RETRY` left it untouched.

**The prefix (#167).** `queue_scan()` bounded a pass at `SCAN_MAX_DIRS` (512)
and restarted from `opendir()` every time, so the bound was a prefix of the
card and the last 276 directories were unreachable - not slow, unreachable.
With the cursor, one boot's passes read:

```
reconcile: 512 dirs from 0,   ...
reconcile: 276 dirs from 512, ..., card seen
```

512 + 276 = 788. The second line is the region no earlier firmware had ever
examined.

**What was waiting there (#168).** The first pass over that region reported
**166 captures retired** for `no Roll provenance: capture none, record
roll__Mg6PTKzfodtJ7z` - the queue reading their META as naming no Roll while
their record named one. Their META does name one. The reader that answers that
question had its own 2048-byte buffer; a four-camera META is 2301 B and a
three-camera one is 1916 B. `fread` filled the buffer, cJSON refused the
truncated text, the roll id came back empty, and `rq_reconcile_action()` took
"empty" for "the photograph was taken off a Roll" and retired it. RETIRE writes
nothing to the card, so the same wrong decision was taken again on every pass
and every boot. Three-camera captures fitted the buffer and uploaded, which is
why this looked like a four-camera transport problem for two firmware versions.

The same card, same directories, with one 4 KB bound for both META readers:

| | 0.4.35 (old reader) | 0.4.36 |
|---|---|---|
| retired for no Roll provenance | 166 | 0 |
| admitted as QUEUED | 0 | 32, then the window was full |
| admitted as FAILED (parked) | 4 | 0 |
| unreadable | 0 | 0 |

**A measurement error of my own, recorded because it changed a conclusion.**
0.4.33, 0.4.34 and 0.4.35 were built with an overlay list that did not include
`upload_store.c`, so none of those three images carried the reader fix at all,
and their bench readings describe the old reader. The counts above are the
first that measure it. The overlay is per-file by design (a peer session shares
this checkout), which is exactly how a file can be left out of it; the fix is
to read the build's own `overlay` lines rather than to trust the intent.

**Boot-time budgets on this card, for the record.** The orphan sweep in
`storage.c` has the same shape of bound as the scan did - `SWEEP_MAX_DIRS` 512
and a 3 s budget - and reports `capture sweep left 541 dirs for the next boot`,
so it reaches about 247 directories per boot and successive boots reach further
in. That is housekeeping and not a photograph at risk, and it is not changed
here. (0.4.63, #245: the budget is 800 ms, so a boot reaches fewer directories
and the cursor carries the rest. The boot logs `orphan sweep N ms` and `first
frame lit N ms after start`; neither is measured on this card yet.)

**The backlog, uploaded.** With the reader fixed the same card drained without
an operator touching anything: 32 captures admitted per pass, the RAM window
draining to 0 and refilling from the cursor, and **166 of 166 uploaded with 0
failures**. `cardPending` was observed counting down (5, then 0) and
`scanComplete` went true when the card had been walked end to end with nothing
owed - which is the reading that used to be indistinguishable from a queue that
could not see its work. Backend rows 1171 -> 1327, so +156 for 166 completions:
ten of them were already registered by an earlier attempt and the server is
idempotent on `captureUuid`, which is the intended outcome and not a loss.
`cf9df964` finished with a row on Roll `roll__Mg6PTKzfodtJ7zxCjBoNA` carrying
four originals and one thumb. Internal SRAM held throughout: 60-90 KB free,
**49 KB minimum**, recovery reserve 2/2, so the #162 headroom is unaffected by
a 166-capture drain.

**A completed cycle is not a permanent claim.** 42 grouped shutters taken back
to back, faster than the queue drains: 29 completed, 13 were left with work on
their records - two read back as `QUEUED` with `attempts=0` and
`ORIGINALS_UPLOADING` with two of three frames confirmed - and the queue said
`pending=0 cardPending=0 scanComplete=true`. `cycle_complete` was set by the
first pass ever to reach the end of the card and never cleared, so
`rq_scan_more()` answered false and no cycle was scheduled to find them. With
the flag made per-cycle and every enqueue marking a cycle owed, the same 42
captures ended **42 of 42 in the backend, three originals each, none missing**,
found by reconciliation with no manual enqueue. All 42 were three-camera sets:
one camera was dark for every shot of that burst, which is the hardware fault
noted below and not a queue result.

**The long offline hold, with the API actually stopped.** 0.4.37, the API
process killed and its health endpoint refused for the whole run. 42 grouped shutters,
all 42 accepted and committed to the card, `uploaded=0 failed=0` throughout,
the RAM window holding 31 and the other ten refused at the shutter with their
records written - and `scanComplete` reading **false** for the whole hold,
which is the reading that used to be true. The API returns, and with no manual
enqueue:

```
21:19:39  pending=0  uploaded=+32  cardPending=0  scanComplete=false
21:21:25  pending=9  uploaded=+32  cardPending=0  scanComplete=true
21:22:28  pending=0  uploaded=+42  cardPending=0  scanComplete=true
```

The window drains to empty at 32, the queue refuses to call itself done, the
owed cycle then finds the ten it never held, and only after those upload does
`scanComplete` and an empty window mean what it says. Backend: **42 of 42
captures, one Roll, none missing**. Internal SRAM 86 KB free, 54 KB minimum,
recovery reserve 2/2.

**CAM3 was dark for both bursts, and that is a hardware incident.** Across the
84 grouped shutters of the two 42-capture runs, cam1 and cam2 delivered 84
frames each, cam4 delivered 82, and **cam3 delivered none**: 39 of its 42
attempts came back `node refused the capture` and 3 `no answer in 4000 ms`. So
every set stored three frames and the backend holds three originals for each,
which is the correct queue behaviour for a partial set (#164) and is what these
runs measure. CAM3 has now failed on the bench four times and stays
hardware-suspect; it is not diagnosed here, and no node, sync, ISR or sensor
code was touched.

**A settled job leaves the list (#166).** The COMPLETE drop used to sit after
the record write, which returns early when a capture holds the card - so the
job stayed in the RAM list as COMPLETE for ever, invisible to `pick_job()`,
unrevivable by retry, and counted as `pending`. Dropping it when it settles is
what let `pending` be trusted for the measurements above; without it the 166-
capture drain could not have been read at all.

### The sync edge is trustworthy, the phase model is not - 0.4.31, #165, 2026-09-03

Second half of the synchronization baseline: close the edge-integrity question,
write the target down, and only then decide whether a phase-aware capture is
worth building. The answer to the last one turned out to be no, on the
evidence, and that is the useful result.

**Edge integrity, and it was two different faults.** The baseline refused nine
of 557 attributed frames as `stale-generation`. Differencing every camera's
counter across the measured shutters separates them:

| | frames | what it was |
|---|---|---|
| bookkeeping | 4 | each followed a shutter in which that camera was offline. It saw that pulse; it simply had no reply to book it against, so its counter advanced by two while the P4 demanded one. Nothing wrong with the wire. |
| extra edges | 5 | counter advanced by 2, 2, 2, 4 and 6 with no shutter skipped, on cam4 (three) and cam2 (two). The line produced more rising edges than pulses. |
| missed edges | **0** | in 733 opportunities, no node ever failed to see a pulse. |

The first is now impossible to misreport: `pure_sync_classify` takes the number
of pulses actually fired since that camera last answered, so a camera that sat
out a shutter is held to +2 and not to +1 (host-tested, including the
CAP_000263-shaped case). The second is bounded by a 10 ms dead time in the
node's ISR - fifty times the 200 us pulse and five hundred times any ringing,
and two pulses can never legitimately be that close - with the **raw** edge
count kept beside the accepted one so ringing stays visible rather than being
filtered into silence.

**The 1000-pulse edge soak.** `SYNC_BENCH` (0x46, allocated since the protocol
was written and unimplemented until now) fires pulses with no camera attached
and holds every node to one accepted edge per pulse, polling all four after
every pulse so a bad pulse is reported by index. Ten calls of 100 pulses at a
100 ms cadence:

| camera | accepted | raw | rejected by dead time | polled missed | polled extra | edge timestamps monotonic |
|---|---|---|---|---|---|---|
| cam1 | 1000/1000 | 1000 | 0 | 0 | 0 | yes |
| cam2 | 1000/1000 | 1000 | 0 | 0 | 0 | yes |
| cam3 | 1000/1000 | 1000 | 0 | 0 | 0 | yes |
| cam4 | 1000/1000 | 1000 | 0 | 0 | 0 | yes |

**On an idle board the fan-out is electrically clean** - the dead time absorbed
nothing because there was nothing to absorb. So the extra edges were not in the
pulse train: they arrived during grouped captures, when four UARTs at 921600
baud, the card, the display and an upload are all switching. Under that load on
0.4.31: 100 grouped shutters, **zero `stale-generation` in 397 frames**,
against six in the same-sized 0.4.30 run. Edge integrity: **SYNC REFERENCE
CLEAN.**

**Per-node frame period.** From `fbGetUs` on trustworthy frames, median per
node: cam1 112,378 us, cam2 112,353, cam3 112,365, cam4 112,422. **70 us apart
across the four**, each node's own p5-p95 spread 300-560 us. The sensors run at
the same rate to one part in 1,600; the slow phase rotation seen in the
baseline is not explained by period differences (70 us per period is 3.7 ms
over a 6 s shutter interval, and the observed phase movement is 17-19 ms).

**Replay, before touching capture timing.** Two error terms, separated by
reducing each set modulo the sensor's own period:

- **Boundary index.** In 32 of 91 baseline sets a camera returned a frame one
  whole period later than the others. Removing it takes the median from
  46,633 us to 20,747 us and p95 from 105,656 to 52,752.
- **Inter-sensor phase.** What is left: median 20,747 us, p95 52,752 us, max
  54,642 us - a roughly uniform spread over half a period. No command timing
  removes this while the sensor decides when its own frame starts.

Then the model itself, replayed against the measured data:

| replay | median | p95 | max |
|---|---|---|---|
| measured, as taken | 46,633 | 105,656 | 109,703 |
| whole-period alignment with **perfect** knowledge of this shutter (upper bound) | 20,797 | 52,579 | 54,469 |
| **causal**: phase predicted from the previous shutter, which is what firmware could actually do | 56,378 | 112,266 | 112,356 |

The causal replay is **worse than doing nothing**, and the reason is measurable:
a camera's phase at the pulse moves by 16,823-18,872 us median between
consecutive shutters and by up to half a period at p95. Phase history does not
predict phase. Per the gate this work was given - implement only if the replay
is promising - **no phase-aware scheduler was written.** The upper bound needs
the phase of the shutter being taken, which means either a round trip per
camera immediately before dispatch or the reserved `NL_CMD_ARM` with the node
holding its buffer, and neither is justified by a bound of one halving.

**Priming, measured rather than assumed.** 50 pairs, interleaved inside one run
so the comparison cannot drift: a prime shutter, then the measured one
immediately after.

| mode | n | min | median | p95 | p99 | max |
|---|---|---|---|---|---|---|
| baseline, 6 s cadence | 96 | 59,015 | 85,918 | 99,830 | 100,695 | 100,952 |
| prime shutter (first of each pair) | 50 | 57,785 | 58,812 | 102,462 | 103,473 | 103,473 |
| primed shutter (second of each pair) | 50 | 57,646 | 58,842 | 102,646 | 102,794 | 102,794 |

**Priming does nothing**: 58,812 against 58,842 us median over 50 pairs, a
30 us difference. The gap between the single-shutter run and the paired runs
(85,918 against 58,812) is larger than the effect under test and is not
explained by priming, since it applies equally to the un-primed member of each
pair. The methodological lesson is recorded with the number: any future timing
intervention must be A/B interleaved inside one run, as this one was, because
run-to-run variation swamps it.

**And a confounder in my own baseline, found by the same comparison.** The
0.4.30 run and these 0.4.31 runs are not comparable, because the display was on
a different screen. With the live viewfinder running (0.4.30 idle run, boot-119)
the node takes the shutter command 18,553 us after the pulse and always returns
a fresh frame - `fbGetUs` 112.4 ms on all 391 frames, `frameAgeUs` negative on
every one. With the finder idle (0.4.31 runs, boot-121, zero preview frames all
boot) the command arrives in 2,086 us and the returned frame has usually
**already started**: `frameAgeUs` positive on 394 of 397 frames, so the
photograph is of a moment up to a frame period *before* the shutter. The finder
also aligns the boundary index - all four cameras on the same boundary in 65%
of sets with it live against **0%** without.

That makes the live finder the only intervention measured tonight that improves
alignment, and it is the state a photograph is normally taken from (the
viewfinder follows the SHOOT screen; `CAMERA_PREVIEW` 0x34 is not implemented,
so it cannot be driven over the link). The like-for-like 0.4.31 run in that
state is not taken yet and needs an operator at the screen; until it is, the
comparison table above stands only for the finder-idle state.

**Images.** camnode 0.4.31 `kino-camnode.bin` 401,936 B, SHA-256
`5fae081912b5d45ffc32012e7d3a545f92d14e6b48d301c4cad327d76c5a36e2`, on all four
XIAOs; P4 bench `kino-p4.bin` 1,552,608 B, SHA-256
`382a6ca48747ccaa93a766ef8b3277c06f100f2c57ada5a49c678a5fedd5e079`; default and
radio-without-bench also build. Host suites: pure 1,789 checks, all fourteen
green.

**Resources.** Internal free 94 -> 91 KB across the 100-shutter run, minimum
84 -> 56 KB, largest DMA 31 KB, reserve 2/2, `recoveryReady` true throughout;
`transportErrors` 0; no panic, no SD error. The new telemetry is four bytes of
state per camera on the P4 and two counters per node. #162's layout is
untouched.

**Two upload defects found by shooting 400 captures in an afternoon, both
filed, neither a synchronization change.** #166: a COMPLETE job whose record
write was refused stays in the RAM list and is counted as `pending` for ever
(display only, self-heals at boot). #167 is more serious: a capture taken while
the 32-entry RAM list is full is written durably and then **never uploaded**,
because `queue_scan()` stops at 512 directories and this card holds 788, so the
newest folders are never examined - not by a rescan and not at boot. Photographs
are safe on the card; they never reach the Roll, and the queue reports
`pending=0` as though there were nothing left. The offline-hold invariant
therefore holds as proven for captures that reach the queue (20 held with the
API down and 20 uploaded automatically on its return, same UUIDs, same Roll,
`frameSlots 1/2/3/4`, one backend row each) and fails for captures taken past
the list's capacity.

## Synchronization targets

Written 2026-09-03, after the first four-camera measurement (#165). Three
quantities, three targets, three states of validation. They are not
interchangeable and a number from one must never be reported against
another's target.

`packages/kdp/src/protocol/timing.ts` is normative for the vocabulary and for
the exposure bands; this section adds the frame-start row, which nothing in the
repository had defined, and records what has been measured against each.

| | quantity | target | authority | measured |
|---|---|---|---|---|
| **A** | **Trigger distribution** - when the shared `SYNC_OUT` edge reaches each node | 100-400 us | `docs/HARDWARE.md` | **met**: the four nodes act on their commands within **129 us** of each other, and the P4's own dispatch spread is 161 us median, 443 us worst of 100 (#165 baseline) |
| **B** | **Frame-start spread** - when each sensor's returned frame began its readout, against the common edge | **proposed below, not yet accepted** | this section | 46.6 ms median, 105.7 ms p95, 109.7 ms max idle; 20.8 ms median once the whole-frame offset is removed (#165) |
| **C** | **Effective exposure spread** - when the scene was actually recorded, rolling shutter included | < 0.5 ms excellent, < 1 ms very good, < 2 ms usable, 2-5 ms visible on fast subjects, 5-10 ms motion contaminated, **> 10 ms not a synchronized capture** | `gradeSkew()` in `timing.ts`, "the V1 product targets" | **unmeasured and unmeasurable with the present instruments** - no VSYNC observation, no optical common-event rig; `kino.capture`'s three skews stay null with their reason |

### Why B needs its own target

Frame start is the closest quantity this firmware can observe. It is not
exposure: `camera_fb_t.timestamp` is the instant DMA was armed for a frame,
the rolling shutter then integrates each row in turn, and the relationship
between the two is not measured. B is therefore a *proxy* target - useful
because it is measurable today and because it bounds C from below (exposure
cannot be better aligned than frame start), and dangerous if anyone reports it
as C.

### The proposal for B

Two error terms were separated in the baseline and they behave differently:

- **Boundary-index error.** In 32 of 91 four-camera sets, at least one camera
  returned a frame one whole 112.4 ms period later than the others. Remove it
  and the median falls from 46.6 ms to 20.8 ms. It is a scheduling artefact:
  the four commands arrive at slightly different points in four independent
  frame cycles, so some cameras catch boundary *k* and others *k+1*.
- **Inter-sensor phase.** With the boundary index removed, the four sensors'
  frame phases still differ by **20.8 ms median, 52.6 ms p95, 54.5 ms max** -
  roughly a uniform spread over half a period. This is what four free-running
  oscillators do, and no command timing can remove it while the sensor decides
  when its own frame starts.

Proposed, for acceptance:

> **B1 (achievable with command timing alone):** frame-start spread median
> <= 25 ms and p95 <= 55 ms on four cameras, idle. This is the boundary-index
> error removed and nothing else. It is not a synchronization claim; it is
> "no camera is a whole frame out".
>
> **B2 (requires controlling the sensor's frame start):** frame-start spread
> p95 <= 10 ms, which is the point at which C could plausibly enter
> `gradeSkew`'s "motion contaminated" band rather than "not a synchronized
> capture". Not reachable by software timing on this architecture.

B1 is a housekeeping target. B2 is the product one, and the measurement says
plainly that it needs either OV3660 frame-timing register control or a body
whose sensors can be externally triggered - the D3 and D4 rungs of the
roadmap's escalation ladder, not the D1/D2 rungs.

### What this means for the V1 claim

`gradeSkew()` calls anything above 10 ms "not a synchronized capture", and the
measured inter-sensor phase spread is 20.8 ms median and 52.6 ms p95 before
exposure timing is even considered. **On free-running OV3660s at 112.4 ms per
frame, the V1 exposure target is not reachable, and no amount of command-side
scheduling changes that.** The roadmap's Gate C asked exactly this question -
"if that interval is 30 ms the product works; if it is 200 ms the product as
conceived does not exist on this architecture" - and the answer for D4-V1 is
that the interval is 112 ms and the residual spread is a fifth to a half of it.

That is a hardware-and-driver conclusion, reached with the instrument built in
0.4.30/0.4.31 and stated here so no later work quietly re-scopes it.

### Synchronization baseline - the common edge is measured, nothing is tuned - 0.4.30, #165, 2026-09-03

**Soak consumed first (transport endurance, 0.4.29).** 03:56-05:06, 120
`CAMERA_CAPTURE` 30 s apart: 120 complete 4/4, 0 partial, 0 chunk retries,
internal free 91 -> 88 KB with the minimum unchanged at 46 KB (peer
session's record above). Read off the board at 05:08 before anything was
flashed: P4 session boot-117 throughout (no reset), `transportErrors 0`,
`reconnects 0`, no C6 recovery, queue 153 uploaded / 0 failed, four nodes
READY, link CRC counters unchanged since the CAM3 power cycle (cam3 22, the
rest 0), HELLO timeouts +9/+14/+16/+25 over the 80 min (probe HELLOs on busy
nodes, none unrecovered). No transport regression; FOUR-CAMERA TRANSPORT
stays GO.

**What the repo says the sync design is.** `board_d4v1.h`: `SYNC_OUT` GPIO32,
JP1 pin 19, driven by `trigger_pulse()` in `capture_fire()` - 200 us
active-high, idle low, fired once per grouped shutter just before the four
capture commands are dispatched. `board_xiao_s3.h`: `BOARD_SYNC_IN 2`, the
XIAO pad D1, PROVISIONAL and never read before 0.4.30. `node_link.h`
reserves `NL_CMD_ARM`/`NL_CMD_TRIGGER_INFO` and defines the field semantics
this record uses. `SYNC_FEASIBILITY.md` (M0.D, confirmed 2026-08-28): the
OV3660 free-runs on DVP, the driver's `esp_camera_fb_get()` is a queue
receive, `fb_count 2` / `GRAB_LATEST`, so a photograph is the frame in
flight when the command lands. The hardware profile (`d4-v1.json`) routes
one 28 AWG sync branch from `display.SYNC_OUT` to each `camN.SYNC_IN`.
`docs/HARDWARE.md`: "the 100 to 400 us figure is a trigger-distribution
target. It is not a guaranteed exposure result." No exposure target exists
in the repository; Gate C's threshold is "M2-defined" and M2 has not run.

**Classification, from source and then from measurement.** Before wiring:
SOFTWARE_DISPATCH_ONLY - the P4 pulsed a pin nobody read, nodes captured on
command arrival. After wiring: still SOFTWARE_DISPATCH_ONLY for the sensor -
the edge starts nothing; the node's ISR only timestamps it. The pulse is the
instrument's common time reference, not a trigger. The measurement then settles it from the other
side: `syncToCmdUs` is 18.5 ms on every node and within 129 us across the
four, so the edge is distributed simultaneously and the commands are picked up
together; and yet frame start lands anywhere inside one frame period. A pulse
that controlled a sensor could not produce that. **NODE_TRIGGERED is not the
case either** - the node does not act on the edge at all; it only reads its
clock. The classification for D4-V1 is SOFTWARE_DISPATCH_ONLY, now measured
rather than inferred.

**Measurement semantics (each in that node's own esp_timer domain; no epoch
is shared between nodes or with the P4).**
- `syncEdgeUs` - node time of the last SYNC_IN rising edge, from a
  `GPIO_INTR_POSEDGE` ISR in IRAM that stores the time and increments
  `syncSeq`, nothing else. Not the exposure, not the frame: the pulse.
- `frameStartUs` - `camera_fb_t.timestamp`, written by the driver when DMA
  is armed for the returned frame, i.e. the VSYNC that started the readout of
  that frame. Not exposure start, not exposure centre; a rolling shutter
  integrated each row before its readout.
- `fbGetUs` - wall time inside `esp_camera_fb_get()`. Near zero means a frame
  was already waiting.
- `frameAgeUs` - `cmdUs - frameStartUs`: positive means the frame's readout
  began before the command was acted on (the in-flight frame).
- `syncToFrameUs` - `frameStartUs - syncEdgeUs`: the one cross-node
  comparable figure. NEGATIVE means the frame was already in flight when the
  pulse came; `frameBeforeEdge` states it. It is frame-start-relative-to-edge
  and nothing else.
- `syncSeq` - edges counted since the node booted: the generation id. The P4
  attributes a reply to this shutter only if the node's count advanced by
  exactly one since its previous reply and the edge preceded the command
  within 2 s (`pure_sync_classify`, host-tested): `syncClass` "ok" /
  "unverified" (first reply since the P4 booted) / "stale-generation" /
  "none" (no edge ever seen: older node, or no wire).
- `frameStartSpreadUs` - per set, max - min of `syncToFrameUs` over frames
  classed "ok". Frame-start spread. Not exposure skew.

**Images.** camnode 0.4.30 `kino-camnode.bin` 401,520 B, SHA-256
`c5d636643fabd6ab2d612663fe266ead7a0f1e90470760c68bc5f23403a250d4`, flashed
to all four XIAOs over their own USB ports (COM4-7) after the soak; P4 0.4.30
bench `kino-p4.bin` 1,549,232 B, SHA-256
`2eeaeb971e252ad9e127f73765e845f35d130abc6262b4aef16cc7a121958013`; both
from HEAD `b0e7403` plus this change's files and the uncommitted
`dependencies.lock`; default and radio P4 configurations also build. Boot-118,
reserve 2/2 with 31,744 B free. Negative control before wiring: the first
grouped shutter on 0.4.30 (`CAP_000397`, 4/4) reported `syncClass none`,
`syncSeq 0` on all four cameras - an unwired pull-down input says "no edge",
never 0 us.

**Wiring.** One 28 AWG branch from JP1 pin 19 (`SYNC_OUT`, GPIO32) to
pad D1 (GPIO2) on each of the four XIAOs, on the common ground already shared
with the UART harness - the topology `d4-v1.json` has carried as the `camN-sync`
nets since the harness was designed. JP1 pin 21 / `FLASH_EN` left open, no
strobe, no optical test. Fitted by the operator between 05:12 and 05:20. The
first shutter afterwards had `syncSeq` 1 on three nodes and `unverified`, the
next `ok` with the counter at 2, then 3: the wire, the ISR and the +1
attribution rule all confirmed on the hardware.

Fitting the CAM3 branch stopped that node's camera: its link stayed perfect
(4 ms HELLO, 3,439 frames, 0 CRC errors, firmware 0.4.30, no reboot) while
every capture returned `HARDWARE_ERROR` and its own console printed
`cam_hal: Failed to get frame: timeout` - the DVP stream had stopped. CAM1
captured normally in the same window as the control, and CAM3 had captured
normally on this firmware minutes earlier, so it was the module or its ribbon,
not the image and not the sync design. Reseating the camera ribbon and
power-cycling CAM3 restored it (node boot-13, `power-on`, sensor OV3660,
49,418 B test frame). Recorded because it is the second CAM3 incident tonight:
it also carries the 22 historic link CRC errors and it was the node
power-cycled for the sparse-upload test.

**Stale-frame validation.** **Zero stale frames in 397, and the proof is positive rather
than an absence.** On every attributed frame `frameBeforeEdge` was false,
`nodeFrameAgeUs` was negative (the frame's DMA arm followed the command), and
`nodeFbGetUs` never showed the near-zero stale signature. `nodeFbGetUs` median
112,379 us, min 112,182, p95 112,788: every capture paid one full frame period
inside `esp_camera_fb_get()`, which is what `camsensor_discard_queued()` plus a
fresh fetch costs and what makes the returned frame the shutter's own. The same
figures give the frame period empirically for the first time: **112.4 ms at
UXGA on a 16 MHz XCLK, 8.9 fps, held to +-0.3 ms** - the source's ~112 ms
estimate, confirmed on four sensors.

**Idle baseline.** 100 grouped shutters, 6 s apart, radio associated, boot-119,
all 100 accepted; 391 of 397 frames attributed to their own pulse, 6 refused as
`stale-generation`; 91 sets had all four frames attributed.

| metric | n | min | median | p95 | p99 | max |
|---|---|---|---|---|---|---|
| `frameStartSpreadUs` (4/4 attributed sets) | 91 | 17,888 | 46,633 | 105,656 | 109,596 | 109,703 |
| `dispatchSpreadUs` (P4 command dispatch, for contrast) | 100 | 113 | 161 | 332 | 380 | 443 |
| capture `totalMs` (transport, not timing) | 100 | 3,017 | 3,405 | 3,737 | 3,808 | 3,876 |

The spread's maximum, 109.7 ms, is one frame period. Frame start is spread
across the whole interval: 10-20 ms in 37 sets, 40-50 in 16, 70-80 in 8,
100-110 in 24. `syncToFrameUs` itself clusters at 230-295 ms (command, then a
discarded frame, then a fresh one) with a second cluster at 340-355 ms, one
frame period further out.

**Per-camera offsets.** Sync edge to frame start, attributed frames only, and how
often each camera was first or last of its set:

| camera | n | median | p95 | max | min | earliest | latest |
|---|---|---|---|---|---|---|---|
| cam1 | 96 | 263,685 | 347,900 | 351,571 | 239,446 | 21 | 51 |
| cam2 | 99 | 273,829 | 344,185 | 351,669 | 241,297 | 51 | 15 |
| cam3 | 98 | 265,906 | 349,721 | 352,416 | 238,413 | 15 | 4 |
| cam4 | 98 | 265,822 | 351,095 | 352,456 | 240,949 | 4 | 21 |

No camera leads or lags persistently: the four medians sit within 10 ms of each
other, which is inside the per-shutter spread. But the ORDER is not random.
Every one of the 91 four-frame sets ordered the cameras as a rotation of
cam1 -> cam2 -> cam3 -> cam4: cam2 first in 51 sets, cam1 in 21, cam3 in 15,
cam4 in 4, and no other permutation ever appeared. Four free-running clocks at
nearly the same frequency, holding a fixed phase order while the absolute phase
rotates slowly past the pulse.

Sync edge to command acted on - link and node scheduling, not timing - was
18,487 / 18,552 / 18,574 / 18,616 us median (cam1..cam4), p95 under 18.9 ms,
max 22.8 ms: the four nodes take up their commands within **129 us** of each
other.

**Connected scenarios.** 20 grouped shutters in each state, same instrument.

| scenario | sets | 4/4 attributed | spread min | median | p95 | max | dispatch median / max |
|---|---|---|---|---|---|---|---|
| radio associated, uploading (back to back) | 20 | 19 | 18,700 | 18,910 | 106,525 | 108,199 | 166 / 360 |
| API unreachable (offline hold) | 20 | 20 | 16,571 | 18,810 | 104,641 | 107,579 | 164 / 359 |
| backlog draining | 20 | 18 | 16,207 | 16,443 | 106,685 | 108,371 | 164 / 430 |
| during a C6 reset recovery | 20 | 19 | 15,887 | 16,393 | 103,494 | 107,433 | 160 / 192 |

Every scenario has the same shape as idle and none is worse: the maximum stays
one frame period, the floor is 16-19 ms, and dispatch stays inside a few
hundred microseconds - tightest of all during the C6 recovery (192 us max),
where Gate F's photography-first priority is doing its job. 319 of 320 frames
attributed; 0 stale frames; 60 of 80 sets had all four frames attributed and
the shortfall is node availability, not timing (below).

The medians are the interesting difference: 16-19 ms back to back against
46,633 us at the 6 s idle cadence. Consecutive shutters largely preserve the
relative phase - each node's next frame boundary is set by its own just-finished
capture, and the four captures finish close together - while six idle seconds
let the phases drift apart again. That is a lead for the tuning gate, not a
result to claim.

**Offline hold and automatic send (15A/15B), verified while measuring.** API
stopped with the radio still `IP_READY`: 20 shutters, all accepted, all
complete 4/4 - no shutter waited on the network. The queue rose to 23 pending
with `ESP_ERR_HTTP_CONNECT` as the reason and **nothing marked failed**. On the
six sampled sets META read `complete`, four frames, the shutter-time Roll, and
all four frames still carried `syncClass ok`: **timing telemetry survives an
offline capture**. Their durable records read QUEUED or RETRY_WAIT with
`frameSlots 1/2/3/4` and the same Roll. The API was restored and nothing was
re-enqueued by hand: `uploaded` went 119 -> 139, exactly the twenty, and the
backend answered 20 distinct UUIDs, 20 rows, 20 with four originals, one Roll.
No duplicate, no relabel, no manual step.

**Dominant source of spread.** **Sensor free-running frame phase, quantised by the 112.4 ms
frame period.** The evidence, in order of weight:

1. The spread's maximum is the frame period (109.7 ms against a measured
   112.4 ms) in all five scenarios, and the distribution fills the interval.
2. Command dispatch is three orders of magnitude smaller: 161 us median,
   443 us worst of 100 sets, and the four nodes act on their commands within
   129 us of each other. Dispatch and node scheduling cannot produce tens of
   milliseconds.
3. `syncToFrameUs` is bimodal at exactly one frame period apart - a camera
   either gives the next boundary or the one after it.
4. The camera order is always a rotation of 1->2->3->4, which is what four
   independent oscillators of nearly equal frequency do and what neither a
   scheduler nor a link would do.
5. Every frame's DMA arm followed the command by two frame periods (discard,
   then fresh), so the returned frame is the shutter's own and the residue is
   the sensor's phase, not staleness.

Nothing here is attributable to software dispatch, node scheduling or the
transport. It is where `SYNC_FEASIBILITY.md` predicted it would be from source
reading in August, now measured on four sensors.

**UART versus capture timing.** Kept apart throughout. Per-camera UART transfer, attributed
frames: cam1 1,373 ms median, cam2 2,260, cam3 1,347, cam4 1,387 - cam2's
JPEGs are simply larger (190-210 KB against 115-150 KB), and since #158 the
four card writes follow the transfers rather than overlapping them. Whole
captures took 3,017-3,876 ms idle and 2,433-4,100 ms connected. **None of that
is capture timing:** four transfers taking seconds does not mean the four
photographs are seconds apart, and the frame-start figures above are measured
before a single byte of JPEG moves. Chunk retries in the 160 measured shutters:
0. Transport quality and capture-timing quality are reported separately and
neither was used to discard the other's samples.

**Resources.** | | idle run start | idle run end | connected end | after a clean reboot |
|---|---|---|---|---|
| internal free | 89 KB | 69 KB | 92 KB | 92 KB |
| internal minimum | 52 KB | 45 KB | 44 KB | 85 KB |
| largest internal DMA | 31 KB | 31 KB | 31 KB | 31 KB |
| recovery reserve | 2/2 | 2/2 | 2/2 | 2/2 |

`recoveryReady` true throughout; capture-worker stacks 5.8-7.7 KB free,
`kdp_server` 2.2 KB, `upqueue` 2.4 KB, unchanged from 0.4.29; `transportErrors`
0 except the single deliberate C6 reset; no SD errors; no panic. The minimum
dipped to 44 KB under the 100-shutter run and recovered - twenty times the
2 KB that #162 was, and the new telemetry added no internal buffer at all (one
`int64_t` and one `uint32_t` per node, four bytes of state per camera on the
P4). The #162 layout is untouched.

Two board events to record honestly: the P4 took a `power-on` reset between the
CAM3 reseat and the baseline (operator power event at the bench, not a panic -
boot-118 to boot-119), and I rebooted it deliberately at the end to test the
queue-count defect below. No reset during any measurement run.

**Node availability, and an accidental confirmation of #164.** Four of the 160
measured shutters produced three-camera sets because cam1 or cam3 was offline at
the probe (idle 34 and 38 and 68, drain 4). The contract behaved: `status
complete` over the online cameras, `frameCount 3`, and all four uploaded with
their real slots - `frameSlots 1/2/4` and `2/3/4`, backend assets at exactly
those frame indices. #164's fix handling sets the bench produced by accident
rather than by an operator pulling a plug. The offline drops themselves are
bench flakiness on those two nodes and belong with #157.

**A queue count that never returns to zero (#166, filed, not fixed here).**
After the runs `UPLOAD_QUEUE_STATUS` sat at `pending=4 uploading=0 failed=0`
with nothing to upload. Cause, from the source: `run_one_step()` drops a
COMPLETE job from its RAM list at the end of the function, but the persist
branch returns first when `card_take()` is refused - which is exactly what a
shutter three seconds later does. The job stays in the list as COMPLETE, and
from then on `pick_job()` skips it, `UPLOAD_QUEUE_RETRY` will not revive it and
`upload_queue_status()` counts it as pending. No photograph is affected: all
four were COMPLETE on the card, the backend held every set, and a reboot
cleared the count to zero exactly as reconciliation predicts. Display and
`uploaded` under-count only.

**Verdict.** **SYNC BASELINE MEASURED.** There is now a trustworthy
instrument (a common physical edge, timestamped in each node's own clock,
attributed by generation, with stale frames provably absent) and a first
four-camera number: frame-start spread median 46.6 ms and maximum 109.7 ms at a
6 s cadence, 16-19 ms median back to back, bounded by the measured 112.4 ms
frame period, unchanged by uploads, backlog, an unreachable API or a C6
recovery. Command distribution is 161 us median and 443 us worst, inside the
100-400 us trigger-distribution figure `docs/HARDWARE.md` records - and that
document is explicit that this is not an exposure result. No exposure-skew
target exists in the repository: Gate C's threshold is "M2-defined" and M2 has
not run, so nothing here is graded pass or fail against a number.

This is **not** four-camera sync GO, and none of it is exposure skew: frame
start is not exposure start, a rolling shutter integrates per row, and the three
`kino.capture` skews stay null with their reason. The next gate tunes and
validates; this one only established what there is to tune.

### The queue uploads the cameras a capture holds - 0.4.29, #164, 2026-09-03

**The defect, restated from the source.** `rq_job_t` carried `frame_count`
and nothing else about which frames; `rq_next_step()` (`roll_queue.c:120`)
handed out 1..frame_count and `roll_api.c:346` turned each into `C%d.JPG`.
The capture path names frames by camera (`C3.JPG` is camera 3) and META's
`frames` lists exactly the stored ones, so a set stored as C1/C3/C4 was asked
for C1, C2, C3. `upload_store_inspect()` rebuilt records from a `C%d.JPG` scan
the same way, and `UPLOAD_ENQUEUE` counted files. Only a trailing missing
camera ever uploaded.

**The fix.** The job carries the camera list: `frame_slot[]`, 1-based, in
upload order, `frame_count` its length; `frame_done[]` is positional against
it; the step's `frame_index` is the camera slot, which is the file and the
wire `frameIndex` (the server accepts any positive `frameIndex`; identity
`captureUuid + role + frameIndex` unchanged). The list comes from the capture
report at the shutter (`r->cam[i].ok`, the same walk meta.c writes `frames`
from) and from META.JSON's `frames` at reconciliation and `UPLOAD_ENQUEUE`
(`upload_store_meta_frames`: entries with a file, `cam<n>` -> n, file must be
`C<n>.JPG`, count must equal `frameCount`, no duplicates, camera within the
body, every named file on the card). `UPLOAD.JSON` gains `frameSlots` beside
`frameDone`; a record without it (every one written before 0.4.29) is adopted
from META at reconciliation - old `frameDone[i]` meant camera i+1 and is read
by camera - rewritten, and a parked job stays parked with the reason updated
until the user's retry. META that cannot say parks the job with the reason;
there is no contiguous fallback and no card scan. main.c's second capture-done
enqueue (a count) is gone. Nodes, C6, grouped capture, UART protocol, radio
recovery, sync: untouched.

**Host tests.** roll-queue 1,236 checks (sparse matrix A-F: full, each single
camera missing, [1,4], one camera; resume by camera across a reboot; retry
without a second registration; legacy adoption incl. the CAP_000263 record;
list validation), upload-store 141 (frameSlots round trip, the pre-0.4.29
record decodes with cameras unknown, seven malformed `frameSlots` refused,
META frames: the bench document, null-file entries, count mismatch,
duplicate, camera 5, wrong file, malformed, capacity). All fourteen suites
green.

**Image.** HEAD `cfc461b` plus this change's nine files and the uncommitted
`dependencies.lock`, `VERSION` 0.4.29, bench flags: `kino-p4.bin`
1,548,368 B, SHA-256
`16395d30e36ce3855c855b238a03e953dcd2d04f7e6290b934e7f1cb59f512cf`; default
and radio-without-bench configurations also build. Boot-117, reserve 2/2
with 31,744 B free, internal free 95 KB.

**CAP_000263 (the bench's own casualty), before.** `UPLOAD.JSON`: FAILED,
attempts 12, `frameCount 3`, `frameDone [true,false,false]`, "the asset is
not on the card"; META frames cam1/cam3/cam4; backend one row
`cap_sIU7yKIzcmDMlxm63j9EQQ`, original 1 and the thumb. Nothing on the card
was edited.

**CAP_000263, after.** The 0.4.29 boot reconcile rewrote the record:
`frameSlots [1,3,4]`, `frameDone [true,false,false]`, still FAILED, reason
"frame list recovered from META; retry to upload the remaining cameras".
`UPLOAD_QUEUE_RETRY` revives four parked jobs per press (PARKED_IN_RAM_MAX);
four presses revived all 23 parked jobs on the card and **every one of them
uploaded** (failed 23 -> 0) - the older ones were casualties of the same
enumeration or of the outage. CAP_000263 after: **COMPLETE**, `frameDone
[true,true,true]`, attempts 0, the same `captureId`; backend originals 1, 3, 4 `ready` (`cam-01.jpg`, `cam-03.jpg`, `cam-04.jpg`) and the thumb, one row, and SD = object = DB for all three frames.
C2.JPG was never requested: the record's list has no camera 2 and the server
holds no asset 2.

**Test A - five full sets on 0.4.29.** `CAP_000267`-`271`: 5/5 complete 4/4,
0 partial, 0 BUSY, 0 chunk retries, CRC 4/4; all uploaded; backend one row,
four originals, right Roll, SD = object = DB on 20 of 20 frames. (One local
pull of C1 during the run failed on the host side and succeeded on the
backend pass - the KDP reply-loss item, not the queue.)

**Test B - CAM2 off.** Power off at 03:01, cam2 offline within 5 s. One grouped shutter: `CAP_000272` (`6533fbf1-...`), `complete`, `frameCount 3`, frames cam1 149,716 B / cam3 141,983 B / cam4 112,706 B, 3,660 ms, spread 605 us; `C2.JPG` absent; every stored frame's card CRC equal to the node's (b0a21c06 / d381a7dd / 3a1ea479), all decode 1600x1200. The record written at the shutter: `frameSlots [1,3,4]`. Upload with the API up: REGISTER, THUMB, C1, C3, C4, COMPLETE - `frameDone [true,true,true]`, state COMPLETE 32 s after the shutter, attempts 0. Backend: one row (`cap_J4XVdAu8zs42Y0RWhgMP0Q`), originals 1, 3, 4 ready, the thumb, **no asset 2**, SD = object = DB on all three frames. `C2.JPG` was never asked for: the list has no camera 2. **PASS.**

**Test C - CAM3 off.** CAM2 back (READY on its own in 4 s), CAM3 off at 03:41, offline within 5 s. `CAP_000273` (`ae8e03f0-...`), `complete`, `frameCount 3`, frames cam1 129,723 B / cam2 98,357 B / cam4 109,625 B, 2,412 ms, spread 118 us; `C3.JPG` absent; CRCs equal to the nodes' (1fd016cc for cam2 checked locally; all three by hash below). Record `frameSlots [1,2,4]`; uploaded C1, C2, C4, COMPLETE; backend one row (`cap_MTuL_adnwsOOEiRWP9ApKQ`), originals 1, 2, 4 ready, the thumb, **no asset 3**, SD = object = DB on all three. A different hole, same result: nothing is hard-coded to camera 2. **PASS.**

**Restore.** CAM3 back on at 03:46: READY on its own in 4 s, no reboot. 16 sweeps: 4x READY, 0 offline transitions, 0 new timeouts, 0 CRC errors. Three grouped captures (`CAP_000274`-`276`): 3/3 complete 4/4, 3.2-4.4 s, 0 chunk retries, 0 BUSY, card CRC equal to the node's on every frame the plain puller reached; all three uploaded (queue 33 uploaded, 0 failed); backend one row and four originals each, SD = object = DB on 12 of 12 frames (one of them re-pulled with the page-retrying puller after the stock one lost a reply under the viewfinder's log stream). **PASS.** Camera-link counters since boot-117: cam3 22 CRC errors and 119 timeouts, all around its power-off and power-on (0 during the 16 sweeps and the captures after); cam1/2/4 0 CRC errors.

**Resources.** boot-117 across the whole run (64 min): internal free 95 -> 91 KB, minimum 84 -> 46 KB, largest DMA 31 KB with the reserve held 2/2 throughout, `recoveryReady=True`, task stack minimums as on 0.4.27/0.4.28 (cap1-4 5.9 KB, kdp_server 2.2 KB, gallery 1.3 KB, upqueue 2.4 KB), transportErrors 0, no leak. The #162 layout is untouched.

**Status.** #164 FIXED and physically proven: a degraded set with any camera missing uploads exactly its own frames under one capture identity; full sets unchanged; legacy parked records recover from META. The KDP reply-loss item (replies lost on the USB link under log-event traffic: the C6 teardown burst, the viewfinder page) stays a separate open issue, untouched here.

### The deferred four-camera cases - nodes back, recovery x5, Roll A->B, 2026-09-03

**The outage.** All four camera nodes went silent between ~22:00 and 00:47 and
came back at ~01:00 by themselves: every node then reported `resetReason
power-on` with a fresh session (cam1 boot-82, cam2 boot-11), and the four XIAO
USB ports (COM4-7, `303A:1001`) enumerated in the same minute the UARTs
answered again. The P4 stayed up throughout (boot-116 across the whole night,
`transportErrors` 0). Classification: NODE_NOT_POWERED, all four together,
exact physical cause UNKNOWN (nobody at the bench reported touching it; the
C6 console adapter is still unplugged). Not a P4 image fault: the 0.4.27 radio
image that had all four ready at 21:11 saw the same silence at 00:55.

**Restoration (0.4.28 bench image of `54cad08`, boot-116).** 20 discovery
sweeps in 50 s: 4x READY throughout, 0 offline transitions, 0 new timeouts, 0
CRC errors, HELLO latency 4 ms. Then five grouped captures with the radio
idle: 5/5 complete 4/4, 0 partial, 0 BUSY, 0 chunk retries, every frame pulled
from the card and its CRC equal to the CRC the node reported for that camera
(no swapped file), every JPEG decodes. 3.1-4.4 s per set.

**Five shutters during a real C6 recovery.** `C6_RESET_BENCH` at 01:11:16.1;
the P4 recovered without a reboot in 14,170 ms (TEARDOWN -> RESET_C6 ->
HOSTED_UP -> SDIO_WAIT -> WIFI_INIT -> WIFI_JOIN -> DHCP_WAIT -> HEALTHY,
reserve released and re-taken 2/2). Shutter 1 fired at T0 + 2.1 s, inside
TEARDOWN while `esp_hosted_deinit` was still running (radio `C6_BOOTING`):
`CAP_000256`, 4/4, 682 KB, 3,920 ms, spread 379 us, META `complete`, queued,
uploaded automatically once IP_READY returned, one backend row, four
originals, SD = object = DB on all four frames. **Its KDP reply never reached
the bench**: the host decoder logged 75,097 discarded bytes, 4 resyncs and 1
CRC failure over that window - ESP-Hosted's own teardown/init logging on the
shared USB-Serial-JTAG port corrupted the reply frame - and the bench waited
its full 90 s. The device side was complete; the host confirmation was lost.
Shutters 2-5 (`CAP_000257`-`260`) therefore landed after HEALTHY: 4/4 each,
3,154-3,374 ms, two of them with an upload in flight. All five: one row per
UUID, four originals, Roll `RRG8AZ`, SD = object = DB on 20 of 20 frames,
session unchanged. State coverage as measured: one shutter in TEARDOWN /
C6_BOOTING; HOSTED_UP through DHCP_WAIT carried no shutter this run (ROLL-C3
on 0.4.27 has one grouped set mid-recovery as well).

**Roll provenance A -> B, offline.** `RRG8AZ` -> set A `CAP_000261`
(`77ddf0cd-...`), `ROLL_LEAVE`, `ROLL_JOIN KWP8GJ` (reused, no new server
Roll) -> set B `CAP_000262` (`f9e388e3-...`), both with the API stopped so
neither could upload before the switch. META `rollId` and the queue record's
`rollId` name Roll A for A and Roll B for B; after LEAVE -> JOIN A and the API
back, A uploaded to `roll__Mg6PTKzfodtJ7zxCjBoNA` and B to
`roll_rmCXPNoeUSbGTg50sThSdw`, one row and four originals each, no relabel,
no duplicate, hashes SD = object = DB 8 of 8. Final active Roll `RRG8AZ`.
**PASS.**

**Resources across the run (boot-116, uptime 12 -> 18 min).** Internal free
98 -> 93 KB, minimum 89 -> 33 KB (the low point is the capture bursts, 30 KB
above the exhaustion the 0.4.25 panics came from), largest DMA 31 -> 15 KB
with the reserve held 2/2, `recoveryReady=True` throughout, task stack
minimums unchanged (cap1-4 5.9 KB, kdp_server 2.4 KB, gallery 1.2 KB),
`transportErrors` 1 (the one bench reset), no leak.

**Controlled camera loss - the operator pulled CAM2 (02:03).** Pre-check at
01:19: 4x READY, no capture, no transfer in flight. With CAM2's USB power
removed the firmware marked cam2 offline within 5 s; one grouped shutter:
`CAP_000263` (`6fd26d63-...`), accepted, `status complete`, `frameCount 3`,
frames cam1 `C1.JPG` 138,510 B / cam3 `C3.JPG` 136,689 B / cam4 `C4.JPG`
110,896 B, spread 114 us, 2,509 ms. Card: `C2.JPG` absent (MEDIA_READ
`NOT_FOUND`), META lists exactly those three frames with their camera ids,
every stored frame's CRC equals the CRC its node reported at this shutter
(f4245568 / ad4f1581 / dafa8056) and all three decode at 1600x1200 - no stale
frame, no reused frame, no relabel. Against the contract (`types.ts`
CaptureEvent.status, `capture.c:1566`, `meta.c:34`: `complete` when every
*online* camera stored, `frameCount` = stored): **the capture side is exactly
as documented - DEGRADED_SET_RECORDED.**

**And then it cannot upload.** `UPLOAD.JSON` after 12 attempts: `state FAILED`,
`frameCount 3`, `frameDone [true,false,false]`, `lastError "the asset is not on
the card"`. Backend: one row, `original-frame 1` and the thumb, nothing else.
Mechanism, from the source: the queue job carries only `frame_count`
(`roll_queue.h`: "frames the capture actually holds"); `rq_next_step()`
(`roll_queue.c:120`) hands out frame indices 1..frame_count and `roll_api.c:346`
turns each into `C%d.JPG`, so a three-frame set stored as C1/C3/C4 is asked
for C1, C2, C3 - C2 does not exist, the step fails, and after 12 attempts the
job is marked FAILED with C3 and C4 never tried. The same set with CAM4
missing (C1/C2/C3) would have uploaded, which is why the case as briefed
(power off CAM4) would not have found it. The capture path names frames by
camera slot and writes that list into META; the queue assumes the slots are
contiguous. **Upload of a degraded set with a non-trailing camera missing is
a permanent FAILED job: FAIL for this case.** Nothing was changed in firmware
tonight; the fix belongs to the Roll queue (enumerate the frames META names,
or carry the slot list in the job), under its own issue.

**Host-link finding, seen twice tonight.** With the display on the viewfinder
page the device emits a log event every ~0.5 s on the same USB-Serial-JTAG link
as KDP replies, and under that stream about one MEDIA_READ page in thirty never
arrives (the stock puller waits 45 s and aborts; a page-retrying puller
finished both files with 0 and 2 retries). The lost CAMERA_CAPTURE reply during
the C6 teardown log burst is the same symptom. The device answers every
request when asked again; it is the reply that is lost in flight. Candidate
issue: KDP reply integrity under concurrent log-event traffic.

**CAM2 restore.** Power back on at 02:20: cam2 READY on its own 4 s later, no P4
reboot, no command. 16 sweeps: 4x READY, 0 offline transitions, 0 new timeouts,
0 CRC errors. Three grouped captures (`CAP_000264`-`266`): 3/3 complete 4/4,
2.3-2.7 s, 0 chunk retries, 0 BUSY, every frame's card CRC equal to the CRC its
node reported (12 of 12, all decode 1600x1200), cam2's frames fresh and its
own. **PASS.** Internal minimum over the whole night 26 KB (boot-116, 3 h of
grouped captures, uploads, one recovery); free stayed 93-98 KB, reserve 2/2.

### One shutter, four frames - grouped-capture transport, 2026-09-02

**Scope (#132 transport/correctness gate).** Prove one logical D4 shutter
produces a complete, truthful, durable four-frame set across CAM1-CAM4 and
coexists with SD, Roll, uploads and C6 recovery. NOT the synchronization gate:
SYNC_OUT and FLASH_EN stayed physically disconnected, no skew/flash/exposure
timing was touched. The grouped path already existed (`capture_fire`, four
concurrent workers, `ask` from responders, one UUID, `C1..C4.JPG` + META,
`status` complete/partial); this session validated it and fixed the one
transport defect it exposed.

**Image.** Clean `git archive` of `e08fb47` (the transfer-timing fix, below)
on firmware 0.4.20, `kino-p4.bin` 1,530,912 B, SHA-256
`62a0dabf6b505c8bc8cd89ce8064be39e4f43c69c7559e4c6337bc236d34ec2e`, two passes
identical, bench flags as every image, working-tree `dependencies.lock`
overlaid, P4 only, C6 and nodes untouched. Node firmware 0.4.19 on all four.
A partition-table reflash earlier in the session wiped NVS (Wi-Fi credentials
and the Roll device token gone: `WIFI_IDLE / NO_CREDENTIALS`,
`tokenStatus no-credential`), which gates the connected sections below.

**First grouped shutter (baseline behaviour, before any change).** One
`CAMERA_CAPTURE` with four online: CAP_000010, status complete, 4/4, one UUID
`08fe7653…`, C1-C4 distinct sizes and CRCs, every card CRC == reply CRC, all
decode 1600x1200, dispatch spread 251 us, META.JSON truthful (frameCount 4,
per-frame crc32/sensor). The path is fully implemented and concurrent; no new
capture-set format was invented.

**The defect the 20-set run exposed (image aa9a541, before the fix).** 20/20
accepted, 20 unique UUIDs, fresh frames (0 reused `nodeFrameStartUs`), 0 false
BUSY, resources flat - but only **14 of 20 were a true 4/4**. Three were
correctly marked `partial` with cam2's ~458 KB frame abandoned "transfer over
budget" at 96-99%; three more shot 3/3 because cam2 read offline on the next
capture after its frame was abandoned. Every set was truthful - META-last
held, no set ever claimed four with three stored. Root cause, measured from
112 READ timeouts: 107 held ~8.0-8.1 KB of the 8192-byte chunk with `disc 0B`
- a dropped tail near the 8192 boundary (the historical offset-8192 loss, back
under four-way concurrency, no hardware flow control). Each loss waited out the
full 1000 ms `CHUNK_READ_TIMEOUT_MS` before a retry that then succeeded, and
four-way contention made cam2's largest frame take ~7 s healthy, so a few
1000 ms stalls tipped it past the 8000 ms `XFER_BUDGET_MS`. Abandoning it left
the node mid-send, so cam2's next HELLO timed out - the 3/3 sets were a
consequence of the 3/4 ones.

**The fix (`e08fb47`).** `CHUNK_READ_TIMEOUT_MS` 1000 -> 400 (a healthy chunk
arrives in ~120 ms even under four-way load, so a lost tail costs 400 ms to
retry, not 1000) and `XFER_BUDGET_MS` 8000 -> 12000 (headroom for the largest
frame under four-way load plus a run of the now-cheap retries), with a
`_Static_assert` that one chunk's whole retry budget stays inside a quarter of
the frame budget. Nodes untouched; the retry, its CRC check, the per-channel
mutexes, the 8192-byte stacks and the probe scheduler are unchanged. The
offset-8192 tail loss itself is NOT fixed - only made cheap to recover -
reported reproduced, not closed.

**20-set rerun on the fixed image (`e08fb47`).**

| Metric | Result |
|---|---|
| sets requested / accepted | 20 / 20 |
| complete 4/4 | **20 / 20** |
| partial / silently-partial | 0 / 0 |
| total JPEG frames stored | 80 |
| unique set UUIDs | 20 of 20 |
| per-camera frames stored | cam1 20, cam2 20, cam3 20, cam4 20 |
| CRC mismatches (unrecovered) | 0 |
| UART frame losses (unrecovered) | 0 |
| stale/reused frames | 0 |
| chunk retries (recovered) | 41, all with matching CRC |
| grouped totalMs min/median/p95/max | 5160 / 5687 / 6570 / 6570 |
| dispatchSpreadUs min/median/max | 237 / 265 / 283 |
| sdWaitMs | 0 throughout |
| false BUSY | 0 (probesDeferred +35, probesRun +88) |
| heap | 26,875 -> 22,967 KB (gallery one-time), internalMin 52 KB, DMA 15 KB flat |

Card-pull verification on sets 5/10/15/20: every C1-C4 file's card CRC ==
reply crc32, decodes 1600x1200. Per-set identity holds: one UUID, four frames
named for their own camera, no channel swap, no cross-set file mixing.

**Partial-failure contract (§8).** Verified in code and by the pre-fix run's
three genuine partials, not by a physical node power-off (the bench is driven
over serial; making a node unavailable needs hands on its USB-C). The
invariant is structural: workers write and close each `C<n>.JPG` first,
`status = (stored == online) ? complete : partial` with `frameCount = stored`
(count of `ok` frames only), META built and committed LAST, and any
pre-commit failure aborts the whole folder (`storage_capture_abort`). META can
never claim four when three stored - the pre-fix partials proved it live
(cam2 entry `file:null` + error, frameCount 3, status partial). The physical
power-off case is left for an operator.

**Camera UART watch, four channels, ~120 sets across both runs.** No literal
FIFO-overrun flag; the loss presents as `TIMEOUT cmd 0x11 ... held ~8.0 KB
disc 0B` - tail loss near offset 8192. Per channel over the pre-fix run: C1 25,
C2 37, C3 21, C4 29 READ timeouts, all but 5 `disc 0B` (clean tail loss), 5
with a resync. On the fixed image every loss was recovered by retry with a
matching CRC and no frame was lost. **offset-8192 tail loss is REPRODUCED
under four-way load, not fixed** - the fix makes it cheap to recover.

**C6 recovery (§17): REGRESSION - the P4 panics.** `C6_RESET_BENCH`
deterministically panics the P4 on 0.4.20 (three resets, three panics,
`resetReason=panic`), with or without a capture in flight. Coredump:
`assert failed: eh_host_mcu_transport_process_init_event
init_event.c:358 (probe)` in `sdio_process_rx`. `net_hosted.c`,
`radio_recovery.c` and esp_hosted (3.0.6) are unchanged since 0.4.6 (when C6
recovery was GO); the boot log now reads `recovery reserve: 0/2 x 16384 B held;
largest free 15872 B` - internal-DMA headroom fell below the 16 KB reserve, so
the reserve is not held and re-init asserts. Filed as issue #162 (radio/memory
owner; out of this gate's scope to fix). Cameras return ready after each
panic-reboot, so local capture survives, but the session does not.

**Connected coexistence (§14-16, 18-20), offline backlog (§15), Roll
provenance (§19), backend hashes (§18): NOT RUN.** NVS was wiped by the
partition-table reflash, so there are no Wi-Fi credentials and no Roll device
token; these need an operator re-provision (Studio, PROVISIONING_TOKEN) - the
camera never self-mints. The single-camera Gate F queue fixes are unchanged in
this image; four-camera upload durability is unproven pending re-provisioning.

**Verdict: FOUR-CAMERA TRANSPORT NOT PROVEN.** Local grouped-capture transport
and four-frame set correctness are proven on the connected-free path after the
fix (20/20 complete, truthful, durable to the card, fresh, identity-correct,
UART losses recovered). Blocked from GO by: the C6-recovery P4 panic (#162, a
radio-memory regression) and the connected/backend/offline/Roll sections that
need operator re-provisioning after the NVS wipe. The physical partial-failure
case also awaits an operator. No four-camera synchronization or flash work was
started.

### Four nodes on four wires - the basic four-camera hardware proof, 2026-09-02

**Scope (#159).** Prove each of the four XIAO ESP32-S3 + OV3660 nodes works
independently on its wired UART, then that all four are simultaneously visible
to the P4, then one individual capture per channel with all four connected.
Nothing else: no grouped shutter (#132), no synchronization, no skew, no
exposure-quality claim (#156), no Roll/network/SD-architecture change. All
four nodes were wired throughout - "individually" means individually
addressed, one channel at a time; nothing was physically detached.

**The rig.** As `board_d4v1.h` and as wired: CAM1 UART1 TX GPIO52/RX GPIO51
(JP1 7/9), CAM2 UART2 GPIO50/49 (JP1 11/13), CAM3 UART3 GPIO34/33 (JP1 17/8),
CAM4 UART4 GPIO30/29 (JP1 12/14); common GND, each XIAO on its own USB-C, no
P4 5 V to the nodes, SYNC_OUT and FLASH_EN disconnected. Node firmware 0.4.19
on all four (self-reported over HELLO).

**The enabler (`aa9a541`).** `CAMERA_TEST` was the last cam1-only door:
`run_capture()` now takes the channel and uses the per-channel camlink calls
end to end; the stored frame is `C<n>.JPG` in its own TC folder; the reply
says which cam it measured; `CAMERA_LINK_STATS(_RESET)` lose the Milestone 1B
gate and answer for the asked channel. Image: clean `git archive` of
`aa9a541`, `kino-p4.bin` 1,527,696 B, SHA-256
`6c1ecd32adf7f7a006d6ffb7297d3999f49276ef0c20c70887dad97a13c9c48a`, two
passes identical, bench flags as every image this bring-up, P4 only, C6 and
the nodes untouched. Flashing the 0.4.9 partition table reset the persisted
session counter (boot-477 → boot-2); the app offset is unchanged by design.

**TEST 1 - individual proof, one channel at a time.** For each channel:
`CAMERA_STATUS` (the sweep's HELLO result), one `CAMERA_TEST` capture, the
stored frame pulled to the host and decoded (PIL), link-stat deltas around
the transaction.

| Cam | Sensor · node fw | HELLO | Capture | JPEG | node/transfer/stored CRC | host decode | link deltas |
|---|---|---|---|---|---|---|---|
| CAM1 | OV3660 · 0.4.19 | ok, 4 ms | TC_000002, 1150 ms (node 52 / transfer 743 / SD 298) | 66,658 B | `41918fb0` ×3 | 1600x1200, SOI/EOI, decodes | +0 timeouts, +0 CRC |
| CAM2 | OV3660 · 0.4.19 | ok, 4 ms | TC_000003, 1768 ms (386/974/332) | 87,486 B | `b630e6bd` ×3 | 1600x1200, decodes | +0, +0 |
| CAM3 | OV3660 · 0.4.19 | ok, 4 ms | TC_000004, 1563 ms (394/806/273) | 72,406 B | `8bcf52d1` ×3 | 1600x1200, decodes | +0, +0 |
| CAM4 | OV3660 · 0.4.19 | ok, 4 ms | TC_000005, 1617 ms (408/875/266) | 78,576 B | `e326c57d` ×3 | 1600x1200, decodes | +0, +0 |

Every capture: three checksums agree (node CRC over the frame, CRC on the
fly during the UART transfer, CRC of the file read back off the card), the
host's own CRC32 of the pulled bytes matches too, and the node returns
ready. An earlier CAM1 pass (TC_000001/TC_000002 duplicates from a harness
retry) behaved identically.

**TEST 2 - simultaneous discovery.** 14 observations over 3.7 min spanning
23 firmware probe sweeps (`probesRun` 148 → 240, four probes per sweep,
`probesDeferred` +0): all four channels `ready/online` in all 14
observations; **0 offline transitions**; per-channel link over the watch:
+23 tx frames, +23 rx frames, **+0 timeouts, +0 CRC errors** on every wire;
`lastError` empty everywhere.

**TEST 3 - one individual capture per channel, all four connected.**
TC_000006-TC_000009: CAM1 67,067 B `8837b2eb`, CAM2 118,376 B `d1343cf4`,
CAM3 86,448 B `5ac09a73`, CAM4 99,083 B `051c5776` - all three checksums
agree on each, every frame decodes at 1600x1200 on the host, four distinct
images, 0 timeouts, 0 CRC errors, every node ready afterwards.

**Registry.** All fifteen CAM2-4 rows moved UNVALIDATED → VALIDATED from
real events in this session: `_UART` and `_NODE_LINK` ("node HELLO
answered"), `_SENSOR_DETECT` ("OV3660"), `_JPEG_TRANSFER` ("transfer CRC
matched node CRC"), `_SD_WRITE` ("stored file checksum verified").

**UART watch.** No FIFO overrun, no failure near offset 8192, no chunk
retries anywhere in the run - eight captures, ~660 KB moved across four
wires, zero link errors.

**Verdict: BASIC FOUR-CAMERA HARDWARE PROOF GO.** Each node works
independently on its intended UART and all four are simultaneously visible
and photographing. Not proven here, deliberately: the grouped four-camera
shutter (#132), synchronization and skew, exposure quality (#156), and
four-camera behaviour under upload load (Gate F ran on one camera).

### The four-camera link stops losing chunk tails - measured with a probe, not reasoned - 0.4.28, 2026-09-02

Issue #158: four cameras lost about one chunk tail per capture (a 400 ms
retry each) and ~3% of preview frames, with crcErrors 0 across tens of
megabytes. The record blamed cache maintenance blacking out the link-ISR
core, and two fixes built on that explanation changed nothing: pinning every
cache-syncing task (viewfinder pumps, gallery, capture workers, coordinator)
to CPU1 went 21 -> 21 lost tails in 20 captures; slicing the SD writes to
16 KB went to 19. Reasoning was exhausted, so a probe was built: isr_watch.c,
a 1 ms gptimer on CPU0 with a flash-resident handler, held off by exactly
what holds the UART ISR off, recording every gap over 1.3 ms with the task on
each core, logged by capture_fire beside the chunk retries.

What it showed. Gaps of 1.5-2.9 ms, constantly, ending under ui, gallery and
the capture workers on CPU1 or with both cores idle - cache stalls, which no
pinning can move. And the arithmetic under every note in the tree was wrong:
"1.39 ms of FIFO slack" assumes the ISR fires on the first byte, but the IDF
driver fires at 120 of 128 (UART_FULL_THRESH_DEFAULT, esp_driver_uart), so
on a continuous 8 KB chunk the ISR has 8 bytes - 87 us. The held-byte counts
in the TIMEOUT lines matched: 8055-8194 of ~8210 held, 16-160 lost, exactly
what a 1.2-3 ms gap costs at 92 bytes/ms.

The fixes. uart_set_rx_full_threshold(32) in cam_link.c gives the ISR ~1 ms;
capture.c stages all four frames in PSRAM and writes them to the card after
the LAST transfer, so the card's 2 ms stalls land on an idle link;
CHUNK_READ_TIMEOUT_MS 400 -> 250 because a lost tail never arrives and the
timeout is the price of every retry. The 2026-08-29 "UART_ISR_IN_IRAM made
it worse" result reproduced (54 lost tails in 12 captures) and is explained:
with an 87 us budget the IRAM ISR misses by 2-10 bytes constantly. It also
costs internal RAM (the ISR code shares the SRAM with the heap) and on the
0.4.24 image that starved I2S, the JPEG decoder and the SD driver at boot and
panicked app_main - the second panic loop of the evening after 1dff180's.

Twenty CAMERA_CAPTURE requests 6 s apart, four nodes at 0.4.19. The bench
image for the middle rows was 9f0e59e + the change under test, because HEAD
(1dff180) did not boot on this unit at the time:

| image | captures | lost tails | note |
|---|---|---|---|
| 0.4.25 baseline | 12 | 21 | 1 META.JSON write failure; 6 requests lost to another session on the port |
| + every cache-syncing task pinned CPU1 | 19 | 21 | no change |
| + SD writes in 16 KB slices | 19 | 19 | no change |
| + CONFIG_UART_ISR_IN_IRAM (12 requests) | 12 | 54 | worse, 2-10 B short each |
| + RX threshold 32 | 20 | 13 | first 12-capture run: 3 |
| threshold 32 + IRAM ISR | - | - | boot panic, internal RAM |
| 0.4.28: threshold 32 + writes after transfers | 20 | **0** | HEAD 2bc5c51 + this; internal free 98 KB, largest DMA 31 KB |

And the serial writes cost nothing: a four-frame capture now completes in
2.9-3.1 s (CAP_000197-212, 634-690 KB) against 3.3-4.5 s before, because the
0.25-0.4 s of retries it used to carry are gone. The probe's only remaining
gap is one 1.7-2.9 ms ui present at +65-78 ms, before any transfer starts.

Also in this version: the quad detail view (#163) shows all four looks 2x2;
and a panic audit of the whole P4 tree (two ESP_ERROR_CHECKs total, no
abort/assert, every allocation checked) closed the indirect surface: the
nvs_flash_init aborts in app_main degrade, hwv marks reach NVS only from
kdp_server's known-good stack, a JSON depth prescan fronts every untrusted
parse, the node's JPEG size is bounded above, and the main and event task
stacks are raised.

Soak, 2026-09-03 03:56-05:06, on 0.4.29 (516cfa8, which carries all of the
above): 120 CAMERA_CAPTURE requests 30 s apart, 120 complete, 0 partial,
0 chunk retries. Internal heap 91 KB free before and 88 KB after with the
boot minimum unchanged at 46 KB, so nothing leaks per capture; ui passes
165,058 -> 198,747, never stalled. The viewfinder counters read before the
soak, after 4,112 s of uptime with the SHOOT screen up for part of it:
cam1 12,678 frames, shortRead 7 (0.06%), oversize 5, noLink 3, decode 0;
cam2 12,747 frames, shortRead not captured by the read, oversize 5. Against
the 3% (591 of 19,011) that opened #158, the threshold closes the preview
loss too. Still unexplained on #158: cam1's lower preview rate.

### The way the clip does it - hard cuts, 10 fps, continuous, 0.4.23, 2026-09-02

Decision on the reference measurement below: the camera plays wigglegrams
exactly as the reference reel does. The crossfade is removed outright - not
set to zero, removed: no composite buffer, no sub-steps, no timing klog - and
the player is #160's one-frame-per-period again, from the aligned decode of
0.4.21. The camera's defaults move to wiggle.fps 10 and wiggle.loop
continuous (config_store.c, PURE_WIGGLE_FPS_DEFAULT, ui.c's fallback), and
MockKinoDevice's loop default moves with them so a fresh mock and a fresh
camera agree; the mock and packages/media already said 10 fps, so the
firmware's 8 was the drift. A configured unit keeps its saved values - the
bench unit was set to 10/continuous by hand under 0.4.22 and reads the same
now. host_preview drops the photo_wiggle_blend shot (56 -> 55 renders), all
others byte-identical. Flashed to KD4-D121BC - from the shared working
tree, so the flashed image also carries a concurrent session's then-
uncommitted provisioning edits (kdp_server.c, kdp_net.c, main.c, meta.c),
which land as 0.4.24; the committed 0.4.23 source was not flashed alone.

### The snap comes back - a short fade instead of a dissolve, 0.4.22, 2026-09-02

0.4.21's crossfade was judged on glass within the hour (cameras on the
bench, not in the rig): smooth, and dead. Blending frame k toward k+1 across
the whole dwell means the picture is always halfway between two lenses and
never pops, and the pop is the wigglegram. 0.4.22 keeps the sub-step
machinery and changes what it draws: at the start of each dwell the PREVIOUS
frame fades INTO the new one over a fixed WIG_XFADE_MS (70 ms) with an
ease-out curve, sampled at the end of each sub-step's display interval, and
the rest of the dwell holds the raw frame. At the default 8 fps the boundary
composite already carries ~84% of the new lens (27/32), lands fully one
sub-step later, and the raw frame holds for the remaining ~60 ms. One-way
wraps and the first dwell after start stay hard cuts as before. Sub-steps
inside the hold owe no repaint, so the composite runs at most twice per frame
step instead of on every sub-step - the blend cost drops with it.

host_preview's photo_wiggle_blend shot now shows the boundary composite: the
harness bar at C2's place near full weight and a faint ghost at C1's; all
other renders byte-identical. Flashed to KD4-D121BC as 0.4.22; the swing is
judged on glass and WIG_XFADE_MS (ui.c) is the knob - 0 is #160's hard cut.

The reference, measured. A 14 s clip of another four-lens camera's output
was supplied as "the motion I want". Mean absolute frame-to-frame luma
difference over its wigglegram section, at the clip's 30 fps: the picture
changes every third frame and the difference between changes is exactly
zero - 10 fps, hard cuts, no crossfade at all. The changes come in a
pattern of three small steps (9-15) and one large (35-41): a ONE-WAY
four-frame loop, 1-2-3-4 then snap to 1, not a bounce. The smoothness in
that clip is alignment - the subject is pinned and the background moves -
plus the constant direction, which reads as rotation. Neither is a blend.
So the bench unit's wiggle.fps is set to 10 and wiggle.loop to continuous
(SET_CONFIG + SAVE_CONFIG) to match, and the alignment path from 0.4.21 is
the thing that will close the remaining gap once captures carry a
calibration block - which needs the cameras in the rig, not on the bench.

### The swing stops jumping - aligned frames and a crossfade, 0.4.21, 2026-09-02

0.4.20 played the wigglegram as four stills swapped at wiggle.fps, and on
glass that reads as pictures jumping. 0.4.21 does two things about it, both
ported from the Roll's own worker rather than invented on the panel.

Alignment: pure_align_plan() is a field-for-field port of
packages/media/src/alignment.ts (overlap crop, per-camera shift, rotation
slack folded into the crop). When a capture's META.JSON carries a
calibration block, each frame is decoded through the same crop and shift the
worker uses to bake the WebP, so the subject sits still and only the parallax
moves. When it does not - and today no capture does, because nothing in this
firmware writes that block and no per-camera offsets are stored on the device
- the path is literally 0.4.20's thumb_load(); no offset is invented, and the
2 px inset a zero plan would add is never applied. The aligned path is proven
by the host tests and by a host_preview render that pushes synthetic frames
through the plan; it has not been exercised on hardware because no card has
the data.

Crossfade: between frame k and k+1 the picture is k blended toward k+1 in
sub-steps at WIG_BLEND_FPS (30), so the default 8 fps swing is four
sub-steps of a 1/32-weighted RGB565 composite instead of one cut. Frame
boundaries stay raw frames; a continuous/one-way wrap stays a hard cut
because the snap is that mode's effect; a held sweep, a partial swing, a
missing frame or a refused blend buffer all fall back to the raw frame. One
more 322,944 B PSRAM buffer, allocated on first use.

Measured on this unit: P4 0.4.21 flashed, all four nodes online at 0.4.19,
CAMERA_CAPTURE stores a four-frame capture. The composite cost against the
20 ms ui pass is arithmetic so far (~161k px x 3 PSRAM buffers ~ 6-10 ms per
sub-step); the firmware now times it and klogs "wiggle CAP_ crossfade: N
composites, worst X us" when a swing stops, so the number is read off the
next gallery session on glass. If worst exceeds ~15 ms the knob is
WIG_BLEND_FPS (20), the other exit is ppa_do_blend.

Also in this version: d7413c2 (#162) had left the net_hosted.h include in
kdp_server.c behind an opt-in bench guard while calling
net_hosted_recovery_ready() unconditionally, so both shipped configs failed
to compile; the include is unconditional now, as main.c has always had it.

### The photo screen plays the wigglegram - 0.4.20, 2026-09-02

The camera's whole purpose, finally on its own panel: opening a wiggle
capture from the gallery plays it, bounce order 1-2-3-4-3-2 at wiggle.fps
(clamped 5-15, default 8). The order comes from pure_wiggle_sequence(), a
device-side port of packages/media/src/sequence.ts - the same module that
bakes the Roll's WebP - so the swing on the panel and the swing a guest sees
are the same photograph in the same order, including the rule that a mirrored
bounce rests mid-swing rather than on an end. Partial captures play the
frames that exist (the order is built from a decoded-frames bitmask, not
META's count) under a "3 OF 4 FRAMES" note; an exhaustive host test over all
15 masks x 3 loops x 2 directions pins that no absent frame is ever
scheduled. C1 still shows instantly - the other frames decode one per gallery
turn in the task's idle branch, yielding to the shutter; a dialog or an
in-flight capture pauses the swing, navigation or DELETE cancels it without
waiting. 1.23 MiB of PSRAM, one memcpy + present per frame shown, ui.stalled
kept truthful (playing owes frames; loading, resting or paused owes none).

Flashed to KD4-D121BC (P4 0.4.20, nodes 0.4.19), all four cameras online.
This version also carries #159 from a concurrent session: the bench capture
command reaches all four channels and CAMERA_LINK_STATS answers per channel.

### Four cameras, one register, and a mean luma of 5.3 - 0.4.19 bench, 2026-09-01

The first session with all four camera nodes live. Board `KD4-D121BC`, four
XIAO ESP32-S3 + OV3660 nodes on UARTs 1-4 at 921600, every node's own USB to
the PC for power and programming.

**Four-camera capture works.** `CAP_000640`: 4 frames, `complete`, dispatch
spread **86 us**, first run of that path on hardware ever. To get there the
P4 stopped hardcoding CAM2-4 offline in `build_camera_info()` - the
"milestone 2" stub had outlived the driver, which had long since brought up
all four UARTs, swept all four channels and pumped all four viewfinders. Same
defect family as D21's constants; every channel now answers for itself
through `camlink_get_info_ch()`.

**Every frame was near-black in a well-lit room, and the cause was one
register written in the wrong units.** Measured, not eyeballed: frames pulled
off the card and decoded read mean luma **5.3/255** (max 149) and did not
converge across captures (third in a row: 6.4, max 55). META showed sane
settings on all four frames - aeLevel 0, gainCeiling 16 - so the look was not
the culprit. A one-shot boot diagnostic dumping the sensor's own status
cracked it:

```
AE at boot: aec=1 aec2=0 agc=1 ae_level=0 aec_value=490 agc_gain=2
            gainceiling=248 awb=1
```

AEC and AGC were on; `agc_gain` was pinned at 2 of 30; and `gainceiling` read
248 in a field documented 0-6. The OV3660's `set_gainceiling()` in
esp32-camera is TYPED as taking the `gainceiling_t` enum and actually writes
the value raw into `0x3A18/0x3A19`, the AEC gain-ceiling registers, which
hold gain in **1/16 steps** - the part's own power-on default is 248 = 15.5x.
So `gainceiling_from_factor(16) -> enum 3` set the ceiling to **0.19x**: the
AGC was forbidden from applying gain, and only an emissive subject (a
monitor) was bright enough to register - which is why every earlier bench
photograph of a screen looked plausible while the room around it was black.
Nothing wrote this register before the sensor path landed in 0.4.9, so the
sensors ran on their sane default until the firmware "configured" them.

**Fix (0.4.19, node):** `gainceiling_raw_for_sensor()` - for the OV3660 the
requested factor times 16 (16x -> 256), capped at 64x where the ten bits run
out; the enum stays for parts that mean it. Measured on the same desk in the
same light: mean luma **5.3 -> 45.7**, full range 0-255, cam1's frame grew
58 KB -> 290 KB, and the photograph is a photograph.

**Costs and residuals now visible because exposure works:**
- Preview frames grew ~3.5 KB -> ~4.8 KB at q30, so four-camera preview sits
  at ~12 fps (each frame is 52 ms of a 92 KB/s line). `previewQuality: high`
  (q18) trades further rate for less blocking; the wire is the bottleneck.
- Four-camera preview loses ~3% of frames to READ timeouts - `crcErrors 0`
  over 62.5 MB, `timeouts 639`, so the wiring is electrically clean and the
  deadlines/buffers are not sized for four concurrent streams. Issue #158,
  measured with 0.4.18's new `camera.viewfinder.drops` counters (shortRead
  577-591 per camera dominates).
- A node reset can leave the sensor unprobed (`Camera probe failed 0x106`)
  and the node still reports `state: ready` - issue #157. Found the expensive
  way: **opening a camnode's USB console asserts DTR and RESETS the node**,
  which is now a recorded bench hazard; prefer klog and CAMERA_STATUS, and
  after any console read re-check sensorDetected.

End state: P4 0.4.19 and all four nodes 0.4.19, all online, sensors detected.

### The camera stops lying about itself, and the conformance suite runs from a terminal - 0.4.18 bench, 2026-09-01

Board `KD4-D121BC`, P4 over USB-Serial-JTAG on COM8, one XIAO on CAM1
(OV3660, node 0.4.13), `uartErrors 0` throughout. First session in which
Studio's conformance suite ran against physical firmware since 0.4.9 - it had
been browser-only until `scripts/kino-conformance.mjs` (issue #155) gave it a
Node transport.

**The first run, against 0.4.17, found three drifts in seven seconds.**
25 of 32 cases passed. The failures that mattered:

| case | verdict |
|---|---|
| `HELLO` | SHAPE - `unknown clockSource network`. The firmware sends it (clock.h: `host > network > persisted > unset`, `network` existing so TLS can validate a certificate); the normative type declared three values. The type was stale, not the camera. |
| `GET_MODES` | SHAPE - `missing wiggle`. Two defects behind it, below. |
| `CAMERA_TEST (CAM2)` | ERROR on a channel this body does not have fitted - normal bench configuration reporting red. |

**GET_MODES was lying, and the type never described its reply.** The handler
hardcoded `available: false` and `unavailableReason: "No capture pipeline in
this build"` - a string from the M1B era nobody revisited when capture landed
in 0.3.0. Measured in one run: `GET_MODES` said both modes were unavailable
for want of a capture pipeline, and eleven cases later `CAMERA_CAPTURE` stored
`CAP_000629`, 1 frame, `complete`, 2980 ms. Separately, `GetModesResponse` in
the normative type declared `{ modes: ShootMode[] }` - a bare string array -
while the P4 has answered `{ active, modes: [{id, name, available,
unavailableReason}] }` since 0.3.0. Nothing caught either: the mock matched
the stale type so every test passed, and the only reader was a conformance
case that had never met hardware. Both recorded as D21.

**0.4.18 answers the truth**, derived from the predicate `capture_fire()`
itself uses, in its order - card, then camera:

```
"active": "wiggle"
wiggle  available: true   unavailableReason: null
quad    available: true   unavailableReason: null
```

**The re-run against 0.4.18: 26 pass, 2 skipped, 4 unsupported, 0 shape, 0
error.** Both shape failures gone; CAM2 skips with `CAM2 is not fitted on this
unit`. The four remaining are the documented unimplemented opcodes -
`CAMERA_CALIBRATE` 0x35, `CAMERA_PREVIEW` 0x34, `MAINTENANCE` 0x50,
`FW_BEGIN` 0x61 - and D17 now lists them so the next person can tell an
expected gap from a regression. Link across the run: `crcFailures 0`,
`timeouts 0`, `resyncs 5`, `readRetries 0`.

**Two failures in the first 0.4.18 run were the suite tripping over its own
side effects**, which is what a first hardware run is for. `CAMERA_CAPTURE`
answered `A capture is already running` because `CAMERA_SOAK_TEST` runs
immediately before it and its captures were still committing - 0.4.17 had
merely been slow enough to pass. And `MEDIA_THUMB` failed on a capture with no
thumbnail: `CAMERA_TEST` stores a `TC_*` single-frame capture with `C1.JPG`
and no `THUMB.JPG`, earlier in the same run, and the MEDIA cases pick the
newest capture. Both fixed in the suite, not the firmware: one bounded retry
after a real settle (a second refusal still reports, because then something
no case started is holding the pipeline), and an explicit skip naming why the
capture has no thumbnail.

**Also in 0.4.18, the diagnostics that cost this session hours.** The
once-a-second `ui ... STALLED` line fired on every idle screen and evicted
real evidence from a fixed-size ring; it now reports on an edge and only when
a frame was owed, taking a healthy idle camera from 1.0 line/s to **zero** and
a 60 s stall from 60 lines to 2. `GET_RUNTIME_STATS.ui` (`passes`,
`lastPassAgeMs`, `stalled`) makes a wedged display task detectable by a host
for the first time - there is no watchdog on it, so every other field answered
normally while the panel was frozen. A refused card operation now names its
holder (`Card is busy: the camera UI (task gallery) holds it`) instead of
blaming a capture that was never running. Refused preview frames are counted
by reason and surfaced under `camera.viewfinder`, where before an oversized
frame was indistinguishable from a slow camera. D22 records the two new
fields.

### Deleting a queued capture left its folder for ever, 0.4.14 bench, 2026-08-31

Board `KD4-D121BC`, 529 capture directories on the card, all of them test
shots and most of them queued to a Roll at some point. Asked to clear the
roll, and the count refused to move.

**What the wipe showed.** `MEDIA_DELETE` over KDP freed the JPEGs - card free
space climbed to 29,750 MB - while `MEDIA_LIST` went on reporting **529**
captures. `media_scan()` counts DIRECTORIES, and the directories were still
there: `storage_capture_delete()` unlinks the six names in
`STORAGE_CAPTURE_FILES` and then `rmdir()`s, and `rmdir` refuses a non-empty
directory. `UPLOAD.JSON` - written inside the capture folder by
`upload_store.c` for every capture queued to a Roll - was in neither list. So
275 photographs deleted, 275 husks left, and the gallery counting them.

The same file already carries the comment describing this exact failure the
first time it happened, with `THUMB.JPG`. Second file, same trap. The boot
orphan sweep had been naming it once per boot for weeks:
`orphan capture kept (unexpected contents)`.

**Fix (0.4.14).** A second list, `STORAGE_CAPTURE_INTERNAL_FILES`
(`UPLOAD.JSON`, `UPLOAD.TMP`), unlinked by the delete path and deliberately
NOT added to `STORAGE_CAPTURE_FILES` - that array is also the `MEDIA_READ`
allow-list, and the device's upload state has no business on the wire.
Deleting the record with the photograph is right on its own terms: the file it
would upload is gone, and `rq_reconcile_action` already ignores a folder with
no META.JSON.

**Verified.** Flashed 0.4.14 and resumed the wipe: the count dropped for the
first time - 529 -> 325 -> 285 -> 245 -> 59 -> **0** - 219 removed on that
pass with 0 failures, 494 over the session. After a reboot: `MEDIA_LIST`
total **0**, 29,812 MB free, and no `orphan capture kept` line in the boot
log, so the husks left by the pre-fix deletes were swept too.

**Two findings recorded, not fixed (#150).** While the card held more than the
gallery's 240-entry cap, every delete owed a full walk (an older capture
should surface, and a delete cannot invent a name it never read), so bulk
`MEDIA_DELETE` storms `BUSY`: 50 deletes then a wall of refusals, workable
only with backoff and 60 ms pacing. And `with_card()` answers that refusal
with "Card is busy with a capture" for ANY acquire timeout - it sent this
investigation looking for a capture that was never running.

### The quality flip - the register write that ruined the bottom of the frame, 0.4.11-0.4.13 bench, 2026-08-31

Board `KD4-D121BC`, one XIAO on CAM1 (OV3660), P4 over USB-Serial-JTAG on
COM8, node console on COM6, 527 captures on the card. Everything below was
driven over KDP from the bench script; nobody touched the unit except to
report the symptom.

**The report.** A photograph taken by the shutter looked "glitched on the
bottom, quality horrid" on the photo screen. Three claims got made and two
died on evidence: the once-per-second `ui ... STALLED` klog line is printed
by the UI task itself when nothing repaints - it is idle noise, present on
0.4.9, and the task was answering touches the whole time; the on-screen
softness is the photo pane's n/16 PPA quantisation matting a 1600x1200 frame
at 400x300 into 464x348 - a 0.4.9 consequence of settings actually reaching
the sensor, cosmetic. The third claim survived: `MEDIA_READ` pulled
`C1.JPG` off the card in 8 KB pages and a desktop decode showed the bottom
~15% as coloured noise. Valid EOI, matching CRC - the CRC covers what the
sensor emitted, and the sensor emitted a ruined frame.

**The mechanism.** The OV3660 encodes JPEG in-sensor while free-running.
Since 0.4.9 the look's quality is written to the sensor right before the
trigger (and the finder writes its own between shots), so the quantiser is
re-tabled under the frame mid-readout: top of that frame old-quality,
bottom garbage. `camsensor_discard_queued` cannot help - it drains frames
that are FINISHED, and the damaged frame finishes after the drain.

**Reproduced on demand:** three `CAMERA_PREVIEW` frames (register at finder
quality) then `CAMERA_CAPTURE` (register flips to look quality 9) -
`CAP_000612`, bottom band corrupt in a desktop decode, twice for twice.

**The fix (0.4.13, node only).** `camera.c` stamps `esp_timer` time when a
register that shapes encoding changes (quality, framesize);
`node_server.c`'s photograph path releases any frame armed before that
stamp and takes the next one, bounded at 3, previews exempt. Costs one
frame period and only after an actual settings change.

**Verified:** same repro sequence, `5f2ccbab` - clean corner to corner,
`nodeFrameAgeUs` **-283828**: the served frame was armed 284 ms AFTER the
request began, which is the retry visibly discarding the in-flight frame.
Node image built at d8aeeae+fix; reflashed as 0.4.13 after the version
records landed. One flashing lesson recorded: after `esptool read-mac
--after no-reset`, the write-flash's own reset did not start the app - the
node stayed silent until an explicit `--before default_reset` cycle, and
the P4 counted uartErrors against the dead link the whole time.

### The sensor obeys the slot, and META stops lying about it - 0.4.9 bench, 2026-08-30

Board `KD4-D121BC`, CAM1 online (node also 0.4.9 - one shared VERSION), C6
link up. Radio image 1,493,984 B, SHA-256
`ec44e8c15ff2a767c9424975a8a54f2291502e043fb903d0ef334fda0581ba62`, flashed
over COM8 on the OLD partition table (the new one in `partitions.csv` stays
unflashed until its NVS-erasing bench session, issue #143).

| Subsystem | Evidence | Status |
|---|---|---|
| `NL_CMD_SENSOR` end to end | Look `bench-dark` (-2 EV, gainLimit 4, q86) then `bench-q60` (0 EV, gainLimit 16, jpegQuality 60): META `sensor` per frame reads `{aeLevel -2, gainCeiling 4, quality 9}` then `{aeLevel 0, gainCeiling 16, quality 20}`, and the file sizes move with the settings | **VALIDATED** |
| Look quality owns the register | The reviewer-found defect - CAPTURE's own `quality` overwrote the look's an instant before the exposure - is fixed and proven: q60's sensor value 20 survived into META and the stored file | **VALIDATED** |
| gain low → auto restores | QUAD, cam1 slot `gain: "low"` then `"auto"`: `gainCeiling` 4 on the first capture, 16 on the second - the explicit restore fired; without it the second shot kept 4x and META said otherwise | **VALIDATED** |
| `recipeIds` in META | Stamped at the shutter for the first time: `["bench-q60"]`, `["bench-dark"]`, and per-slot in QUAD. Every photograph before 0.4.9 lists as recipe-less whatever look took it | **VALIDATED** |
| Not measured | The two-capture mean-luma brightness check (file size moved as expected but no luma was computed); `previewQuality`'s per-step bytes/fps on the finder; the three new built-in sounds and the warning tone by ear; the LOOK/SOUND/DISPLAY screens by touch | open |

**Bench trap, recorded:** on a card holding ~520 captures, the first ~60 s
after boot are consumed by the orphan sweep, the upload reconcile and the
gallery scan, all serialised on the card. KDP commands sent in that window
queue in the RX ring and execute late - two whole bench chains "timed out"
while every command in them eventually ran, including two captures. The
camera was never wedged; the bench has to resync (one long-timeout command)
after any reset. That backlog behaviour is worth an issue if it bites again.

### Looks and sounds on the card, and the 4 KB frame that never arrived - 0.4.8 bench, 2026-08-30

Board `KD4-D121BC`, CAM1 online, C6 link up. Firmware 0.4.8 radio build,
`kino-p4.bin` 1,486,480 B (3% of the factory partition free - issue #143),
flashed over COM8, hash-verified. Everything below over USB-Serial-JTAG with
`scripts/kino-bench.mjs` and the new `scripts/kino-sound-bench.mjs`.

| Subsystem | Evidence | Status |
|---|---|---|
| `GET_CAPABILITIES` | `firmware 0.4.8`, `recipes: true`, `customSounds: true` | **VALIDATED** |
| Looks: list, upload, select, delete | `GET_RECIPES` 4,145 B: the eleven factory looks, `custom: []`. `UPLOAD_RECIPE` of a `bench-look` document -> `{ok, id}`; listed at 4,489 B. `SET_RECIPE {id, cam: "cam2"}` -> `quad.slots.cam2.recipeId` in `GET_CONFIG`; `SET_RECIPE {id: "mono"}` -> `wiggle.recipeId`. Unknown id -> `NOT_FOUND`; `cam: "cam9"` -> `INVALID_ARGUMENT`. `DELETE_RECIPE` -> `{ok}`, a second delete -> `NOT_FOUND` | **VALIDATED** |
| Sounds: upload, list, read back | 300 ms 880 Hz clip, 9,644 B: `SOUND_BEGIN` -> `{sessionId: 1, chunkSize: 8192}`, two `SOUND_CHUNK`s (`received` 8192 then 9644), `SOUND_END` -> `{ok, sound: {snd-tone, 9644 B, 300 ms}}`; `GET_SOUNDS` lists it; `SOUND_READ` returned 9,644 bytes. `SET_CONFIG shoot.shutterSound = snd-tone` accepted (rev 72). Whether the clip plays on a press is the operator's ear, not recorded here | **VALIDATED** (transfer); playback unrecorded |
| Replies over 4 KB | First `GET_RECIPES` attempt: 15 s timeout, decoder saw no frame. Raw capture of the port showed only console text and LOG events - the reply never left the board. Cause: `usb_link_write()` handed the whole frame to `usb_serial_jtag_write_bytes()`, whose 4096-byte TX ring cannot take an item larger than itself; it returned 0 and the frame was dropped as "host gone". Sliced at 1024 B. After: `GET_RECIPES` 4,145 B and **`GET_LOGS` 14,150 B answer** - the first time a log dump has ever crossed this link | **FIXED and VALIDATED** |

The `discardedBytes` every host session reports are `ESP_LOG` console text
sharing the USB-Serial-JTAG port with KDP, not lost frames.

### The shutter has a pin, and it takes a picture - ECN-0003 bench, 2026-08-30

Board `KD4-D121BC`, one XIAO on CAM1 (OV3660, node firmware 0.4.1), C6 link
up. A 6 × 6 × 4.3 mm tactile switch wired between JP1 pin 21 (GPIO28) and JP1
pin 16 (GND), nothing else in the loop. Firmware 0.4.7 radio build from commit
`50c957a`: `kino-p4.bin` 1,450,544 B, SHA-256
`0f54bee737dacf3c35f85871c6fda84cf2cc168cb58a518926d5082fab707777`, flashed
over COM8 with esptool 5.3.1 at 921600, all three images hash-verified, board
reset by RTS. Stored `network.apiBase` (`http://10.20.99.57:3000`) carried
across, so no `KINO_ROLL_API_BASE` was compiled in.

| Subsystem | Evidence | Status |
|---|---|---|
| `BTN_SHUTTER` GPIO28 / JP1 21 | `GET_RUNTIME_STATS` lists a `buttons` task after the flash (2104 B stack free of 4096); it does not exist when no pin is assigned. First press: `GET_HW_VALIDATION` row `BTN_SHUTTER` -> `validated`, detail `GPIO28 pressed on JP1 21`. Pull-up, active low, 25 ms debounce as coded; no external parts | **VALIDATED** |
| Shutter fires a capture | The same press: `trigger +152214 us, 1 cam(s)`, `all frames in at +1876236 us`, `EVT_CAPTURE` `CAP_000405` `triggeredBy: "shutter"`, 1/1 frames, 81 KB, 2227 ms. A second press 25 s later: `CAP_000406`, 1865 ms. No reset (`resetReason: usb` from the flash, uptime continuous), C6 link and CAM1 unaffected | **VALIDATED** |
| `FLASH_EN_GPIO28` | Retired by the same ECN. `capture.c` now takes the `BOARD_GPIO_NONE` branch and logs `flash unassigned: no P4 pin for FLASH_EN since ECN-0003`. The row cannot flip on this revision and is kept as history | **UNVALIDATED, final for D4-V1** |

**Found on the way.** Sixteen consecutive `ui screen 3 ... frames 211 STALLED`
lines while the gallery sat idle between the two presses. Not a stall: on every
screen but SHOOT the UI presents only on a change, so the frame counter is
meant to sit still there and the once-a-second report reads that as a fault.
Issue #140. Two bench traps for the next flash from Windows: esptool 5.x
dropped `@flash_args` expansion (pass the addresses and files explicitly), and
the `esptool.exe` that Python 3.9 put on PATH is v4.1 and does not know the
ESP32-P4 - use `python -m esptool`.

### Shutter availability - the node sweep no longer refuses the shutter, 2026-08-30

**The defect, as measured.** Gate F left one refusal standing: `CAMERA_CAPTURE`
answered `NACK BUSY "A capture is already running"` with no capture running
whenever it landed in the background node sweep - 14 of 20 idle requests on
`549826b`, 1 of 20 after the 300 ms absent-channel probe (`7085bb1`), 5 of 41
under Gate F load (`c2df8a5`). Not radio, not upload, not the parser:
`cam_probe_task` in `main.c` took `capture_lock()` for its whole HELLO round,
so background discovery wore the shutter's exclusion.

**Why the sweep held the shutter's lock.** Two real hazards, both about
ordering rather than exclusion. A HELLO slipping between two chunk reads of a
live transfer opens with `uart_flush_input()` and loses the chunk (the
per-chunk byte loss the bench once recorded). A HELLO into an empty socket
holds that channel's mutex for its whole timeout, so a capture starting behind
it waited seconds. `cam_link.c` already holds one mutex per channel for
exactly one request/response, which is all the wire needs - two commands can
never overlap on a UART. What the mutex could not say was who may START.

**The fix (`48f362e`, firmware 0.4.7).** `cam_sched.[ch]` is the policy, no
ESP-IDF, host-tested: REAL CAPTURE > BACKGROUND PROBE. A probe begins only
when no capture is admitted (active or pending) and its channel is free;
otherwise it is deferred, not queued, and the sweep comes back 500 ms later
holding nothing. A capture is admitted whenever no capture is active -
maintenance never makes it BUSY - and if one probe is on a wire at that
instant the capture is pending until that single bounded transaction ends,
then starts; no probe can begin in the gap. `capture_lock()`/`unlock()` bind
`capture_active`, so the bench paths that hold the lock (CAMERA_TEST, the soak
job, the storage benches) defer probes exactly as a capture does.
`capture_fire()` waits on a semaphore the probe's end gives, capped at
`PROBE_BOUNDARY_MS` 3500 with a log line if ever exceeded. Channels are four
independent objects (CAM1-CAM4); a capture defers all four because a capture
fires every camera; the sweep chooses to run probes one at a time so four
empty sockets never time out together. Telemetry, additive: `CAMERA_CAPTURE`
`bench.probeWaitMs`; `GET_RUNTIME_STATS` `probesRun`, `probesDeferred`,
`captureProbeWaits`.

**Worst-case probe occupation a shutter can meet:** one transaction on one
channel - 300 ms on an absent channel (`OFFLINE_PROBE_MS`), a few
milliseconds on a present node, one 3000 ms transaction when a present node
has stopped answering. Never a sweep.

**Host tests.** `test_cam_sched.c`, 1,198 checks, cases A-L of the brief: idle
start, defer during a capture, capture wins before a probe, capture during a
probe waits then proceeds, two probes in flight wake once, a storm of probes
never starves the shutter, a real second capture is BUSY, a probe is not a
capture, one transaction per channel, state returns to idle, probes happen
between captures, CAM1-CAM4 in one object. All other suites unchanged (pins
350 with the other session's shutter-pin rows).

**Images.** `48f362e` (the scheduler alone, on 0.4.6): `kino-p4.bin`
1,451,504 B, SHA-256 `5aeede91…46bb`, two passes identical; `boot-437`.
Then the other session committed the shutter pin (`50c957a`, ECN-0003,
firmware 0.4.7) and flashed its own build; the final image here is a clean
`git archive` of `50c957a`, `kino-p4.bin` 1,451,072 B, SHA-256
`6764882e14366e8736fa2a999eb250727a0db7781c61563c8a7db8ddcbec3a50`, two passes
identical, bench flags as every image today, the working tree's
`dependencies.lock` overlaid, P4 only, C6 untouched; `boot-441`, SD mounted,
CAM1 `OV3660 ready`, `IP_READY`, queue empty, `failed` 11 parked from before.

**Test A - idle availability, 100 requests each image.** One request at a
time (the reply returns when the capture is done), gaps randomised 200-2600 ms
so requests land at every phase of the 10 s sweep.

| Image | requests | accepted | false BUSY | other | waited for a probe | max wait | sweep deferred / ran |
|---|---|---|---|---|---|---|---|
| `48f362e` | 100 | 99 | **0** | 1 `CAMERA_OFFLINE "No camera answered"` (#22; CAM1 ready before and after; not the sweep) | 12 | 279 ms | 75 / 176 |
| `50c957a` | 100 | 100 | **0** | 0 | 11 | 240 ms | 51 / 167 |

`totalMs` 1173 / 1345 / 1594 / 2424 (min / median / p95 / max) on the final
image; CRC 100/100; 100 unique UUIDs; chunk retries 1 (6 on the first image,
all recovered, CRC matched).

**Test B - the probe window.** A host cannot aim at a 300 ms probe through
a ~0.5 s bench process; the mode that polled `probesRun` saw each sweep 6-15 s
late and hit no window (20 of 20 accepted, `probeWaitMs` 0 - reported as not
targeting, not as evidence). The burst mode (40 back-to-back requests, 0-400
ms gaps) landed 9 inside a probe: waits 1, 2, 117, 135, 165, 188, 204, 223,
275 ms, none refused. With Test A that is 32 requests that met a probe on the
wire across the session: **0 refused, longest wait 279 ms**, every one under
the 300 ms transaction it waited for.

**Test C - a genuine concurrent capture still answers BUSY.** Two
`CAMERA_CAPTURE` frames in flight on one link do not test this: the KDP
dispatcher is single-threaded, so the second frame is parsed after the first
reply and simply runs next (three spacings, 300 / 800 / 1200 ms: both frames
accepted, serialised, 0 CRC failures - no overlap, no corruption). The real
BUSY needs the lock held by another task: `CAMERA_SOAK_TEST` (cam1, 4 captures, 2500 ms apart) runs on its own task and holds `capture_lock()` for the whole run. Four `CAMERA_CAPTURE` requests during it (+1.2, +3.9, +6.5, +9.2 s): **4 of 4 `BUSY "A capture is already running"`**; `probesDeferred` +6 while the soak held the cameras, so maintenance defers to a bench holder exactly as to a capture; the first request after the soak (+18.3 s) was accepted (CAP_000598, 1502 ms, `probeWaitMs` 0). The one real BUSY is intact.

**Node discovery continues.** 90 s at idle: `probesRun` 356 → 387 (four
probes per 10 s sweep), `cam1 ready`, `cam2-4 offline` throughout; over the
session `probesRun` climbed on every check while `probesDeferred` climbed
only during captures (0 → 97 → 97 at rest).

**Connected regression.** After the backlog drained (uploaded 62 → 136 → 169 at rest, the rescan refilling the RAM list in batches): 5 idle captures 1395 / 1500 / 2649 ms (min / median / max; the 2649 ms one had 0 chunk retries and `sdWait` 0 - not explained by this telemetry), `sdWait` 0; 5 back-to-back with uploads in flight 1487 / 1519 / 1538 ms, `sdWait` ≤ 17 ms, `uploadActive` at 3 of 5 shutters; one `C6_RESET_BENCH` pass with captures in `C6_BOOTING` (x2), `WIFI_CONNECTING` and `IP_READY` (x2), 1336 / 1385 / 1881 ms, `IP_READY` back ~12 s after the pulse (COM10 witnessed the C6 ROM boot), the queue resumed unaided. 15 of 15: CRC matched, one backend row each, same Roll, card `C1.JPG` pulled for all 15 - JPEG decodes 1600x1200, SD == object == `assets.sha256`; duplicate rows in `captures` 0; 0 BUSY. Resources over 2138 s of `boot-441` and ~190 captures: heap 23,055-23,076 KB flat, internal free 57-77 KB, internal minimum 20 KB (Gate F saw 26 KB over a shorter run with an emptier queue list), largest DMA block 15 KB, task stacks constant (capture 5792, cam1 5312, upqueue 2368, c6link 1972, kdp 3664 B). No deadlock, no watchdog, session unbroken.

**Camera UART.** No `FIFO OVERRUN`, no offset-8192 failure, no `TIMEOUT cmd
0x11` seen. Chunk retries: 6 in 99 (first image), 1 in 100, 1 in 60, all
recovered by the link's retry with a matching CRC. Not reproduced, not fixed.

**Observed beside the question, not acted on.** (1) Under nine minutes of
near-continuous shutter (a request every ~3 s) the upload queue completed
nothing - every step yielded to the next capture - and drained once the
shutter rested; the RAM list (`UPLOAD_QUEUE_MAX` 32) also filled at ~160
captures, the rest waiting on the card for the rescan. Photography winning is
the design; a queue that cannot finish one chain in the gaps is a Gate F
follow-up. (2) One `CAMERA_OFFLINE "No camera answered"` in 260 requests
(`48f362e`, #22) with CAM1 ready before and after - a node that missed one
command, recorded for the camera-link watch.

**Verdict.** Every pass criterion of the brief held: 200 idle requests with 0 false BUSY (100 on each image); 32 requests that met a probe on the wire were all admitted and waited at most 279 ms; a genuine second capture is still refused, 4 of 4; no same-UART overlap by construction (the channel mutex is untouched and the scheduler adds one-transaction-per-channel above it); discovery continued (four probes per sweep, CAM1 ready, CAM2-4 offline); CAM1 and SD healthy throughout; 15 of 15 regression captures byte-identical end to end; no new leak or deadlock. **SHUTTER AVAILABILITY GO.** Scope: the one-camera body. The same scheduler object holds CAM1-CAM4; the four-camera transfer itself, synchronisation and skew are unmeasured and not claimed.

### Gate F - photography wins, measured on one camera, 2026-08-30

**Scope, stated first.** One camera node on the wire (CAM1, OV3660,
1600x1200); channels 2-4 empty. Everything below is therefore *Gate F
validated for the currently connected single-camera path*. The four-camera
transfer that the RX-priority hazard in `C6_BRINGUP.md` §8 is about was not
exercised. The radio-off baseline (C6 held in reset) was not measured: this
session does not touch the C6, and `C6_RESET_BENCH` gives seconds, not a state.
Current draw: not measured, no meter in the loop.

**The criterion.** `FIRMWARE_ROADMAP.md`, Gate F: *capture timing and CRC
error rates measured with the radio idle, associated, and uploading, and
unchanged within noise - or upload is restricted to idle/charging.* There is
no absolute latency budget in the repository and none was invented. Hard
correctness (every accepted capture complete, CRC-matched, unique, on the card,
in the queue once, one backend row, bytes identical end to end; no capture
lost or corrupted by upload, backlog, outage, recovery or card contention) is
separated below from measured performance.

**Images, in order.** Every image a clean `git archive` of the commit with
the working tree's `dependencies.lock` overlaid, `sdkconfig.defaults;
sdkconfig.radio`, `KINO_ROLL_API_BASE=https://kino.acronym.sk` (overridden to
the LAN API from config), `KINO_C6_RESET_BENCH=1`, two passes identical, P4
only, C6 image unchanged since 08-29. Backend: the repository's own API,
worker, Postgres and MinIO on the LAN, roll `RRG8AZ`.

| Commit | What it carried | Boot | Result that moved the work |
|---|---|---|---|
| `549826b` | Gate F telemetry in `capture_report_t` and the `CAMERA_CAPTURE` `bench` object | boot-433 | 14 of 20 idle `CAMERA_CAPTURE` requests refused `BUSY` - the node sweep held `capture_lock` ~9 s in every ~19 s |
| `7085bb1` | 300 ms probe for an absent channel (`OFFLINE_PROBE_MS`) | boot-434 | 1 of 20 refused at idle; baseline, contention, offline, drain measured; a good photograph parked `FAILED` (CAP_000231) |
| `8c7a0ff` | a card refusal is a yield, not an attempt (`RQ_DISP_YIELD`) - stat, hash, PUT | boot-435 | offline + drain rerun; another good photograph parked (CAP_000253), in the one step the fix had not covered |
| `c2df8a5` | the register step's META.JSON read yields too | boot-436 | offline, drain, contention, two recoveries, no job parked; the final numbers |

Final image `kino-p4.bin` 1,449,904 B, SHA-256
`f2414e81c3ce2eab6616bc91bcc1845da55cf0b9b549d0fe0eb7aa087a5b39fb`. Host
suites at that commit: 2,959 checks (roll-queue 1,138).

**The two defects, as found.** Both are the upload queue parking a photograph
that was intact on the card, and neither is the radio.

1. CAP_000231 (`a4a1507f…`, 96,838 B, CRC `b75b086b`), during the first drain:
   `FAILED`, attempts 20 against a budget of 12, "the asset is not on the
   card". `roll_http_file_size()` returned 0 both for "no such file" and for
   "could not take the card within 200 ms", and a burst of shutters made the
   second one true twelve times in a row; then the persist-busy path re-stepped
   the parked job past its budget. Fixed in `8c7a0ff`: `rq_classify_step()`
   turns a refused card into `RQ_DISP_YIELD`, no attempt, `CARD_WAIT_MS` wait;
   a settled job stays settled.
2. CAP_000253 (`b0e4b154…`, 81,275 B, CRC `7bc7c70e`), offline + drain on
   `8c7a0ff`: `FAILED` in RAM with `UPLOAD.JSON` still saying `QUEUED`,
   attempts 0, and no registration POST in the API log (19 of 20). The register
   step read META.JSON through `read_card_file()`, whose NULL for a held card
   was booked as "META.JSON unreadable on the card" - an attempt - and the
   persist right after was refused by the same capture, so the 200 ms retry
   burned an attempt every 200 ms: twelve inside two shutters, the `FAILED`
   write refused as well. Fixed in `c2df8a5`, the same shape, one step over.
   Boot reconciliation on `c2df8a5` picked the record up as `QUEUED` and it
   uploaded: card SHA `56d5cba0…` == object == `assets.sha256`.

**Hard correctness, final image `c2df8a5` (41 requests, 36 accepted, 5
`BUSY`, 0 NACK / timeout / parse failure / no response).**

- 36 of 36 accepted captures complete on the card; per-frame CRC matched
  36/36; 36 unique UUIDs; `rollId` at the shutter == META.JSON == UPLOAD.JSON
  == backend row, every one.
- 36 of 36 have exactly one backend row and one original asset; duplicate
  UUID rows in the whole `captures` table (286 rows): 0. Card `C1.JPG` pulled
  and hashed for all 9 recovery captures and 7 sampled others: SOI/EOI
  present, PIL decodes 1600x1200, SHA-256 == MinIO object == `assets.sha256`
  on every pull. The same held for 6 sampled captures on `7085bb1`.
- Offline (API stopped, radio up): 9 captures queued once each, `failed`
  unchanged; on restore every one uploaded without a press. Drain: 8 shot
  while the backlog drained, all uploaded, `failed` unchanged (35 → 35).
- Recovery, twice (`C6_RESET_BENCH`, COM10 witness `rst:0x1 (POWERON)`):
  captures accepted in `C6_BOOTING` ("quiescing the host-side radio state",
  "ESP-Hosted transport init"), `WIFI_CONNECTING`, and `IP_READY`, 9 of 9
  CRC-matched; the queue resumed by itself (`uploadActive` true at the first
  `IP_READY` shot) and all 9 uploaded. Recovery took ≤16 s and ≤6 s from the
  pulse to `IP_READY`; no long recovery occurred, so §10 of the brief has no
  evidence to record. `largestDmaKB` read 31 while the reserve was freed for
  re-init and 15-16 otherwise.
- Session `boot-436` unchanged through all of it; no P4 reset, no watchdog.
- Not observed: `FIFO OVERRUN`, offset-8192, `TIMEOUT cmd 0x11`. 6 chunk
  retries in 112 accepted captures across the session, every one recovered by
  the link's retry with a matching CRC; 3 of the 6 came in an offline burst
  with no upload traffic. **NOT REPRODUCED**, not fixed.

**Measured performance (`totalMs` from the report; min / median / p95 / max
in ms; `sdWait` is shutter to holding the card).**

| Scenario, image | n acc / req | total | sdWait med / max | UART transfer med / max | card write med / max | chunk retries | upload active at shutter |
|---|---|---|---|---|---|---|---|
| idle baseline, `7085bb1` | 19 / 20 | 1297 / 1419 / 1648 / 1648 | 0 / 0 | 1007 / 1195 | ~45 / 56 | 0 | 0 |
| contention (back-to-back), `7085bb1` | 11 / 12 | 1380 / 1490 / 2557 / 2557 | 3 / 12 | - / 2079 | - | 1 | 4 |
| offline, `7085bb1` | 10 / 10 | 1391 / 1486 / 1563 / 1563 | 0 / 0 | - | - | 0 | - |
| drain, `7085bb1` | 10 / 10 | 1515 / 1636 / 3596 / 3596 | 12 / 55 | - / 3181 | - | 2 | 8 |
| offline, `8c7a0ff` | 10 / 10 | 1298 / 1334 / 1913 / 1913 | 0 / 24 | 887 / 944 | 47 / 56 | 0 | 9 |
| drain, `8c7a0ff` | 10 / 10 | 1294 / 1316 / 1355 / 1355 | 20 / 50 | 872 / 876 | 51 / 59 | 0 | 9 |
| offline, `c2df8a5` | 9 / 10 | 1338 / 1470 / 2410 / 2410 | 11 / 23 | 981 / 1991 | 40 / 63 | 3 | 8 |
| drain, `c2df8a5` | 8 / 10 | 1406 / 1493 / 1506 / 1506 | 3 / 15 | 1000 / 1072 | 57 / 64 | 0 | 8 |
| contention, `c2df8a5` | 10 / 10 | 1341 / 1403 / 1495 / 1495 | 6 / 13 | 977 / 1017 | 46 / 59 | 0 | 9 |
| recovery x2, `c2df8a5` | 9 / 11 | 1358 / 1483 / 1720 / 1720 | 13 / 20 | 991 / 1025 | 60 / 63 | 0 | 4 |

The capture's time is the UART transfer of one ~85 KB JPEG at 921600 baud
(~0.9-1.0 s) plus ~0.3 s of probe, thumbnail and commit. Uploading in
parallel moves the median by tens of milliseconds and the card wait by at
most 55 ms; the outliers (2.4-3.6 s) are chunk retries on the camera UART,
each with a matching CRC, present with and without upload traffic. Unchanged
within noise.

**Resources, `boot-436`, 54 s → 767 s of uptime.** Heap 26,971 → 23,076 KB
(the one-time gallery allocation seen on every boot, then flat); internal
free 63 → 78 KB, internal minimum 26 KB (during the drain, with the two 16 KiB
frame buffers of `kdp_server` already in PSRAM); largest internal DMA block
15-16 KB, constant; task stack low-water marks constant after the first
captures (capture 5808, cam1 worker 5312, upqueue 2440, c6link 1980,
kdp_server 3728 B). Storage lock over the session: 26 yields requested, 344
acquire timeouts - all on the upload side, by design (200 ms budget), and the
reason the yield had to stop costing attempts. SD mounted throughout.

**Refusals.** 21 of 133 `CAMERA_CAPTURE` requests in the session were
`BUSY` "A capture is already running"; 14 of them on `549826b` before the
sweep fix, 5 of 41 on the final image, none correlated with upload or radio
state (the baseline at idle had one too). The cause is the node sweep holding
`capture_lock` for its HELLO round (`main.c`), now ~1 s in every ~19 s on a
one-camera body. A press landing in that window is refused in microseconds
with a reason; it is not lost to the radio, but it is a press refused, and it
was recorded here as an open defect outside Gate F's question - closed the
same day, "Shutter availability" above.

**Operator retry.** `UPLOAD_QUEUE_RETRY` revives the parked jobs held in RAM
(`PARKED_IN_RAM_MAX` 4) and the rescan brings the next four back as parked, so
CAP_000231 took five presses; 20 jobs revived over those presses and all 20
uploaded - photographs parked in earlier sessions by the same defect. The
`failed` figure read 35 after the first press although four had uploaded,
then caught up (31, 27, 23, 18, 15). 15 stay parked, not examined.

**Verdict.** Hard correctness held on every capture of the final image, and
capture timing with the radio idle, associated, uploading, draining a backlog
and recovering from a C6 reset is unchanged within noise. **GATE F GO - for
the connected single-camera path.** The four-camera transfer under upload,
the radio-off baseline and current draw remain unmeasured, and the sweep
refusal above stays open. `LOCAL ROLL E2E GO` was not reopened: no regression
was observed.

### The radio recovers from a C6 reset without a P4 reboot - ROLL-C test 3 PASS, 2026-08-30

Firmware 0.4.6 (`6bfcacd`), bench image `kino-p4.bin` 1,448,800 B, SHA-256
`8c9016f0d64feefba753cf62abd5cb73c917d97b33285ebc59cc63e653b711f8`, two
clean `git archive` passes identical, `sdkconfig.radio` +
`KINO_ROLL_API_BASE=https://kino.acronym.sk` + `KINO_C6_RESET_BENCH=1`, the
working tree's `dependencies.lock` overlaid as on every image this session.
P4 flashed only; the C6 image is the one from 08-29. Host suites 2,634 checks
(radio-recovery 113 new, roll-queue 813).

**Root cause, as found.** Three host-side facts, each measured on its own
image before the next one was written:

1. The host stack held the state of the previous coprocessor and nothing
   re-established it (0.4.5). With the first 0.4.6 image, tearing it down was
   itself the problem: the remote Wi-Fi deinit RPC went into the dead slave,
   ESP-Hosted's SDIO write thread spun on it, and `eh_host_bus_deinit()`
   waited to join that thread - one attempt hung in teardown, one ended in a
   watchdog panic. Quiesce first, send nothing, then deinit: safe.
2. Re-enumerating the card in place (the component's own
   `eh_host_bus_connect_to_slave()`) brought `rx_ready` back on every attempt
   and never `tx_ready`: the read task opens the slave's data path once, at
   task start, and after re-opening it by hand every frame from the rebooted
   slave read as ~979 KB - the component's RX/TX byte counters are static to
   its bus file and reset only in its own deinit/init, while the slave
   restarts at zero. So the transport has to come down and up.
3. The re-init then asserted 14 s in, every time: "SDIO SW_AGGR advertised
   15872 B buffers, host cannot allocate; failing init (no silent degrade)".
   IDF 5.5.1 registers the P4's PSRAM heap without `MALLOC_CAP_DMA`, so every
   ESP-Hosted buffer is internal RAM; `GET_RUNTIME_STATS` (new fields) showed
   53 KiB internal free with a 7 KiB largest DMA block ten seconds after
   boot. `kdp_server`'s two 16 KiB frame buffers, static in internal RAM for
   no reason, moved to PSRAM; and a recovery reserve of two 16 KiB internal
   DMA blocks is taken right after bring-up (`2/2 held; largest free
   31744 B` at boot) and freed the moment before `esp_hosted_init()`. After
   that the transport, the version gate and the remote Wi-Fi all came back -
   and lwip asserted `netif_add: netif already added`, because teardown had
   told the netif "disconnected" but not "stopped". Both actions now.

**Recovery, as it runs** (`radio_recovery.c`, driven by `net_hosted.c`):
detect → quiesce → `esp_hosted_deinit` → C6 pulse → reserve freed,
`esp_hosted_init` + `connect_to_slave` → rx_ready → rx && tx → version RPC →
stale Wi-Fi deinit over the live transport, init/STA/start → stored
credentials → DHCP → `recoveries` +1, `upload_queue_network_restored()`.
Bounded waits, 2 s doubling backoff to 60 s, parked after 6 with the reason
in `NETWORK_STATUS`, generation-guarded observations, no reboot in the action
set (host test L/M enumerates it).

**Physical test A (no upload), `boot-432`.** T0 `C6_RESET_BENCH` 15:13:00.46;
T1 C6 ROM banner on COM10 15:13:01.65; T2 link lost 15:13:02.81; `ESP-Hosted
transport init` +4.2 s; `WIFI_CONNECTING` +6.1 s; `IP_WAIT` +8.0 s; T7
`IP_READY` 15:13:10.27 - **9.8 s, automatic, P4 session unchanged** (uptime
63 → 76 s), SD mounted, CAM1 `ready`, `recoveries 1`. The next cycle on the
raw console, the device's own clock: `recovered without a reboot in 7270 ms:
release +530 rx +2820 tx +2820 version +2825 assoc +5270`.

**Physical test B (three cycles), `boot-432` throughout, `recoveries` 3 → 5:**

| Cycle | T0 | C6 ROM | link lost | IP_READY | latency | heap total / internal / largest DMA |
|---|---|---|---|---|---|---|
| B1 | 15:15:07.85 | 15:15:09.03 | 15:15:10.42 | 15:15:24.41 | 16.6 s | 26,984 KB / 69 KB / 16 KB |
| B2 | 15:15:43.10 | 15:15:44.27 | 15:15:46.05 | 15:17:46.03 | 122.9 s | 26,984 / 69 / 16 |
| B3 | 15:18:04.58 | 15:18:05.73 | 15:18:06.89 | 15:18:26.38 | 21.8 s | 26,984 / 69 / 16 |

No reboot, no operator action, no credential re-entry, SD mounted and CAM1
`ready` after each; `sdErrors 0`; `internalMinFreeKB 44` constant; heap flat
to the kilobyte across five recoveries - no leak. B2's 122.9 s was spent in
`esp_hosted_deinit()` itself (0.1 s, 6.7 s and 108 s on different cycles):
the component's feature auto-deinit RPCs timing out against the slave that is
gone, 5 s each. Bounded; the largest share of a slow recovery; not ours.

**ROLL-C test 3.** `CAP_000192`, uuid `3fa8867d-2952-4493-9ad0-91300152e045`,
Roll `roll__Mg6PTKzfodtJ7zxCjBoNA` (RRG8AZ), META `rollId` the same, 76,135 B,
SD SHA-256 `0DB6F41317A7D683D85F659976E7081185D56D5A71CD9309993C151845F6BE71`,
backend rows 0. API stopped; record `RETRY_WAIT` attempts 2,
`ESP_ERR_HTTP_CONNECT`.

| | time (local) | |
|---|---|---|
| T0 pending confirmed | 15:19:41.60 | P4 `boot-432`, uptime 471 s |
| T1 `C6_RESET_BENCH` | 15:19:48.49 | |
| T2 C6 ROM boot (COM10) | 15:19:49.64 | `rst:0x1 (POWERON)`, `kino-c6`, `EH-3.0.6` |
| link lost | 15:19:51.01 | `C6_BOOTING / C6_LINK_LOST`, recovery quiescing |
| T3/T4 SDIO rx / handshake | +2.8 s after loss (device clock, previous cycle) | `ESP-Hosted transport init` reported 15:19:58.89 |
| T5 associated | ≈15:20:02 | `WIFI_CONNECTING` 15:20:00.78 |
| T6 `IP_READY` | 15:20:04.52 | 16.0 s after the reset; API still down; record `RETRY_WAIT` attempts 4, same UUID |
| T7 API listening | 15:20:45.22 | |
| T8 automatic retry | 15:20:57.48 | 12.3 s after the API returned; `pending 1 → uploading 1` |
| T9 `POST …/captures` | 15:20:57.48 | 201, 104 ms |
| T10 thumb complete | 15:20:57.96 | init 200, PUT 200 (63 ms), complete 200 |
| T11 original complete | 15:20:58.52 | init 200, PUT 200 (221 ms), complete 200 |
| T12 `POST …/complete` | 15:20:58.62 | 200; record `COMPLETE`, `captureId cap_fqyo5rZX…` |

P4 session at T0 and T12: `boot-432` (uptime 471 → 548 s). Postgres: exactly
one row, `cap_fqyo5rZXewHm_R-l2c1jwA`, roll `roll__Mg6PTK…`/RRG8AZ. Assets:
thumb 7,653 B, original-frame 76,135 B, metadata, kino-still, all `ready`.
MinIO: `derived/thumb.jpg` 13:20:57Z, `original/cam-01.jpg` 13:20:58Z. SD =
object = `assets.sha256` = `0DB6F413…F6BE71`. No duplicate row, no
relabelling, no lost job; no request reached the API while it was down. Smoke
capture `CAP_000193`, 79,064 B, 1,310 ms, META valid, CAM1 `ready`, SD
mounted - and it uploaded too.

**Verdict: ROLL-C test 3 PASS.** ROLL-A, ROLL-B, ROLL-C1, C2, C3 all PASS:
**LOCAL ROLL E2E GO.** That is the local Roll durability gate and nothing
else: C6-E production HTTPS stays deferred on server-side routing. Gate F
followed the same day (section above).

**Kept out of scope, documented:** `CAMERA_CAPTURE` answering `BUSY` shortly
after boot and after idle; ≥4 KiB device→host KDP frames and the `GET_LOGS`
reply timing out; `serverReachable` not a probe; the `ui … STALLED` log line
every second; the camera UART offset-8192 defect; backend `captures.status`
never leaving `processing`; the component's 5 s-per-RPC deinit variance;
three C6 ROM boots per recovery (bench pulse, RESET_C6, the component's own
reset in `connect_to_slave`) - harmless, and the last two are the same
redundancy first boot has.

### ROLL-C test 3: the C6 resets under a pending upload, and the link does not come back, 2026-08-30

Firmware 0.4.5 (`430045d`) adds the actuator this test needed: `C6_RESET_BENCH`
(`0x4d`, bench-only, compiled with `-DKINO_C6_RESET_BENCH=1`) pulses the C6
enable line once with bring-up's own 20 ms timing and reports the link down.
Image `kino-p4.bin` 1,440,768 B, SHA-256 `38865c7a…f55003`, two clean passes
identical; 13 host checks on the decision (`bench_c6.c`); the same image with
the flag unset answers `UNSUPPORTED_COMMAND` and moves no pin.

**The pulse resets the C6 and nothing else - proven twice.** Dry run and test,
both with the C6's own UART console (CP2102, COM10, read only) recording: a
fresh ROM banner (`rst:0x1 (POWERON)`, `kino-c6`, `EH-3.0.6`) 1.15-1.2 s after
the command each time, while `HELLO` kept answering `boot-416` / `boot-417`
with continuous uptime, the card stayed mounted, CAM1 stayed `ready`, and the
queue file stayed readable. `NETWORK_STATUS` went to `C6_BOOTING /
C6_LINK_LOST "bench: C6 reset pulse"` within a second.

**The link does not return.** Not in 90 s, not in 3 min 7 s (dry run), not
with the API back. `net_hosted.c`'s supervisor reports a lost link and has no
re-establishment path (its own comment says so: "re-pulsing GPIO54 and
re-enumerating the bus … needs a bench and an issue of its own"). After a C6
reset the radio is gone until the P4 reboots. The result of this test is a
statement about the product, not about the bench.

**The test itself.** `CAP_000190`, uuid `ddc1c63b-2fef-4d1a-82fd-15973bc92195`,
META `rollId roll__Mg6PTKzfodtJ7zxCjBoNA`, 76,393 B, SHA-256
`BAD694C7…16DB52`, 0 rows on the backend. API stopped; record `RETRY_WAIT`
attempts 2, `ESP_ERR_HTTP_CONNECT` (T0 13:26:05). `C6_RESET_BENCH` 13:26:11.20
(T1); C6 ROM boot 13:26:12.43 (T2, console); link lost reported by 13:26:17
(NETWORK_STATUS); P4 `boot-417` before, during and after (uptime 164 -> 167 ->
268 -> 313 s). T3 never came. API restored 13:28:24 with the link down: the
job stayed `RETRY_WAIT`, attempts 3 - the worker gates on `IP_READY` and did
not burn the budget - and no request reached the API. P4 `REBOOT` 13:30:01
(the only recovery): `boot-418`, `IP_READY`, upload landed 13:30:25.68 -
13:30:27.92 (201, thumb, original 1108 ms PUT, complete). Same UUID, one row
on `RRG8AZ`, four assets `ready`, card = object = `assets.sha256`
`BAD694C7…`. Smoke capture `CAP_000191` 1,887 ms, META valid, CAM1 `ready`.

**Verdict: ROLL-C test 3 FAIL** (criteria 5 and 7 - link returned, automatic
resume - are false; 1-4, 6, 8-14 hold). `LOCAL ROLL E2E` stays **NO-GO**. The
job that closes it is the supervisor's: on `C6_LINK_LOST`, re-run bring-up
(deinit ESP-Hosted, pulse, re-enumerate, version gate, Wi-Fi re-init from
stored credentials) without touching the P4 - its own issue, not this one.

**One older mystery closed.** The "dropped" `CAMERA_CAPTURE` replies of the
morning were never lost: with raw replies kept, the first attempt of this test
answered `NACK BUSY "A capture is already running"` 43 s after boot. A retry
5 s later captured. Not fixed here; it is a real answer from the camera, and
it is now on record.

### The first photographs reach a Roll - ROLL-A/B/C on the LAN backend, 2026-08-30

Same bench as the section below: D4 `KD4-D121BC` on BRCD at `10.20.80.181`,
the repository's Fastify API on the dev PC at `10.20.99.57:3000` over the dev
compose (Postgres, Redis, MinIO) with `@kino/worker` consuming, `network.apiBase`
stored on the camera. Nothing public was touched; the C6 was not flashed; the
camera UART was not changed. Roll `RRG8AZ` (`roll__Mg6PTK...`) from 08-29.

**What the brief assumed, and what was true.** The brief opened on "the worker
never becomes eligible: `can_upload` false while `IP_READY`". The board was
running the no-radio 0.4.1 image (`C6_NOT_ROUTED`, "no P4-C6 transport in this
build"), so `false` was the right answer. `net_link_can_upload()` is
`state == NET_IP_READY`, the same predicate `NETWORK_STATUS` reports; it was
not changed. A stale comment was, and a truth table over every state and
every `IP_READY` reason is now a host test (`test_upload_eligibility_truth_table`).

**The card, before anything was touched.** Backed up over KDP - `MEDIA_READ`
was taught to return `UPLOAD.JSON` for exactly this (`f85506d`): 102 captures,
102 META.JSON, 34 UPLOAD.JSON; the 34 records concatenated are 11,728 B,
SHA-256 `0DE6AD6E...320C7`. Every META had `rollId: null`. Every record named
`roll__Mg6PTK...` - 2 `QUEUED` at 0 attempts (one of them `CAP_000183`, kept
as evidence, META untouched), 32 `RETRY_WAIT` at 5 attempts. Postgres held no
row for any of the 102 UUIDs. Classification: 34 x "wrong or stale Roll
context" (the record's Roll came from whatever Roll was current at a later
boot, not from the photograph), 68 with no record (local photographs, never
queued), 0 already uploaded, 0 partial, 0 corrupt. The "queue depth 32" the
brief worried about was the RAM list cap, not a card limit; `UPLOAD.JSON` is
written before the list insert, so the cap fails safe.

**Defect 1 - a photograph did not know its Roll** (`9137d83`). `meta.c` wrote a
literal `null`; nothing told the queue a capture had finished (only
`UPLOAD_ENQUEUE`, using the current Roll); boot reconciliation stamped the
current Roll on every committed capture without a record. Now the backend
`rollId` is snapshotted into `capture_report_t` at the shutter, META writes it,
a capture-done listener enqueues with it, and reconciliation compares record
against META: a disagreement or a META with no Roll **retires** the record
(parked `FAILED`, `last_error "no Roll provenance: capture none, record
roll__Mg6PTK..."`). After the flash the 34 stale records were parked exactly
that way - `pending 0, failed 34, halted false` - and no old capture was
relabelled into `RRG8AZ`. The public slug is not stored in META; the schema's
`rollId` is (`packages/schemas/src/media.ts`).

**ROLL-B: PASS.** `CAP_000184`, uuid `3070ed45...`, META `rollId
roll__Mg6PTKzfodtJ7zxCjBoNA`, 72,108 B, thumbnail 275 ms, total 1,734 ms.

| Step (API log, `remoteAddress 10.20.80.181`) | Result |
|---|---|
| `POST /api/device/rolls/roll__.../captures` | **201**, 138 ms, 09:54:01.172 UTC |
| thumb `assets/init` -> `PUT parts/1` -> `uploads/.../complete` | 200 / 200 (45 ms) / 200 at 01.638 |
| original `assets/init` -> `PUT parts/1` -> `complete` | 200 / 200 (203 ms) / 200 at 02.198 |
| `POST /captures/cap_pWPKmz.../complete` | **200** at 02.301; whole chain 1.13 s |
| MinIO | `derived/thumb.jpg` written 09:54:01, `original/cam-01.jpg` 09:54:02 - thumb first, twice over |
| Worker | `extract-metadata` done +128 ms, `generate-gallery-still` done +280 ms after complete; both in BullMQ `completed`, no `failedReason` |
| Postgres | **one** `captures` row for the UUID, on `RRG8AZ`, `frame_count 1`; four `assets` rows `ready` |
| Original bytes | card `C1.JPG` SHA-256 `66493736334091bfb801efd1ede524acbbd8a7d60987168c5b82e8eb13d4353b` = MinIO object = `assets.sha256`; 72,108 B; CRC32 `64bb3d9a` on all three |
| Thumb bytes | card `THUMB.JPG` = `derived/thumb.jpg`, SHA-256 `ece80f4d...`, 7,982 B |

`captures.status` stays `processing`: nothing in `apps/worker` writes `ready`,
so that is the terminal state the current backend assigns. Noted, not a
firmware matter.

**ROLL-C.**

| Test | Result |
|---|---|
| 1 - network loss (API stopped) | `CAP_000185` captured offline with the right `rollId`; record `RETRY_WAIT`, attempts 5 in 80 s, `lastError "... open ESP_ERR_HTTP_CONNECT"`, `halted false`. API back 12:12:32; the device's next retry landed 12:12:46 (13.5 s), chain 1.23 s, **same UUID**, one row, original byte-identical (`D7F3095D...`, 67,557 B). **PASS** |
| 2 - P4 reboot with a pending upload, on `9137d83` | `CAP_000186` offline, record `RETRY_WAIT` attempts 3 `nextAttemptMs 1620904`; `REBOOT`; boot-413 resumed it (`pending 1`). API back 12:20:49. **The job did not move.** It fired at 12:45:47.67 - boot-413 uptime 1,620.9 s, the previous boot's deadline to the second - 25 min after the API returned. Upload then correct (same UUID, byte-identical `63077E25...`). **FAIL, defect 2 below** |
| 2 - repeated on `ec22ea3` (0.4.4) | `CAP_000187` offline, `REBOOT`, boot-415: 25 s after boot the resumed job had made 4 attempts on the new clock. API listening 12:50:29.65; retry landed 12:50:35.56 (5.9 s); chain 1.29 s; same UUID `e0f2b8d3...`, one row, 111,095 B byte-identical (`38D1C904...`). **PASS** |
| 3 - C6-only reset | **NOT RUN.** No KDP command resets only the C6, and this bench has no actuator on `GPIO54`/`CHIP_PU`. The supervisor's own `c6_resets` path (`net_link.c`) is untested on hardware. |

**Defect 2 - a resumed job waited on the previous boot's clock** (`ec22ea3`).
`next_attempt_ms` is a deadline on the boot's monotonic clock and the record
keeps it across the reset. `rq_job_boot_resume()` voids it on the RESUME path
of `upload_store_inspect()`; attempts are kept; a host test replays the bench
sequence (roll-queue suite 799 -> 806). Also seen on boot-415: the first four
retries after boot were refused by the clock-trust gate ("no trustworthy clock
yet; TLS not attempted") before SNTP adopted - correct, but they consume
attempts from the same budget of 12.

**Upload against capture.** `CAP_000188` committed, then `CAP_000189` was
taken 4.1 s later, while the first was due to upload. The API log has both
documents registered at 12:55:23.74 and 23.99 - about 2.3 s after the second
capture committed - then both chains complete by 12:55:26.29. The upload's
first attempt met the shutter holding the card (`lastError "card busy"`),
waited (`CARD_WAIT_MS` 200 ms, then the worker's 1 s idle tick) and ran after
the second capture had committed. The second capture took 1,308 ms total
against 2,826 ms for the first: the shutter is not slowed by a pending upload,
and the upload yields to it.

**Health on 0.4.4, boot-415, after all of it:** `transportErrors 0`,
`reconnects 0`, `sdErrors 0`, heap 27.0 MB / PSRAM 26.9 MB free, min-free
stack `upqueue` 2,504 B (8 KB task), `kdp_server` 6,092 B (12 KB), `c6link`
2,112 B, `cap1` 7,708 B. `droppedLogEvents` 119 with a host draining - the
ring is filled by a once-a-second `ui ... STALLED` line and the absent C2-C4
nodes' `TIMEOUT cmd 0x01` every 3 s, so upload step lines roll out within a
minute. Passphrase, `kdt_` token, `Authorization`, `deviceToken` searched on
`GET_LOGS`, `GET_CONFIG`, `ROLL_STATUS`, `NETWORK_LIST`: **0** (NETWORK_LIST
shows `"password": "••••"`).

**Bench transport observations, not fixed here.** Device-to-host KDP frames of
4 KiB timed out three times out of three (MEDIA_READ `length 4096`); 1, 2 and
3 KiB pages passed every time; the `GET_LOGS` reply (up to 16 KB) never
arrived in this session while its streamed `LOG` events did; the bench decoder
reported `resyncs 3, discardedBytes 534` on one command. Three of about a dozen
`CAMERA_CAPTURE` requests returned a reply the bench parser dropped and
produced no capture; the raw text was not kept, so the cause is unknown - the
next bench must log raw replies. `ROLL_STATUS.serverReachable` read `true`
while the API was stopped; it is not a probe result.

**Builds.** `9137d83` -> image `5744eb32...`; `ec22ea3` (0.4.4) -> `kino-p4.bin`
1,440,144 B, SHA-256
`38b52bee09ece6fc9b897919e5a88ebb842d3e7850f365953ab02f4797ed67a6`, two clean
`git archive` passes byte-identical, `KINO_ROLL_API_BASE=https://kino.acronym.sk`
compiled in and overridden on the camera by the stored `network.apiBase`.
Host suites 2,501 checks (pure 469, roll-queue 806, net-link 127, net-report
98, qr 300, pins 348, meta 125, store 100, hwv 53, kdp_core 75).

**Still deferred, unchanged by this:** C6-E production HTTPS (server-side
routing), Gate F coexistence measurements, ROLL-C test 3.

### The camera reaches a real KINO backend and registers - LAN only, 2026-08-29

Not the production host: the repository's own Fastify API (`@kino/api`,
`tsx src/dev.ts`) running on this development PC over the dev compose
(Postgres 16, Redis 7, MinIO, `kino-dev-*`), migrations current via
`src/migrate.ts`. Nothing public was touched: no DNS, no openresty, no Caddy,
no port forwarding. The C6 was not flashed.

**Topology.** D4 on BRCD, `10.20.80.181`. PC on Ethernet `10.20.99.57/24`,
gateway `10.20.99.1` - **not the BRCD subnet**, and it did not need to be: the
site router forwards between them (PC -> D4 ping 31 ms, one hop). Fastify
listens on `0.0.0.0:3000` by default; an existing inbound Allow rule for TCP
3000 already covered it (no rule created). Loopback `/api/healthz` 200 in
86 ms, LAN IP 200 in 24 ms, body `{"ok":true,"db":true,"redis":true,"storage":true}`.

**Pointing the camera at it** (`e030feb`, D18): a stored `network.apiBase`
read at request time, validated by the host-tested `pure_api_base_ok()`
(http/https, host, optional port, no path, never credentials), replacing the
compiled production default only when set. `SET_CONFIG` -> `SAVE_CONFIG` ->
`GET_CONFIG` shows `http://10.20.99.57:3000`; it survived a reflash of the app
partition. This stored value is the only route an `http://` base can take
into the client; the compiled default stays https and `C6_TLS` cannot be earned
over http.

**Two firmware defects surfaced by the first real reply, both measured:**

- `roll_http_perform()` never read a body. It used `esp_http_client_perform()`
  with no event handler, which reads and discards the response, then
  `read_response()` on nothing. The probe's 200 carried no body; the
  registration 200 carrying `{deviceId, deviceToken}` was refused as "the
  register reply had no credential" while Postgres already held the device
  row. Now open / write / fetch_headers / read, as the upload path always did
  (`90b8d74`). After: probe 200 in 33 ms **with** the health body.
- `kdp_server` stack: 580 bytes free after one `ROLL_CREATE` on 8 KB - two
  nested 1 KB response buffers under cJSON. 12 KB now; 4.7-6.0 KB free
  measured after the same call.

**LOCAL_API_HTTP: PASS.** Physical D4 -> Fastify `GET /api/healthz` -> 200,
35 ms; the API's own request log shows `remoteAddress 10.20.80.181`.

**LOCAL_DEVICE_REGISTER: PASS**, through the production codepath and nothing
else - `ROLL_CREATE` from the camera:

| Step | Result |
|---|---|
| `POST /api/studio/devices/register` (unauthenticated) | **200 in 53 ms**, `{deviceId, deviceToken}` parsed, credential stored in `kino_rollsec` |
| `POST /api/device/rolls` (bearer) | **201 in 174 ms** |
| Reply to KDP | `rollId roll__Mg6PTK...`, `slug RRG8AZ`, `role host`, `active true`, `tokenStatus ok` - no token value anywhere in it |
| `ROLL_DEVICE_REGISTER` | auto-marked "server issued a device credential" |
| Second `ROLL_CREATE` | `INVALID_STATE "Already on roll RRG8AZ"` - the stored credential short-circuits `ensure_registered()`; no second POST |
| Postgres `devices` | **one** row for `KD4-D121BC` (`dev_-4qo...`, KINO D4, v1) after every attempt this session |
| Postgres `rolls` | one, `RRG8AZ` "bench-local", `live`, `created_by` that device |

On the backend's own idempotency: the local `DEVICE_REGISTRATION_MODE` is
`rotate` (the dev default; production is forced to `first-write-wins`), so a
same-serial re-register from the PC returned 200 with a rotated token rather
than the 409 the route documents for production. One row either way.

**Health across the phase:** boot-382 held through every request (no reboot),
`transportErrors 0`, `reconnects 0`, `sdErrors 0`, `droppedLogEvents 0` with a
host draining, heap 27.0 MB. Passphrase and `kdt_` token searched on
`GET_LOGS` and `GET_CONFIG` after every step: **0**.

**C6-E (production HTTPS) is not redefined by this.** It stays deferred on
server-side routing: DNS, SNTP and a certificate-verified TLS session to
`kino.acronym.sk` are proven; the 2xx waits on the API being deployed there.
Media upload (ROLL-B) was not attempted.

### First radio - scan, association, DHCP, time, DNS, TLS - Gates C6-D and C6-E, 2026-08-29

Unit `KD4-D121BC`, coprocessor ESP-Hosted 3.0.6 (rewritten earlier today),
P4 radio images built from clean archives: `38b1c825...` (`0ac40d2`, scan),
`09e50840...` (`172966f`, API base `https://kino.acronym.sk`). Test AP `BRCD`,
credential supplied by the operator and never written anywhere but the
`NETWORK_SET` payload. No camera attached. CP2102 on COM10 witnessing the C6.

**Two panics on the way, both measured and fixed.** The first
`NETWORK_LIST { "scan": true }` rebooted the P4 (`resetReason: panic`) - twice,
because the first fix was to the wrong stack. The console mirrored on
USB-Serial-JTAG then said what it was: `Guru Meditation Error: Core 0 panic'ed
(Stack protection fault). Detected in task "sys_evt"`. The scan-done handler
runs on ESP-IDF's event task, 2304 bytes by default and never sized here, with
a 1.3 KB result array on it and an NVS write below that. Static buffer and
`CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE=4096` (`0ac40d2`); no panic since.

**Scan** (`C6_WIFI_SCAN`): 2450 ms, six networks, all 2.4 GHz WPA2. `BRCD`
at **-77 dBm, channel 11**, BSSID `78:8a:20:8d:32:cc`. Row auto-marked
"6 network(s) seen". The scan had no trigger on the KDP surface before
`2b8f058` added the optional `scan` field to `NETWORK_LIST` (D16).

**Association and DHCP** (`C6_WIFI_ASSOCIATE`, `C6_DHCP`), after saving the
credential and rebooting into auto-join:

| Uptime | State | Detail |
|---|---|---|
| +4.2 s | `C6_BOOTING` | transport coming up |
| +8.4 s | `WIFI_CONNECTING` | ssid `BRCD` |
| +12.6 s | **`IP_READY`** | `10.20.80.181`, channel 11 |

The C6's own radio log: `wifi:connected with BRCD, aid = 7, channel 11, BW20,
bssid = 78:8a:20:8d:32:cc`, `security: WPA2-PSK, rssi:-80`, auth -> assoc ->
run in ~40 ms. Reproduced on three further reboots. `NETWORK_STATUS` reports
`state connected`, `internet true`, `savedNetworks 1`. Gateway and DNS server
are not exposed by `NETWORK_STATUS`; recorded as not surfaced rather than
guessed. `rssi` reads null after association - the got-IP path's
`esp_wifi_sta_get_ap_info()` is not populating it; noted, not chased here.

**Wrong passphrase, one attempt:** `WIFI_CONNECTING` -> `WIFI_IDLE /
ASSOC_FAILED` (802.11 reasons 2, 205) -> **`AUTH_FAILED`** (802.11 reason 15,
four-way handshake timeout). Never `IP_READY`; KDP answered throughout. With
the wrong credential stored, and again after restoring the right one, both
passphrases were searched for on `GET_LOGS`, `GET_CONFIG` and `NETWORK_LIST`:
**0, 0, 0** each time. `NETWORK_LIST` shows `"password": "....."` (four
bullets) and `hasPassword: true`.

**Persistence and reconnect after a P4 reboot:** correct credential restored,
`REBOOT`, `IP_READY 10.20.80.181` at +12.5 s with no host involvement,
`clockSource network`. That is §21A.

**Time** (`C6_SNTP`): the clock policy adopted the network time on the first
association - `clockSource: network`, row marked "wall clock adopted from the
network". A defect surfaced beside it: `NETWORK_STATUS` kept
`reason: CLOCK_UNTRUSTED` after the adoption, and `roll_http_ready()` refuses
TLS on exactly that reason, so every HTTPS request would have been held for
the life of the boot on a clock that was fine. `on_sync()` now releases the
hold (`172966f`); measured after: `IP_READY / NONE / "clock trusted from the
network"`.

**DNS, TLS, HTTPS** (`NETWORK_STATUS { "probe": true }`, `36623b7`, D17 - one
unauthenticated `GET /api/healthz` through the Roll HTTP client, certificate
bundle attached, no way to skip verification in this build):

| Leg | Result |
|---|---|
| DNS `kino.acronym.sk` | **27 ms**, `inet` - `C6_DNS` marked "API host resolved" |
| TLS + HTTP round trip | **557 ms**, total 584 ms. An HTTP response came back, which the client only delivers after a completed, certificate-verified handshake against the public bundle |
| HTTP status | **404** - `GET /api/healthz -> 404` |

The 404 is the server's, not the camera's: from a PC, every path on
`kino.acronym.sk` answers 404 with `server: openresty`, which is not the
Caddy/Fastify stack `infra/` describes - the KINO API is not deployed at that
host today. `C6_TLS` stays **UNVALIDATED**: the rule wants a 2xx over https,
and bending it to fit a 404 would be marking the row from the wrong evidence.
It will earn itself on the first 2xx once the API is up.

| Gate | Verdict |
|---|---|
| C6-D | **PASS** - scan, association, DHCP, wrong-password refusal, reboot persistence |
| C6-E | **FAIL (server side)** - SNTP, DNS and a verified TLS session pass; the harmless 2xx cannot happen until the API is deployed at the configured host |

Health across the phase: SD mounted first attempt on every boot, 0
`sdErrors`, heap 27.0 MB, PSRAM 27.0 MB, `droppedLogEvents` 58 with no host
draining, tightest stacks `upqueue` 1.3 KB and `kdp_server` 1.6 KB free.
`GET_CAPABILITIES.radioRouted` reads true; `network` and `roll` stay false by
design until Studio's fail-closed gate is revisited.

### The new coprocessor boots, the link comes up, the versions agree - Gate C6-C, 2026-08-29

**First normal boot** (strap removed, one recovery pulse from the P4, CP2102 on
COM10 witnessing): one `POWERON`, `boot:0xc (SPI_FAST_FLASH_BOOT)`, ESP-IDF
v5.5.1 second-stage bootloader, **our** partition table (`ota_0` 0x10000/1792K,
`ota_1` 0x1d0000/1792K, `nvs`/`otadata`/`phy_init` at the factory offsets),
app loaded from 0x10000, project **`kino-c6`** version 1, ESP-IDF v5.5.1,
**`ESP-Hosted Firmware version :: EH-3.0.6`**, `Transport used :: SDIO only`,
`SDIO_SLAVE: Using SDIO interface (TX_MODE=0)`, `SDIO datapath mode: SW_AGGR`,
`host reset handler task started`, `Returned from app_main()`. No panic, no
reset loop.

**P4 restored** to the canonical clean-source radio image (`24f8b11b...`,
`551e281`; reports 0.4.1 because that is the committed `VERSION`). Camera-first
baseline first: SD mounted, 1 attempt, no error; KDP up; no camera attached.

**C6-B, re-proven against the new slave** (boot-368, streamed klog):

```
 1.509s  own reset: GPIO54 low-asserted 12008us, released, settled 20005us
 3.391s  connect_to_slave rc=0 in 1846ms
 3.394s  SDIO after init: rx_ready=1 tx_ready=1
 3.402s  coprocessor id=13 target=esp32c6
 3.416s  link ready, C6 3.0.6 against host 3.0.6
         idf: eh_sdio: Card init success, TRANSPORT_RX_ACTIVE
         idf: eh_init_evt: RPC version negotiated: V2
         idf: eh_init_evt: esp-hosted fw versions: host=3.0.6 coprocessor=3.0.6 (match)
         idf: eh_init_evt: SDIO SW_AGGR negotiated (e2h=15872B h2e=15872B)
```

The C6's console, independently: `Slave init_config received from host`,
`Host capabilities: 44`, `RPC version negotiated: V2`, `Negotiation complete`.
`esp_hosted_get_cp_info()` now answers (`id=13 target=esp32c6`); with the 2.3.2
slave it returned empty fields.

**C6-C: PASS.** The version RPC answered 3.0.6; the firmware's gate and
esp_hosted's own check both accept it; the state machine advanced past the
gate for the first time: `radioState WIFI_IDLE`, `reason NO_CREDENTIALS`,
`detail "no network saved to join on its own"`, `transportErrors 0`.
Reproduced on boots 367 and 368.

| Row | Status | Evidence |
|---|---|---|
| `C6_SDIO_PINS` | VALIDATED | `rx_ready == 1`, again, on the new slave |
| `C6_LINK_HANDSHAKE` | VALIDATED | `rx_ready && tx_ready` |
| `C6_SLAVE_VERSION` | **VALIDATED** | auto-marked "C6 3.0.6 serves host 3.0.6" from the compatible RPC - the predicate's first true on hardware |

Nothing above the transport has run yet: no scan, no association. The scan
had no trigger anywhere on the KDP surface until `2b8f058`.

### The coprocessor is rewritten, 2026-08-29 - ESP-Hosted 2.3.2 -> 3.0.6

Every gate in front of the write was met before it, and the write is
reversible from a verified backup. Unit `KD4-D121BC`. Adapter: CP2102 on
**COM10** (`VID_10C4 PID_EA60`), TXD measured **3.25 V** idle before
connection, wired GND / pin 20 `C6_U0RXD` <- TXD / pin 22 `C6_U0TXD` -> RXD,
no adapter power to the board. esptool **v5.3.1**.

**Getting into the ROM loader.** The P4 ran the recovery image
(`33a2a9b6...`, `72ee96b`): one announced 500 ms GPIO54 pulse five seconds
after boot, then inert - no SDIO pin configured, ESP-Hosted never initialised.
The operator held JP1 pin 24 (`C6_IO9`) to pin 16 (GND); a P4 `REBOOT`
produced the pulse; the C6 ROM answered on COM10. The same pulse re-entered the
loader a second time later in the session when the stub lost sync, which is
the recovery path working as designed.

| Step | Result |
|---|---|
| Identification (`chip-id`, no reset, no write) | **ESP32-C6FH4 (QFN32), revision v0.2**, embedded 4 MB, 40 MHz crystal, BASE MAC `58:e6:c5:d3:17:fc` (the console's BT MAC `...:fe` is base+2) |
| `flash-id` | manufacturer `0x46`, device `0x4016`, **detected 4 MB** - agrees with the boot log and the chip features |
| Factory backup, read 1 | `read-flash 0 0x400000`, 376 s at 115200: **4 194 304 B**, SHA-256 `94fd8d9719e100634628b2af5a24ff55dfb54f6f2f0d1e321950d96c474e9181` |
| Factory backup, read 2 | Same command after a re-pulse: **identical hash**. (921600 desynced the CP2102 stream; nothing was written, the default rate was used) |
| Structure | bootloader magic `0xe9` at 0x0, app magic `0xe9` at 0x10000, table magic `0x50aa` at 0x8000 |
| Factory table, decoded from flash | `nvs` 0x9000/16K · `otadata` 0xd000/8K · `phy_init` 0xf000/4K · `ota_0` 0x10000/1536K · `ota_1` 0x190000/1536K · md5 entry. Only 0x0-0x12ffff is programmed; `ota_1` is erased |

The backup lives outside the repository as
`factory-c6-before-hosted-3.0.6.bin` (and `-read2.bin`), local bench evidence
only; the vendor image is not redistributed here.

**The write.** Offsets from the build's `flasher_args.json`, nothing invented:

```
esptool --port COM10 --chip esp32c6 --before no-reset --after no-reset write-flash
  --flash-mode dio --flash-freq 80m --flash-size 4MB
  0x0     bootloader.bin           22 416 B  89746864...
  0x8000  partition-table.bin       3 072 B  73e7f5c6...
  0xd000  ota_data_initial.bin      8 192 B  7d2c7ac4...
  0x10000 kino-c6.bin           1 105 872 B  3616fe6e6e6329f7443dce0f19232bb6aded9091801db874f150a18a1baaee61
```

Each image "Hash of data verified" by esptool; the app in 56.2 s. Then an
independent `read-flash 0 0x120000` compared against the four sources at
their offsets: **all four match byte for byte**, and the app region hashes to
the full `3616fe6e...baaee61`. `nvs` (0x9000-0xd000) and `phy_init`
(0xf000-0x10000) compare **unchanged** against the factory backup. The padding
after our smaller bootloader inside 0x0-0x8000 differs from the factory's, as
it must, and nothing lives there. Stale factory bytes remain beyond our app's
end inside `ota_0`, which is normal - the image header carries its length.

Source: `kino-c6.bin` from a clean archive of `551e281`, built twice,
byte-identical, esp_hosted 3.0.6 (`component_hash 1b1c2aa8...`), ESP-IDF
v5.5.1, table `partitions_eh_cp_ota_4m.csv` (`ota_0` 0x10000/1792K,
`ota_1` 0x1d0000/1792K; `nvs`/`otadata`/`phy_init` at the factory offsets).

Rollback, if ever needed: `write-flash 0x0 factory-c6-before-hosted-3.0.6.bin`
from the ROM loader, same strap, same pulse.

What followed - strap removed, first boot, P4 restored, C6-B re-proven, C6-C
passed - is the section above this one.

### GPIO54 is CHIP_PU, on the meter - Gate B2, 2026-08-29

The one electrical row the radio work had left open. Operator measurement,
multimeter, black probe JP1 pin 16 (GND), red probe JP1 pin 26 (`C6_CHIP_PU`),
during the firmware's three announced 3 s assert / 3 s release cycles
(`KINO_C6_EN_BENCH_MS=3000`, radio build 0.4.2, unit `KD4-D121BC`):

| Phase | Firmware drove GPIO54 | Pin 26 measured |
|---|---|---|
| released (rest) | HIGH | **~3.3 V** |
| asserted | LOW | **~0 V** |
| released | HIGH | **~3.3 V** |

Repeated across the cycles. The C6 console, captured on COM9 at the same
time, showed a `POWERON` boot **6.00 s** after each previous one - one per
release, exactly the cycle period - then two more 80 ms apart for the
firmware's own 20 ms reset and ESP-Hosted's pulse.

`C6_EN_GPIO54`: **VALIDATED** - by the meter, which is what the row means.
Active-low confirmed: LOW holds the C6 off, HIGH lets it run. The firmware's
constant `BOARD_C6_EN_ACTIVE_LOW 1` and ESP-Hosted's
`CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_LOW=y` are both correct as shipped.
Recorded by hand: the firmware does not, and must not, mark this row itself.

### The CH340 must not touch the C6's RX yet, 2026-08-29

Measured by the operator: **CH340G TXD idle = 4.7 V** relative to CH340 GND.
That is above the ESP32-C6's 3.3 V I/O rating, so CH340 TXD may **not** be
connected to JP1 pin 20 (`C6_U0RXD`) directly. The RX-only wiring in use
(pin 16 GND, pin 22 `C6_U0TXD` -> CH340 RXD) is unaffected and stays.

Proposed remedy, not yet installed: a 1 kOhm / 2 kOhm divider from CH340 TXD
to GND, midpoint to pin 20, giving ~3.13 V from 4.7 V. Before ROM-loader
access is allowed the operator confirms, in this order: divider fitted;
common GND; midpoint measured with TXD idle; result 3.0-3.3 V. **Midpoint:
NOT YET MEASURED.** Never connect CH340 VCC, 5 V or 3V3 to the board.

Everything that needs the C6's UART RX - ROM download mode, `chip_id`,
`flash_id`, the factory backup, the slave write - waits on that measurement.
The plan for when it clears is in [`C6_BRINGUP.md`](C6_BRINGUP.md) step 3.

### What the LOG queue fixed, and what it did not, 2026-08-29

`5850b69`: a LOG event no longer waits on a host that is not draining
USB-Serial-JTAG; the caller enqueues and returns, a priority-1 task owns the
wire, a full queue drops and counts. On the first boot of that image
(boot-357) `droppedLogEvents` read 20 with no host reading - the events that
would previously have stalled their callers.

It did **not** unfreeze the UI. `ui screen 0 ... frames 41 STALLED` persists,
from ~16 s uptime, before `esp_hosted_init()` is reached, with no camera
attached, `ui` task 5.6 KB stack free. So the UI stall is a separate defect
in the UI/viewfinder path and not a logging or radio finding. Left for its
owner; recorded so it is not mistaken for either.

Also measured on the same boot: `GET_CAPABILITIES.radioRouted` reads **true**
on the radio build and agrees with `NETWORK_STATUS` for the first time
(`5850b69`, `34a5bbc`).

### The SDIO bus enumerates, 2026-08-29 - Gate C6-B

The first time the P4 and its coprocessor have exchanged a byte. Unit
`KD4-D121BC`, radio build 0.4.2, two independent witnesses on every boot: the
P4's own klog via KDP on COM8, and the C6's console on JP1 pin 22 via a CH340
on COM9, RX-only. No camera attached. Nothing was flashed to the C6.

**Root cause of every previous failure: enumeration had never been attempted.**
`esp_hosted_init()` brings up the host-side vserial and RPC layers and returns;
the reset pulse, `sdmmc_card_init()` and the RX_ACTIVE state live in
`ensure_slave_bus_ready()`, reached from one place in the pinned 3.0.6 source -
`esp_hosted_connect_to_slave()`. The component's auto-init constructor calls
both; this firmware disables that constructor (correctly - it drives GPIO14-19
and GPIO54 before `app_main()`) and had reproduced only the first half. Fixed in
`a2ab8ef`.

| Witness | Before the fix (boot-347) | After (boot-348, reproduced boot-352) |
|---|---|---|
| C6 console, boots per bring-up | 4 = three bench cycles + our own reset | **5** - the fifth is `eh_sdio: Reset co-processor using GPIO[54]` |
| IDF log (captured) | `transport_init: bus backend up`, then nothing | `Function 0 Blocksize: 512`, `Function 1 Blocksize: 512`, **`Card init success, TRANSPORT_RX_ACTIVE`**, `SDIO Host operating in STREAMING MODE`, `slave chip id: 0x0d (esp32c6)` |
| `eh_host_mcu_transport_state_is_rx_ready()` | 0 | **1** |
| `..._is_tx_ready()` | 0 | **1** |
| `esp_hosted_connect_to_slave()` | never called | rc=0 in **1854 ms** (1500 ms settle + card init) |
| C6 console, host contact | none | `host reconfig event` -> `Slave init_config received from host` -> `Host capabilities: 44` -> `slave_rpc: Received Req [0x15e]` x3, each answered `[0x25e]` |
| Version RPC | unanswered | **answered: coprocessor 2.3.2** |
| Registry | - | `C6_SDIO_PINS` and `C6_LINK_HANDSHAKE` auto-marked from `rx_ready && tx_ready` |

Configuration as compiled, read from the generated sdkconfig and the IDF log,
not from source comments: SDMMC slot 1, 4-bit, 40 000 kHz, CLK 18, CMD 19,
D0-D3 14-17, reset GPIO 54 active-low, `CP_RESET_STRATEGY_ALWAYS`, settle
1500 ms, `CP_BRINGUP_ON_TIMEOUT_NONE`, no internal LDO for slot 1.
`sdmmc_host_init: SDMMC host already initialized, skipping init flow` is the
card on slot 0 having taken the controller first; `sdmmc_host_init_slot(1)`
then configures slot 1 on its own and the two coexist. Both slots are up at
once on this unit, with the card mounted (1 attempt, 0 `sdErrors`) throughout.

**Version gate: the coprocessor is refused, correctly.** esp_hosted's own
check: `esp-hosted fw versions: host=3.0.6 coprocessor=2.3.2` ->
`E: major version mismatch - OTA coprocessor from host`. The firmware's own
gate reached the same verdict for the wrong reason: it compared against
`ESP_HOSTED_VERSION_*_1` (2.12.6, an "upstream-mcu compat" macro, a different
version space) and printed "cannot serve host 2.12.6". Corrected to the
component's release constants (`PROJECT_VERSION_*_1`) so the two agree. The
supervisor parks on `C6_BAD_FIRMWARE` as designed: `transportErrors: 0`, no
reset loop.

Two observations that are not radio findings, recorded so nobody mistakes
them for one:

- The UI watchdog logs `frames 41 STALLED` from ~16 s uptime on this build,
  before `esp_hosted_init()` is called, with no camera attached. Not caused by
  the hosted tasks - it predates them in the boot - and the `ui` task has
  5.2 KB of stack free. Separate issue.
- One `REBOOT` moved the session counter 348 -> 352. Not understood; watched
  across the rest of the session and it did not move again without cause.

| Row | Status | Evidence |
|---|---|---|
| `C6_SDIO_PINS` | **VALIDATED** | `rx_ready == 1` after `sdmmc_card_init()`, twice, two witnesses |
| `C6_LINK_HANDSHAKE` | **VALIDATED** | `rx_ready && tx_ready`, and the slave logging the host's RPCs |
| `C6_SLAVE_VERSION` | UNVALIDATED | RPC answered 2.3.2; refused against host 3.0.6. Stays open until a compatible coprocessor answers |
| `C6_EN_GPIO54` | **VALIDATED** (later the same day) | Meter on JP1 pin 26: ~3.3 / ~0 / ~3.3 V across the cycles. See the B2 section above |

C6-B: **PASS**. C6-C: **FAIL** - assessed for the first time, with real data on
both sides. Nothing above the transport was attempted; Wi-Fi was not started.

### The C6 answers, 2026-08-29 - passive UART, RX only

The first evidence that the coprocessor exists as anything but a footprint.
Entirely passive: one wire from the C6's console TX to a CH340 receive pin, and
a ground. Nothing was transmitted, nothing was strapped, and no flash was
touched.

| | |
|---|---|
| P4 firmware | 0.4.2, `3e6bc1277fc9861dabeea6631c8d6cd260465b2e9d2679d1d3d40391e14a73ef` |
| P4 session | boot-285 through boot-344 |
| Adapter | CH340G on COM9 (`VID_1A86 PID_7523`), 115200 8N1, no flow control |
| Wiring | JP1 pin 16 GND -> CH340 GND; JP1 pin 22 `C6_U0TXD` -> CH340 RXD. CH340 TX, VCC, `C6_IO9` and `C6_CHIP_PU` all left disconnected |
| Captured | 15 936 bytes, four complete boots |

Idle with no reset: **zero bytes in 15 s**, which is what a coprocessor that
booted long ago looks like. The output below arrived only when the C6 was
reset.

| Field | Value |
|---|---|
| ROM | `ESP-ROM:esp32c6-20220919`, build Sep 19 2022 |
| Reset reason | `rst:0x1 (POWERON)`, `boot:0xc (SPI_FAST_FLASH_BOOT)` |
| Chip revision | v0.2, efuse block v0.3 |
| **Flash** | **4 MB**, QIO, 80 MHz |
| Partitions | `nvs` 0x9000, `otadata` 0xd000, `phy_init` 0xf000, **`ota_0` 0x10000 len 0x180000**, **`ota_1` 0x190000 len 0x180000** |
| App project | `network_adapter`, version `f0a63f7-dirty` |
| App built | Aug 26 2025 11:55:53, ESP-IDF v5.5 |
| **Application** | **`ESP-Hosted-MCU Slave FW version :: 2.3.2`** |
| **Transport** | **`Transport used :: SDIO only`** |
| SDIO slave | `SDIO_SLAVE: Using SDIO interface`, `sdio_init: sending mode: SDIO_SLAVE_SEND_PACKET` |
| BT MAC | `58:e6:c5:d3:17:fe` |

Three things follow, and none of them was known before this capture.

**The C6 is alive and it is already an ESP-Hosted slave.** Not a vendor AT
image, not a Thread image, not an empty part. It brings its SDIO slave up on
every boot. So `C6_NOT_PROVEN_ALIVE` is retired and the classification is
`FACTORY_C6_HOSTED_BUT_SDIO_LINK_FAILING`.

**GPIO54 resets it.** Four `POWERON` boots arrived, aligned with the three
`KINO_C6_EN_BENCH_MS` assert/release cycles plus `bring_up()`'s own. A
`CHIP_PU` held low and released is exactly a power-on reset, which is what the
ROM reports. This is functional corroboration of the enable line and of
active-low polarity - it is **not** the meter reading, and `C6_EN_GPIO54`
stays `UNVALIDATED` until an operator reports the pin-26 voltages.

**The slave is 2.3.2 and the host is 3.0.6.** That is the first hard evidence
for why `C6-B` fails, and it is a major-version gap rather than a patch one.
It does not by itself explain a failure at SDIO *enumeration*, which is an SD
protocol handshake below anything ESP-Hosted versions, so the transport
question is now "why does a slave that says it is listening not enumerate",
not "is there a slave at all".

`C6-B` stays **FAIL** - `rx_ready` is still 0, and a live console proves the
CPU runs, not that the bus works. `C6-C` stays **CANNOT ASSESS**: a banner
string is not a protocol handshake.

### microSD on SDMMC slot 0, 2026-08-28

The one change 0.4.x made to an already-validated path. The 2026-08-26 mount
that earned GPIO39-44 was on slot 1 - the slot ESP-Hosted needs - so the card
moved to slot 0 and the row went back to `UNVALIDATED` until re-observed. This
is that observation. P4 alone on COM8, firmware 0.4.1, unit `KD4-D121BC`.

| Check | Result |
|---|---|
| Mount | `mounted: true`, 29 812 MB total / 29 810 MB free, FAT, **`mountAttempts: 1`** |
| `SD_SLOT0` registry row | Auto-marked `validated`, detail "mounted 29820MB" |
| `STORAGE_SELF_TEST` | `ok: true`, `failedPhase: null`, 65 536 B in **163 ms** |
| `STORAGE_BENCH` 64 KiB | 0.694 MB/s write, 1.359 MB/s read, worst block 42.1 ms, `crcMatch: true` (`a6275846` written and read), `cleanupOk: true` |
| `STORAGE_BENCH` 1 MiB | 0.623 MB/s write, 1.350 MB/s read, worst block 57.0 ms, p95 55.5 ms, `crcMatch: true` (`158987c5` written and read), `cleanupOk: true` |
| Free-space accounting | `freeBytes` 31 258 738 688 before and after both benches - `BENCH.TMP` removed, nothing leaked |
| `writeTestStatus` | `none` -> `pass` |
| Framing across the session | 0 CRC failures, 0 resyncs |

Against the slot-1 reference of 2026-08-26 (~0.59 MB/s write, ~1.35 MB/s read,
worst block ~129 ms): read is unchanged, write is 5-18% faster, and the worst
block is less than half. There is no regression to look for. The direction is
the expected one - slot 0 reaches these pads through IOMUX rather than through
the GPIO matrix.

`SD_SLOT0` is **VALIDATED**. `SD_C6_COEXIST` is not, and cannot be until the
radio is enabled: nothing has yet contended for the controller.

### C6 first light, 2026-08-28 - stopped before the first pin

Attempted after the slot-0 result above, on the same unit and session. It did
not proceed, and no C6 pin was driven.

| Gate | Result |
|---|---|
| B3 - microSD on slot 0 | **PASS**, above |
| B2 - GPIO54 / `CHIP_PU` semantics | **NOT ATTEMPTED.** Requires a meter or a scope on the control net. There is no KDP command that reads a raw GPIO, so the level cannot be sampled in-band, and the only other way to learn it is to drive it - which is the thing being avoided |
| C6-B onward | **NOT ATTEMPTED.** Enabling ESP-Hosted asserts GPIO54 and GPIO14-19 on init. Doing that before B2 is the blind toggle the procedure exists to prevent |

The bench images for the next attempt are built and pinned; see
[`C6_BRINGUP.md`](C6_BRINGUP.md). Note that `C6 module flash size` above still
gates the first C6 write independently of B2.

### Viewfinder frame timing, 2026-08-28

One camera on CAM1, preview at 320x240 q30, timed inside the P4's pump task and
reported once a second per camera. Reported by the finder itself rather than
inferred from a transfer log, because the question was where a frame's time
goes, not how long a frame took.

| Stage | `fb_count = 1` | `fb_count = 2`, `GRAB_LATEST` |
|---|---|---|
| `cap` — sensor capture request | **10 ms or 62–75 ms, bimodal** | **5–9 ms** |
| `xfer` — JPEG over the UART | 26–31 ms | 28–52 ms |
| `dec` — hardware JPEG decode | 1–3 ms | 1–2 ms |
| frame bytes | 2232–3427 B | 2477–2973 B |
| rate | 0.0–8.8 fps | **10.2–18.2 fps** |

The bimodal `cap` is the whole finding. Frame bytes, transfer time and decode
time were all flat while a hand moved in front of the lens, so neither JPEG
size nor the wire nor the decoder explained a frame interval that alternated
between about 40 ms and 101 ms. With one buffer the driver fills it after each
return and then stalls, so a request either caught a ready frame or waited a
whole sensor period — the pump free-runs against the sensor's frame clock, and
which one you got was phase.

Two things follow that are worth keeping:

- Movement did not cause the variance, it revealed it. A 2.5x jitter in frame
  interval is invisible on a still scene and obvious on a moving one, which is
  why the first hypothesis — motion means detail means a bigger JPEG — was
  wrong. The bytes column is what disproved it.
- `xfer` is now the jitter, in steps of about 10 ms, which is one tick at
  `CONFIG_FREERTOS_HZ=100`. The 28–32 ms cases are the link at its full
  ~90 KB/s, so the excursions are scheduling rather than data. Four
  `camera_task`s share priority 3 with `audio_task` and three of them are
  pumping cameras that are not fitted. Not yet measured, and not yet changed.

### Link poll busy-wait, 2026-08-28

A task watchdog on `IDLE0` with `cam_probe` on CPU 0, at 6750 ms into boot.
`pdMS_TO_TICKS(1)` is **zero ticks** at 100 Hz and `vTaskDelay(0)` does not
block, so the "read what has arrived" poll in `cam_link` and `node_server` span
at task priority for the whole timeout instead of sleeping. With one camera
fitted, three absent channels span out a 900 ms viewfinder timeout on repeat,
starving `IDLE0` and the UI task that feeds the DPI panel — seen on the bench
as stutter and a flat blue flash. Blocking for one byte and then draining the
rest with no wait keeps the latency and restores the sleep. Watchdog gone.

### Stale frame: CONFIRMED

`SYNC_FEASIBILITY.md` predicted from source that with `fb_count=1` a capture
after a release returns an already-queued frame instantly. It does.

| Measurement | Value |
|---|---|
| `fb_get` on the stale path | 471–598 us (a fresh UXGA frame costs ~112 ms) |
| Frame age before the command | 1.8 s, 3.4 s, 27.0 s, **134.0 s** |

The 134-second figure is the signature: the node handed back a photograph of
whatever was in front of the lens over two minutes before the shutter. The
first capture after any idle period is small (3–5 KB) and ancient; the next is
a real frame of 90–240 KB. That size pattern ran through the whole session and
was the stale frame all along.

The verdict `SYNC_FEASIBILITY.md` was waiting for is therefore
**STALE_FRAME_CONFIRMED**, and the discard-fetch fix it specifies is now
warranted by measurement rather than by reading the driver.

### Not proven, and blocking

| Item | State |
|---|---|
| Product capture path (`SHOOT`, `CAMERA_CAPTURE`) on large frames | **FAILS.** Isolated: UXGA q95 at 108,567 B through `kdp_server`'s loop succeeds; 109,349 B through `capture.c`'s worker fails, transfer dying at 0–9%. Same resolution, quality and size, different code path. The link reports 8,076–8,139 bytes of the 8,210 a full chunk needs, 0 frames decoded, 0 CRC errors, and a longer timeout recovers nothing — a dropped tail, not a slow one |
| Frame ownership between viewfinder and capture | Mechanism proven (viewfinder parked: 5/5 pass; viewfinder live: 4/5 fail with BAD_ID). `viewfinder_hold()` is in place at `capture_fire` but has not been shown to take effect. Note that `fb_count` is now 2, so the single-frame contention this describes no longer has the same shape and the test needs re-running |
| Thumbnail written by the product path | `thumb_write` has still never run: every capture on the card came from `CAMERA_TEST`, which does not write one. The gallery renders by falling back to `C1.JPG` |
| `CAM2`–`CAM4`, `SYNC`, `FLASH_EN`, `CAM_PWR_EN`, shutter | No harness. Unchanged |

### First live P4 bench session, 2026-08-27

The first session in which a host talked KDP to a physical P4 and got answers.
Board: ESP32-P4 rev v1.3, 40 MHz crystal, MAC `80:F1:B2:D1:21:BC`, reporting
serial `KD4-D121BC`. Transport: USB-Serial-JTAG on COM8. Firmware 0.3.0 at
commits `b35592e` (instruments) and `42d04da` (clock). Images flashed app-only
at `0x10000`, esptool hash-verified:

| Image | Bytes | sha256 (first 32) |
|---|---|---|
| `kino-p4.bin` (instruments) | 790,176 | `b8063f6e4bb7402acd4df5c56ad22922` |
| `kino-p4.bin` (clock) | 790,432 | `5ed37b7dfabd0e3d91bc6b8fcca6a920` |

Both hashes reproduced across separate clean builds in separate container runs,
which is what `CONFIG_APP_REPRODUCIBLE_BUILD` was turned on for.

| Subsystem | Evidence | Status |
|---|---|---|
| KDP over USB-Serial-JTAG, host to P4 | `GET_DEVICE_INFO` answered in 2.9 ms, decoder clean (0 CRC failures, 0 resyncs). All nine §7 commands answered | **VALIDATED** |
| SD card, sustained read/write with CRC | `STORAGE_BENCH`: 64 KiB and 1 MiB passes, `crc32Written == crc32Read` on both, `cleanupOk: true`, and free bytes returned byte-identical to the pre-bench baseline so `BENCH.TMP` was really removed. 0.589 MB/s write, 1.348 MB/s read, worst block 128.833 ms, p95 57.532 ms | **VALIDATED** |
| SD card, short write/verify | `STORAGE_SELF_TEST` pass, 65,536 B in 148 ms | **VALIDATED** |
| Task stack telemetry | `GET_RUNTIME_STATS` reports 17 tasks, `tasksUnmeasured: 0`. Was reporting a freed TCB as a measurement; see the two fixes below | **VALIDATED after fix** |
| Wall clock, host sync | `HELLO` with `hostEpochMs` moved `clockSource` `unset` → `host`, and the correction's own log entry carried `t=1787856462636` — within 1 ms of the epoch sent. Before the fix that same entry read `t=526536` | **VALIDATED** |
| Wall clock, survives a soft reset | After `REBOOT`: `clockSource` `persisted`, first log entry of the new boot already stamped 2026-08-27T18:48:32Z, wall time advanced 29.6 s rather than moving backwards | **VALIDATED** |
| Monotonic clock independence | `us` strictly increasing across all 15 entries spanning a 56-year wall-clock jump (+22.7 s forward across the jump itself), and restarted at 80,089 µs on the next boot while `t` stayed epoch | **VALIDATED** |

Two defects were found by these instruments and fixed in the same session:

- `GET_RUNTIME_STATS` called `uxTaskGetStackHighWaterMark()` on the icon
  builder's freed TCB, reading 0, then 1460, then 1380 across three calls —
  drifting freed heap, and 0 reads as a task that nearly overflowed. Now 2292,
  identical across four calls over 35 s, flagged `exited`. Commit `baecc8e`.
- `cam_probe` had 356 free bytes of 4096 while merely timing out on four empty
  channels. The branch taken when a node *answers* is the expensive one, so the
  overflow would have landed on the node-greeting checkpoint and read as a link
  fault. 8192 now, measuring 4452 free. Commit `b35592e`.

Not proven in this session, and not to be inferred from the above:

| Item | Why not |
|---|---|
| FAT file timestamps | The source-level linkage IS verified: ESP-IDF's `get_fattime()` (`components/fatfs/diskio/diskio.c`) reads `time(NULL)`, which is the clock `settimeofday()` now sets. But no file survives on the card for its mtime to be read back — `STORAGE_BENCH` and `STORAGE_SELF_TEST` both clean up. **The mtime check belongs to the first persistent real capture.** Note FAT records UTC (TZ unset) and clamps to 1980 on an unset clock |
| Persisted-clock restore from NVS | The reboot test cannot isolate it. On a *soft* reset both NVS and the still-running RTC hold the time and the policy deliberately takes the later one, which is the RTC. Proving the NVS path needs a full power cycle, which clears the RTC and leaves NVS intact — a physical unplug. `pure_clock_restore_action()` covers it in host tests |
| Anything on the camera link | No node has been connected. All CAM, SYNC, `FLASH_EN` and shutter rows remain `UNVALIDATED` |

### Not validated, and not inferable from code

Every one of these has firmware written for it and no hardware evidence
whatsoever. Listed explicitly so nobody reads working code as a working
subsystem.

| Item | State |
|---|---|
| CAM1 UART through the P4 (`CAM1_TX` GPIO52, JP1 pin 7 / `CAM1_RX` GPIO51, JP1 pin 9) | **UNVALIDATED** — no node has answered yet, issue #2. The header positions themselves are measured: JP1 7 answered as GPIO52 under a per-pin scan (ECN-0002) |
| CAM1 baud 921600 over the harness | **UNVALIDATED** |
| CAM1 node link (`node_link` over KDP framing) | **UNVALIDATED** |
| CAM1 sensor detected *through the P4* | **UNVALIDATED** — the standalone run below is a different unit and a different path |
| CAM1 JPEG transfer over the link | **UNVALIDATED** |
| CAM1 SD write of a transferred frame | **UNVALIDATED** |
| CAM2 / CAM3 / CAM4 — every row (`CAM2_TX` GPIO50 pin 11 / `CAM2_RX` GPIO49 pin 13; `CAM3_TX` GPIO34 pin 17 / `CAM3_RX` GPIO33 pin 8; `CAM4_TX` GPIO30 pin 12 / `CAM4_RX` GPIO29 pin 14) | **UNVALIDATED** — no harness has ever existed. JP1 13 (`CAM2_RX`) is one of the two pins the scan measured directly |
| Four-camera concurrent capture | **UNVALIDATED** — Gate B |
| Exposure synchronization / inter-camera skew | **UNVALIDATED and UNMEASURED** — Gate C. Frame period derived at ~112 ms from driver source; no hardware confirmation |
| Stale-frame lifecycle | **PREDICTED FROM SOURCE, UNCONFIRMED** — see the M1 runbook's Phase 15 gate |
| `SYNC_TRIGGER_GPIO32` (`SYNC_OUT`, JP1 pin 19) | **UNVALIDATED** — driven by `capture.c`; no node reads the edge, so nothing has seen it |
| `FLASH_EN_GPIO28` / flash hardware | **UNVALIDATED, and can no longer flip on D4-V1** — ECN-0003 gave GPIO28 / JP1 21 to the shutter on 2026-08-30 and dropped the built-in flash for an external module with no P4 pin. The row stays as the append-only record of the abandoned assignment; `flashHardware: false` |
| `CAM_PWR_EN_GPIO31` | **Driven** — GPIO31 on JP1 pin 10 since ECN-0002, and `power.c` drives it; the registry marks it from that. The AO4407 channels downstream have not been fitted or metered, so "the camera bank switches" is still unproven |
| Physical shutter | **VALIDATED 2026-08-30** — `HWV_BTN_SHUTTER` earned on the first debounced press of a 6 × 6 mm tactile switch between JP1 21 and GND, and the press took a photograph. Session recorded above ("The shutter has a pin") |
| Fn button | **UNVALIDATED** — no header pin; `BOARD_BTN_FN` stays `BOARD_BTN_NONE`, no switch fitted |
| Battery voltage / percentage / low-battery shutdown | **NOT APPLICABLE on this board** — no sense divider reaches the P4 (deviation D10). Needs a hardware revision |
| Backlight brightness / dim stage | **NOT APPLICABLE** — plain GPIO, not PWM (deviation D11) |
| P4 → C6 SDIO mapping | **VALIDATED 2026-08-29.** SDMMC slot 1 on GPIO14–19 enumerated the onboard C6 (`Card init success, TRANSPORT_RX_ACTIVE`, `rx_ready && tx_ready`), reproduced on two boots and witnessed from the C6's own console. Session recorded above. The routing was corroborated on paper first; it is now measured |
| GPIO54 (`CHIP_PU`) polarity | **VALIDATED 2026-08-29** on the meter: pin 26 reads ~3.3 V released, ~0 V asserted, ~3.3 V released, across three announced cycles, with the C6 console reporting a `POWERON` boot on every release. Active-low, as configured. Session recorded above |
| SD / C6 bus coexistence | **VALIDATED 2026-08-29** for the static case: card mounted on slot 0 (1 attempt, 0 `sdErrors`) with the C6 enumerated on slot 1 of the same controller, both up at once. `SD_C6_COEXIST` itself stays `UNVALIDATED`: it is defined as a scan before and after card I/O with the radio associated, and no scan has run |
| SD card on slot 0 | **VALIDATED 2026-08-28**, firmware 0.4.1 on `KD4-D121BC`: mounted first attempt, self-test and both benches pass with matching CRCs and clean cleanup, and throughput is at or above the slot-1 reference. Session recorded above |
| Wi-Fi association / DHCP / DNS / TLS | **VALIDATED 2026-08-29** through association, DHCP, SNTP and DNS, with a certificate-verified TLS session to the API host; the 2xx that marks `C6_TLS` waits on the API being deployed. Session recorded above |
| C6 coprocessor image | **CODE DONE, UNVALIDATED** — `firmware/c6` is Espressif's official ESP-Hosted coprocessor (component pinned to 3.0.6), 1 105 872 bytes, and two clean builds of one commit match. Never flashed; no version read back. The C6's SDIO slave pads are fixed in silicon, so the image is correct independently of the carrier |
| C6 module flash size | **UNKNOWN, and it gates the first flash.** The coprocessor image needs the 4 MB OTA table — it is 122 KB too large for the 2 MB one, so a smaller part means a different image, not a smaller table. An oversized `FLASHSIZE` flashes and then fails to boot. `esptool flash_id` over the recovery path before the first write |
| ESP-Hosted version compatibility | **UNVERIFIED, and it is a gate rather than a warning.** This board is publicly reported to ship a factory C6 image older than current hosts expect, and a protocol mismatch presents as a transport fault — the failure most likely to be misdiagnosed as bad Wi-Fi, bad credentials or a Roll problem. Host, coprocessor and RPC versions must be read and compared before any Wi-Fi debugging |
| Networking / KINO Roll from the camera | **Registration VALIDATED 2026-08-29** against the real backend on the LAN: `ROLL_CREATE` registered the device and created a roll through the production codepath (200 then 201). Upload not yet attempted - **no capture has reached a Roll from this body.** Issue #133 |
| Roll assigned from Studio over USB | **CODE DONE, UNVALIDATED** — `ROLL_JOIN` accepts a Studio-resolved assignment, persists it across reboot, and the ROLL screen renders its join QR. Needs no radio. Never run on a board |
| On-device QR (Roll join code) | **CODE DONE, UNVALIDATED on a panel.** The encoder is verified module-for-module against `qrcode@1.5.4` over 713 strings, and the render is verified in `host_preview`. **No phone has scanned one off the display** — pitch, backlight and viewing angle are unproven |
| OTA / `FW_*` / firmware update over KDP | **NOT IMPLEMENTED** — single `factory` partition, no OTA slots |
| Light/deep sleep | **NOT IMPLEMENTED** — backlight and camera bank only |
| Thermal response | **NOT IMPLEMENTED** — die temperature readable, nothing acts on it |
| `STORAGE_BENCH` throughput on a real card | **CODE DONE, UNVALIDATED** — implemented in 0.3.0, never run on hardware |
| Per-task stack high-water figures | **CODE DONE, UNVALIDATED** — exposed in `GET_RUNTIME_STATS`, never read from a board |

## Status — 2026-08-25, firmware 0.1.0

The first physical hardware has been run: one XIAO ESP32-S3 Sense camera
module, standalone over USB-C with `firmware/uvc-preview`. **No P4 and no
harness were involved**, so only the two rows that describe the sensor and its
capture path can move. Everything about the link, the pin map and the baud
stays `UNVALIDATED` — nothing tonight exercised them, and a row that changes
on anything less than the operation itself makes this file worthless.

### P4 host board, 2026-08-26

Guition JC4880P443C-I-W, MAC `80:F1:B2:D1:21:BC`, serial `KD4-D121BC`,
firmware 0.1.0. USB only — no camera harness, no battery. Eight rows moved,
auto-marked by the firmware from real events and read back over
`GET_HW_VALIDATION`.

| Observation | Value |
|---|---|
| Chip | ESP32-P4 rev v1.3, 360 MHz, 16 MB Boya flash |
| PSRAM | 32 MB AP Memory, 256 Mbit, X16, memory test **OK**, 32722 KB free at idle |
| SD card | mounted 29820 MB, FAT, 4-bit high-speed, on-chip LDO ch4 |
| `STORAGE_SELF_TEST` | **ok**, 65536 bytes, 125 ms, no failed phase |
| KDP | all 17 M1B commands answered over USB-Serial-JTAG |
| Capabilities | every flag `false` except `benchDiagnostics` — matches the `d4-m1b` profile exactly |
| P4 die temperature | 27 °C at idle |
| Reset reason | `usb` |
| CAM1 with nothing attached | `txFrames 3, rxBytes 0, timeouts 3, lastError TIMEOUT` |

The camera rows stay `UNVALIDATED` in the device's own registry, correctly: no
node has ever answered this P4. Note that `CAM1_SENSOR_DETECT` and
`CAM1_CAPTURE` are `VALIDATED` in the table below on the strength of the
standalone module bench, which is a different unit and a different path. The
device registry and this file are both right in their own frame — the P4 has
not seen a sensor, and a sensor has been seen.

Not established: anything about the camera UARTs, the node link, or the
harness. Nothing tonight connected a camera to this board.

### Camera module 1, MAC `7C:4F:AD:20:87:8C` (ESP32-S3 QFN56 rev v0.2, 8 MB octal PSRAM,
8 MB GD flash):

| Observation | Value |
|---|---|
| Sensor identity | `PID=0x3660`, driver reports "Detected OV3660", SCCB address `0x3c` |
| Sensor registers | every setter `uvc-preview` uses is implemented, denoise included |
| Capture | 210 consecutive JPEGs, none truncated (SOI/EOI checked on the device) |
| JPEG size, VGA q12 | 7.7–30.4 KB |
| PCLK | 8 MHz, from XCLK 16 MHz (`VCO 128 MHz, SYSCLK 32 MHz`) |
| Frame corruption | 48% of frames at XCLK 20 MHz, 0.5% at 16 MHz — see the changelog and issue |
| Colour | G +5.2% against neutral on a lit white wall, with Espressif's OV3660 tuning applied |

**Not** established by this run: that the frames are free of mid-stream
corruption. The device-side check reads two bytes at each end of the JPEG and
catches truncation only.

| Item | Assumption source | Status |
|---|---|---|
| `USB_SERIAL_JTAG` | Observed 2026-08-26: host frame decoded over USB-Serial-JTAG | VALIDATED |
| `SD_CLK_GPIO43` | Observed 2026-08-26: card mounted 29820 MB, 4-bit | VALIDATED |
| `SD_CMD_GPIO44` | Observed 2026-08-26: card mounted 29820 MB, 4-bit | VALIDATED |
| `SD_D0_GPIO39` | Observed 2026-08-26: card mounted 29820 MB, 4-bit | VALIDATED |
| `SD_D1_GPIO40` | Observed 2026-08-26: card mounted 29820 MB, 4-bit | VALIDATED |
| `SD_D2_GPIO41` | Observed 2026-08-26: card mounted 29820 MB, 4-bit | VALIDATED |
| `SD_D3_GPIO42` | Observed 2026-08-26: card mounted 29820 MB, 4-bit | VALIDATED |
| `SD_LDO_CH4` | Observed 2026-08-26: card powered and mounted 29820 MB | VALIDATED |
| `CAM1_TX_GPIO52` (JP1 pin 7) | Manufacturer `JC4880P443C-I-W` drawing, and MEASURED: a per-pin scan reported JP1 7 as GPIO52 (ECN-0002). The KINO assignment is still electrically unproven — no node has answered (d4-v1.json, issue #2) | UNVALIDATED |
| `CAM1_RX_GPIO51` (JP1 pin 9) | Same drawing. Not individually scanned; its neighbours JP1 7 and JP1 13 both matched the drawing exactly | UNVALIDATED |
| `CAM1_BAUD_921600` | M1B baseline; escalation is milestone 2 bench work | UNVALIDATED |
| `CAM1_NODE_LINK` | node_link over KDP framing | UNVALIDATED |
| `CAM1_SENSOR_DETECT` | Observed 2026-08-25 on module 1: `PID=0x3660` at SCCB `0x3c`, standalone over USB | VALIDATED |
| `CAM1_CAPTURE` | Observed 2026-08-25 on module 1: 210 JPEGs into node PSRAM, standalone over USB | VALIDATED |
| `CAM1_JPEG_TRANSFER` | Chunked UART read-out, CRC-verified | UNVALIDATED |
| `CAM1_SD_WRITE` | /KINO/CAPTURES/<uuid>/ write + read-back CRC | UNVALIDATED |

Field-note source: <https://github.com/ultramcu/guition-jc4880p443c-i-w> —
useful, but not our unit.

Header correction, 2026-08-28: the camera-side rows were renamed when the JP1
map was replaced (`docs/HARDWARE.md` §P4 header JP1). The rename changes no
status — every camera row was and is `UNVALIDATED`. The only row whose status
moved is `CAM_PWR_EN GPIO31`, from `VALIDATED (pin only)` to void, above.

## How a row changes

A row may also change from a standalone module bench with
[`uvc-preview`](uvc-preview/README.md), which is how `CAM1_SENSOR_DETECT` and
`CAM1_CAPTURE` moved — but only those two. A module answering over USB says
nothing about the pin map it will hang off, the baud it will run, or whether
the P4 can reach it.

Run the procedure in [`BENCH_M1B.md`](docs/history/BENCH_M1B.md). After each stage, read
`GET_HW_VALIDATION` (Studio → Developer → Bench Diagnostics) and copy the
device's verdicts here with the date, firmware version, wiring revision, and
failure notes. Issue #66 carries the running record; issue #3 consumes it.
