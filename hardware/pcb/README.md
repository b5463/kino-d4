# Circuit boards

| Folder | Board | State |
|---|---|---|
| [`kino-d4-dev-carrier/`](kino-d4-dev-carrier/README.md) | Dev carrier D1: 2 layers, SMT on one face, four XIAO sockets on the P4 header, only the circuits the firmware drives | Released for fabrication and built: ordered 2026-11-19, on the bench since 2026-12-01. Order package in `outputs/fab-d1/`. Next-revision changes: [ECN-0010](../changes/ECN-0010-d1-build-records-and-next-revision.md) |
| [`kino-d4-carrier-a0/`](kino-d4-carrier-a0/README.md) | Carrier A0.2: the full-feature 4-layer board (charging, sensors, flash). Same outline, mounting and ribbon as D1 | Designed and checked ([release note](kino-d4-carrier-a0/A02-RELEASE.md)), never ordered. Its `outputs/fab-a02/` holds a Gerber zip because the script always writes one; it is not an order package |
| [`superseded/mainboard-rev1/`](superseded/mainboard-rev1/README.md) | Mainboard Rev 1.0: KiCad architecture baseline with a provisional envelope | Superseded by the carrier. Not for fabrication |

Each board folder has the same layout:

- KiCad project, schematic sheets and board file at the top.
- `design/`: the Python scripts that generate and check the board.
- `outputs/`: what those scripts write. Fabrication files are in `outputs/fab-*/`. Do not edit by hand.
- `history/` (A0 only): reviews of earlier stages, kept for the record.

D1 reads footprints, the brand mark and the mechanical drawing from the A0 folder. Do not move or rename `kino-d4-carrier-a0/`.

## What a board release must contain

- native KiCad project files;
- schematic and PCB plots;
- fabrication Gerbers and drill files;
- pick-and-place and assembly drawings where applicable;
- a board BOM tied to the unit's parts list ([`../BOM-D1-STACK.csv`](../BOM-D1-STACK.csv) for the D1 stack, [`../BOM.csv`](../BOM.csv) for the earlier concept);
- design-rule settings;
- the locked GPIO map;
- high-current trace calculations and fuse placement;
- revision markings visible on the board.

The schematic keeps camera power switching, logic control, flash current and battery power visually distinct. A rendered board image is review material, not source.
