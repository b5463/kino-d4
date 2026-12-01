// The shutter: one printed part (the plunger B02), one 6 x 6 tactile
// switch with two leads, no fastener, no retainer. The shell holds all of
// it; the face is only a cover over the mouth.
//
// The pod is a block under the top wall from X podX0 into the right wall,
// at the deck's front. In it, from the deck down: the guide, a closed round
// bore through the deck with six 0.2 ribs the cap runs on; the step, the
// deck all round the bore that the flange rests under; the chamber, 18.6
// wide, closed at the rear, open at the front through the plate's
// top-right corner (the mouth, which the face covers); through its rear
// wall the switch's passage, 8.8 wide and the switch's height plus 0.3,
// running back through the front cavity's ceiling to the carrier's ledge;
// and the floor the switch sits on, with two leg channels through it from
// their front walls out through the pod's rear face, flared there.
//
// Why the switch comes from the rear (fifty-third cut). Its two leads are
// soldered along its legs and hang below the floor; through the plate's
// 4.4 they never passed, so at the mouth the switch had to tilt, and
// tilted it did not go under the flange: with the plunger in, the switch
// did not fit, and with the switch in, the plunger did not (the owner,
// 2026-12-01, on the printed coupon; 3.6 channels flared at the mouth were
// tried first and were not enough). From the rear the switch is taller
// than the cavity's headroom: standing on the floor its top is 1.8 above
// the front cavity's ceiling (2 in from the top wall, the ledge's width).
// So a passage: the chamber's rear wall and that ceiling are cut through,
// the switch's width plus 1.4 a side and its height plus 0.3, from the
// pod's rear face back to the ledge, the switch's depth and room. Core
// out, the switch comes forward in the cavity under that ceiling, rises
// into the passage, and slides forward onto the floor over its chamfered
// rear edge, legs into the channels' funnels, under the hanging flange,
// 0.3 under it, leads trailing in the open, until its front legs meet
// the channels' front walls, where the crush ribs take one. The passage
// is the guide: 1.4 of slop a side lands a straight leg inside the 3.6
// channel, the 0.8 flares take a bent one, and lead joints up to 2.3
// across pass through it too. Nothing of
// the switch passes the plate.
//
// Why the plunger first. The bore is closed, so the cap reaches it only
// from below: the plunger rides in on the floor, deck down, its cap under
// the step, through the mouth with the face off, and lifts into the bore
// at the axis until its flange hangs on the step. The chamber is set by
// the switch (its height, the 0.3 free travel and the flange), so the
// plunger must fit it: flange + guide + proud + 0.2. A switch already
// seated would block the plunger's ride: the order is forced, and the
// generator sweeps each step. The flange's front stops 0.3 short of the
// face's back (the round flange ran 1.4 into it when the face was the
// slot's front wall); the press goes into the floor; nothing is loaded in
// tension.
import { Manifold, cube, box, cylZ, coneZ, cylY, fuse, status } from "./lib.mjs";
import { P, Z, XY } from "./params.mjs";

export const SHUTTER = (() => {
  const [, , cx1, cy1] = XY.cavity;
  const [, , , oy1] = XY.outer;
  const X = P.shutterX;
  const rG = P.shutterActuatorGuideD / 2;
  const Zc = Z.plateFront - P.shutterActuatorFlangeD / 2 - P.shutterFlangeToFace;   // the flange's front shutterFlangeToFace behind the face's back
  const guideTop = oy1;                                   // the deck
  const guideBottom = oy1 - P.shutterGuideLen;            // the step the flange rests under
  const flangeBottomRest = guideBottom - P.shutterFlangeH;
  const switchTop = flangeBottomRest - P.shutterSwitchFree;   // the actuator at rest, a hair under the flange
  const seatTop = switchTop - P.shutterSwitchBody[2];     // the switch's base: the floor itself, flat
  const floorTop = seatTop;                               // the floor the plunger rides in on and the switch sits on
  const podInnerY = seatTop - P.shutterFloor;             // the pod's face toward the cavity
  const plungerRideTop = floorTop + P.shutterFlangeH + P.shutterGuideLen + P.shutterProud;   // the cap's top riding in on the floor
  const chamberH = guideBottom - floorTop;                // flange + free + switch
  const plungerH = P.shutterFlangeH + P.shutterProud + P.shutterGuideLen;   // flange bottom to cap top
  const podX0 = X - P.shutterPodLeft;
  const podX1 = cx1 + 0.5;                                // into the right wall: one block
  const rF = P.shutterActuatorFlangeD / 2 + P.shutterFlangeBoreClear;
  const chamberZ0 = Zc - rF;                              // the closed rear end: the flange's rear edge with its clearance; the switch's passage comes through it (fifty-third cut)
  const legStopZ = Zc + P.shutterLegZ + P.shutterLegClr;  // the channels' front walls: the front legs stop here, the switch centred under the cap
  const seat = [X - P.shutterSwitchBody[0] / 2, Zc - P.shutterSwitchBody[1] / 2, X + P.shutterSwitchBody[0] / 2, Zc + P.shutterSwitchBody[1] / 2];   // x0, z0, x1, z1: the switch's body seated
  const lip = rF - P.shutterFlangeBoreClear - rG;         // the flange over the step, each side
  const stem = P.shutterProud + P.shutterGuideLen;        // cap top above the flange's top
  const podBottomZ = chamberZ0 - P.shutterPodBehind;            // the pod's rear face: the passage and the channels' funnels open through it
  const passageZ0 = Math.min(Z.carrierFront, podBottomZ - (P.shutterSwitchBody[1] + P.shutterPassageSlack));   // the passage runs back to the carrier's ledge, and on behind it into the top wall until it is the switch's depth and shutterPassageSlack long (1.6 behind the ledge socketed; 6.9 soldered, where the pod sits 2.1 off the ledge): the switch rises into it blind, so it has room fore and aft
  const passageTop = seatTop + P.shutterSwitchBody[2] + P.shutterPassageHead;   // the switch's height and a hair, under the top wall
  const legBottom = Math.min(podInnerY - 1, floorTop - P.shutterLegLen - 2.5);   // the leg channels cut this deep: the leg and 2.5 of lead under it. Under the pod that is cavity; in the soldered build the channels' front ends lie inside the plate, and the cut notches its inner face there
  return Object.freeze({ podBottomZ, X, Zc, rG, oy1, cy1, guideTop, guideBottom, flangeBottomRest, switchTop, seatTop, floorTop, podInnerY, chamberH, plungerH, podX0, podX1, rF, chamberZ0, legStopZ, seat, lip, stem, plungerRideTop, passageZ0, passageTop, legBottom });
})();

// Where the shutter sits. It is drawn in the deck frame it was first
// designed and tested in (the top deck at the X+ end, the pod joining the
// right wall) and placed by one rigid move: mirrored across the body's
// centre in X, so it sits on the top deck at the X- end, the right hand's
// end with the screen toward you, the pod joining the left wall. The
// mechanism is symmetric about its own axis, so the mirror changes nothing
// in it. Everything here is in the deck frame; PLACE.toReal puts it in the body.
export const PLACE = (() => {
  const m = XY.outer[0] + XY.outer[2];                  // twice the body's centre in X
  return Object.freeze({
    mirror: m,
    toReal: (s) => s.mirror([1, 0, 0]).translate([m, 0, 0]),
    toVirt: (s) => s.translate([-m, 0, 0]).mirror([1, 0, 0]),
    pt: ([x, y, z]) => [m - x, y, z],
  });
})();

// A slot along Y open toward +Z: a round end at cz, straight sides from
// there out to zEnd; with `up`, a flat ceiling that far above the round
// end's top (-Z is up in the shell's print, so the bridge clears the part
// that runs in it).
const slotY = (cx, y, cz, r, len, up, zEnd) => fuse([
  cylY(cx, y, cz, r, len),
  box(cx - r, y, cz, cx + r, y + len, zEnd),
  ...(up > 0 ? [box(cx - r, y, cz - r - up, cx + r, y + len, cz)] : []),
]);

// What the pod adds to the shell and what it cuts from it. Added before the
// cuts, cut after everything else is fused.
export function shutterPod() {
  const S = SHUTTER, X = S.X, Zc = S.Zc, rF = S.rF, rG = S.rG;
  const adds = [cube(S.podX0, S.podInnerY, S.podBottomZ, S.podX1 - S.podX0, S.cy1 - S.podInnerY + 0.5, Z.plateInner + 0.3 - S.podBottomZ)];
  const cuts = [
    // The guide: a closed round bore through the deck from the step up. In
    // print (the front plate on the bed) its rear half is the overhang: a
    // flat ceiling shutterGuideCeil behind it, round only for its last mm
    // at the deck; its front half prints as a floor.
    cylY(X, S.guideBottom - 0.01, Zc, rG, P.shutterGuideLen + 1.0),
    box(X - rG, S.guideBottom - 0.01, Zc - rG - P.shutterGuideCeil, X + rG, S.guideTop - P.shutterGuideRound, Zc),
    // The collar recess round the cap, clipped by the deck's front edge.
    cylY(X, S.oy1 - P.shutterCollarDepth, Zc, P.shutterCollarD / 2, P.shutterCollarDepth + 0.2),
    // The chamber: from its closed rear end out through the plate's front.
    box(X - rF, S.floorTop, S.chamberZ0, X + rF, S.guideBottom + 0.01, Z.plateFront + 1),
    // The switch's passage (fifty-third cut): through the chamber's rear
    // wall and on through the front cavity's ceiling, back to the ledge.
    // From below the front cavity's ceiling: in the soldered build the
    // floor's level is 0.1 above it, and a sliver of ceiling would stay.
    box(X - P.shutterPassageW / 2, Math.min(S.floorTop, S.cy1 - P.ledgeW - 0.2), S.passageZ0, X + P.shutterPassageW / 2, S.passageTop, S.chamberZ0 + 1),
    // The floor's rear edge, chamfered over the passage's width: a switch
    // held a hair low rides up onto the floor.
    Manifold.hull([
      box(X - P.shutterPassageW / 2, S.floorTop - P.shutterFloorLead, S.podBottomZ - 1, X + P.shutterPassageW / 2, S.floorTop + 0.01, S.podBottomZ),
      box(X - P.shutterPassageW / 2, S.floorTop - 0.01, S.podBottomZ - 1, X + P.shutterPassageW / 2, S.floorTop + 0.01, S.podBottomZ + P.shutterFloorLead),
    ]),
  ];
  // Two leg channels through the floor, from the front legs' walls out
  // through the pod's rear face; the legs ride in them from the rear, the
  // leads hang through them into the cavity. Each flares at the pod's rear
  // face over its last shutterLegFunnel at 45 degrees, so a leg arriving
  // off its line is led in (fifty-third cut).
  for (const s of [-1, 1]) {
    const cx = X + s * P.shutterLegX, w = P.shutterLegSlot[0] / 2, f = P.shutterLegFunnel;
    // The lead channel's wall sits shutterLeadWallAhead ahead of the rib
    // channel's: a joint on its front leg stands 0.4 ahead of the leg's own
    // face, and must never be what stops the switch. The bare leg sets it.
    const zWall = s === P.shutterRibSide ? S.legStopZ : S.legStopZ + P.shutterLeadWallAhead;
    cuts.push(box(cx - w, S.legBottom, S.podBottomZ - 1, cx + w, S.floorTop + 0.01, zWall));
    cuts.push(Manifold.hull([
      box(cx - w, S.podInnerY - 1, S.podBottomZ + f - 0.01, cx + w, S.floorTop + 0.01, S.podBottomZ + f),
      box(cx - w - f, S.podInnerY - 1, S.podBottomZ - 1, cx + w + f, S.floorTop + 0.01, S.podBottomZ + 0.01),   // full width from the pod's rear face out
    ]));
  }
  // Six ribs round the bore, added back after the cuts: one on each side and
  // two 60 degrees each side of its front and of its rear (the rear pair 30
  // degrees of overhang in print, printable). The cap runs on six lines,
  // 0.1 off each, instead of ticking in a 0.6 gap.
  const ribs = [];
  {
    const [rh, rw] = P.shutterGuideRib;
    const y0 = S.guideBottom + 0.1, len = P.shutterGuideLen - P.shutterCollarDepth - 0.15;
    for (const phi of [-120, -60, 60, 120]) {   // 0 is +Z (toward the face)
      ribs.push(cube(-rw / 2, y0, rG - rh, rw, len, rh + 0.3).rotate([0, phi, 0]).translate([X, 0, Zc]));
    }
    for (const s of [-1, 1]) {
      ribs.push(cube(X + (s < 0 ? -(rG + 0.3) : rG - rh), y0, Zc - rw / 2, rh + 0.3, len, rw));
    }
  }
  // The crush ribs: the rib channel (shutterRibSide) narrows, over its
  // front shutterRibLen, to the leg's thickness less shutterLegCrush; that front leg
  // is pressed in as the switch is pushed home from the rear, with a 45
  // degree lead-in behind. The other channel runs full width to its front
  // wall, which stops its front leg: that leg carries a lead and cannot be
  // gripped (fifty-third cut).
  for (const s of [P.shutterRibSide]) {
    const cx = X + s * P.shutterLegX, half = (P.shutterLegT - P.shutterLegCrush) / 2, w = P.shutterLegSlot[0] / 2;
    for (const side of [-1, 1]) {
      const xin = cx + side * half, xwall = cx + side * (w + 0.05);
      const [xa, xb] = xin < xwall ? [xin, xwall] : [xwall, xin];
      const lead = w - half;
      ribs.push(Manifold.hull([
        box(xa, S.podInnerY - 0.01, S.legStopZ - P.shutterRibLen, xb, S.floorTop - 0.05, S.legStopZ + 0.01),
        box(side > 0 ? xb - 0.01 : xa, S.podInnerY - 0.01, S.legStopZ - P.shutterRibLen - lead, side > 0 ? xb : xa + 0.01, S.floorTop - 0.05, S.legStopZ - P.shutterRibLen),
      ]));
    }
  }
  return { adds, cuts, ribs };
}

// The dish in the cap's top: a sphere whose cap is shutterCapDish wide and
// deep, centred on the axis, its rim at zTop. Print frame (Z up).
const dish = (cx, cy, zTop) => {
  const [d, depth] = P.shutterCapDish, r = d / 2;
  const R = (r * r + depth * depth) / (2 * depth);
  return Manifold.sphere(R, 96).translate([cx, cy, zTop + R - depth]);
};

// The cap as it stands in the collar, for the colour previews: the rim
// shutterProud above the top face. Body frame.
export function capPreview() {
  const S = SHUTTER;
  const h = P.shutterCollarDepth + P.shutterProud, e = P.shutterCapEdge;
  const cap = fuse([
    cylZ(0, 0, 0, P.shutterPressCapD / 2, h - e, 64),
    coneZ(0, 0, h - e - 0.01, P.shutterPressCapD / 2, P.shutterPressCapD / 2 - e, e + 0.01, 64),
  ]).subtract(dish(0, 0, h));
  return cap.rotate([-90, 0, 0]).translate([S.X, S.oy1 - P.shutterCollarDepth, S.Zc]);
}

// The plunger's print-frame offset: the flange's radius and a margin.
const printOff = () => P.shutterActuatorFlangeD / 2 + 1.0;

// The plunger at rest in the body frame (flange on the step, cap through
// the deck against the slot's round end), for the order-of-operations gates.
export function plungerAtRest() {
  const S = SHUTTER, o = printOff();
  return buildShutterButton().translate([-o, -o, 0]).rotate([-90, 0, 0]).translate([S.X, S.flangeBottomRest, S.Zc]);
}

// The plunger (B02), in its own print frame: the flange on the bed.
export function buildShutterButton() {
  const S = SHUTTER, o = printOff();
  const flangeH = P.shutterFlangeH, e = P.shutterCapEdge;
  const noseStraightH = S.stem - e;
  const actuator = fuse([
    // The flange's bed edge chamfered against the elephant foot.
    coneZ(0, 0, 0, P.shutterActuatorFlangeD / 2 - 0.3, P.shutterActuatorFlangeD / 2, 0.3),
    cylZ(0, 0, 0.29, P.shutterActuatorFlangeD / 2, flangeH - 0.29),
    cylZ(0, 0, flangeH, P.shutterPressCapD / 2, noseStraightH),
    coneZ(0, 0, flangeH + noseStraightH - 0.01, P.shutterPressCapD / 2, P.shutterPressCapD / 2 - e, e + 0.01, 64),
  ]).subtract(dish(0, 0, flangeH + S.stem)).translate([o, o, 0]);   // the dish in the top, inside the chamfered rim
  return status("shutter button", actuator.simplify(1e-5));
}
