// The head bracket B03 (fifty-sixth cut, 2026-12-03; on all four holes with
// angled legs since the fifty-seventh): the comb grown onto the carrier.
// The owner, with the fifty-fifth cut's comb in the body: the windows hold
// the heads nicely, but a thin object through the bore pushes a head out of
// position; the heads are pressed into nothing. True by the numbers: the
// lens front stops 1.0 short of the pocket floor, the pocket is 9.0 round a
// 7.9 head, and the comb held the heads by its ribs' friction and itself by
// the funnels, nothing in Z. His answer: a part on the carrier's own screw
// holes, round the module PCBs, with a bar that holds the heads in position,
// negating the flex. Then (fifty-seventh): all four holes, for screw
// consistency; a thin part that screws down; four angled legs from it toward
// the cameras. This is that part.
//
// What it is. One PETG part in three bands:
//   - the rails: two thin rails flat on the carrier's front, one across the
//     two bottom holes (y 8.0) and one across the two top holes (y 62.8),
//     a boss at each hole; the carrier's own four M2 screws, short, hold
//     them down with their heads proud. One flat frame joining all four was
//     not possible: the XIAO row stands between the pairs, the ledge takes
//     the left margin and the USB window the right;
//   - the legs: four angled struts, one from each rail end, rising at 45
//     degrees or more to the blocks between cameras 1 and 2 and between 3
//     and 4. They are the only way up: a leg reaches the plate only through
//     the 6.5 mm gaps between the module PCBs, and the bottom legs climb
//     through the 4.2 mm gaps between the XIAO boards. A fifth, a plain
//     post from the top rail, carries the centre block;
//   - the plate: the comb's own plate, in its relief, on three blocks that
//     stand in the gaps between the module PCBs, with tails fore and aft
//     over the XIAO row for the legs to land on. Each window the gauge's
//     8.1 with four 0.3 crush ribs (T02's "fits perfectly"), the plain X+
//     and Y+ walls the datum, the entry chamfer at the back. And over each
//     window's four corners a leaf: a 0.4 mm strip that reaches in over the
//     head's corner, outside the barrel, its underside bracketPress below
//     the head's nominal face. The head is pressed down onto its module PCB
//     by four leaves; a head high on its flex deflects them, a head low
//     still meets them. The flex is out of the chain: the head's Z is its
//     PCB's, through the bracket's own screws to the carrier, the ledge's
//     datum.
//
// The shell did not change. The plate rides in the forty-eighth cut's
// relief, the leaves under the pockets' funnels; outside the relief nothing
// of the bracket rises past bracketTopAir under the plate's inner face.
//
// Z: head face = module PCB front + camHeadH (the owner's caliper, 2.0).
// Print: feet down. The two rails flat on the bed, the legs climbing, the
// windows vertical holes, the plate on top of its blocks: its back (hidden
// against the module PCBs) bridges between the blocks and takes supports
// from the bed under its two ends.
import { Manifold, box, rbox, cylZ, fuse } from "./lib.mjs";
import { P, Z, XY } from "./params.mjs";

export const BRACKET = (() => {
  const w = P.combWindow, m = P.combMargin, xs = P.cameraXs, ly = XY.lensY;
  const x0 = xs[0] - w / 2 - m, x1 = xs[xs.length - 1] + w / 2 + m;   // the comb's plate: its relief in the shell is drawn from this
  const y0 = ly - w / 2 - m, y1 = ly + w / 2 + m;
  const faceZ = Z.modulePcbFront + P.camHeadH;                 // the head's square front face, nominal
  const tongueZ0 = faceZ - P.bracketPress;                     // the leaves' undersides, this far below the face: the press
  const tongueZ1 = tongueZ0 + P.bracketTongueT;
  const plateZ0 = Z.modulePcbFront + P.bracketBackAir;         // the plate's back, off the module PCBs
  const plateZ1 = tongueZ0 - P.bracketTongueGap;               // its front, the leaves' gap under their free span
  const grip = plateZ1 - plateZ0 - P.combChamfer;              // the straight ribbed window
  const tailZ0 = Z.senseTop + P.bracketOverXiao;               // the blocks' tails over the XIAO row
  const tailZ1 = Z.plateInner - P.bracketTopAir;               // and under the plate's inner face
  const railZ0 = Z.carrierFront, railZ1 = railZ0 + P.bracketRailT;
  const holes = P.carrierHoles.map(([x, y]) => [x, y]);
  const hy = [...new Set(holes.map(([, y]) => y))].sort((a, b) => a - b);   // the two rows: bottom, top
  const railX = [Math.min(...holes.map(([x]) => x)) - P.bracketRailOut, Math.max(...holes.map(([x]) => x)) + P.bracketRailOut];
  const rails = [
    { y: [P.bracketRailBottom[0], P.bracketRailBottom[1]], hy: hy[0] },                            // the bottom rail, short of the J101/J103 connectors
    { y: [hy[1] - P.bracketBossW / 2, hy[1] + P.bracketBossW / 2], hy: hy[1] },                    // the top rail, round its holes
  ];
  // the blocks between neighbouring module PCBs, bracketBlockClr off each; their tails fore and aft
  const blocks = [];
  for (let i = 0; i + 1 < xs.length; i++) blocks.push([xs[i] + P.camModulePcb[0] / 2 + P.bracketBlockClr, xs[i + 1] - P.camModulePcb[0] / 2 - P.bracketBlockClr]);
  const tailY = [P.bracketTailY[0], P.bracketTailY[1]];
  const reliefY0 = y0 - P.combReliefClr, reliefY1 = y1 + P.combReliefClr;   // the shell's relief band: outside it the inner face is Z.plateInner
  // the legs: a root box on a rail, an end box on a block's tail, the strut their hull
  const legW = P.bracketLegW, legT = P.bracketLegT;
  const topXs = holes.filter(([, y]) => y === hy[1]).map(([x]) => x).sort((a, b) => a - b);
  const legs = [];
  for (const [bi, side] of [[0, -1], [blocks.length - 1, 1]]) {
    const [bx0, bx1] = blocks[bi], bxc = (bx0 + bx1) / 2;
    // the bottom leg: straight up its XIAO gap in plan. Its foot is a tab of the bottom rail run up the bare carrier
    // to bracketLegFoot (under the XIAO row's lower edge), so the climb to the tail's near end is short and steep
    legs.push({ name: `bottom ${side < 0 ? "left" : "right"}`, foot: [bxc - legW / 2, rails[0].y[0] + 0.5, railZ0, bxc + legW / 2, P.bracketLegFoot, railZ1],
      root: [bxc - legW / 2, P.bracketLegFoot - legT, railZ0, bxc + legW / 2, P.bracketLegFoot, railZ1 + legT], end: [bxc - legW / 2, tailY[0], tailZ0, bxc + legW / 2, tailY[0] + P.bracketLegLand, tailZ1] });   // the end as narrow as the leg: the strut passes the XIAO boards' corners on its way up
    // the top leg: from the top rail inboard of its hole's boss (the pan head and the driver keep their room outboard), angled in across the top margin to the tail's far end
    const hx = side < 0 ? topXs[0] : topXs[topXs.length - 1];
    const rx = hx - side * (P.bracketBossW / 2 + P.bracketLegRootOff);
    legs.push({ name: `top ${side < 0 ? "left" : "right"}`, root: [Math.min(rx, rx - side * legW), rails[1].y[0] + 0.5, railZ0, Math.max(rx, rx - side * legW), rails[1].y[1] - 0.5, railZ1 + legT], end: [bx0, tailY[1] - P.bracketLegLand, tailZ0, bx1, tailY[1], tailZ1] });
  }
  // the angle each leg's underside makes with the carrier (the face that prints as an overhang): the hull's lower face runs
  // from the root's bottom edge to the FAR bottom edge of the landing (the near edge is inside the hull), so the run is the
  // plan gap plus the landing's depth; the print gate on the mesh is the authority, this is the number in the report
  const angle = (l) => {
    const [rx0, ry0, rz0, rx1, ry1] = l.root, [ex0, ey0, ez0, ex1, ey1] = l.end;
    const dx = Math.max(0, ex0 - rx1, rx0 - ex1), dy = Math.max(0, ey1 - ry1, ry0 - ey0), dz = ez0 - rz0;
    return Math.atan2(dz, Math.hypot(dx, dy)) * 180 / Math.PI;
  };
  const legAngles = legs.map((l) => ({ name: l.name, deg: angle(l) }));
  const screwMin = P.bracketRailT + P.carrierT + P.bracketScrewEngage;
  const screwLen = P.bracketScrewStock.find((l) => l >= screwMin - 1e-9) ?? NaN;
  const screwEngage = screwLen - P.bracketRailT - P.carrierT;
  const mid = blocks[Math.floor(blocks.length / 2)], mx = (mid[0] + mid[1]) / 2;
  // the centre post: a slab standing on the carrier from the top rail to under the centre block's tail
  const post = [mx - P.bracketPostW / 2, P.bracketPostY0, railZ0, mx + P.bracketPostW / 2, rails[1].y[1] - 0.5, tailZ0 + 0.01];
  return Object.freeze({ x0, x1, y0, y1, faceZ, tongueZ0, tongueZ1, plateZ0, plateZ1, grip, tailZ0, tailZ1, railZ0, railZ1, railX, rails, holes, blocks, tailY, reliefY0, reliefY1, legs, legAngles, post, screwLen, screwEngage,
    w: x1 - x0, h: y1 - y0, windows: xs.map((x) => [x, ly]) });
})();

/** The crush ribs: two on the X- wall and two on the Y- wall of each window, the plain X+ and Y+ walls the datum. */
export function bracketRibs() {
  const B = BRACKET, w = P.combWindow, b = P.combRibBase, p = P.combRibProud;
  const zb = B.plateZ0 + P.combChamfer, zt = B.plateZ1;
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

/** One leaf per window corner: a strip along the diagonal from the tip radius to the root, the root a block down onto the plate. */
function tongueAt(x, y, sx, sy, free = true) {
  const t0 = BRACKET.tongueZ0, t1 = BRACKET.tongueZ1, tip = P.bracketTongueTip, root = P.bracketTongueRoot, rw = P.bracketTongueRootW, hw = P.bracketTongueW / 2;
  const parts = [box(root - 0.01, -hw, BRACKET.plateZ1 - 0.01, root + rw, hw, t1)];   // the root block, on the plate's front
  if (free) parts.push(box(tip, -hw, t0, root + 0.01, hw, t1));                       // the free span
  const deg = Math.atan2(sy, sx) * 180 / Math.PI;
  return fuse(parts).rotate([0, 0, deg]).translate([x, y, 0]);
}
export function bracketTongues(free = true) {
  const out = [];
  for (const [x, y] of BRACKET.windows) for (const sx of [-1, 1]) for (const sy of [-1, 1]) out.push(tongueAt(x, y, sx, sy, free));
  return out;
}

/** The free spans bent: a cantilever's shape, the tip lifted d, in n radial
 * steps each lifted by the shape at its tip end (the outer bound). For the
 * gate that keeps a bent leaf out of the funnel's flank. */
export function bracketTonguesBent(d, n = 6) {
  const t0 = BRACKET.tongueZ0, t1 = BRACKET.tongueZ1, tip = P.bracketTongueTip, root = P.bracketTongueRoot, hw = P.bracketTongueW / 2, L = root - tip;
  const shape = (xi) => (3 * xi * xi - xi ** 3) / 2;   // xi from the root, 0..1
  const out = [];
  for (const [x, y] of BRACKET.windows) for (const sx of [-1, 1]) for (const sy of [-1, 1]) {
    const deg = Math.atan2(sy, sx) * 180 / Math.PI, segs = [];
    for (let i = 0; i < n; i++) {
      const r0 = tip + (L * i) / n, r1 = tip + (L * (i + 1)) / n;         // from the tip outward
      const lift = d * shape(1 - (r0 - tip) / L);                        // the shape at the segment's inner (tip-side) end
      segs.push(box(r0 - 0.01, -hw, t0 + lift, r1 + 0.01, hw, t1 + lift));
    }
    out.push(fuse(segs).rotate([0, 0, deg]).translate([x, y, 0]));
  }
  return out;
}

/** The four legs and the centre post, as solids. */
export function bracketLegs() {
  const B = BRACKET;
  const out = B.legs.map((l) => Manifold.hull([box(...l.root), box(...l.end)]));
  for (const l of B.legs) if (l.foot) out.push(box(...l.foot));
  out.push(box(...B.post));
  return out;
}

export function buildBracket(withRibs = true) {
  const B = BRACKET, w = P.combWindow, r = P.camPocketCornerRelief, c = P.combChamfer;
  const adds = [rbox(B.x0, B.y0, B.plateZ0, B.x1, B.y1, B.plateZ1, P.combCornerR)];
  // the rails on the carrier's front, a boss round each hole
  for (const rail of B.rails) {
    adds.push(box(B.railX[0], rail.y[0], B.railZ0, B.railX[1], rail.y[1], B.railZ1));
    for (const [hx, hy] of B.holes) if (hy === rail.hy) adds.push(rbox(hx - P.bracketBossW / 2, hy - P.bracketBossW / 2, B.railZ0, hx + P.bracketBossW / 2, hy + P.bracketBossW / 2, B.railZ1, 1.5));
  }
  // the blocks: tails over the XIAO row fore and aft, and inside the relief's band up to the plate's front, a 45 degree ramp at each step
  for (const [bx0, bx1] of B.blocks) {
    adds.push(box(bx0, B.tailY[0], B.tailZ0, bx1, B.tailY[1], B.tailZ1));
    const ya = B.reliefY0 + P.bracketTopAir / 2, yb = B.reliefY1 - P.bracketTopAir / 2, step = B.plateZ1 - B.tailZ1;
    adds.push(Manifold.hull([box(bx0, ya, B.tailZ0, bx1, ya + 0.01, B.tailZ1), box(bx0, ya + step, B.tailZ0, bx1, yb - step, B.plateZ1), box(bx0, yb - 0.01, B.tailZ0, bx1, yb, B.tailZ1)]));
  }
  adds.push(...bracketLegs());
  const cuts = [];
  for (const [hx, hy] of B.holes) {
    cuts.push(cylZ(hx, hy, B.railZ0 - 1, P.bracketBoreD / 2, P.bracketRailT + 2, 32));   // the screw's way; its head sits proud on the boss
    cuts.push(cylZ(hx, hy, B.railZ1, P.carrierHead[0] / 2 + 0.6, 20, 32));               // the pan head's and the driver's room above the boss: nothing of the bracket crosses it
  }
  for (const [x, y] of B.windows) {
    cuts.push(box(x - w / 2, y - w / 2, B.plateZ0 - 1, x + w / 2, y + w / 2, B.plateZ1 + 1));
    for (const sx of [-1, 1]) for (const sy of [-1, 1]) cuts.push(cylZ(x + sx * w / 2, y + sy * w / 2, B.plateZ0 - 1, r, B.plateZ1 - B.plateZ0 + 2, 24));
    cuts.push(Manifold.hull([
      box(x - w / 2 - c, y - w / 2 - c, B.plateZ0 - 0.01, x + w / 2 + c, y + w / 2 + c, B.plateZ0),
      box(x - w / 2, y - w / 2, B.plateZ0 + c, x + w / 2, y + w / 2, B.plateZ0 + c + 0.01),
    ]));
    // the recess under each leaf's free span, so the leaf is its own layer and can bend
    for (const sx of [-1, 1]) for (const sy of [-1, 1]) {
      const deg = Math.atan2(sy, sx) * 180 / Math.PI, hw = P.bracketTongueW / 2 + 0.3;
      cuts.push(box(w / 2 - 0.5, -hw, B.plateZ1 - P.bracketTongueGap, P.bracketTongueRoot + 0.01, hw, B.plateZ1 + 1).rotate([0, 0, deg]).translate([x, y, 0]));
    }
  }
  const bare = fuse(adds).subtract(fuse(cuts)).add(fuse(bracketTongues()));
  return withRibs ? bare.add(fuse(bracketRibs())) : bare;
}
