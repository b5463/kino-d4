# ECN-0010: D1 stack build records, and the changes staged for the next carrier revision

| Field | Value |
|---|---|
| Status | Accepted as a record. The board changes are staged, not applied: the D1 KiCad files and `outputs/fab-d1/` stay as built |
| Author | Repository audit, issue #283 |
| Date | 2026-12-09 |
| Hardware revision | D4-V1 reference; the dev carrier is a bench board, not a product revision |
| Design version before | 0.1.10 |
| Design version after | 0.1.10. Records only. The package version moves when the next carrier revision is generated |
| Affected units | KD4-D121BC, the one D1 stack on the bench. Any D1 board from the 2026-11-19 order |

## Problem

A manufacturing review (2026-12-09, #283) could order the bare D1 board and its SMT assembly from the repository, and could not buy the rest of a unit or close one:

- `hardware/BOM.csv` is the perfboard concept. Nothing listed the standoffs, the stack screws, the shutter switch and its lead, the foam, the printed parts or the hand-fit quantities for one D1 stack.
- `hardware/BOM.csv` listed twelve M2 heat-set inserts and twelve M2 screws for the carrier body. The body has had no insert and no screw since its thirty-ninth cut.
- The release state disagreed between `hardware/README.md` (built), `hardware/manifest.json` (`fabricationReleased: false`) and the board README's unticked checks.
- The owner's decision of 2026-11-27 on the status LEDs was written in the board README and in ECN-0008's decision, and nowhere a board revision would pick it up from.
- There was no flash and test procedure for a new unit, no test record for the D1 stack, no serial number scheme and no build record.
- `FAB-NOTES.txt` named a remote header and a shutter switch that are not on the board. `BOM-D1-HANDFIT.csv` had no quantities.

## Proposed change

Records, in this change:

- New `hardware/BOM-D1-STACK.csv`: every part for one unit of the D1 stack, with quantities. A row with quantity 0 is a part that is not fitted today and says why.
- `hardware/BOM.csv`: the `carrier-body-insert` and `carrier-body-screw` rows are replaced by one `carrier-body` row that points at the new list.
- New `hardware/PRODUCTION.md`: flashing a new unit, the test with pass criteria, the serial number scheme (a proposal).
- New `hardware/builds/UNIT-RECORD-TEMPLATE.md`: one build and test record per unit.
- `outputs/fab-d1/BOM-D1-HANDFIT.csv` gets a `Qty` column (pieces per designator) and `FAB-NOTES.txt` lists the hand-fit parts that exist. `design/release.py` writes both that way. No Gerber, drill, placement or SMT BOM value changes.
- `hardware/manifest.json`: `devCarrierD1` is `fabricationReleased: true`, status `d1-built-on-bench-since-2026-12-01`; the BOM artifact revision is 3; the new files are listed.
- The open measurements are one numbered list, OPEN-01 to OPEN-10, in `hardware/README.md`.

Staged for the next carrier revision (D2). Not applied to D1:

| Item | D1 as built | Next revision | Reason |
|---|---|---|---|
| R1002, PWR LED series resistor | 1k | 10k | The owner, 2026-11-27, first board on the bench: PWR is a lamp, about 3 mA through an 0805 green (KT-0805G). The standard for this camera's boards is a glow. 10k gives about 0.3 mA by the same arithmetic; not measured |
| R1003, CAM LED series resistor (from GPIO31) | 470 ohm | 10k | Same decision |
| R1004, FLT LED resistor and the FAULT_N pull-up | 1k | 4.7k | Same decision. 4.7k and no further, as the board README sets it: the LED and this resistor are the pull-up for the four FAULT_N open drains |
| SMT BOM | 20 lines: 1k (C21190) x 2, 470 ohm (C23179) x 1 | 19 lines: the 1k and 470 ohm lines go, one 10k 0603 line is added, 4.7k (C23162, already on the board for R100 and R101) goes from 2 to 3 | Follows from the three values. Take the 10k part's LCSC number and library class from the JLC parts API when `design/circuit.py` changes, as on 2026-11-05 |
| Gerber revision attribute | `rev?` in every Gerber header and in the `.gbrjob` | the revision name | The board file's title block has no revision; `design/build.py` writes `(rev "D1")` into the schematic only. The silk and the file names carry `D1`. Set the board title block when the next revision is built |

On a D1 board the three resistors may be swapped by hand: 0603s beside their LEDs on the bottom face. The unit record says whether it was done.

## Evidence

- LED brightness: the owner's bench note of 2026-11-27, recorded in ECN-0008 (status and decision) and in the board README, "Indicators".
- No inserts, no screws in the body: `reports/carrier-body-release-report.json` (`print.inserts: 0`, `print.screws: none`) and the body README, "The joints: glue and latches".
- Built state: ECN-0008 status (boards in hand 2026-11-27) and `firmware/HARDWARE_VALIDATION.md`, "the first stacked bench on the D1 carrier", 2026-12-01.
- `rev?`: line 3 of every Gerber in `outputs/fab-d1/`.

## Compatibility

No copper, footprint, net or outline changes. Boards from the 2026-11-19 order match `outputs/fab-d1/` as before. A D1 board with the hand-swapped LED resistors is electrically the same board. Firmware is not affected.

## Safety and recovery

None of the staged values touches a power path. R1004 is also the FAULT_N pull-up: on the first board of the new revision, check TP107 high with no fault and low within about 8 ms of a shorted channel (board README, bring-up step 5).

## Files changed

- `hardware/BOM-D1-STACK.csv` (new), `hardware/BOM.csv`
- `hardware/PRODUCTION.md` (new), `hardware/builds/UNIT-RECORD-TEMPLATE.md` (new), `hardware/builds/KD4-D121BC.md` (new)
- `hardware/README.md`, `hardware/manifest.json`, `hardware/CHANGELOG.md`
- `hardware/pcb/README.md`, `hardware/pcb/kino-d4-dev-carrier/README.md`, `hardware/pcb/kino-d4-carrier-a0/README.md`
- `hardware/pcb/kino-d4-dev-carrier/design/release.py`, `outputs/fab-d1/BOM-D1-HANDFIT.csv`, `outputs/fab-d1/FAB-NOTES.txt`
- `hardware/cad/KINO_CARRIER_BODY/README.md` and `release-set.mjs` (on the body's branch, `hw/body-d1-252`)

## Verification

- [x] BOM and manifest agree.
- [x] Wiring and GPIO records agree: none change.
- [x] Assembly and acceptance procedures were updated: `hardware/PRODUCTION.md` is new. It has not been run on a second unit.
- [ ] Affected firmware and KDP assumptions were tested: none change.
- [ ] Closed-enclosure checks: not applicable.
- [x] `npm run version:check`: every hardware check passes. On 2026-12-09 the script still exits 1 on one database line (`versions.json` 0015 against journal 0016) from other work in the same checkout; not from this notice.

## Decision

Records accepted with this change. The three resistor values and the revision attribute wait for the next carrier revision; whoever generates it closes this notice against that board's fab package.
