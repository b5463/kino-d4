// B04, the face's keys: how the face is held to the shell with nothing but
// print (thirty-seventh cut; the owner: "completely 3d printable", no
// heat-set inserts). A dovetail channel is cut into the shell plate's front
// and a matching one into the face's back, lined up across the joint; a
// printed key with a double dovetail section (an hourglass) slides into the
// pair from a side edge and locks them together, the face held flat along
// the key's whole length. A square head at the key's end seats in a pocket
// that spans both parts, so the face cannot slide along the keys either; two
// crush ribs on the head hold the key in. Nothing bends.
//
// Both joint faces are the bed faces of their prints (the plate's front, the
// face's back), so everything here is a recess in them: the channels' and
// pockets' ceilings are short bridges (3.6 and 4.4 mm), their flanks 45
// degrees. Body frame: X right, Y up, Z toward the front; the joint at Z
// plateFront.
import { Manifold, CrossSection, box, fuse, status } from "./lib.mjs";
import { P, Z, XY } from "./params.mjs";

export const KEYS = (() => {
  const jp = Z.plateFront, [ox0, , ox1] = XY.outer, fx0 = ox0 + P.faceInset, fx1 = ox1 - P.faceInset;
  const [w0, d, c] = [P.faceKeyWaist, P.faceKeyDepth, P.faceKeyClr], [hw, hl] = P.faceKeyHead;
  const keys = P.faceKeys.map(([y, from, to], i) => {
    const left = from < 0;
    const edge = left ? fx0 : fx1;                     // the key's end, flush with the face's edge in the reveal
    const blind = to;                                  // the channel's closed end
    const [x0, x1] = left ? [ox0 - 1, blind] : [blind, ox1 + 1];   // the channel, open at the shell's side
    const head = left ? [ox0 - 1, edge + hl] : [edge - hl, ox1 + 1];
    const keyX = left ? [edge, blind - 0.2] : [blind + 0.2, edge];
    const keyHead = left ? [edge, edge + hl - 0.1] : [edge - hl + 0.1, edge];
    return Object.freeze({ i, y, left, edge, blind, x0, x1, head, keyX, keyHead, len: Math.abs(keyX[1] - keyX[0]) });
  });
  return Object.freeze({ jp, w0, d, c, hw, hl, keys });
})();

// A trapezoid prism along X: width wa at za, wb at zb, centred on y.
const trap = (x0, x1, y, za, wa, zb, wb) => Manifold.hull([
  box(x0, y - wa / 2, Math.min(za, za + 0.01), x1, y + wa / 2, Math.max(za, za + 0.01)),
  box(x0, y - wb / 2, Math.min(zb, zb - 0.01), x1, y + wb / 2, Math.max(zb, zb - 0.01)),
]);

// What the shell (side -1, below the joint) or the face (side +1, above it)
// loses for each key: the channel flaring away from the joint, and the
// head's pocket at the edge.
export function keyCuts(side) {
  const K = KEYS, jp = K.jp, out = [];
  for (const k of K.keys) {
    const ws = K.w0 + 2 * K.c;
    out.push(trap(k.x0, k.x1, k.y, jp - side * 0.01, ws, jp + side * K.d, ws + 2 * K.d));
    out.push(box(k.head[0], k.y - K.hw / 2 - 0.05, Math.min(jp, jp + side * K.d), k.head[1], k.y + K.hw / 2 + 0.05, Math.max(jp, jp + side * K.d)));
  }
  return out;
}

// One key in the body frame, home: the hourglass bar, the head, and two
// crush ribs on the head's sides.
export function keyHome(k) {
  const K = KEYS, jp = K.jp, t = K.d - K.c, [x0, x1] = [Math.min(...k.keyX), Math.max(...k.keyX)];
  // the hourglass as one outline in (Y, Z) extruded along X: the upper
  // flanks a hair under 45, since they face down in print
  const wl = K.w0 + 2 * t, wu = K.w0 + 2 * (t - 0.04), w = K.w0;
  const sec = new CrossSection([[[-wl / 2, -t], [wl / 2, -t], [w / 2, 0], [wu / 2, t], [-wu / 2, t], [-w / 2, 0]]], "Positive");
  // extrude along local Z, then turn so local (x, y, z) -> body (z, x, y): Y the section's first axis, Z its second
  // the bar starts 0.5 inside the head, so no end face is shared
  const bx0 = k.left ? x0 + 0.5 : x0, bx1 = k.left ? x1 : x1 - 0.5;
  const bar = sec.extrude(bx1 - bx0);
  const along = bar.rotate([90, 0, 90]).translate([bx0, k.y, jp]);
  const th = t + 0.04;                        // the head a hair taller than the bar, so no face is shared
  const head = box(k.keyHead[0], k.y - K.hw / 2 + 0.05, jp - t, k.keyHead[1], k.y + K.hw / 2 - 0.05, jp + th);   // on the bed with the bar, a hair over it on top
  const [rb, rp] = P.faceKeyRib, xm = (k.keyHead[0] + k.keyHead[1]) / 2;
  const tri = new CrossSection([[[-rb / 2, -0.3], [rb / 2, -0.3], [rb / 2, 0], [0, rp], [-rb / 2, 0]]], "Positive");   // rooted 0.3 inside the head
  const ribs = [-1, 1].map((sgn) => tri.extrude(t + th - 0.1).translate([0, 0, -t + 0.05]).rotate([0, 0, sgn > 0 ? 0 : 180]).translate([xm, k.y + sgn * (K.hw / 2 - 0.05), jp]));
  return status(`face key ${k.i + 1}`, fuse([along, head, ...ribs]).simplify(1e-3));
}

// The four keys laid side by side for one print: each lying as it sits in
// the body, the shell's half on the bed.
export function buildKeys() {
  const K = KEYS, gap = 3.0;
  return fuse(K.keys.map((k, i) => {
    const m = keyHome(k), b = m.boundingBox();
    return m.translate([-b.min[0], -b.min[1] + i * (K.hw + 2 * P.faceKeyRib[1] + gap), -b.min[2]]);
  }));
}
