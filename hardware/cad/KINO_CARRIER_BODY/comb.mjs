// The head comb B03 (forty-eighth cut, 2026-11-30; seated and gripping
// since the fifty-fifth, 2026-12-03): a PETG plate round the four camera
// heads that sets the four square and at pitch before the carrier goes
// into the shell, and then locates that set to the shell itself.
//
// Each head hangs on its flex and nothing on the board locates it (the
// owner's photo); on the first printed shell the four would not find their
// pockets, 26 mm inside the cavity where no finger reaches. The forty-
// eighth cut's comb lay on the module PCBs with 0.1 a side round each head
// and floated 0.75 a side in its relief: it gathered the heads but held
// them to nothing (the owner, 2026-12-03: "more firm in the body ... and
// tighter held on the cameras, because even the slightest misalignment
// might fuck up the wiggle"). Now:
//
// The heads to the comb. Each window is the gauge's 8.1 with two 0.3 crush
// ribs on two of its walls (T02, 2026-11-21: "the 8.1 pocket with 0.3 ribs
// on two walls fits perfectly"): the ribs push the head against the two
// plain walls, which are the datum, and the window is 2.8 tall (the plate
// and the boss), so a head cannot tilt in it.
//
// The comb to the shell, with the shell unchanged. Round each window a
// square 45 degree boss stands on the comb's front and seats in that
// pocket's own funnel, the shell's existing 1.2 mm lead-in: the boss's
// flank lies on the funnel's, and the four bosses on the four funnels
// centre the comb on the four pockets, which are the four bores, in plan,
// in Z and in rotation. The jig's cones on the cells, the same idea. The
// plate stays 82 x 16, so the plate's relief, drawn from it, is as it was.
//
// Z: the comb's plate stops combSeatAir short of the relieved inner face
// and its back combSeatAir off the module PCBs, nominal: seated, it holds
// the carrier off the ledge by nothing. The heads stand through it into
// the funnel zone of their pockets as before.
// Print: back face on the bed, the bosses up (they narrow upward, no
// overhang), the window chamfers at the bed. No mark (a B part).
import { Manifold, box, rbox, cylZ, fuse } from "./lib.mjs";
import { P, Z, XY } from "./params.mjs";

export const COMB = (() => {
  const w = P.combWindow, m = P.combMargin, xs = P.cameraXs, ly = XY.lensY;
  const x0 = xs[0] - w / 2 - m, x1 = xs[xs.length - 1] + w / 2 + m;
  const y0 = ly - w / 2 - m, y1 = ly + w / 2 + m;
  const z1 = Z.lensFaceZ - P.combSeatAir;                      // the plate's front, short of the relieved face
  const z0 = z1 - P.combT;                                      // its back, over the module PCBs
  const seatZ = Z.lensFaceZ + P.combSeat;                       // the boss's top, this deep in the funnel
  const pocket = P.camBody + 2 * (P.camHeadScatter + P.camCarrierLocate);   // the shell's pocket (S.headPocket; gated equal)
  const seatW = pocket + 2 * (P.camPocketLeadIn - P.combSeat);  // the funnel's width at the seat
  const bossW = seatW + 2 * (seatZ - z1);                       // 45 degrees down to the plate's front
  const grip = seatZ - z0 - P.combChamfer;                      // the straight window, ribs along it
  return Object.freeze({ x0, x1, y0, y1, z0, z1, seatZ, pocket, seatW, bossW, grip, w: x1 - x0, h: y1 - y0, windows: xs.map((x) => [x, ly]) });
})();

/** The crush ribs: two on the X- wall and two on the Y- wall of each window, the plain X+ and Y+ walls the datum. */
export function combRibs() {
  const C = COMB, w = P.combWindow, b = P.combRibBase, p = P.combRibProud;
  const zb = C.z0 + P.combChamfer, zt = C.seatZ;
  const ribs = [];
  for (const [x, y] of C.windows) {
    for (const f of P.combRibAt) {
      const ys = y - w / 2 + f * w, xs = x - w / 2 + f * w;
      // On the X- wall: the base b wide along the wall, the tip p into the window, a 45 degree lead at the back end.
      ribs.push(Manifold.hull([
        box(x - w / 2 - 0.01, ys - b / 2, zb, x - w / 2 + 0.01, ys + b / 2, zt),
        box(x - w / 2 + p - 0.01, ys - 0.01, zb + p, x - w / 2 + p, ys + 0.01, zt),
      ]));
      // On the Y- wall.
      ribs.push(Manifold.hull([
        box(xs - b / 2, y - w / 2 - 0.01, zb, xs + b / 2, y - w / 2 + 0.01, zt),
        box(xs - 0.01, y - w / 2 + p - 0.01, zb + p, xs + 0.01, y - w / 2 + p, zt),
      ]));
    }
  }
  return ribs;
}

export function buildComb(withRibs = true) {
  const C = COMB, w = P.combWindow, r = P.camPocketCornerRelief, c = P.combChamfer;
  const adds = [rbox(C.x0, C.y0, C.z0, C.x1, C.y1, C.z1, P.combCornerR)];
  const cuts = [];
  for (const [x, y] of C.windows) {
    // The boss: a square frustum from bossW at the plate's front to seatW at the seat, its flank the funnel's.
    adds.push(Manifold.hull([
      box(x - C.bossW / 2, y - C.bossW / 2, C.z1 - 0.01, x + C.bossW / 2, y + C.bossW / 2, C.z1),
      box(x - C.seatW / 2, y - C.seatW / 2, C.seatZ - 0.01, x + C.seatW / 2, y + C.seatW / 2, C.seatZ),
    ]));
    cuts.push(box(x - w / 2, y - w / 2, C.z0 - 1, x + w / 2, y + w / 2, C.seatZ + 1));
    for (const sx of [-1, 1]) for (const sy of [-1, 1]) cuts.push(cylZ(x + sx * w / 2, y + sy * w / 2, C.z0 - 1, r, C.seatZ - C.z0 + 2, 24));   // the printed inside corner has its own radius; the gauge's pockets have these too
    // the entry chamfer on the back, a 45 degree frustum from w + 2c at the back face to w at depth c
    cuts.push(Manifold.hull([
      box(x - w / 2 - c, y - w / 2 - c, C.z0 - 0.01, x + w / 2 + c, y + w / 2 + c, C.z0),
      box(x - w / 2, y - w / 2, C.z0 + c, x + w / 2, y + w / 2, C.z0 + c + 0.01),
    ]));
  }
  const bare = fuse(adds).subtract(fuse(cuts));
  return withRibs ? bare.add(fuse(combRibs())) : bare;
}
