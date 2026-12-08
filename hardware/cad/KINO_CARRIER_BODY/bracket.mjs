// The head bracket B03 (fifty-sixth cut, 2026-12-03; on all four holes with
// angled legs since the fifty-eighth, the legs climbing from thin feet
// since the fifty-ninth, all four of them since the sixtieth; the
// fifty-fifth cut's comb carried on two rails since the sixty-first,
// 2026-12-04, with that comb's funnel bosses since the sixty-second): the
// comb grown onto the carrier.
//
// The owner, with the fifty-fifth cut's comb in the body: the windows hold
// the heads nicely, but a thin object through the bore pushes a head out
// of position. His answer: a part on the carrier's own screw holes. The
// fifty-sixth cut gave that part four 0.4 mm leaves over each head that
// pressed it onto its PCB, and a sheet over the whole XIAO row as its
// beam. The owner, 2026-12-04, with the sixtieth cut: make it easier to
// print; for the cameras use the previous comb's mounting, updated with
// the measurements; the large rectangle is not needed, the comb on the
// legs already holds it in place and only makes mounting harder. So the
// leaves and the sheet are gone, and the heads are held as the printed
// comb held them.
//
// What it is. One PETG part in three bands:
//   - the feet: at each of the carrier's four screw holes a thin square
//     foot, the carrier's own short M2 screw through it with its head
//     proud, the head's and the driver's room open above it;
//   - the legs and the rails: four struts that climb from a root inboard
//     of each foot, angled in Z (45 degrees or more in both builds, so
//     they print without support). The top pair climb to the outer
//     blocks' tails, which run past the plate to Y bracketTailY1 for them
//     to land on, angled in plan as well (the top holes sit outboard of
//     the outer gaps between the module PCBs). The bottom pair climb
//     bracketLegReach up the carrier to a rail each: a bar 3 wide over the
//     XIAO row, 1.0 off the Sense boards' tops, in line with its outer
//     block, that runs up to the block's foot short of the module PCBs'
//     lower edges. Two rails where the sheet was;
//   - the plate: the fifty-fifth cut's comb, in its relief, carried by the
//     two outer blocks that stand in the outer gaps between the module
//     PCBs down onto the rails. Each window the gauge's 8.1 with four 0.3
//     crush ribs (T02's "fits perfectly"), the plain X+ and Y+ walls the
//     datum, the entry chamfer at the back. Updated with the owner's
//     caliper (the head is 2.0 tall over its PCB, the barrel above that):
//     the plate's back bracketBackAir off the module PCBs and its front
//     bracketTopAir under the relieved face, so the ribbed window is as
//     tall as the head's body allows and grips the body, never the barrel.
//     The printed comb's window was 2.8 tall but stood 1.3 of it round the
//     barrel. Round each window the printed comb's boss (sixty-second cut,
//     the owner: the bracket is missing the slope the comb has, to fit
//     nicely into the case): a square 45 degree frustum on the plate's
//     front whose flank lies along the pocket's own funnel, bracketSeatAir
//     inside it, its top bracketSeat deep in the funnel. The four bosses
//     lead the four heads into the four pockets as the carrier goes in.
//
// Z: head face = module PCB front + camHeadH (the owner's caliper, 2.0).
// The heads are held in plan by the ribs and in Z by the ribs' friction,
// as the printed comb held them; the leaves that pressed them are gone at
// the owner's word.
// Sixty-third cut (2026-12-08), the owner, with the sixty-second printed:
// make the bracket a bit thicker so it does not snap along the camera
// inserts as the heads go in. The plate was 1.7 thick with 4.0 beside each
// window. Its back is on the module PCBs and its outline is in the shell's
// relief, so it takes what is free: 0.3 of the 0.5 of air under the
// relieved face (2.0 thick) and 0.4 a side of the relief's 0.75 (4.4 beside
// a window). 29 % more section through a window. The ribs still end at the
// head's face; the windows, the bosses' tops and the shell are unchanged.
// Sixty-fourth cut (2026-12-08), the owner: clean the bracket up so there
// are no 90 degree angles, and make it nicer looking. Every outer edge is
// broken: a round in plan and a chamfer in Z (rounds in plan, chamfers in
// Z: both are faces in this print). The legs are hulls of those softened
// ends, the feet are round-cornered pads with a chamfered top, the plate's
// front and back edges are chamfered all round, and each rail widens into
// its block over a shoulder where it stepped square. Nothing that touches
// a head, the carrier or the shell moved: the windows, the ribs, the
// bosses, the bores, the feet's undersides and every Z level are as they
// were.
// The shell did not change. The plate rides in the forty-eighth cut's
// relief. The bosses do not seat the bracket on the shell as they seated
// the comb: a part screwed to the carrier and seated on the shell would
// fight itself, so they stand bracketSeatAir off the funnels' flanks and
// the carrier on the ledge stays the one Z datum. They are the lead-in.
// Print: feet down, the four feet on the bed, the legs climbing, the
// bosses narrowing upward (no overhang), the windows and the bores
// vertical holes; the rails' and the tails'
// undersides (3 mm wide, hidden over the XIAO row) and the plate's two
// ends on supports from the bed, the plate bridging between the blocks.
import { Manifold, box, rbox, cylZ, fuse } from "./lib.mjs";
import { P, Z, XY } from "./params.mjs";

export const BRACKET = (() => {
  const w = P.combWindow, m = P.combMargin, xs = P.cameraXs, ly = XY.lensY;
  const x0 = xs[0] - w / 2 - m, x1 = xs[xs.length - 1] + w / 2 + m;   // the comb's plate: its relief in the shell is drawn from this
  const y0 = ly - w / 2 - m, y1 = ly + w / 2 + m;
  const faceZ = Z.modulePcbFront + P.camHeadH;                 // the head's square front face, nominal; the barrel stands on it
  const plateZ0 = Z.modulePcbFront + P.bracketBackAir;         // the plate's back, off the module PCBs
  const plateZ1 = Z.lensFaceZ - P.bracketPlateAir;             // its front, under the relieved inner face (2.0 thick since the sixty-third cut)
  const ribZ1 = Math.min(plateZ1, faceZ);                      // the ribs end at the head's face: the plate stands past it round the barrel, the ribs do not
  const grip = ribZ1 - plateZ0 - P.combChamfer;                // the straight ribbed window, on the head's body
  const g = P.bracketPlateGrow;                                // the plate itself is this much wider than the comb's outline, inside the relief's clearance
  const px0 = x0 - g, px1 = x1 + g, py0 = y0 - g, py1 = y1 + g, plateClr = P.combReliefClr - g;
  const seatZ = Z.lensFaceZ + P.bracketSeat;                   // the boss's top, this deep in the pocket's funnel
  const pocket = P.camBody + 2 * (P.camHeadScatter + P.camCarrierLocate);   // the shell's pocket (S.headPocket; gated equal)
  const seatW = pocket + 2 * (P.camPocketLeadIn - P.bracketSeat) - 2 * P.bracketSeatAir;   // the boss's top: the funnel's width there, less the air
  const bossW = seatW + 2 * (seatZ - plateZ1);                 // 45 degrees down to the plate's front
  const railZ0 = Z.senseTop + P.bracketOverXiao;               // the rails over the XIAO row
  const railZ1 = Z.plateInner - P.bracketTopAir;               // and under the plate's inner face outside the relief
  const railY1 = ly - P.camModulePcb[1] / 2 - P.bracketBlockClr * 2;   // the rails end short of the module PCBs' lower edges, where the blocks begin
  const holes = P.bracketHoles.map((i) => P.carrierHoles[i]);
  const footZ1 = Z.carrierFront + P.bracketFootT;                                 // the feet's front: the short screw's head sits proud on it
  const screwMin = P.bracketFootT + P.carrierT + P.bracketScrewEngage;            // the screw: the foot, the carrier and its bite in the spacer
  const screwLen = P.bracketScrewStock.find((l) => l >= screwMin - 1e-9) ?? NaN;
  const screwEngage = screwLen - P.bracketFootT - P.carrierT;
  // the two outer blocks, in the outer gaps between neighbouring module PCBs, bracketBlockClr off each
  const gap = (i) => [xs[i] + P.camModulePcb[0] / 2 + P.bracketBlockClr, xs[i + 1] - P.camModulePcb[0] / 2 - P.bracketBlockClr];
  const blocks = [gap(0), gap(xs.length - 2)];
  const reliefY0 = y0 - P.combReliefClr;                       // the shell's relief begins here: outside it the inner face is Z.plateInner
  const tailY1 = P.bracketTailY1;                              // the blocks' tails run past the plate to here, the legs' landings
  // the legs: from a root box on the carrier inboard of each foot (the foot's own square is the screw head's and the driver's
  // room), climbing to the rails' height: the top pair to the outer blocks' tails, the bottom pair to their rails, in line
  // with the outer blocks; [root box, end box], the strut their hull
  const topY = Math.max(...holes.map(([, y]) => y)), xc = (xs[0] + xs[xs.length - 1]) / 2, post = P.bracketPost, legW = P.bracketLegW;
  const feet = holes.slice();
  const legs = [];
  for (const [hx, hy] of feet) {
    const side = hx < xc ? -1 : 1, top = hy === topY, [bx0, bx1] = blocks[side < 0 ? 0 : 1];
    let rx0, rx1;
    if (top) { const rx = hx - side * (post / 2 + P.bracketLegRootOff); rx0 = Math.min(rx, rx - side * legW); rx1 = Math.max(rx, rx - side * legW); }
    else { rx0 = side < 0 ? bx0 + 0.1 : bx1 - legW - 0.1; rx1 = rx0 + legW; }   // the bottom roots in line with the outer blocks, 0.1 inside their flanks (no coplanar seam in the mesh), so the rail runs straight into its block
    const reachY1 = hy + post / 2 + P.bracketLegReach;
    const end = top ? [bx0, tailY1 - P.bracketLegLand, railZ0, bx1, tailY1, railZ1]
      : [rx0, reachY1 - P.bracketLegLand, railZ0, rx1, reachY1, railZ1];
    legs.push({ name: `${top ? "top" : "bottom"} ${side < 0 ? "left" : "right"}`, root: [rx0, hy - post / 2 + 0.5, Z.carrierFront, rx1, hy + post / 2 - 0.5, footZ1 + P.bracketLegT], end,
      rail: top ? null : [rx0, reachY1 - P.bracketLegLand, railZ0, rx1, railY1 + 0.01, railZ1],
      foot: [Math.min(hx - post / 2, rx0 - 0.3), hy - post / 2, Z.carrierFront, Math.max(hx + post / 2, rx1 + 0.3), hy + post / 2, footZ1] });   // the foot runs from the hole's square to under the root and 0.3 past it (a land round the root, and no coincident seam): one piece
  }
  const railY0 = Math.min(...legs.filter((l) => l.rail).map((l) => l.rail[1]));
  // a leg's angle off the carrier: the hull's underside runs from the root's bottom to the FAR edge of the landing (the near
  // edge is inside the hull), over the plan gap between them. The print gate on the mesh is the authority; this is the report's number
  const angle = (l) => {
    const [rx0, ry0, rz0, rx1, ry1] = l.root, [ex0, ey0, ez0, ex1, ey1] = l.end;
    const dx = Math.max(0, ex0 - rx1, rx0 - ex1), dy = Math.max(0, ey1 - ry1, ry0 - ey0), dz = ez0 - rz0;
    return Math.atan2(dz, Math.hypot(dx, dy)) * 180 / Math.PI;
  };
  const legAngles = legs.map((l) => ({ name: l.name, deg: angle(l) }));
  return Object.freeze({ x0, x1, y0, y1, px0, px1, py0, py1, plateClr, ribZ1, faceZ, plateZ0, plateZ1, grip, seatZ, pocket, seatW, bossW, railZ0, railZ1, railY0, railY1, holes, feet, screwLen, screwEngage, footZ1, blocks, reliefY0, tailY1, legs, legAngles,
    w: x1 - x0, h: y1 - y0, windows: xs.map((x) => [x, ly]) });
})();

/** The crush ribs: two on the X- wall and two on the Y- wall of each window, the plain X+ and Y+ walls the datum. */
export function bracketRibs() {
  const B = BRACKET, w = P.combWindow, b = P.combRibBase, p = P.combRibProud;
  const zb = B.plateZ0 + P.combChamfer, zt = B.ribZ1;
  const ribs = [];
  for (const [x, y] of B.windows) {
    for (const f of P.combRibAt) {
      const ys = y - w / 2 + f * w, xs = x - w / 2 + f * w;
      ribs.push(Manifold.hull([
        box(x - w / 2 - 0.01, ys - b / 2, zb, x - w / 2 + 0.01, ys + b / 2, zt),
        box(x - w / 2 + p - 0.01, ys - 0.01, zb + p, x - w / 2 + p, ys + 0.01, zt),
      ]));
      ribs.push(Manifold.hull([
        box(xs - b / 2, y - w / 2 - 0.01, zb, xs + b / 2, y - w / 2 + 0.01, zt),
        box(xs - 0.01, y - w / 2 + p - 0.01, zb + p, xs + 0.01, y - w / 2 + p, zt),
      ]));
    }
  }
  return ribs;
}

// A box with its plan corners rounded and its top edges chamfered e; its
// bottom edges too unless it stands on the bed. The bottom chamfer is a
// tenth steeper than 45 degrees, so it is a face in print by a margin.
function soft(x0, y0, z0, x1, y1, z1, rr, e, bottom = true) {
  return Manifold.hull([
    rbox(x0 + e, y0 + e, z0, x1 - e, y1 - e, z1, Math.max(rr - e, 0.05)),
    rbox(x0, y0, z0 + (bottom ? e * 1.1 : 0), x1, y1, z1 - e, rr),
  ]);
}

export function buildBracket(withRibs = true) {
  const B = BRACKET, w = P.combWindow, r = P.camPocketCornerRelief, c = P.combChamfer;
  const e = P.bracketEdge, rr = P.bracketRound;
  const adds = [soft(B.px0, B.py0, B.plateZ0, B.px1, B.py1, B.plateZ1, P.combCornerR + P.bracketPlateGrow, P.bracketPlateEdge)];
  // the two outer blocks: from the rails' end, up into the plate between the module PCBs; only inside the relief's band do they rise past the rails' front
  for (const [bx0, bx1] of B.blocks) {
    // the block itself, past the plate to the tail's end where a top leg lands, is drawn with its rail's shoulder below: one hull
    // inside the relief's band it rises to the plate's front, its step a 45 degree ramp (a face in print)
    const yr = B.reliefY0 + P.bracketTopAir / 2;
    const rz = B.railZ0 + 2 * e, ri = 0.05;   // the ramp starts above the block's bottom chamfer and 0.05 inside its flanks: it would square the chamfer off, and a coincident flank leaves slivers
    adds.push(Manifold.hull([box(bx0 + ri, yr, rz, bx1 - ri, yr + 0.01, B.railZ1), box(bx0 + ri, yr + (B.plateZ1 - B.railZ1), rz, bx1 - ri, B.py1, B.plateZ1)]));
  }
  // the bosses: a square frustum round each window, from bossW at the plate's front to seatW at the seat, its flank along the funnel's
  for (const [x, y] of B.windows) adds.push(Manifold.hull([
    box(x - B.bossW / 2 + 0.05, y - B.bossW / 2 + 0.05, B.plateZ1 - 0.05, x + B.bossW / 2 - 0.05, y + B.bossW / 2 - 0.05, B.plateZ1),
    box(x - B.seatW / 2, y - B.seatW / 2, B.seatZ - 0.01, x + B.seatW / 2, y + B.seatW / 2, B.seatZ),
  ]));
  // the feet, square and thin, at the four holes, each running under its leg's root
  for (const l of B.legs) adds.push(soft(...l.foot, P.bracketFootRound, P.bracketPlateEdge, false));
  // the legs: climbing from their roots beside the feet to the rails' height; the bottom pair's rails on to their blocks
  for (const l of B.legs) {
    adds.push(Manifold.hull([soft(...l.root, rr, e, false), soft(...l.end, rr, e)]));
    if (l.rail) {
      const [x0, y0, z0, x1, , z1] = l.rail, s = P.bracketShoulder;
      const [bx0, bx1] = B.blocks[x0 < (B.px0 + B.px1) / 2 ? 0 : 1];
      // The rail ends inside a sleeve 0.05 larger than itself all round, and the sleeve and the block are one hull: the
      // rail widens into its block over a shoulder, and no two pieces share a face (faces that coincide leave slivers in the mesh).
      const k = 0.05;
      adds.push(soft(x0, y0 + 0.5, z0, x1, B.railY1 - 2 * s, z1, rr, e));
      adds.push(Manifold.hull([soft(x0 - k, B.railY1 - 3 * s, z0 - k, x1 + k, B.railY1 - s, z1 + k, rr, e), soft(bx0, B.railY1 - 0.01, z0, bx1, B.tailY1, z1, rr, e)]));
    }
  }
  const cuts = [];
  for (const [hx, hy] of B.feet) {
    cuts.push(cylZ(hx, hy, Z.carrierFront - 1, P.bracketBoreD / 2, P.bracketFootT + 2, 32));              // the short screw's way; its head sits proud on the foot
    cuts.push(cylZ(hx, hy, B.footZ1, P.bracketDriverD / 2, B.railZ1 - B.footZ1 + 1, 32));                 // the pan head's and the driver's room above the foot: nothing of the bracket crosses it
  }
  for (const [x, y] of B.windows) {
    cuts.push(box(x - w / 2, y - w / 2, B.plateZ0 - 1, x + w / 2, y + w / 2, B.seatZ + 1));   // through the plate and the boss
    for (const sx of [-1, 1]) for (const sy of [-1, 1]) cuts.push(cylZ(x + sx * w / 2, y + sy * w / 2, B.plateZ0 - 1, r, B.seatZ - B.plateZ0 + 2, 24));
    cuts.push(Manifold.hull([
      box(x - w / 2 - c, y - w / 2 - c, B.plateZ0 - 0.01, x + w / 2 + c, y + w / 2 + c, B.plateZ0),
      box(x - w / 2, y - w / 2, B.plateZ0 + c, x + w / 2, y + w / 2, B.plateZ0 + c + 0.01),
    ]));
  }
  const bare = fuse(adds).subtract(fuse(cuts));
  return withRibs ? bare.add(fuse(bracketRibs())) : bare;
}
