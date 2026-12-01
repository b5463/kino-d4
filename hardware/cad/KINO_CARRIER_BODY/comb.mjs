// The head comb B03 (forty-eighth cut, 2026-11-30): a flat PETG plate that
// lies on the four camera module PCBs with a window round each head at the
// gauge's fit, so the four heads are square and at pitch before the carrier
// goes into the shell. Each head hangs on its flex and nothing on the board
// locates it; on the first printed shell the four would not find their
// pockets, 26 mm inside the cavity where no finger reaches. With the comb
// on, the heads are set in the hand in the open, and the shell's funnels
// take the set as one.
//
// Z: the comb's back lies on the module PCBs' front faces (Z.modulePcbFront)
// and its front stops lensFloorGap under the plate's relieved inner face
// (Z.lensFaceZ): the shell's plate is cut back combRelief over the comb's
// footprint, so the comb costs the depth chain nothing. The heads stand
// through it into their clearance pockets.
// Print: front face on the bed, the window chamfers up. No mark (a B part).
import { Manifold, box, rbox, cylZ, fuse } from "./lib.mjs";
import { P, Z, XY } from "./params.mjs";

export const COMB = (() => {
  const w = P.combWindow, m = P.combMargin, xs = P.cameraXs, ly = XY.lensY;
  const x0 = xs[0] - w / 2 - m, x1 = xs[xs.length - 1] + w / 2 + m;
  const y0 = ly - w / 2 - m, y1 = ly + w / 2 + m;
  const z0 = Z.modulePcbFront, z1 = z0 + P.combT;
  return Object.freeze({ x0, x1, y0, y1, z0, z1, w: x1 - x0, h: y1 - y0, windows: xs.map((x) => [x, ly]) });
})();

export function buildComb() {
  const C = COMB, w = P.combWindow, r = P.camPocketCornerRelief, c = P.combChamfer;
  // The plate. No bed chamfer: its front meets nothing (1.0 of air in the
  // plate's relief) and the slicer's elephant-foot compensation is enough.
  const plate = rbox(C.x0, C.y0, C.z0, C.x1, C.y1, C.z1, P.combCornerR);
  const cuts = [];
  for (const [x, y] of C.windows) {
    cuts.push(box(x - w / 2, y - w / 2, C.z0 - 1, x + w / 2, y + w / 2, C.z1 + 1));
    for (const sx of [-1, 1]) for (const sy of [-1, 1]) cuts.push(cylZ(x + sx * w / 2, y + sy * w / 2, C.z0 - 1, r, P.combT + 2, 24));   // the printed inside corner has its own radius; the gauge's pockets have these too
    // the entry chamfer on the back, a 45 degree frustum from w + 2c at the back face to w at depth c
    cuts.push(Manifold.hull([
      box(x - w / 2 - c, y - w / 2 - c, C.z0 - 0.01, x + w / 2 + c, y + w / 2 + c, C.z0),
      box(x - w / 2, y - w / 2, C.z0 + c, x + w / 2, y + w / 2, C.z0 + c + 0.01),
    ]));
  }
  return plate.subtract(fuse(cuts));
}
