# KINO carrier body: a shell around the dev carrier D1 stack

Third body for the D4, and the first one that does not carry the electronics
itself. The dev carrier D1 ([`hardware/pcb/kino-d4-dev-carrier/`](../../pcb/kino-d4-dev-carrier/README.md),
issue #250) stacks on the P4's own inserts through 8 mm spacers, the four XIAOs
stand in sockets on it, and each camera module hangs off its XIAO on a short
soft ribbon. The carrier is the chassis. No screw into any board: the
carrier's edge lands on a ledge in the shell and the rear frame's foam
presses the glass from behind; nothing of the body touches the carrier's
holes or its screw heads. The body's own joints: the face is glued flat to
the shell's plate (thirty-ninth cut, after the printed keys failed on the
bed twice), and the rear frame latches to two bridges in the side walls;
no screw and no heat-set insert in the body.
The shell locates the carrier on eight crush ribs in its cavity walls, and
each camera head floats in a funnelled clearance pocket, touching nothing.
The face shell carries the form.
Issue #252. State on 2026-12-09: sixty-sixth cut, in work, not released.
261 gates pass on both builds (`reports/carrier-body-release-report.json`:
131.4 x 83.8 x 53.7 mm, no insert, no screw in the body). Parts and coupons
have been printed and tried on the stack; no complete body is recorded as
assembled, and the sixty-sixth cut's rear frame is not printed yet. The
walls are 6.0 (set for the twenty-fifth cut's inserts, kept since). Black
PETG and dark blue PLA, one material per part; the rear frame A03 is PLA
since the sixty-fifth cut. The coupons in `coupons/` print before the body.
Every part has an ID (A01 to A03 and B01 to B03 for the six printed parts,
J01 for the face jig, C02 for what is not printed (the foam), T01 to T12
for the coupons (there is no T11 file), P1 to P3 for the plates) in its
file name and in the register below; A01 to A03 and the coupons carry it
engraved in a real font on a face that is up or vertical in print, never
the bed. Everything else a unit needs (standoffs, screws, switch, lead,
card) is in `hardware/BOM-D1-STACK.csv`; what is still unmeasured is the
numbered list "Open items" in `hardware/README.md` (both added by #283).

Two folders hold files with the same names. `print/` is this body, for the
D1 carrier with the XIAOs in sockets: print from here. `final/print/` is
the soldered build, 42.7 deep, for a carrier that does not exist yet: do
not print from there.

Not a variant of [`KINO_FIELD_BODY`](../KINO_FIELD_BODY/README.md) (loose XIAOs
on pads, a Dupont loom, a component bay, the P4 on posts behind foam) or of
[`KINO_RESIN_BODY`](../KINO_RESIN_BODY/README.md). Both stay as released. The
measured inputs and the mechanisms (camera capture, cover track, shutter pod)
are the field body's, restated here by hand on the carrier datum.

## The stack, which sets the depth

Z = 0 is the back face of the P4's PCB. The display is at negative Z, the
lenses at positive Z. The chain is re-added by a gate every build.

| Term | mm | Z after | Source |
|---|---:|---:|---|
| rear frame | 2.0 | -7.6 | chosen; 1.2 under the gasket groove; the thumb climbs it to the glass, so its window edge is chamfered |
| glass clearance | 1.0 | -5.6 | chosen: 0.4 so the frame never touches the glass, 0.6 of slack (forty-seventh cut); a 3 mm foam gasket in the frame's groove takes +-0.5 of stack and holds the module |
| P4 module, glass front to PCB back | 4.6 | 0.0 | DERIVED: the bench measured the P4 with its screen, the standoffs and the bare carrier at 17.5 glass front to carrier front (MEASURED, a gate); with the inserts and standoffs below as measured, 4.6 is what is left for the module. The official CAD's 13.8 included something not on the bench; the split is the bench's to confirm |
| P4 inserts | 3.3 | 3.3 | MEASURED |
| M2 spacers | 8.0 | 11.3 | the bench set; the J100 socket floats 0.3 mm off home |
| carrier PCB | 1.6 | 12.9 | |
| XIAO socket insulator | 8.5 | 21.4 | Wurth 61300711821 |
| XIAO male header insulator | 2.5 | 23.9 | **PROVISIONAL**: the headers soldered to the owner's XIAOs; the carrier's assembly print left this out |
| XIAO back face to the lens front | 15.0 | 38.9 | Seeed's assembled Sense stack |
| lens front to the pocket floor | 1.0 | 39.9 | chosen (forty-seventh cut): 1.0 of air, so the lens cannot touch down before the carrier lands on the ledge; five whole 0.2 layers. The head bracket B03's plate rides in a 1.4 mm relief cut into the plate's inner face over the lens band (fifty-sixth cut: the bracket stands on the carrier's own screw holes; its plate 0.5 under the relieved face, sixty-first cut), so it costs the chain nothing |
| plate ahead of the lens | 1.0 | 40.9 | chosen; the shell's front; the bore and its 0.4 chamfer; five whole 0.2 layers |
| face | 5.2 | 46.1 | its own 1.0 floor under the track, the lips 3.2 (a 3.0 cover and 0.2 of play), the horizon 1.0; its edge a 1.2 mm 45 degree chamfer; nothing stands proud of it but the cover's 1.5 mm lip |
| **body** | **53.7** | | |

The carrier on the ledge is the one Z datum (forty-seventh cut): the
module's PCB front stops 1.0 mm short of the plate's inner face at Z 36.5
(2.4 short of it in the lens band, where the face is relieved 1.4 for the
head bracket's plate)
(the Sense board's top is at 31.5, so the 3.5 mm module PCB has 0.4 mm of
fold behind it), the head (8.5 mm on paper; the gauge T02 said 7.9) floats
in a 3.4 mm clearance pocket 9.0 wide (the head + 0.4 of scatter + 0.15 of
carrier location a side, PROVISIONAL until T12) with a 1.2 mm 45 degree
funnel at its mouth, touching nothing; the lens front stops 1.0 short of
the pocket floor (the head bracket B03, on the carrier's own four screw
holes, holds the four heads square and at pitch in its ribbed windows, its
plate in the plate's relief, fifty-sixth to sixty-fourth cuts), so a socket
or a header running
long cannot hold the carrier off the ledge. The carrier is what is located: eight
crush ribs on the cavity's walls (0.6 proud into the 0.5 gap, 0.1 of bite a
side) take its edge over the last 3 mm before the ledge, their rear ends
ramped, so it slides in free and lands located. Forty-fifth and forty-sixth
cuts: the pocket had two rigid datum walls and 0.3 pinch ribs on the other
two, one head fitted the gauge, and the four heads of the real carrier did
not fit the printed shell (the owner, 2026-11-30), each sitting off nominal
by its own amount 26 mm inside the cavity where nothing can be seen. A
pinch on the heads located the wrong thing and fought the quickswap; the
carrier is one rigid board, so it is the datum now. If the real header insulator is not
2.5 mm, every Z above the socket moves by the difference and the plate must
move with it; `xiaoHeaderInsulator` in `params.mjs` is the one number to change.

Plan: the carrier's 118.40 x 70.80 outline plus 0.5 mm a side of cavity (the
owner's PETG shrinks 0.2 %, measured on T01 and set in the slicer, and a
54 mm wall bows; 0.3 wedged on paper) plus
6.0 mm walls (4.5 until the inserts: an M2 insert hole in a wall end needs
1.0 mm of wall each side, and a boss on the inner face would stand in the
carrier's path from the rear), 131.4 x 83.8 mm, R10 corners (the
carrier's near-square corner sits inside the wall, and R10 leaves 5.05 mm on
the diagonal, gated). The
lens row is 42.35 mm above the carrier's bottom edge (the heads sit 6.95 mm
ABOVE the socket centres: the flex folds each head back over its module to
the USB-C side, and the modules stand USB-C up toward the LINK headers;
fifty-second cut, after the printed shell and face took the heads only with
the modules in upside down), at X 17.2, 39.2, 61.2, 83.2
from the carrier's left edge. The block is 9 mm left of centre; the right side
carries the USB window and the shutter.

What the depth is made of, lens front to glass, and what the body adds:

| | mm |
|---|---:|
| electronics, lens front to glass | 43.5 |
| of which the P4 module | 4.6 |
| of which the P4-to-carrier layer (inserts and spacers; the battery lives in it) | 11.3 |
| of which the XIAO connectors (8.5 socket + 2.5 male header insulator) | 11.0 |
| of which the XIAO, Sense board and camera | 15.0 |
| body in front: air ahead of the lens 1.0 (the head bracket's plate lies in a relief in the plate), plate 1.0, face 5.2 | 7.2 |
| body behind: the rear frame 2.0 and its 1.0 off the glass | 3.0 |
| **in all** | **53.7** |

The body is 10.2 mm of the 53.7 (1.6 of it slack at the chain's two ends; the head bracket's plate rides in a relief in the plate and adds nothing); the face's 5.2 is its own floor under the track, the lips for a 3.0 cover and the groove
and the groove it sits in. The one stack term that is a bench choice
is the XIAO connectors: the eight 1x07 sockets are hand-fit, so 4.3 mm
low-profile strips in place of the 8.5 mm Wurth part, and XIAOs soldered on
bare pins without the 2.5 mm insulator, would take up to 6.7 mm out of the
camera; `socketH` and `xiaoHeaderInsulator` are the two numbers. The J100
socket fixes the 11.3 mm layer.

## Thinner

The body is 10.2 mm of the depth, 1.6 of it slack (forty-seventh cut): 2.0 of frame (1.2
under the gasket groove), 1.0 off the glass, 1.0 of air ahead of the lens (the head bracket's plate lies in a relief in the plate),
1.0 of plate (the bore and its chamfer), 5.2 of face (its own 1.0 track floor, so
the face and the cover are one tested subassembly in one material, 3.2 of
track lips and a 1.0 groove). The other 43.5 mm are the electronics, and three of those terms
are bench choices, each one number in `params.mjs`:

| Lever | Now | Thin | Saves | What it costs |
|---|---:|---:|---:|---|
| `socketH`, the XIAO female headers | 8.5 | 4.3 | 4.2 | low-profile 1x07 sockets on the carrier (hand-fit, so this is a BOM line) |
| `xiaoHeaderInsulator`, the soldered male header | 2.5 | 0.0 | 2.5 | XIAOs soldered with bare pins, or castellated straight to the carrier: no insulator under the board |
| `spacer`, the P4-to-carrier layer | 8.0 | 5.0 | 3.0 | a 3 mm cell in the bay (the bay is `cellT` + 0.5 foam + 10 % swell between the P4's 3.5 mm can and the carrier's 1.5 mm back parts); with no cell in the layer, 3.0 and 5.0 saved |

All three together: 44.0 mm, 9.7 thinner than the 53.7, with the same body files. The
body regenerates from the numbers; nothing else moves.

## The battery

In the layer between the P4 and the carrier, on the P4's own CN4 connector
(owner's placement, 2026-11-20). The P4's IP5306 charges it from the
carrier's USB-C: JP1 5 V sits on the IP5306's node per the vendor schematic,
and the carrier README's bench step 8 is the meter check. No SW6106 module,
no lead from J1001 to a module, no lead leaves the shell (the one wire named
below stays inside the stack). Not built: no cell has been fitted to the D1
stack, step 8 is not done, and no cell is chosen. All of it is one open
item, OPEN-01 in `hardware/README.md`; until it closes a unit runs from the
carrier's USB-C with JP1001 closed. The bay is a gated keep-out in the
model (`batteryBay`), carried in the stack dummy as the cell it is gated for:

| | mm |
|---|---:|
| plan, between the four spacers, 1 mm clear of each | 56.4 x 49.4 |
| height, carrier back-face parts (1.5) to the P4 module can (3.5, PROVISIONAL) | 6.3 |
| cell gated for | 5.0 thick plus 0.5 of foam |

A 505573 pouch (55 x 73) does not fit this plan in either orientation; the
cell has to be a 50 x 50 class, 5 to 6 mm thick. On battery the cameras run
only if the rail is tied to the P4's 5 V (U1001 keeps the rail off the P4 by
design): one wire from TP101 to the J1001 RAIL pins, and then the IP5306's
2.1 A boost carries the whole stack. Measure before trusting it.

## The stack, held without a screw

The P4's four inserts carry the standoffs, and four M2 x 8 pan heads through the head bracket's feet and the
carrier's four holes hold the carrier to them (since the head bracket, fifty-sixth cut; four plastic
M2 screws before it), so the
P4, its cell, the carrier and the nodes are one stack that comes out whole
(the quickswap section below). The owner's rule, restated after the first coupons: no screw into
a board. (The face is glued to the shell; the frame latches.) The stack
is held four ways, none of them a screw:

- Forward, by the ledge: the cavity is 2.0 mm narrower on every side from
  the carrier's front face to the plate, so the carrier's edge lands on a
  step all round (1.5 mm of bearing with the carrier pushed 0.5 to one
  side). Nothing on the carrier's front face is within 4.3 mm of its edge
  (J1001 is the nearest), the P4 is 2.0 inside the carrier's outline, and
  behind the ledge the cavity is full width down to the glass, so the
  stack still slides in from the rear and stops on the step. No pillar,
  no pocket, nothing within 1 mm of the carrier's screw heads (a gate per head). Turned
  round in its plane the stack does not go in: the carrier's USB-C meets
  the top wall (a gate).
- Backward, by the rear frame through a gasket. The frame's inner face
  stands 1.0 mm behind the glass front (a gate: 0.4 so a rigid PETG frame
  never touches glass, 0.6 of slack since the forty-seventh cut) and
  carries a 3 mm foam strip, 2 mm wide, in a 0.8 mm
  groove round the window, on the glass's margin: 1.8 mm outside the
  window past its chamfer, 0.5 mm inside the module's edge. The frame
  seats on the wall ends (the drawn V) and squeezes the foam to 1.8 mm
  (40 %; 23 to 57 % over +-0.5 mm of stack tolerance, a gate). The 114 x
  67 module hangs 26 mm past its standoffs in X; the foam carries that
  overhang, so a thumb on the glass loads foam and not the inserts,
  nothing rattles, and the window is sealed against dust. The foam pushes
  the glass, the glass the module, the standoffs the carrier, the carrier
  the ledge: about 16 N at 40 % on 644 mm^2 of PORON, twelve times the
  stack's weight (a gate; the foam's pressure and the stack's mass are
  provisional until both are on the bench).
- The frame itself, by two latches (the quickswap section): an arm at
  each end in a pocket in the side wall, its tooth in a window. The frame
  seats on the wall ends; the foam's 16 N pushes it 0.1 back onto the
  teeth's flat stops, 0.6 MPa in the arms (a gate).
- In plan, by the carrier's outline in the cavity, 0.5 mm a side; the
  heads in their pockets hold the cameras to the shell whatever the
  carrier does inside that 0.5.

## The joints: glue and latches

Nothing in the body is screwed and nothing is set with an iron (thirty-
fourth cut; the owner: "the entire case completely 3d printable", "not sold
on the heat inserts"). The frame latches (the quickswap section). The face
is glued to the plate (thirty-ninth cut; the owner, after the printed keys
of the thirty-seventh cut tore off the bed twice: "lets skip the keys ill
just glue the face to the body"):

- **The land.** The plate's front and the face's back are both bed faces,
  flat on each other outside the cavity, the mouth and the pod: about
  10 000 mm^2 of PETG under PLA (10 158, gated at 8000), no channel, no bore, no
  key in either. The 0.3 reveal round the face is where the squeeze-out
  goes.
- **The glue.** Medium cyanoacrylate: it takes PLA well and PETG well
  enough on a scuffed land, sets in a minute, and the joint is loaded in
  shear and peel only by hand. A bead round the plate's front 3 mm clear of
  the window's floor and the mouth, the face pressed down flat with the
  reveal even all round, held 60 s. Epoxy if the joint must take heat.
- **What it means.** The face does not come off again. The cover loads
  and unloads from the front at the loading position, so it never needs
  the face off; the plunger stays in its bore for the body's life, the
  switch behind it is reached from the rear, through its passage, with the
  core out (fifty-third cut).
- **The frame** latches to bridges in the side walls (the quickswap section).

Foam: 3 mm thick PORON or silicone foam with adhesive on one side (2 mm
until the forty-seventh cut; the thicker strip takes the 0.6 of slack now
in the chain, and a 2 mm strip leaves the stack loose) (not PE
or EVA: they take a set in a year and the clamp goes with it), 2 mm wide
(a stock 3M 4000-series tape width, or sheet cut with two blades 2 mm
apart), four strips, two of 101 mm and two of 60 mm, butted at the corners,
adhesive down, pressed flat into the groove before the frame goes on (`previews/KINO_CARRIER_REAR_FRAME_INNER.png`
shows the groove). That the glass's margin is flat to the
module's outline is read from OFFICIAL_CAD and is PROVISIONAL; the gasket's
outer edge stays 0.8 mm inside it.

## The parts, and the brand

ODD JOBS, as the brand's own camera concept draws it (`ODD JOBS/CAMERA 01`,
v18 and v6: a dark body with the layer texture on its walls, a colour
fascia, one button in the accent, quiet lowercase markings, "made for bad
ideas"), in the two production materials. Black PETG is structure and
everything that takes load or wear: the shell, the frame, the cover. Dark
blue PLA is what you look at and the one thing you press: the face and the
button. One material per part, never two: PLA on PETG does not bond (it is
the breakaway pair), so there is no filament change anywhere, and the
colour boundary is always a part boundary. The IDs are engraved in DejaVu Sans
Bold (`text-outline.py` draws the outlines at build time; python with
matplotlib is needed to generate), 5 mm tall on the big hidden faces,
3 mm on the rear and the coupons, 2.2 in the face's edge, 0.4 deep into a
face that is up in print and 0.3 into a vertical wall, never into the bed
(the first layer squashes a bed-face engraving and it cannot be read; the
owner saw it on the first coupons). The four B parts carry no mark: each
is the only part of its shape and colour and has no hidden face that is
not the bed.

| ID, file | What | Material | Print |
|---|---|---|---|
| A01, `print/A01-KINO_CARRIER_SHELL.stl` | front plate with the four pockets (0.5 mm corner reliefs) and 7.5 mm bores, all four walls to the display plane with R10 plan corners, 0.5 mm V-grooves at 2.4 mm pitch round the whole body, the deck included whole (one 1.5 mm smooth ring round the collar); nothing engraved outside; the horizon carried round the left wall only, open at both ends; the 2.0 mm ledge round the cavity at the carrier's front face (no pillar, nothing at the carrier's holes), the shutter pod from X 94 into the right wall at the deck's front (a closed round 14.6 bore through the deck with six 0.2 ribs, the step all round it, a 6.2 chamber open through the plate's corner, a flat floor with two 3.6 mm leg channels flared at the mouth, the wall-side one narrowing into crush ribs for the switch's bare rear leg, the other full width for the leads; the collar a 0.4 mm shadow line clipped by the front edge), the plain USB-C opening, six countersunk pin holes in the walls' front ends for the face and six plain ones in their rear ends for the frame, four strap tunnels inside the top and bottom walls' ends under 1.2 mm of wall; the bores, the front edge and the rear edge chamfered 0.4; A01 engraved 5 mm in the plate's inner face, up in print | black PETG | front plate on the bed (`previews/A01-KINO_CARRIER_SHELL_PRINT.png`; the ledge and the rear pin holes in `_SHELL_LEDGE.png`), 0.20 mm, no support (gated) |
| A03, `print/A03-KINO_CARRIER_REAR_FRAME.stl` | the 2.0 mm frame around the display, a 0.8 mm gasket groove in its inner face round the window (the P4 is held by 3 mm foam in it), its outer edge chamfered 1.2 toward the rear and 0.4 toward the shell (the joint is a drawn V on the groove rhythm), 95.6 x 58.2 window with a 1.0 mm chamfer toward the rear, the rear face plain (fortieth cut: the thumb grooves and the symbol cut into it lifted the first print off the bed; their parameters stay, off), eight 3.0 x 2.8 strap slots, two at each corner; A03 engraved 3 mm in the rear face on the X- border. Forward of its inner face: the screen pocket (a 1.2 wall round the module with ten crush ribs), two rigid latch lugs into the side walls' slots (their roots filleted 1.0 at 45 degrees into flared slot mouths since the forty-first cut), and four stop fingers to just behind the carrier's back edge, so the whole stack comes out with it as one core | PLA since the sixty-fifth cut (black PETG before); colour not recorded | rear face DOWN since the quickswap (`previews/A03-KINO_CARRIER_REAR_FRAME_PRINT.png`), 0.10 mm, a 6 mm brim, supports OFF |
| A02, `print/A02-KINO_CARRIER_FACE.stl` | the face: a 5.2 mm plate inset 0.3 mm from the shell's outline (a black reveal line round it), its front edge a 1.2 mm 45 degree chamfer, its back edge chamfered 0.4; the horizon, a 1.0 mm groove edge to edge at the bar's height with its lips chamfered 0.8 above and 0.4 below, its right end ramping at 45 degrees to 2.2 mm deep as the grip; the cover's window, 87 x 36.5 with R3.1 corners, cut down to the face's own 1.0 mm floor, its front edges chamfered 0.8 (bottom rim) and 0.4 (sides), a 1.6 x 1.0 rail down the tray at the middle of the four cells (the cover's guide), dovetail lips 1.0 on its two side walls the window's whole height but for a 14 mm loading gap a side between the stops; in each side wall a detent channel 0.75 deep with two teeth (a 1.0 land, 35 degree ramps); the window's rims are the cover's stops; four 7.5 mm cells through the floor with a 0.8 mm rim; the back flat outside the window (the glue land, nothing cut into it); "kino D4" engraved 0.4 mm in the front, alone in the upper field at the bar's type size (6.65 mm tall), starting on the bar's own alignment line (forty-second to forty-fourth cuts: the signature was on the back, mirrored, which the glue hides; the symbol and "odd jobs" came off the face, the brand stays on the bar); A02 engraved 2.2 mm in the bottom edge wall, inside the reveal | dark blue PLA | back down (`previews/A02-KINO_CARRIER_FACE_PRINT.png`, the back in `_FACE_BACK.png`, the edge in `_FACE_EDGE.png`), 0.20 mm, no support |
| B01, `print/B01-KINO_CARRIER_LENS_COVER.stl` | the sliding cover, 86.4 x 16.5 x 3 with R3 corners, its back edge chamfered 0.4, its two long edges bevelled 45 degrees 0.9, a 1.8 x 1.2 groove in its back at its centre for the rail, its edges chamfered 0.3 at the bed, a spring arm 1.3 wide at each end cut free by a 1.2 slit 14 up from the bottom edge, one bump 1.0 proud and 1.4 tall on each arm's flank 4.0 up, R0.9 below and R1.5 above, its foot the bed chamfer; "odd jobs" engraved 0.4 in its top; a 20 x 2.5 lip with a 0.8 mm root on its top edge, centred on the bar, 1.5 proud of the face; two breakaway ears at the bottom corners (fifty-first cut): 9 mm discs two layers thick on one-layer necks across the corners' diagonals, 2 mm wide and waisted to 1.2 on the corner line so they twist off by hand there, joined to the first layer inside the bed chamfer's shadow, so the break leaves nothing past the outline or the back (gated); no mark | black PETG | back down (`previews/B01-KINO_CARRIER_LENS_COVER_PRINT.png`), 0.20 mm layers (every height in it is a whole layer), a 4 mm brim for the arms, the ears cut off after |
| B02, `print/B02-KINO_CARRIER_SHUTTER_BUTTON.stl` | the plunger: 14 mm cap with a 0.5 mm 45 degree edge and an 11 mm spherical dish 0.4 deep in its top inside a 1.0 flat rim (the finger finds the centre), 2.1 mm proud of the deck at the rim, running on six 0.2 mm ribs in the closed bore; the 17.6 mm flange chamfered at the bed, 0.5 a side in the chamber, 1.5 under the step all round, its front 0.3 short of the face; 6.0 tall; no mark. The shutter's one printed part: it goes in first and hangs in the bore; the switch slides under it into the crush ribs; the face only covers the mouth | dark blue PLA | flange down (`previews/B02-KINO_CARRIER_SHUTTER_BUTTON_PRINT.png`), 0.08 mm layers |
| B03, `print/B03-KINO_CARRIER_HEAD_BRACKET.stl` | the head bracket (fifty-sixth cut; the comb of the forty-eighth and fifty-fifth cuts grown onto the carrier). The owner with the comb printed, 2026-12-03: the windows hold the heads nicely, but a thin object through the bore pushes a head out of position; the heads were pressed into nothing, true by the numbers (1.0 of air ahead of the lens, 0.55 a side in the pocket, the comb held by friction and the funnels). His answer, and this part: one black PETG part on the carrier's own screw holes, round the module PCBs, with a plate that holds the heads in position and negates the flex. At each of the carrier's four holes, (18.95, 8.0), (80.85, 8.0), (18.95, 62.8) and (80.85, 62.8), an 8 mm square foot 1.5 thick lies on the carrier's front (fifty-eighth cut: the owner asked for the current bracket with the legs added onto it, all four holes; fifty-ninth: the posts were too tall, the legs should be angled; sixtieth: the other legs too), the carrier's own M2 x 8 pan head proud on it (4.9 of thread in the spacer), a 5 mm way for the head and the driver open above it. Two blocks in the outer 6.5 gaps between the module PCBs (0.4 clear each side) carry the plate, running past it to Y 55 as tails. From a root beside each foot a leg 3 wide climbs at 69 degrees (49 in the soldered build): the top pair angled across the top margin to the outer blocks' tails, clear of the module PCBs' corners, the connectors and the links; the bottom pair 7 mm up the carrier to a rail each, a 3 x 3.5 bar in line with its outer block that runs over the XIAO row (1.0 off the Sense boards' tops, 0.5 under the plate's inner face) from Y 15.7 to 32.6 into the block (sixty-first cut, 2026-12-04, the owner: make it easier to print, the large rectangle is not needed, the comb on the legs holds it; the 3.5 mm sheet over the whole XIAO row and the middle block that stood on it are gone). The plate is the fifty-fifth cut's comb, the one the owner printed, carried by the legs: 82.9 x 16.9 with R2.4 corners in its own relief (0.35 a side in it), 2.0 thick from 0.2 off the module PCBs to 0.2 under the relieved face, 4.4 of plate beside each window (sixty-third cut, 2026-12-08: the owner's print of the sixty-second, 1.7 thick with 4.0 beside a window, snapped along the windows as the heads went in; the shell's relief is as printed; sixty-fourth cut, the same day: no 90 degree angles, every outer edge of the part broken, a 1.0 round in plan and a 0.5 chamfer in Z on the legs, the rails and the blocks, 0.4 round the plate's front and back, the feet's corners R2.5, each rail widening into its block over a 2 mm shoulder), each window the gauge's 8.1 with two 0.3 crush ribs on its X- wall and two on its Y- wall (T02: "fits perfectly"; the owner with the comb in the body: the windows hold the heads nicely), 0.5 corner reliefs and a 0.5 chamfer at its mouth on the back, the ribbed window 1.2 tall under the chamfer. Updated with the owner's caliper (the head 2.0 above its PCB, the barrel on its face): the plate's front stops 0.1 under the head's face, so the ribs grip the head's body over all of it and never the barrel; the printed comb's window was 2.8 tall and stood 1.3 of it round the barrel. The leaves of the fifty-sixth to sixtieth cuts, which pressed each head onto its PCB, are gone at the owner's word (sixty-first cut: the previous comb's mounting); the heads are held in plan by the ribs and in Z by the ribs' friction, as the printed comb held them. Round each window the printed comb's boss (sixty-second cut, 2026-12-04, the owner: this bracket is missing the slope the comb has, to fit nicely into the case): a square 45 degree frustum on the plate's front, 12.2 at the plate to 9.4 at its top 1.4 up, the top 0.9 deep in the pocket's 1.2 funnel, its flank 0.1 inside the funnel's flank a side (the wall round the window 0.65 at the top; the printed comb's 0.75). The four bosses lead the four heads into the four pockets as the carrier goes in; they do not seat the bracket on the shell as they seated the comb (a part screwed to the carrier and seated on the shell would fight itself): slid 0.2 the bracket meets the shell, in place it touches nothing, and the carrier on the ledge stays the one Z datum. A01 did not change (byte-identical). No mark | black PETG | feet down as the file lies (`previews/B03-KINO_CARRIER_HEAD_BRACKET_PRINT.png`), the four feet on the bed, the legs climbing, the bosses narrowing upward, the windows, the bores and the driver ways vertical holes, 0.20 mm; supports from the bed under the two rails and the tails (3 mm wide hidden faces over the XIAO row) and under the plate's two ends (the hidden face against the module PCBs), the plate bridging between the blocks; no brim |
| J01, `print/J01-KINO_JIG_FACE.stl` | the face jig, one piece (fifty-fourth cut; three parts from the forty-ninth): a tool, not a part of the body. A 3.6 mm bar in the cover's track between the lips (the cover is not in yet), 0.2 over the track floor, with four 7.0 pins down through the face's four cells and the plate's four bores, 1.4 into the empty pockets; the 45 degree cone under each pin runs on the cell's sink's own line and seats there, so the four cones centre the jig on the four cells. The handle plate across the face in the horizon's band, 0.2 over its floor, 151 x 16 x 3 with the ODD JOBS wordmark raised 0.8 on its top, 40 wide at the cells' middle, and two 10 mm tabs past the face's edges. From each tab a 3.6 mm spring arm runs 51 back along the body's side wall, 0.4 off it, to a 30 degree tooth that hooks behind the wall's rear end with the frame off: engaged, the wall's rear corner sits on the ramp with the arm sprung 1.0 out and the apex 1.1 inside the wall's line, and the arm's spring, turned by the ramp, clamps the body to the handle with about 5 N an arm while the cones press the face onto the plate. The arms splay 2.1 to go over the walls and to come off. A groove across the bar's underside for the rail, the cover's own numbers. J01 engraved in the pin face (the owner, 2026-12-03: "rethink and simplify the print"; the three-part jig had a glue joint and a lock bar through keyholes from the cavity) | black PETG | standing on its long edge (`previews/J01-KINO_JIG_FACE_PRINT.png`): the plate's, the bar's and the arms' bottom edges on the bed, the pin face, the mark and the teeth vertical; 0.20 mm, no support, a 4 mm brim |
| C02, foam | 3 mm PORON or silicone foam with adhesive, 2 mm wide: two strips of 101 mm and two of 60 mm in A03's groove; the clamp that holds the stack | foam | cut |

Where it comes from, and what each thing is for:

- **The horizon.** One line is cut across the face, edge to edge, at the
  bar's height, its ends open through the pillow round. The bar sits in it;
  the face is built around the line, and the lens row's position (fixed low
  and left by the stack) becomes a position on that line rather than a
  misalignment. The jury's one move.
- **The hand.** The right hand holds the right end (the on-device UI is laid
  out for it: `firmware/UI_DIRECTION.md`). Since the thirty-sixth cut the
  blue shutter is on the top deck at the X- end, X 12.9, under the right
  index finger with the screen toward you, the thumb lands on the rear
  frame's plain X- border under it (the grooves there and the symbol on the
  X+ border went in the fortieth cut: cut into the bed face they lifted the
  print), and the middle finger wraps the X- side wall, where the body's
  V-grooves are cut 0.9 deep over the wall's front half (thirty-eighth cut:
  the face's old grip at the X+ end, the left hand's, is gone; the face's
  front has no room for one at the X- end, where the lens row sits). The
  window's edge is chamfered so the thumb slides onto the glass's edge
  targets. The cover is a LEFT-hand action: its lip is at the top of the bar
  and the thumb pushes it down; its lip stands 1.5 mm proud, a sill you can
  see from across the room, as the XA's and the Minox's, and a glove or a
  dry thumb can lift it closed. (Before the thirty-eighth cut:) the grip was 2.2 mm deep, its floor a 45
  degree ramp down from the groove floor over 1.4 mm (a vertical step
  rendered as a chipped notch), a wall for the middle finger (2 mm was a
  fingertip's edge), and the
  layer ribs run unbroken down the right wall under the two fingers that
  hold the camera: the horizon is carried round the left wall only, so the
  line ends where the hand begins. The strap is a cord through two slots in
  the frame's border at each corner into a tunnel inside the wall end: the
  shell's own wall between the slots is the bar it pulls on, so a drop
  loads the shell and not the frame's pins; inside the outline, out
  of the palm. The top pair hangs the camera upright on a neck cord, button
  up; the bottom pair is the wrist loop. A left-handed body is a mirror
  of four numbers, not one: `shutterX`, the grip end, `thumbPadX` and the
  horizon's wall side, plus the firmware's `body.hand`; one `hand` switch
  that drives all four is on the list, not in this cut.
- **The four-mark.** The cover closed is one dark bar in the line, the UI's
  landed bar, and it carries the brand; dropped, it slides down its window
  into the open stow zone and the four bores show in the line, the UI's
  four-mark. The window is open: the face's own blue floor shows through
  it under the bar, and the dropped cover sits in it in plain view.
- **Colour is the architecture.** Black PETG is everything structural and
  everything that wears: the shell, the frame, the cover. Dark blue PLA is
  what you look at and the one thing you press: the face and the button.
  One material per part; the cover is a black bar in a blue field, the
  button a blue dot in a black deck, and every colour boundary is a part
  boundary, so the assembler reads the colour as a bin.
- **The brand on the bar, the model on the field.** The brand on the bar: "odd jobs"
  (traced from the logo by `brand/trace-wordmark.py`, 30 x 6.8 mm, strokes
  1.3) engraved 0.4 in the cover's top, reading as shadow (a raised mark
  in the face's colour would be PLA on PETG, which does not bond). The symbol
  on the back went in the fortieth cut: engraved in the bed face it broke the
  first layer and the frame lifted. No model name on the deck (a 0.6 mm
  stroke in a vertical wall is one wobbling perimeter, and the deck
  carries the button and nothing else). The model mark is on the face's
  front since the forty-second cut: "kino D4" alone in the upper field
  above the horizon, the bar's wordmark's height (6.65 mm), starting on
  the line the bar's wordmark starts on, engraved 0.4 (two layers in the
  top face, reading as shadow like the bar). The symbol and "odd jobs"
  stood beside it for two cuts and came off in the forty-fourth (the
  owner: "remove the odd jobs logo leave the kino logo"): the brand is
  on the bar and nowhere else on the face. The signature had been
  engraved in the back, mirrored, as a
  joiner signs the underside of the board; since the face is glued to the
  plate nobody would ever have turned it over (the owner, 2026-11-30:
  "it gets glued so there is no reason for it to have it downward"), and
  the back is now a plain glue land. "made for bad ideas." is not on
  this body: at a size the brand would set it, its strokes are under one
  nozzle line.
- **The empty field is the point.** The face has one line and one bar; the
  rest of it is left alone on purpose (the owner's note, 2026-11-20: a
  Japanese or Chinese sense of work and of less). Every surface that is
  plain is plain because a mark there would be decoration; every mark that
  stays is a tool (the bar is the cover, the line is the grip and the
  cover's lane, the button is the button). The work is in the fits, which
  is where the care goes: the track, the inserts, the pockets, and the print
  plan below.
- **Ribs.** 0.5 mm V-grooves at 2.4 mm pitch round the whole body, the
  deck included whole (in print the deck is a wall like the others), one
  1.5 mm smooth ring round the shutter collar. They are ribs, not the layer
  lines: twelve 0.2 mm layers to a pitch, so every groove slices the same
  and the print's own lines fall inside them. The first groove's waist at
  Z -6.6 lands on a whole layer (the first shell groove, at -4.2, crosses
  the frame's insert holes with 1.2 mm of wall left outside them, a gate),
  and three pitches later the frame joint lands on the rhythm. 49 degree flanks, so
  the face-down print has no overhang.
- **Rounds in plan, chamfers in Z.** Every edge that runs across the
  layers is a 45 degree chamfer, never a round: the face's front edge
  (1.2), the frame's rear edge (1.2), the horizon's two lips (0.8 and
  0.4), the cells' rims (0.8), the cap's edge (0.5), and every bed edge
  (0.4). A chamfer steps one layer each and reads as the grooves do; a
  quarter round at 0.2 mm terraces (R3.5 stepped 1.17, 0.46 and 0.33 mm
  wide along the first edge a hand meets, R1.5 stepped 0.77 and 0.32, an
  R18 dome a 3.4 mm disc and rings under the finger). The rounds are in
  the plan, where the nozzle draws them perfectly: R10 corners, R3 on the
  bar, the 14 mm cap. The body is one thing; the reveal line
  and the smooth cap are gone.
- **Not a box.** R10 plan corners (the carrier's square corner inside the
  wall caps it near R10.6), the face framed by a 0.3 mm black reveal
  line, the cover's corners R3, every tab and ear gone from the outline. The shell's front edge is on the bed, so its
  softness is the face's; the rear frame's chamfer is 1.2, its pin holes
  1.35 mm from the edge.
### What the reviews and the awards taught

Nine review rounds (engineers, customers, design-award jurors, a print
foreman, a first-time builder) and a reading of the design awards' own
criteria shaped cuts four to seventeen. What survived is the body above;
each round, what it found and what was taken or refused is in ECN-0009,
and every cut's renders are on the making-of page (`docs/MAKING_OF.md`).
The rules that came out of it and govern this body: rounds in plan,
chamfers in Z; reduce controls, never grip; the slide must be visible;
nothing glued, nothing that needs a knife; every overhang in a named
place; one material per part; every part keyed and named.

### The face and the cover

The shell's front plate prints on the bed, so it can carry no relief; the
face does. It covers the front to 0.3 mm of the walls' outer edge, 5.2 mm
thick (4.2 until the 3.0 cover) with its front edge a 1.2 mm 45 degree chamfer (the frame's own size) and its back edge
chamfered 0.4 against the elephant foot. Into it, from the front: the
horizon, 1.0 mm deep across the full width (the window's chamfered rims
carry the line on), its upper lip
chamfered 0.8 and its lower 0.4 so the line catches light from every
angle, its right end ramping down at 45 degrees to 2.2 deep as the grip
(3.0 of plate left under it). Through it: the cover's
window, 87 x 36.5 mm with R3.1 corners, from the stow zone's bottom rim to
0.5 above the closed cover's top, cut down to the face's own 1.0 mm
floor, so the tray is a pocket in the face's colour (closed, a black bar
on a blue field, as the brand draws it) and the face with its cover is one
subassembly, slid and tested before it goes near the shell. The window's
two side walls (the short ones, along the travel) carry the dovetail lips,
0.9 wide and 1.1 deep (deeper than wide, so the underside is steeper
than 45 degrees in print; two lines of the nozzle), the window's whole height but for one 14 mm
loading gap a side (Y 14.1 to 28.2, between the stops), with 0.2 of play; 0.3 mm a side, because the walls do not
guide the cover. The guide is a rail:
1.6 wide and 1.0 tall on the tray's floor, the window's full height,
down the middle of the four cells (X 50.2, between cells 2 and 3), running in a
1.8 x 1.2 groove in the cover's back (0.1 a side, 0.2 over it, its two
edges chamfered 0.3 at the bed so an elephant foot cannot close it; the
groove is a channel in the bed face and prints as a bridge). The cover is
guided over its whole 16.5 on smooth vertical faces right under the
thumb, so a push off centre cannot yaw it; a bar 87 wide guided only on
its two 10.5 mm flanks jammed on its walls one time in two whenever the
thumb landed a few millimetres off centre (three prints, 2026-11-22 and
23). The rail is the one visible piece of mechanism on the front, so it
runs down the middle of the cells (it stood 1.5 right of the window's
centre as an orientation key and read as off-centre; the owner,
2026-11-24). The cover has no key: the thumb lip at its top edge and the
wordmark show which way up it goes. The cover is 3.0 thick: 2.0 "feels cheap", and with
its 0.4 back chamfer and a 1.5 right bevel it had a 0.1 mm flank on the
right (the first printed track, 2026-11-22: "goes a bit sideways and no
longer slides"); at 3.0 with 0.9 bevels the flanks are 2.1.

The stops and the detents (twenty-ninth cut, 2026-11-24). The stops are
the window's rims, and the cover reaches them: closed, its top edge lies
on the top rim; stowed, its bottom edge lies on the bottom rim (gates
move it 0.05 past each and find it in the rim). The springs are in the
cover, in PETG: an arm 1.3 wide at each end of the bar, cut free by a 1.2
slit from the bottom edge that ends in an R0.8 keyhole tangent to the
arm (the arm's root, 13.5 up, is a round and not a slit's end: every
click bends it there), flexing in X in the print plane. Each arm carries
one bump, 1.0 past the edge line, 4.0 above the bottom edge, its lower
side an R0.9 round and its upper side an R1.5 round in plan,
on the straight flank, 1.4 tall (seven 0.20 layers) with its top chamfered
45 degrees and its foot only the cover's 0.4 bed chamfer, so on the first
layer the bump is already 0.6 proud and solid with the arm (a 0.95 foot
chamfer that kept it inside the wall above a raised channel floor left a
0.05 sliver there, where P3's arms curled, 2026-11-27). The bump runs in
a channel in the side wall, 1.1 deep past the
wall's face (0.4 clear of the bump's tip), from 0.2 below the tray's floor
(0.8 of the 1.0 floor stays) up to the lip's underside at 2.0, its ceiling
falling 45 degrees into the wall
(no support), from the bottom rim, where grit the bump pushes leaves into
the tray's corner, to 4 mm past the closed bump's reach, a pocket for grit
out of its way. Two teeth per wall interrupt the channel: a 1.0 land at
the wall's own face and a ramp at each end. The bump presses 0.7 over a
land, and at each stop it rests on its tooth's far ramp still pressed, so
the ramp pushes the cover into the rim: closed, above the upper tooth,
pressed 0.25; stowed, below the lower one, pressed 0.35. Those presses
were 0.2 and 0.5 over a land on the fifth T07 (2026-11-27): the click
was right, but the cover held loose, and the owner bent the arms out by
hand to make it latch. A tenth of print error on the bump and a tenth on
the tooth had eaten the 0.2; the rest press is now above the error with
margin, the teeth taller for it, the arms softer so the click stays, and
a gate keeps the pair's press at a stop above 0.3 with 0.1 of error on
each part. The closed stop is the
firmer, because a pocket's lining drags the thumb lip toward open as the
camera comes out: the bump's tight R0.9 side climbs out of the closed
stop and its gentle R1.5 side climbs in. (A steeper ramp alone does not
do it: with one round bump the force's peak just moves to a lower
press.) The forces come from a model of the bump's real outline rolled
past the wall's profile, sliced from the face: each arm pushes its press
times its stiffness, and the cover feels that times the press's local
slope along the travel, with friction 0.3. About 2.8 N/mm at the bump,
1.5 % strain over a crest, about 4.0 N under the thumb to open from
closed, 3.0 N to close, 3.0 N to leave stowed and 3.7 N to stow; 1.2 N
into the top rim and 1.35 N into the bottom rim at rest, about 22 and 26 g
on a 5.4 g cover (gates). (The first version of this cut used full press
times full ramp slope, which never happen together, and said 5.1 N for
arms of 1.4 that the model puts at 3.4.) The click rests on the
stiffness of printed PETG, the number least known, so three arms printed
beside each other on P3 and the one that felt right set `sliderArmT`: of
1.45, 1.3 and 1.6 on the sixth T07, "T08 is the one we go with"
(2026-11-28), the 1.3. That is also the thinnest arm a 0.4 nozzle lays as
three lines, so the plate now carries B01 and T08 alike and T09 at 1.45
as the firmer reference. Between the clicks the cover touches nothing: a gate
sweeps it in 0.25 steps and finds a tooth under each bump only in the
first and last 3 mm of the travel, and nothing mid-travel with the cover
0.09 either way on the rail. Wear on a tooth takes press, not position:
the rim still stops the cover.
`previews/A02-KINO_CARRIER_FACE_DETENT.png` is the left wall and the
cover's end in plan, closed and stowed, and in section through the bump.

The thumb lip's top edge is chamfered 0.8 at 45 degrees, so a lining
dragged across the face rides over it instead of hooking it; 0.7 of
square face stays above the face's front for the thumb. Each lip run's
end at the loading gap has a 0.6 lead-in under it, so a cover riding its
0.2 of play slides under the lip and does not catch the end.

Printing with a 0.4 mm nozzle (gated, in lines of 0.45): the thinnest
arm (T08, 1.3) is 2.9 lines, the rail 3.6, a tooth's land 2.2 and a lip 2.0,
the thumb lip 3.8; the slit and the channel are gaps of 2.7 and 2.4
lines; the bump's tight side is an R0.9 round; the wordmark starts 0.8,
nearly two lines, past the firmest cover's slit (it sits 3.6 from the
bar's end and is 29.4 wide for that). The one fit a 0.4 nozzle's accuracy can
close is the rail in its groove, 0.1 a side: if T07 drags, the groove
goes to 1.9.

Real-world cases, each gated (the materials stay as they are: the face
and the button PLA now; later the shell ASA and the blue parts PETG):

- A pocket: the lip rides a lining, and the closed stop takes about 45 %
  more to leave than to enter.
- Print error and the rail's play: 0.1 of each a side moves a stop's
  press 0.2 on one side; the pair keeps at least 0.3 between them, the
  press over a crest stays inside the 1.2 slit at 2.2 % strain, and the
  flank stays 0.1 off the wall.
- Heat on the PLA face, and wear: the teeth carry about 23 MPa of
  standing contact at rest, the only standing load on the face. If a hot
  day or wear takes the rest press and 0.1 off each crest, the cover
  still clicks (about 3.2 N to open, 2.3 to close), the rims still stop
  it and the lips still hold it: it fails to a slightly looser hold, not
  to a cover that falls.
- Grit and lint: 0.4 behind the bump in the channel, the channel open to
  the tray's corner at the bottom and a pocket past the bump at the top;
  the rail's groove open at both ends.
- Fatigue: the arm's root is an R0.8 keyhole, 1.2 % strain a click.
- The face in PETG later: PETG on PETG grips harder (friction about
  0.5); the clicks rise to about 6.9 N to open and 4.4 to close with
  B01's arms and nothing self-locks (the steepest ramp plus friction 67
  degrees). Reprint P3 against the PETG face and choose the arms again.
- Not designed out: a hot car softens PLA as a material; the face may
  warp past 60 C whatever the geometry, and the track with it. The
  manual says not to leave it in the sun until the face is PETG.

What this replaced, and why: the twenty-eighth cut's springs were PLA
leaves in the face's walls whose bumps (R0.6, 0.25 of reach) rubbed the
cover's flanks over 16 of every 19 mm and seated centred in a V-notch.
The owner, after a day with the railed T07: the PLA wears, the slide
gets "looser and looser", rattles, "at the top it never fully closes"
even before the wear, and shaken hard at the bottom "the cover flies
off". Both rims stood 0.5 off the cover, so only the detent placed it,
and a detent centred in a notch has no force at its centre: the cover
hung anywhere in its play, low under gravity, and every 0.1 of wear on
the PLA bumps was 0.1 more of it. Stowed, the lips (broken for the
leaves) held 3.9 of the cover's 10.5 mm flank a side. The rigid posts
before the leaves were what the owner saw on the field body ("bumps are
not a stop"); the corner-arc bumps after them held nothing.

The thumb lip is centred on the bar (it was 11.6 off-axis, and an
off-axis push yaws a bar five times wider than it is tall) and 2.5 thick
on a 0.8 root (1.5 snapped under the shove a stuck cover needed). The window's bottom rim is the
stowed cover's stop and its top rim the closed cover's. Its front edges
are chamfered as the horizon's lips are, 0.8 on the bottom rim and 0.4 on
the sides, so the open stow zone reads as the second line of a cut tray
and the bar sits between two lit edges. The tray's floor is plain plate
in the face's colour. The four cells are 7.5 mm bores through the floor with a 0.8 mm rim,
over the shell's own bores.

The cover drops 19.5 mm to shoot; the travel is derived: the window's
top rim to its bottom rim, less the cover. 16.5 mm tall, it blankets the 7.5 mm cells by 4.5 a side when closed
and its top edge clears the field cone when stowed. Both are gates, as is
the closed cover blanketing every cell (the firmware's cover-closed test
needs all four dark). Closed, its front sits 0.2 below the groove floor. Its
lip, 20 mm wide and 2.5 thick with a 0.8 mm root, centred on the bar (33.4 to 53.4 off
its left end, the wordmark ending 0.4 before it) and 1.5 mm proud of the
face (a thumb needs 16; at 1.0 a glove could not lift it), is what the
thumb pushes down and lifts back. Dropped, the cover sits in the open
stow zone in plain view, the bar's top 0.2 below the face.

Loading: the face's own floor closes the track, so the cover goes in
from the front, at the loading position: its top edge level with the top
of the gap in the lips (its bottom edge at Y 11.4, between the stops),
wordmark up, the groove on the rail. There its rigid top and the stiff
upper part of each arm (above 6.0 from the bottom edge, where a 0.7 fold
would strain PETG past 2.5 %) stand over the gap, and so do its bumps:
press it in, the bevels fold the arms' lower ends 0.7 under the lips
below the gap (1.1 % strain at worst), the bumps drop into the channels
clear of the teeth. Then slide it to either stop. The gap is above the
stowed cover and under the closed cover's lower part, so at both stops
the cover's stiff part is under a lip: pried at its free end it rises at
most 0.47 closed and 0.28 stowed (gates). Out the same way, at the
loading position. (Gated geometry only: try it on T07 first.) To service it: out from the front at the
loading position, the face stays. The face is glued to the shell's plate
(the joints section); there is no screw anywhere in the body. T06 (the
face's corner) and T03 (the plate's corner) are the joint's coupon pair. The horizon channel on the left wall still
exposes 1.5 mm of the face's back edge at its front end and 1.8 of the
frame's inner face at the rear: with the screws out, a nail lifts either
part there. No knife on the blue.

### The shutter

One printed part, the plunger B02, and the 6 x 6 tactile switch on its
two leads. No retainer, no fastener, no glue. The shell holds all of it;
the face is only a cover over the mouth (twenty-ninth cut, 2026-11-24).

Where it sits (thirty-sixth cut). On the top deck at the X- end: the
right hand's end with the screen toward you (the X+ end, where it was drawn,
is the left hand's). The whole mechanism below is unchanged: it is drawn in
the deck frame it was designed and tested in and mirrored across the body's
centre in X (`PLACE` in shutter.mjs), its axis at X 12.9, the pod joining
the left wall; the mechanism is symmetric about its own axis, so the mirror
changes nothing in it, and its gates read the shell mirrored back into that
frame. In this section "X" along the deck is mirrored and "the right wall"
is the left. What the move touches in the body is gated there: the pod
clears the camera nodes in plan and every front part on the carrier sits
4 mm or more below its inner face, in both builds; the mouth clears the
camera pockets.

How it got here. The first printed pod (2026-11-21) stopped 0.5 above the
switch, its retainer cup held nothing and its teardrops were for the
printer; the pinned floor plate after it could not be assembled; the
first front-entry chamber left 0.2 under its ceiling. Then the guide was
opened to the front and the face became its front wall, 0.4 off the cap.
That put the round 17.6 flange 1.4 into the face's back: with the face
on, the button was clamped (13.9 mm^3 of plunger inside the face from rest
to the bottom of the press; T05 was pressed without a face and no gate set
the two together). It also put the face's top 0.4 in front of the cap,
where a fingertip bottoms. A pocket in the face for the flange fixed the
clamp; the owner asked for the technical answer instead: take the face
out of the mechanism.

Now: a pod under the top wall from X 94 into the right wall (Z 19.3 to
the plate, 6.4 above the carrier, 1.9 clear of CAM 4's XIAO, 10.9 above
J1001), the cap's axis at X 105.5, Z 30.8, set so the flange's front stops
0.3 short of the face's back. From the deck down:

- the bore: closed and round, 14.6 across and 2.3 deep, with six 0.2 x 0.8
  ribs (one each side, two 60 degrees each side of its front and of its
  rear) so the 14 cap runs on six lines 0.1 off each over 1.9 of guide.
  In print (the front plate on the bed) its rear half is the overhang: a
  flat ceiling 0.4 behind it below its last millimetre, round only at the
  deck. 1.8 of deck stands between the bore and the face. A 0.4 collar
  round the cap, clipped by the deck's front edge;
- the step: the deck all round the bore, the 17.6 flange 1.5 under it at
  the sides, the rear and now the front: the plunger cannot leave through
  the deck nor walk toward the face;
- the chamber: 18.6 wide and 6.2 tall, closed at the rear, open at the
  front through the plate's top-right corner (the mouth), which the face's
  back covers and nothing else; through its rear wall the switch's
  passage, 8.8 wide and 4.6 tall from the floor's level, running back
  through the front cavity's ceiling to the carrier's ledge and 1.6
  behind it, 9 long (fifty-third cut);
- the floor: flat, the switch sits on it under the cap, with two 3.6 mm
  leg channels through it from their front walls out through the pod's
  rear face, each flared 0.8 a side where it leaves the pod. The channel
  nearer the wall narrows over its front 1.2, with a 45 degree lead-in
  behind, to the leg's thickness less 0.1: that front leg presses into
  PETG crush ribs and stops against the channel's front wall with the
  switch 0.05 off the axis. The other channel runs full width to a front
  wall 0.6 further on: that is the lead channel, and a 1.5 joint on its
  front leg, which stands 0.4 ahead of the leg's own face, never stops
  the switch short of the ribs (it did, by 0.4, in this cut's first
  form). The ribs are the switch's hold fore and aft; the flange 0.3
  above it holds it down. The channels end in a wall 2.1 behind the plate's inner face
  (inside the plate in the soldered build, 3.7 behind its front): nothing
  of the switch passes the plate.

Why from the rear (fifty-third cut). The switch's two leads are soldered
along its legs and hang below the floor. The channels used to run out
through the plate and the switch went in through the mouth: a bare leg
passed the plate's 4.4, a lead never did, so the switch had to tilt at the
mouth, and tilted it did not go under the flange. With the plunger in, the
switch did not fit; with the switch in, the plunger did not (the owner,
2026-12-01, on the printed coupon; 3.6 channels flared at the mouth were
tried first in this cut and were not enough). From the rear the switch is
taller than the cavity's headroom: on the floor its top is 1.8 above the
front cavity's ceiling, which sits 2 in from the top wall (the ledge's
width). So a passage: the chamber's rear wall and that ceiling are cut
through, the switch's width plus 1.4 a side and its height plus 0.3, from
the pod's rear face back to the ledge and 1.6 behind it, 9 for the 6 deep
switch to rise in blind, 1.5 fore and aft (in the soldered build the pod
sits 2.1 off the ledge, so the passage runs 6.9 on behind it, into the
top wall over the cavity). Core out, the switch comes forward in the
cavity under that ceiling, rises into the passage, up against its
ceiling (that leaves its base 0.3 above the floor's level), and slides
forward onto the floor over its 0.6 chamfered rear edge, legs into the channels' funnels, under the hanging
flange and 0.3 under it, leads trailing in the open, until its front legs
meet the front walls. The passage is the guide: 1.4 of slop a side
lands a straight leg inside the 3.6 channel (1.55 off its line at worst,
against 1.8), the 0.8 flares take a bent one, and lead joints up to 2.3
across pass through it too (in the soldered build they ride level with
the front cavity's ceiling; 8.2 passed a 1.7 joint and no more). In
print the passage is a slot up from the chamber's rear bridge to the
ledge, its end an 8.8 mm bridge in the top
wall; the chamber's closed end stays the 18.6 mm bridge it was.

The leads. Solder them to the two legs of the lead channel, one front and
one rear: on a 6 x 6 tactile the two legs 6.5 apart on one edge are the
same pole, so one leg of each edge on the same side is the switch. Lay
each lead along its leg, pointing down, and heat-shrink the joint: the
joint rides along the 3.6 channel and the lead hangs through the floor
into the cavity on its way to J103 (a sweep gates a 1.5 mm joint on each
of the two legs the whole way in, with 2 mm of lead under it). The rib
channel's two legs stay bare; if the leads already sit with one on that
side, turn the switch 180 degrees in plan and they land on the other.
One thing the rear entry costs: a tug on the leads now pulls the switch
backward, out of the ribs' grip and into the passage (it used to pull
into the channel's end wall). So the leads stay slack, with a loop
before J103, and the core goes in without dragging them. If a switch
ever walks back the cap sinks 4 mm with no click: core out, push it
home again. A dab of hot glue in the passage behind the seated switch
is the belt and braces.

The arithmetic is a gate: the floor + the switch's whole height (4.3, base
to actuator top) + 0.3 of free play = the flange's underside on the step;
the first 0.3 of press is free, the next 0.25 is the click; the press goes
into the floor, nothing is loaded in tension. If the bench's switch is not
4.3 tall, `shutterSwitchBody[2]` is the one number.

The order is forced by the closed bore and proved by sweeps: 1. deck down,
the plunger rides in on the floor through the mouth, its cap 0.2 under
the step, and at the axis lifts into the bore until its flange hangs on
the step; 2. core out, the switch rises into the passage (a 12 mm lift,
swept) and rides in from the rear, flat on the floor under the hanging
flange (0.3 under it), legs in the channels, until its front legs are
home, the wall-side one in the crush ribs; 3. the face, before or after
the switch: it is only a cover. A switch already seated blocks the
plunger's ride (a gate): plunger first, switch second. The chamber is set by the
switch (flange 1.6 + free 0.3 + switch 4.3 = 6.2), and the whole plunger
must fit in it to ride under the deck: flange + guide + proud + 0.2 = 6.2,
so with the 4.3 switch the guide is 2.3 and the cap stands 2.1 proud (the
owner kept the switch; a 6 x 6 x 7 one, same footprint, would leave room
for a taller cap and a deeper finger well). Service: core out, the switch
pulls back out of its channels and down through the passage; the plunger
stays in its bore for the body's life.

The cap's top is dished: an 11 mm sphere cap 0.4 deep (`shutterCapDish`)
inside a 1.0 flat rim before the chamfer, so the finger finds the centre
without looking (the owner's ask, 2026-11-21). The dish prints as five
0.08 layers, up in print. A gate probes the rim in material and the
dish's centre empty.

The finger. A pad is soft: pressing the cap it wraps round the cap's edge
and can bottom on what is around before the switch clicks. A gate models
the press as a flat round punch (the cap) into an elastic half-space (the
pad, 0.1 MPa): at 2.6 N, the top of the usual tactile switch, the pad
sinks 1.86; it would reach the collar's recess at 2.39, the deck at 3.14
and the face's top, now 9.1 from the axis and 2.1 in front of the cap, at
3.31: 0.53 to spare, the collar the nearest. (With the face 0.4 in front of
the cap and the cap 2.0 proud it was 0.36, at the face.) The face's top in
front of the cap is flat and 0.3 below the deck: a finger sliding forward
meets no edge.

The feel: 0.3 of free travel, then the click within the next 0.25, then
the switch's own stop, pressing into the floor. The dish finds the
centre. `previews/KINO_CARRIER_SHUTTER_SECTION.png` is the section through
the axis: the closed bore, the flange short of the face, the cap at rest
and at the click. T10, the face's top-right corner, held over T05 with the
real switch and B02 in it, is the button as it will be in the body.

### The card

The photographs live on the P4's own microSD card (the firmware's
`storage.c`, SD slot 0), and they leave the camera over Wi-Fi (Roll) and
USB (Studio), so the card is a service item. It comes out with the core:
lift the rear frame off its two latches and the whole stack comes with it,
the slot on the P4's top edge in the hand. The card hatch of the thirtieth
cut (B03, a plug in a notch in the top wall, and T11) was a second way to
the same card and is gone (thirty-eighth cut); the top wall is whole.

Where the slot is. Guition's structure drawing of the board
(`JC4880P443C_I_W_Y`, its vector rear view, drawn as seen through the
board) shows an 11.9 mm slot mouth on the module's top edge. Scaled by
the four inserts' measured 61.9 x 54.8 pitch (the drawing agrees to 0.15 %)
and mirrored as the dev carrier found, it is at body X 64.4 to 76.4, its
mouth 0.9 inside the module's top edge (Y 67.9). The same mapping puts the
three ports within 0.1 of `placement.py` and SW3 15.5 right of the
top-right insert, as ECN-0004's bench note has it; the vendor's photograph
of the board's back shows the silver push-push socket on that edge, with
BOOT and RST further left. That is `OFFICIAL_CAD`, not `MEASURED`. The
drawing does not give the socket's height: the card's plane is taken at
0.4 to 1.4 in front of the P4's back face (a 1.8 socket on the component
side), its seated end 1.0 past the mouth and its spring 3.5
(`tfCardZ`, `tfCardProud`, `tfCardEject`, PROVISIONAL).

### Two builds: socketed and soldered

One generator, two cases, set by `KINO_XIAO`. The default, `socketed`, is
the dev camera: the four XIAOs plug into 8.5 female headers on the carrier
(with the 2.5 insulator of their own male headers, PROVISIONAL), so they
come off to reflash, swap or probe. It is the build in `print/`, 53.7
deep, every gate. `KINO_XIAO=soldered` is the final camera: each XIAO
reflowed flat on the carrier by its castellated edge, no header, 11.0
thinner (42.7). It is print-ready in its own release (thirty-eighth cut):
`KINO_XIAO=soldered node generate-carrier-body.mjs` writes
`.candidate-soldered/`, and `KINO_XIAO=soldered node promote.mjs` validates
and promotes it into `final/print/` and `final/coupons/`, with its report in
`final/reports/` and its renders in `final/previews/`; it passes every gate.
It needs a carrier with castellated XIAO footprints, a PCB change.

The carrier does not move between the builds; everything in front of it
moves 11.0 back. That leaves 16.0 between the carrier's front and the face,
and the dev shutter's 17.6 flange needs a 21 mm pod. So the pod's rear end
is no longer a fixed Z: it follows the chamber (`shutterPodBehind`, 2.2
socketed, 2.1 soldered), Z 19.3 in the dev build as before. And the
soldered build has its own smaller round button: the pod must end 1.0 in
front of the carrier, so the flange is 12.0 at most; with the gated 1.2
lip and the cap's 0.3 a side, a 9.6 bore and a 9.0 cap. The cap stands 2.7
proud over a 1.7 guide (guide + proud is 4.4 in both builds, fixed by the
4.3 switch), 1.3 guided on 9.0, the same 0.14 as 1.9 on 14.0; a 6.0 x 0.3
dish, a 16.0 collar.

The fingertip gate. A smaller cap sinks further into the pad, and at the
dev switch's assumed 2.6 N click the pad would reach the collar's recess
with 0.41 to spare against the gate's 0.45. No geometry inside the limits
passes, and the gate is not loosened: the soldered build specifies the
160 gf (1.6 N) version of the same 6 x 6 x 4.3 switch, the same body and
height, so the pad indents 1.78 and the gate passes with margin. The dev
build keeps the bench's switch (2.6 N, PROVISIONAL until measured).

### The quickswap

There is one P4 and two bodies, so the electronics move between them. The
whole stack comes out as one core: the rear frame, the P4 with its cell,
and the carrier with its nodes, held to the P4's standoffs by four M2 screws (M2 x 8 through the head
bracket's feet since the fifty-sixth cut). Nothing in the body holds the stack but the frame: the
ledge in front of it, the foam behind it, the carrier's edge on the
walls' eight crush ribs. The camera heads touch nothing. No tool is needed.

(The first version left the carrier in the body: set-screw pins, and four
catches in the walls. It moved the P4 alone; the owner wanted the whole of
the electronics out, so it is withdrawn.)

Nothing printed bends across its layers (thirty-sixth cut; the owner, on
the frame's printed springs: "will the frame not have a high risk of
snapping off", then "keep the printed spring", "completely 3d printable",
no heat-set inserts). The first version's latch arms and P4 hooks grew up
from the frame and bent across its layers, the weakest way a print can be
loaded; they are gone.

- **The screen pocket.** A 1.2 mm wall on the frame's inner face round the
  module's outline, 0.15 off it, up to Z -2.0: 2.6 mm up the module's edge
  with the stack home, 1.8 with the module sitting on the uncompressed
  foam. Ten crush ribs (0.8 wide, 0.3 proud: 0.15 into the edge), three
  along each long edge and two at each end, clear of the stops; the module
  is pressed in glass first and held by its edge, like the camera heads in
  their pockets. The ribs only crush, nothing bends. They must hold the
  stack drawn out of the cavity (20 N, PROVISIONAL): test it on the printed
  A03 with the real module before trusting a swap.
- **The latches.** In each side wall's outer skin near the rear, a bridge
  1.2 x 8 x 28 (Y 38.7 to 66.7, above the horizon channel), held at both
  ends, freed by the lug's slot behind it and by the groove at Z 3.0
  deepened through the skin as a V (nothing in it bridges in print). It
  lies along the wall, so it bends along its own layers: 1.29 % for the
  lug, 14 N to spring it, so the frame presses home by hand. A tooth on its
  inside (a flat stop, a 45 degree ramp behind) drops into a window in a
  rigid 1.8 x 23 lug on the frame (sixty-sixth cut; 1.8 x 10 broke off
  three prints out of three; the slot in A01 is unchanged), its middle 10
  filleted 1.0 at 45 degrees on its inner face into a flared slot mouth
  and its ends filleted the same along the slot, so the section at
  the frame is 2.8 x 12 in the middle and 1.8 x 25 overall (forty-first cut: the second A03's lugs snapped at
  the root when the supports the slicer had put under their windows were
  pried off; the windows bridge, supports stay OFF); the lug runs 0.2 off
  the slot's inner wall, which backs it, so the lug only ever pulls along
  its length. The
  foam pushes the frame 0.1 back onto the teeth. To release: a nail in the
  deepened groove pulls the bridge out, and the frame lifts.
- **The stops** (thirty-sixth cut; the owner: a positive lock, "but not
  firmly enough that the latches will snap off during assembly"). Four
  rigid 1.8 x 8 PETG fingers on the frame run down the 2.5 mm gaps at the
  P4's short ends (Y 10 to 18 and 52 to 60, beside the pocket's ribs) to 0.3
  behind the carrier's back edge. The foam keeps the stack forward on the
  ledge, so nothing rattles; the fingers are the hard stop behind it, so
  the stack cannot move back more than 0.1 to 0.5 (over +-0.2 of shell,
  carrier and frame) even in a drop. They never touch when the frame goes
  on, so assembly is the foam's 16 N and the bridges' 14 N, never a
  preload. Dropped, the stack lands on the fingers (4 x 1.8 x 8, 300 N
  against buckling), the fingers on the frame, the frame on the two
  teeth: 64 N on each bridge at 100 g, 17 MPa along its layers. Each finger lands on
  1.1 mm or more of the carrier's back edge wherever the carrier floats; that
  edge bare there is PROVISIONAL.

The frame prints rear face down, so the lugs, the pocket and the fingers
grow up from it; the rear face is plain since the fortieth cut (the thumb
grooves and the symbol cut into the bed face lifted the first print). A swap: a nail in each latch's groove, lift the core; into the
other body, carrier first, until it lands on the ledge and the heads find
their pockets; press the frame's ends until the latches click.

Open: the shutter's lead. The switch lives in the shell's pod and its lead
plugs into J103 on the carrier's front, so it tethers the stack. Until it
has a mechanism of its own, pull the core 25 mm, reach in and unplug J103,
then lift it out; that needs a lead about 120 mm long, not 80.

The stack only fits a body of its own build (the socketed stack is 11 mm
deeper). Moving the P4 between the dev and the final carrier is the
carrier's four plastic screws and J100, on the bench. Since the card is on
the P4, it comes out with the core.
`previews/KINO_CARRIER_QUICKSWAP.png` is the whole stack lifted out.

### Assembly

Six steps, 1 to 6. (Until 2026-12-09 they were numbered 0 to 6 with an
empty step 2; the register's step column follows the new numbers.)

1. The core. Before anything goes in: flash and test the P4 and the four
   nodes (`hardware/PRODUCTION.md`; the P4's USB ports are unreachable with
   the shell on), and fit the four M2 8 mm male-female standoffs into the
   P4's own brass inserts (it ships with them; add no heat-set inserts).
   Set the carrier on the standoffs and onto JP1; no screw yet. A cell on
   CN4, if the unit has one, held to the P4 with a strip of foam tape,
   before the carrier goes on (the cell and its wiring are OPEN-01 in
   `hardware/README.md`; the carrier README's bring-up step 7 with an
   SW6106 does not apply to this body). The nodes in their sockets. Then B03,
   the head bracket, over the four heads, chamfers toward them, its four
   feet over the carrier's four holes: press it down with both thumbs;
   each head finds its window, rides onto the two ribs and is pushed
   square onto the window's two plain walls, the bracket draws the four
   to pitch (the flexes give), and the feet land on the carrier. Four
   M2 x 8 pan heads through the feet into the spacers, snug, no more: the
   bracket is now part of the carrier, and the heads are held in its
   windows as they were in the printed comb. Its four bosses go into the
   four funnels as the carrier goes in, the comb's own lead-in. The core: four C02 foam strips into A03's groove (two of
   101 mm, two of 60 mm, adhesive down, butted at the corners), then the
   stack pressed glass-first into A03's pocket until the module's edge is
   past the crush ribs all round. It stays a core from here on.
2. A01 deck down in the hand, face off. The plunger first: B02 in
   through the mouth in the plate's top corner at the X- end, flange down
   on the floor, cap toward the deck; slide it back until it is under the
   bore, then let it drop into the bore: the cap rises through the deck
   and the flange hangs on the step. Then the switch, from the rear, core
   out: actuator up, bring it forward in the cavity under the top wall at
   the X- end to behind the pod, lift it up into the passage (8.8 wide: it
   guides) until it meets the passage's ceiling, and push it forward: its
   base rides up the floor's chamfered edge, its four legs drop into the two channels' funnels (the two wired
   legs in the channel nearer the lenses, the bare ones nearer the wall),
   the leads hanging down into the cavity; push on flat along the floor
   under the flange until the bare front leg presses into the crush ribs
   at its channel's front and the wired one meets its front wall (a firm
   push, a felt stop; the switch's centre lands under the cap). Turn A01
   deck up; press the cap: it clicks. In this order only: a switch
   already in blocks the plunger's way to the bore. Plug the lead's JST XH
   housing into J103 on the carrier's front as the stack goes in (step 5):
   J103 is inside the cavity and unreachable once the stack is in. The
   plunger stays in the bore whichever way up the shell is held: the step
   holds it all round and the switch under it holds it up.
3. B01 cover into A02's window from the front, stowed: wordmark toward the
   face's front, lip toward the horizon (the top), its groove on the rail.
   The lip at the top and the wordmark reading right show it the right
   way up. Slide it to both detents: that is
   the face subassembly's test, done before it goes near the shell. The
   lips hold it from falling out forward, so with the shell front-up on the
   bench and the face lowered back-down onto it the cover cannot drop.
4. Before the core goes in: A02 onto the shell's
   front, the shell's plate closing the track and the face's back closing
   the button's mouth: a bead of medium CA round the plate's front, 3 mm
   clear of the window's floor and the mouth, the face pressed down flat
   with the reveal even all round and held 60 s (the face jig J01 holds
   it: the quality table's row). The core goes in at step 5, after the
   glue has cured. The face does not come off again. To service the cover: out and in
   from the front at the loading position. The button: core out, the
   switch pulls back out of its channels and down through its passage
   into the cavity; the plunger stays.
5. The core in, carrier first, thumb pad to the right, the shutter's lead
   on J103 as it goes (step 2): the carrier lands on the ledge all round
   and the bracket's plate rides into its relief, the four heads into their
   pockets, touching nothing (the heads are located to the carrier through
   the bracket, the carrier to the plate by the ledge and the ribs,
   fifty-sixth cut). Press the frame's ends until both
   latches click. The seated frame
   squeezes the foam onto the glass's margin and the stack onto the ledge;
   the latches hold the frame. No screw into a board, none in the frame.
6. Power up. The carrier's three status LEDs are not visible with the frame
   on (three slots in the bottom wall did nothing for the body; the screen
   carries status); read them with the frame off. Close the cover: the
   firmware's cover-closed test must see all four cells dark. Drop it: all
   four live. Press the button: it fires.

A battery change, a card, or moving the P4 to the other body: a nail in
each latch's groove, the core lifts out (the bridges are the wear part,
1.29 % along their layers per swap).

The carrier's USB-C comes out through a plain rounded opening in the bottom
wall at the right (the 45 degree gable that dodged the bridge was a house
drawn on the wall; the 13.4 mm bridge is inside the wall). The P4's own USB
ports are reached through the carrier's window only with the shell off.

Previews: `previews/KINO_CARRIER_FRONT.png`, `_OPEN`, `_FLAT`, `_LOW`,
`_REAR`, `_TOP` and `_SIDE` are the colour views from `render-parts.py`
(each part's STL in its material's colour, triangles split to 5 mm so the
painter's order holds); the `<ID>-*_PRINT.png` views are each part in print
orientation from `render-stl.py`, with `A02-KINO_CARRIER_FACE_BACK.png`,
`A02-KINO_CARRIER_FACE_EDGE.png` (the A02 mark in the bottom edge),
`A03-KINO_CARRIER_REAR_FRAME_INNER.png` (the gasket groove), `A01-KINO_CARRIER_SHELL_LEDGE.png` (the ledge, the rear
pin holes and the open channel), `A01-KINO_CARRIER_SHELL_FRONT_HOLE.png`
(the shell with the face off: the slot and the mouth at the top-right)
and `T05-KINO_COUPON_DECK_INNER.png` (the pod coupon from the cavity side:
the pocket, the two leg channels with the ribs in one), `T05-KINO_COUPON_DECK_REAR.png`
(the same coupon from the cavity side: the switch's passage into the chamber's rear
wall and the two flared channels under it, where the switch goes in). `KINO_CARRIER_EXPLODED.png` (labelled by ID) and `_EXPLODED_SIDE.png`
pull every part apart along the depth axis: A03, the electronics stack
(green) with its glass, A01 with B02, A02, B01; the foam strips and the switch are too small to show.
`KINO_CARRIER_SHUTTER_SECTION.png` is the section through the shutter's axis; `T10-KINO_COUPON_FACE_SHUTTER.png` and `_BACK.png` the face's shutter corner;
`P3-COUPON_PLATE_B01_T08_T09.png` is the three covers on their bed;
`A02-KINO_CARRIER_FACE_DETENT.png` is the left wall's teeth and channel
with the cover's arm and bump, in plan closed and stowed and in section; `T06-KINO_COUPON_FACE_CORNER.png` and `_BACK.png` are
the face's corner coupon. Every cut's renders are kept under
`docs/assets/making-of/carrier-body/` by `archive-previews.py`, for the
making-of page (`docs/MAKING_OF.md`).

## Gates

`node generate-carrier-body.mjs` writes `.candidate/` and runs 230 gates,
throwing on the first failure (`KINO_SOFT_GATES=1` collects them): the depth
chain re-added over the lens band, the lens front 1.0 short of the pocket floor and the head bracket's plate in its relief under it, the
module PCB with the plate to land on, the battery bay tall enough for the cell
and clear of the spacers and the outline, each part one solid (the pins four,
the button two), the face on the shell and the electronics dummy clear of
every part with only the wall ribs inside the nominal carrier's edge, every pocket
open with its funnel and nothing in it, the carrier free up to the ribs and landing on all eight, the field cone (bore then cone, two probes) clear
of the shell, the face and the stowed cover at every station, the closed
cover blanketing every cell, the ledge standing round the whole cavity and
bearing on bare carrier edge inside the front-face keep-out, nothing of the
body within 1 mm of any carrier screw head, the stack refused turned round,
every frame insert hole open in the wall end with a 1.0 mm ring of wall
round it, every frame screw hole and counterbore open through the frame,
the counterbores inside the frame's chamfer, the frame's screw reaching
its insert and short of the floor, the walls carrying the holes without a
boss, the frame refused turned round, every face screw hole and
counterbore open through the plate with a full ring of plate under the
head and the head flush and clear of the stack, every face insert hole
open, blind with 0.8 of face ahead and a 1.0 mm ring of face round it,
the face's screw reaching its insert, the stations off the mouth and the
pod, the carrier's sweep
from the rear clear up to the ledge with the pod above it, the USB plug and
the frame window over the whole
active area with 3 mm of border, the cover on the top rim closed and on
the bottom rim stowed, its bumps resting pressed on the teeth's far ramps
at both stops, touching nothing between the clicks (a 0.25 mm sweep) nor
mid-travel with 0.09 of play either way, the bumps under the bevels and
the channels' ceilings, all four teeth standing and the channels open
between them, the arms' stiffness, strain, click and hold, the slits open
and clear of the wordmark, the lips along the cover at both stops and the
lips holding the cover at both stops, the cover pressing in at the loading position, T08 and T09 running as B01, the rail standing the window's full height, the groove open end to end, the rail in the groove at both stops and between, the rail down the middle of the four cells, the thumb lip on the cover's axis, the cover refused turned round, stowed on the window's rim, the
wordmark inside the cover's band, the shutter's closed bore open from the step up and closed toward the face by 1.8 of deck, the step holding the flange all round, the chamber open from its closed rear end out through the plate, the switch's passage open from the ledge through the rear wall and the wall closed beside and above it, the passage sized to the switch and the funnels, the mouth covered by the face, the floor solid under the switch, the leg channels open from the pod's rear to their crush ribs, flared at the rear, the ribs gripping the front leg and each channel ending in a wall short of the plate with the switch stopped under the cap, six ribs in the bore, the order of operations swept (the plunger riding in under the deck and lifting into the bore, at rest 2.1 proud and dished, the switch rising into the passage and riding in from the rear flat under the hanging flange with its legs and leads through the floor, a seated switch blocking the plunger's ride), the actuator under the flange at rest by arithmetic, the plunger clear of the face through its whole press, a fingertip clicking before it bottoms round the cap, the pod joined to the wall and clear of CAM 4, the carrier's connectors, CAM 4's pocket and the face's stations, the stem positive
passing its bore, the strap tunnels open under their skin, the model mark
on the front in the upper field clear of the horizon's lip and the edge, the deck bare, every
print's overhang inside its named bridges, holes and pockets (each print
lists the places a face may point down past 45 degrees, a bridge, a hole
or a pocket where a support could not stand or its scar would never show;
anything down-facing outside them fails, with its position; a chamfer
counts only past 45 degrees, so every chamfer here is exactly 45) and on a
250 x 210 bed, the horizon above the track's lips with plate under the
grip, the battery bay with 10 % of swell, the foam's clamp on the stack and
six inserts' hold against it, the horizon channel as both pry points and open
to the joint, the first groove leaving wall outside the insert holes, the corner coupon
carrying a face screw station and the ledge, the strap coupon two strap slots, the face coupon its station and the left wall's lower tooth, the track coupon all four teeth, both rims and the cover's whole run,
every coupon labelled with its ID in material, the frame off the glass, the gasket
groove on the glass's margin, open, and its squeeze over the stack's
tolerance, and every coupon one piece on the bed.

`node promote.mjs` validates the candidates, copies the five parts into
`print/`, the five coupons into `coupons/` and the report into `reports/`,
sweeps stale files and validates again. There is no independent scan yet; promote says so every run.

## Print plan

The print technician's settings for the owner's PETG, written down so the
first print is not a guess. 0.4 mm nozzle; 0.20 mm layers on the shell, the face and the cover (the
cover's heights are whole 0.20 layers since the thirty-first cut: the bump
1.4, its chamfers 0.4 and 0.5 on the way in), 0.10 on the frame
(every one of its heights is then a whole layer), 0.08 on the
button. Orientations are in the parts table, each with its preview, and in
`release-set.mjs`; they agree.

| | |
|---|---|
| supports | off, on every part but one: the head bracket B03 prints on supports from the bed under its two rails and its plate's ends (its row below). No other part needs any: every down-facing surface is a bridge of 4.5 mm or less, a blind hole or a groove at the bed (the gate lists them per print, and anything else fails with its position). Supports here do damage: trees in the pin holes and the strap tunnels block them, trees in the gasket groove and the collar's recess fill a 0.9 and a 0.4 mm fit. If the slicer insists, set its overhang threshold so the 45 degree chamfers, the 49 degree groove flanks and the track lips' 48 degree undersides never trigger (faces steeper than 40 degrees from the bed unsupported) and keep bridge detection on |
| elephant foot compensation | 0.2 mm (the chamfers are a second defence, not the first; it takes the detent bumps' first layer, which is why they are 1.0 tall) |
| seam | scarf, painted onto the bottom wall; the grooves hide a seam only where it is straight |
| bridges | fan 100 %, bridge speed 20 mm/s, thick bridges off: the strap tunnels, the USB opening's 13.4 mm top, the pod's flat bore ceilings, the frame's gasket groove |
| face | 40 % gyroid with six top layers (1.2 mm) and two 100 % modifier boxes, 128 x 24 x 3.2 over the horizon band (Y 18 to 42) and 100 x 42 x 3.2 round the window (X 0 to 100, Y 0 to 42) (100 % over 128 mm bowed at the corners and kept moving for weeks); top solid lines monotonic along X on the face, the horizon's floor and the cover's front, line width 0.42, flow +2 %; no ironing (it gums at the nozzle and the gloss goes uneven); no modelled texture on the front (nothing under one layer exists, and a 0.2 relief reads as a sticker) |
| frame | 0.10 mm layers throughout (20 layers: the groove 0.8, the chamfers 1.2, 1.0 and 0.4, the 2.0 plate are all whole layers; at 0.12 none was), the first layer 0.20; rear face down since the quickswap: the lugs, the pocket and the fingers grow up from the inner face; a 6 mm brim, bed 85 C for the first layer then 80, fan off for three layers (set for the PETG frame; A03 is PLA since the sixty-fifth cut, and its PLA bed and first-layer settings are not recorded: the first PLA print records them, OPEN-10 in `hardware/README.md`): the first A03 (2026-11-29, no brim, grooves and a symbol in the bed face) lifted and was dragged; supports OFF everywhere: the lugs' windows bridge 7.6 mm, and the second A03's lugs snapped at the root when the supports the slicer had put under them were pried off (the P4 fitted its pocket) |
| cover | black PETG at 0.20 (the owner's choice, 2026-11-27; the cover's heights are whole layers at it), a 4 mm outer brim (the arms are 1.45 mm strips on the first layer and curled without one); minimum layer time 10 s with the fan at 100 % (after Z 2.8 only the 20 x 1.5 lip is printing and PETG slumps), or print the spare cover on the same plate; three perimeters make the 1.5 lip; the wordmark is a 0.4 engraving in the top, two layers, that needs nothing |
| the PLA parts | A02 and B02 in dark blue PLA: 0.20 and 0.08, bed 60 C, fan 100 % from layer 3, no enclosure heat. PLA softens from about 55 C, so the camera does not live in a parked car; the PETG parts take 75. The cover (PETG) slides on the face (PLA): a dissimilar pair, which slides better than like on like |
| the head bracket | B03 in black PETG at 0.20, feet down as the file lies, no brim: 82 x 63 x 25, about an hour and a half with its supports; the four feet on the bed, the legs climbing at 69 degrees, the two rails and the tails on supports from the bed (3 mm wide, their backs hidden over the XIAO row), the plate bridging between its blocks with supports under its two ends, the bosses narrowing upward, the windows, the bores and the driver ways vertical holes |
| the face jig | J01 in black PETG at 0.20, standing on its long edge as the file lies, no support, a 4 mm brim. One print; the one tool for every body after |
| seams | scarf, painted: the face's into the window's lower-left corner and into the horizon's left wall corner above it; the shell's into the left wall's horizon channel corner (vertical in print), not the bottom wall (the grooves hide a seam only on straight runs and it jumps at the USB and LED openings); the cover's into the edge-relief notch; the button's toward the rear |
| bed | 80 C under the PETG shell, 70 under the PETG cover, 60 under the PLA face and button. The rear frame is not in this row: 70 stood here for a PETG frame, its own row says 85 then 80 for the PETG frame printed with a brim, and A03 is PLA now with no setting recorded (OPEN-10). No brim, except where a part's row names one: A03 6 mm, B01 and the P3 plate 4 mm, J01 4 mm |
| shrink compensation | 0.2 % in the slicer, every PETG part (T01, 2026-11-21: the 100.0 bar printed 99.8 uncompensated and 99.9 on the second plate, inside a calliper's 0.1). The model is never scaled |
| cavity | 0.5 mm a side as modelled; do not scale the shell to fit, measure the coupon |
| the track lips | slow the overhang perimeters on layers 7 to 16 of the face (the lips' 47 degree undersides); their roughness comes out of the 0.2 of play |
| regenerating | after a number changes in `params.mjs`: `npm i manifold-3d` once in the repository root, then `node generate-carrier-body.mjs` and `node promote.mjs` in this folder; a failed gate names what moved; `KINO_XIAO=soldered node generate-carrier-body.mjs` builds the final camera (XIAOs soldered, 42.7 deep) into `.candidate-soldered/`, never promoted |

Coupons before the full print, in `coupons/`, each cut from the real part
with a box so a fit proved on the coupon is the fit in the part; same print
orientation as the parent; each with its ID engraved in the face that is
up in print. The two
pairs that print together ship as bed plates, `P1-COUPON_PLATE_T01_T02.stl`
and `P2-COUPON_PLATE_T03_T04.stl`, 10 mm apart, so a print job is one
file; `P3-COUPON_PLATE_B01_T08_T09.stl` is the three covers, B01 (no mark)
between T08 (softer arms) and T09 (stiffer), 6 mm apart, for the fifth T07. The first round (2026-11-21) set the shrink at 0.2 %, found the
8.7 pocket loose and refused the head-pocket feet and the frame pilots;
the second round (the same day) found the 8.1 pocket (`camBody` 7.9 +
0.2), the bar at 99.9, the carrier's corner flat on T03's ledge, and a
pod that would not take the plunger (0.2 of headroom) or the switch, so
T05 is a new piece again; the pins' hold on T03 and T04 is still to be
reported. Pass criteria, in numbers:

| Coupon | What it proves | You need | Pass | If not, the number |
|---|---|---|---|---|
| T01 + T02 on one plate (done) | the printer's shrink (0.2 %); which pocket width holds the head (8.1) | callipers; one camera module seated on its XIAO | the bar measures 99.8 to 100.0 with the compensation on (99.9); on the gauge, the head pushes into one of the 7.8, 8.1 and 8.4 pockets with a thumb and does not fall out inverted, the lens centred in the bore by eye (8.1, "fits perfectly") | `camBody` 7.9; `lensBoreD` (bore). The T02 in the set now carries 8.4, 8.7 and 9.0 with the four-wall ribs, for one head again if T12 asks for it |
| T12, the ledge ring (print NOW, before A01) | the carrier on the wall ribs: the real carrier with its four modules into a 9 mm ring of the shell's walls round the ledge, in the open | the carrier with its four XIAOs and heads | the carrier slides into the ring free, the edge rides the ramps and lands on the eight ribs with a push of the palm, flat on the ledge all round, seen through the open front; inverted, the ring hangs on the carrier by the ribs' bite; pushed back out by the carrier's ends it comes free without a tool | `cavRibProud` (0.6: if the carrier will not land, 0.55; if it rattles, 0.65); then A01 prints. One head's float in a 9.0 pocket is T02's (print its new cut if in doubt) |
| T03 + T04, reprinted with the 6.0 walls (T03 now 26 x 49) | the ledge under the carrier's corner (done on the first piece: flat), a piece of the plate's flat front as the glue land, the strap tunnel and slots | the carrier, T06, medium CA, 0.3 m of 2.5 mm cord, 10 kg | the carrier's corner drops into T03 and sits flat on the ledge with no rock (done); 100 N on T04's cord, no tear at the 1.2 mm skin; T06 glued flat onto T03's front with a bead of medium CA, held 60 s: after an hour the two cannot be pulled apart by hand or pried with a nail at the reveal, and the window's corner shows no glue | `strapSlot`, `strapTunnelSkin` (`ledgeW`, `carrierClear` confirmed); the glue itself if the joint peels |
| T06 (blue PLA), with T03 | the face's flat back as the glue land, the window's left wall with its channel and lower tooth | T03, medium CA | the back prints flat (a straight edge across it shows no light); glued to T03 it holds (above); the window's channel prints clean under its 45 degree ceiling, the tooth's land is flush with the wall and its ramps are crisp | `sliderChannelD` |
| T07 (blue PLA) with B01, T08 and T09 (black PETG, 0.20, on P3, with a 4 mm outer brim), sixth piece | the slide: the whole window band with the rail down it, both walls with their channels and taller teeth, the lips with their loading gaps, the two rims, the cells; the 3.0 cover with its groove, its two spring arms and taller bumps, and the 2.5 lip | the printed cover; any flat plate held behind the coupon for the shell's plate | at the loading position (its top edge level with the top of the lip gap) the cover presses in from the front, groove on the rail, without force and without a crack; then each of B01, T08 and T09 in turn: it clicks closed and clicks open under a thumb, about 5 N, and runs free and straight between the clicks; closed, the top edge is hard on the top rim with no light between and no rattle when shaken, WITHOUT bending the arms; stowed, the bottom edge is hard on the bottom rim, and shaken hard it stays in; 200 cycles and both stops still have no play, no PLA dust on the bumps; in a jeans pocket, in and out ten times, the closed cover does not open. The fourth piece (the rail, PLA leaves in the face, 2026-11-23 and 24): ran straight, but the PLA wore, it got "looser and looser", rattled, never fully closed even new, and shaken hard stowed the cover flew off. The fifth (2026-11-27, the arms and teeth): "a good route", the click right, but loose at the stops until the arms were bent out by hand; T08 and T09 curled off the bed (their arm islands, hence the brim). The sixth (2026-11-28): "T08 is the one we go with", the 1.3 arm; B01 is 1.3 now and T09 1.45 the firmer reference. Still to say: whether a stop has play at 1.3, which stop and which side | `sliderRestPress` and `sliderClosedRestPress` (0.45 and 0.3 hold harder into the rims), `sliderToothDeg` (30 softer click, 40 harder), `sliderGroove` (1.9 looser, 1.7 tighter on the rail); the arm is set |
| the real B02 (blue PLA) then T05, third piece (done, 2026-11-21: "the button mechanism now works perfectly") | the slot and its ribs, the step, the chamber, the pocket, the leg channels, the mouth | the printed plunger, the switch with its two leads; a thumb over the mouth and the slot's front for the face | the slicer preview shows the four 0.2 ribs; deck up, the switch goes in through the mouth, legs in the channels, slides back and drops into its pocket; deck down, the plunger goes in with its cap in the slot and slides back over the switch to the round end, and cannot leave through the deck; deck up, the cap stands 2.0 proud, clicks within 0.6 of travel, returns on the switch, and runs 200 times without tick; shaken with a thumb over the mouth, nothing moves. If the plunger will not pass over the switch, or the cap does not click, report the switch's measured height, base to actuator top | `shutterSwitchBody[2]` (the switch's whole height), `shutterSwitchFree`, `shutterSwitchPocket` if the switch does not drop in or climbs out, `shutterGuideRib` [0.4, 0.8] if the ribs vanish, `shutterFlangeBoreClear` 0.7 in reserve |
| the new T05 (black PETG) with the switch and the new B02 (done, 2026-11-28: "shutter is good", on the pod as cut before its move to the top deck, the same mechanism), then T10 (blue PLA) over it (still to print, with the re-cut T05) | the closed bore and its six ribs, the step all round, the plunger-first order, the switch's crush ribs, the button with the face on | the switch with its legs, B02, tape or a clamp to hold T10 on T05's front | deck down, B02 rides in through the mouth and lifts into the bore; then the switch slides in under it and its rear legs press into the crush ribs with a felt stop; shaken, the switch does not move; T10 sits flat on T05's front (the flange 0.3 short of it); the cap clicks under a fingertip pressing straight down and landing toward the face; 200 presses, no rub, no wobble you would call loose. If the legs go in without force or will not go in, report the leg's measured thickness | `shutterLegCrush` (0.05 looser, 0.15 tighter), `shutterLegT`, `shutterProud` |
| T05 again (black PETG, fifty-third cut) with the real switch on its leads and B02, to print first, before A01 | the switch's passage through the chamber's rear wall to the ledge; the wired switch up into it from the cavity side and forward; the crush ribs at the front; the floor's chamfered edge | the switch with its two leads soldered along the legs, B02 | deck down, B02 rides in through the mouth and lifts into the bore; the wired switch comes up into the passage from the coupon's open underside, leads hanging free, and slides forward onto the floor until its front legs stop with a felt click of the ribs; deck up, the cap clicks within 0.6 of travel; shaken, nothing moves; the switch pulls back out by its body and goes in again | `shutterPassageW`, `shutterLegSlot`, `shutterLegFunnel`, `shutterLeadJoint` |
| the real A02 (blue PLA) and B01 (black PETG), fourth | the window, its lips, the teeth and the cover's arms, the slide's feel | the shell's plate or any flat plate to close the track | the cover clicks closed and clicks open with a thumb, about 4 N; closed, it does not drop at 90 degrees of tilt or when shaken, and does not lift past the lips by hand; open, it stays open inverted; 200 cycles without the arms taking a set (both stops still have no play). If they pass they are the parts | `sliderClr`, `sliderArmT`, `sliderRestPress` |
| A03 at 0.10, then A01, last | | | | |

T07 is the track coupon the owner asked for (2026-11-21): the window's
whole band, 103 x 46 x 4.2 (about 11 g), not a one-sided cut (a cut piece
of the window ran the drop test cocked on one lip), and it takes the real
cover, which is its own part. T06 is the face's corner for the glue land and
one tooth, not the track. The field body's `KINO_SLIDER_TRACK_COUPON` set
the clearances this track reuses. Before any detent number moves, the hang test on the whole body:
the cover held closed through 1,000 jogs on the top cord.

## What ships

The entry is the files, the print plan, the coupons and this list; a strap
that is not supplied is a scored fault.

- Prints, six parts in six files: A01 shell, B01 cover and B03 head bracket
  in black PETG; A02 face and B02 button in dark blue PLA; A03 rear frame
  in PLA (since the sixty-fifth cut; colour not recorded). No filament
  change on any part. `print/` holds a seventh file, the face jig J01: a
  tool, printed once for the bench, not part of a unit.
- Hardware in the body: none; a tube of medium CA for the face; the four
  M2 8 mm male-female
  standoffs (male into the P4's brass inserts; the P4 ships with them,
  add none) and four M2 x 8 pan head screws through B03's feet; one 6 x 6 x 4.3 (the soldered build: its 160 gf, 1.6 N version)
  tactile switch (no part number recorded) on a 120 mm lead ending in a JST XH 2-way housing for
  J103 (120 since the quickswap, so J103 can be unplugged with the core
  25 mm out; 80 before; neither measured on a built body); 3 mm PORON or silicone foam with adhesive (C02), 2 mm wide, two strips of
  101 mm and two of 60 mm for the frame's gasket groove, and the same
  again as spares; a cell for CN4 once one is chosen (OPEN-01). Quantities
  for one unit are in `hardware/BOM-D1-STACK.csv`.
- Tools: one driver for the four stack screws (PH0 or a 1.5 mm hex,
  whichever the heads take); a soldering iron for the switch's two leads.
  No insert tip: the body has no insert.
- Cord: 2.5 mm braided, 1.2 m for the neck through the top slots, 0.3 m for
  the wrist through the bottom slots; a lark's head on the bar between the
  slots, inside the wall.
- Spares in the box: one cover (the wear part), one button, the second
  set of foam strips.
- The body's contract with any future carrier: the lens row at the four
  `cameraXs` (22 mm pitch) and `lensY`; keep those and the face and cover
  files do not change when the shell does.
- Known and accepted: the camera charges lying on its back because the
  carrier puts the USB-C on the bottom edge (the next carrier moves it);
  the carrier's three status LEDs are hidden with the frame on (no slots:
  they were holes for nothing; the screen carries status); the horizon is
  an open shelf and the track is open at
  the bottom, so grit rides the cover across the lens fronts, as on the
  XA; the blue PLA face and button soften from about 55 C, so the camera
  does not stay in a parked car (both are cheap reprints).

## Component register

The one list for the bins, the slicer, the CAD and the instructions. Two
printed materials, no fastener in the body (the stack's four screws pass
through B03 into the standoffs), one glued joint.

| ID | Part | Function | Material, colour | Qty | Print orientation | Supports | Joined by | Fit that matters | Step |
|---|---|---|---|---:|---|---|---|---|---:|
| A01 | shell | front plate with the head bracket's relief and the four funnelled clearance pockets, four walls with eight crush ribs before the ledge, the ledge, shutter pod, the flat plate front A02 glues to, two latch bridges in the side walls, strap tunnels | black PETG | 1 | front plate on the bed | none | A02 glued on its plate; A03 latches to its bridges | the carrier on the wall ribs (T12, the ledge ring with the real carrier) and one head's clearance (T02); the ledge under the carrier's edge (T03); cavity 0.5 a side | 2, 4, 5 (the first shell's pockets did not take the four heads) |
| A02 | face | the blue front: horizon, grip, the cover's window with its floor, lips, detent channels and teeth, the four cells, its flat back | dark blue PLA | 1 | back down | none | glued flat on A01's plate (medium CA) | the back flat (T06); rail 0.1 a side in the cover's groove; the bumps' press 0.5 over a land, 0.2 at rest | 3, 4 |
| A03 | rear frame | the ring round the display with the gasket groove, strap slots, the screen pocket with ten crush ribs, two latch lugs with filleted roots (1.8 thick and 23 wide, a 7.6 window between two 7.7 rails since the sixty-sixth cut), four stop fingers; the rear face plain | PLA (sixty-sixth cut; black PETG before) | 1 | rear face down, 6 mm brim, supports off | none | two latches into A01's side walls; carries the P4 on two hooks | latch pockets and windows in A01; the P4's board ends bare at the hooks (PROVISIONAL) | 5 |
| B01 | lens cover | the sliding bar: closed over the cells, dropped into the tray; guided and keyed by the rail in its groove; a PETG spring arm with a bump at each end for the detents | black PETG | 1 | back down | none | captive in A02's lips, on A02's rail | groove 0.1 a side on the rail, 0.3 a side to the walls, 0.2 play under the lips | 3 |
| B02 | shutter plunger | the blue cap at the deck's front, 0.1 off six ribs in the closed bore | dark blue PLA | 1 | flange down | none | in first, through the mouth, up into the bore, captive under A01's step all round by its flange; A02 only covers the mouth | bore 14.6, step 1.5 over the flange, the flange 0.3 short of the face (T05, T10) | 2 |
| B03 | head bracket | the fifty-fifth cut's comb, a 2.0 mm plate round the four heads (each window the gauge's 8.1 with four 0.3 crush ribs, so the heads are square and at pitch; the ribbed window as tall as the 2.0 head's body allows, the comb's 45 degree boss round each window as the lead-in into the pocket's funnel), carried by two blocks in the outer gaps between the module PCBs on two 3 mm rails over the XIAO row, the rails and the blocks' tails on four legs climbing from thin feet at the carrier's four screw holes (fifty-sixth and fifty-eighth to sixty-fourth cuts) | black PETG | 1 | feet down | from the bed, under the two rails and the plate's ends | four M2 x 8 pan heads through the feet and the carrier's four holes into the standoffs; on the heads by its ribs; stays for good | windows 8.1 with 0.3 ribs (T02's fit); 0.2 of air behind the plate, 0.5 under the relieved face, 0.1 a side between a boss and its funnel, 0.5 under the inner face at the rails | 1 |
| J01 | face jig | a tool, not a part of the body: the bar in the cover's track with four 7.0 pins through the face's cells and the plate's bores, each under a 45 degree cone that seats in the cell's sink; the handle plate with the wordmark and two tabs; two spring arms back along the side walls with 30 degree teeth that hook behind the walls' rear ends (fifty-fourth cut, one piece) | black PETG | 1 | on its long edge | none | the cones in the cells, the teeth behind the walls, the frame off | 0.25 a side in the 7.5 cells and bores, the cones on the sinks' own line; the teeth 1.1 inside the walls' line engaged, about 5 N an arm; the pins end in the empty pockets: on before the core, never with it in | 4 |
| C02 | foam strips | the clamp on the stack: 3 mm PORON, 2 wide, 101 + 101 + 60 + 60 | foam | 4 | | | adhesive to A03 | 40 % squeeze | 1 |
| T01 to T12 | coupons | shrink bar, pocket gauge, ledge corner, strap wall end, deck, the soft and the firm cover, the ledge ring with the wall ribs (PETG); face corner, track, face's shutter corner (PLA) | as the parent | 1 each | as the parent | none | | each row of the coupon table | before 1 |

Not in the body, and listed with quantities in
`hardware/BOM-D1-STACK.csv`: the four standoffs and the four M2 x 8 stack
screws, the switch and its 120 mm XH lead, the cell (not chosen), the cord.

Orientation keys, so nothing goes in two ways: A02 on A01 by the face
jig J01 (its four pins through the cells into the bores) and the even
reveal; B01 in A02 by the thumb lip at the top and the wordmark reading
right (the rail is central since the twenty-ninth cut and is no key); A03 by the stack it carries and the strap slots' pattern; the stack in A01 by the camera pockets (turned
round, the heads hit the plate and the USB-C the top wall, a gate); B02 by its flange
(cannot pass the slot from outside); the switch in the pod by its legs
in the two channels (turned 90 degrees its legs stand on the floor and it
does not reach the pocket), and by the order (in second, it cannot pass
under the plunger's flange).

## Quality control

Inspection points, in the order they happen:

| When | Check | Pass |
|---|---|---|
| after T01 | the shrink bar | 99.8 to 100.0 mm with the 0.2 % compensation on (99.9 on 2026-11-21) |
| every print, off the bed | the ID reads (A parts and coupons; the B parts have none); no support scars (there are no supports); the bed chamfer present on every fitted edge; no elephant foot proud of it | by eye and thumbnail |
| A01 | the carrier slides in free and lands on the eight wall ribs with a push of the palm, flat on the ledge, the four heads floating in their pockets (T12 first, in the open); inverted without the frame the stack stays by the ribs' bite | T12, T03, T04 criteria |
| A02 + B01 (the face subassembly) | the cover drops at 45 degrees of tilt, stays shut at 90, cannot lift past the lips; the wordmark reads; the four cells clear | before the face goes on |
| the switch and B02 in A01 | the switch down in its pocket, legs in the channels, leads hanging free into the cavity; the plunger up in the bore, the cap 2.1 proud, clicks within 0.6 of travel, runs 200 times without tick, returns on the switch | before the stack goes in; the face on before the deck turns down |
| A02 on A01 | flush all round, the 0.3 reveal even; an hour cured, hangs face-down from the cord for an hour, takes a 10 N pull; glued with the face jig on, the pockets empty: J01's four pins through A02's cells into A01's bores, the cones in the sinks, the two arms sprung over the side walls and their teeth hooked behind the walls' rear ends, the face clamped flat; an hour later the arms splayed and the jig lifted off by its tabs | the glue holds; the jig lifts straight off |
| B03 on the heads and the carrier | each head through its window onto the ribs, pushed to the plain walls; the four feet flat on the carrier, four M2 x 8 snug; the ribs on the head's body, not the barrel (no head sits proud of the plate's front); the rails 1.0 off the Sense boards, the legs touching no board or link | T02's fit; the plate 0.1 under the heads' faces |
| the stack in | the carrier flat on the ledge all round, the bracket's plate in its relief and its four bosses in the four funnels (nothing of the bracket touches the shell: no rock of the carrier with the frame off), the heads clear in their pockets; a thin object through each bore: note whether a head moves (the ribs hold it, not a leaf); the shutter lead on J103; the USB plug passes | no rock, no head moves |
| A03 on | the foam in its groove, butted; both latches clicked, the bridges flush; the V joint closed all round; the window centred on the active area by eye; the glass does not touch the frame (a 0.5 feeler at the window's edge) | |
| finished | cover closed: the firmware sees four dark; dropped: four live; the button fires; the seams: the reveal round the face and the V at the frame joint even all round | |

## Assembly, counted

Measured on the files, not on a bench; the bench numbers come with the
first ten units.

| | this cut |
|---|---:|
| unique printed parts | 6 in 6 files (A01, A02, A03, B01, B02, B03); `print/` holds 7 files, the seventh the jig J01 |
| fastener types | 0 in the body (the stack's four M2 standoffs are the carrier's) |
| fasteners | 0 in the body; 4 M2 x 8 through B03 into the stack's standoffs |
| glue | one joint, the face on the plate, medium CA |
| assembly operations (the numbered steps and their sub-steps) | 16, counted before B03 and the jig were added; not recounted |
| product reorientations | 1 (front up for the face, then face down for the stack and frame) |
| operations needing more than two hands or a fixture | 0 |
| ambiguous orientations | 0 (every part keyed; the switch by its legs in the channels) |
| distinct tools | 1 (one driver, for the stack's standoffs) |
| slicer supports | none on five parts; B03 prints on supports under its rails and plate ends; removal time not measured |
| hands-on assembly time | estimate 12 min; measure |
| cover replacement | out and in from the front at the loading position, the face stays glued: not timed |
| battery change | a nail in each latch's groove, the frame and the core out: estimate 3 min |
| printed parts per camera, mass | shell about 95 g, face 35, frame 20, cover 5, button 2 (estimates from the slicer; measure); B03 not weighed |

## What a jury would read

Not a claim of novelty, a description of what holds together. The camera
is one silhouette in two materials, and the colour boundary is always a
part boundary, so what you see tells you how it is built: black carries,
blue is touched. No screw enters a board and none is in the body: the
face is glued flat to the shell's plate, the frame latches to the shell,
and the stack is clamped on foam against a ledge it rests on by its own edge, so
the electronics are a subassembly built and flashed on the bench and
dropped in, and the body never touches a board's screw. The face and its cover are
a second subassembly, tested on the bench before they meet the shell. Every
part goes in one way, and every part says what it is on a face you only
see when you open it. The form is the brand's: a black bar in a blue
field, one groove across the face, ribs on the layer rhythm, rounds in
plan and chamfers in Z, and the four eyes in the line when the bar drops.
Five of the six printed parts need no support, which the gates prove on
every build (the head bracket prints on supports), and the whole thing is
53.7 mm deep around a 43.5 mm stack. What it does not yet have is a
complete assembled unit; the coupons and the first body are the next entry.

## Not in this cut

- "made for bad ideas." and any other line under 4 mm of cap height.
- The C6 service header.
- An interference gate against the carrier's own part model
  (`outputs/D1-print.stl`): the dummy here carries the sockets, modules, the
  carrier's USB-C, the window and the battery bay, not the LINK headers, the
  XH housings or the test pads.
- One `hand` parameter driving the four mirrored numbers and the
  firmware's `body.hand`.
- A 1/4-20 boss on the bottom wall: the next carrier should leave a 12 x 7
  notch at X 50 for it.
- Slicer profiles per part as files (a 3MF with the modifier boxes and the
  two filament changes baked in), and a per-part time and mass table.
- The serial and revision engraving, the face grain.
- The independent scan.

## Open inputs

Each one is a number in `params.mjs` and nothing else moves when it changes.

- `xiaoHeaderInsulator` 2.5: measure a soldered XIAO, socket top to board back.
- `p4CanH` 3.5: the P4 module can, and whatever else stands on the P4's back inside the bay rectangle (CN4, the C6 module).
- `spacer` 8.0: the bench set's standoff, and what is fitted. The gap it fills is 7.7 by arithmetic (11.0 board to board less the 3.3 inserts), so the J100 socket sits 0.3 off home; a 7.5 standoff would seat it fully. The carrier README's check (insert top to carrier back, socket home) is not measured: OPEN-04 in `hardware/README.md`.
- `camStackH` 15.0: a caliper on a seated node.
- `camBody` 7.9 (done, 2026-11-21): the gauge's 8.1 pocket holds the head; the head's own calliper size is still unrecorded.
- `camHeadScatter` 0.4 (PROVISIONAL, 2026-11-30): how far a head sits off nominal on the carrier; T12 with the real carrier confirms or moves it, and the pocket width follows.
- `cavRibProud` 0.6 (PROVISIONAL, 2026-11-30): the wall ribs' bite on the carrier's edge, 0.1 a side; T12 says whether the carrier lands with a palm and stays inverted.
- `sliderArmT` 1.3: SET ON THE BENCH (2026-11-28), T08 chosen of B01 (1.45), T08 (1.3) and T09 (1.6) on the sixth T07. Open: whether a stop has play at 1.3; the next knobs are the rest presses, not the arm.
- `sliderGroove` [1.8, 1.2] on the 1.6 x 1.0 rail (the fifth T07: the rail runs right), `sliderToothDeg` 35, `sliderClosedLeaveDeg` 40, the bump's sides `sliderBumpRLo` 0.9 and `sliderBumpR` 1.5, the reach 1.0 and the rest presses 0.25 closed and 0.35 stowed: the hold at the stops on the sixth T07, without bending the arms; 0.3 and 0.45 if it still has play.
- `ledgeW` 2.0 with `carrierClear` 0.5 (done, 2026-11-21): the carrier's corner sits flat on T03's ledge.
- The glue: medium CA, PLA face on PETG plate; `glueLandMin` 8000 is only a floor on the land. The bond is proved on T06 glued to T03, an hour cured, pulled and pried by hand.
- `shutterSwitchBody[2]` 4.3 and `shutterSwitchFree` 0.3 (done, 2026-11-21): the third pod coupon with the real plunger and switch "works perfectly".
- The customer review's two items the carrier fixes, not the body: the USB-C and the three status lights are on the bottom edge because the carrier puts them there, so the camera charges lying on its back; a later carrier can move them.
- `activeCentred`: the active area centred on the PCB is still an assumption; the window has 1.0 mm a side.
- `camFovDeg` 78: the OV3660's real field is `MEASURE_REQUIRED`.
- `tfSlotX` [64.43, 76.37] and `tfSlotMouthY` 67.89: from Guition's structure drawing (`OFFICIAL_CAD`); a caliper on the board's top edge makes them `MEASURED`.
- `qsStackPullN` 20: the whole stack drawn out of the cavity by the frame, a luggage scale on it; the eight wall ribs on the carrier's edge set it (the heads touch nothing since the forty-sixth cut).
- The shutter's lead: J103's place against the pod, and a lead about 120 mm long so J103 can be unplugged with the core 25 mm out (80 mm until the quickswap; neither figure is from a built body, OPEN-03). The switch has no part number on record (OPEN-02).
- `qsPocketHoldN` 20: the screen pocket's crush ribs holding the module while the stack is drawn out; test on the printed A03 with the real module. The module's edge square and sound where the ribs bite.
- (no longer needed since the hatch went: the card comes out with the core) `tfCardZ` [0.4, 1.4], `tfCardProud` 1.0, `tfCardEject` 3.5: the socket's height, the seated card past its mouth and its spring, none in the drawing; measure with a card in.
