// KINO D4 carrier body: every number the geometry reads, and the stack chain
// derived from them once. Millimetres.
//
// Body frame: X right and Y up as the camera is seen from the FRONT (lenses
// toward the viewer), Z toward the viewer. Z = 0 is the back face of the P4's
// PCB, so the display sits at negative Z and the lenses at positive Z.
//
// The carrier (hardware/pcb/kino-d4-dev-carrier/design/placement.py) is drawn
// in the P4 frame, x right and y DOWN as the front face is read. The two frames
// meet at the carrier's own outline: X = x - EDGE.x1 = x + 0.695, and
// Y = EDGE.y2 - y = 70.105 - y. The figures below are restated in the body
// frame by hand; an independent statement of the same measurement is worth
// more than a shared constant, and the gates re-add the chain every build.

// Which build: the dev camera on sockets (the default) or the final one with
// the XIAOs soldered to the carrier.
export const BUILD = process.env.KINO_XIAO === "soldered" ? "soldered" : "socketed";
const SOLDERED = BUILD === "soldered";

export const P = Object.freeze({
  // ---- The carrier D1, the chassis of this body ----------------------------
  carrierW: 118.40,
  carrierH: 70.80,
  carrierR: 3.0,             // outline corner radius
  carrierT: 1.6,
  carrierClear: 0.5,         // per side in the cavity: the stack slides in from the rear; 54 mm walls bow, so 0.3 wedged on paper. The shrink itself is the slicer's (shrinkPct)
  shrinkPct: 0.2,            // MEASURED on T01 (2026-11-21): the 100.0 mm bar printed 99.8 uncompensated, 99.9 on the second plate. Set in the slicer as compensation; the model is never scaled
  // The four M2 holes, on the P4's insert pattern (61.9 x 54.8), 8.0 mm from
  // the carrier's top and bottom edges. H1 H2 top, H3 H4 bottom. The body
  // uses them for nothing: the dummy carries the standoffs and the carrier's
  // own pan heads, so the ledge is gated clear of them.
  carrierHoles: [[18.95, 62.80], [80.85, 62.80], [18.95, 8.00], [80.85, 8.00]],
  carrierHead: [3.8, 1.3],   // the carrier's M2 pan head, D x H (DIN 7985), on its front face at each hole
  // The ledge: a step in the cavity at the carrier's front face, every
  // side, on which the carrier's edge lands. Nothing on the carrier's front
  // face is within 4.3 mm of its edge (J1001 at the right is the nearest),
  // and the P4 is 2.0 inside the carrier's outline, so behind the ledge the
  // cavity is full width down to the glass and the stack still slides in
  // from the rear. The owner's rule after the first prints: no M2 anywhere
  // in the body's hold, neither the carrier's heads nor screws of its own.
  ledgeW: 2.0,               // 1.5 of bearing with the carrier pushed 0.5 to one side
  carrierEdgeKeepOut: 4.0,   // the nearest front-face part to the carrier's edge, gated against the ledge and the clearance
  // Camera stations: the XIAO socket centres, 22 mm pitch, 9 mm left of the
  // board centre so CAM 4 clears the USB window.
  cameraXs: [17.195, 39.195, 61.195, 83.195],
  socketCentreY: 35.40,
  // The OV3660 head sits 6.95 mm from the board centre on the USB-C side:
  // the Sense board's camera connector is at the pin-7 end and the flex
  // folds the head back over the module, so the lens lands on the other
  // side of the centre (the same fold that turns the image over, which the
  // node undoes in BOARD_CAM_VFLIP). On the carrier the XIAOs stand USB-C
  // up, toward the LINK headers (JP200-JP500 at y 69.5 against the sockets
  // at 84.7 in the board file), so the lens row is ABOVE the socket row.
  // Fifty-second cut, 2026-12-01: the owner's A01 and A02 took the heads
  // only with the modules in upside down; the sign had been read off the
  // unfolded drawing.
  lensOffsetY: 6.95,
  // The carrier's window over the P4's two USB-C ports (plugs come through it
  // from the front). Body frame.
  usbWindow: [92.295, 26.205, 99.395, 49.705],
  // The carrier's own USB-C (J1000), on the back face, opening over the
  // bottom edge. Centre X, shell height, plug overmold.
  usbCX: 109.695,
  usbShellH: 3.26,
  usbPlug: [12.4, 6.5],      // overmold width x height
  usbPlugClear: 0.5,         // per side
  // The carrier's front-face connectors, for the dummy and the pod gate
  // (placement.py, restated in the body frame): J1001 (XH 6-way, rot 270),
  // J103 and J101 (XH 2-way, the shutter lead's target) and the four JP
  // links, each as [x0, y0, x1, y1, height].
  frontParts: [
    [108.3, 38.4, 114.1, 55.9, 7.0],   // J1001
    [34.75, 10.2, 42.65, 15.95, 7.0],  // J103
    [49.8, 9.2, 55.6, 17.1, 7.0],      // J101
    [3.7, 49.3, 8.7, 51.9, 6.0], [25.7, 49.3, 30.7, 51.9, 6.0], [47.7, 49.3, 52.7, 51.9, 6.0], [69.7, 49.3, 74.7, 51.9, 6.0],   // JP200 to JP500
  ],
  // The three edge LEDs on the back face at the bottom edge (PWR CAM FLT, X
  // 87.7, 93.7, 99.7) are NOT shown through the wall: three slots there did
  // nothing for the body (the owner, 2026-11-21), and the screen carries
  // status. They are read with the frame off.
  usbOpenR: 1.0,             // the USB opening's corners: a plain opening, no gable (the gable was a house on the bottom wall)

  // ---- The battery bay: the layer between the P4 and the carrier ----------
  // The owner's placement (2026-11-20). In plan the bay is what the four
  // spacers leave between them, 1 mm clear of each: 56.4 x 49.4 mm. In height
  // it is the spacer layer less the carrier's back-face parts under it
  // (nothing taller than an 0805 in this rectangle: 1.25 mm plus solder) and
  // the P4's module can. A 505573 pouch (55 x 73) does not fit this plan in
  // either orientation; the cell has to be a 50 x 50 class.
  batteryBay: [21.7, 10.7, 78.1, 60.1],   // body frame
  carrierBackPartsH: 1.5,
  p4CanH: 3.5,                 // PROVISIONAL: the ESP32-P4 module can on the P4's back
  cellT: 5.0,                  // the cell this bay is gated for, plus 0.5 mm of foam
  cellFoam: 0.5,
  cellSwell: 0.5,              // 10 % of the cell, gated: a swelling pouch must not lift the P4 off its spacers

  // ---- The P4 module -------------------------------------------------------
  p4W: 114.40,               // the bare module, spec p.6
  p4H: 66.80,
  p4Inset: 2.0,              // inside the carrier outline, every side
  // The owner measured the P4 with its screen, the standoffs and the bare
  // carrier (no sockets, no XIAOs) at 17.5 mm, glass front to carrier
  // front. With the inserts and the standoffs as measured, that leaves 4.6
  // for the module itself; the official CAD's 13.8 included something that
  // is not on the bench. A gate re-adds the four terms to the measurement.
  glassToCarrierFront: 17.5, // MEASURED: P4 + screen + standoffs + carrier, no headers
  p4T: 4.6,                  // PCB back to display glass front: DERIVED, 17.5 - 1.6 - 8.0 - 3.3 (the split between module and standoffs is the bench's to confirm)
  p4InsertH: 3.3,            // the brass inserts stand this far off the PCB back (MEASURED)
  activeArea: [93.60, 56.16],
  windowMargin: 1.0,         // per side beyond the active area

  // ---- The stack, the owner's decision -------------------------------------
  spacer: 8.0,               // M2 spacers on the inserts; the J100 socket floats 0.3 off home
  // Two builds of one body (KINO_XIAO): "socketed", the dev camera, the
  // XIAOs plugged into female headers on the carrier so they come off; and
  // "soldered", the final camera, each XIAO reflowed flat on the carrier by
  // its castellated edge, no header, 11.0 thinner.
  socketH: SOLDERED ? 0 : 8.5,              // the XIAO female headers' insulator
  xiaoHeaderInsulator: SOLDERED ? 0 : 2.5,  // PROVISIONAL: the soldered male header's insulator under the XIAO
  xiaoBoardT: 7.6,           // XIAO + Sense boards, back face to Sense top (MEASURED)
  camStackH: 15.0,           // XIAO back face to the lens's front face, Seeed's assembled figure
  xiaoBoardW: 17.8,
  xiaoBoardH: 21.0,
  camModulePcb: [15.5, 17.9],
  camModulePcbT: 3.5,
  camBody: 7.9,              // the head square, SET BY THE GAUGE (T02, 2026-11-21): the 8.1 pocket with 0.3 ribs on two walls "fits perfectly", 7.8 and 8.4 did not. The first T02 (8.7) was "extremely loose"
  // The heads touch nothing (forty-sixth cut, 2026-11-30). One head fitted
  // the gauge; on the printed shell the four did not fit their pockets.
  // Four heads on four XIAOs in headers each sit off nominal by their own
  // amount, and a pocket that pinches a head locates the wrong thing: the
  // first head off by more than the pinch stops at a wall, the rest wait
  // behind it, 26 mm inside the cavity where nothing can be seen; and the
  // pinch fought the quickswap, which wants the stack out with the frame.
  // Now the CARRIER is located: eight crush ribs on the cavity's walls
  // (cavRib*) take its edge in the last 3 mm before the ledge, and each
  // head floats in a clearance pocket with a funnel at its mouth. The
  // retention is the quickswap's: the frame's pocket holds the P4, the P4's
  // screws the carrier, the latches the frame. T12, the shell's front end,
  // proves it in the open.
  camHeadScatter: 0.40,      // PROVISIONAL: a head's place on the carrier off nominal, per side (the XIAO in its headers, the module in its connector); T12 confirms or moves it
  camCarrierLocate: 0.15,    // the carrier's own place on the wall ribs, per side (the ribs' crush and the PCB's outline)
  camPocketLeadIn: 1.2,      // a 45 degree funnel at the pocket's mouth in the plate's inner face, this deep and this much wider a side: a head off by more than the scatter still finds its pocket
  camGaugePockets: [8.7, 9.0, 9.3],   // T02's three clearance pocket widths with their funnels, for one head on its XIAO; the body's pocket is camBody + 2 x (camHeadScatter + camCarrierLocate)
  // The cavity's wall ribs: triangular crush ribs on the four walls' inner
  // faces, standing into the carrier's 0.5 of clearance, over the last
  // cavRibLen before the ledge only, with a ramped rear end: the carrier
  // slides in free and lands located. Two per wall, on bare edge.
  cavRibProud: 0.60,         // into the 0.5 gap: 0.1 of bite on the carrier's edge, per side, at nominal
  cavRibBase: 1.40,          // three extrusion lines at the wall
  cavRibLen: 3.0,            // the rib's run up to the ledge, in Z
  cavRibRamp: 0.8,           // its rear end, a 45 degree ramp over this height: the carrier's edge rides onto it
  cavRibX: [0.3, 0.7],       // the long walls' ribs, as fractions of the carrier's width (the bottom wall's second rib moves to 0.6, clear of the USB opening)
  cavRibY: [0.3, 0.7],       // the short walls' ribs, as fractions of the carrier's height
  camPocketCornerRelief: 0.5, // round reliefs in the pocket corners: a printed inside corner has its own radius and an 8.5 mm square head hits it before the ribs
  camBarrelD: 7.0,
  camHeadH: 2.0,             // the head's square body above the module PCB, to its flat front face the barrel stands on (the owner's caliper, 2026-12-03: "the head is 2 mm"); the barrel above it to lensFront
  lensBoreD: 7.5,            // 7.1 around a 7.0 barrel on the first layer, less the elephant foot, did not pass; the bore is hidden behind the face
  lensBoreChamfer: 0.4,      // at the plate's front, the bed side
  platePocketAhead: 1.0,     // plate left in front of the pocket to carry the bore and its 0.4 chamfer; five whole 0.2 layers (thin: 1.6 was a choice, not a need)
  lensFloorGap: 1.0,         // the pocket floor ahead of the lens front, nominal: 1.0 of air (forty-seventh cut, the owner, 2026-11-30: half a millimetre to a millimetre of space in the chain in case of a mismeasurement). The carrier on the ledge is the one Z datum; the lens front stops this short of the floor, so a socket, the header insulator (PROVISIONAL) or Seeed's 15.0 running long cannot hold the carrier off the ledge. The head comb lies in a relief in the plate's inner face (combRelief), under this air, so it costs the chain nothing (moving the plate out 1.4 for it put the view cones through the face's cells). Five whole 0.2 layers
  camFovDeg: 78.0,           // design figure; the real field is MEASURE_REQUIRED
  fovMarginDeg: 2.0,
  camPupilBackFromLens: 1.1, // entrance pupil behind the lens's front face
  // ---- The head comb B03 (forty-eighth cut, 2026-11-30) --------------------
  // Each head hangs on its flex above the module PCB and nothing on the
  // board locates it (the owner's photo); on the first printed shell the
  // four would not find their pockets, 26 mm inside the cavity. The comb
  // is a flat PETG plate that lies on the four module PCBs with a window
  // round each head at the gauge's fit (T02: 8.1 on the 7.9 head), so the
  // four heads are square and at pitch before the carrier goes in, set in
  // the hand in the open. It rides in lensFloorGap, ahead of the lens and
  // under the plate's inner face; the shell's funnels take the set as one.
  // Fifty-sixth cut (2026-12-03): the comb is grown onto the carrier as the
  // head bracket (bracket.mjs): the same plate and windows, with four leaves
  // over each head that press it down onto its module PCB. The owner, with
  // the comb printed: the windows hold the heads nicely, but a thin object
  // through the bore pushes a head out of position.
  // Fifty-seventh cut (2026-12-03): the owner wanted all four of the
  // carrier's screw holes, a thin part that screws down, and angled legs
  // from it up to the cameras: two thin rails and four climbing legs.
  // Fifty-eighth cut (2026-12-03), the owner: use the current bracket, just
  // add the legs onto it. The fifty-sixth cut's sheet and posts are back,
  // with posts at the top holes too and two legs angled in plan from them
  // to the outer blocks' tails. Fifty-ninth (2026-12-03), the owner: the
  // bracket is too tall, make the legs angled. The top posts become thin
  // feet and the legs climb from beside them to the sheet's height.
  // Sixtieth (2026-12-03), the owner: the other legs also need to be
  // short. The bottom posts become feet too; four feet, four climbing
  // legs, four M2 x 8, the driver through the sheet at the bottom pair.
  // Sixty-first (2026-12-04), the owner: make it easier to print; for
  // the cameras the previous comb's mounting (the fifty-fifth cut's, the
  // one he printed: ribbed windows, no leaves), updated with the
  // measurements; the large rectangle (the sheet) is not needed, the comb
  // on the legs holds it. The leaves, their recesses and the sheet are
  // gone; the plate is as tall as the 2.0 head allows; the bottom legs
  // carry two 3 mm rails over the XIAO row into the outer blocks; the
  // middle block, which stood on the sheet, is gone with it.
  // Sixty-second (2026-12-04), the owner: this bracket is missing the
  // slope the comb has, to fit nicely into the case. The fifty-fifth
  // cut's funnel bosses are back round the windows, as the lead-in into
  // the pockets, bracketSeatAir off the funnels' flanks so they never
  // hold the carrier off the ledge.
  combRelief: 1.4,           // the plate's inner face cut back this much over the comb's footprint, combReliefClr a side: 3.0 of plate stays in the lens band; the pockets, funnels and the ID sit on the relieved face
  combReliefClr: 0.75,       // round the comb in its relief, a side
  // The face jig J01 + J02 (forty-ninth cut, 2026-12-01): four pins
  // through the face's cells into the plate's bores hold the face over the
  // plate while the glue sets; a plate across the face carries them and the
  // brand; two tabs past the face's edges lift it off. See jig.mjs.
  jigFloat: 0.2,             // the bar over the track floor and the plate over the horizon's floor: the four cones in the four sinks are the Z stop, nothing else touches
  jigBarT: 3.6,              // the bar: floor + 0.2 + 3.6 = the lips' top + 0.6 = the plate's pocket floor (0.2 of float and the 0.4 pocket)
  jigBarH: 14.0,             // the bar's top this far above the lens row (7.0); its bottom edge is the plate's, so bar and plate stand on the bed together (fifty-fourth cut)
  jigBarR: 2.0,
  jigLipClr: 0.4,            // a side, past the lips' reach: the bar drops into the track between them
  jigPinD: 7.0,              // the pin: the lens barrel's own size in the 7.5 cell and the 7.5 bore, 0.25 a side; the cones register, the arms clamp
  jigPinInto: 1.4,           // the pin ends this far past the plate's bore, inside the empty pocket: through the face's floor and the bore is all the register there is to have; nothing in the cavity (fifty-fourth cut)
  jigPinFlat: 0.6,           // the flat under each pin: a horizontal cylinder in print, its underside would be laid in air; the flat is a 3.9 mm bridge
  jigTipChamfer: 0.5,
  jigArmT: 3.6,              // the spring arms, one each side, from the tabs back along the side walls (fifty-fourth cut): 16 tall (the plate's), this thick, about 51 long; 2.8 N/mm at the tooth
  jigArmClr: 0.4,            // a side, the arm off the wall's outer face; the grooves are recesses, the walls are straight between the plan corners' rounds
  jigToothD: 2.5,            // the tooth at each arm's end reaches this far inward from the arm's face: 2.1 inside the wall's line at rest, the splay to go over the wall
  jigToothAngle: 30,         // the ramp's angle from the wall, degrees: the arm's inward spring, turned by the ramp, is the clamp (at 45 it would be equal, at 30 it is 1.7 times the spring)
  jigToothAhead: 2.4,        // the ramp's root this far in front of the wall's rear end: engaged, the wall's rear corner sits on the ramp with the arm sprung 1.0 out (2.4 x tan 30 - 0.4), the apex 1.1 inside the wall and 1.9 behind its end
  petgE: 2000,               // PETG's modulus, MPa, for the arms' spring
  jigPlateT: 3.0,
  jigPlateH: 16.0,           // inside the horizon's band (sliderH + 2 x horizonPad = 19.5) past its chamfers
  jigPlateR: 3.0,
  jigTab: 10.0,              // past the face's outline each side: the fingers
  jigMarkW: 40.0,            // the ODD JOBS wordmark raised on the plate's top, this wide (9.05 tall at the mark's own proportion); the symbol's outline is a hairline at this size, the wordmark is the brand's filled shape
  jigMarkProud: 0.8,         // four layers
  jigIdCap: 2.5,             // J01 in the pin face, J03 in the rear face
  combWindow: 8.1,           // camBody + 0.2, the fit T02 proved on one head: with 0.3 ribs on two walls (combRib*), "fits perfectly" (2026-11-21)
  combRibProud: 0.3,         // the crush ribs in each window, two on the X- wall and two on the Y- wall, this far into the window: the head is pushed against the plain X+ and Y+ walls, the datum (fifty-fifth cut)
  combRibBase: 1.0,          // a rib's base along the wall; triangular, a 45 degree lead at its back end
  combRibAt: [0.28, 0.72],   // the two ribs' stations along a wall, as fractions of the window; clear of the corner reliefs
  combChamfer: 0.5,          // at each window's mouth on the plate's back: a head camHeadScatter off its place still finds its window (0.6 until the fifty-sixth cut: the head is 2.0 tall and the window wants its height)
  combMargin: 4.0,           // plate round the outer windows
  combCornerR: 2.0,
  bracketBackAir: 0.2,       // the plate's back off the module PCBs' front faces; the plate's front is bracketTopAir under the relieved face, so the ribbed window is as tall as the 2.0 head's body allows (sixty-first cut; the leaves that stood over the face until then are gone)
  bracketSeat: 0.9,          // the boss's top this deep in the pocket's 1.2 funnel (camPocketLeadIn): a 45 degree square frustum round each window, its flank along the funnel's, leads the head into its pocket (sixty-second cut; the fifty-fifth cut's combSeat). 0.3 of funnel left over the boss's top
  bracketSeatAir: 0.1,       // the boss's flank this far inside the funnel's flank, a side: the bracket is on the carrier's screws and the carrier is on the ledge; the bosses lead, they do not seat
  bracketOverXiao: 1.0,      // the rails' backs this far off the Sense boards' tops (xiaoHeaderInsulator is PROVISIONAL: the air for it)
  bracketTopAir: 0.5,        // the rails' and the blocks' fronts this short of the plate's inner face outside the relief, the plate's front has its own figure, bracketPlateAir, since the sixty-third cut
  bracketPlateAir: 0.2,      // the plate's front this short of the relieved face (sixty-third cut, 2026-12-08; bracketTopAir, 0.5, until then): the owner's sixty-second print snapped along the windows as the heads went in, so the plate is 2.0 thick, from 1.7. The bosses' flanks, bracketSeatAir (0.1) off the funnels', were already the nearer of the two in Z
  bracketPlateGrow: 0.4,     // the plate this much wider than the comb's outline, a side, into combReliefClr (0.35 of it stays): 4.4 of plate beside a window, from 4.0. The relief in the shell is drawn from the comb's outline, as printed, and does not move
  bracketEdge: 0.5,          // every outer edge of the bracket is broken this much (sixty-fourth cut, 2026-12-08, the owner: no 90 degree angles, nicer looking): a chamfer in Z, a face in print; a round in plan (bracketRound); the plate's edges bracketPlateEdge
  bracketRound: 1.0,         // the plan round of the legs, the rails and the blocks; the feet bracketFootRound
  bracketPlateEdge: 0.4,     // the plate's front and back edges, all round
  bracketFootRound: 2.5,     // a foot's plan corners (1.5 until the sixty-fourth cut)
  bracketShoulder: 2.0,      // a rail widens into its block over this length, where it stepped square
  bracketBlockClr: 0.4,      // a block off the module PCBs' edges, a side; the rails' top ends twice that off their lower edges
  bracketTailY1: 55.0,       // the blocks run past the plate to here (over nothing: JP300 to JP500 end at y 51.9, the module PCBs at 51.3): the legs' landings (fifty-eighth cut)
  bracketLegLand: 3.3,       // a leg lands on this much of its tail's end
  bracketHoles: [0, 1, 2, 3], // all four of carrierHoles: a foot at each (sixtieth cut; posts until then)
  bracketPost: 8.0,          // a foot's square
  bracketFootT: 1.5,         // a foot's thickness: the short screw's head sits proud on it (fifty-ninth cut)
  bracketLegW: 3.0,          // a leg's width at its root
  bracketLegT: 4.0,          // a leg's thickness at its root, above the foot's front
  bracketLegRootOff: 1.0,    // a leg's root this far inboard of its foot: the pan head and the driver keep their room
  bracketLegReach: 7.0,      // a bottom leg lands this far up the carrier from its foot's square, at the start of its rail (bare carrier there: J103 begins at y 10.2 but x 34.75); the rail, bracketLegW wide and in line with its outer block, runs on over the XIAO row into the block (sixty-first cut: two rails where the sheet was)
  bracketDriverD: 5.0,       // the pan head's (3.8) and the driver's room above every foot, open to the front: a PH1 shaft is 4.0
  bracketScrewEngage: 4.0,   // of thread in the 8 mm spacer, nominal; the screw's length follows from the chain (foot + carrier + this) and is rounded up to a stock length: M2 x 8, the owner finds them (2026-12-03)
  bracketScrewStock: [8, 10, 12, 14, 16, 18, 20, 22, 25, 30],
  bracketBoreD: 2.3,         // the screw's way through the foot

  // ---- The shell -----------------------------------------------------------
  wall: 6.0,                 // carries an M2 insert hole in each rear end: 1.7 of wall outside the hole (1.2 under a groove), 1.3 inside. 4.5 left 0.75 a side, and a boss on the inner face would stand in the carrier's path from the rear (gated: the carrier's sweep). The body grew 1.5 a side for the inserts (2026-11-21)
  plate: 4.4,                // the front plate: pocket depth 3.4 + platePocketAhead
  cornerR: 10.0,             // near the most the plan allows: the carrier's R3 corners sit inside the wall, and at R10 the wall on the diagonal is 2.65 mm (gated)
  frameEdgeR: 1.2,           // the rear frame's outer edge, a 45 degree chamfer toward the rear: chamfers in Z step one layer each and read as the grooves do, rounds in Z terrace (R1.5 at 0.2 stepped 0.77, 0.32, 0.25); rounds stay in plan. The pin holes 1.35 from the outline cap it
  // The body's two joints are screwed: M2 heat-set brass inserts (the
  // owner's kit, 2026-11-21: OD 3.2, lengths 3, 4 and 5) and M2 pan-head
  // screws. The face is screwed from INSIDE the cavity through the plate
  // into inserts in its back, before the stack goes in, so no head shows on
  // the front; the frame is screwed from the rear into inserts in the
  // walls' rear ends, its six heads where the brand's concept draws its
  // rear screws. The twelve filament pins they replace held, on paper, by
  // friction. The stack itself still takes no screw.
  insertOD: 3.2,             // the kit's M2 insert
  insertLen: 3.0,            // the 3 mm insert everywhere: in a 4.2 face it leaves 0.8 ahead (gated); in a wall end it ends short of the first groove
  insertHoleD: 3.0,          // PROVISIONAL: 0.2 under the insert's OD, the usual for PLA and PETG; the kit's own sheet wins. T06 (face) and T04 (wall end) prove it
  insertHoleExtra: 0.4,      // hole depth past the insert, for the melt
  insertMouthSink: 0.3,      // 45 degree countersink at the mouth: the flash the iron pushes up stays under the surface, so the joint seats flat
  insertPullN: 50,           // PROVISIONAL: one 3 mm M2 insert's pull-out in PETG at 2 mm of wall; six against the foam's 16 N
  screwD: 2.0,
  screwClearD: 2.4,          // through the plate and the frame
  screwHeadD: 3.8,           // M2 pan head, 1.3 tall
  screwHeadH: 1.3,
  screwBoreD: 4.4,           // counterbore round the head in the plate's inner face (the head sits flush, under the stack)
  faceScrewLen: 6.0,         // M2 x 6: 4.4 of plate less the counterbore, then the whole insert
  // The face's six stations, in the plate's interior where the face is full
  // 4.2 and the plate's inner face is bare: inside the ledge, clear of the
  // camera module PCBs, the signature's engraving, the window, the horizon
  // and the grip. Not a symmetric pattern, but the face goes on one way
  // anyway (the window and the shutter slot say so).
  faceScrewXY: [],           // none: the face is glued to the plate's front (thirty-ninth cut; the printed keys of the thirty-seventh failed to print twice), no screw, no insert, no key
  glueLandMin: 8000,         // mm^2 of the face's back on the plate's front, flat on flat, for the glue
  idCap: 5.0,                // cap height of the IDs on the big hidden faces (A01, the coupons)
  idCapSmall: 3.0,           // A03 on the rear, under the thumb pad
  idCapEdge: 2.2,            // A02 in the face's bottom edge wall: 2.6 mm of vertical edge between its two chamfers
  idDepth: 0.4,              // engraved into an up-facing surface in print: two layers at 0.20, four at 0.10
  idDepthWall: 0.3,          // engraved into a vertical wall in print
  idShellAt: [44.3, 38.5],   // A01 on the plate's inner face (up in print) between cells 2 and 3, above the lens row and the head comb's relief (forty-eighth cut: 35.5 ran into the relief)
  idFrameAt: [-0.1, 12.0],   // A03 on the rear face (on the bed in print), under the thumb pad on the X- border (the right hand's, screen toward you), between the strap slots and the pad
  idFaceX: 52.0,             // A02 centred here in the face's bottom edge wall (vertical in print), hidden in the 0.3 reveal
  gasketKPa: 25,             // PROVISIONAL: PORON or silicone foam at 35 % squeeze; PE takes a set in a year and the clamp with it
  stackMassG: 130,           // PROVISIONAL: P4 module, standoffs, carrier, four nodes, the cell
  rearFrameT: 2.0,           // 1.2 under the gasket groove; the thumb climbs this to the glass, so its window edge is chamfered for it
  // The P4 is held at the rear without a screw into it: its inserts carry
  // the carrier's standoffs. The frame's inner face stands off the glass
  // front and carries a foam strip in a groove round the window, on the
  // glass's margin; the frame, seated on the wall ends and held by its six
  // pins, squeezes it, so the 114 x 67 module (26 mm past its standoffs in
  // X) is clamped between foam and standoffs, and a rigid PETG frame never
  // touches glass.
  glassClear: 1.0,           // frame's inner face behind the glass front, gated against the module: 0.4 is the never-touch rule, 0.6 is slack (forty-seventh cut; 0.4 before). Three whole 0.2 layers more, so the joint keeps its layer phase
  // ---- The quickswap (thirty-fifth cut): one P4 between bodies --------------
  // The whole stack comes out as one core: the rear frame, the P4 and its
  // cell, and the carrier with its nodes, held to the P4 by its own four
  // plastic M2 screws as before. Nothing printed flexes across its layers:
  // the screen sits in a pocket in the frame, held by crush ribs; the
  // frame latches to two springs in the shell's side walls.
  qsStackPullN: 20,          // PROVISIONAL: the whole stack drawn out of the cavity: the eight wall ribs on the carrier's edge (forty-sixth cut; the camera heads touch nothing); MEASURE with a luggage scale on the frame
  // The screen pocket: a wall round the module's outline on the frame's
  // inner face, the module's edge pressed in past small crush ribs, like the
  // camera heads in theirs. The ribs only ever crush; nothing bends.
  qsPocketTop: -2.0,         // the wall's top, Z: 2.6 over the glass's front with the stack home, 1.4 with the module sitting on the uncompressed foam
  qsPocketT: 1.2,            // the wall's thickness, in the 2.5 gaps round the module
  qsPocketClr: 0.15,         // the wall's face off the module's outline, per side
  qsPocketRib: [0.8, 0.3],   // a rib's base and how far it stands from the wall: 0.15 into the module's edge, nominal
  qsPocketRibsX: [20.0, 59.0, 98.0],   // ribs along the long edges, top and bottom
  qsPocketRibsY: [26.0, 44.0],         // ribs along the short ends, clear of the stops
  qsPocketHoldN: 20,         // PROVISIONAL: what the ribs must hold, the stack drawn out of the cavity; TEST on the printed A03 with the real module
  // The latches: a bridge in each side wall's outer skin near the rear, held
  // at both ends and freed by its slot behind and a deepened groove in
  // front; it bends in X along the wall, so along its own layers in print.
  // A tooth on its inside drops into a window in a rigid lug on the frame.
  // A nail in the groove pulls the bridge out to let the frame go.
  qsBridgeY: [4.0, 32.0],    // the bridge's span: above the bottom corner's round (to 3.5) and below the horizon channel (from 32.6 since the fifty-second cut moved the lens row up; the bridges ran 38.7 to 66.7 above it before)
  qsBridgeT: 1.2,            // the bridge's thickness in X, the outer skin: 14 N to spring it out
  qsBridgeFront: 3.0,        // the groove that frees its front edge, deepened through the skin (a groove centre on the rhythm)
  qsLugY: [13.0, 23.0],      // the lug's middle, 10 wide, at the bridge's middle: the window, the tooth and the flared mouth in A01 sit on it
  qsLugWing: 6.5,            // the lug wider than that by this much at each end, on the frame alone (sixty-sixth cut, 2026-12-09): 23 wide in all, Y 6.5 to 29.5, inside the slot A01 already has (Y 4 to 32). The 10 wide lugs broke off three A03 prints out of three, across their layers. The sixty-fifth cut also made them 2.6 thick, which needed a deeper slot in A01; the owner the same day: rework the frame only
  qsLugT: 1.8,               // the lug's thickness in X: what A01's slot takes (fiftieth cut: 1.4 was three and a half lines; the owner's slicer, 2026-12-01: "way too thin for it to print properly")
  qsLugRail: 1.2,            // the window's edge in from the lug's 10 wide middle, each side, in Y; with the wings the rail beside the window is 7.7. Three lines. They carry the whole latch tension from the tip bar into the lug; the forty-ninth and every cut before left them 0.3, which no slicer prints, so the tip bar was an island and the latch held nothing
  qsToothSide: 0.3,          // the tooth off each rail, in Y: the tooth is the window less this a side
  qsLugClr: 0.1,             // the lug off the bridge's inner face
  qsLugBack: 0.2,            // the lug off the slot's inner wall: the wall backs it when the tooth pushes it in
  qsLugRoot: 1.0,            // a 45 degree fillet round the lug's root on its inner face and both ends, this tall, into the slot's flared mouth (forty-first cut: the second A03's lugs snapped at the root when the supports the slicer had put under their windows were pried off; the root section 1.4 x 10 is now 2.4 x 12)
  qsToothStop: 0.0,          // the tooth's flat front face, Z
  qsToothOut: 0.6,           // the tooth into the lug's window
  qsLatchClr: 0.1,           // the window's front edge ahead of the tooth with the frame seated: the foam pushes the frame back onto it
  // The stops: four rigid PETG fingers from the frame down the 2.5 gaps at
  // the P4's short ends to just behind the carrier's back edge. The foam
  // keeps the stack forward on the ledge; the fingers are a hard stop a
  // fraction behind it, so the stack cannot move back more than that, and
  // they never touch at assembly, so the latches carry no preload.
  qsStopY: [10.0, 18.0, 52.0, 60.0],   // two fingers at each end: Y 10 to 18 and 52 to 60, clear of the hooks (30.4 to 40.4)
  qsStopT: 1.8,              // the finger's thickness in X: 0.3 off the wall, 0.4 off the module's end
  qsStopGap: 0.3,            // the finger's tip behind the carrier's back face, nominal
  qsStopTol: 0.2,            // the stack's tolerance on it (shell to ledge, the carrier, the frame): the gap stays 0.1 to 0.5
  qsShockG: 100,             // the drop the latches are sized for, in g, the stack on the fingers
  gasket: [1.8, 2.0, 3.0, 0.8],  // inset from the window's edge (past the 1.0 chamfer), strip width, foam thickness, groove depth: 3 mm PORON (2 mm until the forty-seventh cut: the thicker strip takes the 0.6 of slack), 2 mm wide (a stock tape width), squeezed to 1.8 (40 %), 23 to 57 % over +-stackTol of stack; the strip's outer edge 0.5 inside the module's edge
  stackTol: 0.5,             // the electronics chain off nominal either way that the foam's squeeze must cover (forty-seventh cut; 0.3 before)
  frameWindowChamfer: 1.0,   // 45 degrees, widening toward the rear, so the thumb slides onto the glass's edge targets; 1.0 of frame left at the window's edge

  // ---- The face: the form lives here, printed back-face down ---------------
  // ODD JOBS in two materials: a black PETG ribbed shell, a dark blue PLA
  // face over the whole front with a chamfered edge, the one blue button,
  // quiet markings. The face covers the plate and the walls' front ends
  // (the concept's v18 front: the fascia fills the front, the dark is the
  // sides and the deck).
  faceBase: 5.2,             // the face plate: its own floor 1.0 under the track, the lips 3.2 (a 3.0 cover and 0.2 of play), the horizon 1.0; 4.2 carried a 2.0 cover that the owner called cheap and that yawed and stuck (2026-11-22)
  faceFloor: 1.0,            // the track floor, the face's own (dark blue PLA): the open stow zone is a tray in the face's colour, and no two-material part is needed for it
  faceEdgeR: 1.2,            // its front edge, a 45 degree chamfer, the frame's own size (2.0 on a 3.2 plate ran over the pin holes' outer edges). A quarter round at 0.2 mm layers terraces; the chamfer steps one layer each, one texture with the grooves. Rounds in plan (R10), chamfers in Z
  faceInset: 0.3,            // the face steps in from the shell's outline: a black reveal line round the blue face; at 0.8 it was a shelf
  // The horizon: a full-width groove across the face at the bar's height,
  // its ends open through the edge round. The bar sits in it; the face is
  // built around the line. The jury's one move.
  horizonPad: 1.5,           // of groove floor above and below the closed bar, so the line shows round it
  // The grip: the horizon's right end, cut deeper, so the middle finger
  // pulls against its left wall. No ribs: ribs are the shell's texture.
  // The grip (thirty-eighth cut): on the X- side wall, the right hand's end
  // with the screen toward you, where the middle finger wraps; the body's own
  // V-grooves cut deeper over the wall's front half. The front grip at the X+
  // end, the left hand's, is gone.
  sideGripY: [4.5, 66.3],    // the wall's flat between the corners' rounds
  sideGripZ: SOLDERED ? [12.6, 24.6] : [15.0, 36.6],   // the groove centres it deepens: the front half (the soldered body is 11 shallower), clear of the latch's bridge (to Z 3.0) and the face's joint (at 39.9)
  sideGripD: 0.9,            // against the body's 0.5: 2.25 wide at the face on the 2.4 pitch, a 0.15 land between
  // Layer texture: V-grooves around the whole body, parallel to the layers in
  // print, the deck included (it is a wall in print too), clear of the
  // shutter collar and the engraving. The body is one thing.
  grooveP: 2.4,
  grooveD: 0.5,              // 0.25 was three layers deep, at PETG's own ripple; these read as ribs
  grooveZ: [-6.6, 37.0],     // the waist on a whole 0.2 layer in print (Z -6.5 fell mid-layer and the V bottomed on a flat); -6.6 - 3 x 2.4 = -13.8 puts the frame joint on the rhythm; the first groove's bottom at -7.2 clears the frame pins' floors at -8.0 by 0.8 of wall
  deckRing: 1.5,             // the deck is grooved whole, one idea carried through; one smooth ring this wide round the shutter collar. The plateau carried a name that is gone, and bare 0.2 layer lines beside deliberate ribs lose the comparison
  // The rear frame's rear face is the bed since the quickswap. Fortieth cut:
  // it is PLAIN. The thumb grooves and the symbol cut into it broke the first
  // layer into strips and islands, and the frame, a thin ring 128 x 80, lifted
  // and was dragged on the first A03 print (the owner, 2026-11-29: "remove the
  // hand grips and the logo on the part"). Their parameters stay for the day
  // the frame prints the other way up; `rearFacePlain` switches them off.
  rearFacePlain: true,
  thumbPadX: [-2.6, 8.9],    // the X- border past the window's chamfer, under the right thumb with the screen toward you, with the button above it (thirty-sixth cut: swapped with the symbol)
  thumbPadY: [18.0, 52.0],
  thumbGroove: [1.0, 0.6],   // width, depth: 0.8 wide was two line widths with ragged ends, 0.5 deep was two and a half layers
  thumbPadProud: 0,          // flush since the quickswap: the frame prints rear face down, so the pad was the body's grooves cut into the rear face (off: rearFacePlain)
  symbolRearH: 8.0,
  symbolRearAt: [110.1, 31.0],   // the ODD JOBS symbol on the X+ border, the left hand's
  symbolRearD: 1.0,
  symbolRearBevel: 0.3,      // a 0.4 mm step outside the outline, so the cut reads as shadow
  // The horizon carried round the body: the same groove continues across
  // both side walls from the face's edge to the rear frame (a vertical
  // channel in print, no overhang). The face and the shell share one line.
  horizonWallD: 1.8,         // the LEFT wall only: carried round the right wall the band erased the ribs under the two fingers that hold the camera; the line ends where the hand begins. 1.8 so the channel exposes 1.5 mm of the face's back edge at its front end and 1.8 of the frame's inner face at its rear end: the pry points, a nail lifts either part there (pins and no lever was a knife on the blue)
  horizonChamfer: [0.8, 0.4], // 45 degrees on the groove's upper and lower lips: a flat-floored slot had no highlight and the jury's one move was invisible from the front
  // The cover's window: its X extent is bandX inset by bandChamfer + bandRim
  // (names kept from the sixth cut's lens band), its Y extent DERIVED from
  // the cover's travel.
  bandX: [3.2, 97.2],
  bandChamfer: 1.5,          // with bandRim: the window's inset from bandX (the sixth cut's band is gone; the window kept its place)
  bandRim: 2.0,              // flat rim between the chamfer and the panel
  bandBottomInset: 19.6,      // panel bottom = outline + chamfer 1.2 + this = the sixth cut's 6.9, so the track, the travel and the detents stay where the bench tuned them (re-based when the chamfer changes: at 4.9 the mid-travel probe touched a bump again)
  // Fifty-second cut: 13.9 more, the lens row's own move up, so the window and
  // its travel (19.5) shift up with the row instead of the slide growing to
  // 33 (the owner: "don't make the slide that long, shift the mechanism up").
  panelDepth: 3.2,           // the lips' top above the face's floor: the cover 3.0 and 0.2 of play under the lip (16 whole 0.2 layers); 0.4 of play let the 2.0 cover pitch and dig in
  windowChamfer: [0.8, 0.4], // 45 degrees on the window's front edges: the bottom rim 0.8 like the horizon's upper lip, the side rims 0.4 like its lower, so the open stow zone is the second line of a cut tray and the bar sits between two lit edges
  cellSink: 0.8,             // 45 degrees at each cell's mouth in the track floor: a rim, so the four read as eyes and not as a microphone array; prints face-up         // plain cones: the stepped rings read as damage at this size
  // The cover: the field body's bench-tuned track, restated. Drops to open.
  sliderH: 16.5,             // blankets the 7.5 mm cells by 4.5 a side; the lens row sits low, so every mm of cover is a mm of travel (the travel is DERIVED: the window's top rim to its bottom rim, less the cover)
  sliderT: 3.0,              // 2.0 "feels cheap due to the thinness" (the owner, 2026-11-22), and with the 0.4 back chamfer and the 1.5 right bevel it had a 0.1 mm flank on the right: nothing for a detent to hold. At 3.0 the flanks are 1.6 and 1.1 (gated)
  sliderClr: 0.3,            // per side, in X: the walls no longer guide the cover, the rail does (0.1 did, and a bar five times wider than its 10.5 flank is long jams on its walls whenever the thumb lands off centre: three prints, 2026-11-22)
  // The guide: a rail on the tray's floor at the cover's centre, the
  // window's full height, in a groove in the cover's back. The cover is
  // guided over its whole 16.5 on smooth vertical faces, under the thumb,
  // so an off-centre push cannot yaw it; the lips only keep it in. Between
  // cells 2 and 3, the one visible piece of mechanism on the front.
  sliderRail: [1.6, 1.0],    // width x height off the floor
  sliderGroove: [1.8, 1.2],  // in the cover's back, open at both ends: 0.1 a side on the rail, 0.2 over it
  // The rail sits at the middle of the four cells (DERIVED in face.mjs, FACE.railX:
  // 0.005 left of the window's centre). It stood 1.5 right of it as the
  // orientation key, and read as off-centre on the front (the owner,
  // 2026-11-24). No key: the thumb lip and the wordmark show which way up.
  sliderBevel: [0.9, 0.9],   // 45-degree edge bevels, left and right, and the lips that trap them, alike (1.0 and 1.5 left a 1.1 flank on the right). 0.9: two lines of the nozzle, the lips' undersides 0.1 higher so the channels' ceilings can rise with the taller teeth (gated); the flank 2.1, the hold under the lips 0.9 against a 0.47 lift (gated)
  sliderLipOver: 0.2,        // each lip is this much deeper than its bevel is wide, so its underside is steeper than 45 degrees in print
  sliderCornerR: 3.0,        // the bar is the thing the eye reads; square corners inside a pill band were the last box on the front
  // The stops and the detents (twenty-ninth cut, 2026-11-24; the owner after
  // a day with the railed T07: the PLA wears, the slide gets "looser and
  // looser", rattles, "at the top it never fully closes" even before the
  // wear, and shaken hard at the bottom "the cover flies off").
  // - The stops are the window's rims, really: closed, the cover's top edge
  //   lies on the top rim; stowed, its bottom edge lies on the bottom rim.
  //   (Both rims stood 0.5 off the cover, so only the detent placed it, and
  //   a detent centred in a notch has no force at its centre: the cover hung
  //   anywhere in its play, and gravity hung it low.)
  // - The springs are PETG and in the cover: an arm at each end of the bar,
  //   cut free by a slit from the bottom edge, flexing in the print plane.
  //   PLA under a standing load creeps and wears; the leaves in the face
  //   were PLA, and their bumps rubbed the cover's flanks over 16 of 19 mm
  //   of every stroke.
  // - The face carries fixed teeth in a channel in each side wall. A bump on
  //   each arm rides free in the channel, clicks over one tooth at each end
  //   of the travel and comes to rest on the tooth's far ramp, still pressed
  //   sliderRestPress: the ramp pushes the cover INTO its rim. Wear eats the
  //   press, not the position, and the bump touches a tooth for about 2 mm
  //   of each stroke.
  // - The lips run the window's whole height on both sides; they broke for
  //   the leaves before, and stowed the cover was held by 3.9 mm of lip a
  //   side. One short gap a side, where the stowed cover's bump sits, lets
  //   the bump past the lip when the cover is pressed in from the front;
  //   the bevels snap under the rest of the lip as they did before.
  sliderArmT: 1.3,          // the arm's width in X, from the cover's edge in: about 2.8 N/mm at the bump in PETG (E 2.0 GPa). SET ON THE BENCH: of B01 (1.45), T08 (1.3) and T09 (1.6) on the sixth T07, "T08 is the one we go with" (2026-11-28). 1.3 is also the thinnest a 0.4 nozzle lays as three lines, so no softer coupon exists
  sliderArmSlit: 1.2,        // the slit inside the arm: room for the 0.7 press with margin, and the 0.7 fold under a lip when the cover is pressed in; 0.6 prints as a gap, the fold needs more
  sliderArmRoot: 14.3,       // the keyhole's top above the cover's bottom edge: the arm runs from the bottom edge to the keyhole's tangent, 13.5 up; the top 2.2 is rigid
  sliderBumpY: 4.0,          // the bump's centre above the cover's bottom edge, on the straight flank above the R3 corner
  sliderBumpR: 1.5,          // the bump's upper side in plan, and its envelope: the side that climbs into the closed stop and out of the stowed one, gentle; 1.5 against the 0.9 tight side keeps opening 1.3 times closing (gated)
  sliderBumpRLo: 0.9,        // its lower side: the side that climbs out of the closed stop, tight. With one round bump a steeper ramp only moved the force's peak to a lower press, and opening and closing came out alike (the tooth-shape model, 2026-11-24). 0.9 with the 0.7 reach (the side must reach within 0.2 of the tip) and for the standing contact on the PLA
  sliderBumpOut: 1.0,        // past the cover's edge line: 0.7 past the wall's face, the press at a tooth's crest. 0.5 left the rest press (0.2) inside the print's error, and the fifth T07's cover hung loose in its play (2026-11-27)
  sliderBumpTop: 1.4,        // above the cover's back, seven 0.2 layers; its top 0.5 chamfered 45 degrees in, its foot only the 0.4 bed chamfer (the 0.95 foot chamfer that kept it inside the wall above a raised channel floor left a 0.05 sliver on the first layer, where P3's arms curled, 2026-11-27); 1.4 under the 2.0 ceiling with the 0.7 reach
  sliderChannelD: 1.1,       // into the side wall past its face: 0.4 clear of the bump's tip, room for lint and grit to sit out of the bump's way (0.75 left 0.25)
  sliderChannelFloor: -0.2,  // the channel's floor one 0.2 layer BELOW the tray's (the tray floor is 1.0; 0.8 stays): the bump runs full out from its bed chamfer up and needs no foot chamfer; on the tray's own plane the cuts left non-manifold edges
  sliderChannelTop: 2.0,     // above the tray's floor at the wall's face, ten 0.2 layers, where the lip's underside starts; the ceiling falls 45 degrees into the wall (prints without support); 2.0 with the 0.9 bevels, so the 0.7 tooth's 1.4 bump still runs 0.3 under the ceiling at its tip
  sliderToothDeg: 35,        // the teeth's ramps off the travel, but for the closed stop's far ramp: about 2.7 N a side over a crest with friction 0.3
  sliderToothLand: 1.0,      // the crest: the wall's own face
  sliderRestPress: 0.35,     // the arm's deflection at rest at the stowed stop, on the bump's 1.5 side: well over the print's error, so a printed pair still presses (0.2 printed to nothing on the fifth T07); 0.4 put the contact 0.04 from the ramp's foot
  // The closed stop holds harder than the stowed one: a pocket's lining
  // drags the thumb lip toward open as the camera comes out. The upper
  // tooth's far ramp, the one the closed cover rests on and climbs to
  // leave, is steeper; the ramp it climbs to close stays at sliderToothDeg.
  sliderClosedLeaveDeg: 40,  // about 20 % more to open than to close (tan 57 / tan 52)
  sliderClosedRestPress: 0.25, // on the 40 degree ramp, the contact still on the ramp with the 0.7 tooth (gated); 0.4 put the standing contact on the PLA past half its yield (the tight side carries it on a short line); the stowed stop keeps 0.4
  sliderArmKeyR: 0.8,        // the slit ends in a keyhole tangent to the arm's inner edge: a 0.8 round at the arm's root, not the slit's 0.5, against fatigue at the one place every click bends
  coverLipChamfer: 0.8,      // 45 degrees off the thumb lip's top edge: a pocket's lining rides over it instead of hooking it; 0.7 of square face stays above the face for the thumb
  lipLeadIn: 0.6,            // 45 degree lead-in under each lip's end at the loading gap, so a cover riding its 0.2 of play slides under it and does not catch
  sliderGrooveMouth: 0.3,    // 45 degree chamfer on the rail groove's two edges at the bed: an elephant foot there closed the 0.1 a side
  nozzleLine: 0.45,          // the extrusion width of the 0.4 mm nozzle every part is printed with: the printability gate measures the slide's small features in lines of it
  // Loading. Above sliderLoadStiff from its bottom edge an arm cannot fold
  // 0.7 under a lip (2.5 % strain), and above the slit nothing folds. The
  // cover goes in at one place on its travel, the loading position, with
  // that part over a gap in the lips: its stiff part just above where the
  // stowed cover's top edge lies, so at both stops the stiff part of the
  // cover is under a lip (the gap is above the stowed cover, and under the
  // closed cover's flexible lower part). The bump's own way in is in the
  // same gap.
  sliderLoadStiff: 6.0,
  // Two more covers to print beside B01, one softer and one stiffer in the
  // arms, so one print settles the click (the stiffness of printed PETG is
  // the number least known): T08 and T09, the ID engraved on the top.
  sliderArmSoft: 1.3,        // T08: the same as B01 since the owner chose it (2026-11-28); the nozzle allows nothing thinner, so the plate's lower bracket is closed
  sliderArmFirm: 1.45,       // T09: the arm B01 had before the choice, kept on the plate as the firmer reference
  coverLip: [20.0, 2.5],     // width x thickness: a thumb needs 16; at 30 the open slot under the eyes read as a mouth. 1.5 thick snapped under the shove a stuck cover needed (2026-11-22): at 0.08 layers the lip's layers are its weak axis
  coverLipLeft: 33.4,        // the lip centred on the bar (86.8 - 20) / 2: the thumb pushes on the cover's axis, so it cannot yaw it (at 45 the push was 11.6 off-axis and the 2.0 cover went sideways and stuck); the wordmark ends at 33
  coverLipRoot: 0.8,         // 45 degree root on the lip's three free sides: the lip takes a face-down drop and the thumb's shove (0.4 was part of the snap)
  // The cover's breakaway ears (fifty-first cut, 2026-12-01). The owner's
  // B01 lifted an arm on two prints with the 4 mm brim and a bed spray: the
  // arm's tip is the bar's bottom corner, a 1.3 mm strip of first layer
  // ending in the R3 round, and PETG pulls a corner up as it cools faster
  // than a brim can hold it. Two ears, one at each bottom corner, printed
  // with the part and cut off after: a disc joined to the part's FIRST
  // LAYER by a neck on the corner's diagonal. The neck meets the part inside
  // the bed chamfer's shadow (the first layer's outline is bedChamfer inside
  // the nominal one), so what a flush cut at the corner leaves lies under
  // the chamfer's slope: inside the outline, in the plane of the back,
  // touching neither the rim nor the floor (gated). The face does not
  // change; a printed face takes this cover.
  coverEarD: 9.0,            // the disc: 64 mm^2 of first layer a corner, held by the bed and the brim round it
  coverEarT: 0.4,            // the disc: two whole layers, so the brim and the bed hold it flat
  coverEarNeckT: 0.2,        // the neck: ONE layer (the owner, 2026-12-01: "make it more easily breakaway"). 0.24 mm^2 of PETG at the waist holds a curling corner (a few newtons on paper) and twists off by hand
  coverEarNeckW: 2.0,        // the neck across the corner's diagonal, at its ends
  coverEarNeckWaist: 1.2,    // the neck's width ON the nominal corner line: the snap happens there, and three lines of the nozzle is the least that prints as a strip
  coverEarNeckL: 1.0,        // the neck past the nominal corner before the disc: a fingernail's room
  coverLipAboveFace: 1.5,    // visible as a slide from across the room, as the XA's and the Minox's sills are; 0.5 was invisible, and a glove or a dry thumb could not lift the cover closed on 1.0    // the lip stands this far proud of the face, closed and stowed, so the thumb pad can push it down and lift it back; its height off the cover is derived
  // The brand on the bar: "odd jobs" engraved in the cover's top, as the
  // concept's nameplate, reading as shadow.
  markW: 29.4,               // the trace is 30 x 6.8 at 30; strokes about 1.27 mm at 29.4
  markLeft: 3.6,             // from the bar's left end: the brand left-aligns its plate; 3.6 so the firmest test cover's slit (1.6 + 1.2) leaves 0.8 of wall to the first letter, and the centred lip still clears the last letter by 0.4
  // The model mark on the FRONT (forty-second to forty-fourth cuts): "kino
  // D4" alone in the upper field above the horizon, the bar's wordmark's
  // height, starting on the bar's own alignment line (markLeft in from
  // the window's left rim), centred between the horizon's lip and the top
  // edge's round. The brand is on the bar and nowhere else on the face
  // (the owner, 2026-11-30: "remove the odd jobs logo leave the kino
  // logo"). face.mjs computes it from markW.
  frontMarkD: 0.4,           // two layers, in the top face: it reads as shadow like the bar's wordmark
  markDepth: 0.4,            // the wordmark engraved in the bar's top: one material per part (PLA on PETG does not bond, so no raised mark in the face's colour); it reads as shadow, as the symbol on the back does
  bedChamfer: 0.4,           // two whole layers at 0.2 (0.3 sliced as one step and a sliver); 45 degrees on every bed-side edge that meets a fit or shows: the cover's and keeper's backs, the face's back outer edge, the shell's front outer edge
  markMinStroke: 0.8,
  // ---- The shutter: a pod under the deck at its front edge, the guide a
  // slot open toward the face, the chamber open through the plate; the
  // switch goes in first into a pocket in the floor, the plunger slides in
  // over it, and the face is the door. One printed part, no fastener. See
  // shutter.mjs for the chain and why the switch is first. The first printed
  // pod (2026-11-21) missed the switch by 0.5 mm, had a loose retainer and
  // no lead route; a pinned floor plate after it could not be assembled at
  // all (the flange had no way in); the first front-entry chamber gave the
  // plunger and the switch 0.2 mm each and neither went in. Every number
  // here is read off the bench's switch.
  shutterX: 105.5,           // the shutter's axis in its own frame, the deck frame it was drawn in on the top wall
  // placed on the top deck at the X- end (shutter.mjs, PLACE): the axis lands at X 12.9
  shutterFlangeToFace: 0.3,  // the flange's front edge to the face's back: the axis Z follows from it. The face is a cover; nothing of the button touches it (the cap sat 0.4 off it, the face its slot's front wall, and the round flange ran 1.4 into it)
  shutterPodLeft: 11.5,      // the pod's left face this far left of the axis (X 94: 1.9 clear of CAM 4's XIAO at 92.1, 2.2 of pod beside the chamber); the pod runs into the right wall
  shutterPodBehind: SOLDERED ? 2.1 : 2.2,     // pod behind the chamber's closed rear end; the passage comes through it and the channels run out through its rear face (fifty-third cut): its bottom follows the stack (Z 19.3 socketed, 6.4 above the carrier's front face in both builds)
  shutterSwitchBody: [6.0, 6.0, 4.3],   // X, Z and the whole height, base to actuator top at rest (3.5 body + 0.8 actuator); MEASURE the bench's switch
  shutterSwitchTravel: 0.25, // the actuator's stroke to the click
  shutterSwitchFree: 0.3,    // between the actuator and the flange at rest (the plunger hangs on the step): the first 0.3 of press is free, then the click. A printed chamber 0.2 short still leaves the actuator untouched
  shutterPlungerRide: 0.2,   // the cap's top under the step while the plunger rides in on the floor, before it lifts into the bore: the chamber is the switch's height plus the flange and the free travel, and the plunger must fit it
  shutterLegX: 3.25,         // the legs' X off the axis, each side (6.5 pitch)
  shutterLegZ: 2.25,         // the legs' Z off the axis, each side (4.5 pitch)
  shutterLegClr: 0.4,        // the channels' front walls this far ahead of the front legs' centre line: the leg is 0.7 along the channel, so the front legs stop with the switch 0.05 ahead of the axis
  shutterLegT: 0.3,          // a leg's thickness in X (a 0.3 x 0.7 strip, shutterLegLen long below the base)
  shutterLegLen: 3.5,        // a leg below the base: the floor is 2.0, so 1.5 of leg and all of a lead hang into the cavity
  shutterLeadJoint: 1.5,     // a lead soldered along a leg under heat shrink, round; swept along the lead channel the whole way in (fifty-third cut)
  shutterPassageW: 8.8,      // the switch's passage through the chamber's rear wall and the front cavity's ceiling: the 6.0 body and 1.4 a side, so the passage lands the legs inside the 3.6 channels (1.55 off their line at worst, against 1.8); wide enough for lead joints up to 2.3 across on legs 6.5 apart, which in the soldered build ride level with that ceiling (fifty-third cut; 8.2 passed a 1.7 joint and no more)
  shutterPassageHead: 0.3,   // over the switch's top in the passage, the same hair the flange leaves it
  shutterFloorLead: 0.6,     // the floor's rear edge chamfered this much, 45 degrees, over the passage's width
  shutterPassageSlack: 3.0,  // the passage is the switch's depth and this long: it is lifted into it blind, so 1.5 fore and aft (1.0 left 0.7, a guess at the first try)
  shutterLeadWallAhead: 0.6, // the lead channel's front wall this far ahead of the rib channel's: a 1.5 joint on the front leg stands 0.4 ahead of the leg's face, and the bare leg in the ribs must be what sets the switch under the cap, with 0.2 to spare
  shutterRibLen: 1.2,        // the crush ribs' grip along the channel. Since the switch comes from the rear, a tug on its leads pulls the gripped leg OUT of the ribs (it used to pull into the channel's end wall): 1.2 is half again the hold of 0.8; a dab of hot glue in the passage behind the switch is the belt and braces
  shutterLegSlot: [3.6, 5.5],   // a leg channel's width in X (the second figure is unused: the channels run out through the pod's rear). 3.6 since the fifty-third cut: a leg with a lead soldered along it is a 1.2 to 1.5 mm joint under heat shrink, and the 2.0 channel took only a bare 0.3 leg, so the wired switch could not lie flat on the floor and never went in square (the owner, 2026-12-01). The switch's base keeps 2.9 of floor between the channels
  shutterLegFunnel: 0.8,     // each channel's mouth at the pod's rear face flares this much a side over the same length (45 degrees): a bent leg is led in; a straight one lands inside the 3.6 channel from the passage's 1.1 of slop without it. 1.2 left 0.5 of floor between the two mouths, a fin no slicer keeps (and a second piece in the soldered build's T12)
  shutterRibSide: 1,         // which channel carries the crush ribs at its front end: +1 is the +X channel in the deck frame, the one nearer the wall the pod joins. A leg with a lead on it cannot be gripped by the ribs, so the leads go on the legs of the OTHER channel (one front, one rear: the two poles; the legs 6.5 apart on one edge are the same pole), and the rib channel's legs stay bare
  shutterLegCrush: 0.1,      // the channel narrows at its front end to the leg's thickness less this: the front leg is pressed into PETG crush ribs as the switch comes in from the rear, the switch's only hold fore and aft (a pocket needs lift room, and the flange now leaves 0.3)
  shutterGuideLen: SOLDERED ? 1.7 : 2.3,   // soldered: 0.6 of guide traded for cap height (guide + proud is 4.4, set by the 4.3 switch); 1.3 guided on a 9.0 cap, the same 0.14 as 1.9 on 14.0      // the slot's depth, deck to the step the flange rests under; the cap's guided length
  shutterGuideRound: 1.0,    // the slot's round end is round for its last mm at the deck; below it the ceiling is flat
  shutterGuideCeil: 0.4,     // the flat ceiling above the round end's top: the print's bridge clears the cap
  shutterActuatorGuideD: SOLDERED ? 9.6 : 14.6,  // the slot's width and its round end
  shutterActuatorFlangeD: SOLDERED ? 12.0 : 17.6, // the flange: 1.5 over the step each side and at the rear (gated)
  shutterFlangeH: 1.6,
  shutterSwitchForce: SOLDERED ? 1.6 : 2.6,   // the click force: the dev build's switch PROVISIONAL at the top of the usual 1.6 to 2.6 N (MEASURE it); the soldered build specifies the 160 gf (1.6 N) version of the same 6 x 6 x 4.3 switch, since its 9.0 cap sinks deeper into the fingertip and no geometry inside its limits passes at 2.6
  fingerE: 0.1,              // a fingertip pad's effective modulus, MPa: the soft-contact model of the press (a flat round punch into an elastic half-space)
  shutterFlangeBoreClear: 0.5,  // per side in the chamber: the flange only rides in, it is guided by the cap in the slot; the flange's bed edge is chamfered too
  shutterGuideRib: [0.2, 0.8],  // six ribs, proud x wide, round the closed bore (each side, and 60 degrees each side of its front and rear): the cap runs on six lines 0.1 off, not in a 0.6 mm gap
  shutterPressCapD: SOLDERED ? 9.0 : 14.0,   // soldered: the pod must end 1.0 in front of the carrier, so the flange is 12.0 at most; the lip 1.2 (gated) and the cap's 0.3 a side give 9.6 and 9.0
  shutterProud: SOLDERED ? 2.7 : 2.1,         // the cap's rim above the top face. The plunger slides in under the deck before it lifts into the closed bore, so flange + guide + proud + ride (6.2) can be no taller than the chamber the 4.3 switch sets: guide 2.3 + proud 2.1 (the owner kept the switch). The fingertip gate leaves 0.5; a 6x6x7 switch would leave room for more
  shutterCapEdge: 0.5,       // 45 degrees round the cap's top edge: six even rings at 0.08
  shutterCapDish: SOLDERED ? [6.0, 0.3] : [11.0, 0.4],  // a spherical dish in the cap's top, diameter x depth (the owner: "a slight indent to give it a tactile feel"): the finger finds the centre; a 1.0 flat rim stays between it and the chamfer; five layers at 0.08, up in print
  shutterCollarD: SOLDERED ? 16.0 : 20.0,
  shutterCollarDepth: 0.4,   // a two-layer shadow line round the cap, clipped by the deck's front edge; the cap's guided length is the guide less this
  shutterFloor: 2.0,         // of pod under the switch's pocket: the press lands here; the leg channels cut through it
  // ---- The microSD card: the P4's TF slot, where the firmware keeps the
  // photographs (storage.c, SD slot 0), and the door in the top wall over it.
  // The slot from Guition's structure drawing (JC4880P443C_I_W_Y, the vector
  // rear view, drawn as seen through the board), scaled by the four inserts'
  // measured 61.9 x 54.8 pitch (the drawing agrees to 0.15 %) and mirrored as
  // the dev carrier found; the mapping puts the three ports within 0.1 of
  // placement.py and SW3 15.5 right of the top-right insert, as ECN-0004's
  // bench note has it. The vendor's photograph of the back shows the push-push
  // socket on that edge. OFFICIAL_CAD: measure the board to make it MEASURED.
  tfSlotX: [64.43, 76.37],   // body X, the slot's mouth along the P4's top edge
  tfSlotMouthY: 67.89,       // body Y, the mouth 0.91 inside the module's top edge
  tfCardZ: [0.4, 1.4],       // PROVISIONAL: the card's plane in front of the P4's back face (a 1.8 socket on the component side); not in the drawing
  tfCardProud: 1.0,          // PROVISIONAL: the seated card past the mouth
  tfCardEject: 3.5,          // PROVISIONAL: a push-push socket's eject travel
  // ---- Strap: cord channels at both lower corners, inside the outline. Two
  // slots through the rear frame's border over a channel in the bottom
  // wall's end: the cord goes in one slot, along the channel, out the other,
  // and the frame between the slots is the bar it pulls on. No ears.
  strapSlot: [3.0, 2.8],     // X x Y of each slot through the frame, inside the frame's edge chamfer and 0.7 off the cavity; a 2.5 mm cord passes with 0.3 (2.4 was under the cord on paper), 2.2 was a key fob
  strapTop: true,            // a second pair at the top corners: on a neck cord the camera hangs upright, button up, lenses still; the bottom pair is the wrist loop
  strapSlotXs: [2.0, 8.0],   // the two slots' X, from the body's left edge; mirrored at the right
  strapChannelD: 3.0,        // the tunnel's depth into the wall end; its width is the slot's
  strapTunnelSkin: 1.2,      // of wall end over the tunnel: the bar the cord loops. 0.6 was three layers, two of them a bridge at the top of the print, so the frame's pins would carry the drop; six layers now, to be proved at 100 N on the strap coupon
});

// ---- Part IDs, engraved in a real font on a face that is up or vertical in
// print, never the bed (the owner, after the first coupons: the bed-face
// pixel codes spoiled the first layer and could not be read). A = enclosure,
// B = moving and interaction parts, C = consumables (not printed), T = test
// coupons, P = coupon plates. The same ID is in the file name, the register
// in the README and on the bin. B01 to B03 carry no mark: each is the
// only part of its shape and colour, and neither has a hidden face that is
// not the bed.
export const IDS = Object.freeze({
  shell: "A01", face: "A02", frame: "A03", cover: "B01", plunger: "B02", bracket: "B03",
  jigBar: "J01",
  inserts: "C01", foam: "C02", screws: "C03", shrinkBar: "T01",
});

// ---- The stack chain, derived once ------------------------------------------
export const Z = (() => {
  const carrierBack = P.p4InsertH + P.spacer;
  const carrierFront = carrierBack + P.carrierT;
  const socketTop = carrierFront + P.socketH;
  const xiaoBack = socketTop + P.xiaoHeaderInsulator;
  const senseTop = xiaoBack + P.xiaoBoardT;
  const lensFront = xiaoBack + P.camStackH;
  const camPocketDepth = P.plate - P.platePocketAhead;
  const modulePcbFront = lensFront - camPocketDepth;   // the module's PCB front face, nominal
  const pocketFloor = lensFront + P.lensFloorGap;      // the lens front stops lensFloorGap short of it: the ledge is the one Z datum
  const plateInner = pocketFloor - camPocketDepth;      // the module's PCB face is lensFloorGap behind it, nominal
  const lensFaceZ = plateInner + P.combRelief;          // the plate's inner face in the lens band, relieved for the head comb (forty-eighth cut); the pockets and funnels start here
  const plateFront = plateInner + P.plate;
  const glassFront = -P.p4T;
  const glass = glassFront - P.glassClear;   // the shell's rear face and the frame's inner face
  const frameRear = glass - P.rearFrameT;
  const pupil = lensFront - P.camPupilBackFromLens;
  const bayFloor = P.p4CanH;
  const bayCeiling = carrierBack - P.carrierBackPartsH;
  return Object.freeze({
    carrierBack, carrierFront, socketTop, xiaoBack, senseTop, lensFront, modulePcbFront, pocketFloor,
    camPocketDepth, plateInner, lensFaceZ, plateFront, glassFront, glass, frameRear, pupil,
    bayFloor, bayCeiling, depth: plateFront - frameRear,
  });
})();

// Plan figures derived once.
export const XY = (() => {
  const c = P.carrierClear;
  const cavity = [-c, -c, P.carrierW + c, P.carrierH + c];
  const o = c + P.wall;
  const outer = [-o, -o, P.carrierW + o, P.carrierH + o];
  const lensY = P.socketCentreY + P.lensOffsetY;
  const p4 = [P.p4Inset, P.p4Inset, P.carrierW - P.p4Inset, P.carrierH - P.p4Inset];
  const p4Centre = [P.carrierW / 2, P.carrierH / 2];
  const wallMidY = [outer[1] + P.wall / 2, outer[3] - P.wall / 2];
  return Object.freeze({ cavity, outer, lensY, p4, p4Centre, wallMidY,
    bodyW: outer[2] - outer[0], bodyH: outer[3] - outer[1] });
})();

// Every parameter must be a real number before any geometry reads one; a NaN
// cuts nothing and probes nothing, and the gate that reads it passes vacuously.
{
  const finite = (v) => typeof v === "number" && Number.isFinite(v);
  const ok = (v) => finite(v) || typeof v === "boolean"
    || (Array.isArray(v) && v.every((e) => finite(e) || (Array.isArray(e) && e.every(finite))));
  const bad = Object.entries(P).filter(([, v]) => !ok(v)).map(([k, v]) => `${k} = ${JSON.stringify(v)}`);
  if (bad.length) throw new Error(`Parameters are not all real numbers: ${bad.join("; ")}`);
  for (const [k, v] of Object.entries(Z)) if (!finite(v)) throw new Error(`Z.${k} is ${v}`);
}
