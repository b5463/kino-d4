# KINO D4 hardware

Everything needed to build a physical camera: boards, printed bodies, wiring, assembly and test records. Software people start in [`../firmware/`](../firmware/README.md); this folder is for whoever orders, prints, solders and tests.

<p align="center">
  <img src="cad/KINO_CARRIER_BODY/previews/KINO_CARRIER_FRONT.png" width="49%" alt="The carrier body, front">
  <img src="cad/KINO_CARRIER_BODY/previews/KINO_CARRIER_EXPLODED.png" width="49%" alt="The carrier body, exploded">
</p>

<p align="center"><sub>The carrier body, rendered from the CAD in <code>cad/KINO_CARRIER_BODY/</code> by its generator. Right: B01 lens cover, A02 face, A01 shell, the P4 + D1 stack, A03 rear frame, B02 shutter button. Renders, not photographs: no complete body is recorded as assembled. Every revision's renders are in <a href="../docs/MAKING_OF.md">the making-of</a>.</sub></p>

## The build on the bench

| Part | What it is | Where |
|---|---|---|
| Main module | Guition JC4880P443C-I-W: ESP32-P4, ESP32-C6 radio, 480 x 800 touch panel. Bought, not built | [`BOM.csv`](BOM.csv) |
| Camera nodes | 4 x Seeed XIAO ESP32-S3 Sense with OV3660. Bought, not built | [`BOM.csv`](BOM.csv) |
| Carrier board | Dev carrier D1, 2 layers, SMT on one face. Four XIAO sockets on the P4 header | [`pcb/kino-d4-dev-carrier/`](pcb/kino-d4-dev-carrier/README.md) |
| Body | Carrier body: printed shell around the P4 + D1 stack. In work, not released | [`cad/KINO_CARRIER_BODY/`](cad/KINO_CARRIER_BODY/README.md) |
| Everything else in one unit | Standoffs, screws, shutter switch and lead, foam, card, hand-fit parts, with quantities | [`BOM-D1-STACK.csv`](BOM-D1-STACK.csv) |
| Firmware | One image for the body, one for all four nodes, one for the radio | [`../firmware/README.md`](../firmware/README.md) |

Firmware and hardware versions are in [`../versions.json`](../versions.json) and [`manifest.json`](manifest.json).

## Where to find it

| I want to | Go to |
|---|---|
| Buy the parts for one unit | [`BOM-D1-STACK.csv`](BOM-D1-STACK.csv): one row per part with its quantity. A quantity of 0 is a part that is not fitted today; the note says why. [`BOM.csv`](BOM.csv) is the earlier perfboard concept |
| Order the carrier board | [`pcb/kino-d4-dev-carrier/outputs/fab-d1/`](pcb/kino-d4-dev-carrier/outputs/fab-d1/): Gerbers, drill file, `BOM-D1-JLC.csv`, `CPL-D1-JLC.csv`, `FAB-NOTES.txt`. Order settings and the checks to do first are under "Ordering" and "Checks before ordering" in the [board README](pcb/kino-d4-dev-carrier/README.md) |
| Hand-fit the parts the assembler does not place | `BOM-D1-HANDFIT.csv` in the same folder: 16 designators, 20 pieces |
| Check the board fits before paying for it | [`pcb/kino-d4-dev-carrier/outputs/fit-prints/`](pcb/kino-d4-dev-carrier/outputs/fit-prints/): 1:1 printable models of the board and its plate. Which file is which: "Fit prints" in the [board README](pcb/kino-d4-dev-carrier/README.md#fit-prints) |
| Print the body | [`cad/KINO_CARRIER_BODY/print/`](cad/KINO_CARRIER_BODY/print/). Print the test pieces in `coupons/` first. Material, orientation and settings are under "Print plan" in the [body README](cad/KINO_CARRIER_BODY/README.md). Do not print `final/print/`: that is the soldered build, which needs a castellated carrier that does not exist yet |
| Assemble the stack | "Assembly" in the [body README](cad/KINO_CARRIER_BODY/README.md); board bring-up order under "Bring-up" in the [board README](pcb/kino-d4-dev-carrier/README.md) |
| Flash and test a new unit | [`PRODUCTION.md`](PRODUCTION.md): P4 flash, first node flash, updates through the body, capture test with pass criteria, link statistics, card check |
| Record a unit | Copy [`builds/UNIT-RECORD-TEMPLATE.md`](builds/UNIT-RECORD-TEMPLATE.md) to `builds/<serial>.md`. The serial number scheme is in [`PRODUCTION.md`](PRODUCTION.md#serial-numbers). [`TESTING.md`](TESTING.md) is the acceptance sheet for the D4-V1 concept; no D1 stack has passed it. Bench evidence so far is in [`../firmware/HARDWARE_VALIDATION.md`](../firmware/HARDWARE_VALIDATION.md) |
| See what is still unmeasured | [Open items](#open-items) below |
| See what changed and why | [`CHANGELOG.md`](CHANGELOG.md) by design-package version; one notice per change in [`changes/`](changes/README.md) |

## Status of every board and body

| Design | Folder | State |
|---|---|---|
| Dev carrier D1 | [`pcb/kino-d4-dev-carrier/`](pcb/kino-d4-dev-carrier/README.md) | Released for fabrication and built. Ordered from JLCPCB 2026-11-19, boards in hand 2026-11-27, stacked on the P4 and running since 2026-12-01 (one unit, KD4-D121BC). `outputs/fab-d1/` is the package that was built. Changes for the next revision are staged in [ECN-0010](changes/ECN-0010-d1-build-records-and-next-revision.md) |
| Carrier A0.2 | [`pcb/kino-d4-carrier-a0/`](pcb/kino-d4-carrier-a0/README.md) | Designed and checked, never ordered. Full-feature 4-layer board; D1 is its cut-down bench version and reads its footprints. Earlier reviews are in its `history/` |
| Mainboard Rev 1 | [`pcb/superseded/mainboard-rev1/`](pcb/superseded/mainboard-rev1/README.md) | Superseded by the carrier. Architecture study, not for fabrication |
| Carrier body | [`cad/KINO_CARRIER_BODY/`](cad/KINO_CARRIER_BODY/README.md) | In work, not released. Parts and coupons have been printed and tried on the stack; the repository records no complete assembled body. The cuts after the one in this folder are on branch `hw/body-d1-252` until merged. [`CHANGELOG.md`](CHANGELOG.md) lists every cut under 0.1.10, the version the package first appeared in (OPEN-07) |
| Field body | [`cad/KINO_FIELD_BODY/`](cad/KINO_FIELD_BODY/README.md) | Released in design package 0.1.4. For loose XIAO modules on wires, not the D1 stack |
| Resin body | [`cad/KINO_RESIN_BODY/`](cad/KINO_RESIN_BODY/README.md) | Files only. Never ordered |

## Names used in this folder

| Name | Meaning |
|---|---|
| D4-V1 | The physical revision: one P4 module, four XIAO nodes. Named in [`REVISION`](REVISION) |
| A0.1, A0.2 | Stages of the full-feature carrier board. Its files write the stage as `A02` (`A02-RELEASE.md`, `fab-a02`): that is board stage A0.2, not body part A02 |
| D1 | The dev carrier board |
| A01, A02, A03 | Body parts that make the enclosure: shell, face, rear frame |
| B01, B02, B03 | Small body parts: lens cover, shutter button, head comb |
| J01 | Assembly jig |
| T01 ... | Test coupons: small prints that prove one fit before the full part |
| P1 ... | Bed plates: several coupons arranged for one print job |
| ECN-0000 ... | Engineering change notices in [`changes/`](changes/README.md) |

Three names that look alike and are not:

- `cad/KINO_CARRIER_BODY/print/` is the body for the D1 stack with the XIAOs in sockets: the one to print. `cad/KINO_CARRIER_BODY/final/print/` holds files with the same names for a carrier with the XIAOs soldered flat, 11.0 mm thinner. That carrier does not exist. Do not print from `final/`.
- `pcb/kino-d4-carrier-a0/outputs/fab-a02/` contains a Gerber zip because its script always writes one. Carrier A0.2 was never ordered and its manual checks are not done. The zip is not an order package. The only board to order is `pcb/kino-d4-dev-carrier/outputs/fab-d1/`.
- `pcb/kino-d4-dev-carrier/outputs/fit-prints/D1-*.stl` are twelve plastic stand-ins for the board, printed to check fit before the order. They are not parts of a unit. The board README's "Fit prints" table says what each one is.

Folders named `design/` hold the scripts that generate a board. Folders named `outputs/`, `print/`, `coupons/`, `previews/` and `reports/` are written by those scripts and the body generators: regenerate them, do not edit them by hand.

## Documents written before the carrier existed

[`WIRING.md`](WIRING.md), [`ASSEMBLY.md`](ASSEMBLY.md), [`TESTING.md`](TESTING.md) and the top rows of [`BOM.csv`](BOM.csv) describe the first D4-V1 concept: a hand-wired perfboard with an SW6106 boost module and a flash. The signal list, the pin map and the acceptance items still apply. The build order does not. For the D1 stack use [`BOM-D1-STACK.csv`](BOM-D1-STACK.csv) for parts, the board README for bring-up, the body README for assembly and [`PRODUCTION.md`](PRODUCTION.md) for flash and test. The battery, fuse, protection board and SW6106 rows of `BOM.csv` and the power path in `WIRING.md` are the concept's: no battery has run on a D1 stack (OPEN-01).

## Open items

What a builder of the D1 stack cannot take from the repository today. Each item names the measurement that closes it. Until then the part is `OPEN` or `PROVISIONAL` wherever it appears. The owner closes each one at the bench unless it says otherwise, and writes the result where the last column points.

| No. | Open | What closes it | Result goes to |
|---|---|---|---|
| OPEN-01 | Battery. Three records disagree: `BOM.csv` and `docs/HARDWARE.md` name a 505573 pouch on an SW6106 module; the board README wires an SW6106 to J1001 with JP1001 open; the body README puts a cell on the P4's CN4, charged by the P4's IP5306, with no SW6106. The 505573 (5 x 55 x 73 mm, seller size) does not fit the body's bay (56.4 x 49.4 x 6.3 mm, gated for a 5.0 mm cell of the 50 x 50 mm class). No battery has run on a D1 stack. As built, the unit runs from the carrier's USB-C with JP1001 closed and J1001 empty | Four measurements. (a) Board README bring-up step 8: module USB unplugged, carrier powered, meter from JP1 pin 2 to the module's USB VBUS: tied, or a diode drop. (b) With a cell on CN4 and the carrier powered: does the cell charge (current into the cell). (c) Calliper the P4's back inside the bay for `p4CanH` (3.5 mm provisional), then choose a cell and record its part number, size and plug. (d) With TP101 wired to the J1001 RAIL pins and USB out: rail voltage with four nodes capturing, and whether the carrier's USB-C VBUS pin goes live through the closed JP1001. From (d) decide JP1001's state for a battery unit | `docs/HARDWARE.md` "Battery and power"; `BOM-D1-STACK.csv` `battery`; board README "Power module" and step 8; body README "The battery" |
| OPEN-02 | Shutter switch: only the size is recorded, 6 x 6 x 4.3 mm, four legs. No manufacturer part number. Click force 2.6 N is provisional | Read the part number off the bag or reel of the bench switch. Measure the click force with a force gauge on the actuator | `BOM-D1-STACK.csv` `shutter-switch`; `shutterSwitchForce` in the body's `params.mjs` |
| OPEN-03 | Shutter lead: 120 mm is the later of two figures (80 mm until 2026-11-28). Neither is from a built unit. Wire gauge is not recorded | On the first assembled body: J103 can be unplugged with the core drawn 25 mm out, and the lead folds into the cavity with the core home. Record length and gauge | `BOM-D1-STACK.csv` `shutter-lead`; body README "What ships" |
| OPEN-04 | Standoffs: 8 mm male-female M2 "from the bench set". Material, male thread length and supplier are not recorded. The spacer height check is not recorded | Board README check "Spacer height": socket home on JP1, measure insert top to carrier back (7.7 mm expected), note how far the socket floats with the 8 mm part. Record the standoff's material and thread | `BOM-D1-STACK.csv` `stack-standoff`; board README "Checks before ordering" |
| OPEN-05 | Three pre-order fit checks have no record: the cable-side print (`D1-fit.stl`), the part-envelope print (`D1-print.stl`) on spacers, and a XIAO USB-C plug beside the LINK header with a node seated | Do each on the built board, which replaces the print: plugs on J1001 and J103 dressed round the modules; a USB-C plug in a seated node next to its LINK header | Board README "Checks before ordering" |
| OPEN-06 | Radio on a new module. The ESP32-C6 coprocessor image was written, and its flash size measured, on KD4-D121BC only | On the second module: the two gates in `firmware/c6/README.md` | `firmware/HARDWARE_VALIDATION.md`; `PRODUCTION.md` step 2 |
| OPEN-07 | The carrier body is not released. No complete body is recorded as assembled, and the latest rear frame has no print record. Open on the body's own list: coupon T12 (carrier on the wall ribs), the glue joint on T06 and T03, T10 over the re-cut T05, the first A03 in PLA with the wider lugs, `xiaoHeaderInsulator` 2.5 mm, foam pressure, stack mass | The body README's coupon table and "Open inputs", in its order. Release is the owner's call after one complete body is assembled round a tested stack | Body README; `CHANGELOG.md` |
| OPEN-08 | Board bring-up steps 4 to 7 have no record: SYNC on the TP*02 pads, the shorted-channel test, node current, the charging path | Board README "Bring-up", steps 4, 5 and 6 on the bench unit with a scope, a 1 ohm load and an ammeter. Step 7 only if an SW6106 is ever wired | Board README "Bring-up record"; `firmware/HARDWARE_VALIDATION.md` |
| OPEN-09 | Speaker. The body has no speaker position. Whether a unit carries one is not decided | Owner's decision; then a part and a place | `BOM-D1-STACK.csv` `speaker` |
| OPEN-10 | Rear frame A03 in PLA (since 2026-12-09): colour, bed temperature and first-layer settings are not recorded. The print plan's frame settings were written for PETG | The first PLA A03 print: record what held the 6 mm brim down and the lugs whole | Body README "Print plan" |

## Rules

- [`REVISION`](REVISION) names the physical compatibility line. [`manifest.json`](manifest.json) carries the design-package version and artifact revisions.
- Every design change needs an [engineering change notice](changes/README.md) and an entry in [`CHANGELOG.md`](CHANGELOG.md).
- A change that breaks enclosure, wiring, firmware pin mapping or replacement-part compatibility needs a new hardware revision. Do not edit V1 into a different camera under the same name.
- A BOM row is not proof that a dimension fits. Dimensions carry a confidence label from [`../docs/HARDWARE.md`](../docs/HARDWARE.md); `PROVISIONAL`, `CONFLICT` and `MEASURE_REQUIRED` block final CAD.
- The component list in [`../docs/specs/twin/component-manifest.json`](../docs/specs/twin/component-manifest.json) records every part's dimensions and their confidence. Keep it, this folder and `docs/HARDWARE.md` aligned.

## License

CERN-OHL-S-2.0. Source location: <https://github.com/b5463/kino-d4>. See the root [`LICENSE`](../LICENSE), the [license text](../LICENSES/CERN-OHL-S-2.0.txt) and [`REUSE.toml`](../REUSE.toml). Brand artwork in `brand/` folders is reserved and not under this license.
