// The face jig J01 (forty-ninth cut, 2026-12-01; one piece since the
// fifty-fourth, 2026-12-03). The owner: "a branded nice looking tool that
// will at the same time go into all four camera holes that will align the
// face and the body for the glue, something reusable and nice looking", then
// "it needs to go way further in, it needs to lock the two together so it's
// a perfect glue job", then "rethink and simplify the print".
//
// A02 is glued flat on A01's plate and nothing but the glue line registers
// it: the face's four cells have to sit over the plate's four lens bores, and
// a hand cannot hold a 131 mm plate flat to a quarter millimetre while the CA
// grabs. The jig does both: it registers and it clamps.
//
// One part. The bar lies in the cover's track (the cover is not in yet) with
// four short pins toward the camera: each carries a 45 degree cone that seats
// in the cell's sink on the sink's own line (the four cones centre the jig on
// the four cells), then runs through the face's 1.0 floor and the plate's
// bore and ends 1.4 inside the empty pocket: two millimetres of bore is all
// the register there is to have. The handle plate lies across the face above
// the lips with the ODD JOBS wordmark raised on its top and two tabs past the
// face's edges. From each tab a spring arm runs back along the body's side
// wall, 0.4 off it, to a tooth that hooks behind the wall's rear end (the
// frame is off): the tooth's 30 degree ramp meets the wall's rear corner with
// the arm sprung 1.0 out, and the arm's spring, turned by the ramp, pulls the
// body back against the handle while the cones press the face onto the
// plate: the clamp, about 5 N an arm. The arms splay 2.1 to go over the
// walls and to come off; nothing goes into the cavity.
//
// Why one piece now. Three parts were three prints and a glue joint, and the
// lock bar went in from the cavity through keyholes onto necks and heads.
// This part stands on its long edge in print: the pin face, the handle's
// mark and the arms' teeth are all vertical, so nothing that must be seen or
// must be flat lies on the bed; the pins are horizontal cylinders with a flat
// under them, the cones 45 degrees; the bar's bottom edge is the plate's, so
// bar, plate and arms all stand on the bed.
import fs from "node:fs";
import { CrossSection, box, rbox, cylZ, coneZ, prismY, fuse, status, textSolid, textWidth } from "./lib.mjs";
import { P, Z, XY, IDS } from "./params.mjs";
import { FACE } from "./face.mjs";

// The brand's wordmark, the cover's own (face.mjs), raised here instead of
// engraved: the plate is one material and the mark stands up from it.
const MAKER = JSON.parse(fs.readFileSync(new URL("./brand/odd-jobs-wordmark.json", import.meta.url), "utf8"));

const rad = (deg) => (deg * Math.PI) / 180;

export const JIG = (() => {
  const F = FACE;
  const lensY = XY.lensY;
  const lipIn = P.sliderClr + P.sliderBevel[0];               // how far a lip reaches in from its wall
  const barX0 = F.panel[0] + lipIn + P.jigLipClr, barX1 = F.panel[2] - lipIn - P.jigLipClr;
  const plateY0 = lensY - P.jigPlateH / 2, plateY1 = lensY + P.jigPlateH / 2;
  const barY0 = plateY0, barY1 = lensY + P.jigBarH / 2;       // the bar's bottom edge is the plate's: both on the bed in print
  const barZ0 = F.floorZ + P.jigFloat;                          // the bar's underside, over the track floor
  const plateZ0 = F.trackTop + P.jigFloat;                      // the plate's underside, over the horizon's floor
  const barZ1 = plateZ0 + 0.01;                                 // the bar runs into the plate: one solid
  const plateZ1 = plateZ0 + P.jigPlateT;
  const plateX0 = F.outline[0] - P.jigTab, plateX1 = F.outline[2] + P.jigTab;
  // The cone: from r = boreR + cellSink + jigFloat at the bar's underside down
  // at 45 degrees; at the floor it is boreR + cellSink, the sink's mouth, and
  // at the sink's bottom it is boreR: the sink's own line. It runs on to the
  // pin's radius.
  const coneR0 = F.boreR + P.cellSink + P.jigFloat;
  const pinR = P.jigPinD / 2;
  const coneH = coneR0 - pinR;                                  // 45 degrees
  const coneZ0 = barZ0 - coneH;
  const pinEndZ = Z.pocketFloor - P.jigPinInto;                 // through the face's floor and the plate's bore, a little into the empty pocket
  // The arms. The cantilever runs from the tab's underside to the wall's
  // rear end; the tooth's ramp starts jigToothAhead in front of that end and
  // runs inward at jigToothAngle to its apex, then a 45 degree lead-out.
  const t = Math.tan(rad(P.jigToothAngle));
  const armL = plateZ0 - Z.glass;
  const toothLen = P.jigToothD / t;
  const toothRootZ = Z.glass + P.jigToothAhead;
  const toothApexZ = toothRootZ - toothLen;
  const armEndZ = toothApexZ - P.jigToothD;
  const sprung = P.jigToothAhead * t - P.jigArmClr;            // the arm sprung out, the wall's rear corner on the ramp
  const hook = P.jigToothD - P.jigArmClr - sprung;              // the apex inside the wall's line, engaged
  const I = (P.jigPlateH * P.jigArmT ** 3) / 12;
  const k = (3 * P.petgE * I) / armL ** 3;                      // N/mm at the tooth
  const clampN = (k * sprung) / t;                              // the spring, turned by the ramp
  const splay = P.jigToothD - P.jigArmClr;                      // to pass the wall
  const strainSplay = (3 * P.jigArmT * splay) / (2 * armL * armL);
  const arms = [-1, 1].map((s) => {
    const wallX = s < 0 ? XY.outer[0] : XY.outer[2];
    const inner = wallX + s * P.jigArmClr, outer = inner + s * P.jigArmT;
    return Object.freeze({ s, wallX, inner, outer });
  });
  return Object.freeze({ lensY, barX0, barX1, barY0, barY1, barZ0, barZ1, plateX0, plateX1, plateY0, plateY1, plateZ0, plateZ1,
    coneR0, coneH, coneZ0, pinR, pinEndZ, armL, toothLen, toothRootZ, toothApexZ, armEndZ, sprung, hook, k, clampN, splay, strainSplay, arms,
    cones: P.cameraXs.map((x) => [x, lensY]) });
})();

/** Where J01's ID sits in the pin face: centred between the first two cones. */
export function jigIdAt() {
  const w = textWidth(IDS.jigBar, P.jigIdCap);
  return [(P.cameraXs[0] + P.cameraXs[1]) / 2 - w / 2, JIG.lensY - P.jigIdCap / 2, w];
}

/** The wordmark at width w, its lower-left at (x0, y0): the cross-section and its height. */
export function wordmarkSection(w, x0, y0) {
  const s = w / MAKER.widthMm, h = MAKER.heightMm * s;
  const cs0 = new CrossSection(MAKER.polygons, "EvenOdd").scale([s, s]).translate([x0, y0]);
  const cs = cs0.area() > 0 ? cs0 : new CrossSection(MAKER.polygons.map((p) => p.slice().reverse()), "EvenOdd").scale([s, s]).translate([x0, y0]);
  return { cs, h };
}

/** The whole jig, body frame: bar, plate, pins, arms, mark. */
export function buildJig() {
  const J = JIG;
  const adds = [
    rbox(J.barX0, J.barY0, J.barZ0, J.barX1, J.barY1, J.barZ1, P.jigBarR),
    rbox(J.plateX0, J.plateY0, J.plateZ0, J.plateX1, J.plateY1, J.plateZ1, P.jigPlateR),
  ];
  const cuts = [];
  for (const [x, y] of J.cones) {
    adds.push(coneZ(x, y, J.coneZ0, J.pinR, J.coneR0, J.coneH + 0.01, 96));                                     // the seat, widening up to the bar
    adds.push(cylZ(x, y, J.pinEndZ + P.jigTipChamfer - 0.01, J.pinR, J.coneZ0 - J.pinEndZ - P.jigTipChamfer + 0.02, 96));   // the pin
    adds.push(coneZ(x, y, J.pinEndZ, J.pinR - P.jigTipChamfer, J.pinR, P.jigTipChamfer + 0.01, 96));             // the lead at the tip
    // The flat under the pin (down in print): a horizontal cylinder's
    // underside would be printed in air; the flat is bridged.
    cuts.push(box(x - J.pinR - 1, y - J.pinR - 1, J.pinEndZ - 1, x + J.pinR + 1, y - J.pinR + P.jigPinFlat, J.coneZ0 + 0.01));
  }
  for (const a of J.arms) {
    const [x0, x1] = a.inner < a.outer ? [a.inner, a.outer] : [a.outer, a.inner];
    adds.push(box(x0, J.plateY0, J.armEndZ, x1, J.plateY1, J.plateZ1 - 0.01));
    // The ramp's root and the lead-out's end sit 0.05 inside the arm, not on
    // its face: on the face they left a zero-width sliver at the arm's end
    // (one degenerate triangle, and the validator refused the file).
    adds.push(prismY(J.plateY0, J.plateY1 - J.plateY0, [a.inner + a.s * 0.05, J.toothRootZ], [a.inner - a.s * P.jigToothD, J.toothApexZ], [a.inner + a.s * 0.05, J.armEndZ + 0.3]));
  }
  // The rail runs through the track at railX, the window's whole height: a
  // groove across the bar's underside for it, the cover's own numbers.
  cuts.push(box(FACE.railX - P.sliderGroove[0] / 2, J.barY0 - 1, J.barZ0 - 1, FACE.railX + P.sliderGroove[0] / 2, J.barY1 + 1, J.barZ0 + P.sliderGroove[1]));
  // The ID in the pin face, between the first two cones.
  const [ix, iy] = jigIdAt();
  cuts.push(textSolid(IDS.jigBar, ix, iy, J.barZ0 - 1, P.jigIdCap, P.idDepth + 1, false));
  // The wordmark, raised on the plate's top, centred on the cells' middle.
  const cx = (P.cameraXs[0] + P.cameraXs[P.cameraXs.length - 1]) / 2;
  const { h } = wordmarkSection(P.jigMarkW, 0, 0);
  const { cs } = wordmarkSection(P.jigMarkW, cx - P.jigMarkW / 2, J.lensY - h / 2);
  const mark = cs.extrude(P.jigMarkProud + 0.01).translate([0, 0, J.plateZ1 - 0.01]);
  return status("jig", fuse(adds).subtract(fuse(cuts)).add(mark).simplify(1e-3));
}
