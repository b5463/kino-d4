<div align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/brand/kino-d4-white-on-dark.png">
    <img src="docs/assets/brand/kino-d4-black-on-light.png" width="640" alt="KINO D4">
  </picture>

  <h3>An open four-lens camera. One shutter press, four frames, one looping photograph.</h3>

  <p>
    <a href="https://github.com/b5463/kino-d4/actions/workflows/ci.yml"><img src="https://github.com/b5463/kino-d4/actions/workflows/ci.yml/badge.svg" alt="CI"></a>
    <a href="LICENSES/MIT.txt"><img src="https://img.shields.io/badge/software-MIT-2ea44f" alt="Software: MIT"></a>
    <a href="LICENSES/CERN-OHL-S-2.0.txt"><img src="https://img.shields.io/badge/hardware-CERN--OHL--S--2.0-6f42c1" alt="Hardware: CERN-OHL-S-2.0"></a>
  </p>

  <p>
    <a href="#try-studio">Try Studio</a> ·
    <a href="docs/HARDWARE.md">Hardware</a> ·
    <a href="firmware-contract/README.md">Firmware contract</a> ·
    <a href="https://github.com/users/b5463/projects/3">Project</a> ·
    <a href="docs/DEVELOPMENT.md">Build notes</a> ·
    <a href="docs/VERSIONING.md">Versions</a>
  </p>
</div>

KINO D4 is a handmade four-lens camera built for house parties. Press the shutter and four cameras fire from slightly different positions. The result can stay as four photographs or become a short, looping wiggle with real parallax.

4:3 frames. No flash is fitted on D4 V1. Originals go to the microSD card first. The shutter does not depend on a network.

<p align="center">
  <img src="hardware/cad/KINO_CARRIER_BODY/previews/KINO_CARRIER_FRONT.png" width="49%" alt="The carrier body, front, rendered from its CAD">
  <img src="docs/assets/product/firmware-menu-render.png" width="49%" alt="The camera's menu, rendered by the firmware">
</p>

<p align="center"><sub>Left: the carrier body around the D1 stack, a render of the CAD in <code>hardware/cad/KINO_CARRIER_BODY</code>. Right: the camera's menu at 800 × 480, drawn by the firmware's own code on a workstation. Neither is a photograph.</sub></p>

## Why this repository exists

A five-controller camera is slow to service with an IDE, five serial logs, and hand-edited JSON. KINO Studio puts the whole machine behind one USB cable: all four sensors, power, storage, recipes, calibration, firmware, logs, and recovery.

The repository contains the camera firmware, that workbench, the wire protocol it speaks, the Roll backend used after capture, shared document schemas, a reference camera that can fail on command, and the hardware: the carrier board and the printed bodies.

## Build status

Current versions of every package, the firmware and the hardware design are in [`versions.json`](versions.json).

| Part | State |
|---|---|
| Camera | One unit, KD4-D121BC: the Guition P4 module with the D1 dev carrier and four XIAO nodes in sockets, running since 2026-12-01. Powered from the carrier's USB-C; no battery has run on a D1 stack |
| Camera firmware | 0.4.82. Captures on all four cameras and writes the originals to the card. Draws its own screens; the interface was redrawn in 0.4.74 (blue page, acid `D4FF00` selection, square corners). Uploads to a Roll over Wi-Fi from the body since 0.4.4. The P4 writes its own updates over KDP and forwards a node's image down its UART since 0.4.58 |
| Software | Studio, the protocol, the Roll backend and its worker, and the guest web app. Their tests need no hardware |
| Body | The carrier body for the D1 stack is in work, not released: parts and coupons have been printed and tried on the stack. The PETG field body (loose XIAOs on wires) was released at design 0.1.4 |
| Releases | The only tag is `kino-fw-v0.4.58` (2026-09-22), and its GitHub release is a draft. Nothing is published |

Not finished:

- **No flash.** [`ECN-0003`](hardware/changes/ECN-0003-shutter-on-jp1-21.md) dropped the assembly and gave its enable pin to the shutter. A replacement module has not been chosen.
- **The four exposures are not synchronised, and exposure skew has never been measured.** The P4 sends the four capture commands within about 0.2 ms of each other. Each sensor then starts its frame on its own clock: frame starts measured 42 to 47 ms apart (median) and up to 110 ms. The wiggle's quality depends on that spread. Firmware returns `null` for exposure skew, with a reason. Numbers and where they were measured: [The hard part is time](#the-hard-part-is-time).
- **No public ingress.** The operator's line sits behind O2 carrier NAT, so `kino.acronym.sk` cannot point at the PC, and no ingress has been selected; see [the standing decision](docs/runbooks/public-ingress-options.md#standing-decision-2026-09-09). A party still works: the camera writes to its card first and uploads when it can.

## Try Studio

You need Node.js 22 or newer. [`.nvmrc`](.nvmrc) names 22 for `nvm use`.

```bash
npm ci
npm run dev -w @kino/studio
```

Open <http://localhost:5175/>. A plain address opens the simple shell an owner gets: photos, the shutter, the update and the Roll. `?dev=1` opens the full workbench for one visit; the **Developer mode** switch in the simple shell does the same and is remembered. `/service` opens the Service shell.

A D4 connects over USB with desktop Chrome or Edge (Web Serial), or with the desktop app in [`apps/studio-desktop`](apps/studio-desktop/README.md). [`apps/studio/README.md`](apps/studio/README.md) has the rest.

Run the checks:

```bash
npm run check
npm run test:unit
npm run build
```

These are the three commands CI's `build-test` job runs. `check` is the repository gates and the type-checks, listed in [`CONTRIBUTING.md`](CONTRIBUTING.md#set-up-the-workspace). `test:unit` is every JavaScript suite that runs without Docker. The API and worker also need PostgreSQL, Redis, and S3-compatible storage; their local stack and ports are in [the development guide](docs/DEVELOPMENT.md#api-stack).

Two suites are outside `test:unit`:

- **Firmware, C.** `make -C firmware/p4/host_tests test-all` and `make -C firmware/components/kdp_core/host_tests test`. Neither needs a camera. On Windows run them inside WSL or the IDF container. Four P4 targets link cJSON and need the IDF container: `test-meta`, `test-store`, `test-recipes`, `test-config`.
- **KINO Print, Python.** `npm run test -w @kino/print`, which needs Python 3 and `pyserial`. Without Python on `PATH` the Python half prints one line saying it was skipped and the root `npm test` still passes. CI's `print-test` job installs Python 3.12; with `CI` set, a missing Python fails the job instead of skipping.

## The tools

### KINO Studio

The desktop app behind one USB cable. The simple shell is the default: photos off the camera, the shutter, firmware updates and the Roll setup. The full workbench behind `?dev=1` reaches all four sensors, power, storage, recipes, calibration, firmware, logs, and recovery.

![KINO Studio's Shoot page connected to a simulated D4](docs/assets/product/studio-connected.png)

<p align="center"><sub>The simple shell's Shoot page against the simulated camera in <code>@kino/test-fixtures</code>, in the camera's own blue page, acid selection and type.</sub></p>

### KINO Roll

The shared album after the party. The camera uploads over Wi-Fi; guests open a link, watch photos arrive live, view the four frames behind each one, favourite and download. The client is a PWA that works on a phone at the event.

The host gets a separate surface on the same link: a dashboard that says which camera is uploading and which is stuck, hides or restores a photograph, clears the roll, and exports the lot as a ZIP. A roll can carry a PIN, and a trashed photograph stays recoverable for seven days. A third surface is for a screen at the party: a projector page that cycles the newest captures and keeps the display awake.

The Roll is run for an event, not hosted permanently: the origin is a laptop, reached through an outbound tunnel for the night, with no port forwarded. [`docs/runbooks/event-day.md`](docs/runbooks/event-day.md) is the procedure, and it ends by taking the tunnel down.

![KINO Roll guest gallery with demo captures](docs/assets/product/roll-feed-demo.png)

<p align="center"><sub>The guest gallery with demo captures from the test uploader.</sub></p>

![KINO Roll photo page with demo captures](docs/assets/product/roll-photo-demo.png)

<p align="center"><sub>One photo: the D4 frame strip switches the preview. Simulated captures.</sub></p>

### And one workshop tool

[KINO Print](apps/prusa-print-98/README.md) is not part of the camera. It is a local print host for the MK3S that prints the body. It is here because the bodies in this repository kept failing on the bed for reasons a slicer does not warn about. It:

- reads the PrusaSlicer metadata out of a `.gcode`;
- refuses to start until a person confirms the printer is physically clear;
- streams the job itself and never modifies the source file;
- runs a PETG preflight that catches a first layer that is too hot, full-temperature probing, a profile mismatch, and a nozzle that heats before the bed wait;
- holds the nozzle at 170 °C through bed heating and mesh levelling and raises it just before the prime line.

## What comes out of the camera

### WIGGLE

Four matched frames play `1 → 2 → 3 → 4 → 3 → 2`. Nothing is synthesized between them. The movement comes from the four real viewpoints.

What a KINO wiggle can and cannot do:

- **The four lenses are asked within about 0.2 ms of each other.** That is the P4's dispatch spread: 161 µs median, 443 µs worst of 100 shutters.
- **They do not expose together.** Each sensor runs on its own clock and starts its frame when its own cycle comes round. Measured frame starts: 42 to 47 ms apart (median), up to 110 ms, one frame period. Exposure skew itself has never been measured.
- **A still subject works.** A posed face, a table, a room: the parallax is real.
- **A moving subject does not hold still between frames.** A hand, a dancer or a passing car is in a different place in each frame, by up to 110 ms of motion, and the loop shows it jumping.
- **No flash, so no flash sync.** D4 V1 has no flash fitted. A flash would not fix the timing: a pulse short enough to freeze motion cannot cover four frames that start up to 110 ms apart.

The numbers, and where they were measured, are under [The hard part is time](#the-hard-part-is-time).

### QUAD

Each camera can use a different recipe on the same shutter press. A single capture might produce PARTY NEG, MOTION, RAW DIGI, and ACROS-ISH together.

Both modes follow one rule: the microSD card gets the originals before anything is rendered, uploaded, cropped, or shared. Derivatives can be made again. Originals cannot.

## The camera

| Part | D4 V1 hardware |
|---|---|
| Main unit | Guition JC4880P443C-I-W, ESP32-P4 + ESP32-C6, 4.3-inch 480 × 800 touch display |
| Camera row | 4 × Seeed XIAO ESP32-S3 Sense |
| Sensors | 4 × OV3660 rolling-shutter sensors, up to 2048 × 1536 |
| Storage | 32 GB microSD |
| Battery | **Open.** No battery has run on a D1 stack; the unit runs from the carrier's USB-C. The cell and its charging path are undecided ([`OPEN-01`](hardware/README.md#open-items)) |
| Flash | **Not fitted.** `ECN-0003` dropped the direct-flash assembly and gave its enable pin to the shutter; an external module will replace it and is not chosen |
| Sound | 8 Ω / 2 W speaker in the BOM. Whether a unit carries one is not decided, and the carrier body has no speaker position yet ([`OPEN-09`](hardware/README.md#open-items)) |
| Camera wiring | The D1 dev carrier: the four XIAOs stand in sockets on it, each on its own UART pair, plus one shared sync line |
| Body | The carrier body, below. Not released |

The boards are ordinary, replaceable parts. The exact power limits, wire gauges, battery constraints, mechanical stack, and confidence level of every measurement live in [`docs/HARDWARE.md`](docs/HARDWARE.md). The build package, open items and the board are in [`hardware/`](hardware/README.md).

<p align="center">
  <img src="hardware/cad/KINO_CARRIER_BODY/previews/KINO_CARRIER_EXPLODED.png" width="70%" alt="The carrier body, exploded: face, shell, stack, rear frame, lens cover, shutter button">
</p>

<p align="center"><sub>The carrier body exploded, rendered from its CAD: B01 lens cover, A02 face, A01 shell, the P4 + D1 stack, A03 rear frame, B02 shutter button.</sub></p>

Three printable bodies are in [`hardware/cad`](hardware/cad/README.md). They are alternatives, not versions of each other. All three take the same P4 module, the same four camera modules and XIAOs, and the same firmware.

| Body | Process | Size | Notes |
|---|---|---|---|
| [`KINO_CARRIER_BODY`](hardware/cad/KINO_CARRIER_BODY/README.md) | Black PETG and dark blue PLA, FDM, support-free | 131.4 × 83.8 mm, 53.7 mm deep | The body for the D1 stack, the one in work. The carrier is the chassis; the camera heads float in clearance pockets. Coupons print first. Not released; the cuts after the one in the folder are on branch `hw/body-d1-252` |
| [`KINO_FIELD_BODY`](hardware/cad/KINO_FIELD_BODY/README.md) | PETG, FDM, support-free | 131 × 90 × 65.5 mm | Released in design package 0.1.4. For loose XIAOs on wires, not the D1 stack. 82 independent checks run on the shipped meshes |
| [`KINO_RESIN_BODY`](hardware/cad/KINO_RESIN_BODY/README.md) | Printed through JLCPCB: clear SLA shell, black SLA face, black MJF nylon skeleton | 125 × 82 × 65.5 mm | Files only. Never ordered |

### The screen on the camera

The camera runs its own interface on the 4.3-inch panel, 800 × 480 px in landscape. It needs no phone and no laptop. [`firmware/UI_DIRECTION.md`](firmware/UI_DIRECTION.md) is the screen spec, [`docs/DEVICE_COPY.md`](docs/DEVICE_COPY.md) is every line it says, and `npm run ui:doc:check` holds the spec to the code.

Every screen in this section is a render: the firmware's own drawing code, compiled for a workstation by `firmware/p4/host_preview`, right hand, launch shade 0. None is a photograph of the panel. The host build has no sensor, so the finder shows a test gradient where the camera's picture goes, and two of the four camera stubs are silent, which is why most headers read `2 LENSES DOWN`.

**Layout.** The menu is the SHOOT plate across the top 192 px of the glass and five rows under it: LOOK, GALLERY, ROLL, SETTINGS, POWER. There is no status strip. The plate's first line carries the worst condition when there is one, and its four-mark shows which cameras answer: a filled cell answers, an outline does not. Back buttons, the MENU button and the photo column sit on the side of the hand that holds the body.

**Type.** Two families, rasterised to 8-bit coverage: Oxanium for caps, Inter for sentences. Marks are drawn as coverage, never stepped. The ODD JOBS symbol is baked from the supplied outline by `tools/mkmask.mjs`.

**Colour.** Since 0.4.74 the page is blue (`1A22E0`) and the ink is cream (`F1ECE2`). No corner is rounded.

- The SHOOT plate takes one of four launch shades by boot count and keeps it until the camera restarts: acid `D4FF00`, red `FF2D2D`, cream `F1ECE2`, black `08080A`.
- A selected choice is acid `D4FF00`. A control under a finger inverts: ink fill, page-colour type.
- A fault is pale salmon (`FFA893`).

#### It starts by showing you the camera

The start is the launch shade across the whole glass with the maker's mark, ODD JOBS, on it. The glass is four quarters, one per camera, CAM1 top left, numbered `01` to `04`.

<p align="center">
  <img src="docs/assets/product/firmware-start-render.png" width="49%" alt="The start with all four cameras answering">
  <img src="docs/assets/product/firmware-start-three-render.png" width="49%" alt="The start with the third camera silent">
</p>

<p align="center"><sub>Left: all four cameras have answered and their quarters have cut to the page. Right: the same start with the third camera silent; its quarter is the fault colour. Frames of the renderer's <code>start_all4</code> and <code>start_three</code> runs.</sub></p>

- **A quarter cuts to the page colour when its camera answers**, not on a timer.
- **A camera silent after 1.6 s is drawn missing.** Its quarter cuts to the fault colour, and its cell on the menu's four-mark is an outline.
- **Then the menu builds.** The SHOOT plate drops from the top edge in four steps and the five rows land one per step. Every change is a cut; nothing fades.
- **Timing.** With all four cameras answering the menu is up in about 1.8 to 2.3 s. A silent or late camera lands it by 3.0 s. A tap cuts the start short.

#### Shooting

SHOOT opens the finder: one lens full-glass, `SHOW 4` for all four, and a bottom strip with the four-mark, the look, the mode and the timer. The shutter key fires. With DISPLAY's ATTACHED LIGHT on (since 0.4.79) a 116 × 116 SHOOT button sits under MENU on the hand's side, for a light on the body that covers the key; a tap does what the key does.

<p align="center">
  <img src="docs/assets/product/firmware-shoot-render.png" width="49%" alt="The finder">
  <img src="docs/assets/product/firmware-shoot-light-render.png" width="49%" alt="The finder with ATTACHED LIGHT on">
</p>

<p align="center"><sub>Left: the finder. Right: the same with ATTACHED LIGHT on. The gradient stands in for the camera's picture.</sub></p>

#### The rest of it

<p align="center">
  <img src="docs/assets/product/firmware-look-render.png" width="49%" alt="The LOOK screen">
  <img src="docs/assets/product/firmware-gallery-render.png" width="49%" alt="The GALLERY screen">
</p>

<p align="center"><sub>Left: LOOK, the recipe in force, what it does at capture, colour or B&amp;W, WIGGLE or QUAD. Right: GALLERY, six photos a page, the four-mark under each, QUAD sets marked, favourites starred. The thumbnails are test images.</sub></p>

ROLL shows the QR a guest scans, the address to type instead, one word for the connection, and counts read from the card, not from the server.

<p align="center">
  <img src="docs/assets/product/firmware-roll-active-render.png" width="49%" alt="The ROLL screen with a QR code and upload state">
  <img src="docs/assets/product/firmware-connection-render.png" width="49%" alt="SETTINGS, CONNECTION">
</p>

<p align="center"><sub>Left: ROLL. Right: SETTINGS › CONNECTION, radio, Wi-Fi, signal as STRONG, OK or WEAK, address, saved networks, Studio, time zone. The roll name, code, network and address are invented for the render.</sub></p>

![The ABOUT screen](docs/assets/product/firmware-about-render.png)

<p align="center"><sub>ABOUT: what this unit is, what each of the four cameras is running, and who made it. The firmware field reads <code>host-preview</code> in a render; on a camera it is the version.</sub></p>

`firmware/p4/host_preview` compiles `ui.c` (which includes the `ui_*.inc.c` parts) and draws the screens on a workstation. It renders every screen for both hands, with the frames of every move and every failure state: a card that will not mount, a server that has stopped answering, a capture that saved three frames out of four.

```bash
make -C firmware/p4/host_preview && firmware/p4/host_preview/preview out/
```

The same program is a gate. The run fails if any screen:

- sets type outside the page margin;
- sets a string under its contrast floor;
- leaves a touch target under 52 px;
- puts chrome on the wrong side for the hand;
- sets caps in Inter.

It found four screens ending type inside the margin on the day it was written.

## One cable, five controllers

```mermaid
flowchart LR
    C1["CAM 1"] -->|"UART"| P4["ESP32-P4"]
    C2["CAM 2"] -->|"UART"| P4
    C3["CAM 3"] -->|"UART"| P4
    C4["CAM 4"] -->|"UART"| P4
    P4 --> SD["microSD originals"]
    P4 <-->|"KDP / USB"| Studio["KINO Studio"]
    P4 -->|"Wi-Fi after capture"| Roll["KINO Roll"]
```

Feature code in Studio never reaches around the device API to poke a serial port. Real hardware and the reference camera in `packages/test-fixtures` go through the same framing, CRC checks, timeouts, commands, and capability negotiation.

A simulator that gets special treatment is a mockup. One that speaks the real protocol can expose real bugs.

## The hard part is time

A shared GPIO edge does not make four rolling shutters expose at the same instant. KINO keeps three different measurements separate:

| Measurement | What it tells us |
|---|---|
| GPIO distribution skew | When each camera node handled the trigger |
| VSYNC phase skew | Where each sensor was in its rolling frame cycle |
| Effective exposure skew | When the scene was recorded |

Studio reports the three values separately. If firmware cannot measure one of them, it returns `null` and says why. Today firmware returns `null` for all three: no node arms on the edge and no node reports VSYNC.

What has been measured instead, on unit KD4-D121BC with the hand-wired camera harness (before the D1 carrier), 1600 × 1200, firmware 0.4.30 to 0.4.40, 2026-09-03 and 2026-09-04, 100 shutters a run. The record is [`firmware/HARDWARE_VALIDATION.md`, "Synchronization targets"](firmware/HARDWARE_VALIDATION.md#synchronization-targets) and the runs under it.

| Quantity | What it is | Measured |
|---|---|---|
| Dispatch spread (`dispatchSpreadUs`) | When the P4 put the four commands on the four UARTs | 161 µs median, 443 µs max (0.4.30); 212 µs median, 412 µs max with the finder running (0.4.37) |
| Command take-up | When each node acted on its command, against the shared edge | the four within 129 µs of each other (0.4.30) |
| Frame-start spread (`frameStartSpreadUs`) | When each sensor's returned frame began readout, against the shared edge | 46.6 ms median, 109.7 ms max (0.4.30); 42.0 ms median, 102.8 ms p95 (0.4.37) |
| Same, whole-frame slips removed | The sensors' own phase difference | 20.8 ms median, 52.6 ms p95, 54.5 ms max (0.4.30) |
| Same, after all four nodes powered up together | One run after a reflash cut node power; not a feature | 4.9 ms median, 5.3 ms max over 99 sets (0.4.40) |
| Exposure skew | When the scene was recorded, rolling shutter included | not measured |

The frame period is 112.4 ms at 1600 × 1200 on a 16 MHz XCLK. Frame start is not exposure: it bounds exposure skew from below and says nothing above it. None of these runs has been repeated on the D1 carrier or at 2048 × 1536.

## Repository map

| Path | Owns |
|---|---|
| [`firmware`](firmware/README.md) | What runs on the camera: the ESP32-P4 application, the four camera nodes, the C6 radio image, and the host test suites |
| [`apps/studio`](apps/studio/README.md) | Camera setup, shooting, looks, media, firmware, recovery, diagnostics |
| [`apps/studio-desktop`](apps/studio-desktop/README.md) | Studio as a Windows app, `KINO Studio.exe`: no browser needed |
| [`apps/api`](apps/api/README.md) | Rolls, authentication, uploads, object storage, live events |
| [`apps/worker`](apps/worker/README.md) | Thumbnails, wiggle WebP and MP4, social formats, metadata, exports, trash purge |
| [`apps/roll-web`](apps/roll-web/README.md) | Public Roll guest PWA and private host dashboard |
| [`apps/prusa-print-98`](apps/prusa-print-98/README.md) | KINO Print: the local USB print host that prints the body, with the PETG preflight that stops a bad job |
| [`packages/kdp`](packages/kdp/README.md) | The KINO Device Protocol: frames, CRC, commands, transports, request lifecycle |
| [`packages/schemas`](packages/schemas/README.md) | Versioned `kino.*` documents shared across processes |
| [`packages/test-fixtures`](packages/test-fixtures/README.md) | Reference camera, recipes, media, and injected failures |
| [`packages/media`](packages/media) | Wiggle sequencing and playback, shared by the worker and the clients |
| [`packages/design-system`](packages/design-system) | The shared interface vocabulary |
| [`packages/hardware-profiles`](packages/hardware-profiles) | Board and sensor profiles the simulator and Studio read |
| [`packages/simulator-engine`](packages/simulator-engine) | Bus and battery power model of a simulated D4 |
| [`firmware-contract`](firmware-contract/README.md) | The contract camera firmware must implement, and every recorded deviation from it |
| [`hardware`](hardware/README.md) | BOM, the D1 dev carrier and the carrier board projects, three printable bodies, assembly, flash-and-test, open items |
| [`infra`](infra/README.md) | Compose files, the deploy script, backups, and the load and latency harnesses |
| [`docs/specs/platform`](docs/specs/platform) | Permanent Studio and Roll product specifications |
| [`docs/specs/twin`](docs/specs/twin) | Mechanical model, component manifest and source confidence |

## Read the right thing

Old planning material is kept in the tree and is not always current. Start with [`docs/README.md`](docs/README.md), which says which source wins when code and prose disagree.

- [Hardware reference](docs/HARDWARE.md): parts, dimensions, power, wiring, and what still needs measuring
- [Architecture](docs/ARCHITECTURE.md): process boundaries, state ownership, uploads, and package relationships
- [Development](docs/DEVELOPMENT.md): setup, services, migrations, tests, and protocol changes
- [Troubleshooting](docs/TROUBLESHOOTING.md): browser, USB, protocol, power, sync, media, recovery, and API failures
- [Firmware contract](firmware-contract/README.md): the handoff extracted from working protocol source, and every deviation the firmware is allowed
- [Firmware](firmware/README.md): what runs on the camera, how to build all three configurations, and what each host suite covers
- [Hardware build package](hardware/README.md): BOM, wiring, assembly order, and acceptance sheet
- [Field body](hardware/cad/KINO_FIELD_BODY/README.md), [resin body](hardware/cad/KINO_RESIN_BODY/README.md) and [carrier body](hardware/cad/KINO_CARRIER_BODY/README.md): the three printable bodies, their measured inputs, and the gates each release passes
- [Running an event](docs/runbooks/event-day.md): the whole night, from bringing the stack up to taking the tunnel down
- [Restoring from backup](docs/runbooks/restore.md) and [what to watch](docs/runbooks/observability.md): the two things needed when a party is already underway
- [Host guide](docs/roll/HOST_GUIDE.md): the Roll dashboard, written for whoever runs the camera, not for a developer
- [Contributing](CONTRIBUTING.md): required contracts, tests, measurements, and pull request rules
- [Roadmap](ROADMAP.md): current work and what is left unfinished on purpose
- [Releasing](docs/RELEASING.md): independent versions, compatibility review, artifacts, and publishing
- [Versioning](docs/VERSIONING.md): software, protocol, schema, database, and hardware revision rules
- [Security](SECURITY.md): private reporting and the high-risk surfaces
- [Brand assets](docs/assets/brand/README.md): the four split D4 marks and where each belongs
- [Product media](docs/assets/product/README.md): real and simulated asset rules plus the physical shot list

Tested protocol source beats old prose. Unknown hardware measurements stay unknown. Originals are immutable. A firmware change is finished only when the contract and tests move with it.

## License

KINO software and general documentation use the [MIT License](LICENSES/MIT.txt). Physical design source uses [CERN-OHL-S-2.0](LICENSES/CERN-OHL-S-2.0.txt), which keeps distributed hardware modifications open. Logos, wordmarks, product media, and the unaudited recovery archive remain reserved.

[`LICENSE`](LICENSE) explains the boundary, [`REUSE.toml`](REUSE.toml) records it for SPDX tooling, and [`TRADEMARKS.md`](TRADEMARKS.md) keeps compatible forks distinct from official KINO releases.
