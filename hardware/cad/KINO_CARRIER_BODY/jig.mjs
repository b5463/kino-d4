// The face jig J01 + J02 + J03 (forty-ninth cut, 2026-12-01; the owner: "a
// branded nice looking tool that will at the same time go into all four
// camera holes that will align the face and the body for the glue, something
// reusable and nice looking", then "it needs to go way further in, it needs
// to lock the two together so it's a perfect glue job").
//
// A02 is glued flat on A01's plate and nothing but the glue line registers
// it: the face's four cells have to sit over the plate's four lens bores, and
// a hand cannot hold a 131 mm plate flat to a quarter millimetre while the CA
// grabs. The jig does both: it registers and it clamps.
//
// J01, the pin bar, lies in the cover's track (the cover is not in yet) with
// four pins toward the camera. Each pin carries a 45 degree cone that seats
// in the cell's sink on the sink's own line (the four cones centre the jig on
// the four cells), then runs 7.0 through the face's 1.0 floor, the plate's
// 7.5 bore and the empty 8.1 camera pocket into the cavity, where it necks to
// 4.8 and ends in a 7.0 head. J02, the handle plate, lies across the face
// above the lips with the ODD JOBS wordmark raised on its top and two tabs
// past the face's edges; J01's back is glued into a pocket in its bed face,
// once. J03, the lock bar, lies in the comb's relief behind the plate with a
// keyhole at each pin: dropped over the four heads and slid 4 mm it rides
// onto the four necks, and a ramp beside each slot draws it forward as it
// slides, so the heads' shoulders pull the bar against the plate's inner face
// while the cones press the face onto the plate. The face is clamped flat at
// all four lens positions. Slid back, it lifts off.
//
// The jig goes on with the pockets empty, before the core, and never with it
// in: the pins end 5 mm behind a lens front. Three parts because each has
// one face that must be flat and one that must be seen: J01 prints pins up,
// J02 mark up, J03 ramps up.
import fs from "node:fs";
import { Manifold, CrossSection, box, rbox, cylZ, coneZ, fuse, status, textSolid, textWidth } from "./lib.mjs";
import { P, Z, XY, IDS } from "./params.mjs";
import { FACE } from "./face.mjs";
import { COMB } from "./comb.mjs";

// The brand's wordmark, the cover's own (face.mjs), raised here instead of
// engraved: the plate is one material and the mark stands up from it.
const MAKER = JSON.parse(fs.readFileSync(new URL("./brand/odd-jobs-wordmark.json", import.meta.url), "utf8"));

export const JIG = (() => {
  const F = FACE;
  const lensY = XY.lensY;
  const lipIn = P.sliderClr + P.sliderBevel[0];               // how far a lip reaches in from its wall
  const barX0 = F.panel[0] + lipIn + P.jigLipClr, barX1 = F.panel[2] - lipIn - P.jigLipClr;
  const barY0 = lensY - P.jigBarH / 2, barY1 = lensY + P.jigBarH / 2;
  const barZ0 = F.floorZ + P.jigFloat;                          // the bar's underside, over the track floor
  const barZ1 = barZ0 + P.jigBarT;                              // its back, into J02's pocket
  const plateZ0 = F.trackTop + P.jigFloat;                      // J02's underside, over the horizon's floor
  const plateZ1 = plateZ0 + P.jigPlateT;
  const pocketZ = plateZ0 + P.jigPocketD;                       // the pocket's ceiling: J01's back lands here
  const plateX0 = F.outline[0] - P.jigTab, plateX1 = F.outline[2] + P.jigTab;
  const plateY0 = lensY - P.jigPlateH / 2, plateY1 = lensY + P.jigPlateH / 2;
  // The cone: from r = boreR + cellSink + jigFloat at the bar's underside down
  // at 45 degrees; at the floor it is boreR + cellSink, the sink's mouth, and
  // at the sink's bottom it is boreR: the sink's own line. It runs on to the
  // pin's radius.
  const coneR0 = F.boreR + P.cellSink + P.jigFloat;
  const pinR = P.jigPinD / 2, neckR = P.jigNeckD / 2;
  const coneH = coneR0 - pinR;                                  // 45 degrees
  const coneZ0 = barZ0 - coneH;
  // The lock bar, in the comb's relief behind the plate: its front face on the
  // relieved inner face, the heads' shoulders behind its rear face.
  const lockZ1 = Z.lensFaceZ, lockZ0 = lockZ1 - P.jigLockT;
  const lockX0 = COMB.x0 - P.combReliefClr + P.jigLockClr, lockX1 = COMB.x1 + P.combReliefClr - P.jigLockClr;
  const lockY0 = COMB.y0 - P.combReliefClr + P.jigLockClr, lockY1 = COMB.y1 + P.combReliefClr - P.jigLockClr;
  const neckZ1 = lockZ1 + P.jigNeckAhead;                       // the neck starts this far in front of the plate's inner face, inside the pocket
  const neckZ0 = lockZ0 - P.jigLockClr;                         // the head's shoulder: the bar's thickness and its clearance behind the inner face
  const tipZ = neckZ0 - P.jigHeadLen;                           // the pin's end
  return Object.freeze({ lensY, barX0, barX1, barY0, barY1, barZ0, barZ1, plateX0, plateX1, plateY0, plateY1, plateZ0, plateZ1, pocketZ,
    coneR0, coneH, coneZ0, pinR, neckR, neckZ0, neckZ1, tipZ, lockX0, lockX1, lockY0, lockY1, lockZ0, lockZ1,
    cones: P.cameraXs.map((x) => [x, lensY]) });
})();

const railX = () => FACE.railX;

/** Where J01's ID sits in the pin face: centred between the first two cones. */
export function jigIdAt() {
  const w = textWidth(IDS.jigBar, P.jigIdCap);
  return [(P.cameraXs[0] + P.cameraXs[1]) / 2 - w / 2, JIG.lensY - P.jigIdCap / 2, w];
}

/** Where J03's ID sits in its rear face: between the first two keyholes, above the slots. */
export function lockIdAt() {
  const w = textWidth(IDS.jigLock, P.jigIdCap);
  return [(P.cameraXs[0] + P.cameraXs[1]) / 2 - w / 2, JIG.lensY + 1.5, w];
}

export function buildJigBar() {
  const J = JIG;
  const bar = rbox(J.barX0, J.barY0, J.barZ0, J.barX1, J.barY1, J.barZ1, P.jigBarR);
  const adds = [];
  for (const [x, y] of J.cones) {
    adds.push(coneZ(x, y, J.coneZ0, J.pinR, J.coneR0, J.coneH + 0.01, 96));                  // the seat, widening up to the bar
    adds.push(cylZ(x, y, J.neckZ1 - 0.01, J.pinR, J.coneZ0 - J.neckZ1 + 0.02, 96));          // the pin, through the face, the bore and the pocket
    adds.push(cylZ(x, y, J.neckZ0 - 0.01, J.neckR, J.neckZ1 - J.neckZ0 + 0.02, 96));         // the neck, where the lock bar rides
    // The head, with a FLAT shoulder toward the neck: the lock bar's ramps bear on
    // it, and a chamfer there met the ramp on a line and clamped nothing. The
    // ring faces down with the pins up, 1.1 wide: a small overhang, named in
    // the print spec, that PETG carries.
    adds.push(cylZ(x, y, J.tipZ + P.jigTipChamfer - 0.01, J.pinR, J.neckZ0 - J.tipZ - P.jigTipChamfer + 0.02, 96));
    adds.push(coneZ(x, y, J.tipZ, J.pinR - P.jigTipChamfer, J.pinR, P.jigTipChamfer + 0.01, 96));   // the lead at the tip
  }
  // The rail runs through the track at railX, the window's whole height: a
  // groove across the bar's underside for it, the cover's own numbers.
  const g = box(railX() - P.sliderGroove[0] / 2, J.barY0 - 1, J.barZ0 - 1, railX() + P.sliderGroove[0] / 2, J.barY1 + 1, J.barZ0 + P.sliderGroove[1]);
  // The ID in the pin face (up in print), between the first two cones.
  const [ix, iy] = jigIdAt();
  const id = textSolid(IDS.jigBar, ix, iy, J.barZ0 - 1, P.jigIdCap, P.idDepth + 1, false);
  return status("jig bar", bar.add(fuse(adds)).subtract(g).subtract(id).simplify(1e-3));
}

/** The wordmark at width w, its lower-left at (x0, y0): the cross-section and its height. */
export function wordmarkSection(w, x0, y0) {
  const s = w / MAKER.widthMm, h = MAKER.heightMm * s;
  const cs0 = new CrossSection(MAKER.polygons, "EvenOdd").scale([s, s]).translate([x0, y0]);
  const cs = cs0.area() > 0 ? cs0 : new CrossSection(MAKER.polygons.map((p) => p.slice().reverse()), "EvenOdd").scale([s, s]).translate([x0, y0]);
  return { cs, h };
}

export function buildJigPlate() {
  const J = JIG;
  const plate = rbox(J.plateX0, J.plateY0, J.plateZ0, J.plateX1, J.plateY1, J.plateZ1, P.jigPlateR);
  const c = P.jigPocketClr;
  const pocket = rbox(J.barX0 - c, J.barY0 - c, J.plateZ0 - 1, J.barX1 + c, J.barY1 + c, J.pocketZ, P.jigBarR + c);
  // The wordmark, raised on the top, centred on the cells' middle.
  const cx = (P.cameraXs[0] + P.cameraXs[P.cameraXs.length - 1]) / 2;
  const { h } = wordmarkSection(P.jigMarkW, 0, 0);
  const { cs } = wordmarkSection(P.jigMarkW, cx - P.jigMarkW / 2, J.lensY - h / 2);
  const mark = cs.extrude(P.jigMarkProud + 0.01).translate([0, 0, J.plateZ1 - 0.01]);
  return status("jig plate", plate.subtract(pocket).add(mark).simplify(1e-3));
}

/**
 * J03, the lock bar, modelled in its LOCKED place: slid jigSlide toward -Y
 * from the drop-on position, so its slots sit on the necks and its ramps
 * under the heads' shoulders. The keyholes are cut where the heads were when
 * it dropped on (lensY + jigSlide), the slots run from there to the necks.
 */
export function buildJigLock() {
  const J = JIG;
  const bar = rbox(J.lockX0, J.lockY0, J.lockZ0, J.lockX1, J.lockY1, J.lockZ1, P.jigBarR);
  const adds = [], cuts = [];
  const keyR = P.jigKeyholeD / 2, slotW = P.jigSlotW, s = P.jigSlide;
  for (const [x, y] of J.cones) {
    // The ramp on the rear face beside the slot: from nothing at the keyhole
    // to jigLockRamp at the slot's end, over the slide. The head's shoulder
    // rides up it as the bar slides, and the bar is drawn forward.
    const rw = J.pinR + 1.0;                                    // wide enough for the shoulder ring
    adds.push(Manifold.hull([
      box(x - rw, y + s - 0.01, J.lockZ0 - 0.01, x + rw, y + s, J.lockZ0),
      box(x - rw, y - 0.5, J.lockZ0 - P.jigLockRamp, x + rw, y - 0.49, J.lockZ0),
    ]));
    // The keyhole where the head drops through, and the slot to the neck.
    cuts.push(cylZ(x, y + s, J.lockZ0 - 2, keyR, P.jigLockT + P.jigLockRamp + 4, 96));
    cuts.push(box(x - slotW / 2, y, J.lockZ0 - 2, x + slotW / 2, y + s, J.lockZ1 + 1));
    cuts.push(cylZ(x, y, J.lockZ0 - 2, slotW / 2, P.jigLockT + P.jigLockRamp + 4, 64));
  }
  // The ID in the rear face (up in print), between the first two keyholes.
  const [ix, iy] = lockIdAt();
  cuts.push(textSolid(IDS.jigLock, ix, iy, J.lockZ0 - 1, P.jigIdCap, P.idDepth + 1, false));
  return status("jig lock", bar.add(fuse(adds)).subtract(fuse(cuts)).simplify(1e-3));
}
