# Unit record: KD4-D121BC

Copied from [`UNIT-RECORD-TEMPLATE.md`](UNIT-RECORD-TEMPLATE.md) on 2026-12-10 and filled from the repository's records, not at the bench. The unit was built before [`../PRODUCTION.md`](../PRODUCTION.md) existed, so most steps were not run in that form. Sources: [`../../firmware/HARDWARE_VALIDATION.md`](../../firmware/HARDWARE_VALIDATION.md), the board README's [bring-up record](../pcb/kino-d4-dev-carrier/README.md#bring-up-record), [ECN-0010](../changes/ECN-0010-d1-build-records-and-next-revision.md) and the root [`CHANGELOG.md`](../../CHANGELOG.md).

## Identity

| Field | Value |
|---|---|
| Serial (`serial` from `GET_DEVICE_INFO`) | KD4-D121BC. The P4 module carried this serial before the D1 carrier existed (bench records from 2026-09) |
| Build date | D1 boards in hand 2026-11-27; stacked on the P4 and running since 2026-12-01 |
| Builder | not recorded |
| Hardware revision | D4-V1, D1 stack |
| Hardware design package (`../manifest.json`) | `designVersion` 0.1.10 on 2026-12-10; the package at build time is not recorded |
| Carrier board serial (S/N box) | not recorded |
| Carrier JLC order number (bottom silk) | not recorded. JLC order placed 2026-11-19 |
| LED resistors swapped by hand to 10k / 10k / 4.7k (ECN-0010) | no. No record of a hand swap: as built, R1002 1k, R1003 470 ohm, R1004 1k |
| JP1001 | closed |
| J1001 | empty |
| Power source | USB-C 5 V on the carrier's J1000. On 2026-12-01 the P4 also ran from its own USB-C, kept apart by U1001 |
| microSD card | not recorded for this unit. `../BOM-D1-STACK.csv` lists a SanDisk Ultra 32 GB |
| Body: cut number, print date, materials | no body. No complete body is recorded as assembled (OPEN-07) |

## Nodes

| Position | MAC address | First flash done | Firmware after step 5 |
|---|---|---|---|
| CAM 1 | not recorded | yes, date not recorded | 0.4.79 |
| CAM 2 | not recorded | yes, date not recorded | 0.4.79 |
| CAM 3 | not recorded | yes, date not recorded | 0.4.79 |
| CAM 4 | not recorded | yes, date not recorded | 0.4.79 |

All four take updates over the link, so all four are on the two-slot table. On the carrier the sensor image is upside down and not mirrored: the correction is vflip alone. CAM 1 sits at the shooter's right.

## Parts that are not yet fixed in the BOM

| Part | What was fitted |
|---|---|
| Standoffs: material, length, supplier | 8 mm male-female M2 from the bench set; material and supplier not recorded (OPEN-04) |
| Insert top to carrier back, socket home (7.7 mm expected) | not recorded |
| Stack screws | four plastic M2 screws on the bare bench stack; length not recorded |
| Shutter switch: marking or part number | not recorded (OPEN-02) |
| Shutter lead: length, wire gauge | not recorded (OPEN-03) |
| Foam: material, supplier | none fitted: no body |

## Test record

| Step | Result | Reading or note |
|---|---|---|
| 1. Power check, carrier alone | not done | No record of the step on its own. PWR on with 5 V in, 2026-11-27 |
| 2. P4 flashed | pass | firmware version: 0.4.79, `firmware/p4/build-radio`, esptool `write-flash` of `otadata` and app, 2026-12-10 |
| 3. Four nodes flashed | pass | first flash dates not recorded; all four update over the link |
| 4. Stack and power: LEDs, four 5 V pads | not done | PWR and CAM lit, the bank powers the nodes (2026-12-01). Pad voltages not recorded |
| 5. Versions and identity | pass | `p4Firmware`: 0.4.79; `cameraFirmware`: 0.4.79 x 4 |
| 6. One node update through the body | pass | target: three nodes in turn on 0.4.64 (2026-12-01), each back and lifted to 3 Mbaud |
| 7. Memory gate | not done on 0.4.79 | DMA block KB: 23 to 31; internal free KB: 76 (0.4.66, 2026-12-01) |
| 8. Capture test, 10 host captures | not done as written | summary line: none. In its place, 2026-12-10 on 0.4.79: 24 of 24 sets 4 of 4 with the shot 1.5 s and 4.5 s after a restart; MEDIA meta `totalMs` 3553 to 3953 ms |
| 8. Physical shutter, three presses | not recorded | |
| 9. Link statistics | not done | see below |
| 10. Card | not recorded | `freeMB`: not recorded; bench: not recorded |
| 11. Pictures: upright, order, focus | partial | upright with vflip, CAM 1 at the shooter's right; 36 of 36 frames whole across three node reboots (2026-12-01). Focus not recorded |
| 12. In the body: cover, shutter, USB | no body | |

Link statistics after the capture test:

| Node | `connected` | `baud` | `rxFrames` | `crcErrors` | `timeouts` | `retries` | `decoderResyncs` |
|---|---|---:|---:|---:|---:|---:|---:|
| cam1 | not recorded | 3000000 | not recorded | not recorded | not recorded | not recorded | not recorded |
| cam2 | not recorded | 3000000 | not recorded | not recorded | not recorded | not recorded | not recorded |
| cam3 | not recorded | 3000000 | not recorded | not recorded | not recorded | not recorded | not recorded |
| cam4 | not recorded | 3000000 | not recorded | not recorded | not recorded | not recorded | not recorded |

The baud column is the default link rate since 0.4.78, not a `CAMERA_LINK_STATS` reading after a ten-capture run.

## Faults and rework

| Date | What failed | What fixed it |
|---|---|---|
| 2026-11-27 | Status LEDs too bright, about 3 mA each | Not reworked. Staged for the next carrier revision in ECN-0010 |
| 2026-12-01 | All four nodes silent, every P4 poll timing out at 0 bytes: the LINK footprints were empty, so no node had 5 V | A wire through each LINK header's two holes on the bench; LINK headers and shunts fitted |
| 2026-12-01 | A node that rebooted came up at 921600 while its channel stayed at 3 Mbaud: a dead link | Firmware 0.4.64: resync wherever a node goes silent |
| 2026-12-01 | Camera bank pulse of 400 ms left nodes hung | Firmware: 1500 ms off |
| 2026-12-01 | Short frames after a node reboot, right half blank | Firmware: 130 ms settle gate; 36 of 36 frames whole |
| 2026-12-01 | P4 update over the link: the 3 MB slot erase held the KDP task, the unit answered nothing until a reset over the serial lines | Firmware: erase per chunk, forced restart 3 s after a verified update |
| not recorded, on 0.4.78 | 1 short set in 20 when the shot fired right after a restart | Firmware 0.4.79: the first shot waits up to 8 s for the camera sweep; 24 of 24 sets 4 of 4 |

## Release

| Field | Value |
|---|---|
| Every step passed | no |
| Open items accepted for this unit (OPEN numbers from `../README.md`) | none accepted. Open on this unit: OPEN-01 to OPEN-04, OPEN-07, OPEN-08 |
| Signed off by, date | not signed off |
