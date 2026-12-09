# KINO D4 hardware

Everything needed to build a physical camera: boards, printed bodies, wiring, assembly and test records. Software people start in [`../firmware/`](../firmware/README.md); this folder is for whoever orders, prints, solders and tests.

## The build on the bench

| Part | What it is | Where |
|---|---|---|
| Main module | Guition JC4880P443C-I-W: ESP32-P4, ESP32-C6 radio, 480 x 800 touch panel. Bought, not built | [`BOM.csv`](BOM.csv) |
| Camera nodes | 4 x Seeed XIAO ESP32-S3 Sense with OV3660. Bought, not built | [`BOM.csv`](BOM.csv) |
| Carrier board | Dev carrier D1, 2 layers, SMT on one face. Four XIAO sockets on the P4 header | [`pcb/kino-d4-dev-carrier/`](pcb/kino-d4-dev-carrier/README.md) |
| Body | Carrier body: printed shell around the P4 + D1 stack | [`cad/KINO_CARRIER_BODY/`](cad/KINO_CARRIER_BODY/README.md) |
| Firmware | One image for the body, one for all four nodes, one for the radio | [`../firmware/README.md`](../firmware/README.md) |

Firmware and hardware versions are in [`../versions.json`](../versions.json) and [`manifest.json`](manifest.json).

## Where to find it

| I want to | Go to |
|---|---|
| Order the carrier board | [`pcb/kino-d4-dev-carrier/outputs/fab-d1/`](pcb/kino-d4-dev-carrier/outputs/fab-d1/): Gerbers, drill file, `BOM-D1-JLC.csv`, `CPL-D1-JLC.csv`, `FAB-NOTES.txt`. Order settings and the checks to do first are under "Ordering" and "Checks before ordering" in the [board README](pcb/kino-d4-dev-carrier/README.md) |
| Hand-fit the parts the assembler does not place | `BOM-D1-HANDFIT.csv` in the same folder |
| Check the board fits before paying for it | [`pcb/kino-d4-dev-carrier/outputs/fit-prints/`](pcb/kino-d4-dev-carrier/outputs/fit-prints/): 1:1 printable models of the board and its plate |
| Print the body | [`cad/KINO_CARRIER_BODY/print/`](cad/KINO_CARRIER_BODY/print/). Print the test pieces in `coupons/` first. Material, orientation and settings are under "Print plan" in the [body README](cad/KINO_CARRIER_BODY/README.md). Do not print `final/print/`: that is the soldered build, which needs a castellated carrier that does not exist yet |
| Assemble the stack | "Assembly" in the [body README](cad/KINO_CARRIER_BODY/README.md); board bring-up order under "Bring-up" in the [board README](pcb/kino-d4-dev-carrier/README.md) |
| Flash a new unit | "Flashing and test" in the [board README](pcb/kino-d4-dev-carrier/README.md) |
| Record a test | [`TESTING.md`](TESTING.md) is the acceptance sheet for the D4-V1 concept; the D1 stack has none yet (see below). Bench evidence so far is in [`../firmware/HARDWARE_VALIDATION.md`](../firmware/HARDWARE_VALIDATION.md) |
| See what changed and why | [`CHANGELOG.md`](CHANGELOG.md) by design-package version; one notice per change in [`changes/`](changes/README.md) |

## Status of every board and body

| Design | Folder | State |
|---|---|---|
| Dev carrier D1 | [`pcb/kino-d4-dev-carrier/`](pcb/kino-d4-dev-carrier/README.md) | Built. On the bench since 2026-12-01 |
| Carrier A0.2 | [`pcb/kino-d4-carrier-a0/`](pcb/kino-d4-carrier-a0/README.md) | Designed and checked, never ordered. Full-feature 4-layer board; D1 is its cut-down bench version and reads its footprints. Earlier reviews are in its `history/` |
| Mainboard Rev 1 | [`pcb/superseded/mainboard-rev1/`](pcb/superseded/mainboard-rev1/README.md) | Superseded by the carrier. Architecture study, not for fabrication |
| Carrier body | [`cad/KINO_CARRIER_BODY/`](cad/KINO_CARRIER_BODY/README.md) | In work: fits the P4 + D1 stack |
| Field body | [`cad/KINO_FIELD_BODY/`](cad/KINO_FIELD_BODY/README.md) | Released in design package 0.1.4. For loose XIAO modules on wires, not the D1 stack. KINO Twin draws this body |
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

Folders named `design/` hold the scripts that generate a board. Folders named `outputs/`, `print/`, `coupons/`, `previews/` and `reports/` are written by those scripts and the body generators: regenerate them, do not edit them by hand.

## Documents written before the carrier existed

[`WIRING.md`](WIRING.md), [`ASSEMBLY.md`](ASSEMBLY.md), [`TESTING.md`](TESTING.md) and the top rows of [`BOM.csv`](BOM.csv) describe the first D4-V1 concept: a hand-wired perfboard with an SW6106 boost module and a flash. The signal list, the pin map and the acceptance items still apply. The build order does not: use the board and body READMEs above for the D1 stack. There is no single assembly document, mechanical parts list or test sheet for the D1 stack yet.

## Rules

- [`REVISION`](REVISION) names the physical compatibility line. [`manifest.json`](manifest.json) carries the design-package version and artifact revisions.
- Every design change needs an [engineering change notice](changes/README.md) and an entry in [`CHANGELOG.md`](CHANGELOG.md).
- A change that breaks enclosure, wiring, firmware pin mapping or replacement-part compatibility needs a new hardware revision. Do not edit V1 into a different camera under the same name.
- A BOM row is not proof that a dimension fits. Dimensions carry a confidence label from [`../docs/HARDWARE.md`](../docs/HARDWARE.md); `PROVISIONAL`, `CONFLICT` and `MEASURE_REQUIRED` block final CAD.
- The component list in [`../docs/specs/twin/component-manifest.json`](../docs/specs/twin/component-manifest.json) feeds KINO Twin. Keep it, this folder and `docs/HARDWARE.md` aligned.

## License

CERN-OHL-S-2.0. Source location: <https://github.com/b5463/kino-d4>. See the root [`LICENSE`](../LICENSE), the [license text](../LICENSES/CERN-OHL-S-2.0.txt) and [`REUSE.toml`](../REUSE.toml). Brand artwork in `brand/` folders is reserved and not under this license.
