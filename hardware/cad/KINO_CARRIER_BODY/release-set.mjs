// The one list of what this package ships, where it goes, and in how many
// pieces. validate-stl.mjs and promote.mjs both read it.
//
// Part IDs: A = enclosure, B = moving and interaction parts, C = the
// consumables that are not printed (the foam, C02; the inserts C01 and the
// screws C03 went with the twenty-fifth cut's joints), J = the jigs
// (tools for the build, not parts of the body), T = test coupons, P = the
// coupon plates. The same ID is engraved in the part (A01 to A03 and the
// coupons; the B parts have no face for it), in its file name, in the
// register in the README and on the bin.
//
// `parts` is the connected-component count: the cheapest check that a Boolean
// did what it was told.
export const RELEASE_SET = [
  { file: "A01-KINO_CARRIER_SHELL.stl", dir: "print", parts: 1 },
  { file: "A02-KINO_CARRIER_FACE.stl", dir: "print", parts: 1 },
  { file: "A03-KINO_CARRIER_REAR_FRAME.stl", dir: "print", parts: 1 },
  { file: "B01-KINO_CARRIER_LENS_COVER.stl", dir: "print", parts: 1 },
  { file: "B02-KINO_CARRIER_SHUTTER_BUTTON.stl", dir: "print", parts: 1 },
  { file: "B03-KINO_CARRIER_HEAD_BRACKET.stl", dir: "print", parts: 1 },
  // The face jig: a tool, not a part of the body. J = jigs.
  { file: "J01-KINO_JIG_FACE.stl", dir: "print", parts: 1 },
  // Coupons: pieces of the real parts cut out with boxes. Print these first.
  { file: "T01-KINO_COUPON_SHRINK_BAR.stl", dir: "coupons", parts: 1 },
  { file: "T02-KINO_COUPON_POCKET_GAUGE.stl", dir: "coupons", parts: 1 },
  { file: "T03-KINO_COUPON_LEDGE_CORNER.stl", dir: "coupons", parts: 1 },
  { file: "T04-KINO_COUPON_STRAP_SHELL.stl", dir: "coupons", parts: 1 },
  { file: "T05-KINO_COUPON_DECK.stl", dir: "coupons", parts: 1 },
  { file: "T06-KINO_COUPON_FACE_CORNER.stl", dir: "coupons", parts: 1 },
  { file: "T07-KINO_COUPON_TRACK.stl", dir: "coupons", parts: 1 },
  { file: "T08-KINO_COUPON_COVER_SOFT.stl", dir: "coupons", parts: 1 },
  { file: "T09-KINO_COUPON_COVER_FIRM.stl", dir: "coupons", parts: 1 },
  { file: "T10-KINO_COUPON_FACE_SHUTTER.stl", dir: "coupons", parts: 1 },
  { file: "T12-KINO_COUPON_LEDGE_RING.stl", dir: "coupons", parts: 1 },
  // Bed plates: the coupons that print together, in one file each.
  { file: "P1-COUPON_PLATE_T01_T02.stl", dir: "coupons", parts: 2 },
  { file: "P2-COUPON_PLATE_T03_T04.stl", dir: "coupons", parts: 2 },
  { file: "P3-COUPON_PLATE_B01_T08_T09.stl", dir: "coupons", parts: 3 },
];
export const RELEASE_DIRS = ["print", "coupons"];
// Non-mesh outputs of a build and where they go.
export const RELEASE_FILES = [
  { file: "carrier-body-release-report.json", dir: "reports" },
];
// Extensions promote.mjs sweeps out of the release folders when they are not
// in the set above.
export const SWEEP_EXT = [".stl", ".pdf", ".svg", ".3mf"];
// The stack dummy and the assembled preview stay in .candidate/: they are
// pictures and gates, not parts.
export const RELEASE_PROCESS = {
  "A01-KINO_CARRIER_SHELL.stl": "FDM, black PETG, 0.20 mm, front plate on the bed, no support; slicer shrink compensation 0.2 % from T01",
  "A02-KINO_CARRIER_FACE.stl": "FDM, dark blue PLA, 0.20 mm, back down, no support",
  "A03-KINO_CARRIER_REAR_FRAME.stl": "FDM, PLA since the sixty-fifth cut (the owner, 2026-12-09; black PETG until then), 0.10 mm, rear face DOWN since the quickswap (the screen pocket, the two latch lugs and the four stop fingers grow up from the inner face), supports OFF (the second A03's lugs snapped at the root when the supports the slicer had put under their windows were pried off; since the forty-first cut the roots are filleted), a 6 mm brim (a thin ring on the bed); the lugs are 1.8 x 23 since the sixty-sixth cut (1.8 x 10 broke off three prints) and go into the A01 already printed; the lugs' window tops are 7.6 mm bridges and print as bridges; the rear face plain since the fortieth cut but for the ID (the thumb grooves and the symbol lifted the first print off the bed)",
  "B01-KINO_CARRIER_LENS_COVER.stl": "FDM, black PETG, 0.20 mm (its heights are whole layers), back down, no support, a 4 mm outer brim for the arms, and the two breakaway ears at the bottom corners printed with it (fifty-first cut: an arm lifted on two brimmed prints); twist each ear off at the corner by hand after the print cools (one-layer necks waisted on the corner line); a fingernail takes any whisker; minimum layer time 10 s for the lip",
  "B02-KINO_CARRIER_SHUTTER_BUTTON.stl": "FDM, dark blue PLA, 0.08 mm, flange down, no support; the plunger alone",
  "B03-KINO_CARRIER_HEAD_BRACKET.stl": "FDM, black PETG, 0.20 mm, feet down as the file lies (the four feet on the bed), supports from the bed under the two rails and the plate's ends, no brim: the head bracket, the fifty-fifth cut's comb with four 8.1 windows (four 0.3 crush ribs and a 0.5 chamfer each, the ribbed window as tall as the 2.0 head's body allows, the comb's 45 degree boss round each window as the lead-in into the pocket's funnel), carried by two blocks in the outer gaps between the module PCBs on two 3 mm rails over the XIAO row, on four legs climbing from thin feet at the carrier's four screw holes; four M2 x 8 pan heads through the feet into the spacers; it goes onto the four heads and onto the carrier before the core goes in",
  "J01-KINO_JIG_FACE.stl": "FDM, black PETG, 0.20 mm, standing on its long edge as the file lies (the plate's, the bar's and the arms' bottom edges on the bed), no support, a 4 mm brim: the face jig in one piece (fifty-fourth cut): a 3.6 bar in the cover's track with four 7.0 pins under 45 degree cones that seat in the face's cells and run through the face and the plate's bores into the empty pockets; the handle plate across the face with the ODD JOBS wordmark raised 0.8 on its top and two 10 mm tabs; from each tab a 3.6 mm spring arm back along the side wall to a 30 degree tooth that hooks behind the wall's rear end, the frame off: the arms splay 2.1 to go over the walls and clamp the body to the handle with about 5 N each. On before the core, never with it in; a tool, not a part of the body",
  "T01-KINO_COUPON_SHRINK_BAR.stl": "FDM, black PETG, 0.20 mm: a 100 x 10 x 3 bar; measure it, set the slicer's shrink compensation, never scale the shell",
  "T02-KINO_COUPON_POCKET_GAUGE.stl": "FDM, black PETG, 0.20 mm, plate down: three clearance camera pockets of 8.7, 9.0 and 9.3 mm with their funnels, reliefs and bores, each labelled; one head on its XIAO must float in the 9.0 without touching",
  "T12-KINO_COUPON_LEDGE_RING.stl": "FDM, black PETG, 0.20 mm, front end down like the shell, no support: a 9 mm ring of the shell's four walls round the ledge (6 mm behind it, 3 ahead) with the eight crush ribs and their ramps; the real carrier with its four heads slides in from the rear and lands on the ribs and the ledge in plain view; print it before the shell",
  "T03-KINO_COUPON_LEDGE_CORNER.stl": "FDM, black PETG, 0.20 mm, plate down: the cavity's lower-left corner with 24 mm of ledge on two walls and the plate's flat front round the corner; the carrier's corner lands on the ledge, T06 glues onto it",
  "T04-KINO_COUPON_STRAP_SHELL.stl": "FDM, black PETG, 0.20 mm, cut face down: the bottom wall's rear end with its tunnel and two strap slots; pulled to 100 N on a 2.5 mm cord",
  "T06-KINO_COUPON_FACE_CORNER.stl": "FDM, dark blue PLA, 0.20 mm, back down like the face: the face's lower-left corner with its flat back, the window's corner and the left wall's detent channel with its lower tooth; glued to T03 to try the joint",
  "T07-KINO_COUPON_TRACK.stl": "FDM, dark blue PLA, 0.20 mm, back down like the face: the face's whole window band, both side walls with their lips and detent teeth, the bottom and top rims (the stops), the four cells; the real B01 cover (black PETG, 0.08) presses in from the front, stowed, and clicks in it; a flat plate behind it for the shell's plate",
  "T08-KINO_COUPON_COVER_SOFT.stl": "FDM, black PETG, 0.20 mm, back down, no support, a 4 mm outer brim (the arm is a 1.3 mm strip on the first layer and curled without one): B01 as it is (1.3 mm arms, about 4.0 N to open, 3.0 to close) with T08 on its top: the owner chose T08 of the three on the sixth T07 (2026-11-28) and B01 took its arms; nothing thinner prints as three lines",
  "T09-KINO_COUPON_COVER_FIRM.stl": "FDM, black PETG, 0.20 mm, back down, no support, a 4 mm outer brim: B01 with 1.45 mm arms (about 5.6 N to open, 4.1 to close), the firmer reference; T09 on its top",
  "T10-KINO_COUPON_FACE_SHUTTER.stl": "FDM, dark blue PLA, 0.20 mm, back down like the face: the face's top-right corner with the shutter's pocket in its back and the door over the slot; hold or tape it over T05's front with the real switch and B02 in T05, and press the button as in the body",
  "T05-KINO_COUPON_DECK.stl": "FDM, black PETG, 0.20 mm, plate down like the shell: the whole pod with the deck over it, the wall corner it joins, the plate with the mouth and the cavity behind the pod to just past the carrier's ledge; the closed bore and its six ribs, the step, the chamber, the switch's passage through its rear wall back to the ledge (fifty-third cut), the floor and the leg channels (3.6 wide, out through the pod's rear face and flared there; the crush ribs at the front of the wall-side channel only, the leads' legs in the other). The B02 plunger goes in first through the mouth; then the switch with its leads soldered along the legs comes up into the passage from the cavity side and forward onto the floor; a thumb over the mouth stands in for the face",
  "P1-COUPON_PLATE_T01_T02.stl": "FDM, black PETG, 0.20 mm: T01 and T02 on one bed; set the slicer's shrink compensation from T01 (0.2 % measured), find the pocket width on T02",
  "P2-COUPON_PLATE_T03_T04.stl": "FDM, black PETG, 0.20 mm: T03 and T04 on one bed; the ledge under the carrier's corner and the plate's flat front, the strap tunnel and slots",
  "P3-COUPON_PLATE_B01_T08_T09.stl": "FDM, black PETG, 0.20 mm, back down, no support, a 4 mm outer brim (the arms are thin strips on the first layer: T08 and T09 curled without one, 2026-11-27, starting at the bump's foot, which was a sliver and is now the bed chamfer); minimum layer time 10 s for the lips: B01 (no mark), T08 (the same arms, marked) and T09 (stiffer) on one bed; the owner chose T08 on the sixth T07 (2026-11-28)",
};
