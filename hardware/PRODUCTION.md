# D1 stack: flash and test a new unit

For whoever builds a unit of the D1 stack: one Guition P4 module, one dev carrier D1, four XIAO ESP32-S3 Sense nodes. Parts are in [`BOM-D1-STACK.csv`](BOM-D1-STACK.csv). Board bring-up is in the [board README](pcb/kino-d4-dev-carrier/README.md#bring-up). Body assembly is in the [body README](cad/KINO_CARRIER_BODY/README.md).

State of this procedure: written 2026-12-09 from the commands in [`../firmware/README.md`](../firmware/README.md), [`../docs/DEVELOPMENT.md`](../docs/DEVELOPMENT.md) and the bench record in [`../firmware/HARDWARE_VALIDATION.md`](../firmware/HARDWARE_VALIDATION.md). One unit exists, KD4-D121BC. The procedure has not been run end to end on a second unit. The first builder who does corrects this file.

Flash and test before the stack goes into the body. The P4's USB-C ports are not reachable with the shell on.

## What you need

- A PC with this repository, Node.js and `npm ci` done. Commands run from the repository root.
- `esptool.py` or ESP-IDF v5.5.1 on that PC. The Docker build image cannot reach a serial port on Windows or macOS.
- Built images for the version in [`../firmware/VERSION`](../firmware/VERSION): `firmware/p4/build/` and `firmware/camnode/build/`. Build commands are in the firmware README, "Build".
- A 5 V 3 A USB Type-C source for the carrier's J1000, and a USB-C data cable for the P4.
- A microSD card in the P4's slot.
- A multimeter.

`COM8` below stands for the P4's port. Yours differs.

## Rules that cost a bench day when broken

- Never open a node's own COM port on an assembled unit to look at it. Opening the port resets that XIAO. Read the nodes through the P4 (`GET_DEVICE_INFO`, `CAMERA_LINK_STATS`, `GET_LOGS`).
- A node's own USB is for its first flash only. Pull that channel's LINK shunt before the plug goes in. Refit it after. Without the shunt the node has no 5 V from the carrier and does not answer.
- Power down before unstacking the carrier. The J100 socket is not ground-first.
- The rail is 5 V only. No PD or QC source that can raise it.

## 1. Power check, carrier alone

Board README, bring-up step 1. No P4, no XIAOs, 5 V on J1000.

| Check | Pass |
|---|---|
| PWR LED | on |
| CAM and FLT LEDs | off |
| Every camera 5 V pad (TP204, TP304, TP404, TP504) | 0 V |

## 2. Flash the P4

The P4 on its own USB-C, off the carrier or stacked: U1001 keeps the two 5 V sources apart.

A new module has never held this partition table. Erase first, then write the four images, from `firmware/p4/build`:

```
esptool.py --chip esp32p4 -p <port> erase_flash
esptool.py --chip esp32p4 -p <port> write_flash \
  0x2000 bootloader/bootloader.bin \
  0x8000 partition_table/partition-table.bin \
  0xa000 ota_data_initial.bin \
  0x10000 kino-p4.bin
```

Pass: esptool reports every image written and verified, the panel lights after reset, and the unit answers step 5.

The radio (ESP32-C6) is OPEN-06 in [`README.md`](README.md#open-items): the coprocessor image and its flash-size gate were done on KD4-D121BC only. Read [`../firmware/c6/README.md`](../firmware/c6/README.md) before writing C6 flash on another module. A unit without the radio work still captures to the card and talks to Studio over USB.

## 3. First flash of each node

Once per XIAO, over its own USB, before or after it is seated. A factory XIAO is not on the two-slot partition table and refuses an update over the link with `HARDWARE_ERROR`.

Seated on the carrier: pull that channel's LINK shunt, plug the XIAO's USB-C, flash, unplug, refit the shunt. From `firmware/camnode/build`:

```
esptool.py --chip esp32s3 -p <port> write_flash 0x0 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin 0x10000 ota_data_initial.bin 0x20000 kino-camnode.bin
```

Pass: written and verified, four times. All four nodes run the same image. Mark each flashed module.

## 4. Stack and power

P4 on J100, four standoffs, four nodes in their sockets USB-C toward the LINK headers, four LINK shunts fitted, microSD in. 5 V on J1000.

| Check | Pass |
|---|---|
| PWR LED | on |
| CAM LED | on once the firmware is up |
| FLT LED | off |
| TP204, TP304, TP404, TP504 | 5 V |

## 5. Versions and identity

```
npm run bench -- --port COM8 GET_DEVICE_INFO
```

| Field | Pass |
|---|---|
| `p4Firmware` | equals `firmware/VERSION` |
| `cameraFirmware` | four entries, none empty, all the same version |
| `sensors` | four entries, none empty |
| `sdPresent` | `true` |
| `serial` | `KD4-` and six hex digits. Write it on the unit record: it is the unit's serial number |

An empty `cameraFirmware` entry is a node that does not answer. Check its LINK shunt first, then its seating. Position 1 is CAM 1.

## 6. Later updates go through the body

After the first flash, every update is pushed over the P4's port. The P4 writes its own image and forwards a node's image down that node's UART:

```
npx tsx scripts/kino-fw-update.mjs --port COM8 --target p4 --image firmware/p4/build/kino-p4.bin
npx tsx scripts/kino-fw-update.mjs --port COM8 --target cam1 --image firmware/camnode/build/kino-camnode.bin
npx tsx scripts/kino-fw-update.mjs --port COM8 --target cam2 --image firmware/camnode/build/kino-camnode.bin
npx tsx scripts/kino-fw-update.mjs --port COM8 --target cam3 --image firmware/camnode/build/kino-camnode.bin
npx tsx scripts/kino-fw-update.mjs --port COM8 --target cam4 --image firmware/camnode/build/kino-camnode.bin
```

Pass: the script ends without an error for each target, and step 5 repeated shows the new version in `p4Firmware` and in all four `cameraFirmware` entries. On a new unit run one node update this way even if the version is unchanged: it proves the update path of that unit.

## 7. Memory gate

```
npm run bench:mem -- --port COM8 --reboot
```

Pass: exit code 0 (largest internal DMA block 20 KB or more, internal free heap 60 KB or more). Under the floor the camera links starve, and a starved link looks like a dead lens.

## 8. Capture test

Ten captures in one session, 12 s apart:

```
npx tsx scripts/kino-soak.mjs --port COM8 --n 10 --gap 12000
```

| Line | Pass |
|---|---|
| every `#n ok` line | `frames=4`, no `PARTIAL` |
| `summary:` | `10/10 ok, 0 partial, 0 failed` |
| `log` lines after the summary | none |
| `worst` | record it. The bench unit completes a four-camera 2048 x 1536 capture in 1.5 to 1.9 s; there is no pass limit yet |

Then the physical shutter, three presses (the standing rule of 2026-09-05: a host capture runs on another task and does not prove the product path). Pass: three captures appear on the panel, four frames each.

## 9. Link statistics

After the captures, without a power cycle, once per node:

```
npm run bench -- --port COM8 CAMERA_LINK_STATS '{"cam":"cam1"}'
```

Repeat for `cam2`, `cam3`, `cam4`. In PowerShell the JSON needs its quotes escaped; Git Bash takes it as written.

| Field | Pass |
|---|---|
| `connected` | `true` |
| `rxFrames` | above 0. Zero means the counters restarted and saw no traffic: fire the shutter once and read again |
| `crcErrors` | 0 |
| `baud` | record it. 3000000 on the bench unit after the boot ladder; 921600 is the start rate |
| `timeouts`, `retries`, `decoderResyncs` | record them. No pass limit is set yet |

## 10. Card

```
npm run bench -- --port COM8 GET_STORAGE_STATUS
npm run bench -- --port COM8 STORAGE_BENCH '{"sizeKB":1024}'
```

Pass: `present` and `mounted` are `true`, `freeMB` is above 0, `STORAGE_BENCH` answers OK. Record the bench figures.

## 11. Look at the pictures

Take the id of the last capture from the soak output and pull the four frames:

```
npm run bench:pull -- --port COM8 --id <uuid> --file C1.JPG --out c1.jpg
```

Repeat for `C2.JPG`, `C3.JPG`, `C4.JPG`.

| Check | Pass |
|---|---|
| Each frame | upright, not mirrored, whole (no blank right half, no cut bottom) |
| Lens order | `C1` is the view from the shooter's right end, `C4` from the left |
| Focus and dirt | by eye; a soft or spotted lens is a rework |

The first frames after a node boots are green and off in exposure for about a minute while the loops settle. Judge colour after that.

## 12. In the body

After the body README's assembly:

| Check | Pass |
|---|---|
| Lens cover closed | all four lenses dark on the finder |
| Lens cover open | four live pictures |
| Shutter button | clicks, fires a capture with four frames |
| Carrier USB-C | the plug passes the shell's opening and the unit powers |

## Not tested here

These are open for every unit until someone measures them. They are in [`README.md`](README.md#open-items).

- Running on a battery, and charging one (OPEN-01).
- Node current, the shorted-channel test and SYNC on the scope: board README bring-up steps 4 to 6 (OPEN-08).
- Radio, Roll upload, sound, closed-enclosure temperature. [`TESTING.md`](TESTING.md) lists the D4-V1 acceptance items; none is passed on a D1 stack.

## Serial numbers

A proposal. The owner can change it; nothing in the firmware depends on anything but the first line.

- The unit's serial number is the one the firmware reports: `KD4-` plus the last three bytes of the P4's MAC address in hex, for example `KD4-D121BC`. It needs no programming and cannot be mistyped at the bench. It follows the P4 module: a unit whose P4 is replaced gets a new serial and a new record.
- The carrier board's serial goes in the S/N box on its bottom silk, by marker: `D1-` and a three-digit counter in build order, `D1-001` upward. The JLC order number is already on the silk.
- The four nodes are recorded by position (CAM 1 to CAM 4) and MAC address, read from esptool at the first flash.
- A printed body is recorded by its cut number and print date. The parts carry their IDs (A01 ...), not a serial.

## Unit record

One file per unit in [`builds/`](builds/), named by the serial: `builds/KD4-D121BC.md`. Copy [`builds/UNIT-RECORD-TEMPLATE.md`](builds/UNIT-RECORD-TEMPLATE.md). A failed step stays in the record with what fixed it.
