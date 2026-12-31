# KINO firmware contract

The canonical reference the firmware team implements against.

Everything in these four files is **extracted from working source**, not designed here. Where the
implementation and the spec pack disagree, the implementation wins and the difference is recorded
under [Deviations](#deviations). No document in this directory introduces new protocol behavior.

| File | Contents |
|---|---|
| [`kdp-framing.md`](kdp-framing.md) | Byte layout, CRC, flags, sequence IDs, decoder requirements, payload limits |
| [`commands.md`](commands.md) | Every command and event with its numeric value, direction and payload shape; HELLO, NACK, session and job semantics |
| [`schemas.md`](schemas.md) | Portable document schemas (`kino.*`), envelope and migration rules, the timing-block contract |

## Source of truth

The prose here can rot. These files cannot — they are compiled, tested and shipped:

| Authority | Path | Covers |
|---|---|---|
| Framing | `packages/kdp/src/protocol/packet.ts` | Encoder, decoder, `MAX_PAYLOAD` |
| CRC | `packages/kdp/src/protocol/crc32.ts` | CRC-32 implementation |
| Command / event / flag values | `packages/kdp/src/protocol/commands.ts` | `Cmd`, `Evt`, `FrameFlags`, `PROTOCOL_VERSION` |
| Wire payload types | `packages/kdp/src/protocol/types/` (re-exported by `types.ts`) | TypeScript interfaces for command payloads |
| Client semantics | `packages/kdp/src/protocol/KinoProtocolClient.ts` | Handshake, timeouts, event routing, job lifecycle |
| Timing vocabulary | `packages/kdp/src/protocol/timing.ts` | The three skew metrics and their grading bands |
| Portable document schemas | `packages/schemas/src/*.ts` | `kino.*` zod schemas, versions, migrations |
| Reference device | `packages/test-fixtures/src/MockKinoDevice.ts`, command handlers in `packages/test-fixtures/src/mock/` | A working device-side implementation of everything below. [`packages/test-fixtures/README.md`](../packages/test-fixtures/README.md) maps each file to the commands it answers |

**If a payload shape appears in this contract but not in `types.ts`, it is marked "reference mock
only".** That means the shape is what `MockKinoDevice` produces and what Studio consumes today, but
it has no compile-time type behind it. Firmware should match it; treat it as slightly softer than
the typed surface.

Two distinct type systems are in play and must not be confused:

- **Wire payloads** (`@kino/kdp` `types.ts`) — what travels inside a KDP frame. Plain TypeScript
  interfaces, not versioned individually, covered by `PROTOCOL_VERSION`.
- **Portable documents** (`@kino/schemas`) — what gets persisted, exported, uploaded or backed up.
  Each carries `schema` + `version` and has its own migration path. See [`schemas.md`](schemas.md).

Firmware produces both. They overlap in subject (a capture, a device, a config) and differ in shape.

## What is not here: the camera's HTTP upload API

This directory covers **KDP only** — the framed protocol the camera speaks over USB-C and the
`kino.*` documents it produces. It does not describe how a capture reaches the KINO Roll server.

The camera's server-facing contract is HTTP, it is normative, and it lives in
[`docs/roll/ROLL_DEVICE_CONTRACT.md`](../docs/roll/ROLL_DEVICE_CONTRACT.md). Read it for device
registration and the bearer token, joining a roll, the multipart `init` / `part` / `complete`
sequence and its part size, the `<captureUuid>:<role>:<frameIndex>` idempotency key, resume after a
power loss, and which HTTP status the firmware must retry versus refuse.

Which document answers what:

| Question | Document |
|---|---|
| Frame layout, CRC, sequence ids, payload cap | [`kdp-framing.md`](kdp-framing.md) |
| Command and event ids, payload shapes, job semantics | [`commands.md`](commands.md) |
| `kino.*` document fields, versions, migrations | [`schemas.md`](schemas.md) |
| Any HTTP request the camera makes to a Roll server | [`docs/roll/ROLL_DEVICE_CONTRACT.md`](../docs/roll/ROLL_DEVICE_CONTRACT.md) |
| Whether a Roll upload behaviour is implemented, and where it stops | [`docs/roll/PHYSICAL_DEVICE_FLOW.md`](../docs/roll/PHYSICAL_DEVICE_FLOW.md) |

The upload contract is not copied here, and must not be: two copies of a retry rule is one copy
that is wrong. Its authority is the same as this directory's — `apps/api/src` and the committed
migrations — and it records its own deviations. The overlap between the two is only the
vocabulary: a role, a `frameIndex` and a `captureUuid` mean the same thing on both sides, and
[`schemas.md`](schemas.md) is where those are defined.

## Versioning

| Constant | Value | Where |
|---|---|---|
| `PROTOCOL_VERSION` | `1` | `commands.ts` — goes in the `VERSION` header byte and is negotiated by HELLO |
| `CONFIG_SCHEMA_VERSION` | `1` | `types.ts` — the config envelope's `schemaVersion` on the wire |
| All `kino.*` document schemas | `1` | `packages/schemas/src/*.ts` |

Rules:

- A **compatible** addition (new optional field, new command id, new capability flag) does not bump
  `PROTOCOL_VERSION`. Every parser on both sides tolerates unknown fields; unknown command ids get a
  `UNSUPPORTED_COMMAND` NACK. Gate new behavior behind a capability flag, never behind a version bump.
- A **breaking** change to framing or to an existing payload's meaning bumps `PROTOCOL_VERSION`, and
  the device must then accept the older version too for as long as it advertises it in HELLO's
  selected range.
- Document schema versions bump independently of `PROTOCOL_VERSION` and carry a migration function
  per step. See [`schemas.md`](schemas.md).

## Deviations

Recorded, not resolved. The implementation column is normative.

### D1 — Recipe vs Look: one concept, two names, split by layer

Spec 04§7 names the commands `GET_LOOKS` / `SET_LOOK` / `UPLOAD_LOOK` / `DELETE_LOOK`. Source names
them `GET_RECIPES` (0x22) / `SET_RECIPE` (0x23) / `UPLOAD_RECIPE` (0x24) / `DELETE_RECIPE` (0x25).

**The two names are not interchangeable — which one is correct depends on the layer:**

| Layer | Name | Where |
|---|---|---|
| KDP wire commands | **`*_RECIPE`** | `Cmd.GET_RECIPES` … `Cmd.DELETE_RECIPE`, `commands.ts` |
| KDP wire payload fields | **`recipe`** | `DeviceInfo.activeRecipe`, `CaptureSummary.recipeIds`, `WiggleConfig.recipeId`, `QuadSlotConfig.recipeId` — `types.ts` |
| `kino.capture` portable document | **`look`** | `look: z.string().optional()`, `packages/schemas/src/media.ts` |

Same value, two field names, and **crossing them fails silently.** `kino.capture` is a
`.passthrough()` schema and `look` is optional, so a device that writes `"recipe": "party-neg"` into a
capture document parses **clean** — no error, no warning. The unknown key is preserved verbatim, `look`
is simply absent, and every consumer that reads `look` sees a capture with no look reference. This is
a data-loss bug that validation cannot catch for you.

Firmware rules:

- Send `*_RECIPE` command ids and `recipe*` field names **on the wire**.
- Write `look` — never `recipe` — in a **`kino.capture`** document.
- The numeric command values are unambiguous either way; the document field name is not.

### D2 — `kino.device-info` vs `kino.device`

01§3 lists the schema identifier as `kino.device-info`; 05§19 prints the same example under
`"schema": "kino.device"`. `packages/schemas/src/device.ts` implements `kino.device-info`.

**Normative string: `kino.device-info`.** 05§19 is a spec inconsistency, not a second schema.

### D3 — Network / Roll / upload-queue numeric values

Spec 04§7 lists ten of these commands by name only and assigns no values. This repo allocated them,
plus `UPLOAD_ENQUEUE`, which 04§7 does not list at all — 02§16 requires a "push to Roll" gallery
action and no command existed to carry it, so it took the next free slot in the same block:

| Command | Value |
|---|---|
| `NETWORK_LIST` | `0xa0` | Optional request `{ "scan": true }` runs one bounded scan and adds `available[]` (`ssid`, `bssid`, `rssi`, `channel`, `security`, `hidden`), `scanMs` and `scanComplete` to the reply. Without it the reply is the saved `networks[]` only, unchanged. |
| `NETWORK_SET` | `0xa1` |
| `NETWORK_DELETE` | `0xa2` |
| `NETWORK_STATUS` | `0xa3` | Optional request `{ "probe": true }` adds `probe`: a timed DNS lookup of the API host (`dnsMs`, `dnsOk`, `family`) and one unauthenticated `GET /api/healthz` through the Roll HTTP client (`httpMs`, `httpStatus`, `totalMs`, `tls`, `detail`) - certificate verified, trusted clock required, no registration. Without it the reply is the saved status only, unchanged. |
| `SET_CONFIG` / `GET_CONFIG` | `network.apiBase` | Optional stored development override for the Roll API base, `http://host[:port]` or `https://host[:port]`, no path, no credentials. When set and valid it replaces the compiled production default (`https://kino.acronym.sk`) for every API request; `GET_CONFIG` shows it; `SAVE_CONFIG` persists it. This is the only way an `http://` base can reach the HTTP client. `C6_TLS` is never marked validated over an `http://` base, whatever the request succeeds at. |
| `ROLL_STATUS` | `0xa4` |
| `ROLL_CREATE` | `0xa5` |
| `ROLL_JOIN` | `0xa6` |
| `ROLL_LEAVE` | `0xa7` |
| `UPLOAD_QUEUE_STATUS` | `0xa8` |
| `UPLOAD_QUEUE_RETRY` | `0xa9` |
| `UPLOAD_ENQUEUE` | `0xaa` |

**These values are normative.** They sit deliberately above the `0x80`–`0x89` event range so a
command id and an event id can never collide in a protocol trace.

### D4 — `SYNC_BENCH` numeric value

Spec 04§7 lists `SYNC_BENCH` in the Diagnostics group and assigns no value. This repo allocated the
next free slot in KDP's diagnostics range (`0x40`–`0x45` were taken): `Cmd.SYNC_BENCH = 0x46` in
`packages/kdp/src/protocol/commands.ts`.

**`0x46` is normative.** Firmware implements `SYNC_BENCH` at `0x46`.

### D5 — Async job model additions

Spec 04§15 defines the job model in three bullets. Source adds concrete lifecycle rules that firmware
must respect on the wire — no events after `JOB_COMPLETE`/`JOB_FAILED`, no jobId reuse within a
session. Full wire expectations in [`commands.md § Async job model`](commands.md#async-job-model).

### D6 — Timing telemetry: all three keys required when the block is present

04§13 says "return null + reason" if a skew is unavailable. Source hardens this: when a
`kino.capture.timing` block is present, **all three** of `gpioTriggerSkewUs`, `vsyncPhaseSkewUs`,
`effectiveExposureSkewUs` must be present as `number | null`. Omitting a key is not a substitute for
`null` — an absent field reads as "this build has no such concept", `null` reads as "measured,
unavailable here". Only the whole block is optional. `unavailableReason` is optional and explains the
nulls. See [`schemas.md § Timing block`](schemas.md#timing-block).

### D7 — Payload cap is 16384, not ~4096

04§3 says "routine payload max ~4096 bytes" and "firmware chunk 4096–8192". `packet.ts` sets
`MAX_PAYLOAD = 16384` and the decoder rejects any declared length above it.

**16384 is the normative decoder limit.** The spec's figures are budget guidance, not a wire limit.
The reference device negotiates an 8192-byte chunk size for firmware and sound uploads.

### D8 — Command surface differs from spec 04§7's name lists

04§7 lists intended command groups. The implemented surface differs. Source is normative.

Spec commands **not implemented** — a firmware build may answer these with `UNSUPPORTED_COMMAND`
until they are added to `commands.ts`:

| Spec 04§7 name | Status in source |
|---|---|
| `GET_CONFIG_SCHEMA` | Not a command. `GET_CAPABILITIES` returns `configSchemaVersion` instead |
| `PATCH_CONFIG` | Not a command. `SET_CONFIG` takes a partial config and deep-merges it |
| `CAMERA_DISARM` | Absent (`CAMERA_ARM` 0x31 exists) |
| `CAMERA_PREVIEW_START` / `CAMERA_PREVIEW_STOP` | Replaced by a single-frame pull, `CAMERA_PREVIEW` 0x34 |
| `CAMERA_GET_TIMING` | Replaced by `CAMERA_CAPTURE` 0x33 with `{"action":"timing-test"}` |
| `GET_PROFILES` / `SET_PROFILE` | Absent |
| `GALLERY_LIST`, `CAPTURE_GET`, `ASSET_GET`, `ASSET_DELETE`, `CAPTURE_DELETE` | Replaced by the `MEDIA_*` group, `0x70`–`0x75` |
| `STORAGE_CHECK` / `STORAGE_FORMAT` | Absent (`GET_STORAGE_STATUS` 0x05 reports, does not act) |
| `UART_STRESS_TEST` | Named `LINK_BENCH` 0x44 |
| `FLASH_TEST` | Replaced by `CAMERA_CALIBRATE` 0x35 with `{"action":"flash-test"}` |
| `SPEAKER_TEST` / `BUTTON_TEST` | Absent — both are checks inside `SELF_TEST` 0x42 |
| `FW_ROLLBACK` | Allocated as `Cmd.FW_ROLLBACK` = `0x66` in `commands.ts` and reserved, but no firmware implements it — the D4 V1 P4 answers `UNSUPPORTED_COMMAND` from the dispatcher's default case (see [D15](#d15--targetid-gained-c6-and-fw_query-is-implemented-without-the-rest-of-fw_)). The reserved request/response shape is in `docs/RELEASE_TRUST.md`; `ROADMAP.md` carries it as future work. **The opcode is not free.** |

Source commands **not in spec 04§7** — repo additions, normative. Every opcode
here is allocated; none of them is a free slot:

| Command | Value | Note |
|---|---|---|
| `GET_SOUNDS` … `SOUND_DELETE` | `0x26`–`0x2b` | Custom shutter-sound storage, chunked upload |
| `CAMERA_PHASE` | `0x36` | VSYNC phase measurement and re-phasing (04§14 calls for it in prose) |
| `GET_RUNTIME_STATS` | `0x43` | Heap, temps, protocol counters |
| `SET_LINK_BAUD` | `0x45` | Camera UART baud switching |
| `SYNC_BENCH` | `0x46` | SYNC-line edge counter. Blocking, and it reports no skew — see [`commands.md`](commands.md#sync_bench--0x46) and [D4](#d4--sync_bench-numeric-value). Implemented |
| `STORAGE_SELF_TEST` | `0x47` | Non-destructive card round trip with a named failing phase. Milestone 1B (#66). Implemented |
| `CAMERA_LINK_STATS`, `CAMERA_LINK_STATS_RESET` | `0x48`, `0x49` | Per-channel UART counters. Milestone 1B (#66). Implemented |
| `CAMERA_SOAK_TEST` | `0x4a` | Async capture soak run. Milestone 1B (#66). Implemented |
| `GET_HW_VALIDATION` | `0x4b` | The runtime hardware-validation registry, 56 items. Milestone 1B (#66). Implemented |
| `STORAGE_BENCH` | `0x4c` | Sustained throughput and per-block write latency; `worstBlockMs` is the figure that decides a four-frame burst. Milestone 1B (#66). Implemented |
| `C6_RESET_BENCH` | `0x4d` | **Bench only, private.** One reset pulse to the C6 while the P4 keeps running, so ROLL-C test 3 can be run. Only a P4 built with `-DKINO_C6_RESET_BENCH=1` handles it; every other build NACKs `UNSUPPORTED_COMMAND` and moves no pin. Not gated by a capability, because no product client may send it |
| `GET_SCREEN`, `SCREEN_PLATE`, `UI_TAP`, `UI_KEY` | `0xb0`–`0xb3` | The body's own screen seen and driven from the host, so a bench can check the panel without a person at the camera (#246). Gated by `screenControl`. Every build, from 0.4.63 |
| `MEDIA_THUMB`, `MEDIA_FAVORITE` | `0x72`, `0x75` | |
| `MEDIA_PIVOT` | `0x76` | Pin a wigglegram on a point, `{ id, pivot: { x, y } \| null }` as fractions of the aiming lens's frame; written into the capture's `META.JSON` as a top-level `pivot` block, `null` removes it. NACKs `BAD_REQUEST`, `NOT_FOUND` (no `META.JSON`), `STORAGE_ERROR`. Needs the card like every `MEDIA_*`. Every build, from 0.4.73 |
| `NETWORK_*`, `ROLL_*`, `UPLOAD_*` | `0xa0`–`0xaa` | Network, Roll membership and the upload queue (04§7 prose). Above the event range so a command id and an event id can never collide in a trace |

### D9 — Gallery cursor is a number, not an opaque string

04§9's example shows `"nextCursor": "opaque_cursor"` and a `filters` object in the request.
`MediaListResponse` in `types.ts` types `nextCursor` as `number | null`, and `MediaListRequest` has
`cursor?: number` and `limit?: number` with no `filters`. **Source is normative.** The reference
device caps `limit` at 100 and reports `total` and `hasMore` alongside.

### D10 — `PowerStatus.batteryV` / `batteryPct` are null on D4 V1: there is nothing to measure

`PowerStatus` in `types.ts` typed `batteryV: number` and `batteryPct: number` as required, and made
`busV`, `chargingA` and `fuse` optional with the note that a firmware without a rail ADC omits them
so *"Studio shows '—' rather than inventing 5.00"*.

**Resolved in the type, 2026-08-31.** Both fields are now `number | null`, and `batteryMeasured` and
`displayStage` are declared beside them. The deviation was one-sided: the firmware sent `null`, the
type promised a `number`, and every consumer that wrote `power.batteryV.toFixed(2)` compiled clean
and threw on a real body. A contract entry recording that the type is wrong is worth less than a
type that is right — the note stays because the *hardware* gap it describes has not closed.

**D4 V1 cannot measure the cell either.** The 505573 LiPo reaches the board through a protection
board and an SW6106 charger/boost carrier, and neither the pack nor the carrier routes a sense
divider or a fuel-gauge bus to the P4 — `docs/HARDWARE.md` §Battery and power describes the path and
no GPIO in the 2×13 header carries battery telemetry. Nothing in the camera knows the voltage.

The P4 firmware therefore sends **`null`** for both, not `0`:

| Field | 0.1.x value | Why |
|---|---|---|
| `batteryV` | `null` | `0` is a number a client draws as a flat battery. A wrong reading is worse than an absent one. |
| `batteryPct` | `null` | Same. |
| `batteryMeasured` | `false` | Added field, so a client need not infer intent from a null. |
| `state` | `"usb"` \| `"battery"` | Derived from whether a host is talking to us, **not** from the power path — the SW6106 feeds the same 5 V rail either way. |
| `charging` | `false` | Not sensable. Never reported true on this hardware. |

Clients must check `capabilities.powerTelemetry` before reading either field; 0.1.x reports it
`false`. `capabilities.powerManagement` is separately `true`, because the *other* half — `autoDimS`,
`sleepS` and `camIdleTimeoutS` from `BodyConfig` — is implemented and does work. Two flags, because
a client that wants to draw a battery and a client that wants to set a sleep timeout are asking
different questions.

This is a hardware gap, not a protocol one. It closes when the V2 carrier routes a divider or a
gauge; the field types do not need to change.

### D11 — `BodyConfig.brightness` and the dim stage have no hardware on D4 V1

`BodyConfig.brightness` is `1..10` and `autoDimS` implies a dimmed state between awake and asleep.
The Guition carrier drives the panel backlight from a plain GPIO, not a PWM channel, so the only
achievable states are lit and dark.

0.1.x therefore honours `sleepS` (backlight off) and `camIdleTimeoutS` (camera bank off via
`CAM_PWR_EN`) exactly, tracks and reports the `dim` stage in `GET_POWER_STATUS.displayStage` so a
client can show where the timeout has got to, and **ignores `brightness`**. The setting is stored and
returned unchanged rather than silently rewritten, so it is ready the moment the pin gets a
transistor.

### D12 — `jpegQuality` is a percentage on the wire and the inverse on the sensor

`jpegQuality` is documented `// 60..95` in `types.ts` and `recipeTypes.ts`, and Studio's sliders
present it that way: higher is better. `esp32-camera`'s `set_quality()` takes **5..63, where lower is
better**, and the camera node clamps to that range.

Nothing converted between them. A value of 85 sent down the node link arrived as a request for
quality 63 — the *worst* JPEG the sensor can produce — and 95 did the same. Both numbers are inside
the other scale's range, so neither end could detect it; the only symptom was that asking for better
quality made the picture worse.

0.3.0 converts in one place, `capture_quality_to_sensor()`, mapping 60..95 onto 20..5. The wire
contract is unchanged: the percentage is what Studio sends and what the settings envelope stores.

### D13 — the shared trigger wire is driven, and coordinates nothing yet

`GPIO32` (`BOARD_SYNC_OUT`, JP1 pin 19) is pulsed for 200 µs at the start of every capture, and the
pulse is timed and logged. **The camera nodes do not arm on that edge.** They expose when their
`NL_CMD_CAPTURE` arrives over their own UART, exactly as they did before the wire was driven.

The pulse exists so the trace is proven and the node-side arm becomes a node change alone. Until it
does, the four commands of a capture are separated by however long it takes to wake four workers
and put them on four UARTs: 161 µs median, 443 µs max over 100 shutters on unit KD4-D121BC
(0.4.30, 2026-09-03). `kino.capture.timing` reports that figure as `dispatchSpreadUs`,
under its own name, and reports all three of `gpioTriggerSkewUs`, `vsyncPhaseSkewUs` and
`effectiveExposureSkewUs` as `null` with an `unavailableReason`.

Dispatch spread is not exposure skew and must never be presented as it: the sensors free-run with a
rolling shutter, so when a command arrived says nothing certain about when light was integrated (04
§14). The four frames are separated by each sensor's own frame phase: frame-start spread
measured 46.6 ms median, 109.7 ms max on the same run, 20.8 ms median with whole-frame slips
removed (`firmware/HARDWARE_VALIDATION.md`, "Synchronization targets"). `CAMERA_CAPTURE` with `action: "timing-test"` is refused with `UNSUPPORTED_COMMAND` rather than
answered, and `GET_CAPABILITIES` reports `vsyncTelemetry: false`.

`SYNC_OUT` is its own net (`GPIO32`, JP1 pin 19, in
`packages/hardware-profiles/src/profiles/d4-v1.json`). The C6 pins on JP1 (20, 22, 24, 26) stay
reserved and undriven. `FLASH_EN` **has no P4 GPIO in D4-V1**: since ECN-0003 `GPIO28`, JP1 pin 21,
carries `BTN_SHUTTER`, and `BOARD_FLASH_EN` in `firmware/p4/main/board_d4v1.h` is
`BOARD_GPIO_NONE`. Twelve P4 GPIOs reach the header — 52, 51, 50, 49, 35, 34, 32, 28 on the left
column and 33, 31, 30, 29 on the right — carrying eleven signals: the four TX/RX pairs, `SYNC_OUT`
(`GPIO32`, pin 19), `CAM_PWR_EN` (`GPIO31`, pin 10, since ECN-0002) and `BTN_SHUTTER` (`GPIO28`,
pin 21). GPIO35 on pin 15 is the one spare and must stay unconnected; it is the P4's
serial-bootloader strap, which is why the button could not have it.

A pin is not a flash, and this one was never anything else. `capture.c` configured `GPIO28` as an
output and held it low; no capture ever asserted it, so no meter ever caught an edge on it, and
`HWV_FLASH_EN_GPIO28` in `firmware/p4/main/hardware_validation.h` stayed **UNVALIDATED**. The
registry is append-only, so that row remains — as a record that the line was assigned and never
proven. It can no longer flip: nothing drives `GPIO28` as an output any more. The built-in
constant-current flash assembly is dropped from D4-V1 and an external module replaces it, with no
P4 pin in this revision and no chosen interface.

`flashControl` stays `true` and `flashHardware` stays `false`. `flashControl` describes the command
surface, which is unchanged; `flashHardware` describes a fitted flash, and there is none — now for
the plainer reason that there is no enable line either. The intended timing is recorded and not
implemented: asserted before the trigger and released as soon as every node reports its capture
finished, bounded at 900 ms, because without exposure sync a flash has to cover a window rather
than an instant, and at 350–500 mA the difference is worth bounding. Whatever the external module
turns out to be, it inherits that requirement.

### D14 — `capturedAt` is required, and the body has no clock

`kino.capture` requires `capturedAt`, an ISO 8601 timestamp. The D4 V1 has no RTC, no battery-backed
clock, and no network. A body that has never been told the time cannot produce a true timestamp, and
a *plausible* false one is worse than an obviously false one: it survives import, sorts into the
wrong place in someone's roll, and is never questioned.

So the timestamp always travels with its source. `HELLO` gained two optional additive request fields,
`hostEpochMs` and `hostUtcOffsetMin`, and answers with `clockSource`; `META.JSON` and
`CAMERA_CAPTURE` carry the same field:

| `clockSource` | What the timestamp is worth |
| --- | --- |
| `host` | A host set it this session. Trust it. |
| `persisted` | Restored across a power cycle as a lower bound. The shot happened at or after this. |
| `unset` | Never told. The reading is uptime since the epoch and is visibly not a date. |

Firmware refuses a host time outside 2020–2100, which is what a seconds-for-milliseconds mix-up
looks like, and only persists a time it was actually given.

<a id="d15--targetid-gained-c6-and-fw_query-is-implemented-without-the-rest-of-fw_"></a>

### D15 — `TargetId` gained `c6`, and `FW_QUERY` came before the rest of `FW_*`

Two changes, one cause: the D4 carries a sixth firmware image and the version model could not name
it.

`TargetId` was `CamId | 'p4'` — five images. The Guition carrier's ESP32-C6 runs a hosted-slave
image of its own, which is a second thing that can be stale in the field, and issue #133 requires it
to be reportable "alongside the P4 and nodes". So `TargetId` is now `CamId | 'p4' | 'c6'` and
`ALL_TARGETS` has six members. Purely additive: nothing reads a specific target by position, and
`ALL_TARGETS` had no consumers outside its own declaration.

`FW_QUERY (0x60)` came first. Until firmware 0.4.58 every other command in the group —
`FW_BEGIN`/`CHUNK`/`END`/`ABORT`/`STATUS`/`ROLLBACK` — returned `UNSUPPORTED_COMMAND`, because
the shipped units ran the single `factory` slot; the transfer path now exists (below), and only
`FW_ROLLBACK` is still refused (D17). Since firmware 0.4.9
the repository carries `firmware/p4/partitions.csv` (issue #143): two 3072 KB
OTA slots (`ota_0` at 0x10000, where `factory` was, so older images still
flash there), `otadata`, a 256 KB NVS and a coredump partition — flashing it
erases NVS and is a bench decision, so a unit is on the new table only when
its `HARDWARE_VALIDATION.md` session says so. That gave the FW_* transfer path
a real slot to land in. Shipping the query first was deliberate: a
query is not an update path, and version discovery was useful long before an update mechanism
existed.

Two conventions this establishes for the response:

- An empty `version` means the device could not read one — a node that has never answered, or a C6
  with no transport. It is **not** version zero and must not be rendered as one.
- `state` describes an update in progress, so an unreachable target is `idle` rather than `error`:
  nothing failed and nothing was attempted. `error` there would send someone to re-flash a chip that
  is merely unwired.

**Resolved at firmware 0.4.58: the transfer path exists.** `FW_BEGIN`, `FW_CHUNK`, `FW_END`,
`FW_ABORT` and `FW_STATUS` answer for `p4` and `cam1`..`cam4` (`firmware/p4/main/fw_update.c`), with
the shapes in [commands.md](commands.md#firmware--0x600x66) and Studio's updater as the client they
were written against. What the D4-V1 does differently from the reference device:

- `MAINT_REQUIRED` is never sent: `FW_BEGIN` outside maintenance is still accepted. Maintenance exists
  since 0.4.62 (below); the gate is held back one release so `scripts/kino-fw-update.mjs` runs from
  older checkouts, and lands in the release after. A `BEGIN` during a capture gets `INVALID_STATE`; a
  second `BEGIN` while a session is open gets `BUSY`.
- An open session refuses the shutter and `CAMERA_CAPTURE` (`BUSY` to the host) until it closes. A
  session that no `FW_CHUNK` has reached for 60 s is torn down like `FW_ABORT`, and its target reports
  `error` with `No data for 60 s. Update abandoned` (0.4.62, `fw_update_poll()`).
- `ENTER_MAINTENANCE` / `EXIT_MAINTENANCE` (0.4.62, `firmware/p4/main/maint.c`) answer the contract's
  `{ "ok": true }`. Entering takes the capture lock and keeps it, so the shutter and `CAMERA_CAPTURE`
  (`BUSY`) and the background node probes wait; uploads start no new step; a settings save in flight
  lands first. A capture or a bench command holding the lock past 2 s makes `ENTER` answer
  `INVALID_STATE`. `ENTER` while in refreshes the deadline; `EXIT` while out is still `ok`.
  Maintenance ends on `EXIT`, on a restart, or by itself 600 s after the last `ENTER` or `FW_*`
  command. The deadline is checked on kdp_server's read loop and on the UI task, never in an
  `esp_timer` callback. `ENTER` and each `FW_*` command in maintenance count as activity, so
  `body.camIdleTimeoutS` cannot cut the camera bank under a node mid-image. There is no `maintenance` capability flag: the commands answer, and an older
  body answers `UNSUPPORTED_COMMAND`.
- `chunkSize` is 8192 for every target. A camera image is forwarded down the node's UART in 2 KB
  `NL_CMD_FW_*` frames (`node_link.h`), each acknowledged, inside the host's 8 KB chunk.
- The P4 answers `FW_END` and restarts 0.8 s later; the link drops, which the updater already
  expects. A camera node verifies its own copy, answers, and restarts itself; the P4 reports it
  `rebooting` until its `HELLO` returns the version named at `BEGIN` (`ready`), and after 40 s of
  silence cycles the camera bank once so the node's bootloader can roll back; 95 s is `error`.
- Both images boot with rollback armed (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`). The P4 confirms
  itself on the first host `HELLO` it answers, or 45 s after boot once the panel has drawn a frame
  (45 s alone when the panel never came up); a node confirms itself when it answers its first
  `HELLO`. An image that never gets there is rolled back on the next reset.
- `GET_CAPABILITIES` now reports `xiaoProxyUpdate: true` and, additively, `firmwareUpdate: true`.
- A node still on the single-app partition table has no slot to write and refuses `BEGIN` with
  `HARDWARE_ERROR`; the P4 relays that. Such a node is flashed once over its own USB with
  `firmware/camnode/partitions.csv`, and is updatable over the link from then on.
- `FW_ROLLBACK` stays reserved and unimplemented: the bootloader's rollback covers the case it was
  for, and a host-driven return to the previous slot is a release decision (`docs/RELEASE_TRUST.md`).
- `FW_QUERY` reported the nodes shifted by one (a 1-based loop against a 0-based accessor); fixed in
  the same change.

The `c6` target carries two additive booleans, `fitted` and `reachable`, for the same reason
`flashControl` and `flashHardware` are two flags. Without them a host sees an empty version and
cannot tell an absent chip from an unrouted one — which on the D4 V1 is exactly the distinction that
matters, since the chip is fitted and no P4-side transport pin for it is recorded anywhere
(`firmware/C6_HARDWARE_MAP.md`).

The reference device (`packages/test-fixtures/src/MockKinoDevice.ts`) reports all six targets. It
simulates no C6, so its `c6` entry carries an empty `version` and `state: "idle"` — the two
conventions above, applied: nothing could be read and nothing was attempted. (It reported five for a
while, which is why this paragraph once called that a known divergence.) Studio's `FW_QUERY`
conformance check asserts only that the five it knows are *present*, so an older body that omits
`c6` still passes; a host must therefore treat a missing `c6` key as "this body has no radio", not
as a protocol error.

### D16 — `clockSource` gains `network` in the radio build only

`types.ts` types `clockSource` as `'host' | 'persisted' | 'unset'` in both `HelloResponse` and
`DeviceInfo`, and `apps/studio/src/developer/conformance.ts` throws `ShapeError` on anything else.

The radio build adds a fourth value, `network`, because SNTP is a real and distinct source: it is
better than a value carried across a power cycle and worse than a time a bench operator typed in, and
`clock.c` needs the distinction to decide whether a certificate may be validated against the clock at
all. Collapsing it into `host` would claim a person set the time; collapsing it into `persisted` would
claim it drifts.

**Resolved in the type, 2026-09-01.** The union is `'host' | 'network' | 'persisted' | 'unset'` in
both `HelloResponse` and `CameraCaptureResult`, Studio's HELLO shape check accepts all four, and
`MockKinoDevice.setClockSource` can report `network` so a host is testable without a radio on the
bench. It was overdue rather than early: KD4-D121BC running 0.4.17 sends `clockSource: network` on
first association, and the shape check failed HELLO on a body that was behaving correctly
(`SHAPE HELLO — HELLO: unknown clockSource network`, 2026-09-01).

A consumer must keep the four distinct. Collapsing `network` into `host` claims a person set the
time; collapsing it into `persisted` claims it drifts. The default build still never emits it.


### D17 — 16 commands in `commands.ts` are not implemented by the D4 V1 P4 build

`commands.ts` declares **76** commands. The shipping P4 firmware dispatches
**69** (0.4.63) and answers the rest with an `UNSUPPORTED_COMMAND` NACK from the
dispatcher's default case. That is the documented degradation path, and it is
exercised: no unimplemented command hangs, times out, or returns a malformed
frame.

Audited by comparing the `Cmd` enum against the `case KDP_CMD_*` labels in
`firmware/p4/main/kdp_server.c`. The count was 27 at 0.4.2; the looks and sounds
families left the table in 0.4.8 (see
[D18](#d18--set_recipe-takes-a-cam-and-the-two-families-that-left-d17)), and
`SYNC_BENCH` and `STORAGE_BENCH` left it after that, and the Maintenance family
(`ENTER_MAINTENANCE`, `EXIT_MAINTENANCE`, `FACTORY_RESET`) in 0.4.62. The Screen group
(`0xb0`–`0xb3`) arrived dispatched in 0.4.63 and was never in the table. Re-count from the two
sources rather than trusting these numbers — they have been stale twice.

| Family | Commands | Roadmap |
|---|---|---|
| Camera control beyond capture | `CAMERA_ARM` `0x31`, `CAMERA_CALIBRATE` `0x35`, `CAMERA_PHASE` `0x36`. `CAMERA_FOCUS` `0x37` is implemented since 0.4.96 — see [D29](#d29--what-camera_focus-does-on-the-ov5640-autofocus-module) | Yes |
| Firmware update | `FW_ROLLBACK` `0x66` only. `FW_BEGIN`..`FW_STATUS` are implemented since 0.4.58 — see [D15](#d15--targetid-gained-c6-and-fw_query-is-implemented-without-the-rest-of-fw_) | Yes |
| Bench | `LINK_BENCH` `0x44` | Yes |
| Link | `SET_LINK_BAUD` `0x45` | Yes |

`SYNC_BENCH` (`0x46`) is **dispatched** and used to sit in the Bench row above.
It is a blocking edge counter, not the async job the contract once described —
see [`commands.md`](commands.md#sync_bench--0x46). `STORAGE_BENCH` (`0x4c`) is
dispatched too.

Every family above is on `firmware/docs/history/FIRMWARE_ROADMAP.md`. None is an accidental
omission, and none is a protocol disagreement — the wire contract is agreed,
the behaviour is simply not built yet.

**No capability flag covers the families that are left.** `GET_CAPABILITIES`
advertises `benchDiagnostics`, `configStore`, `customSounds`, `flashControl`,
`flashHardware`, `gallery`, `mediaIndex`, `network`, `powerManagement`,
`powerTelemetry`, `quad`, `radioFitted`, `radioRouted`, `recipes`, `roll`,
`rollUpload`, `screenControl` (0.4.63) and `wiggle`; there is still no `maintenance`, `calibration` or
`preview` flag (`firmwareUpdate` arrived with D15). A client discovers those three
by sending and reading the NACK rather than by asking first, which contradicts the rule in
[Versioning](#versioning) that new behaviour is gated behind a capability flag.

The fix was stated here as "a flag per family, with the first family to be
implemented" and that is what 0.4.8 did: `recipes` is new and `customSounds`
went true, both read off the same two predicates the dispatcher gates on
(`kdp_recipes_capable()`, `kdp_sounds_capable()`), so neither flag can claim
what the handler will refuse. `recipes` is optional in `Capabilities` because
firmware older than 0.4.8 omits it; an absent flag means the commands NACK,
not that the answer is unknown. The four families still listed above take the
same treatment when they land.

`benchDiagnostics` is honest: it gates `GET_STORAGE_STATUS`,
`CAMERA_LINK_STATS`, `CAMERA_LINK_STATS_RESET`, `GET_HW_VALIDATION`,
`STORAGE_SELF_TEST`, `STORAGE_BENCH`, `CAMERA_TEST` and `CAMERA_SOAK_TEST`, all
of which are implemented. `LINK_BENCH` and `SYNC_BENCH` are not behind it —
`LINK_BENCH` is the one `*_BENCH` command with no handler.

**Four cases in Studio's own conformance suite cannot pass against 0.4.17.**
Measured on KD4-D121BC, P4 0.4.17, 2026-09-01: 32 cases (8 active, 24 passive),
25 pass, 4 `UNSUPPORTED`, and one camera channel skipped because only CAM1 is
fitted on that unit.

| Case | Opcode | Why it cannot pass |
|---|---|---|
| `CAMERA_CALIBRATE (get)` | `0x35` | Not dispatched. Per-camera alignment calibration is not built; the D4 V1 body has no stored calibration to read back. |
| `FW_BEGIN gate (outside maintenance)` | `0x61` | Dispatched since 0.4.58 and still accepted outside maintenance in 0.4.62 (see D15): the case reports `ERROR`, aborts the session it opened, and passes against the mock, which answers `MAINT_REQUIRED`. Passes on the body once the gate lands. It opens a real `cam1` session first, so the node erases the first 4 KB sector of its inactive OTA slot before the abort. |

`MAINTENANCE enter/exit` (`0x50`) left this table at 0.4.62: both commands are dispatched (D15).

`CAMERA_PREVIEW frame` (`0x34`) left it at 0.4.83. Request `{ "cam": "cam1".."cam4" }`, `cam2` when absent. The reply is one binary frame: a 320x240 JPEG at the finder's quality, at most 12288 B, straight off the node. NACKs: `INVALID_ARGUMENT` (bad `cam`), `BUSY` (a capture, a bench run or an update has the lenses; ask again), `CAM_OFFLINE` (the lens did not answer in 900 ms, or the lens bank was dark and this request woke it), `HARDWARE_ERROR` (the frame came short or three frames ran over the size). It counts as activity: it keeps the panel and the lens bank awake. It does not take the capture lock, so a shutter press during a host's live view is never refused; the capture waits out the frame in flight. Measured on KD4-D121BC, 2026-12-11: 19 to 205 ms a frame.

**There is no streaming viewfinder KDP command.** This entry named
`CAMERA_VIEWFINDER` as "the live viewfinder path"; no such identifier exists in
`packages/kdp/src/protocol/commands.ts`, in
`firmware/components/kdp_core/include/kdp/protocol.h`, or in the dispatcher. The
viewfinder is **body-local**: `firmware/p4/main/viewfinder.c` pumps frames from
one camera over the node link's own `NL_CMD_CAPTURE` and draws them on the
panel. What reaches KDP is a read-only `camera.viewfinder` block in
`GET_CAMERA_INFO` (`{ frames, fpsX10, drops }`, firmware 0.4.18+) plus
`viewfinderFpsX10` — statistics, not pixels. `shoot.viewfinder` in the config
store chooses which camera feeds it. A host cannot start, stop or read the
finder. Since 0.4.83 a host pulls its own frames, one per `CAMERA_PREVIEW`
request (above); the finder's pumps stand aside for that frame. A body before
0.4.83 answers `UNSUPPORTED_COMMAND` and Studio says the camera needs an
update.

The remaining three are dispatcher-default NACKs, which is the documented degradation
path, so the run is what a correct 0.4.17 body looks like. A fifth status —
`error`, not `unsupported` — is a regression signal and not expected here: an
`UNSUPPORTED` case whose opcode is on the table above is an expected gap, and
anything else at those four names is new.

`CAMERA_TEST (CAM2)` used to report `ERROR — Camera node not connected` on a
one-camera bench unit. That was the hardware being honest, so the per-camera
cases now skip and name the channel (`camMissing` in `conformance.ts`, fed by
`GET_CAMERA_INFO`); an unfitted camera is not a firmware failure and must not
be printed as one. `CAMERA_PREVIEW frame` aims at the first fitted channel
instead of at CAM2 by name — the opcode is what it is testing, and on a
one-camera unit the hardcoded channel hid the `UNSUPPORTED_COMMAND` answer
behind "CAM2 is offline". `CAMERA_CAPTURE timing-test` skips on a body that
advertises `vsyncTelemetry` with fewer than four channels fitted: a spread
across four cameras cannot be measured with three, and 0.4.17 reports
`vsyncTelemetry: false` and takes the refusal branch whatever is populated.

`GET_RECIPES` left this list at 0.4.8 and a `GET_SOUNDS` case joined the suite
beside it; both are read-only, so both stay `active: false` — the flag marks a
case that changes device state, not a case that is switched on.

### D18 — `SET_RECIPE` takes a `cam`, and the two families that left D17

Firmware 0.4.8 implements the ten looks and sounds commands with the request
and response shapes `MockKinoDevice.ts` has always answered, so nothing on the
wire changed for a host that was already speaking to the mock. Four things are
decided here rather than inherited.

**`SET_RECIPE` gains an optional `cam`.** `SetRecipeRequest` in `types.ts` is
`{ id, cam? }` where `cam` is `CamId | 'all'`. Absence is the original
behaviour and not a default to be filled in: no `cam` writes
`wiggle.recipeId`, `"cam1"`..`"cam4"` write `quad.slots.<cam>.recipeId`, and
`"all"` writes all four slots and wiggle. The reply is
`{ ok: true, id, cam }`, echoing `cam` as sent so a host can see which target
was written. An unknown `id` — checked against factory and custom together —
is `NOT_FOUND` rather than stored; a config naming a look the device does not
have is how a slot ends up rendering as the wrong picture at import. A `cam`
that is neither a camera nor `all` is `INVALID_ARGUMENT`. `DELETE_RECIPE` of an
id the camera does not hold is `NOT_FOUND`. `NOT_FOUND` means the document is
not on the card. A delete that fails for any other reason — a card gone
read-only, a pulled card, an I/O error — is `STORAGE_ERROR` naming the errno
(firmware **0.4.10**), because the look is still there and a host told
`NOT_FOUND` would drop it from its list and see it return at the next
`GET_RECIPES`. A malformed id is `BAD_REQUEST`;
the mock answers `{ ok: true }` to any delete, and the firmware is the one to
follow — a retry after a lost ACK sees `NOT_FOUND` and knows the first delete
landed. Firmware older than
0.4.8 ignores the field, so a host that needs a per-slot write on an older
body sends `SET_CONFIG` instead.

**`SOUND_END` may NACK `BAD_FORMAT`.** The mock checks length only, and length
is not a format: it accepts any 44-byte-or-larger blob and stores it. Firmware
parses the RIFF/WAVE header and refuses anything that is not PCM, mono,
16-bit, 16 kHz, because the playback path has one sample rate and no
converter, and a clip that fails there fails at a shutter press rather than at
upload. This is a firmware code the mock does not raise; a host must handle
it, and the mock cannot be used to prove it never happens.

**The factory looks are one document with two copies, and they have to be
equal.** `firmware/p4/main/factory_recipes.json` is compiled into the P4
image; `packages/test-fixtures/src/factoryRecipes.ts` `FACTORY_RECIPES` is
what Studio and every test read. Neither is normative alone.
`packages/test-fixtures/tests/factoryRecipeParity.test.ts` compares them id by
id — eleven entries, `factory: true` on each, deep equality, order-insensitive
— so editing one and not the other is a red test. Without it the difference
would show as a picture on the bench that is not the picture in the app, which
is not a failure anything reports.

**Card paths.** Custom looks are `/sdcard/KINO/RECIPES/<id>.json`, custom
clips `/sdcard/KINO/SOUNDS/<id>.wav` with a sidecar for name and duration. An
upload is written to a temporary file and renamed at the end, so a power cut
mid-transfer leaves nothing half-written rather than a truncated look the
validator would then have to reject on every boot. Limits are the mock's:
eight custom clips, 128 KB each, 8192-byte chunks. Sound ids match
`^snd-[a-z0-9-]{1,19}$`; look ids are whatever `validateDeviceRecipe`
accepts (`^[a-z0-9][a-z0-9-]{0,47}$`), because the firmware validator mirrors
that function rather than restating it.

**What none of this does.** The camera stores and selects a look. It does not
apply one: no capture block reaches a sensor register, and a look is still
applied at import. `wiggle.recipeId` defaults to `party-neg`, which is the
mock's default and now the firmware's.

> **Superseded in part by [D19](#d19--nl_cmd_sensor-and-the-settings-that-finally-do-something)
> (firmware 0.4.9).** "No capture block reaches a sensor register" was true of 0.4.8 and is not true
> now: `NL_CMD_SENSOR` carries exposure bias, gain ceiling, denoise, sharpness and quality to the
> node, which clamps them and reports back what it set. What survives unchanged is the rest of the
> sentence — grading is still applied at import, and the sensor knobs a look can move are the five
> the driver exposes, not the look's colour science.

**`SOUND_BEGIN` validates the id and bounds the name.** The id must match
`^snd-[a-z0-9-]{1,19}$` (`BAD_ID`) because it becomes a path under
`/sdcard/KINO/SOUNDS`. The name is 1..32 characters (`SOUND_NAME_MAX` in
`types.ts`) and a longer one is `BAD_NAME`, not a truncation: a silently
shortened name returns on the next `GET_SOUNDS` as a clip the host did not
upload, and the host cannot tell that from a name it got wrong itself. The
mock enforced neither and now enforces both.

### D19 — `NL_CMD_SENSOR`, and the settings that finally do something

Firmware 0.4.9 changes no KDP command and no KDP payload. Everything here is
either behaviour behind a field that was already on the wire, or traffic on the
node link, which is not KDP and is not part of the host contract. A host that
was speaking to 0.4.8 needs no change to speak to 0.4.9; what changes is that
seven settings it could already write stop being decoration.

**`NL_CMD_SENSOR` (`0x15`) is a node-link command, not a KDP one.** Request
`{aeLevel?, gainCeiling?, denoise?, sharpness?, quality?}` — every field
optional, absence meaning "leave that knob alone", which is what the P4's
change-only cache depends on — reply
`{ok, applied:{…}}`. The node clamps each value to the driver's range and
reports what it set, not what it was asked for; `NL_CMD_STATUS` carries the
last applied set so a bench can read the sensor's state without taking a
photograph. The numbering is the node link's own and has no relationship to
the KDP command ids — `0x15` is `MEDIA_LIST` over KDP and means nothing here.

**The merge order is fixed and has three steps.** Before each capture the P4
builds one sensor request per camera: the mode's own defaults first, then the
active look's capture block (`jpegQuality`, `exposureBias`, `gainLimit`,
`denoise`, `sharpness`) where the look sets one, then — in QUAD only — that
slot's `exposureBias` and `gain` from `quad.slots.camN`. The slot wins because
it is the per-camera control and the look is the shared one; a look that sets
nothing changes nothing rather than resetting to a default. WIGGLE has no
slots, so the wiggle look's capture block is the last word there.

**The mappings are lossy in one direction and say so.** `exposureBias` is an EV
in `-2..+2` with one decimal; `set_ae_level()` takes an integer `-2..2`, so the
EV is rounded to the nearest step and -1.5 EV and -1.4 EV reach the same
sensor. `gain` is `auto` / `low` / `high`: `auto` leaves AGC untouched, `low`
sets a gain ceiling of 4x, `high` sets 32x. Both mappings are pure C and
host-tested; neither is applied on the P4's side of the link, so what a
photograph got is what the node reported back.

**`META.JSON` records what was applied, per frame.** Each entry in `frames[]`
gains an optional `sensor` object — `{aeLevel, gainCeiling, denoise,
sharpness, quality?}` — holding the node's echoed values. `quality` is on the
sensor's own 5..63 scale, not the 60..95 wire percentage; D12 is the conversion
and it happens before the link, not after. `quality` is the one field that
records what the frame was ENCODED at rather than what a sensor apply echoed:
`NL_CMD_CAPTURE` writes that register too when the request carries the field,
and so does every viewfinder frame, so the value META carries is the value the
register held at the exposure — the node's echo when `NL_CMD_SENSOR` still owns
it, otherwise the quality this capture's own command sent, after the node's
5..63 clamp.

**Since then, on the node link.** None of this is KDP. `NL_CMD_SENSOR` takes
an optional `loop` (0.4.68, #263): `{exposure, gain, awbR?, awbG?, awbB?}`
freezes the sensor's exposure, gain and white-balance loops on those raw
OV3660 registers, `null` lets them go, and the reply and `NL_CMD_STATUS` carry
the registers read back as `loop`. The body copies one node's loops into all
four before a trigger. `NL_CMD_CAPTURE` takes an optional `pll` (0.4.73, #272),
the sensor's PLL multiplier for a preview size; a photograph ignores it. A
`CAPTURE` can be refused `FRAME_DISCARDED` (0.4.74, #274): frames came and none
was whole inside the node's budget, the node has gone coarser, and a second
`CAPTURE` is worth sending. `firmware/components/node_link/include/node_link/node_link.h`
is the reference for all three.

**Known deviation, #274: `quality` can understate the encoding.** While a
scene's photographs run near the node's 1 MiB frame buffer the node encodes up
to 20 sensor steps coarser than the quality asked for, and `applied.quality`,
and so `META.JSON`, go on naming the quality asked. The step is in the node's
log only. The sentence above about "the value the register held at the
exposure" holds only while the step is 0. Reporting the step needs a field on
the node link.

**A sensor failure never blocks a capture.** A NACK, a clamp the P4 did not
expect, or a timeout on `NL_CMD_SENSOR` is logged and the trigger goes out
anyway. The frame's `sensor` object then records the sensor's STANDING values
— the last apply that camera accepted — because the sensor really does still
hold them, and recording them beats recording nothing.

The exception is `quality`, and the reason is the preview. The viewfinder has no
sensor command of its own: each preview frame is an `NL_CMD_CAPTURE` carrying
the finder's own quality, which the node applies before it exposes. So a preview
between two photographs leaves the preview's value standing, the P4's
change-only cache forgets its quality for that camera and re-sends it before the
next trigger, and if that send fails the frame records the quality its own
CAPTURE carried instead of the look's. Firmware 0.4.9 did neither: the second
and later captures after a preview were encoded at preview quality while META
reported the look's, and it never self-healed. Fixed in **0.4.10**.

The object is absent
only when nothing has ever been applied to that camera since its node booted,
or on firmware older than 0.4.9; neither means the frame is bad. The
alternative — refusing the capture over a settings write — is the wrong trade
in a camera.

**What still does not happen.** The rest of a look — contrast, saturation,
temperature, and the other grading fields — stays Studio's at import. No
grading runs on the camera. `colorMode: 'mono'` is still not applied on the
body: the slot stores it, `META.JSON` carries it, and the mono conversion
happens at import as it always has. That is a product decision still open, not
an oversight.

**`capabilities.brightnessControl`.** Optional boolean, `false` on D4-V1 for
the reason D11 already records: the backlight is on a plain GPIO and the only
states are lit and dark. It exists so a host can grey the slider honestly
instead of offering a control that writes a value nothing reads. Firmware older
than 0.4.9 omits the flag, and a host must read absence as "unstated", not as
"no" — Studio's `supports()` leaves the control live on a missing flag and
disables it only on an explicit `false`.

**`body.name`.** A string, 0..24 characters, default `""`, written with
`SET_CONFIG` like every other body field and shown on the body's About screen.
`config.device` is the serial and remains the identifier; this is the name a
person gives the unit. It is optional in `BodyConfig` because a `GET_CONFIG`
from a body older than 0.4.9 returns a `body` block without it; absent and `""`
mean the same thing.


### D20 — `CaptureFile.sha256` and `CaptureInfo.meta` are omitted by MEDIA_INFO

`CaptureFile` typed `sha256: string` and `CaptureInfo` typed `meta` as a required object. The P4
never sends the first and does not always send the second, so every `MEDIA_INFO` reply from real
firmware was a lie the compiler endorsed — the same shape as D10, and the same outcome: Studio's
`file.sha256.toLowerCase()` and `info.meta.batteryV.toFixed(2)` compiled clean and threw on the
first capture off a real card.

**Resolved in the type, 2026-09-01.** Both are optional now. The behaviour they describe is not a
bug and does not change:

| Field | 0.1.0+ | Why |
|---|---|---|
| `files[].sha256` | always absent | Hashing four multi-megabyte JPEGs on request blocks the KDP link for seconds. The key is omitted rather than filled with a wrong or empty digest — see the comment at `handle_media_info` in `firmware/p4/main/kdp_server.c`. |
| `meta` | absent when the capture's `META.JSON` did not parse | The handler attaches the block only when it read one (`if (meta)`). A folder written by a body that lost power mid-write, or assembled by hand, has frames and no document. |

`meta.pivot` is optional and additive: from 0.4.73 the body folds the document's top-level `pivot` block
(`{ x, y }`, fractions of the aiming lens's frame, set by `MEDIA_PIVOT`) into `meta` when it is there. Absent
means pin the face when one is found, else the centre; a host must never invent one.

A host must therefore:

- treat a missing digest as **unverified**, never as verified. `downloadCaptureFile` in Studio
  returns `{ data, verified }` and checks the bytes only against a digest that arrived; the
  inspector's TRANSFER CHECK row and the tether notice say which of the two happened. A download
  refused for want of a digest would make the gallery unusable on every shipped body, and a
  download called verified without one is worse than the crash it replaced.
- print a dash and the reason for every row `meta` would have filled. `0` there is not a neutral
  value: it reads as a simultaneous trigger and a flat cell.
- accept a `META.JSON` with neither field. Studio's folder import required both and reported the
  metadata of every tethered capture as unreadable; a malformed digest is still rejected, because a
  wrong digest is worse than none.

Verifying a transfer needs a digest the body can afford to produce — a CRC over the file as it is
read, or a digest computed once at capture and stored in `META.JSON`. Neither exists yet, and
neither is a protocol change: `sha256` stays optional and starts arriving when something computes it.

The reference device omitted nothing, which is why no test caught this. `scenarios.mediaInfoAsShipped`
answers `MEDIA_INFO` the way the firmware does — no digests, no `meta`, and `META.JSON` refused on
`MEDIA_READ` so the two agree.

## Decided — was "firmware team decision required"

Issue #5 closed the six open questions this section used to list. They were open because physical
firmware cannot guess them, and a bench is a bad place to discover a design question. Each decision
below is now source: `commands.ts`, `types.ts`, `packet.ts` and the reference device implement it,
and a test pins it.

Three of the six are ratifications rather than inventions. Where the client, the reference device
and the P4 dispatcher already agreed on a behavior, the decision is to keep that behavior and forbid
firmware from being stricter — changing it would break a host that is entitled to the old one.

1. **`STATUS` (0x81) and `FW_PROGRESS` (0x82) — reserved, not emitted.** Neither has a producer or a
   consumer, and neither is on the 1B path: firmware update is gated behind `xiaoProxyUpdate`, which
   0.1.x reports `false`. A 0.x device **must not** emit either id. The shape stays undefined on
   purpose — defining it now would be guessing at a payload for a feature whose flow does not exist,
   and a wrong guess is worse than a gap. When the update path lands, `FW_PROGRESS` takes the shape
   `FwStatusResponse` already has, and that is the moment to write it down. The host drops unknown
   events, so a stray one is survivable but out of contract.
2. **Sequence-ID wraparound — wrap to 1, never to 0.** `nextSeq()` in `packet.ts` is the rule, and
   firmware mirrors that one function. Sequence 0 is the events' sentinel; a uint32 counter left to
   overflow naturally would start minting requests that look like events to anything reading the
   field literally. No session runs long enough to reach it, which is exactly why both sides have to
   agree in advance instead of meeting the overflow separately.
3. **HELLO is not mandatory — and firmware must not make it so.** The client does not enforce
   ordering, the reference device answers any command without one, and `kdp_server.c` dispatches
   without checking. Three implementations already agree; a stricter firmware would reject hosts that
   are within contract. HELLO stays the only way to obtain a `sessionId`, and commands that need
   session state (sound upload, firmware sessions) keep answering `NO_SESSION` — that is a
   per-command precondition, not a connection-wide one. Because there is no such thing as a rejected
   pre-HELLO command, no rejection code is needed.
4. **Binary media resume — offset restart is the whole mechanism.** 04§10 asked for per-chunk CRC and
   a completion hash. The per-chunk CRC is the frame CRC, which already covers every byte of every
   chunk and is checked before the payload is handed up. There is no completion hash in v1: `MEDIA_INFO`
   carries the size, a short read is visible without one, and hashing a 4 MB JPEG on the P4 costs
   more than it proves. Resume is "ask for a different offset", and firmware must serve any valid
   offset into a file it listed.
5. **`GET_MODES` (0x20) and `CAMERA_ARM` (0x31) — the reference payloads are now the spec.**
   `GetModesResponse` = `{ modes: ShootMode[] }` and `CameraArmResponse` = `{ ok, armWindowMs }` live
   in `types.ts`, and the reference device is typed against them. `armWindowMs` is not optional: with
   no CAMERA_DISARM, the window is the only thing that tells a host when the sensors fall back to
   `ready`. Neither command is in the 1B set, so 0.1.x NACKs both `UNSUPPORTED_COMMAND` — the payload
   is decided for the firmware that implements them, not smuggled into this one.
6. **`JOB_PROGRESS` for a job this session never started — sanctioned, but only after a reconnect.**
   A host that reconnects mid-job legitimately receives progress for a job it did not start, so the
   client's bounded orphan map is contract, not tolerance. What a device must not do is invent jobs:
   every `jobId` it reports has to correspond to work some host asked for. Unbounded orphan traffic
   is a firmware bug, and the host's bound is what keeps it from being a host bug too.

**Compatibility.** None of the six bumps `PROTOCOL_VERSION`. Four are documentation of behavior that
already shipped, one adds response types for commands no 0.1.x device answers, and the wrap rule is
unreachable in any real session. KDP stays at **1** for all of 0.x, and `versions.json` keeps
`protocol.kdp: 1`. New behavior goes behind a capability flag; the version byte changes only when the
framing or an existing payload's meaning does.

### D21 — `GET_MODES` answered a shape this file never described, and lied about availability

Two defects in one reply, found on 2026-09-01 by the first run of the
conformance suite against real hardware (KD4-D121BC, P4 0.4.17) — the suite
was browser-only until issue #155 gave it a terminal runner, so nothing had
compared this reply to the contract since the capture pipeline shipped.

**The shape.** `GetModesResponse` (now in `packages/kdp/src/protocol/types/config.ts`)
declared `{ modes: ShootMode[] }`, a bare array of strings. The P4 has answered
`{ active, modes: [{ id, name, available, unavailableReason }] }` since 0.3.0.
Nothing caught it: `MockKinoDevice` matched the stale type, so every test
passed, and the only reader was the conformance case, which failed with
`MODES: missing wiggle` the first time it met a real camera. **Resolved by
widening the type to the shape the firmware sends** — the richer form carries
the availability, which is the point — and by making the mock answer it too.

**The lie.** `available` and `unavailableReason` were compile-time constants:
`false` and `"No capture pipeline in this build"`, a string from the M1B era
that nobody revisited when capture landed. Measured in a single conformance
run: `GET_MODES` reported both modes unavailable for want of a capture
pipeline, and eleven cases later `CAMERA_CAPTURE` stored `CAP_000629`,
1 frame, `complete`, in 2980 ms. Every host asking this camera what it could
do was told it could not shoot.

**From firmware 0.4.18** both fields are derived from the predicate
`capture_fire()` itself uses, in its order — a mounted card first, then a
camera node that answered — so `available: true` means a capture requested at
that instant would be taken. `unavailableReason` is `null` when available and
always present. `SD_FULL` and `BUSY` are deliberately excluded: the first is
arithmetic about a capture nobody has requested, the second is a sample of a
state `capture_request()` re-checks, and either would make the field flicker.

**Both modes report identically, and that is the truth rather than the old
shortcut.** `capture_fire()` never consults the mode when deciding whether it
may shoot — only which look and exposure to send each sensor. A quad with one
camera stores one frame and commits `complete`. Availability is a property of
the body, not of the mode. Advertising "quad needs four cameras" would be the
same class of lie pointing the other way; a host that wants the pane count
reads `GET_CAMERA_INFO`.

`active` remains a stored selection that survives a reboot and may name an
unavailable mode. That pair is coherent — it is what the camera will shoot
once the reason clears — and the conformance case now asserts the coherence
in both directions.

### D22 — two additive fields the camera now reports about itself

Firmware 0.4.18, both optional, both absent on older bodies.

`GET_CAMERA_INFO` / `CAMERA_STATUS` gain `camera.viewfinder`
(`frames`, `fpsX10`, `drops` keyed by reason and cumulative for the session).
A preview frame the finder refused used to vanish silently, which made a
refused frame indistinguishable from a slow camera. `noLink` is counted and
never logged, because three channels are unwired on a V1 body and logging
them would flood the ring it exists to protect.

`GET_RUNTIME_STATS` gains `ui` (`passes`, `lastPassAgeMs`, `stalled`). There
is no watchdog on the display task, so a wedged UI was invisible to a host —
every other field answers from the KDP task and looks healthy. `stalled` is
not derived from the age: a loop that turns over without presenting has a
healthy age and a frozen panel, and separating those two is the point.

Both replace the same firmware's previous diagnostic, a once-a-second
`ui ... STALLED` klog line that fired on every idle screen and evicted real
evidence from a fixed-size ring. It now reports on the edge only, and only
when a frame was actually owed.

### D23 — `frameIndex` is the camera slot, and a capture's frames may be sparse

Firmware 0.4.29 (#164). `docs/roll/ROLL_DEVICE_CONTRACT.md` said original
frames carry `frameIndex` 1..N contiguous. The capture path never promised
that: a grouped capture stores the frames of the cameras that answered,
named by camera (`C3.JPG` is camera 3), and META.JSON's `frames` lists
exactly those, with `frameCount` their number. With camera 2 dark the set is
frames 1, 3 and 4 and `frameCount` is 3.

The Roll queue used to enumerate 1..`frameCount` from a count, so that set
was asked for `C2.JPG` until it parked (bench 2026-09-03, CAP_000263). It now
carries the camera list in `UPLOAD.JSON` (`frameSlots`, beside `frameDone`,
both positional and read together), takes it from the capture report at the
shutter and from META.JSON's `frames` at reconciliation, and never from a
count or a scan of the card. On the wire `frameIndex` is the camera slot;
the server's identity `captureUuid + role + frameIndex` and its
`alreadyComplete` replay are unchanged, and it accepts any positive
`frameIndex`. Records written before 0.4.29 have no `frameSlots`; the
reconciler adopts the list from META (an old `frameDone[i]` meant camera
i+1 and is read that way) and rewrites the record. A META with no usable
frame list parks the job with the reason, rather than guessing.

### D24 — the node reports the shared sync edge, and `META.JSON` frames carry it

Firmware 0.4.30 (#165). Additive, measurement only. `NL_CMD_CAPTURE`'s reply
gains `syncSeq` (rising edges the node has counted on `SYNC_IN` since its
boot - the generation id), and `syncEdgeUs`, `syncToCmdUs`, `syncToFrameUs`,
each null until that node has ever seen an edge. `NL_CMD_HELLO` and
`NL_CMD_STATUS` gain `syncSeq` and `syncInput`. All values are that node's own
`esp_timer` microseconds and share no epoch with the P4 or with another node;
only `syncToFrameUs = frameStartUs - syncEdgeUs` is comparable across nodes,
because every node measures its own frame against the same physical pulse.

`kino.capture` frame entries gain `syncClass` (`ok` | `unverified` |
`stale-generation` | `none`), `syncSeq`, `syncEdgeUs`, `syncToCmdUs`,
`syncToFrameUs` and `frameBeforeEdge`, the last four null when the node
reported no edge. A reader that ignores them still gets a valid
`kino.capture`. `frameBeforeEdge` true means the returned frame's DMA arm
preceded the pulse, which is the expected case with a free-running sensor and
marks the frame stale for timing purposes.

None of this is exposure timing. `timing.gpioTriggerSkewUs`,
`vsyncPhaseSkewUs` and `effectiveExposureSkewUs` stay null with their
`unavailableReason`, and `vsyncTelemetry` stays false: the edge is a common
time reference for frame-start measurement, not a trigger, and a rolling
shutter integrates per row where this firmware cannot observe.

### D25 — `body.hand` and `body.firstRunSeen` are firmware-only config keys

Firmware 0.4.58 (#177). `BodyConfig` in `packages/kdp/src/protocol/types/config.ts`
does not declare it, and `kino.device-config` (`packages/schemas/src/config.ts`)
passes unknown keys through, so it travels in `GET_CONFIG` / `SET_CONFIG`
untyped. Value `"right"` (default) or `"left"`: which hand holds the body, which
is the side the on-device UI puts its chrome on (`firmware/p4/main/ui.c`,
`from_hand()`). Studio shows no control for it. `body.hand` is written into
`default_config()` so a fresh camera reports it; an older stored envelope reads
as `right` through the accessor's fallback. Promote it into `BodyConfig` when a
Studio control exists.

`body.firstRunSeen` (0.4.58) is the same kind of key: `false` until the
 first
boot's note has been shown once, then `true`; the UI writes it, nothing reads
it but the UI. `body.lastVersion` (0.4.58, #190) is the same kind: the firmware
version the body last booted, so the first boot after an update shows one
UPDATED note. Not a setting; Studio shows no control for it.

### D26 — `shoot.finder` is a firmware-only config key, and `META.JSON` may carry a `pivot`

Firmware 0.4.73 (#272). `shoot.finder` is the finder's view on the body's own
screen: `"one"` (default; the aiming lens the width of the glass, with the
window the next photograph will be pinned on and a depth word), `"four"` (the
four panes), or `"live"` (the four lenses played as a wigglegram off the live
measurement, with the numbers: the debug view). Cycled by the VIEW button on
the finder; it travels through `GET_CONFIG` / `SET_CONFIG` untyped like D25,
and Studio shows no control for it. `META.JSON`'s optional `pivot` block
(`{x, y}`, fractions of the aiming lens's frame) is where the wigglegram is
pinned: written by a tap on the body's PHOTO screen and by `MEDIA_PIVOT`,
read back by the player and by `MEDIA_INFO` (`meta.pivot`). Absent means the
face when one is found, else the centre.

### D27 — `shoot.attachedLight` is a firmware-only config key

`shoot.attachedLight` (boolean, default `false`) is DISPLAY's ATTACHED LIGHT
row: a light fitted to the body that covers or crowds the shutter key. `true`
puts a SHOOT button on the body's finder that fires the shutter the way the
key does; the key keeps working either way. Typed as optional in
`ShootConfig` and in `kino.device-config`'s `shoot` section, which still passes
every other key through. Studio shows no control for it.

### D28 — what `denoise` does on the sensor

Firmware 0.4.89 (#301). No KDP field changes. `denoise` in `wiggle`, in a
look's capture block and in `frames[].sensor` keeps its values; the node
changes what it writes for them on the OV3660:

- `0`: off. Manual denoise, threshold 0.
- `1`: the sensor's automatic denoise, which follows the gain.
- `2`..`8`: the automatic denoise plus an offset of `(level - 1) * 4`.

Before 0.4.89 the node passed the level to the driver's `set_denoise()`, where
`0` left the automatic denoise on and `1` was manual denoise at threshold 0:
none. The config default and five factory looks carried `1`, so they were
photographed with no denoise. The six factory looks that carried `0` carry `1`
from 0.4.89, which is what they were getting. A saved look with `0` now gets
no denoise, as Studio's OFF says.

### D29 — what `CAMERA_FOCUS` does on the OV5640 autofocus module

Firmware 0.4.96 (#319). `CAMERA_FOCUS` (0x37) is dispatched. It answers
`UNSUPPORTED_COMMAND` until a lens with a focus drive has answered; the three
focus capabilities appear in `GET_CAPABILITIES` at the same moment and stay
for that boot, so a host that asks while the lens bank sleeps keeps them.

- `wiggle.focusMode` defaults to `party-fixed`, and an unknown value means
  `party-fixed`.
- `party-auto` does not search before the trigger. One search takes 4.1 to
  4.3 s in room light. The lenses search after each shot and after the bank
  wakes, and all are parked on the median of the positions found. A press
  during a search ends it and shoots at the last median.
- Since 2026-12-29 the lenses agree on a subject after a search. Lenses
  whose results lie within 70 (of 255) of each other are on one subject and
  each is held on its own result, so `vcmPosition` differs between them
  after one `trigger`. The subject is the largest such group; of two groups
  the same size, the nearer one. A lens outside it, or one that found
  nothing, is parked on the group's median.
- `trigger` runs one search now and holds the result (`lock` with
  `locked: false` lets it go). Each lens in `cams` carries `foundAt`, where
  its own search stopped, beside `vcmPosition`, where it was parked. A lens
  whose search found nothing reports `state: "failed"` and is parked with the
  others.
- `vcmPosition` is the lens drive divided by 4 (the drive is ten bits).
  `estimatedDistanceM` is always `null`: nobody has measured drive against
  distance on this module.
- `store-fixed` writes `body.focus.camN`, a firmware-only config key, not
  `calibration.cams[].focusPosition`. After `trigger`s it stores, per lens,
  the median of what that lens's own searches found (the last 8 at most),
  not the shared position the lens was parked on; `lock` with
  `locked: false`, `mode` and a `set` on the lens start that record again.
  With no `trigger` behind it, it stores where each lens stands.
- A capture's focus is in the `CAMERA_CAPTURE` reply under `bench.focus`
  (`ms`, `searched`, `found`, `position[]`). `META.JSON` carries none: its
  schema is versioned and has no field for it.
- The lens the finder is on cannot search while it serves the finder: the
  sensor's focus processor does not run on a finder frame size. A search
  moves that lens to the photograph's size for its length, and the body
  holds the finder still for as long: about 4 s after each shot in
  `party-auto`.
- A position held for a host (`trigger`, `set`) is what the next capture
  shoots at in every focus mode, until `lock` with `locked: false`.
- `store-fixed` after `trigger`s leaves out a lens none of the searches
  found a focus for, unless it was placed with `set`.

### D30 — `body.lensHotC`, firmware-only

`body.lensHotC` is the lens temperature, in C, at which the body raises
"A lens is hot" on STATUS and `LENS HOT` in the header: 65 by default, held
to 30..80, and 0 for no warning. The reading is each node's own die sensor
(`tempC` in its STATUS, `tempC.cams` in `GET_RUNTIME_STATS`), which sits on
the board under the camera head and is not the sensor's own temperature. A
lens clears 5 C under the line. The key is not in the portable settings
schema; Studio passes it through untouched. One lens over the line slows
nothing and switches nothing off.

Two or more over it stop the camera: the panel shows the red `TOO HOT`
screen, the lens bank's power is cut in 60 s rounds until every lens that
answers reads 5 C or more under the line, input is ignored, and
`CAMERA_CAPTURE` answers `BUSY` "The lenses are cooling. Wait." While the
bank is off `cameraBankPowered` is false and each entry of `tempC.cams` is
`null`. 0 turns this off with the warning.

### D31 — `body.shutterMaxMs`, firmware-only

`body.shutterMaxMs` is the longest exposure a photograph may use, in ms:
20..200, and 0 (the default) for the frame's own limit, 1770 lines or about
157 ms at 2048x1536. The body sends it to each node as `shutterMaxMs` on
`NL_CMD_SENSOR`; an OV5640 node lowers the exposure loop's ceiling and band
count for photo frames and trades the exposure in use against gain at once.
The loop works in whole flicker bands of 295 lines, about 26 ms, so between
presses the exposure in use is the multiple of that at or under the limit,
and with the gain at its ceiling the picture is darker, not noisier.
A finder frame is not limited. An OV3660 node ignores it. The key is not in
the portable settings schema and the value is not written to `META.JSON`;
Studio passes the key through untouched.

### D32 — `body.calibration.camN.rot`, firmware-only

`body.calibration.cam1` to `cam4` may carry `rot`: the turn, in degrees and
clockwise positive, that straightens that lens's photograph about its middle.
Absent is 0, and a value past the alignment plan's own limit
(`PURE_ALIGN_MAX_ROT_DEG`) is ignored. The camera does not measure it: its
search finds shifts only, so a host that measured the angle writes it. A new
calibration from the camera writes `x` and `y` and leaves `rot` as it was. It
is applied when a wiggle plays on the panel; the stored JPEGs are untouched,
`META.JSON` does not carry it, and the Roll's renders do not use it.
