// A01 the shell and A03 the rear frame: the black PETG parts.
//
// The shell is the front plate with the camera pockets and all four walls
// down to the display plane; a ledge in the cavity at the carrier's front
// face, on which the carrier's edge lands (no pillar, no screw, nothing at
// the carrier's holes); the shutter pod on the top wall; V-grooves around
// the walls, parallel to the print's layers, the brand's layer texture; the
// USB-C opening, six counterbored screw holes through the plate for the
// face (screwed from inside) and six insert holes in bosses at the walls'
// rear ends for the frame. Printed face down.
//
// The rear frame is a 2 mm plate around the display with the thumb pad on
// its right border and the ODD JOBS symbol engraved on its left, printed
// rear face up, held on the wall ends by six M2 screws into heat-set
// inserts, their heads 0.7 proud of its rear face.
import fs from "node:fs";
import { Manifold, CrossSection, cube, box, cylZ, coneZ, cylY, fuse, rbox, status, textSolid } from "./lib.mjs";
import { P, Z, XY, IDS } from "./params.mjs";
import { shutterPod, SHUTTER, PLACE } from "./shutter.mjs";
import { BRACKET as COMB } from "./bracket.mjs";   // the head bracket's plate: the comb's outline, the relief is drawn from it

const SYMBOL = JSON.parse(fs.readFileSync(new URL("../../pcb/kino-d4-carrier-a0/brand/odd-jobs-symbol.json", import.meta.url), "utf8"));
const MODEL = JSON.parse(fs.readFileSync(new URL("../KINO_FIELD_BODY/brand/kino-d4-mark.json", import.meta.url), "utf8"));

export const SHELL = (() => {
  const [cx0, cy0, cx1, cy1] = XY.cavity;
  const [ox0, oy0, ox1, oy1] = XY.outer;
  // Strap: two slots per lower corner through the frame, over a channel in
  // the bottom wall's end between them. Slot X from the body's left edge,
  // mirrored at the right; Y inside the bottom wall's width.
  // A second pair at the top corners when strapTop: a neck cord then hangs
  // the camera upright, button up; the bottom pair is the wrist loop.
  const slotYs = [[oy0 + P.frameEdgeR + 0.2, oy0 + P.frameEdgeR + 0.2 + P.strapSlot[1]]];
  if (P.strapTop) slotYs.push([oy1 - P.frameEdgeR - 0.2 - P.strapSlot[1], oy1 - P.frameEdgeR - 0.2]);
  const strapSlots = [], strapChannels = [];
  for (const slotY of slotYs) {
    for (const side of [-1, 1]) for (const sx of P.strapSlotXs) {
      const x0 = side < 0 ? ox0 + sx : ox1 - sx - P.strapSlot[0];
      strapSlots.push([x0, slotY[0], x0 + P.strapSlot[0], slotY[1]]);
    }
    strapChannels.push([ox0 + P.strapSlotXs[0], slotY[0], ox0 + P.strapSlotXs[1] + P.strapSlot[0], slotY[1]]);
    strapChannels.push([ox1 - P.strapSlotXs[1] - P.strapSlot[0], slotY[0], ox1 - P.strapSlotXs[0], slotY[1]]);
  }
  // The face's six screw stations in the plate (screwed from inside the
  // cavity into inserts in the face's back).
  const faceScrewXY = P.faceScrewXY.map(([x, y]) => [x, y]);
  // The quickswap's latches (params, "The latches"): in each side wall a
  // bridge in the outer skin, the lug's slot behind it, a tooth on its inside.
  const latches = [["left", ox0, 1], ["right", ox1, -1]].map(([side, xo, dir]) => {
    const bi = xo + dir * P.qsBridgeT;                                   // the bridge's inner face
    const lug = [bi + dir * P.qsLugClr, bi + dir * (P.qsLugClr + P.qsLugT)];
    const slotIn = lug[1] + dir * P.qsLugBack;                           // the slot's inner wall
    const zs = P.qsToothStop, reach = P.qsLugClr + P.qsToothOut;
    return { side, xo, dir, bi, lug, slotIn, y0: P.qsBridgeY[0], y1: P.qsBridgeY[1], ly0: P.qsLugY[0], ly1: P.qsLugY[1],
      slotZ1: P.qsBridgeFront + 0.5, zs, reach, toothX: bi + dir * reach, toothZ0: zs - 0.3 - reach,
      winZ0: zs - 0.3 - reach - 0.3, winZ1: zs + P.qsLatchClr, lugTip: zs + P.qsLatchClr + 1.5 };
  });
  // The face sits ON the plate inside a flat margin the width of the
  // wall. Walls running past the plate to pocket the face were tried first:
  // printed face down, the recessed plate hung 2.5 mm over the bed as
  // 10,000 mm^2 of overhang.
  const rimFront = Z.plateFront;
  const pocket = [cx0, cy0, cx1, cy1];        // the face's plan, the cavity's
  const ledgeZ = Z.carrierFront;              // the carrier's front face lands here, all round its edge
  const usbOpenH = P.usbPlug[1] + 2 * P.usbPlugClear;
  const usbOpenW = P.usbPlug[0] + 2 * P.usbPlugClear;
  const usbOpenZ = [Z.carrierBack - P.usbShellH / 2 - usbOpenH / 2, Z.carrierBack - P.usbShellH / 2 + usbOpenH / 2];
  const windowHalf = [P.activeArea[0] / 2 + P.windowMargin, P.activeArea[1] / 2 + P.windowMargin];
  const insertHoleDepth = P.insertLen + P.insertHoleExtra;
  const plateBoreDepth = P.plate - (P.faceScrewLen - P.insertLen);   // the counterbore in the plate's inner face: what is left of the plate is the screw's length less the insert
  return Object.freeze({ strapSlots, strapChannels, faceScrewXY, latches, insertHoleDepth, plateBoreDepth, rimFront, pocket, ledgeZ, usbOpenZ, usbOpenW, windowHalf,
    lensXY: P.cameraXs.map((x) => [x, XY.lensY]), headPocket: P.camBody + 2 * (P.camHeadScatter + P.camCarrierLocate) });
})();

// One camera pocket in a plate whose inner face, in the lens band, is at
// Z.lensFaceZ (the plate's inner face relieved combRelief for the head comb): the
// square clearance pocket with its corner reliefs, a 45 degree funnel at
// its mouth, the bore and its chamfer. Nothing in it touches the head
// (forty-sixth cut: the carrier is located on the cavity's wall ribs, the
// heads float). The shell and the gauge coupons T02 and T12 draw their
// pockets from this one function.
export function cameraPocket(lx, ly, pocket) {
  const h = pocket / 2, cuts = [];
  cuts.push(cube(lx - h, ly - h, Z.lensFaceZ - 0.01, pocket, pocket, Z.camPocketDepth - P.combRelief + 0.01));
  // The funnel: pocket + 2 x leadIn at the inner face, the pocket itself
  // leadIn deeper. Up in print (the plate is on the bed): no overhang.
  {
    const f = P.camPocketLeadIn;
    cuts.push(Manifold.hull([
      cube(lx - h - f, ly - h - f, Z.lensFaceZ - 0.01, pocket + 2 * f, pocket + 2 * f, 0.01),
      cube(lx - h, ly - h, Z.lensFaceZ + f, pocket, pocket, 0.01),
    ]));
  }
  // Round reliefs in the four corners: a printed inside corner has its own
  // radius and the square head would land on it before the ribs.
  for (const [sx, sy] of [[-1, -1], [1, -1], [-1, 1], [1, 1]]) {
    cuts.push(cylZ(lx + sx * h, ly + sy * h, Z.lensFaceZ - 0.01, P.camPocketCornerRelief, Z.camPocketDepth - P.combRelief + 0.01, 24));
  }
  cuts.push(cylZ(lx, ly, Z.pocketFloor - 0.01, P.lensBoreD / 2, P.platePocketAhead + 1, 64));
  // Exactly 45 degrees (the 0.01 overshoot in the radius, not the height).
  cuts.push(coneZ(lx, ly, Z.plateFront - P.lensBoreChamfer, P.lensBoreD / 2, P.lensBoreD / 2 + P.lensBoreChamfer + 0.01, P.lensBoreChamfer + 0.01, 64));
  return { cuts, ribs: [] };
}

// The cavity's wall ribs: triangular crush ribs, cavRibBase wide at the
// wall and cavRibProud at the tip, on the four walls' inner faces over the
// last cavRibLen before the ledge, their rear end a 45 degree ramp
// cavRibRamp tall (the carrier comes from the rear and rides onto it), the
// front end 0.05 into the ledge's step so it fuses. A rib is the hull of
// its full section over the run and a flat sliver (0.02 proud) at the
// ramp's foot. The ramp faces the rear, which is up in print.
export function cavityRibs() {
  const [cx0, cy0, cx1, cy1] = XY.cavity, S = SHELL;
  const z0 = S.ledgeZ - P.cavRibLen, z1 = z0 + P.cavRibRamp, zf = S.ledgeZ + 0.05;
  const sec = (pts, z, dz) => { const cs = new CrossSection([pts], "Positive"); return (cs.area() > 0 ? cs : new CrossSection([pts.slice().reverse()], "Positive")).extrude(dz).translate([0, 0, z]); };
  const rib = (wall) => Manifold.hull([sec(wall(P.cavRibProud), z1, zf - z1), sec(wall(0.02), z0, 0.01)]);
  const b = P.cavRibBase / 2, out = [];
  for (const [x, y] of cavityRibStations()) {
    if (y === cy0) out.push(rib((p) => [[x - b, cy0 - 0.01], [x, cy0 + p], [x + b, cy0 - 0.01]]));
    else if (y === cy1) out.push(rib((p) => [[x - b, cy1 + 0.01], [x, cy1 - p], [x + b, cy1 + 0.01]]));
    else if (x === cx0) out.push(rib((p) => [[cx0 - 0.01, y - b], [cx0 + p, y], [cx0 - 0.01, y + b]]));
    else out.push(rib((p) => [[cx1 + 0.01, y - b], [cx1 - p, y], [cx1 + 0.01, y + b]]));
  }
  return out;
}
// Where the ribs stand: [x, y] on a wall's face. The bottom wall's second
// rib sits at 0.6 of the width, clear of the USB opening at the right.
export function cavityRibStations() {
  const [cx0, cy0, cx1, cy1] = XY.cavity, st = [];
  for (const f of P.cavRibX) st.push([f * P.carrierW, cy1]);
  for (const f of [P.cavRibX[0], Math.min(P.cavRibX[1], 0.6)]) st.push([f * P.carrierW, cy0]);
  for (const f of P.cavRibY) { st.push([cx0, f * P.carrierH]); st.push([cx1, f * P.carrierH]); }
  return st;
}

// An rbox of the outer outline inset by `d` (negative grows it), between z0 and z1.
const outerAt = (d, z0, z1) => {
  const [ox0, oy0, ox1, oy1] = XY.outer;
  return rbox(ox0 + d, oy0 + d, z0, ox1 - d, oy1 - d, z1, Math.max(0.5, P.cornerR - d));
};

// A latch's tooth on the bridge's inside: a flat front face (the stop) and a
// 45 degree ramp behind it that the lug's tip pushes the bridge out on.
export function latchTooth(L) {
  /* As wide as the window less qsToothSide a side: the rails beside the
   * window are what hold, and the tooth has to pass between them. */
  const face = L.bi, tip = L.toothX, ty0 = L.ly0 + P.qsLugRail + P.qsToothSide, ty1 = L.ly1 - P.qsLugRail - P.qsToothSide;
  return Manifold.hull([
    box(Math.min(face, tip), ty0, L.zs - 0.3, Math.max(face, tip), ty1, L.zs),
    box(Math.min(face, face + L.dir * 0.01), ty0, L.toothZ0, Math.max(face, face + L.dir * 0.01), ty1, L.toothZ0 + 0.01),
  ]);
}

export function buildShell() {
  const S = SHELL;
  const [cx0, cy0, cx1, cy1] = XY.cavity;
  const [ox0, oy0, ox1, oy1] = XY.outer;
  const outer = outerAt(0, Z.glass, Z.plateFront);
  // The cavity in two depths: full width from the glass to the carrier's
  // front face, so the stack slides in from the rear, and ledgeW narrower
  // from there to the plate, so the carrier's edge lands on the step. The
  // step faces the rear, which is up in print: no overhang anywhere in it.
  const L = P.ledgeW, rc = P.carrierR + P.carrierClear;
  const cavity = fuse([
    rbox(cx0, cy0, Z.glass - 1, cx1, cy1, S.ledgeZ, rc),
    rbox(cx0 + L, cy0 + L, S.ledgeZ - 0.01, cx1 - L, cy1 - L, Z.plateInner, Math.max(0.5, rc - L)),
  ]);
  let shell = outer.subtract(cavity);

  // Layer texture: V-grooves around the walls, stopped short of the top deck
  // so the deck reads as a cap.
  {
    // Each groove: the hull of a slab inset d at z and two slabs on the outline
    // 1.05 d above and below, less the inset prism, so a V whose faces are a
    // hair steeper than 45 degrees. (Growing the outer slabs by 1 mm made an
    // 11 degree V and 10,000 mm^2 of overhang.)
    // The cutter is what lies OUTSIDE the V: a thin prism on the outline, less
    // the double pyramid whose waist is the inset slab at z. Hulls taken as
    // the cutter themselves (big-small-big, or two wedges) both cut a flat
    // ceiling at z + h, 1,900 mm^2 of overhang between them.
    // h / d sets the V's angle: with the outer slabs 0.02 outside the outline
    // and the waist 0.01 thick, 1.05 came out at 43.6 degrees; 1.25 is 49.
    const d = P.grooveD, h = d * 1.25, grooves = [];
    for (let z = P.grooveZ[0]; z <= P.grooveZ[1] + 1e-9; z += P.grooveP) {
      const waist = outerAt(d, z - 0.005, z + 0.005);
      const diamond = fuse([
        Manifold.hull([outerAt(-0.02, z - h, z - h + 0.01), waist]),
        Manifold.hull([waist, outerAt(-0.02, z + h - 0.01, z + h)]),
      ]);
      grooves.push(outerAt(-0.01, z - h, z + h).subtract(diamond));
    }
    // All the way round, the deck included: the body is one thing, one idea
    // carried through. One smooth ring of deckRing round the shutter collar.
    const ring = PLACE.toReal(cylY(P.shutterX, oy1 - P.wall - 2, SHUTTER.Zc, P.shutterCollarD / 2 + P.deckRing, P.wall + 4));   // round the collar on the X- wall
    void MODEL;
    shell = shell.subtract(fuse(grooves).subtract(ring));
    // The horizon carried round the LEFT wall only, from the front to the rear
    // frame at the bar's height. On the right the band erased the ribs under
    // the two fingers that hold the camera: the line ends where the hand begins.
    // Open at both ends: at the front it exposes the face's back edge, at
    // the rear the frame's inner face, 1.8 mm of each. A nail in the channel
    // lifts either part. (A 0.01 mm skin over the rear end was a 27 mm^2
    // ceiling at the top of the print; a ramp closed the pry point.)
    const [hy0, hy1] = [XY.lensY - P.sliderH / 2 - P.horizonPad, XY.lensY + P.sliderH / 2 + P.horizonPad];
    shell = shell.subtract(box(ox0 - 1, hy0, Z.glass - 1, ox0 + P.horizonWallD, hy1, Z.plateFront + 1));
  }

  const pod0 = shutterPod(), pod = { adds: pod0.adds.map(PLACE.toReal), cuts: pod0.cuts.map(PLACE.toReal), ribs: pod0.ribs.map(PLACE.toReal) };
  shell = shell.add(fuse(pod.adds));
  // No engraving on the deck: a 0.6 mm stroke in a vertical wall is one
  // wobbling perimeter and the top wall of every letter droops. The deck
  // carries the button and nothing else; the name is inside, on the face.

  const cuts = [...pod.cuts];
  const ribs = [];
  // The head comb's relief: the plate's inner face cut back combRelief over
  // the comb's footprint, combReliefClr a side (forty-eighth cut). Up in
  // print. The pockets and their funnels start on the relieved face.
  cuts.push(rbox(COMB.x0 - P.combReliefClr, COMB.y0 - P.combReliefClr, Z.plateInner - 0.01, COMB.x1 + P.combReliefClr, COMB.y1 + P.combReliefClr, Z.lensFaceZ, P.combCornerR + P.combReliefClr));
  for (const [lx, ly] of S.lensXY) {
    const pk = cameraPocket(lx, ly, S.headPocket);
    cuts.push(...pk.cuts); ribs.push(...pk.ribs);
  }
  ribs.push(...cavityRibs());
  // The rear outer edge chamfered bedChamfer too (the top edge in print,
  // uniform steps): with the frame's bed edge chamfered the same, the joint
  // is a drawn V on the groove rhythm instead of a 0.2 mm step under the palm.
  cuts.push(outerAt(-1, Z.glass - 1, Z.glass + P.bedChamfer + 0.01).subtract(Manifold.hull([
    outerAt(P.bedChamfer, Z.glass - 1, Z.glass), outerAt(0, Z.glass + P.bedChamfer, Z.glass + P.bedChamfer + 0.01)])));
  // The front outer edge chamfered: the bed edge, under the face's reveal.
  cuts.push(outerAt(-1, Z.plateFront - P.bedChamfer, Z.plateFront + 1).subtract(Manifold.hull([
    outerAt(P.bedChamfer, Z.plateFront, Z.plateFront + 0.01), outerAt(0, Z.plateFront - P.bedChamfer - 0.01, Z.plateFront - P.bedChamfer)])));
  // The USB-C opening through the bottom wall: a plain rounded rectangle
  // (its 13.4 mm top bridges in print; the gable that avoided the bridge
  // was a house drawn on the wall). No LED slots: three holes beside it
  // did nothing for the body, and the screen carries status.
  {
    const [x0, x1] = [P.usbCX - S.usbOpenW / 2, P.usbCX + S.usbOpenW / 2];
    cuts.push(status("USB opening", rbox(x0, S.usbOpenZ[0], 0, x1, S.usbOpenZ[1], cy0 - oy0 + 2, P.usbOpenR, 24).rotate([90, 0, 0]).translate([0, cy0 + 1, 0])));
  }
  // The latches: the lug's slot behind each bridge, open at the wall's rear
  // end; the groove ahead of the bridge cut through the skin into it, a V
  // like the body's grooves, so nothing in it bridges in print.
  for (const L of S.latches) {
    const [sx0, sx1] = [Math.min(L.bi, L.slotIn), Math.max(L.bi, L.slotIn)];
    cuts.push(box(sx0, L.y0, Z.glass - 1, sx1, L.y1, L.slotZ1));
    // the slot's mouth flared on its inner side and both ends for the
    // lug's root fillet, 0.2 clear of it; it widens toward the rear, up in
    // print, so nothing in it overhangs
    const fr = P.qsLugRoot + 0.2, xf = L.slotIn + L.dir * fr;
    cuts.push(Manifold.hull([
      box(Math.min(L.slotIn, xf), L.ly0 - fr, Z.glass - 1, Math.max(L.slotIn, xf), L.ly1 + fr, Z.glass),
      box(Math.min(L.slotIn, L.slotIn + L.dir * 0.01), L.ly0 - fr, Z.glass + fr - 0.01, Math.max(L.slotIn, L.slotIn + L.dir * 0.01), L.ly1 + fr, Z.glass + fr),
    ]));
    const f = P.qsBridgeFront, d = P.qsBridgeT + 0.2, h = d * 1.25;
    cuts.push(Manifold.hull([
      box(Math.min(L.xo - L.dir * 0.02, L.xo - L.dir * 0.03), L.y0, f - h, Math.max(L.xo - L.dir * 0.02, L.xo - L.dir * 0.03), L.y1, f + h),
      box(Math.min(L.xo + L.dir * d, L.xo + L.dir * (d - 0.01)), L.y0, f - 0.005, Math.max(L.xo + L.dir * d, L.xo + L.dir * (d - 0.01)), L.y1, f + 0.005),
    ]));
  }
  // The face's screws pass through the plate from the cavity: a clearance
  // hole and a counterbore in the plate's inner face (up in print) that
  // takes the pan head flush, under the stack.
  for (const [px, py] of S.faceScrewXY) {
    cuts.push(cylZ(px, py, Z.plateInner - 1, P.screwClearD / 2, P.plate + 2, 32));
    cuts.push(cylZ(px, py, Z.plateInner - 1, P.screwBoreD / 2, S.plateBoreDepth + 1, 32));
  }
  // The strap tunnels inside the bottom wall's end, under a skin of wall: the
  // cord loops the shell's own wall, so a drop never loads the frame's
  // pins. Each tunnel opens through the skin at the two slots.
  for (const [x0, y0, x1, y1] of S.strapChannels) {
    cuts.push(box(x0, y0, Z.glass + P.strapTunnelSkin, x1, y1, Z.glass + P.strapTunnelSkin + P.strapChannelD));
  }
  for (const [x0, y0, x1, y1] of S.strapSlots) cuts.push(box(x0, y0, Z.glass - 1, x1, y1, Z.glass + P.strapTunnelSkin + 0.5));
  // A01, engraved in the plate's inner face, which is up in print (read
  // from the cavity, so mirrored).
  cuts.push(textSolid(IDS.shell, P.idShellAt[0], P.idShellAt[1], Z.plateInner - 1, P.idCap, P.idDepth + 1, true));
  // The grip on the X- side wall: the body's V-grooves cut deeper over the
  // wall's front half, where the right hand's middle finger wraps.
  {
    const d = P.sideGripD, h = d * 1.25, [gy0, gy1] = P.sideGripY;
    for (let z = P.grooveZ[0]; z <= P.grooveZ[1] + 1e-9; z += P.grooveP) {
      if (z < P.sideGripZ[0] - 1e-6 || z > P.sideGripZ[1] + 1e-6) continue;
      cuts.push(Manifold.hull([
        box(ox0 - 0.03, gy0, z - h, ox0 - 0.02, gy1, z + h),
        box(ox0 + d - 0.01, gy0, z - 0.005, ox0 + d, gy1, z + 0.005),
      ]));
    }
  }
  const bare = shell.subtract(fuse(cuts)).add(fuse(S.latches.map(latchTooth)));
  // The four ribs along the shutter's slot come back after the cuts
  // (shutter.mjs); simplified like the face and the frame, so a rib meeting
  // the slot's round end leaves no sliver triangle.
  return { bare, shell: status("shell", bare.add(fuse([...ribs, ...pod.ribs])).simplify(1e-3)) };
}

export function buildFrame() {
  const S = SHELL;
  const [ox0, oy0, ox1, oy1] = XY.outer;
  const [pcx, pcy] = XY.p4Centre;
  // The outer edge chamfered frameEdgeR toward the rear and bedChamfer toward
  // the shell: one hull of four slices. Printed rear face UP, so the rear
  // chamfer faces up in even 0.2 steps and the engraving and grooves are
  // top-surface recesses; the bed chamfer meets the shell's rear chamfer as
  // a drawn V.
  const R = P.frameEdgeR, bc = P.bedChamfer;
  const slices = [
    rbox(ox0 + R, oy0 + R, Z.frameRear, ox1 - R, oy1 - R, Z.frameRear + 0.01, Math.max(0.5, P.cornerR - R)),
    rbox(ox0, oy0, Z.frameRear + R + 0.05, ox1, oy1, Z.frameRear + R + 0.06, P.cornerR),   // a hair steeper than 45: the rear chamfer is on the bed now
    rbox(ox0, oy0, Z.glass - bc - 0.02, ox1, oy1, Z.glass - bc - 0.01, P.cornerR),   // rise exactly bc to the inset slice: 44 degrees counts as overhang
    rbox(ox0 + bc, oy0 + bc, Z.glass - 0.01, ox1 - bc, oy1 - bc, Z.glass, Math.max(0.5, P.cornerR - bc)),
  ];
  // The thumb pad: grooves across the rear face. Off since the fortieth cut
  // (rearFacePlain): the rear face is the bed, and cuts into it lifted the
  // first A03 off the bed. The hull alone is the frame.
  const padZ0 = Z.frameRear - P.thumbPadProud;
  const frame = P.rearFacePlain ? Manifold.hull(slices)
    : Manifold.hull(slices).add(rbox(P.thumbPadX[0], P.thumbPadY[0], padZ0, P.thumbPadX[1], P.thumbPadY[1], Z.frameRear + 0.3, 3.0));
  const [wx0, wy0, wx1, wy1] = [pcx - S.windowHalf[0], pcy - S.windowHalf[1], pcx + S.windowHalf[0], pcy + S.windowHalf[1]];
  const c = P.frameWindowChamfer;
  const cuts = [
    box(wx0, wy0, Z.frameRear - 2, wx1, wy1, Z.glass + 1),
    // The window's inner edge chamfered toward the rear, so the thumb slides
    // onto the glass's edge targets instead of climbing a wall.
    Manifold.hull([box(wx0, wy0, Z.frameRear + c, wx1, wy1, Z.frameRear + c + 0.01), box(wx0 - c, wy0 - c, Z.frameRear - 0.01, wx1 + c, wy1 + c, Z.frameRear)]),
    box(wx0 - c, wy0 - c, Z.frameRear - 2, wx1 + c, wy1 + c, Z.frameRear),
  ];
  // The gasket groove in the inner face round the window: the P4 module is
  // held at the rear by foam in it, squeezed on the glass's margin by the
  // frame seated on the wall ends; the frame itself stands glassClear off
  // the glass. In the rear-up print the groove is in the bed face, its
  // ceiling a 1.5 mm bridge.
  {
    const [gIn, gW, , gD] = P.gasket;
    cuts.push(box(wx0 - gIn - gW, wy0 - gIn - gW, Z.glass - gD, wx1 + gIn + gW, wy1 + gIn + gW, Z.glass + 1)
      .subtract(box(wx0 - gIn, wy0 - gIn, Z.glass - gD - 1, wx1 + gIn, wy1 + gIn, Z.glass + 2)));
  }
  if (!P.rearFacePlain) for (let y = P.thumbPadY[0] + 2.4; y + P.thumbGroove[0] <= P.thumbPadY[1] - 2.0; y += P.grooveP) {
    cuts.push(box(P.thumbPadX[0] - 1, y, padZ0 - 1, P.thumbPadX[1] + 1, y + P.thumbGroove[0], padZ0 + P.thumbGroove[1]));
  }
  // The strap slots through the frame's border at the corners.
  for (const [x0, y0, x1, y1] of S.strapSlots) cuts.push(box(x0, y0, Z.frameRear - 3, x1, y1, Z.glass + 1));
  // A03, engraved in the rear face (up in print), the right border under
  // the thumb pad; read from the rear, so mirrored. Small, as a mark on a
  // camera's back is.
  cuts.push(textSolid(IDS.frame, P.idFrameAt[0], P.idFrameAt[1], Z.frameRear - 1, P.idCapSmall, P.idDepth + 1, true));
  // The ODD JOBS symbol, engraved on the left border, deep enough to read as
  // shadow, with a shallower step outside its outline. Pixel rows run down.
  // Off since the fortieth cut (rearFacePlain), with the thumb grooves.
  if (!P.rearFacePlain) {
    const [bx0, by0, bx1, by1] = SYMBOL.pixel_bounds;
    const s = P.symbolRearH / (by1 - by0);
    const pts = SYMBOL.points.map(([px, py]) => [P.symbolRearAt[0] + (px - bx0) * s, P.symbolRearAt[1] + (by1 - py) * s]);
    const cs0 = new CrossSection([pts], "Positive");
    const cs = cs0.area() > 0 ? cs0 : new CrossSection([pts.slice().reverse()], "Positive");
    cuts.push(cs.extrude(P.symbolRearD + 1).translate([0, 0, Z.frameRear - 1]));
    cuts.push(cs.offset(P.symbolRearBevel, "Round").extrude(P.symbolRearD * 0.4 + 1).translate([0, 0, Z.frameRear - 1]));
  }
  return status("frame", frame.subtract(fuse(cuts)).add(fuse([...frameArms(), ...frameRibs()])).simplify(1e-3));
}

// What the frame carries forward of its inner face for the quickswap: a
// latch arm at each end, in the side wall's pocket, with a tooth for the
// window (a flat stop toward the frame, a 45 degree ramp ahead); and a hook
// on each of the P4's short ends, a flat lip over the board's back edge with
// a 45 degree ramp ahead for the snap. Printed rear face down, all of it
// grows up from the frame.
export function frameArms() {
  const S = SHELL, out = [];
  // the lugs: rigid plates into the walls' slots, a window for the tooth,
  // the tip's outer corner chamfered onto the tooth's ramp
  for (const L of S.latches) {
    const [x0, x1] = [Math.min(...L.lug), Math.max(...L.lug)];
    const outer = L.lug[0], c = 0.5;
    // the wings (sixty-sixth cut): the lug runs qsLugWing past its 10 wide
    // middle at each end, along the slot A01 already has
    const wy0 = L.ly0 - P.qsLugWing, wy1 = L.ly1 + P.qsLugWing;
    const lug = Manifold.hull([
      box(x0, wy0, Z.glass - 0.5, x1, wy1, L.lugTip - c),
      box(Math.min(outer + L.dir * c, L.lug[1]), wy0, L.lugTip - 0.01, Math.max(outer + L.dir * c, L.lug[1]), wy1, L.lugTip),
    ]);
    // the root: a 45 degree fillet qsLugRoot tall on the lug's inner face
    // and both ends (the bridge side stays flat), into the slot's flared
    // mouth; it narrows going up, so it faces up in print. The second A03's
    // lugs snapped at the root when the supports the slicer had put under
    // the windows were pried off (forty-first cut)
    const fr = P.qsLugRoot, xi = L.lug[1] + L.dir * fr;
    const root = Manifold.hull([
      box(Math.min(x0, xi), L.ly0 - fr, Z.glass - 0.5, Math.max(x1, xi), L.ly1 + fr, Z.glass),
      box(x0, L.ly0, Z.glass + fr - 0.01, x1, L.ly1, Z.glass + fr),
    ]);
    // the wings' ends filleted the same height, in Y only: the slot's mouth
    // is flared on its inner side for the middle alone
    const wingRoot = Manifold.hull([
      box(x0, wy0 - fr, Z.glass - 0.5, x1, wy1 + fr, Z.glass),
      box(x0, wy0, Z.glass + fr - 0.01, x1, wy1, Z.glass + fr),
    ]);
    // the window, between two rails: the tooth drops into it
    // and its flat face holds the tip bar, which hangs on the rails
    out.push(lug.add(root).add(wingRoot).subtract(box(x0 - 1, L.ly0 + P.qsLugRail, L.winZ0, x1 + 1, L.ly1 - P.qsLugRail, L.winZ1)));
  }
  // the screen pocket: a wall round the module's outline
  const [px0, py0, px1, py1] = XY.p4, cl = P.qsPocketClr, t = P.qsPocketT;
  out.push(box(px0 - cl - t, py0 - cl - t, Z.glass - 0.5, px1 + cl + t, py1 + cl + t, P.qsPocketTop)
    .subtract(box(px0 - cl, py0 - cl, Z.glass - 1, px1 + cl, py1 + cl, P.qsPocketTop + 1)));
  // the stops: rigid fingers down the gaps at the P4's short ends to just
  // behind the carrier's back edge
  const tipZ = Z.carrierBack - P.qsStopGap, ts = P.qsStopT;
  for (const [edge, dir] of [[px0, 1], [px1, -1]]) {
    const inner = edge - dir * 0.4, outer = inner - dir * ts;
    for (const [y0, y1] of [[P.qsStopY[0], P.qsStopY[1]], [P.qsStopY[2], P.qsStopY[3]]])
      out.push(box(Math.min(inner, outer), y0, Z.glass - 0.5, Math.max(inner, outer), y1, tipZ));
  }
  return out;
}

// The pocket's crush ribs: triangular, on the wall's inner faces, their tops
// tapered so the module's edge rides onto them.
export function frameRibs() {
  const [px0, py0, px1, py1] = XY.p4, cl = P.qsPocketClr, [base, proud] = P.qsPocketRib;
  const z0 = Z.glass - 0.1, z1 = P.qsPocketTop - 0.1, zt = z1 - 0.6;
  const rib = (pts) => Manifold.hull(pts.map(([x, y, za, zb]) => box(x - 0.005, y - 0.005, za, x + 0.005, y + 0.005, zb)));
  const out = [];
  for (const x of P.qsPocketRibsX) for (const [yw, dir] of [[py0 - cl, 1], [py1 + cl, -1]])
    out.push(rib([[x - base / 2, yw - dir * 0.05, z0, z1], [x + base / 2, yw - dir * 0.05, z0, z1], [x, yw + dir * proud, z0, zt]]));
  for (const y of P.qsPocketRibsY) for (const [xw, dir] of [[px0 - cl, 1], [px1 + cl, -1]])
    out.push(rib([[xw - dir * 0.05, y - base / 2, z0, z1], [xw - dir * 0.05, y + base / 2, z0, z1], [xw + dir * proud, y, z0, zt]]));
  return out;
}
