// The head bracket B03 (fifty-sixth cut, 2026-12-03; on all four holes with
// angled legs since the fifty-eighth, the legs climbing from thin feet
// since the fifty-ninth): the comb grown onto the carrier. The owner, with the fifty-fifth cut's comb in the body: the
// windows hold the heads nicely, but a thin object through the bore pushes
// a head out of position; the heads are pressed into nothing. True by the
// numbers: the lens front stops 1.0 short of the pocket floor, the pocket
// is 9.0 round a 7.9 head, and the comb held the heads by its ribs'
// friction and itself by the funnels, nothing in Z. His answer: a part on
// the carrier's own screw holes, round the module PCBs, with a bar that
// holds the heads in position, negating the flex. This is that part.
//
// What it is. One PETG part in three bands:
//   - the posts: two square posts standing on the carrier's front at its
//     two bottom screw holes (the carrier's own M2 screws, one size longer,
//     go through them into the spacers), the pan head sunk in a counterbore
//     a driver reaches from the front. They carry the sheet;
//   - the feet: at the two top holes a thin square foot (fifty-ninth cut,
//     the owner: the bracket is too tall, make the legs angled; the
//     fifty-eighth's posts there stood 23 mm), the carrier's own short M2
//     screw through it with its head proud, the head's and the driver's
//     room kept clear above it;
//   - the sheet: a slab over the XIAO row from the bottom posts up to just
//     short of the module PCBs' lower edges, 1.0 off the Sense boards' tops
//     and 0.5 off the plate's inner face. It is the beam that makes the
//     part stiff from post to post;
//   - the legs: two struts that climb from a root inboard of each foot up
//     to the outer blocks' tails, which run past the plate to Y
//     bracketTailY1 for them to land on. Angled in Z (45 degrees or more
//     in both builds, so they print without support) and in plan (the top
//     holes sit outboard of the outer gaps between the module PCBs), clear
//     of the module PCBs' corners and the links;
//   - the plate: the comb's own plate, in its relief, carried by three
//     blocks that stand in the gaps between the module PCBs down onto the
//     sheet. Each window the gauge's 8.1 with four 0.3 crush ribs (T02's
//     "fits perfectly"), the plain X+ and Y+ walls the datum, the entry
//     chamfer at the back. And over each window's four corners a tongue:
//     a 0.4 mm leaf that reaches in over the head's corner, outside the
//     barrel, its underside bracketPress below the head's nominal face.
//     The head is pressed down onto its module PCB by four leaves; a head
//     high on its flex deflects them, a head low still meets them. The
//     flex is out of the chain: the head's Z is its PCB's, through the
//     bracket's own screws to the carrier, the ledge's datum.
//
// The shell did not change. The plate rides in the forty-eighth cut's
// relief, the tongues under the pockets' funnels, and the bosses that
// seated the comb on the funnels are gone: a part screwed to the carrier
// and seated on the shell would fight itself.
//
// Z: head face = module PCB front + camHeadH (the owner's caliper, 2.0).
// Print: feet down, the two posts and the two feet on the bed, the legs
// climbing, the windows and the bores vertical holes, the counterbores
// open upward; the sheet's back and the tails' undersides (hidden against
// the XIAO row) on supports from the bed, the plate bridging between the
// blocks. It stood on its bottom edge until the fifty-eighth cut.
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
  const sheetZ0 = Z.senseTop + P.bracketOverXiao;              // the sheet over the XIAO row
  const sheetZ1 = Z.plateInner - P.bracketTopAir;              // and under the plate's inner face
  const sheetY0 = P.bracketSheetY0, sheetY1 = ly - P.camModulePcb[1] / 2 - P.bracketBlockClr * 2;   // the sheet's top edge short of the module PCBs' lower edges
  const holes = P.bracketHoles.map((i) => P.carrierHoles[i]);
  const seatZ = sheetZ1 - P.bracketCboreDepth;                 // the pan head's seat under the sheet's front
  const screwMin = seatZ - Z.carrierFront + P.carrierT + P.bracketScrewEngage;   // the screw: the post, the carrier and its bite in the spacer
  const screwLen = P.bracketScrewStock.find((l) => l >= screwMin - 1e-9) ?? NaN;
  const screwEngage = screwLen - (seatZ - Z.carrierFront + P.carrierT);
  const footZ1 = Z.carrierFront + P.bracketFootT;                                 // the top feet's front: the short screw's head sits proud on it
  const topScrewMin = P.bracketFootT + P.carrierT + P.bracketScrewEngage;
  const topScrewLen = P.bracketScrewStock.find((l) => l >= topScrewMin - 1e-9) ?? NaN;
  const topScrewEngage = topScrewLen - P.bracketFootT - P.carrierT;
  // the blocks between neighbouring module PCBs, bracketBlockClr off each
  const blocks = [];
  for (let i = 0; i + 1 < xs.length; i++) blocks.push([xs[i] + P.camModulePcb[0] / 2 + P.bracketBlockClr, xs[i + 1] - P.camModulePcb[0] / 2 - P.bracketBlockClr]);
  const reliefY0 = y0 - P.combReliefClr;                       // the shell's relief begins here: outside it the inner face is Z.plateInner
  const tailY1 = P.bracketTailY1;                              // the blocks' tails run past the plate to here, the legs' landings
  // the legs: from a root box on the carrier inboard of each top foot (the foot's own square is the screw head's and the
  // driver's room), climbing to the outer block's tail at the sheet's height; [root box, end box], the strut their hull
  const topY = Math.max(...holes.map(([, y]) => y)), xc = (xs[0] + xs[xs.length - 1]) / 2, post = P.bracketPost;
  const feet = holes.filter(([, y]) => y === topY), posts = holes.filter(([, y]) => y !== topY);
  const legs = [];
  for (const [hx, hy] of feet) {
    const side = hx < xc ? -1 : 1, [bx0, bx1] = blocks[side < 0 ? 0 : blocks.length - 1];
    const rx = hx - side * (post / 2 + P.bracketLegRootOff), legW = P.bracketLegW;
    legs.push({ name: `top ${side < 0 ? "left" : "right"}`, root: [Math.min(rx, rx - side * legW), hy - post / 2 + 0.5, Z.carrierFront, Math.max(rx, rx - side * legW), hy + post / 2 - 0.5, footZ1 + P.bracketLegT], end: [bx0, tailY1 - P.bracketLegLand, sheetZ0, bx1, tailY1, sheetZ1],
      foot: [Math.min(hx - post / 2, rx - side * legW), hy - post / 2, Z.carrierFront, Math.max(hx + post / 2, rx - side * legW), hy + post / 2, footZ1] });   // the foot runs from the hole's square to under the root: one piece
  }
  // a leg's angle off the carrier: the hull's underside runs from the root's bottom to the FAR edge of the landing (the near
  // edge is inside the hull), over the plan gap between them. The print gate on the mesh is the authority; this is the report's number
  const angle = (l) => {
    const [rx0, ry0, rz0, rx1, ry1] = l.root, [ex0, ey0, ez0, ex1, ey1] = l.end;
    const dx = Math.max(0, ex0 - rx1, rx0 - ex1), dy = Math.max(0, ey1 - ry1, ry0 - ey0), dz = ez0 - rz0;
    return Math.atan2(dz, Math.hypot(dx, dy)) * 180 / Math.PI;
  };
  const legAngles = legs.map((l) => ({ name: l.name, deg: angle(l) }));
  return Object.freeze({ x0, x1, y0, y1, faceZ, tongueZ0, tongueZ1, plateZ0, plateZ1, grip, sheetZ0, sheetZ1, sheetY0, sheetY1, holes, posts, feet, seatZ, screwLen, screwEngage, footZ1, topScrewLen, topScrewEngage, blocks, reliefY0, tailY1, legs, legAngles,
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

export function buildBracket(withRibs = true) {
  const B = BRACKET, w = P.combWindow, r = P.camPocketCornerRelief, c = P.combChamfer, post = P.bracketPost;
  const adds = [rbox(B.x0, B.y0, B.plateZ0, B.x1, B.y1, B.plateZ1, P.combCornerR)];
  // the sheet over the XIAO row, from the posts' feet to short of the module PCBs
  adds.push(box(B.x0, B.sheetY0, B.sheetZ0, B.x1, B.sheetY1, B.sheetZ1));
  // the blocks: on the sheet, up into the plate between the module PCBs; only inside the relief's band do they rise past the sheet's front
  for (const [bx0, bx1] of B.blocks) {
    adds.push(box(bx0, B.sheetY1 - 0.01, B.sheetZ0, bx1, B.tailY1, B.sheetZ1));   // past the plate to the tail's end, where a leg lands
    // inside the relief's band it rises to the plate's front, its step a 45 degree ramp (a face in print)
    const yr = B.reliefY0 + P.bracketTopAir / 2;
    adds.push(Manifold.hull([box(bx0, yr, B.sheetZ0, bx1, yr + 0.01, B.sheetZ1), box(bx0, yr + (B.plateZ1 - B.sheetZ1), B.sheetZ0, bx1, B.y1, B.plateZ1)]));
  }
  // the posts, square, from the carrier's front up into the sheet
  for (const [hx, hy] of B.posts) adds.push(box(hx - post / 2, hy - post / 2, Z.carrierFront, hx + post / 2, hy + post / 2, B.sheetZ0 + 0.01));
  // the feet, square and thin, at the top holes
  for (const l of B.legs) adds.push(rbox(...l.foot, 1.5));
  // the legs: climbing from their roots beside the feet to the outer blocks' tails
  for (const l of B.legs) adds.push(Manifold.hull([box(...l.root), box(...l.end)]));
  const cuts = [];
  for (const [hx, hy] of B.posts) {
    cuts.push(cylZ(hx, hy, Z.carrierFront - 1, P.bracketBoreD / 2, B.sheetZ1 - Z.carrierFront + 2, 32));   // the screw's way
    cuts.push(cylZ(hx, hy, B.seatZ, P.bracketCboreD / 2, B.sheetZ1 - B.seatZ + 1, 32));                    // the pan head's counterbore, open to the front for the driver
  }
  for (const [hx, hy] of B.feet) {
    cuts.push(cylZ(hx, hy, Z.carrierFront - 1, P.bracketBoreD / 2, P.bracketFootT + 2, 32));              // the short screw's way; its head sits proud on the foot
    cuts.push(cylZ(hx, hy, B.footZ1, P.carrierHead[0] / 2 + 0.6, 20, 32));                                 // the pan head's and the driver's room above the foot: nothing of the leg crosses it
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
