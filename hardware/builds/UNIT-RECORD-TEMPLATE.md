# Unit record: KD4-______

Copy this file to `builds/<serial>.md`. Fill it at the bench, in the order of [`../PRODUCTION.md`](../PRODUCTION.md). Leave nothing blank: write `not done` and why.

## Identity

| Field | Value |
|---|---|
| Serial (`serial` from `GET_DEVICE_INFO`) | |
| Build date | |
| Builder | |
| Hardware revision | D4-V1, D1 stack |
| Hardware design package (`../manifest.json`) | |
| Carrier board serial (S/N box) | |
| Carrier JLC order number (bottom silk) | |
| LED resistors swapped by hand to 10k / 10k / 4.7k (ECN-0010) | yes / no |
| JP1001 | closed / open |
| J1001 | empty / wired to: |
| Power source | USB-C 5 V / battery: |
| microSD card | |
| Body: cut number, print date, materials | |

## Nodes

| Position | MAC address | First flash done | Firmware after step 5 |
|---|---|---|---|
| CAM 1 | | | |
| CAM 2 | | | |
| CAM 3 | | | |
| CAM 4 | | | |

## Parts that are not yet fixed in the BOM

| Part | What was fitted |
|---|---|
| Standoffs: material, length, supplier | |
| Insert top to carrier back, socket home (7.7 mm expected) | mm |
| Stack screws | |
| Shutter switch: marking or part number | |
| Shutter lead: length, wire gauge | |
| Foam: material, supplier | |

## Test record

| Step | Result | Reading or note |
|---|---|---|
| 1. Power check, carrier alone | pass / fail | |
| 2. P4 flashed | pass / fail | firmware version: |
| 3. Four nodes flashed | pass / fail | |
| 4. Stack and power: LEDs, four 5 V pads | pass / fail | |
| 5. Versions and identity | pass / fail | `p4Firmware`: ; `cameraFirmware`: |
| 6. One node update through the body | pass / fail | target: |
| 7. Memory gate | pass / fail | DMA block KB: ; internal free KB: |
| 8. Capture test, 10 host captures | pass / fail | summary line: |
| 8. Physical shutter, three presses | pass / fail | |
| 9. Link statistics | pass / fail | see below |
| 10. Card | pass / fail | `freeMB`: ; bench: |
| 11. Pictures: upright, order, focus | pass / fail | |
| 12. In the body: cover, shutter, USB | pass / fail / no body | |

Link statistics after the capture test:

| Node | `connected` | `baud` | `rxFrames` | `crcErrors` | `timeouts` | `retries` | `decoderResyncs` |
|---|---|---:|---:|---:|---:|---:|---:|
| cam1 | | | | | | | |
| cam2 | | | | | | | |
| cam3 | | | | | | | |
| cam4 | | | | | | | |

## Faults and rework

| Date | What failed | What fixed it |
|---|---|---|
| | | |

## Release

| Field | Value |
|---|---|
| Every step passed | yes / no |
| Open items accepted for this unit (OPEN numbers from `../README.md`) | |
| Signed off by, date | |
