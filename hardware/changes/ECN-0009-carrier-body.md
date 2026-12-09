# ECN-0009: a body for the dev carrier stack, first cut

| Field | Value |
|---|---|
| Status | Design in progress; fifty-fifth cut generated and gated in both builds (2026-12-03: the head comb seats on the pockets' funnels on four 45 degree bosses and grips the heads on crush ribs; A01 and A02 unchanged); fifty-fourth cut (2026-12-03: the face jig in one piece, J01 alone, with spring arms that hook behind the walls' rear ends; J02 and J03 gone); fifty-third cut (2026-12-01: the switch goes in from the rear through an 8.8 x 4.6 passage cut through the chamber's rear wall and the front cavity's ceiling back to the ledge; the 3.6 leg channels run out through the pod's rear face and flare there, the crush ribs at the wall-side channel's front; fifty-second: the lens row 6.95 ABOVE the socket row after the printed shell and face took the heads only with the modules in upside down, the head folded to the USB-C side and the modules USB-C up; the window up with the row, its travel kept at 19.5; the side-wall latches below the horizon channel; fifty-first: two breakaway ears at B01's bottom corners after an arm lifted on two brimmed prints, joined inside the bed chamfer's shadow so the cut leaves nothing; fiftieth: the latch lug's rails 1.2 and the lug 1.8, the tooth 7.0 between them, after the slicer showed 0.3 rails; forty-ninth: the face jig J01 + J02 + J03 registers and clamps the face on the plate for the glue; forty-eighth: the head comb B03 holds the four camera heads square and at pitch before the core goes in; forty-seventh: 1.6 mm of slack in the depth chain, the carrier on the ledge the one Z datum; forty-sixth: the carrier located on eight wall ribs and the camera heads floating in clearance pockets, after the printed shell did not take the four heads; T12 is the ledge ring; the signature moved from the face's glued back to its front, set at the bar's size on the bar's alignment, then cut down to "kino D4" alone; 2026-11-29: the lugs' roots filleted after the second A03's lugs snapped off with their supports; the rear frame's bed face plain after the first A03 lifted; 2026-11-28: the face glued to the plate, the printed keys withdrawn after they failed on the bed; the whole stack out with the rear frame on two bridge latches; the shutter on the top deck at X-; the card hatch gone; the soldered build print-ready in `final/`; the cover's arm set at 1.3 from the sixth T07, "T08 is the one we go with"). Next on the bed: the sixth T07 with P3 (B01, T08, T09, brimmed), the new T05 with B02 and T10, T06 glued on T03, A03 a third time for the lugs (its pocket holds the P4) |
| Date | 2026-11-20 |
| Hardware revision | D4-V1 |
| Design version before | 0.1.9 |
| Design version after | 0.1.10 (additive: a third CAD package, `cad` artifact revision 4 -> 5) |
| Supersedes | Nothing. `KINO_FIELD_BODY` and `KINO_RESIN_BODY` stay as released. |
| Affected units | None; no body exists for the carrier stack yet |

## Problem

Both released bodies carry the electronics themselves: loose XIAOs on pads, a
Dupont loom with 14 mm of header room, a 14.6 mm component bay, the P4 on
posts behind a foam-shimmed door. The dev carrier D1 (ECN-0008, ordered
2026-11-20) removes every one of those jobs: the XIAOs plug into sockets on the
carrier, the carrier stacks on the P4's JP1 through 8 mm spacers on the P4's
own inserts, and the only loose leads are the shutter, the C6 service header and
the battery module. A body for that stack has no chassis to be; it has to hold
the carrier and capture the camera heads, which hang on short soft ribbons and
would otherwise shake.

## Proposed change

A third CAD package, `hardware/cad/KINO_CARRIER_BODY/`, FDM PETG on the
owner's printer. Two parts:

- **Shell**: the front plate and all four walls down to the display plane,
  128.0 x 80.4 x 54.2 mm, 4.5 mm walls, printed face down with no support.
  The plate's inner face is the camera module's Z datum, as in the field body:
  an 8.65 mm pocket 3.5 mm deep per head with two 0.2 mm pinch ribs on each of
  two walls, a 7.1 mm bore 1.5 mm ahead of the lens. Four pillars from the
  plate down to the carrier's front face at its M2 holes, each tied to its wall
  by a rib, each with a 4 mm driver shaft from the front and a 2.4 mm bore
  through a 3.8 mm foot: the four screws that hold the stack to the spacers
  hold the shell. The stack slides in from the rear, carrier first, and stops
  on the pillar feet. The carrier's USB-C opens through the bottom wall under a
  45 degree gable; three 2 x 4 mm slots show the edge LEDs.
- **Rear frame**: 3 mm, a 95.6 x 58.2 mm window over the 93.6 x 56.16 active
  area (1.0 mm a side; the area centred on the PCB is PROVISIONAL), four M2
  thread-forming screws into 1.7 mm pilots in the wall ends.
- **Face shell** (second cut, 2026-11-20): the shell's front prints on the
  bed and carries no relief, so the form is a separate face printed back
  down. A 2.5 mm base with an R2.5 edge; a lens band 4 mm proud with a
  recessed panel that is the sliding cover's track (the field body's
  bench-tuned track restated: dovetail lips, two detent pairs, 0.1 mm a side,
  a keeper closing the rim gap, drops 17.5 mm to shoot); four cells as stepped
  cones from the 82 degree field cone, 14 mm at the panel floor; the ODD JOBS
  symbol raised top left; the kino D4 wordmark raised on the cover. Located
  on the shell by four stepped printed pins in the driver shafts (press fits,
  tuned on the coupon); two rivet bosses on the upper deck carry the upper
  pin holes. The lens row sits low on the carrier, so the cover is 17 mm tall
  and blankets the 14 mm cells by 1.5 a side; both margins are gates.
- **Shutter and strap lug**: the field body's pod, plunger and retainer on
  the shell's top wall at X 104, between the plate and the carrier (1.1 mm
  above it), every bore with a teardrop roof pointing up in print; the switch
  leads run down the cavity to J103. A strap lug on the right wall, cord hole
  front to back, its underside sloped past 45 degrees.
- **ODD JOBS** (third cut, the same day, on the owner's brief that the body
  carry the brand's personality and the user's hand): the brand's own camera
  concept (`ODD JOBS/CAMERA 01`, v18 and v6) restated on this stack. A
  charcoal shell with 0.25 mm V-grooves at 1.6 mm pitch around the side and
  bottom walls (the layer texture, 49 degree flanks); the face a cream or
  cobalt plate standing proud inside a 4.5 mm charcoal margin; the pink
  shutter cap grown to 14 mm under the right index finger; finger ribs on the
  face's right under the middle finger; thumb grooves on the rear frame's
  right border; the strap on the right wall; "odd jobs" traced from the logo
  and raised on the upper deck; the symbol engraved on the back. The cover is
  charcoal so that, closed, it is one bar across the face (the UI's landed
  bar) and dropped it is the four-mark. Three filaments, one part each. A rim
  pocket (the face flush inside walls run past the plate) was drawn first and
  thrown out: face down, the recessed plate is 10,000 mm^2 of overhang.
- **Not a box** (fourth cut, the owner's call on the first render): plan
  corners R10 (2.65 mm of wall on the diagonal, gated; the carrier's
  near-square corner forbids more), the face a full-front pillow with a
  round over its whole thickness over the walls' ends, the rear frame
  rounded over its whole thickness and printed rear face up for it, the band
  pill-ended, the rivets and the shutter cap domed (R18), the strap tab
  rounded about its hole, a reveal line where the layer grooves stop so the
  top deck reads as a cap. Then trimmed on the owner's question about
  thinness: frame 3.0 (R3), face 2.5 (R2.5), band 3.5, the lower pin holes
  2.5 deep so they stay under the track floor. 128.0 x 80.4 x 63.2 mm over
  the band.
- **After two cold reviews** (fifth cut, 2026-11-20; an engineer's read of
  the files and renders, and a customer's read of the renders): an apron in
  the face's filament roofs the cover's stow zone so the closed front is a
  bar over a door, not an empty pocket; the cover's track is cut into a
  3.5 mm face under a 1 mm rim (the rivets and their pin holes are gone; six
  1.75 mm filament pins in the walls' front ends hold the face instead of a
  2.5 mm press fit); a 2.5 mm grip pad on the face's right carries the
  finger ribs; the cover's corners are R3 with a 3 mm lip on its top edge
  for the thumb; "kino D4" on the cover grows to 52 mm and is printed in the
  face's filament for contrast; "odd jobs" moves to the top deck, engraved;
  the pinch ribs become 0.8 x 0.3 triangles (0.4 mm columns do not print);
  the layer grooves go to 0.5 mm at 2.4 mm pitch; the strap tabs move to
  the lower rear corners, one each side; the rear frame is 2.5 mm with a
  chamfered window edge for the thumb, a raised thumb pad, plain screw
  holes with the pan heads proud, and an R1.5 round; the band's corners are
  R9, gated to keep rim around the panel's corners. Not taken: stowing the
  cover upward, which would centre the band; drop-to-open was settled on the
  bench coupon. 128.0 x 80.4 x 61.2 mm over the band, 63.5 over the grip,
  the body 8.5 of it.
- **After a design-award jury read** (sixth cut, 2026-11-20): the band
  rim and the grip pad go; one groove, the horizon, is cut across the face
  edge to edge at the bar's height, its right end 2 mm deep as the grip; the
  face steps in 0.8 mm so a line of charcoal wall end frames it (the concept
  frames its colour field); the face itself roofs the stow zone, with a
  slot for the cover's lip, and the apron is gone (the keeper block stays);
  the brand "odd jobs" goes on the bar, raised, its last layers cream on
  both colourways, and the model "kino D4" to the deck, engraved 40 mm wide;
  the layer grooves run over the deck too and the reveal line is gone; the
  strap tabs become cord slots through the frame's corners over channels in
  the wall end; the thumb pad gets three half-round ridges; the symbol is
  engraved 1 mm with a stepped edge. Face 5.3 mm (horizon 1.0 + track 2.8 +
  1.25 under the floor). 128.0 x 80.4 x 62.0 mm, the body 9.3 of it,
  nothing proud of the face. Not taken: a fourth filament as a requirement
  (it is a note on the cover's last layers).
- **After a print technician and a second juror** (seventh cut,
  2026-11-20; the owner: the night body prints, keep reviewing; drop-to-open
  stays; and a Japanese or Chinese sense of work and of less). The
  technician's list, each a number: the cavity 0.5 mm a side (PETG shrink
  and a bowing 54 mm wall); the pin holes 2.0 mm, countersunk 0.4 at every
  mouth (1.8 closed to 1.5 with the elephant foot); the bore 7.5 (7.1 round
  a 7.0 barrel did not pass at the bed); 0.3 mm chamfers on every fitted
  bed edge (the cover's and keeper's backs, the face's back edge, the
  shell's front edge, the plunger's flange) and 0.3 a side round the flange
  in its bore; the frame pilots 1.8; the head pockets 8.70 with 0.5 mm
  corner reliefs; the track 3.0 deep under a 1.5 mm roof (the roof sagged
  onto the mark at 1 mm); the mark raised 0.8 (the first cream layer after
  the flush comes out grey); the lip slot the roof's full height so every
  bridge line lands on a wall; the collar recess gabled; the first groove
  at Z -6.5 clear of the pilots' threads; the guide bore 14.6. The juror's
  two: the engraved name on the deck was the last decoration (a 0.6 stroke
  in a vertical wall is one wobbling perimeter anyway), so the deck is
  bare; the cord looped the frame's screws, so it now loops a tunnel inside
  the shell's wall end under 0.6 mm of wall and the frame's slots are
  pass-throughs. The owner's note became the rule for every surface: one
  word outside (the bar), the symbol on the back, and the rest of the
  signature (symbol, "odd jobs", "kino D4") engraved 0.4 mm inside the
  face's back, mirrored, where only the person who opens it reads it. With
  the 7.5 bore the field cone never outgrows the cells inside the face, so
  the stepped cones collapsed to plain bores. A print plan (layers,
  elephant-foot compensation, scarf seam, bridge settings, 100 % face,
  the cover's flush at 1.5 mm, bed temperatures, five coupons) is in the
  package README. Face 6.0 (horizon 1.5 + track 3.0 + 1.25 under the
  floor); 128.4 x 80.8 x 62.7 mm, the body 10.0 of it.
- **After the award cameras** (eighth cut, 2026-11-21; the owner: printable
  and recognisable, read the winners first, then run the judges again).
  The juries' words for the camera winners of Red Dot, iF and Good Design
  2014 to 2026 and the reviews that followed them into use were read and
  set down in the package README (one idea carried through; a silhouette
  drawn from memory; the ritual visible; reduce controls, never grip; no
  strap is a fault; decoration in costume is marked down; the jury holds
  the print). Two jurors and a print foreman then judged the seventh cut's
  renders and files against them. Taken: the deck grooved whole with a
  1.5 mm ring round the collar (the plateau carried a name that was gone);
  rounds in plan, chamfers in Z (the face's R3.5 pillow terraced 1.17,
  0.46, 0.33 mm at 0.2 layers along the first edge a hand meets: now a
  2 mm 45 degree chamfer; the frame's R1.5 now 1.2; the R18 dome, a 3.4 mm
  disc and rings under the finger, now a flat cap with a 0.5 edge); the
  grip 3.5 deep and the horizon carried round the left wall only, so the
  ribs run unbroken under the fingers on the right; the horizon's lips
  chamfered 0.8 and 0.4 so the line reads from the front; the cover's lip
  30 wide at 40 to 70 mm off the bar's left end and 1.0 proud, so the slot
  frames plain bar (a letter showed) and the slide is visible as a slide;
  0.8 mm rims on the cells (eyes, not a microphone array); the collar 0.4
  deep and round (an arrow at 1.6); a second strap pair at the top corners
  (a neck cord hung the camera inverted) and 3.0 x 2.4 slots for a 2.5 mm
  cord; the shell's rear edge and the frame's bed edge chamfered 0.4 so
  the joint is a drawn V on the groove rhythm; every bed chamfer 0.4 (two
  whole layers); the groove waist on a whole layer at Z -6.6; the keeper
  cut from the face's solid; thumb grooves 1.0 x 0.6; the roof's clearance
  0.3; the frame screws at X 17 to clear the top tunnels; the print plan's
  flush at 2.00 mm, purge, seams, 0.12 layers on the frame, no ironing.
  Not taken: a keeper pin (3.6 mm wide block), rear screw counterbores
  (the wall cannot give 0.4), a fake lens tell on the closed front (the
  four cells behind one bar are the signature; closed, the button says
  camera). Face 6.1; 128.4 x 80.8 x 62.8 mm, the body 10.1 of it.
- **After the whole field of design awards** (ninth cut, 2026-11-21; the
  owner: "not just award cameras, the whole design awards, rerun it"). The
  published criteria and jury practice of Red Dot, iF, IDEA, Good Design,
  the Compasso d'Oro, D&AD and the Braun Prize across every category, and
  the record of award-praised objects that failed in use, were read and set
  down in the README; an IDEA and Red Dot generalist, a Good Design and
  Compasso d'Oro juror and a jury chair then judged the eighth cut against
  them. The scored faults were responsibility and the hand, not form: the
  glued keeper sealed in the one wear part, the pins located but did not
  retain, the button ticked in its guide, the entry had no cord, no spares
  and no BOM. Taken: the cover's entry gap through the whole plate and the
  keeper captive by a 0.9 x 1.1 foot in a pocket in the shell's plate
  under the face (no glue anywhere; the cover comes out with the pins);
  pins 1.9; the plunger's bore 0.15 a side with three 0.2 x 0.8 ribs in the
  guide; the lip 20 wide with a 0.4 root, 1.5 proud, at 45 to 65 mm (a
  thumb needs 16, a glove needs 1.5); the track 3.4 under the roof; the
  thumb pad over the whole right border; a 10 % swell term in the battery
  gate; nine coupons cut from the real parts with boxes, in `coupons/`,
  with pass criteria; a "What ships" list (BOM, cord, spares, the pilots'
  cycle count, the lens-pitch contract, the known and accepted faults); the
  face at 40 % gyroid with 100 % modifiers; the README's lug sentence gone
  and "layer lines" renamed ribs; the left-hand mirror stated as four
  numbers. Not taken: a 5.5 mm wall for heat-set frame inserts (stated
  cycle count and spares instead), a tripod boss (the next carrier's), one
  `hand` parameter (listed). Face 6.4; 128.4 x 80.8 x 63.1 mm, the body
  10.4 of it.
- **Supports** (tenth cut, 2026-11-21; the owner: "printable with
  supports, tree supports, but minimal, they affect the look"). Every
  print's down-facing area was binned by position. Five parts need none:
  the shell's are the LED slots (4.5 mm bridges), the pin holes, the
  strap tunnels, the keeper's pocket and the collar's recess, the four
  screw-foot shoulders in the cavity and the USB gable at 45; the cover's
  are two 0.2 mm ledges; the frame and the keeper have none; the button's
  is the retainer's leg slot. The face's roof over the stow zone was not a
  bridge: with the entry gap through the whole plate (ninth cut) and the
  horizon above, both Y edges are free, and the lip slot cuts the 87 mm
  X-span into flaps of 45 and 21 mm from one wall each, which the old
  area gate accepted as "a 16 mm bridge". A slicer would have filled the
  track with trees and scarred the roof and the floor. Taken: five
  breakaway blades in the print file, 0.8 wide on a 0.42 x 0.4 neck,
  standing on the track's relieved band off the lands, one at each edge
  of the lip slot, one layer under the roof, so the roof bridges 10 to 16
  mm; removed through the gap before the keeper. The floor relief itself
  was found cut upward into the track's void (the lands were 0.01 mm;
  the cover dragged on the whole floor) and is now 0.25 into the plate.
  The left wall's horizon channel ended in a 0.01 mm skin at the rear
  (27 mm^2 of ceiling at the top of the print); it now runs out in a 45
  degree ramp at the joint's chamfer. The overhang gate is replaced by a
  per-print list of named places (bridge, hole, pocket) where a face may
  point down; anything outside fails with its position. Slicer supports
  off on every part, written into the print plan with the reasons; tree
  supports allowed by hand under the roof only. Not changed: geometry the
  eye sees. 176 gates.
- **The P4 held** (eleventh cut, 2026-11-21; the owner: "the P4 can't
  screw into the body on its own now that we have the carrier; figure out
  a system to hold it in place"). Its inserts carry the carrier's
  standoffs, so there is no screw into it. Taken: the module clamped
  between the standoffs and the rear frame through a gasket. The frame's
  inner face now stands 0.4 mm behind the glass front (`glassClear`; the
  shell's walls and the frame move back by it; a gate probes the module's
  outline past that plane) and carries a 2 mm closed-cell foam strip, 1.5
  wide, in a 0.9 mm groove round the window, 2.0 outside the window past
  its chamfer and 0.8 inside the module's edge; the four frame screws
  squeeze it to 1.3 (35 %; 20 to 50 % over +-0.3 of stack). The 114 x 67
  module hangs 26 mm past its standoffs in X, and the foam carries that,
  so a thumb on the glass loads foam, not the inserts. In plan the
  standoffs locate it; a ledge under it in the cavity is ruled out by the
  carrier's sweep. Not taken: corner cradles on the frame (they would
  stand on the print's bed face), ledges in the shell (the sweep). Four
  gates; 180. Body 63.5 deep, 10.8 of it the body.
- **Simplified** (twelfth cut, 2026-11-21; the owner: "open it up and
  let's simplify", choosing "keep the cover, open the stow zone"). The
  cover's panel is now a window through the whole face plate; the shell's
  own plate is the track floor; the cover goes in from the face's back
  before the face goes on. Gone: the roof over the stow zone, the lip
  slot, the entry gap, the keeper with its foot and pocket, the five
  breakaway blades, the relieved floor and its lands, the cells in the
  face (the shell's bores show through the window), the keeper coupon,
  a part, 22 gates and three parameters' worth of fits. The face is 4.0
  (lips 2.3 over the plate with 0.3 of play under them, the horizon 1.7
  above), the grip 3.0 with 1.0 of plate under it. The dropped cover sits
  in the open stow zone in plain view, which the jurors scored against
  in the fifth and sixth cuts and the owner now accepts for the
  simplicity. 158 gates. Body 61.1 deep, 8.4 of it the body.
- **Reviews on the simplified body** (thirteenth cut, 2026-11-21; the
  owner: "run all the reviews and inspos on the model, and another for
  the people actually building it"). Two jurors, a print foreman and a
  first-time builder following the README. Converged and taken: the two
  stack-screw shafts that show in the open stow zone stay and get a 0.8
  chamfered mouth and a sentence (the screw ports); the stow zone's floor
  in the face's colour by a filament change on the shell at Z 1.0 (closed,
  a dark bar on a colour field as the brand draws it, not a charcoal
  mouth) with `faceInset` 0.8 to 0.3; the window's front edges chamfered
  0.8 and 0.4 like the horizon's lips; the grip's floor a 45 degree ramp
  from 101.0 instead of a step; `facePinFace` 2.5 and 5.5 mm pins with a
  hang-and-pull test on the real face; the gasket 2 mm wide (a stock
  tape) with the four strip lengths and spares in the ship list;
  `strapSlot` 2.8 for the 2.5 cord and `strapTunnelSkin` 1.2 (0.6 was a
  bridge at the top of the print); the left wall's horizon channel 1.8 so
  it exposes 1.5 of the face's edge as the pry point; `panelDepth` 2.4
  and `platePocketAhead` 1.6 on whole layers; `sliderBumpH` 1.0 past the
  elephant-foot compensation; the frame at 0.10 (every height a whole
  layer); the cover's minimum layer time and purge; `release-set.mjs`
  orientations and layer heights brought to the README's; the README
  rewritten for the builder: assembly in build order (flash and stack
  first, the switch lead into J103 before the stack goes in, the cover's
  orientation, the driver's shank, the standoffs, the foam lengths, the
  power-up check), a "you need" and "which number" column on the coupon
  table, the preview named per part, the regeneration line. Coupons: the
  face and cover cut-outs and the frame corner dropped (print the real
  parts; the frame's slots prove nothing), a frame pilot added to the
  strap coupon. Stale parameters removed. Not taken: plugging the ports
  or moving the window (a part and a coupon). 161 gates. Body 61.2.
- **No screw into either board** (fourteenth cut, 2026-11-21; the owner:
  "the M2 cannot be attached to the case, only P4 to carrier; hold the P4
  down with no screws that go into the P4 or the carrier"). The four stack
  screws from the pillar feet into the standoffs are gone, with the four
  4 mm driver shafts in the plate and the screw ports the thirteenth cut
  had chamfered. The carrier is screwed to its standoffs with its own M2
  pan heads, and each pillar foot now carries a 4.4 mm pocket 1.6 deep
  round the head (`carrierHead`, `carrierHeadClr`; `bossD` 6.8 so 1.2 mm
  of wall rings the pocket inside the keep-out). The stack is clamped:
  the frame's four screws into the wall-end pilots squeeze the foam, the
  foam the glass, the glass the module, the standoffs the carrier, the
  carrier the feet. A gate puts the clamp at about 16 N on 644 mm^2 of
  foam at 25 kPa against a 130 g stack, both numbers provisional; the
  foam is now specified PORON or silicone, not PE, because PE takes a set
  and the clamp with it. The dummy carries the screw heads, so the
  clearance gate proves the pockets. The plate's front is solid and the
  stow zone's floor plain. Battery change is frame off, stack out. 154
  gates.
- **As thin as possible** (fifteenth cut, 2026-11-21; the owner). The
  body's own terms taken to their floor: the frame 2.5 to 2.0 (1.2 under a
  0.8 gasket groove, the window chamfer 1.0, the foam at 40 %), the plate
  ahead of the lens 1.6 to 1.0 (the bore and its chamfer; `plate` 4.4 so
  the pocket depth and the module's landing do not move), the face 4.0 to
  3.2 (lips 2.4, the horizon 0.8, the chamfer family's own size; the grip
  2.2 with 1.0 under it; the edge chamfer 1.2, the frame's size, since 2.0
  ran over the pin holes; pins 4.8 into 1.8). Body 61.2 to 59.3, of which
  the body is 6.6. The other 52.7 are the electronics; the README's
  "Thinner" table names the three bench levers (`socketH` 8.5 to 4.3,
  `xiaoHeaderInsulator` 2.5 to 0, `spacer` 8.0 to 5.0 with a 3 mm cell)
  that take the camera to 49.6 with the same body files.
- **The stack measured** (sixteenth cut, 2026-11-21; the owner: "the
  height of the P4 with screen, the standoffs and the carrier board
  without the female headers or XIAOs is 17.5 mm"). The chain had 26.7
  for that: module 13.8 (OFFICIAL_CAD) + inserts 3.3 + standoffs 8.0 +
  carrier 1.6. The measurement is now `glassToCarrierFront` 17.5 and a
  gate re-adds the four terms to it; with the inserts and standoffs as
  measured, `p4T` is 4.6, DERIVED, and the split is the bench's to
  confirm (if the standoffs are not 8.0, `spacer` moves and `p4T` with
  it; the body regenerates). Nothing else moved: the frame, the glass
  clearance, the gasket, the window and the bay are all referenced from
  the glass or the carrier. Body 59.3 to 50.1; the thin levers now reach
  40.4.
- **Two materials, IDs, keys** (seventeenth cut, 2026-11-21; the owner's
  master brief: an award-credible two-colour camera in black PETG and dark
  blue PLA, exceptional to assemble, built on the existing design). Taken:
  one material per part (PLA on PETG does not bond), so the shell, frame
  and cover are black PETG and the face and button dark blue PLA; the
  face's own 1.0 mm track floor is back (the tray in the face's colour
  without a filament change, and the face with its cover a subassembly
  tested on the bench; +1.0 depth, 51.1); the wordmark engraved 0.4 in the
  cover; the cover keyed by its bevels (1.0 left, 1.5 right, lips to
  match, a gate that the turned cover is refused); part IDs A01 to B03,
  C01 to C03, T01 to T05, embossed in a 5 x 7 block font on a hidden face
  of every printed part (`blockText` in lib), in every file name
  (`release-set.mjs`), in the README's register and on the bins; the
  renderer labels the exploded view by ID; the README gains the component
  register, the orientation keys, the QC plan, the counted assembly and
  the jury paragraph. Every cut's renders are now archived under
  `docs/assets/making-of/` by `archive-previews.py` for the website's
  making-of page (`docs/MAKING_OF.md`). 156 gates.
- **Clean, and the coupons** (eighteenth cut, 2026-11-21; the owner:
  "clean up the body fully and then make me the coupons"). Dead
  parameters gone (the dome, the press face, the wire exit, the edge
  steps, the foot height, the deck engraving depth, the active-area flag),
  every comment that still spoke of charcoal, cream, pink, the lug, the
  apron, the shafts or the swap rewritten, the unused overhang sum
  removed from lib, the generator's header for two materials; the README
  loses its review-by-review narrative and its earlier-drafts paragraph
  (they live in this ECN and on the making-of page) and keeps a short
  "what the reviews taught" with the rules. Coupons: T02 to T05 carry
  their own IDs in their bed faces (a gate proves each engraving sits in
  material); two bed plates ship as one file each, P1 (T01 + T02) and P2
  (T03 + T04), so a print job is one file.
- **The first prints** (nineteenth cut, 2026-11-21; the owner printed P1,
  P2 and T05 and reported: "t01 is 99.8mm", "t02 it is extremely loose
  and doesnt hold the camera", "for the foot and the wall end you need to
  figure out a completely different mounting mechanism for the boards
  inside that doesnt at all utilise the m2s", "dont put the part codes on
  the bottom side of prints it screws up the print a bit and is
  unreadable", "dont use pixelated codes use a normal font and something
  understandable for a factory"). Shrink: 0.2 %, `shrinkPct`, set in the
  slicer; the model is never scaled. Pocket: the 8.7 pocket with 0.3 ribs
  does not hold the head, so the head is not 8.5; T02 is now a gauge, three
  real pockets of 7.8, 8.1 and 8.4 in one plate, each labelled, drawn by
  the same `cameraPocket` function as the shell's. The hold, with no M2
  anywhere in it: the pillars, their head pockets, the frame pilots, the
  frame screws (C03) and `carrierHeadClr`, `bossD`, `bossRib`,
  `fastenerKeepOutD`, `framePilotD`, `framePilotDepth`,
  `frameScrewHoleD`, `frameScrewXs` are gone. The cavity is 2.0 mm
  narrower from the carrier's front face to the plate (`ledgeW`), so the
  carrier's edge lands on a ledge all round (1.5 of bearing at 0.5 of
  clearance; nothing on the carrier's front face within 4.3 of its edge,
  `carrierEdgeKeepOut` 4.0 gated; the P4 is 2.0 inside the outline, so the
  stack still enters from the rear); gates: the ledge ring in material,
  the bearing inside the keep-out, nothing of the body within 1 mm of any
  carrier head, the stack refused turned round (the heads meet the plate,
  the USB-C the top wall). The frame is held by six of the same 4.8 mm
  filament pins as the face: blind 1.9 holes 3 mm into the walls' rear
  ends (`framePinsTop` 30/90, `framePinsBottom` 40/100, `framePinsSideY`
  52), 1.8 holes through the frame countersunk at its inner face
  (`framePinHoleD`), the pin 0.2 under the rear face; the frame seats on
  the wall ends, so the pins carry the foam's 16 N and nothing else, six
  at `pinHoldN` 5 N (PROVISIONAL, the hang test on T04) gated at 1.5
  times; the bottom pair is not the top pair's mirror, so turned round the
  frame misses by 2.4 mm (gated), and the pattern differs from the face's
  (gated). The left wall's horizon channel now runs through to the joint:
  at its rear end it exposes 1.8 mm of the frame's inner face, the frame's
  pry point, as its front end is the face's (gated, and probed open). IDs:
  the 5 x 7 pixel font is gone; `text-outline.py` draws DejaVu Sans Bold
  outlines with matplotlib at build time and `textSolid` extrudes them.
  A01 5 mm in the plate's inner face (up in print), A03 3 mm in the rear
  face under the thumb pad (up in print), A02 2.2 mm in the face's bottom
  edge wall (vertical in print, inside the reveal); B01, B02 and B03 carry
  no mark (their only hidden faces are the bed, and each is the only part
  of its shape and colour); every coupon carries its ID in the face that
  is up in print, gated in material. T03 is now the cavity's lower-left
  corner with 24 mm of ledge and the face pin hole at X 5; T04 the bottom
  wall's rear end with the frame pin hole at X 40 in place of the pilot.
  Pins C01: twelve. One fastener type, no screwdriver.
- **The button, after its first print** (twentieth cut, 2026-11-21; the
  owner: "the button has two wires ... there is no clearance there for
  them or a way to route them", "no need for the water droplet shape",
  "the button doesnt even reach the upper printed button", "there is no
  way to hold the bottom part to the body", and on the bottom wall "these
  holes are doing nothing for the esthetic too much like the teardrop").
  The retainer cup, the 17 mm access bore, the side lead channels and
  every teardrop are gone (`shutterAssemblyAccessD`, `shutterRetainer*`,
  `shutterWireBayW`, `shutterSwitchLeg*`, `shutterSideWireW`,
  `shutterPodW`, `shutterPodReach`, `teardropY`). The pod now runs from X
  95 into the right wall and 7.2 mm below it; from the deck: a round 14.6
  guide 2.5 long (ribbed, round at the deck, flat-ceilinged 0.4 above the
  circle below), a 16.3 flange bore 2.6 long with the step that keeps the
  plunger in, a 9 x 6.6 switch pocket, and a 1.8 slit across the pod's
  foot for a floor plate B03 (17.5 x 12 x 1.6 PLA, two 2 x 5.5 slots for
  the legs and leads, one pin hole) slid in from the pod's left face and
  locked by one 4.8 mm filament pin up through the lower lip, the plate
  and into the pod. The press lands on 1.5 mm of pod; the pin is in shear.
  The chain is a gate: floor + the switch's whole height (4.3, base to
  actuator top, `shutterSwitchBody[2]`) = the flange's underside at rest,
  the flange bore 1.0 below that (`shutterTravelClr`) for a 0.25 stroke.
  The dummy now carries the carrier's front-face connectors and links
  (`frontParts`: J1001, J103, J101, JP200 to JP500) and the pod is gated
  5 mm above them and 2.5 clear of CAM 4's XIAO. T05 is the whole pod with
  the wall corner it joins. On the bottom wall: the three LED slots are
  gone (the LEDs are read with the frame off; the screen carries status)
  and the USB opening is a plain R1 rectangle (`usbOpenR`), its 13.4 mm top
  a bridge inside the wall. 182 gates.
- **The button, simplified** (twenty-first cut, 2026-11-21; the owner:
  "this button setup is gonna be a manufacturing and asembly nightmare").
  Found on the way: the pinned-plate pod could not be assembled at all
  (the 16 mm flange had no entry past the 9 mm pocket), and a chamber open
  to the rear fails because the cap stands 2.2 mm above the top wall's
  inner face and cannot slide along it. Now one printed part and the
  switch: the chamber (16.3 wide, 6.1 tall, closed at the rear) opens to
  the FRONT through a hole in the plate's top-right corner (and 2.2 mm into
  the wall's front end; 1.8 of wall left under a groove, gated) that the
  face's back covers; the plunger rides in on the floor with its cap under
  the step (5.9 in 6.1, gated) and, deck down, drops into the guide; the
  lift from floor to step is the switch's height plus 0.2 (gated), so the
  switch slides in under the seated flange, legs in two 2 mm channels
  through the 2 mm floor that run out to the front and stop it centred
  under the cap, leads trailing through them into the cavity. The face is
  the door; nothing is in tension; B03, the floor plate, the thirteenth pin
  and `shutterFloor*`, `shutterPocketX`, `shutterSwitchClearance`,
  `shutterTravelClr` are gone. The dummy's connectors stay. T05 now
  includes the plate with the chamber's mouth. Then, on the owner's two
  questions ("will the switch not slide" and "the switch has to be put in
  first ... think about the order of operations"): the switch could walk
  forward out from under the cap, so each leg channel carries a detent rib
  (`shutterLegRib` 1.35, a 45 degree ramp toward the front, square toward
  the switch) that the 0.3 mm legs flex past and sit behind; and the order
  is now proved by swept gates (the plunger's ride clear of the shell, the
  seated plunger clear and 2.0 proud, the switch's ride clear of the shell
  and of the seated plunger, a switch at its stop blocking the plunger's
  ride): plunger first, switch second, face third; switch-first is
  geometrically impossible and the README says so. 187 gates.
- **The second coupon round, and the slot** (twenty-third cut, 2026-11-21;
  the owner: "camera fits perfectly in 8.1, shrink bar is 99.9mm, carrier
  board fits perfectly in the corner, and the button mechanism still has
  no way for the switch and the button to be fit in there and also its too
  tight for the button to even fit in without the switch"). `camBody` 7.9
  (+ 0.2 = the 8.1 pocket), `shrinkPct` stays 0.2 (99.9 is inside the
  calliper), `ledgeW` and `carrierClear` confirmed. The button: the 0.2 of
  headroom was not a tolerance but an identity (switch height less the
  deck less the proud cap), so the guide is now a slot in the deck open
  toward the face, the pod moved to the deck's front edge (axis Z 32.5, X
  105.5, the cap's front 0.4 off the face's back), the chamber 18.6 wide
  with 0.5 a side round a 17.6 flange (1.5 over the step all round), the
  floor carrying a 6.6 x 6.6 x 0.5 pocket the switch seats in, the leg
  channels ending inside it, the detent ribs gone, four 0.2 ribs in the
  slot (two on the round end 60 degrees off its apex, printable). The
  order reverses: switch first (1.4 of headroom), plunger second hanging on
  the step over the seated switch (1.1 over its body, 0.3 over its
  actuator), face third; a switch not yet in its pocket blocks the plunger
  (gated). `shutterSwitchFree` 0.3, `shutterPodBottomZ` 21. 189 gates.
  Then, as the coupon went to the bed (the owner: "a slight indent to give
  it a tactile feel"): the cap's top carries an 11 mm spherical dish 0.4
  deep inside a 1.0 flat rim (`shutterCapDish`), gated.
- **Inserts, screws and the slide** (twenty-fifth cut, 2026-11-21; the
  owner: "the button mechanism now works perfectly", then "lets now work on
  the actual slide mechanism, and assembly of the camera without using
  filament slices you can use A2 heat inserts i have a kit of various
  lengths"; asked, the kit is OD 3.2 in 3, 4 and 5 mm, the face's screws
  may come from inside before the stack, and the slide is the lens cover's).
  The twelve filament pins are gone (`facePin*`, `framePin*`, `pinHoldN`).
  The face is held by six M2 x 6 from inside the cavity through 2.4 holes
  in the plate with 4.4 x 1.4 counterbores (heads flush under the stack,
  gated against the dummy) into 3 mm inserts in its back (3.0 holes 3.4
  deep, 0.3 countersunk, 0.8 of face ahead; stations (4, 4), (4, 50), (18,
  60), (95, 60), (114, 50), (105, 4), each gated for a ring of face and a
  ring of plate). The frame is held by six M2 x 4 from the back (4.0 x
  0.6 counterbores, heads 0.7 proud, the bore's edge on the chamfer's
  start) into inserts in the walls' rear ends, the axis 3.2 from the
  outline. A boss on the wall's inner face for a 4.5 wall stood in the
  carrier's path from the rear (the sweep gate caught it), so `wall` is
  6.0 (1.7 outside the hole, 1.2 under a groove, 1.3 inside): the body is
  131.4 x 83.8 x 51.1, the cover's travel 19.0. `insertHoleD` 3.0 and
  `insertPullN` 50 are PROVISIONAL. The cover's detents: the rigid 0.4 mm
  posts are replaced by a leaf spring in each window wall (2.0 x 2.0 x
  13.5, cut free by 0.6 slits from the back under 0.8 of skin) carrying
  two R0.6 bumps reaching 0.35 past the cover's edge line, placed by
  arithmetic so the upper meets the closed cover's R3 corners at its stop
  and the lower the open cover's (no slop, gated at each stop and 0.4
  past); 0.58 % strain, about 2 N a side; the cover's edge relief 0.5,
  crest 4.5; the lips skip the leaves. T06 is the face's corner (the
  insert station and the left leaf, blue PLA); T03 carries the plate's
  counterbore and T04 a wall-end insert hole. IDs: C01 inserts, C03
  screws. 241 gates. Then, the owner: "gimme the coupons for the slide
  too": T07, the window's whole band (103 x 46 x 4.2, both walls, every
  lip run, both leaves, the rims, the cells) in blue PLA for the real
  cover, gated to meet the cover at both stops as the face does. 244 gates.
- **The slide, after its first print** (twenty-sixth cut, 2026-11-22; the
  owner: "it gets stuck goes a bit sideways and no longer slides its not
  tight enough to call it a real slide it can popout when ever it wants
  and feels cheap due to the thinness and when its up it just falls
  down"). Found: the 2.0 cover with its 0.4 back chamfer and 1.5 right
  bevel had a 0.1 mm flank on the right, so the right bumps held nothing
  and the cover was guided and held on one side; the thumb lip was 11.6
  off the bar's axis; 0.4 of play under the lips let it pitch. Now:
  `sliderT` 3.0 (flanks 1.6 and 1.1, gated), `faceBase` 5.2 and
  `panelDepth` 3.2 (0.2 of play), the body 52.1 deep; the detents seat in
  a 30 degree V-notch 0.5 deep in each flank at mid-height
  (`sliderNotchH` 8.25) instead of riding the R3 corners: two leaves a
  side (2.0 x 2.5 x 12.5, `sliderLeafH` 2.5 so the bump stays inside the
  leaf), one bump each reaching 0.3, the upper pair at Y 28.45 for closed,
  the lower at 9.45 for open (19.0 apart, the travel, gated); about 3 N a
  side to leave a notch, and for 5 mm off either stop the pair presses the
  flanks so the cover starts centred; the lips run between the leaves,
  the top run against the thumb's lift. The lip centred on the bar
  (`coverLipLeft` 33.4, `markLeft` 3.0). The edge relief and crest are
  gone. Station (4, 4) moved to (4, 13), between the left wall's leaves.
  259 gates.
- **The slide, after its second print** (twenty-seventh cut, 2026-11-22;
  the owner: "way better now although 1 out of 2 times so extremely
  consistently one side gets stuck in the middle and the other goes up
  without the other thereby twisting it", then "the notch on the cover
  snapped" under the shove). Found: between the two bump pairs (19 apart,
  the flank 10.5 long) the cover ran free in its 0.1 for 8 mm with nothing
  centring it, so a friction difference between the sides yawed it until
  the corners wedged; the 1.5 thumb lip on a 0.4 root was the part that
  broke. Now: behind each bump a ridge along the outer 60 % of the leaf
  (`sliderRidgeFrom` 0.4), its reach rising from the clearance line to the
  bump's (a ridge nearer the root pinches: a cantilever's stiffness grows
  as the cube of the distance from the root, its deflection shape only as
  the square); the leaves 14.5 long so the pairs' ranges overlap; a gate
  sweeps the cover in 0.5 steps and finds no free position. The lip 2.5
  thick on a 0.8 root (`coverLip`, `coverLipRoot`). Station (4, 13) moved
  to (4, 36) above the upper leaf (0.8 of face ahead under the horizon's
  floor, gated); T03 grows to 26 x 47 to carry it. 259 gates.
- **The slide on a rail** (twenty-eighth cut, 2026-11-23; the owner, on
  the third T07: "the axis issue is still present and it now lock too
  tightly making the slide much less satisfying and tougher to slide",
  then "the pla is scraping down on the petg slide sides"). The ridges
  were the wrong answer: a bar 87 wide guided only on its two 10.5 mm
  flanks yaw-jams on its walls whenever the thumb lands off centre, and
  springs pressing the flanks only add drag and wear. Now a rail on the
  tray's floor, 1.6 x 1.0, the window's full height, 1.5 right of the
  window's centre (between cells 2 and 3), in a 1.8 x 1.2 groove in the
  cover's back: the cover is guided over its whole 16.5 on smooth
  vertical faces under the thumb; the walls stand 0.3 off (`sliderClr`),
  the ridges are gone (`sliderRidgeFrom`), the bumps reach 0.25. The
  rail is the orientation key (turned round the groove misses it by 1.3
  and the cover sits 1.0 proud, gated), so both lips are 1.0 and both
  flanks 1.6. Gates: the rail standing, the groove open, the rail in the
  groove at both stops and between, the rail as the key, the rail between
  the cells, the cover touching nothing but the bumps along a 0.5 mm
  sweep. The rail is the one visible piece of mechanism on the front.
  264 gates.
- **The slide's stops, springs and lips** (twenty-ninth cut, 2026-11-24;
  the owner, after a day with the fourth T07: "over time the pla wears
  down and makes the slide looser and looser", it rattles, "at the top it
  never fully closes", "the closing issue was present even before the
  wear", and shaken violently at the bottom "the cover flies off").
  Found: neither rim was a stop (both stood 0.5 off the cover), so only
  the detent placed it, and a bump centred in a V-notch has no force at
  the centre: the cover hung anywhere in its play, low under gravity, and
  each 0.1 worn off the PLA bumps added 0.1 to it. The PLA leaves rubbed
  the PETG flanks over 16 of 19 mm a stroke and held a standing load
  (PLA creeps). Stowed, the lips, broken for the leaves, held 3.9 of
  10.5 mm of flank a side, and the cover pivoted out. Now: the rims are
  the stops (`panel` top = the closed cover's top, `openY0` = the bottom
  rim; the travel 19.5). The springs are PETG arms in the cover, one at
  each end, 1.4 wide, cut free by a 1.0 slit up 14 from the bottom edge,
  flexing in the print plane (`sliderArmT`, `sliderArmSlit`,
  `sliderArmRoot`), each with an R1.0 bump 0.8 past the edge line
  (`sliderBump*`). The face is rigid: a 0.75 channel in each side wall
  under a 45 degree ceiling (`sliderChannel*`), two fixed teeth in it
  (1.0 land, 35 degree ramps, `sliderTooth*`). At each stop the bump rests
  on its tooth's far ramp still pressed 0.2 (`sliderRestPress`), so the
  ramp holds the cover into its rim: wear takes press, not position. The
  bumps touch a tooth only in the first and last 3 mm of the travel. The
  lips run the window's whole height but for a 2.6 mm gap a side round the
  stowed bump (`lipGap`), so the cover still presses in from the front.
  The rail's groove has its bed edges chamfered 0.3 (`sliderGrooveMouth`).
  About 4.3 N to click, 0.9 N into the rim at rest (about 18 g on a 5.4 g
  cover). The leaf, notch and leaf-slit parameters are gone. Gates: the
  cover on each rim and 0.05 past it in the rim, the bumps resting pressed
  on the far ramps, nothing touched between the clicks (0.25 sweep) or
  mid-travel with 0.09 of play, the bumps under the bevels and ceilings,
  four teeth standing and the channels open, the arms' stiffness, strain,
  click and hold, the slits open and clear of the wordmark, the lips along
  the cover at both stops, loading from the front; T06 and T07 carry the
  teeth. Untested in print. 256 gates.
- **The rail down the middle of the cells** (twenty-ninth cut, the same
  day; the owner: the rail "a bit to the right" bothered him). The rail
  and the groove at the middle of the four cells (X 50.195, `FACE.railX`,
  0.005 left of the window's centre); `sliderRailOffset` is gone. It was
  the orientation key; there is none now, and the owner's reading is that
  none is needed: the thumb lip at the cover's top edge and the wordmark
  show which way up it goes. The key's gates are gone, one gate puts the
  rail on the cells' middle. 255 gates.
- **Loading, the hold's tolerance and the click, settled in one print**
  (twenty-ninth cut, the same day; the owner: "run all the fixes so to
  make sure this is the last version"). Loading: the cover's top and the
  stiff upper part of each arm cannot fold under a lip, so the lip gap
  moved from round the stowed bump to a loading position between the
  stops (the cover's bottom edge at Y 11.4, `sliderLoadStiff` 6.0, the
  gap Y 14.1 to 28.2): there the stiff part and the bumps stand over the
  gap and the arms' lower ends fold 0.7 under the lips at 1.1 % strain.
  At both stops the stiff part is under a lip (held runs 7 mm closed,
  11.75 stowed; a pried free end rises at most 0.47 and 0.28). The rest
  press 0.25 (`sliderRestPress`, was 0.2), so the rail's play and a tenth
  of print error each way still leave both sides pressing: 1.2 N into the
  rim. The click: T08 (1.25 mm arms, about 3 N) and T09 (1.55, about
  5.8 N), B01 with only the arms changed and the ID on the top, print
  with B01 on P3; the one that clicks right sets `sliderArmT`. Gates for
  the loading position, the hold at both stops, T08 and T09 running as
  B01 and clicking inside PETG's limit. 262 gates.
- **The real-world cases, in the design** (twenty-ninth cut, the same
  day; the owner: the face stays PLA for now, the shell ASA and the blue
  parts PETG later, "make sure it works by going through the edgecase and
  not just resolve it all using shortcuts like changing the filament
  type"). A pocket: the thumb lip's top edge chamfered 0.8
  (`coverLipChamfer`), and the closed stop the firmer: the ramp the
  closed cover rests on and climbs to leave 40 degrees
  (`sliderClosedLeaveDeg`, pressed 0.2, `sliderClosedRestPress`), about
  5.1 N to open against 4.3 to close. Grit: the channels 0.9 deep
  (`sliderChannelD`, 0.4 behind the bump), open to the tray's corner at
  the bottom and running 4 mm past the bump at the top; the lip runs'
  ends at the loading gap with a 0.6 lead-in (`lipLeadIn`). Fatigue: the
  slit ends in an R0.8 keyhole tangent to the arm (`sliderArmKeyR`,
  `sliderArmRoot` 14.3). Gates: the press under 0.1 of print error and
  the rail's play; heat and wear failing safe (the rest press lost and
  0.1 off each crest, it still clicks, stops and holds; about 24 MPa of
  standing contact on the PLA); the face in PETG (friction 0.5: about
  7.8 N and 6.2, nothing self-locks); the lip's chamfer. Not designed out:
  PLA softens past about 60 C as a material. 266 gates.
- **The clicks re-based on the tooth's shape, and a 0.4 mm nozzle**
  (twenty-ninth cut, the same day). An animation of the slide, drawn from
  slices of the CAD, rolled the bump's outline past the wall's real
  profile and found the click about half what the gates said: they
  multiplied the full 0.5 press by the full ramp slope, which never happen
  together (the bump reaches full press at the crest, where the slope has
  gone). The generator now carries that model (`SLIDE`): the wall's
  profile sliced from the face at the bumps' height, the bump's outline,
  the press along the travel, and the thumb's force from the press, its
  slope and friction 0.3. With it the closed stop's steeper ramp did
  nothing (2.7 N to open, 2.7 to close): a steeper ramp with a round bump
  only moves the peak to a lower press. So the bump is asymmetric: its
  lower side R0.7 (`sliderBumpRLo`), the side that climbs out of the
  closed stop, and its upper side R1.3 (`sliderBumpR`), the side that
  climbs in; built by moving the rounds inward with height for its foot
  and top, and cut to its arm. Both stops pressed 0.2 (the 1.3 side rests
  on the corner at 0.25). Arms from the model: B01 1.55, about 4.6 N to
  open and 3.1 to close; T08 1.4 (3.4 and 2.3); T09 1.7 (6.0 and 4.1).
  The wordmark 0.3 right and 29.4 wide (`markLeft`, `markW`) so T09's
  slit leaves it a line of wall. A gate measures the slide's small
  features in lines of a 0.4 mm nozzle (`nozzleLine` 0.45): every one
  passes; the rail's 0.1 a side is the fit to watch. 267 gates.
- **The button against the face** (twenty-ninth cut, 2026-11-24; the
  owner: the face "will make it impossible to click the button due to the
  edge"). Found: the plunger's round 17.6 flange reached 1.4 past the
  face's back, 13.9 mm^3 inside the face from rest to the bottom of the
  press; with the face on the button was clamped. T05 was pressed without
  a face, and no gate set the plunger against it. The plunger stays round
  (the owner); the shell's chamber runs on into the face's back as a blind
  pocket of its own radius, R9.3, 1.9 deep, 0.2 above the step
  (`shutterFacePocket`), its front wall the door. The finger: a soft-pad
  model (a flat punch into an elastic half-space, `fingerE` 0.1 MPa, the
  switch at 2.6 N, `shutterSwitchForce`, PROVISIONAL) put the pad 0.36 from
  bottoming on the face's top at 2.0 proud; the cap now 2.6 proud
  (`shutterProud`), 1.1 to spare. T10, the face's shutter corner, held
  over T05 with the real switch and plunger. Gates: the plunger clear of
  the face through the press, the fingertip, the door at the pocket's front
  wall, T10. 272 gates.
- **The shutter self-contained in the shell** (twenty-ninth cut, the same
  day; the owner: "think of a more technical solution", and the plunger
  stays round). The pocket answered the clamp by cutting the face to suit
  the mechanism; the face was still the slot's front wall. Now the face is
  a cover. The guide is a closed round bore with six ribs; the axis moves
  1.7 back to Z 30.8 (`shutterFlangeToFace` 0.3, replacing
  `shutterCapToFace`) so the flange stops short of the face, with 1.8 of
  deck between the bore and the face and the step holding the flange all
  round. The closed bore forces the order: the plunger first, riding in
  on the floor under the deck and lifting into the bore; the switch
  second, flat on the floor under the hanging flange. A pocket would need
  lift room the 0.3 under the flange does not leave, so the switch is held
  by its rear legs: the leg channels narrow over their last 0.8 into PETG
  crush ribs (`shutterLegCrush` 0.1) and end where the switch sits under
  the cap. The chamber is set by the switch (6.2) and the plunger must
  ride in it, so guide 2.3 + proud 2.1 (`shutterProud`, `shutterPlungerRide`
  0.2); the owner kept the 4.3 switch over a 6 x 6 x 7 one, and the
  fingertip gate leaves 0.53 (the collar the nearest; the face's top is now
  9.1 from the axis). The face's pocket, `shutterFacePocket`,
  `shutterSwitchPocket` and its clearance are gone; the pod's bottom to Z
  19.3. T05 and B02 are new and need printing; T10 covers the mouth.
  271 gates.
- **The card door** (twenty-ninth cut, the same day; the owner: "what the
  next mechanism on the case", then "measure the position yourself"). The
  photographs live on the P4's microSD card and the body had no way to it
  (open since ECN-0004). The slot from Guition's structure drawing, its
  vector rear view scaled by the inserts' measured pitch (0.15 %) and
  mirrored as the dev carrier found: body X 64.4 to 76.4, the mouth 0.9
  inside the module's top edge; the three ports land within 0.1 of
  placement.py and SW3 15.5 right of the top-right insert, as the bench
  note has it; the vendor's photograph shows the push-push socket there.
  OFFICIAL_CAD; the socket's height and the card's travel PROVISIONAL. A
  24 x 11 x 2.0 recess in the top wall over it, a 21 x 8 opening through
  its floor to the cavity, and B03, a flush PETG door with the deck's
  grooves across it, held by two in-plane spring arms snapping into a
  groove in the recess's walls (a gate measures their bend on a slice
  through the bumps: at most 0.30, 1.45 % strain, about 6.5 N on a nail to
  lift; the groove's upper flank runs into the wall's top chamfer, so the
  bump never meets the flat face a 0.40 bend assumed), a nail notch at its
  front edge. T11, the top wall round it.
  Gates: the opening over the slot and a fingertip wide, the card's way
  out clear, the door clear of a sprung card, the wall's rear end, the
  frame's screws, the straps and the shutter whole, the door flush and
  seated, its arms, the 0.4 nozzle, T11 taking B03 as the shell does.
  283 gates.
- **The hold at the stops, after the fifth T07** (thirtieth cut,
  2026-11-27; the owner: "the rail is printed and i had to stretch the
  arms a bit on the cover a bit for it latch nicer but its a good route to
  go but currently its loose enough for me to notice"). The rail runs and
  the click is right; the rest press of 0.2 at the stops did not survive
  printing (0.1 of error on the bump and 0.1 on the tooth), so the cover
  hung in its play until the arms were bent out by hand, which PETG
  relaxes out of. Now: the bump reaches 1.0 (`sliderBumpOut`, 0.7 over a
  land), the channels 1.1 deep, the rest press 0.35 stowed
  (`sliderRestPress`) and 0.25 closed (`sliderClosedRestPress`, the
  standing contact on the PLA 34 MPa), the arms 1.45 (`sliderArmT`; T08
  1.3, T09 1.6) in a 1.2 slit so the click stays near 5 N, the bump's
  sides R0.9 and R1.5 (the tight side must reach within 0.2 of the tip;
  the gentle side keeps opening 1.3 times closing), its top 1.5, the lips
  0.9 wide (two nozzle lines) so the channels' ceilings rise to 2.1 over
  the taller bumps, the wordmark 3.6 from the bar's end. A tenth of print
  error on each part leaves the pair pressing 0.3 at a stop. T08 and T09
  curled off the bed on P3 (their arm islands are 1 mm wide on the first
  layer): the plate prints with a 4 mm outer brim. 283 gates.
- **The bump's foot, for the printer** (thirty-first cut, 2026-11-27; the
  owner: "the printing issue might come from the stub on the arms of the
  cover", and both parts print at 0.20). The bump's foot was a 45 degree
  chamfer 0.95 high, there to keep it inside the wall's face below a
  channel floor 0.2 above the tray's: on the first layer that is a 0.05
  sliver on a 1.45 strip, where the curl started. Now the channel's floor
  is 0.2 below the tray's (`sliderChannelFloor` -0.2; 0.8 of the 1.0 floor
  stays), the foot is the cover's own 0.4 bed chamfer
  (`bumpFootChamfer` in face.mjs, read by the force model too), and the
  heights are whole 0.20 layers: the bump 1.4 (`sliderBumpTop`), the
  channel's ceiling 2.0 (`sliderChannelTop`). The click is unchanged; the
  standing contact on the PLA falls to 28 MPa on the longer line. B01,
  T08, T09 and P3 are recorded at 0.20. 283 gates.
- **The arm, set on the bench** (thirty-second cut, 2026-11-28; the
  owner, with B01, T08 and T09 from P3 in the sixth T07: "T08 is the one
  we go with"). `sliderArmT` 1.3 (was 1.45): about 4.0 N to open from
  closed, 3.0 N to close, 1.2 and 1.35 N into the rims at rest, 23 MPa
  standing on the PLA. 1.3 is also the thinnest arm a 0.4 nozzle lays as
  three lines, so T08 now equals B01 and T09 keeps 1.45 as the firmer
  reference. Open: play at a stop at 1.3; the rest presses are the knobs.
  283 gates.

- **The card hatch** (thirty-third cut, the same day; the owner: "rethink the
  sd card door", then the service hatch of three ways offered). The
  photographs leave the camera over Wi-Fi (Roll) and USB (Studio), so the
  card comes out in service, not in use, and the snap door was the wrong
  answer: its 21 x 8 opening was narrower than a fingertip over a card
  8.4 below the deck, it was a loose lid on the deck held by two printed
  arms that wear, it left 2.0 of wall at the frame's seat, and its fit
  rested on the PROVISIONAL card height. Withdrawn. The card can only leave
  upward, so the hatch stays in the top wall: a notch 20 wide over the slot
  through the wall's rear end (Z -5 to 3.0) with a 1.0 x 2.4 rail slot in
  each side wall, and B03, a 19.6 x 6.0 x 7.8 PETG plug on two rails slid
  in from the rear, flush, the deck's grooves across it, its front seam in
  a groove's valley. The rails hold it up and down, the notch's front wall
  forward, the rear frame behind: no snap, no screw, nothing loose with the
  frame on. Service: frame off, B03 out, the card pushed, sprung 3.5 into a
  notch open from the top and the rear. B03 prints on its rear face, no
  support; the notch is open at the shell's top in print. T11, the top wall
  round the notch.
  Gates: the notch over the slot, the card's way out clear, the plug 2.4
  over the seated card, the frame's screws (8.6), the straps and the
  shutter (12.6) whole, B03 home, flush and held every way, the seam on the
  groove rhythm, the 0.4 nozzle, T11 taking B03 as the shell does.
  283 gates.
- **Two builds** (thirty-fourth cut, the same day; the owner: "one case
  with the header female pins so i can just plug the xiaos on and the
  final one without the header pins and the xiaos soldered into the
  carrier", then "Smaller flange"). `KINO_XIAO`: `socketed` (the default,
  the release, 52.1, unchanged) and `soldered` (41.1: the 8.5 socket and
  the 2.5 insulator gone, written to `.candidate-soldered/`, not promoted;
  needs a carrier with castellated XIAO footprints). The shutter pod's rear
  end, a fixed Z 19.3, now follows the chamber (2.2 behind it, 2.1
  soldered): in the soldered build the fixed end stood in front of the
  chamber and the pod ran 4.6 into the carrier's corner. The soldered
  shutter is its own smaller round button: flange 12.0 (the pod ends 1.0
  in front of the carrier), lip 1.2, bore 9.6, cap 9.0, 2.7 proud over a
  1.7 guide (the same 0.14 guided-to-cap as the tested button), dish 6.0 x
  0.3, collar 16.0. The carrier's corner can't take a notch for the pod:
  its USB-C sits there. Soldered: 282 of 283; the fingertip gate has 0.41
  of its 0.45 at the PROVISIONAL 2.6 N click, and no geometry inside the
  limits does better; a measured 2.4 N, or a 1.6 N variant of the same
  4.3 switch, passes. The gate is not loosened.
  283 gates.

- **The quickswap** (thirty-fifth cut, the same day; the owner: "a board
  quickswap mechanism between bodies given we only have one p4", then "i
  more so want to be able to fully pull out the electronics and not just
  leave the carrier inside, so we will use the plastic m2"). The whole
  stack is one core: the rear frame, the P4 with its cell, and the carrier
  with its nodes on its own four plastic M2 screws. The frame's six screws
  and inserts became two latches, a PETG arm at each end in a side-wall
  pocket with its tooth in a window (0.9 % per swap). Two hooks on the
  frame snap over the P4 board's short ends once (2.1 %) and carry the
  stack out of the camera pockets' ribs (20 N, PROVISIONAL). The frame
  prints rear face down now; the thumb pad is cut in, not raised. A first
  version that left the carrier in the body (set-screw pins through the
  carrier, four catches in the walls) is withdrawn. Open: the shutter's
  lead to J103 tethers the stack (a 120 mm lead, unplugged with the core
  25 mm out, until it has a mechanism). The card is on the P4, so it comes
  out with the core; the hatch is a second way to it. 258 gates; the
  soldered build 257, the click force still open.

- **The shutter to the right hand, the stops, and no spring across its
  layers** (thirty-sixth cut, the same day; the owner: the button "on the
  right on the top not on the side", the switch staying in the shell; the
  stack "connected firmly", "but not firmly enough that the latches will
  snap off during assembly"; "will the frame not have a high risk of
  snapping off"; "keep the printed spring", "completely 3d printable", no
  heat-set inserts; the screen held in a pocket in the frame). The shutter
  is unchanged as a mechanism: drawn in its deck frame and mirrored across
  the body's centre to the top deck's X- end (the right hand with the screen
  toward you), its gates run on the shell mirrored back. The frame's latch
  arms and P4 hooks grew up from it and bent across its layers; gone. The
  screen now sits in a pocket on the frame's inner face, held by ten crush
  ribs on its edge (20 N, PROVISIONAL: test on A03). The latches are
  bridges in the side walls' outer skins, 1.2 x 8 x 28, bending along their
  layers (1.29 %, 14 N), a tooth into a window in a rigid lug on the frame,
  released by a nail in the deepened groove ahead of each. Four rigid stop
  fingers on the frame sit 0.3 behind the carrier's back edge (0.1 to 0.5
  over tolerance): no rattle (the foam), no travel past them, never a
  preload at assembly; a 100 g drop is 17 MPa along each bridge's layers.
  The frame's thumb pad and A03 moved under the button on the X- border,
  the symbol to the X+ border (the owner: "swap the elements on the bezel
  too"). Open: the face's six heat-set inserts, to be replaced by a printed
  fixing; the face's grip, still at the X+ end; the click force; the
  pocket's hold. 270 gates.

- **The face's printed keys** (thirty-seventh cut, the same day; the owner:
  "completely 3d printable", "not sold on the heat inserts", then the
  bowtie keys of the options offered). The face's six M2 screws and heat-set
  inserts are gone. A dovetail channel in the plate's front and a matching
  one in the face's back, lined up across the joint (1.0 deep each, 45
  degree flanks, 3.76 floors: recesses in the faces both parts print on),
  and B04, four printed PETG keys with an hourglass section (1.6 waist,
  0.08 a flank) slid in from the side edges: they hold the face flat on the
  plate along their length; a square head on each, in a pocket spanning
  both parts at the face's edge, stops it sliding along them; two crush
  ribs on the head hold the key in. Rows at Y 42 (full width from the X-
  edge), 62.5 (from each edge) and 10 (from the X+ edge), clear of the
  signature, the mouth, the window and the bores, every end on the flat of
  a side edge in the reveal. T03 and T06 carry key 1's channel to try the
  fit with the real key. No screw and no insert anywhere in the body now.
  243 gates (the six stations' gates gone).

- **The soldered build print-ready, the grip on the right hand's side, the
  hatch gone** (thirty-eighth cut, the same day; the owner: "move the face
  grip, the card hatch can be removed, keep the shutter lead as is, lets
  work on the soldered slimmer build", the side-wall grip and print-ready
  of the options). The card hatch (B03, T11) is removed: the card comes out
  with the core, and the top wall is whole. The face's grip at the X+ end
  (the left hand's, since the button moved) is gone; the face has no room
  for one at the X- end, where the lens row sits, so the grip is on the X-
  side wall: the body's V-grooves cut 0.9 deep instead of 0.5 over the
  wall's front half (Z 15 to 36.6, 12.6 to 24.6 soldered), 49 degree flanks
  as everywhere. The soldered build's fingertip gate passes with the 160 gf
  (1.6 N) version of the same 6 x 6 x 4.3 switch: no geometry inside its
  limits passed at 2.6, and the gate is not loosened. promote.mjs and
  validate-stl.mjs take KINO_XIAO: the soldered build promotes into
  final/print/ and final/coupons/, 19 files, every gate (230 in each build).
- **Bench, 2026-11-28**, on the parts printed before the merge: the
  shutter in T05 with B02, plunger first and the switch into its crush
  ribs, "is good" (the mechanism is the one now on the top deck, mirrored
  in place); the card door B03 snapped into T11, lifted with a nail and
  passed the card, "good too", before the hatch was withdrawn in the
  thirty-eighth cut; the carrier's corner "sits perfectly" on T03's ledge.
  Open on the bed: T10 over the re-cut T05, the glued T06 on T03, play at
  the slide's stops with the 1.3 arms, A03's pocket and lugs.
- Bench, 2026-11-29: the re-cut T05 with B02 and the switch "works great";
  T03 and T06 glued "work fine"; the XIAO tray (a bench accessory, not in
  the package) "works great as storage". The first A03 lifted off the bed
  and was dragged in its first layers. The second A03 (brimmed, the bed
  face plain) printed: the P4 "fits perfectly" in the screen pocket; both
  lugs "snapped off during removal of the supports" the slicer had put
  under their windows.
- **The face glued** (thirty-ninth cut, 2026-11-28; the owner, after key 3
  of B04 tore off the bed on two prints: "lets skip the keys ill just glue
  the face to the body"). The dovetail channels and head pockets are gone
  from the plate's front and the face's back, keys.mjs and B04 with them:
  the two bed faces lie flat on each other, 10 158 mm^2 of land, the whole
  plate front but the mouth and the bores (a gate, floor 8000), and a bead of
  medium CA round the plate's front holds the face for the body's life.
  The cover still loads from the front; the plunger stays in its bore. The
  grip's gate reaches to the joint plane. T03 and T06 are the glue pair.
  Five printed parts, no fastener, one glued joint.
- **The rear face plain** (fortieth cut, 2026-11-29; the owner, on the
  first A03 print lifting off the bed: "remove the hand grips and the logo
  on the part i think thats fucking it up"). The frame is a thin ring
  128 x 80 printed rear face down at 0.10, and the thumb grooves (fourteen
  1.0 x 0.6 cuts across the X- border) and the 8 mm symbol 1 mm deep in the
  X+ border were cut into its bed face: the first layer there was strips
  and islands with almost nothing holding, and the ring lifted and was
  dragged. Both are off (`rearFacePlain`, their parameters kept for a
  rear-up print); the 3 mm ID stays. The print plan adds a 6 mm brim, a
  0.20 first layer, bed 85 C for it and the fan off for three layers.
- **The lugs' roots filleted** (forty-first cut, 2026-11-29). The lug was
  a 1.4 x 10 plate standing 6.6 off the frame's inner face, its root a
  layer boundary; prying the supports off the windows broke both at the
  root. A 45 degree fillet 1.0 tall on the lug's inner face and both
  ends (`qsLugRoot`; the bridge side stays flat) makes the root 2.4 x 12,
  and the slot's mouth in the side wall is flared 1.2 to clear it. Both
  face up in print. A gate measures the section 0.1 above the frame. The
  print plan says supports OFF in so many words: the windows bridge
  9.4 mm, and a slicer's supports under them are what broke the lugs.
- **The signature on the front** (forty-second cut, 2026-11-30; the
  owner, on the face's file: "the logo and the wordmark should be on the
  upperside not on the plate side it gets glued so there is no reason
  for it to have it downward"). The symbol, "odd jobs" and "kino D4"
  were engraved 0.4 in the face's back, mirrored, from the days the face
  was screwed on; the back has been the glue land since the thirty-ninth
  cut. They are now engraved 0.4 in the front, centred in the upper field
  above the horizon (the top face in print, two layers, no overhang), and
  the back is plain. The owner decides the print set: all five parts
  print now without A01 proving the latches first (2026-11-30).
- **The marks placed** (forty-third cut, 2026-11-30; the owner: "place
  the marks nicer"). The first placing was a three-line block, the
  symbol 8, the wordmark 22, the model mark 40, centred and floating. Now
  one line: everything the bar's wordmark's height (6.65), the symbol and
  "odd jobs" starting on the line the bar's wordmark starts on (3.6 in
  from the window's left rim), "kino D4" ending 6 in from the face's
  right edge, the line centred between the horizon's lip and the top
  edge's round. The gate holds the alignment and 8 mm or more between the
  lockup and the model mark.
- **"kino D4" alone** (forty-fourth cut, 2026-11-30; the owner: "remove
  the odd jobs logo leave the kino logo"). The symbol and "odd jobs" are
  off the face; the brand is on the bar and nowhere else on it. The model
  mark stays where the lockup started, on the bar's alignment line, at
  the bar's type size.
- Bench, 2026-11-30: the shell printed. The owner: "there is no easy way
  to insert the carrier with the cameras attached given i need to do it
  in a space that covered by the carrier and somehow the camera holes now
  dont fit the cams"; "it did fit the one test we did but on the fully
  body print it doesnt".
- **The pockets for four heads at once** (forty-fifth cut, 2026-11-30).
  The pocket was 8.1 with two rigid datum walls and 0.3 ribs on the other
  two, sized on one head pushed into the gauge by hand and aligned by eye.
  Four heads on four XIAOs in headers each sit off nominal by their own
  amount; the first off by more than the rib crush cannot enter a rigid
  wall, the others wait behind it, and all of it happens 26 mm inside the
  cavity. Now: the pocket is the head plus 0.4 of scatter a side (8.7,
  `camHeadScatter`, PROVISIONAL), two 0.6 ribs on each of the four walls
  centre the head and still bite 0.2 at nominal, a 1.2 mm 45 degree
  funnel at the mouth catches a head off by the scatter plus the carrier's
  0.5 of float, and the ribs begin 1.4 under the inner face with a ramped
  start, so a head is in and square before the pinch. The gates probe the
  funnel, the rib-free entry and the ribs on each wall. T12 is the shell's
  plate alone with the four real pockets: the real carrier goes onto it
  in the open, and it prints in an hour and a half before the shell
  prints again. The first shell is scrap but for the bridges: spring them
  with a nail and tell the latches' story before it goes.
- **The carrier is the datum, the heads float** (forty-sixth cut,
  2026-11-30; the owner: "whats your plan to fix the issue of actually
  inserting the cameras and the carrier at the same time?", then "do
  it"). The forty-fifth still pinched the heads, and a pinch on the heads
  locates four scattered parts and fights the quickswap, which wants the
  stack out with the frame. Now eight triangular crush ribs on the
  cavity's four walls (0.6 proud into the 0.5 gap, 0.1 of bite a side,
  1.4 at the wall) take the carrier's edge over the last 3 mm before the
  ledge, ramped at the rear, two per wall on bare edge, the bottom pair
  clear of the USB opening. The head pockets are clearance only: 9.0
  (the head + 0.4 of scatter + 0.15 of carrier location a side) with the
  1.2 funnel kept; no rib touches a head. The view cone is 1.8 mm wide
  where it passes the 7.5 bore, so a head 0.5 off clips nothing. Gates:
  the carrier free up to the ribs, a rib on every station, the outline
  free between them, the ribs clear of the USB opening, the bite 0.1 to
  0.2; the crush gate now measures rib in the carrier's edge, not in the
  heads. T12 is a 9 mm ring of the shell's walls round the ledge (6 mm
  behind, 3 ahead) with the ribs, so the carrier can be watched landing
  through the open front (the plate is 27 mm ahead of the ledge; a coupon
  with both was most of the shell). One head's float is T02's. Insertion is
  now: slide the carrier in on its walls until it stops on the ledge,
  feel the ribs take it, click the frame; nothing needs finding.
- **Slack in the chain** (forty-seventh cut, 2026-11-30; the owner: "give
  the carrier a bit of space like half or one mm so the body to carrier
  to p4 to the p4 face part isnt so mm perfect incase of some miss
  measurements"). The chain had two hard datums in the front direction,
  the ledge and the pocket floor the lens front sat on, 26.0 apart on
  paper through a socket, a PROVISIONAL 2.5 header insulator and Seeed's
  15.0: anything running long would have held the carrier off the ledge.
  Behind, the frame's inner face stood 0.4 off the glass, the never-touch
  rule and nothing more. Now the lens front stops 1.0 short of the pocket
  floor (`lensFloorGap`, five layers; the plate and the face move out by
  it) and the frame stands 1.0 off the glass (0.4 the rule, 0.6 slack,
  three layers; the frame and the joint move back by it), with 3 mm foam
  in the same 0.8 groove, 40 % squeezed, 23 to 57 % over +-0.5 of stack
  (`stackTol`). The carrier on the ledge is the one Z datum. Body 53.7
  deep (52.1). Gates: the lens front short of the floor, slack at both
  ends, the squeeze over the wider tolerance; the chain gate carries the
  new term. The view cone is still inside the 7.5 bore (2.7 wide at the
  bore's front). The T12 ring is unchanged: the ledge and the ribs did
  not move.
- **The lug's rails** (fiftieth cut, 2026-12-01; the owner, from the
  slicer: "on the P4 part these are way too thin for it to print
  properly, the snaps that go into the case"). The latch lug's window
  was cut 0.3 from each edge of the 10 mm lug, so the two rails that
  carry the whole latch tension from the tip bar into the lug were 0.3
  wide: no slicer prints them, the tip bar was an island, and the latch
  held nothing. The rails are 1.2 (three lines), the window 7.6, the
  tooth on the shell's bridge 7.0 to pass between them, and the lug 1.8
  thick (from 1.4). The shell's slot follows the lug. A01 and A03 change;
  the A01 of the forty-eighth cut on the bed has the 9.0 tooth and does
  not latch this frame. A gate holds the rails' width, the lug's
  thickness and the tooth between the rails.
- **The face jig** (forty-ninth cut, 2026-12-01; the owner: "a branded
  nice looking tool that will at the same time go into all four camera
  holes that will align the face and the body for the glue, something
  reusable and nice looking"). A02 is glued flat on A01's plate and
  nothing but the glue line registers it. J01 is a 3.6 mm PETG bar in
  the cover's track with four 7.0 pins down through the face's cells,
  the plate's bores and the empty camera pockets into the cavity, each
  under a 45 degree cone on the cell's sink's own line, each necked to
  4.8 behind the plate with a 7.0 head. J03 is a 83 x 17 x 3 PETG lock
  bar in the comb's relief behind the plate with a keyhole at each pin:
  dropped over the four heads and slid 3.5 mm it rides the necks, and a
  ramp beside each slot draws it 0.2 forward, so the heads pull the bar
  against the plate's inner face while the cones press the face onto
  the plate: the face is clamped flat at all four lens positions while
  the glue cures (the owner: "it needs to go way further in, it needs to
  lock the two together so it's a perfect glue job"). The heads end 5
  mm behind a lens front: the jig goes on before the core, never with
  it in (gated). J02 is a
  151 x 16 x 3 PLA plate across the face in the horizon's band with the
  ODD JOBS wordmark raised 0.8 on its top, 40 wide, and two 10 mm tabs past the
  face's edges; a 0.4 pocket in its bed face takes J01's back, glued
  once. Two parts because one would have put its visible face on the
  bed: J01 prints pins up, J02 mark up, J03 ramps up. Twelve gates: the
  pins in the cells, bores and pockets, the cones on the sinks' line,
  the heads behind a lens and the jig before the core, J03 in the relief
  and on the necks, J01 between the lips and over the rail, J02 in the
  band, the wordmark's stroke, the two IDs in material, the pins through
  the face and the shell, J03 clear of the shell, J03's draw on the
  heads, J01 and J02 meeting only at the pocket. J = jigs in the part register.
- **The head comb** (forty-eighth cut, 2026-11-30; the owner: "the main
  issue is the fitting the cameras into the body given the cable is
  short and a hand or tool cant reach in there easily while they are on
  the carrier", then a photo of one module: the head hangs on its flex
  with nothing on the board to locate it, folded onto the board over
  the USB-C end, as the body is drawn). The funnels were the only
  answer to four loose heads 26 mm inside the cavity, and a tilted head
  can stall on a funnel's corner. B03 is a 1.4 mm PETG plate, 82 x 16,
  that lies on the four module PCBs with a window round each head at
  the gauge's fit (8.1 on 7.9, T02's number), chamfered 0.6 on the back
  so a head 0.4 off is drawn to pitch; the four heads are set square
  and at pitch in the hand before the carrier goes in, and the shell's
  funnels take the set as one. It lies in a 1.4 relief cut into the
  plate's inner face over the lens band (`combRelief`, 0.75 clear a
  side, 3.0 of plate left) with the forty-seventh's 1.0 of air over it:
  the depth chain and the view cones are untouched (moving the plate
  out 1.4 instead put the cones through the face's 7.5 cells), body
  53.7. The A01 mark moves up 3 mm, clear of the relief. Seven gates: the window fit, the comb on the module
  PCBs and nothing else, its air under the plate, the heads through it
  into their pockets, clear of the shell, the funnel against the set's
  float (`combSetFloat`, PROVISIONAL), the entry chamfers. Six printed
  parts. T12 is unchanged.

Depth, re-added by a gate every build: 2.0 frame + 0.4 off the glass + 4.6 module (DERIVED from the bench's 17.5 glass to carrier front) + 3.3 inserts
+ 8.0 spacers + 1.6 carrier + 8.5 socket + 2.5 XIAO header insulator
(PROVISIONAL) + 15.0 XIAO back to lens front + 1.0 plate + 5.2 face
= 52.1 mm, against the field body's 74.5 over its lens bar. The body is 8.6
of it; the XIAO connectors (11.0) are the one
stack term the bench can shorten, with low-profile sockets and bare pins. The plate's inner face lands at Z 35.4
from the P4's PCB back, 3.9 mm above the Sense board's top.

## Gates

256 in `generate-carrier-body.mjs`, 0 failures (the list below is the
first cut's; the package README's "Gates" names the current set, which
adds the ledge, the carrier heads' clearance, the stack and the frame
refused turned round, the frame pins and their hold, the pry point open at
the joint, and every coupon's ID in material): the depth chain, the lens
front on the pocket floor, the face inset from the outline and over the
pins, the plan corner's wall on the diagonal, the roof over the stow zone
clear of the cover and its mark, the lip's slot, the keeper clear of the
cover at every position and the stop under it, the six pin holes open and
blind, the strap slots and channels open and clear of the screws, the
window's chamfer, the marks and pads on
their decks, the shutter bore's roof inside the pod, the field cone clear of the shell, the face and
the stowed cover at every station, the closed cover blanketing every cell,
the cover held by its detents closed and open and free between, the keeper
as the stop, the pin holes blind, the shutter bores and lead routes open, the
battery bay (56.4 x 49.4 x 6.3 mm between the P4
and the carrier, between the spacers; the cell goes on the P4's CN4 and the
P4's IP5306 charges it from the carrier's USB-C, so there is no SW6106 module
and no lead leaves the shell; a 505573 pouch does not fit this plan, a 50 x 50
class cell does), both parts one solid, an electronics dummy clear of both
parts with only the pinch ribs inside the nominal heads (5.3 mm^3), every
pocket, bore, shaft, foot, slot, opening and pilot probed open, every pillar
inside the carrier's 7 mm fastener keep-out, the carrier's sweep from the rear
clear up to the feet, the frame window over the whole active area, every
print's overhang inside its named bridges, holes and pockets (nothing
down-facing anywhere else), the cover on two lands over a relieved floor,
the frame off the glass and the gasket groove on the glass's margin with
its squeeze, all on the bed. `validate-stl.mjs`: 15 files, manifold, at their part counts.
No independent scan yet; `promote.mjs` says so every run. Found by the gates
while the face was written: a face hull 0.01 mm into the shell (100 mm^3), a
straight frustum probe that bulged past the bore, a 6 mm band that put the
cone's foot under the stowed cover, a single detent pair that touched
nothing at the cover's R0.6 corners, pin holes through the 2.5 mm base and
through the track floor, a lip a hair shallower than 45 degrees, a zero-area
triangle from a hull of 0.01 mm slabs, a groove cutter that was a hull of
three slabs (a square groove with a flat ceiling), grooves at 43.6 degrees
where 46 was meant, and the rim pocket above. In the seventh cut: two
zero-taper cones left on a bore that no longer needed them (four degenerate
triangles), a pocket probe sized for two ribbed walls when the pocket has
one per axis, a straight-line cone probe that overshot the real cone at
the track floor, and chamfers drawn with their 0.01 overshoot in the height
(44 degrees, counted as overhang) instead of the radius. In the eighth: the
frame's bed chamfer drawn 0.39 high (61 mm^2 at 44 degrees), and the
panel datum moving 1.5 mm with the face's edge (the mid-travel probe
touched a detent) until `bandBottomInset` was re-based on the chamfer. In
the ninth: the keeper's foot drawn with a flat underside (85 mm^2 hanging
in a foot-up print) until it was sloped 47 degrees, and the keeper gate
reading the foot as the stop face. In the tenth, by binning the overhang
by position instead of summing it: the roof over the stow zone as two
cantilevers the area gate had passed as a bridge, the floor relief cut
into the void, and the horizon channel's 0.01 mm end skin.

## Sources read for the eighth cut

The owner asked (2026-11-20) that the body be printable and recognisable and
that the award winners be studied before the judges ran again. Read:
[Sigma BF, Red Dot Best of the Best 2026](https://press.sigmaphoto.com/corporate/05/sigma-bf-wins-red-dot-best-of-the-best-in-red-dot-award-product-design-2026/),
[Sigma BF, iF Gold 2026](https://press.sigmaphoto.com/corporate/03/sigma-bf-camera-wins-if-design-award-2026-gold/),
[Sigma BF, Good Design Gold 2025](https://press.sigmaphoto.com/corporate/10/sigma-bf-camera-wins-good-design-gold-award-and-minister-of-economy-trade-and-industry-award/),
[Sigma BF reviews: "minimal to a fault"](https://www.engadget.com/cameras/sigma-bf-hands-on-minimal-to-a-fault-144024445.html) and
[PetaPixel](https://petapixel.com/2025/03/06/sigma-bf-review-riding-the-knifes-edge-of-too-simple/),
[Fujifilm GFX100RF, Red Dot](https://www.red-dot.org/project/fujifilm-gfx100rf-89157),
[Leica T, Red Dot](https://www.red-dot.org/project/leica-t-33976) and
[its touchscreen reviews](https://www.dpreview.com/reviews/leica-t-typ701),
[Instax mini Evo Brown, Red Dot Best of the Best 2024](https://www.red-dot.org/ko/magazine/fujifilm-instax-mini-evotm-brown),
[Ricoh GR IV, Good Design 2025](https://www.digitalcameraworld.com/photography/awards-and-competitions/cult-compact-camera-wins-major-design-award-for-its-redefined-minimalist-style),
[Red Dot judging criteria](https://www.red-dot.org/pd/red-dot-jury-1),
[Fujifilm X half reviews](https://www.dpreview.com/reviews/2988698485/1),
[Hasselblad X1D reviews](https://www.techradar.com/reviews/hasselblad-x1d-review),
[Camp Snap](https://www.techradar.com/cameras/compact-cameras/camp-snap-camera-review),
[Paper Shoot](https://www.digitalcameraworld.com/uk/reviews/paper-shoot-paper-camera-review),
[Kodak Charmera](https://petapixel.com/2025/12/20/kodak-charmera-review-reto-makes-a-retro-redo/).
Widened for the ninth cut (2026-11-21, the owner: "not just award cameras,
the whole design awards") with the published criteria and jury practice
across awards and categories:
[Red Dot judging qualities](https://www.red-dot.org/pd/red-dot-jury-1),
[Red Dot Best of the Best, how few win](https://www.red-dot.org/zh/magazine/finest-quality-red-dot-jurors-award-top-class-design-products),
[IDEA criteria and jury](https://www.idsa.org/awards-recognitions/idea/),
[Good Design Award: types of awards and the Grand Award vote](https://www.g-mark.org/en/apply/gda/guide/typesofawards),
[Good Design Award 2025 results](https://www.g-mark.org/en/learn/past-awards/gda-2025/results),
[Compasso d'Oro, ADI](https://www.adidesignmuseum.org/en/?p=8378) and
[the 2022 winners](https://domusweb.it/en/design/gallery/2022/06/20/the-winners-of-the-2022-compasso-doro-awards.html),
[iF Design Award 2025 winners](https://ifdesign.com/en/if-magazine/newsroom/if-design-award-2025-the-winners),
[a juror's account of judging](https://www.mckinsey.com/capabilities/mckinsey-design/how-we-help-clients/design-blog/learning-by-doing-a-design-award-jury-experience),
and the failures:
[the Humane AI Pin](https://www.engadget.com/ai/the-humane-ai-pin-debacle-is-a-reminder-that-ai-alone-doesnt-make-a-compelling-product-190119112.html),
[the AI gadget debacle of 2024](https://www.fastcompany.com/91231902/the-great-ai-gadget-debacle-of-2024),
[consumer product design failures](https://www.onshape.com/de/blog/epic-consumer-product-design-failures).
The lessons are in the package README ("What the design awards taught").

## Compatibility

Additive. The carrier D1 is unchanged. The field body and the resin body stay
as released; their XIAO clamps and loom are not used here. Firmware
unchanged.

## Staged

The P4's TF slot opening and the C6 service access, an interference gate
against the carrier's own part model, the serial engraving and any line under
4 mm of cap height ("made for bad ideas."), the second round of coupons
(the gauge T02 for the head size, T03 for the ledge and the face pin, T04
for the strap skin and the frame pin's hold), a `hand` parameter, the
independent scan. Issue #252 carries the open inputs: the soldered
header's insulator height, the spacer height with the socket home, the
head size (the first pocket was loose) and stack height on a seated node,
the pins' hold, the active area's position, the field of view.

Fifty-sixth cut (2026-12-03): the head comb becomes the head bracket on
the owner's design, a part on the carrier's own two bottom screw holes
that holds the four heads in its ribbed windows and presses each onto its
module PCB with four 0.4 mm leaves, the flex out of the chain. A01 and A02
unchanged, byte for byte. Two M2 x 25 pan heads join the C03 count for the
socketed build (the carrier's bottom pair, one size longer).

Fifty-seventh cut (2026-12-03): the bracket on all four of the carrier's
screw holes, the owner's word: two thin rails flat on the carrier's front,
one a hole pair, four angled legs (69 to 75 degrees socketed, 49 to 58 soldered) from the rails
through the gaps between the boards up to the blocks between the heads, a
post for the centre block. The screws become the carrier's own four, short:
M2 x 8 pan heads proud on the rails' bosses (the M2 x 25 pair is withdrawn).
A01 and A02 unchanged, byte for byte. The fifty-sixth cut's `shell.mjs`
still imported the deleted comb module; fixed here.

Fifty-eighth cut (2026-12-03): the owner's word on the rails, "use the
current bracket we use now, just add the legs onto it". The fifty-sixth
cut's sheet and posts are back, with posts at the top holes too and a leg
angled in plan from each to the outer block's tail; the four screws are
one kind, M2 x 25 (the M2 x 8 set is withdrawn). Printed feet down with
supports under the sheet. A01 and A02 unchanged, byte for byte.

Fifty-ninth cut (2026-12-03): the owner, "the bracket is too tall, make
the legs angled". The top posts become 1.5 mm feet with M2 x 8 pan heads
proud on them, and the legs climb from beside the feet to the sheet's
height at 69 degrees (49 soldered). The bottom posts keep M2 x 25: two of
each. A01 and A02 unchanged, byte for byte.

Sixtieth cut (2026-12-03): the owner, "the other legs also need to be
short". The bottom posts become feet too, their legs climbing into the
sheet's underside; four M2 x 8, the driver through a 5 mm way in the sheet
at the bottom pair. The M2 x 25 pair is withdrawn. A01 and A02 unchanged,
byte for byte.

Sixty-first cut (2026-12-04): the owner, "make it easier to print; for
mounting use the same mounting design as the previous comb for the cameras
but update it given you have the measurements; the large rectangle isn't
necessary, the comb on the legs already holds it in place". The leaves are
withdrawn: the heads are held by the ribbed windows as the fifty-fifth
cut's comb held them, the window now the full height of the 2.0 head's
body. The sheet and the middle block are withdrawn; the bottom legs carry
two 3 mm rails into the outer blocks. A01 and A02 unchanged, byte for
byte.

Sixty-second cut (2026-12-04): the owner, "this bracket is missing the
slope that the comb has to make it fit nicely into the case". The
fifty-fifth cut's funnel bosses return round the windows as the lead-in,
0.1 off the funnels' flanks so the carrier on the ledge stays the datum.
A01 and A02 unchanged, byte for byte.

Sixty-third cut (2026-12-08): the owner, with the sixty-second printed,
"make the actual bracket a bit thicker so it doesnt snap along the camera
inserts during inserting". The plate goes from 1.7 to 2.0 thick (0.2
under the relieved face, from 0.5) and from 4.0 to 4.4 beside each window
(0.35 left in the relief, from 0.75). The shell is not reprinted: A01 and
A02 unchanged, byte for byte. Where the printed part broke is not
recorded; if the new one breaks, photograph the break before the next cut.

Sixty-fourth cut (2026-12-08): the owner, "clean up the bracket a bit so
there is no 90 degree angles and make it nicer looking". Every outer edge
is broken, a round in plan and a chamfer in Z; the feet are round-cornered
pads; each rail widens into its block over a shoulder. No fit changed.
A01 and A02 unchanged, byte for byte.

Sixty-fifth cut (2026-12-09): the owner, "the latches that hold it to the
body break off quite easily it has now happened 3 times on 3 prints", and
the frame will be printed in PLA. The lugs stand 7 mm up from the frame
with their layers across them, so a knock or a pull breaks them at a layer.
Each lug goes from 1.8 x 10 to 2.6 x 18 and its rails from 1.2 to 5.2; the
window, the tooth and the bridge keep their sizes. A01's slots are 0.8
deeper, so A01 and A03 are a pair from this cut. Not printed yet: where a
lug breaks next, if it does, photograph the break before the next cut.

Sixty-sixth cut (2026-12-09): the owner, "dont rework the shell all you
are to rework is the rear frame". The sixty-fifth cut's thicker lug needed
a deeper slot in A01 and is withdrawn. The lug keeps its 1.8 and grows
along the slot A01 already has: 23 wide where it was 10. A01 is the
sixty-fourth cut's, byte for byte. Not printed yet.

## Files changed

- `hardware/cad/KINO_CARRIER_BODY/` (new; `print/` and `coupons/`)
- `docs/MAKING_OF.md`, `docs/assets/making-of/` (the archive of every cut's renders)
- `hardware/cad/README.md`
- `hardware/manifest.json`, `hardware/CHANGELOG.md`, `hardware/BOM.csv` (the inserts and screws), `versions.json`

## Verification

- [x] BOM and manifest agree (two BOM lines for the body's joints: twelve M2 heat-set inserts and twelve M2 screws; no screw into a board).
- [x] Wiring and GPIO records agree (unchanged).
- [ ] Assembly and acceptance procedures: the package README carries the assembly; `hardware/TESTING.md` unchanged until a body is printed.
- [x] Affected firmware and KDP assumptions were tested (none affected).
- [ ] Closed-enclosure checks: pending the first print.
- [x] `npm run version:check` passes.

## Decision

Design in progress. Three coupon rounds are printed and read (2026-11-21):
the head size (8.1), the ledge fit and the button are settled; the insert
holes (T04 in PETG, T06 in PLA) and the real face with its cover (the
leaf detents) decide before the body prints. Still open: the soldered
header insulator, the P4 module can, the spacer height, a cell that fits
the bay.
