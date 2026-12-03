// KINO D4 carrier body: a shell around the dev carrier D1 stack, and the face
// that gives it its form.
//
// The carrier is the chassis. The P4 hangs on its own inserts through 8 mm
// spacers, the carrier sits on the spacers, the XIAOs stand in sockets on the
// carrier, and each camera module hangs off its XIAO on a short soft ribbon.
// The shell holds the stack by the carrier's edge on a ledge in front and by
// foam behind the glass, with the rear frame on six M2 screws into inserts; no screw
// anywhere. The head bracket B03 stands on the carrier's four screw holes
// and holds the four camera heads square, at pitch and pressed onto their
// module PCBs; each floats in a clearance pocket in the plate. The face
// shell carries the form.
//
// ODD JOBS in two materials, one per part: black PETG for the shell, the
// frame and the cover; dark blue PLA for the face and the button. See
// shell.mjs, face.mjs, shutter.mjs.
//
// FDM, no support:
//   A01-KINO_CARRIER_SHELL.stl           black PETG; front plate, four walls, the ledge, shutter pod; front plate on the bed
//   A02-KINO_CARRIER_FACE.stl            dark blue PLA; the face with its own track floor; back down
//   A03-KINO_CARRIER_REAR_FRAME.stl      black PETG; the frame around the display, its latches and the P4 hooks; rear face down
//   B01-KINO_CARRIER_LENS_COVER.stl      black PETG; the sliding cover, keyed; back down
//   B02-KINO_CARRIER_SHUTTER_BUTTON.stl  dark blue PLA; the plunger, the one moving part of the shutter
//   B03-KINO_CARRIER_HEAD_BRACKET.stl    black PETG; the head bracket on the carrier's four screw holes (two posts, two feet with climbing legs), the heads in its ribbed windows under four leaves each; feet down, supports under the sheet
// plus twelve M2 heat-set inserts (C01), four foam strips (C02), twelve M2 screws (C03),
// and KINO_CARRIER_STACK_DUMMY.stl, the electronics as blocks, for the
// previews and the interference gates.
//
//   node generate-carrier-body.mjs     writes .candidate/, gates throw on the first failure
//   KINO_SOFT_GATES=1 node ...         collects failures instead
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { cube, box, cylZ, coneZ, cylY, fuse, vol, rbox, toBed, r2, overhangOutside, writeStl, textSolid, textWidth } from "./lib.mjs";
import { P, Z, XY, IDS, BUILD } from "./params.mjs";
import { SHELL, buildShell, buildFrame, cameraPocket, frameRibs, latchTooth, cavityRibStations } from "./shell.mjs";
import { FACE, buildFace, bumpFootChamfer } from "./face.mjs";
import { BRACKET, buildBracket, bracketRibs, bracketTongues, bracketTonguesBent } from "./bracket.mjs";
import { JIG, buildJig, jigIdAt, wordmarkSection } from "./jig.mjs";
import { SHUTTER, PLACE, shutterPod, buildShutterButton, capPreview, plungerAtRest } from "./shutter.mjs";

const here = path.dirname(fileURLToPath(import.meta.url));
const outDir = path.join(here, BUILD === "soldered" ? ".candidate-soldered" : ".candidate");
fs.mkdirSync(outDir, { recursive: true });

const [cx0, cy0, cx1, cy1] = XY.cavity;
const [ox0, oy0, ox1, oy1] = XY.outer;
const S = SHELL;

function buildDummy() {
  const [px0, py0, px1, py1] = XY.p4;
  const parts = [box(px0, py0, Z.glassFront, px1, py1, 0)];
  P.carrierHoles.forEach(([hx, hy], i) => { parts.push(cylZ(hx, hy, 0, 1.75, Z.carrierBack, 24)); if (!P.bracketHoles.includes(i)) parts.push(cylZ(hx, hy, Z.carrierFront, P.carrierHead[0] / 2, P.carrierHead[1], 24)); });   // the standoffs, and the carrier's own M2 screw heads on its front where the bracket's posts do not stand
  const [wx0, wy0, wx1, wy1] = P.usbWindow;
  parts.push(rbox(0, 0, Z.carrierBack, P.carrierW, P.carrierH, Z.carrierFront, P.carrierR)
    .subtract(box(wx0, wy0, Z.carrierBack - 1, wx1, wy1, Z.carrierFront + 1)));
  parts.push(box(P.usbCX - 4.47, P.carrierH - 7.88, Z.carrierBack - P.usbShellH, P.usbCX + 4.47, P.carrierH - 0.53, Z.carrierBack));
  for (const [x0, y0, x1, y1, h] of P.frontParts) parts.push(box(x0, y0, Z.carrierFront, x1, y1, Z.carrierFront + h));   // the front-face connectors and links
  const [bx0, by0, bx1, by1] = P.batteryBay;
  parts.push(box(bx0, by0, Z.bayFloor, bx1, by1, Z.bayCeiling));
  for (const x of P.cameraXs) {
    const cy = P.socketCentreY, ly = XY.lensY;
    if (P.socketH > 0) for (const sx of [-7.62, 7.62]) parts.push(box(x + sx - 1.27, cy - 8.89, Z.carrierFront, x + sx + 1.27, cy + 8.89, Z.socketTop));
    parts.push(box(x - P.xiaoBoardW / 2, cy - P.xiaoBoardH / 2, Z.socketTop, x + P.xiaoBoardW / 2, cy + P.xiaoBoardH / 2, Z.senseTop));
    parts.push(box(x - P.camModulePcb[0] / 2, ly - P.camModulePcb[1] / 2, Z.modulePcbFront - 1.0, x + P.camModulePcb[0] / 2, ly + P.camModulePcb[1] / 2, Z.modulePcbFront));
    parts.push(box(x - P.camBody / 2, ly - P.camBody / 2, Z.modulePcbFront, x + P.camBody / 2, ly + P.camBody / 2, Z.modulePcbFront + P.camHeadH));   // the head's square body on its PCB (the owner's 2.0, fifty-sixth cut)
    parts.push(cylZ(x, ly, Z.modulePcbFront + P.camHeadH, P.camBarrelD / 2, Z.lensFront - Z.modulePcbFront - P.camHeadH, 48));   // the barrel to the lens front, which stops lensFloorGap short of the pocket floor (forty-seventh cut)
  }
  return fuse(parts);
}

// ---- Build --------------------------------------------------------------------
const { bare, shell } = buildShell();
const frame = buildFrame();
const dummy = buildDummy();
const { face, cover, coverPrint, ears, coverBox, lipProud, markBox } = buildFace();
const button = buildShutterButton();
const bracket = buildBracket();
const jig = buildJig();
const coverOpen = cover.translate([0, -FACE.travel, 0]);
const coverMid = cover.translate([0, -FACE.travel / 2, 0]);

// ---- The slide's force model -----------------------------------------------
// The walls' profile at the bumps' height, from a slice of the face; the
// bump's real outline in plan (its two radii) rolled past it. The press each
// arm must fold to at every position, and from it the thumb's force: each
// arm pushes k x press on the wall, and the cover feels that times the local
// slope of the press along the travel, with friction. A ramp climbed with
// the bump already at the crest has no slope; the old formula (full press
// times the full ramp) never happens and overstated the click about twice.
const SLIDE = (() => {
  const [p0x, p0y, p1x, p1y] = FACE.panel, sx0 = p0x + P.sliderClr, sx1 = p1x - P.sliderClr;
  const edges = [];
  for (const poly of face.slice(FACE.floorZ + 0.9).toPolygons()) for (let i = 0; i < poly.length; i++) {
    const a = poly[i], b = poly[(i + 1) % poly.length]; if (a[1] !== b[1]) edges.push([a[0], a[1], b[0], b[1]]);
  }
  const Y0 = p0y - 3, DY = 0.01, NY = Math.round((p1y + 3 - Y0) / DY) + 1;
  const wallL = new Float64Array(NY).fill(-1e9), wallR = new Float64Array(NY).fill(1e9);
  for (let i = 0; i < NY; i++) {
    const y = Y0 + i * DY + 1e-7, xs = [];
    for (const [x1, y1, x2, y2] of edges) if ((y1 <= y && y < y2) || (y2 <= y && y < y1)) xs.push(x1 + (y - y1) * (x2 - x1) / (y2 - y1));
    xs.sort((a, b) => a - b);
    for (let k = 0; k + 1 < xs.length; k += 2) { if (xs[k + 1] <= p0x + 0.6) wallL[i] = Math.max(wallL[i], xs[k + 1]); if (xs[k] >= p1x - 0.6) wallR[i] = Math.min(wallR[i], xs[k]); }
  }
  const wi = (y) => Math.max(0, Math.min(NY - 1, Math.round((y - Y0) / DY)));
  const rUp = P.sliderBumpR, rLo = P.sliderBumpRLo, OUT = P.sliderBumpOut;
  const pressAt = (d) => {
    const cy = FACE.closedY0 + P.sliderBumpY - d; let L = 0, R = 0;
    for (let yy = cy - rLo + 0.005; yy < cy + rUp; yy += 0.01) {
      const e = yy - cy, r = e < 0 ? rLo : rUp, back = r - Math.sqrt(Math.max(0, r * r - e * e)), i = wi(yy);
      L = Math.max(L, wallL[i] - (sx0 - OUT + back)); R = Math.max(R, (sx1 + OUT - back) - wallR[i]);
    }
    return [L, R];
  };
  const DD = 0.01, ND = Math.round(FACE.travel / DD) + 1, pl = new Float64Array(ND), pr = new Float64Array(ND);
  for (let j = 0; j < ND; j++) [pl[j], pr[j]] = pressAt(j * DD);
  const at = (arr, d) => { const x = Math.max(0, Math.min(ND - 1, d / DD)), i = Math.floor(x), t = x - i; return i + 1 < ND ? arr[i] * (1 - t) + arr[i + 1] * t : arr[i]; };
  // thumb force at d moving dir (+1 toward stowed), arm stiffness kk, friction mu, wear off the press
  const force = (kk, d, dir, mu = 0.3, wear = 0) => {
    let f = 0;
    for (const arr of [pl, pr]) {
      const p = at(arr, d) - wear; if (p <= 1e-4) continue;
      const s = (at(arr, Math.min(FACE.travel, d + 0.02)) - at(arr, Math.max(0, d - 0.02))) / 0.04;
      f += kk * p * Math.tan(Math.atan(dir * s) + Math.atan(mu));
    }
    return f;
  };
  const peak = (kk, d0, d1, dir, mu = 0.3, wear = 0) => { let m = 0; for (let d = d0; d <= d1 + 1e-9; d += 0.01) m = Math.max(m, force(kk, d, dir, mu, wear)); return m; };
  const E = 2000, L = P.sliderArmRoot - P.sliderArmKeyR - P.sliderBumpY, b = P.sliderT - P.bedChamfer - P.sliderBevel[0] / 2;
  const kOf = (t) => 3 * E * (b * t ** 3 / 12) / L ** 3;
  // the four clicks a thumb feels, both arms
  const clicks = (t, mu = 0.3, wear = 0) => {
    const k = kOf(t), tr = FACE.travel, w = 4.5;
    return { open: peak(k, 0, w, 1, mu, wear), close: peak(k, 0, w, -1, mu, wear), unstow: peak(k, tr - w, tr, -1, mu, wear), stow: peak(k, tr - w, tr, 1, mu, wear) };
  };
  return { at, pl, pr, force, peak, kOf, L, clicks, maxPress: () => Math.max(...pl, ...pr) };
})();

// ---- Gates --------------------------------------------------------------------
const checks = [];
const SOFT = process.env.KINO_SOFT_GATES === "1";
const check = (name, cond, details) => {
  checks.push({ name, pass: Boolean(cond), details });
  if (!cond && !SOFT) throw new Error(`Release-gate failure: ${name}: ${details}`);
};
const openProbe = (name, probe, details, solid = shell) => {
  const v = probe.volume();
  if (!Number.isFinite(v) || v < 1e-3) throw new Error(`Probe for "${name}" is degenerate (volume ${v})`);
  check(name, vol(solid, probe) < 1e-6, details);
};
const onePart = (name, m) => check(`${name} is one part`, m.decompose().length === 1, `${m.decompose().length} component(s)`);

{
  const terms = [
    ["rear frame", P.rearFrameT], ["glass clearance", P.glassClear], ["P4 module, glass to PCB back", P.p4T],
    ["P4 inserts", P.p4InsertH], ["spacers", P.spacer], ["carrier PCB", P.carrierT],
    ["XIAO socket", P.socketH], ["XIAO header insulator (PROVISIONAL)", P.xiaoHeaderInsulator],
    ["XIAO back face to lens front", P.camStackH], ["lens front to the pocket floor (slack)", P.lensFloorGap], ["plate ahead of the lens", P.platePocketAhead],
    ["face, over the front", P.faceBase],
  ];
  const sum = terms.reduce((t, [, v]) => t + v, 0);
  const depth = FACE.front - Z.frameRear;
  check("the measured stack is the chain's rear", Math.abs(P.p4T + P.p4InsertH + P.spacer + P.carrierT - P.glassToCarrierFront) < 1e-9,
    `${P.p4T} module + ${P.p4InsertH} inserts + ${P.spacer} standoffs + ${P.carrierT} carrier = ${r2(P.p4T + P.p4InsertH + P.spacer + P.carrierT)}, the bench's ${P.glassToCarrierFront} glass front to carrier front`);
  check("depth chain adds up to the body depth", Math.abs(sum - depth) < 1e-9,
    terms.map(([n, v]) => `${n} ${v}`).join(" + ") + ` = ${r2(sum)} mm; body ${r2(depth)}; nothing stands proud of the face`);
  check("the horizon sits above the track's lips and the grip leaves plate", FACE.horizonD >= 0.8 && P.panelDepth >= P.sliderT + 0.2 && P.faceFloor >= 1.0,
    `groove ${r2(FACE.horizonD)} deep over lips ${P.panelDepth} above the face's own ${P.faceFloor} floor (the cover ${P.sliderT}, ${r2(P.panelDepth - P.sliderT)} of play)`);
  check("the lens front stops short of the pocket floor: the ledge is the one Z datum", P.lensFloorGap >= 0.5 && Math.abs((Z.plateInner + Z.camPocketDepth) - Z.pocketFloor) < 1e-9 && Math.abs(Z.pocketFloor - Z.lensFront - P.lensFloorGap) < 1e-9,
    `XIAO back at Z=${r2(Z.xiaoBack)} + ${P.camStackH} = lens front Z=${r2(Z.lensFront)}, ${P.lensFloorGap} behind the pocket floor at Z=${r2(Z.pocketFloor)}: a socket, the header insulator (PROVISIONAL) or Seeed's ${P.camStackH} running long by less than that cannot hold the carrier off the ledge; pocket ${Z.camPocketDepth} deep from the plate's inner face at Z=${r2(Z.plateInner)}`);
  check("the chain has slack at both ends", P.glassClear - 0.4 >= 0.5 && P.lensFloorGap >= 0.5 && P.stackTol >= 0.5,
    `the glass ${P.glassClear} off the frame's inner face (0.4 of it the never-touch rule, ${r2(P.glassClear - 0.4)} slack) and the lens front ${P.lensFloorGap} behind the pocket floor: the carrier on the ledge is the one Z datum, and a chain off by ${P.stackTol} either way still lands it there (the owner, 2026-11-30)`);
  check("the module's PCB has the plate to land on", Z.plateInner - Z.senseTop >= P.camModulePcbT + 0.3,
    `${r2(Z.plateInner - Z.senseTop)} mm from the Sense board's top to the plate's inner face, for a ${P.camModulePcbT} mm module PCB and its fold`);
  check("the face covers the shell's front, inset from the outline", FACE.outline.every((v, i) => Math.abs(Math.abs(v - XY.outer[i]) - P.faceInset) < 1e-9) && FACE.back === Z.plateFront,
    `${r2(FACE.outline[2] - FACE.outline[0])} x ${r2(FACE.outline[3] - FACE.outline[1])} face on the plate, ${P.faceBase} mm thick with a ${P.faceEdgeR} mm chamfer`);
  check("plan corner leaves wall on the diagonal", P.cornerR <= (P.wall + P.carrierClear) * (1 + Math.SQRT2) - 1.0,
    `R${P.cornerR} outer corner against the cavity's near-square corner: ${r2(P.cornerR - (P.cornerR - P.wall - P.carrierClear) * Math.SQRT2)} mm of wall on the diagonal, ${r2(P.cornerR - (P.cornerR - P.wall - P.carrierClear) * Math.SQRT2 - P.grooveD)} under a groove`);
  check("the face steps in from the shell", P.faceInset >= 0.3 && P.faceInset <= 0.5,
    `${P.faceInset} mm of black wall end shows around the blue face`);
}
{
  const [bx0, by0, bx1, by1] = P.batteryBay;
  const h = Z.bayCeiling - Z.bayFloor;
  check("battery bay takes the cell with foam and its swell", h >= P.cellT + P.cellFoam + P.cellSwell,
    `${r2(h)} mm between the P4's module can (${P.p4CanH}, PROVISIONAL) and the carrier's back-face parts (${P.carrierBackPartsH}) for a ${P.cellT} mm cell, ${P.cellFoam} mm of foam and ${P.cellSwell} mm of swell (10 %), so a swelling pouch never lifts the P4 off its spacers`);
  const spacerGap = Math.min(...P.carrierHoles.map(([hx, hy]) => Math.hypot(Math.max(bx0 - hx, 0, hx - bx1), Math.max(by0 - hy, 0, hy - by1)) - 1.75));
  check("battery bay clears the four spacers", spacerGap >= 1.0, `${r2(bx1 - bx0)} x ${r2(by1 - by0)} mm in plan, ${r2(spacerGap)} mm from the nearest 3.5 mm spacer; a 55 x 73 pouch does not fit this plan`);
  check("battery bay is inside the carrier outline", bx0 >= 0 && by0 >= 0 && bx1 <= P.carrierW && by1 <= P.carrierH, "the cell never meets a wall");
}
for (const [n, m] of [["shell", shell], ["rear frame", frame], ["face", face], ["cover", cover], ["head bracket", bracket], ["jig", jig]]) onePart(n, m);

// ---- The cover's breakaway ears (fifty-first cut): two layers at the bottom
// corners, joined inside the bed chamfer's shadow, nothing of them where the
// cover meets its track once they are cut off.
{
  const [cx0, cy0, cx1, cy1] = coverBox;
  const earsAll = fuse(ears);
  const nominal = rbox(cx0, cy0, FACE.floorZ - 1, cx1, cy1, FACE.floorZ + 10, P.sliderCornerR);   // the part's own plan outline, R3 corners: what the ear leaves must lie inside it
  const inside = earsAll.intersect(nominal).subtract(cover);           // what the ears add inside the outline: the cut's remnant at most
  const top = inside.volume() > 1e-6 ? inside.boundingBox().max[2] - FACE.floorZ : 0;
  check("B01's ears snap at the corner line and join only inside the bed chamfer's shadow",
    Math.abs(P.coverEarT - 2 * 0.2) < 1e-9 && Math.abs(P.coverEarNeckT - 0.2) < 1e-9 && P.coverEarNeckWaist >= 1.2 && earsAll.boundingBox().max[2] - FACE.floorZ <= P.coverEarT + 1e-6 && top <= P.coverEarNeckT + 1e-6 && vol(earsAll, cover) > 0.05 && vol(earsAll.subtract(nominal), cover) < 1e-6,
    `discs ${P.coverEarT} thick, necks ${P.coverEarNeckT} (one layer) waisted to ${P.coverEarNeckWaist} on the corner line; inside the outline they rise ${r2(top)} under a ${P.bedChamfer} chamfer, ${inside.volume().toFixed(2)} mm^3 of remnant at most across both corners, in the plane of the back; outside it they touch the cover nowhere; ${r2(vol(earsAll, cover))} mm^3 shared with the first layer`);
  const outsideTop = Math.max(...ears.map((e) => e.subtract(nominal).boundingBox().max[1])) - cy0;
  check("B01's ears stand below the bumps' band", outsideTop < P.sliderBumpY - P.sliderBumpR - 0.3,
    `outside the outline the ears reach Y ${r2(outsideTop)} above the bottom edge; the bumps' feet start at ${r2(P.sliderBumpY - P.sliderBumpR)} on the flanks, so a flush cutter at the corner meets no bump`);
}

// ---- The face jig (forty-ninth cut; one piece since the fifty-fourth): the
// pins in the cells and the bores, the cones on the sinks' own line, the bar
// between the lips, the plate in the horizon's band, the arms along the walls
// and their teeth behind the walls' rear ends; nothing in the way of a lens,
// nothing in the cavity.
{
  const J = JIG;
  check("J01's pins are the lens barrel in the cells and the bores", Math.abs(P.jigPinD - P.camBarrelD) < 1e-9 && P.jigPinD <= P.lensBoreD - 0.4,
    `${P.jigPinD} in the ${P.lensBoreD} cells and bores, ${r2((P.lensBoreD - P.jigPinD) / 2)} a side`);
  check("J01's cones run on the cells' sinks' own line", Math.abs((J.coneR0 - (J.barZ0 - FACE.floorZ)) - (FACE.boreR + P.cellSink)) < 1e-9 && Math.abs((J.coneR0 - (J.barZ0 - (FACE.floorZ - P.cellSink))) - FACE.boreR) < 1e-9,
    `45 degrees from r ${r2(J.coneR0)} at the bar's underside: r ${r2(FACE.boreR + P.cellSink)} at the floor (the sink's mouth), r ${r2(FACE.boreR)} at the sink's bottom ${P.cellSink} under it`);
  check("J01's pins register in the face and the plate and end in the empty pocket", J.pinEndZ < Z.pocketFloor && J.pinEndZ > Z.plateInner + 0.5 && J.coneZ0 - J.pinEndZ >= 2.0,
    `the pin from the cone at Z ${r2(J.coneZ0)} to ${r2(J.pinEndZ)}: through the face's floor and the plate's bore and ${P.jigPinInto} into the pocket, ${r2(J.pinEndZ - Z.plateInner)} short of the plate's inner face; nothing in the cavity, and the pockets are empty when the jig is on`);
  check("J01 drops into the track between the lips and clears the rail and the window's ends", J.barX0 - FACE.panel[0] >= P.sliderClr + P.sliderBevel[0] + 0.3 && FACE.panel[2] - J.barX1 >= P.sliderClr + P.sliderBevel[1] + 0.3 && P.sliderGroove[1] >= P.sliderRail[1] - P.jigFloat + 0.2 && J.barY0 >= FACE.panel[1] + 0.5 && J.barY1 <= FACE.panel[3] - 0.5,
    `the bar ${r2(J.barX1 - J.barX0)} wide in a ${r2(FACE.panel[2] - FACE.panel[0])} window, ${r2(J.barX0 - FACE.panel[0])} off each wall, Y ${r2(J.barY0)} to ${r2(J.barY1)} in the window's ${r2(FACE.panel[1])} to ${r2(FACE.panel[3])}; the groove ${P.sliderGroove[1]} deep over a ${P.sliderRail[1]} rail with ${P.jigFloat} of float`);
  check("J01's plate lies in the horizon's band and touches nothing but the cones' seats", J.plateY0 >= FACE.horizon[0] + P.horizonChamfer[1] + 0.2 && J.plateY1 <= FACE.horizon[1] - P.horizonChamfer[0] - 0.2 && J.plateZ0 - FACE.trackTop >= P.jigFloat - 1e-9 && J.plateX0 < FACE.outline[0] - 5 && J.plateX1 > FACE.outline[2] + 5,
    `Y ${r2(J.plateY0)} to ${r2(J.plateY1)} in the band ${r2(FACE.horizon[0])} to ${r2(FACE.horizon[1])} past its chamfers; ${r2(J.plateZ0 - FACE.trackTop)} over the horizon's floor; the tabs ${P.jigTab} past the face's edges`);
  {
    const { h } = wordmarkSection(P.jigMarkW, 0, 0);
    const stroke = 1.3 * P.jigMarkW / 30;   // the cover's own estimate: about 1.3 mm at 30 wide
    check("J01's wordmark is the brand's own shape at a size that prints", stroke >= P.markMinStroke && P.jigMarkProud >= 0.8 - 1e-9 && h + 2 * P.jigPlateR / 2 <= P.jigPlateH && P.jigMarkW < P.cameraXs[3] - P.cameraXs[0],
      `${P.jigMarkW} wide, ${r2(h)} tall, strokes about ${r2(stroke)} (at least ${P.markMinStroke}), ${P.jigMarkProud} proud on a ${P.jigPlateH} plate, a vertical face in print`);
  }
  {
    const [ix, iy, iw] = jigIdAt();
    const probe = textSolid(IDS.jigBar, ix, iy, J.barZ0 + 0.02, P.jigIdCap, P.idDepth - 0.02, false);
    const share = 1 - vol(jig, probe) / probe.volume();
    check("J01 carries its ID in the pin face, vertical in print", share > 0.98 && ix > P.cameraXs[0] + J.coneR0 + 0.5 && ix + iw < P.cameraXs[1] - J.coneR0 - 0.5,
      `${P.jigIdCap} mm letters at (${r2(ix)}, ${r2(iy)}), ${iw.toFixed(1)} wide between the first two pins; ${r2(100 * share)} % of the engraving cut`);
  }
  const pinsInFace = fuse(JIG.cones.map(([x, y]) => cylZ(x, y, FACE.back + 0.05, JIG.pinR - 0.05, FACE.floorZ - FACE.back - 0.1)));
  check("J01's pins pass the face's cells", vol(face, pinsInFace) < 0.5, `${r2(vol(face, pinsInFace))} mm^3 of the face in the pins' way through the floor`);
  // The teeth are drawn at rest, inside the walls' line: that overlap is the
  // spring. Everything else of the jig clears the shell and the face.
  const teeth = fuse(J.arms.map((a) => box(Math.min(a.wallX - a.s * 4, a.inner), J.plateY0 - 1, J.armEndZ - 1, Math.max(a.wallX - a.s * 4, a.inner), J.plateY1 + 1, J.toothRootZ + 0.5)));
  const jigNoTeeth = jig.subtract(teeth);
  check("J01 clears the shell but for its teeth: the pins pass the bores, the arms ride the walls", vol(shell, jigNoTeeth) < 0.5 && vol(face, jig) < 0.5,
    `${r2(vol(shell, jigNoTeeth))} mm^3 of the shell in the pins' and the arms' way, the arms ${P.jigArmClr} off the walls; ${r2(vol(face, jig))} in the face (the cones on the sinks' line)`);
  check("J01's teeth reach inside the walls' line at rest: the spring", vol(shell, jig) > 8.0 && vol(shell, jig) < 80.0,
    `${r2(vol(shell, jig))} mm^3 of the two teeth inside the walls' rear corners as drawn: the arms spring ${r2(J.sprung)} out to put them there`);
  check("J01's arms spring over the walls and their teeth hook behind the walls' rear ends", J.hook >= 0.8 && J.sprung >= 0.6 && J.sprung <= 1.5 && J.toothApexZ <= Z.glass - 1.0 && J.strainSplay <= 0.01 && J.clampN >= 3.0 && J.armEndZ > Z.frameRear - 6.0 && P.jigTab >= P.jigArmClr + P.jigArmT + 1.0,
    `each arm ${P.jigArmT} x ${P.jigPlateH} x ${r2(J.armL)} from the tab's underside to the wall's rear end at Z ${r2(Z.glass)}, ${P.jigArmClr} off the wall; the tooth ${P.jigToothD} deep at ${P.jigToothAngle} degrees from Z ${r2(J.toothRootZ)} to its apex at ${r2(J.toothApexZ)}, ${r2(Z.glass - J.toothApexZ)} behind the wall's end; engaged, the wall's rear corner sits on the ramp with the arm sprung ${r2(J.sprung)} out and the apex ${r2(J.hook)} inside the wall's line; the spring ${r2(J.k)} N/mm (PETG ${P.petgE} MPa), ${r2(J.clampN)} N of clamp an arm; the arms splay ${r2(J.splay)} to pass the walls, ${r2(100 * J.strainSplay)} % of strain`);
  check("J01's arms run along plain wall between the plan corners' rounds", J.plateY0 >= XY.outer[1] + P.cornerR + 1 && J.plateY1 <= XY.outer[3] - P.cornerR - 1,
    `Y ${r2(J.plateY0)} to ${r2(J.plateY1)} on walls that are straight from ${r2(XY.outer[1] + P.cornerR)} to ${r2(XY.outer[3] - P.cornerR)}`);
}
check("shutter button file is one part", button.decompose().length === 1, `${button.decompose().length}: the plunger alone; the switch sits in the pod, nothing else is needed`);
check("shell and frame do not overlap", vol(shell, frame) < 1e-6, `${vol(shell, frame).toFixed(4)} mm^3 shared`);
check("face sits on the shell without overlap", vol(shell, face) < 1e-6, `${vol(shell, face).toFixed(4)} mm^3 shared`);
check("stack dummy clears the shell (ribs aside)", vol(bare, dummy) < 1e-3, `${vol(bare, dummy).toFixed(4)} mm^3 of electronics inside the shell's material`);
const frameBare = frame.subtract(fuse(frameRibs()));
check("stack dummy clears the frame (the pocket's ribs aside)", vol(frameBare, dummy) < 1e-6, `${vol(frameBare, dummy).toFixed(4)} mm^3`);
{
  const crush = vol(shell, dummy);
  check("the wall ribs bite the carrier's edge and nothing else touches the stack", crush > 0.03 && crush < 5, `${crush.toFixed(3)} mm^3 of rib inside the nominal carrier: eight triangular ribs ${P.cavRibBase} wide, ${P.cavRibProud} proud into the ${P.carrierClear} gap, ${r2(P.cavRibProud - P.carrierClear)} into the edge a side; the heads touch nothing`);
}
{
  // The head bracket B03 (fifty-sixth cut; on all four holes since the fifty-eighth, feet and climbing legs at the top pair since the fifty-ninth): the heads gripped in its windows and pressed onto their PCBs by its leaves.
  const B = BRACKET;
  check("B03's windows hold the heads at the gauge's fit: 8.1 with 0.3 ribs on two walls", Math.abs(P.combWindow - P.camBody - 0.2) < 1e-9 && Math.abs(P.combRibProud - 0.3) < 1e-9,
    `${P.combWindow} windows on the ${P.camBody} head with ${P.combRibProud} ribs on the X- and Y- walls: T02's "fits perfectly" (2026-11-21); the plain X+ and Y+ walls are the datum`);
  const bracketBare = buildBracket(false).subtract(fuse(bracketTongues())), ribsOnly = fuse(bracketRibs()), leaves = fuse(bracketTongues());
  const bite = vol(ribsOnly, dummy), touch = vol(bracketBare, dummy), press = vol(leaves, dummy);
  check("B03's ribs bite the heads and nothing else of the bracket touches the stack", bite > 0.1 && bite < 3 && touch < 1e-3,
    `${bite.toFixed(3)} mm^3 of rib inside the four nominal heads (${P.combRibAt.length * 2} ribs a window, ${P.combRibBase} at the base, ${P.combRibProud} proud, ${r2(B.grip)} tall under the ${P.combChamfer} chamfer); ${touch.toFixed(4)} mm^3 of electronics in the bracket's body: the sheet ${r2(B.sheetZ0 - Z.senseTop)} over the Sense boards, the plate ${r2(B.plateZ0 - Z.modulePcbFront)} off the module PCBs, the blocks ${P.bracketBlockClr} off their edges`);
  check("B03's leaves press each head onto its PCB and clear the barrel", press > 1.0 && press < 40 && P.bracketTongueTip >= P.camBarrelD / 2 + 0.5 && P.bracketTongueTip <= P.camBody * Math.SQRT1_2 - 1.0 && B.tongueZ0 < B.faceZ && B.faceZ - B.tongueZ0 <= P.bracketTongueFlex,
    `four ${P.bracketTongueT} leaves a head, ${P.bracketTongueW} wide, from r ${P.bracketTongueTip} (the barrel r ${P.camBarrelD / 2}) to the head's corner at r ${r2(P.camBody * Math.SQRT1_2)}: ${press.toFixed(2)} mm^3 of leaf inside the nominal heads, the ${P.bracketPress} press on a face at Z ${r2(B.faceZ)} (module PCB + camHeadH ${P.camHeadH})`);
  {
    const E = P.petgE, L = P.bracketTongueRoot - P.bracketTongueTip, t = P.bracketTongueT, w = P.bracketTongueW;
    const strain = 3 * t * P.bracketTongueFlex / (2 * L * L), k = 3 * E * (w * t ** 3 / 12) / L ** 3;
    check("B03's leaves spring inside PETG's strain at their fullest deflection", L >= 2.5 && strain <= 0.03 && k * P.bracketTongueFlex >= 0.5 && k * P.bracketTongueFlex <= 3.0,
      `${t} x ${w} over ${r2(L)} free: ${r2(100 * strain)} % strain at ${P.bracketTongueFlex} (a head that high on its flex), ${r2(k)} N/mm, ${r2(k * P.bracketTongueFlex)} N a leaf, ${r2(4 * k * P.bracketPress)} N a head at the nominal press`);
  }
  check("B03 lifts off the shell by nothing: the plate in its relief, the leaves under the funnels, the sheet under the inner face", vol(bare, bracket) < 1e-6 && vol(bare, fuse(bracketTonguesBent(P.bracketTongueFlex))) < 1e-6 && B.tongueZ1 + 0.2 <= Z.lensFaceZ + 1e-9 && B.sheetZ1 + P.bracketTopAir <= Z.plateInner + 1e-9,
    `${vol(bare, bracket).toFixed(4)} mm^3 of shell in the bracket, ${vol(bare, fuse(bracketTonguesBent(P.bracketTongueFlex))).toFixed(4)} with the leaves bent ${P.bracketTongueFlex} at the tip in a cantilever's shape (under the funnels' flanks); the leaves' tops at Z ${r2(B.tongueZ1)}, ${r2(Z.lensFaceZ - B.tongueZ1)} under the relieved face at ${r2(Z.lensFaceZ)}; the sheet's front at ${r2(B.sheetZ1)}, ${P.bracketTopAir} under the inner face at ${r2(Z.plateInner)}`);
  check("B03's posts and feet stand on the carrier at all four of its holes with the keep-out kept, the screws reach the spacers", B.holes.length === 4 && B.posts.length === 2 && B.feet.length === 2 && B.holes.every(([hx, hy]) => hy - P.bracketPost / 2 >= P.carrierEdgeKeepOut - 1e-9 && hy + P.bracketPost / 2 <= P.carrierH - P.carrierEdgeKeepOut + 1e-9 && hx - P.bracketPost / 2 >= P.carrierEdgeKeepOut - 1e-9) && B.seatZ >= B.sheetZ0 - 2.0 && B.seatZ + P.carrierHead[1] + 1.0 <= B.sheetZ1 && P.bracketCboreD >= P.carrierHead[0] + 0.3 && Number.isFinite(B.screwLen) && B.screwEngage >= 3.0 && B.screwEngage <= P.spacer - 0.5 && Number.isFinite(B.topScrewLen) && B.topScrewEngage >= 3.0 && B.topScrewEngage <= P.spacer - 0.5,
    `${P.bracketPost} square posts at ${B.posts.map(([x, y]) => `(${x}, ${y})`).join(" and ")} and ${P.bracketFootT} thick feet at ${B.feet.map(([x, y]) => `(${x}, ${y})`).join(" and ")}, the nearest face ${r2(Math.min(...B.holes.map(([hx, hy]) => Math.min(hy - P.bracketPost / 2, P.carrierH - hy - P.bracketPost / 2, hx - P.bracketPost / 2))))} from the carrier's edge; two M2 x ${B.screwLen} pan heads seat at Z ${r2(B.seatZ)} in ${P.bracketCboreD} counterbores ${r2(B.sheetZ1 - B.seatZ)} deep from the front (${r2(B.screwEngage)} of thread in the ${P.spacer} spacer), two M2 x ${B.topScrewLen} proud on the feet (${r2(B.topScrewEngage)} in the spacer)`);
  check("B03's legs climb at 45 degrees or more from beside the feet to the outer blocks' tails, clear of the module PCBs and the links", B.legs.length === 2 && B.legAngles.every((a) => a.deg >= 45 - 1e-9) && B.tailY1 <= P.carrierH - P.carrierEdgeKeepOut - 1e-9 && B.sheetZ0 >= Z.carrierFront + Math.max(...P.frontParts.filter((f) => f[1] > 40 && f[3] < 55).map((f) => f[4])) + 0.5 - 1e-9 && B.tailY1 - P.bracketLegLand >= XY.lensY + P.camModulePcb[1] / 2 + P.bracketBlockClr - 1e-6,
    `${B.legAngles.map((a) => `${a.name} ${r2(a.deg)}`).join(", ")} degrees (the underside, root to the landing's far edge), from Z ${r2(Z.carrierFront)} to the sheet's height ${r2(B.sheetZ0)}..${r2(B.sheetZ1)}; the landings y ${r2(B.tailY1 - P.bracketLegLand)}..${B.tailY1} on the outer blocks' tails, past the module PCBs (y ${r2(XY.lensY + P.camModulePcb[1] / 2)}), ${r2(B.sheetZ0 - Z.carrierFront - 6.0)} over the 6.0 links JP300 to JP500`);
  check("B03's windows are as tall as the head allows", B.grip >= 0.8 - 1e-9 && B.plateZ1 <= B.faceZ - 0.1 + 1e-9,
    `${r2(B.grip)} mm of straight ribbed window under the ${P.combChamfer} chamfer on a ${P.camHeadH} head pressed flat on its PCB by the leaves (it cannot tilt); the plate's front at Z ${r2(B.plateZ1)}, the head's face at ${r2(B.faceZ)}: the leaves alone stand over the face`);
  check("B03's plate rides in its relief, clear of the walls", B.x0 >= cx0 + 1.0 && B.x1 <= cx1 - 1.0 && B.y0 >= cy0 + 1.0 && B.y1 <= cy1 - 1.0 && P.combReliefClr >= 0.5,
    `the plate ${r2(B.x0 - cx0)} and ${r2(cx1 - B.x1)} from the end walls, ${r2(B.y0 - cy0)} and ${r2(cy1 - B.y1)} from the long walls, ${P.combReliefClr} a side in the relief (the relief is the forty-eighth cut's: the plate's outline did not change)`);
  check("B03's windows have their entry chamfers", P.combChamfer >= P.camHeadScatter + 0.1 - 1e-9 && BRACKET.windows.every(([x, y]) => vol(bracket, cube(x - P.combWindow / 2 - P.combChamfer + 0.1, y - P.combWindow / 2 - P.combChamfer + 0.1, BRACKET.plateZ0 + 0.02, P.combWindow + 2 * P.combChamfer - 0.2, P.combWindow + 2 * P.combChamfer - 0.2, 0.05)) < 1e-6),
    `${P.combChamfer} at 45 degrees on the back: a head ${P.camHeadScatter} off its place (camHeadScatter) meets the chamfer and is drawn to pitch; the flex gives`);
}
for (const [lx, ly] of S.lensXY) {
  const pocket = S.headPocket;
  const clear = pocket - 0.3;
  openProbe(`camera pocket at X ${lx} open`,
    cube(lx - pocket / 2 + 0.15, ly - pocket / 2 + 0.15, Z.lensFaceZ + 0.1, clear, clear, Z.camPocketDepth - P.combRelief - 0.2),
    `${pocket.toFixed(2)} mm clearance pocket (the ${P.camBody} head + 2 x ${r2(P.camHeadScatter + P.camCarrierLocate)}: ${P.camHeadScatter} of head scatter and ${P.camCarrierLocate} of carrier location a side), ${r2(Z.camPocketDepth - P.combRelief)} mm deep from the relieved inner face at Z ${r2(Z.lensFaceZ)}, ${P.camPocketCornerRelief} mm corner reliefs, nothing in it`);
  check(`camera pocket at X ${lx} has its funnel`,
    vol(shell, cube(lx - pocket / 2 - P.camPocketLeadIn + 0.1, ly - pocket / 2 - P.camPocketLeadIn + 0.1, Z.lensFaceZ + 0.02, pocket + 2 * P.camPocketLeadIn - 0.2, pocket + 2 * P.camPocketLeadIn - 0.2, 0.05)) < 1e-6
    && P.camPocketLeadIn >= P.camHeadScatter + P.camCarrierLocate + 0.3 - 1e-9,
    `a ${P.camPocketLeadIn} funnel to ${r2(pocket + 2 * P.camPocketLeadIn)} at the inner face: a head ${r2(P.camPocketLeadIn)} off still finds its pocket, against ${r2(P.camHeadScatter + P.camCarrierLocate)} of scatter and location`);
  openProbe(`lens bore at X ${lx} open through the plate`, cylZ(lx, ly, Z.plateInner + 0.1, P.lensBoreD / 2 - 0.1, P.plate - 0.2, 48), `${P.lensBoreD} mm bore to the plate's front face`);
  const zTop = FACE.floorZ + P.sliderT + 0.3;
  // The true view cone: a bore of boreR until the cone outgrows it, then the
  // cone itself (a straight line from the bore's edge at FACE.zBore would
  // overshoot the real cone where the bore is wider than the view).
  const zTrue = Z.pupil + (FACE.boreR - 0.05) / FACE.tanF;
  const cone = fuse([
    cylZ(lx, ly, Z.lensFront, FACE.boreR - 0.05, zTrue - Z.lensFront + 0.01, 64),
    coneZ(lx, ly, zTrue, FACE.boreR - 0.05, FACE.coneR(zTop) - 0.05, zTop - zTrue, 64),
  ]);
  openProbe(`field cone at X ${lx} clears the shell`, cone, `${P.camFovDeg + 2 * P.fovMarginDeg} degrees from a pupil ${P.camPupilBackFromLens} mm behind the lens face`);
  openProbe(`field cone at X ${lx} clears the face`, cone, `cell ${r2(2 * FACE.outerR)} mm: the shell's bore seen through the window`, face);
  openProbe(`field cone at X ${lx} clears the open cover`, cone, `cover stowed ${r2(FACE.travel)} mm down; its top edge at Y ${r2(FACE.openY1)} against the cone's bottom at Y ${r2(ly - FACE.coneR(zTop))}`, coverOpen);
  check(`closed cover blankets the cell at X ${lx}`, vol(cover, cylZ(lx, ly, FACE.floorZ + 0.1, FACE.outerR, 1.0, 48)) > 0.9 * Math.PI * FACE.outerR ** 2,
    `cover ${P.sliderH} tall over a ${r2(2 * FACE.outerR)} mm cell; the firmware's cover-closed test needs all four dark`);
}
// The ledge: the carrier's edge lands on a step all round the cavity at its
// front face; nothing of the body touches the carrier's holes or heads.
{
  const L = P.ledgeW, rc = P.carrierR + P.carrierClear;
  const ring = rbox(cx0 + 0.05, cy0 + 0.05, S.ledgeZ + 0.05, cx1 - 0.05, cy1 - 0.05, S.ledgeZ + 1.0, rc)
    .subtract(rbox(cx0 + L - 0.05, cy0 + L - 0.05, S.ledgeZ - 1, cx1 - L + 0.05, cy1 - L + 0.05, S.ledgeZ + 2, Math.max(0.5, rc - L)));
  const ringLessPassage = ring.subtract(PLACE.toReal(box(P.shutterX - P.shutterPassageW / 2 - 0.3, SHUTTER.floorTop - 2, SHUTTER.passageZ0 - 1, P.shutterX + P.shutterPassageW / 2 + 0.3, SHUTTER.passageTop + 1, SHUTTER.chamberZ0 + 1)));   // the switch's passage takes its width of the top ledge (fifty-third cut)
  check("the ledge stands round the whole cavity at the carrier's front face", vol(shell, ringLessPassage) > ringLessPassage.volume() * 0.97,
    `${L} mm wide at Z ${r2(S.ledgeZ)}, ${r2(100 * vol(shell, ring) / ring.volume())} % of the ring in material (the pod and the pockets are elsewhere)`);
  check("the ledge bears on bare carrier edge", L - P.carrierClear >= 1.0 && L + P.carrierClear <= P.carrierEdgeKeepOut,
    `${r2(L - P.carrierClear)} mm of bearing with the carrier pushed ${P.carrierClear} to one side; the ledge reaches ${r2(L + P.carrierClear)} in from the carrier's edge, the nearest front-face part (J1001) is ${P.carrierEdgeKeepOut}`);
  for (const [hx, hy] of P.carrierHoles) {
    const head = cylZ(hx, hy, Z.carrierFront - 0.1, P.carrierHead[0] / 2 + 1.0, P.carrierHead[1] + 1.0, 24);
    check(`nothing of the body within 1 mm of the carrier's head at (${hx}, ${hy})`, vol(bare, head) < 1e-6, `the ${P.carrierHead[0]} mm pan head, ${P.carrierHead[1]} tall, with 1 mm round it; the carrier's own plastic screw, the body never touches it`);
  }
  // Turned round in its plane the stack does not go in: the heads meet the
  // plate instead of the pockets and the carrier's USB-C meets the top wall.
  const turned = dummy.rotate([0, 0, 180]).translate([P.carrierW, P.carrierH, 0]);
  check("the stack goes in one way", vol(bare, turned) > 50, `turned round, ${r2(vol(bare, turned))} mm^3 of electronics inside the shell's material; the right way, ${vol(bare, dummy).toFixed(4)}`);
}
const hole = P.insertHoleD / 2;   // the face's insert holes
// The quickswap: the whole stack comes out as one core with the frame. The
// screen sits in the frame's pocket on crush ribs; the frame latches to two
// bridges in the shell's side walls. Every printed spring bends along its
// own layers: the bridges lie along the walls, the ribs only crush.
{
  const [px0, py0, px1, py1] = XY.p4, cl = P.qsPocketClr, [rb, rp] = P.qsPocketRib;
  const p4 = box(px0, py0, Z.glassFront, px1, py1, 0);
  const bite = vol(frame, p4), ribsN = 2 * (P.qsPocketRibsX.length + P.qsPocketRibsY.length);
  check("the screen sits in the frame's pocket on its crush ribs", vol(frameBare, p4) < 1e-6 && bite > 0.5 && rp - cl > 0.1 && rp - cl < 0.25,
    `${cl} off the module's outline all round, ${ribsN} ribs ${rb} wide standing ${rp}: ${r2(rp - cl)} into its edge, ${r2(bite)} mm^3 crushed with the stack home; they only crush, nothing bends`);
  const glassIn = P.qsPocketTop - Z.glassFront, [gIn, gW, gT, gD] = P.gasket, loose = Z.glass - gD + gT;
  check("the pocket holds the screen by its edge, in the body and out", glassIn >= 2.0 && P.qsPocketTop - loose >= 1.2 && P.qsPocketTop < 0 - 0.5,
    `the wall's top at Z ${P.qsPocketTop}: ${r2(glassIn)} up the module's edge with the stack home, ${r2(P.qsPocketTop - loose)} with the module on the uncompressed foam; ${r2(0 - P.qsPocketTop)} short of the board's back; it must hold ${P.qsPocketHoldN} N (PROVISIONAL), the stack drawn out of the camera pockets: TEST on A03 with the real module`);
  const [cx0, cy0, cx1, cy1] = XY.cavity, outerX = [px0 - cl - P.qsPocketT, px1 + cl + P.qsPocketT], outerY = [py0 - cl - P.qsPocketT, py1 + cl + P.qsPocketT];
  check("the pocket's wall stands in the gaps round the module, clear of the walls", outerX[0] - cx0 >= 0.4 && cx1 - outerX[1] >= 0.4 && outerY[0] - cy0 >= 0.4 && cy1 - outerY[1] >= 0.4,
    `${P.qsPocketT} wall ${cl} off the module, ${r2(Math.min(outerX[0] - cx0, cx1 - outerX[1], outerY[0] - cy0, cy1 - outerY[1]))} off the cavity's walls at the nearest`);
  for (const L of S.latches) {
    const span = L.y1 - L.y0, bend = P.qsLugClr + P.qsToothOut, b = P.qsBridgeT;
    const strain = (12 * bend * b) / (span * span);
    check(`the ${L.side} latch's bridge bends along its layers, within PETG's`, strain <= 0.016,
      `a ${b} x ${r2(P.qsBridgeFront - Z.glass)} bridge ${r2(span)} long in the wall's outer skin, held at both ends, bending ${r2(bend)} in X for the lug: ${r2(100 * strain)} % at its ends, along the print's layers (it lies along the wall)`);
    const tooth = latchTooth(L);
    check(`the ${L.side} latch's tooth stands in the slot`, vol(shell, tooth) > tooth.volume() * 0.95,
      `${r2(bend)} into the slot from the bridge, its flat face at Z ${L.zs}, a 45 degree ramp behind`);
    {
      const win = (L.ly1 - L.ly0) - 2 * P.qsLugRail, toothW = win - 2 * P.qsToothSide;
      const railA = 2 * P.qsLugRail * P.qsLugT, pullN = 20 * 1.5;
      check(`the ${L.side} lug's rails print and carry the latch`, P.qsLugRail >= 1.2 - 1e-9 && P.qsLugT >= 1.6 - 1e-9 && toothW >= 5.0 && toothW + 2 * P.qsToothSide <= win + 1e-9 && pullN / railA <= 10,
        `two rails ${P.qsLugRail} x ${P.qsLugT} beside a ${r2(win)} window, the tooth ${r2(toothW)} wide between them with ${P.qsToothSide} a side; ${r2(pullN / railA)} MPa in the rails at ${pullN} N (the stack's pull with margin), PETG takes 50 along its layers (the rails stand up in print)`);
    }
    check(`the ${L.side} latch's lug is backed by the slot's inner wall`, P.qsLugBack <= 0.2 + 1e-9,
      `the lug ${P.qsLugBack} off the wall behind it: the ramp pushes the lug in and the wall takes it, so the lug only ever carries tension along its length`);
    {
      const fr = P.qsLugRoot, [lx0, lx1] = [Math.min(...L.lug), Math.max(...L.lug)], m = fr + 0.3;
      const rootA = vol(frame, box(lx0 - m, L.ly0 - m, Z.glass + 0.05, lx1 + m, L.ly1 + m, Z.glass + 0.15)) / 0.1;
      const want = (P.qsLugT + fr - 0.1) * (L.ly1 - L.ly0 + 2 * fr - 0.2);
      check(`the ${L.side} lug's root is filleted into the slot's flared mouth`, fr >= 1.0 - 1e-9 && rootA >= want * 0.95,
        `${r2(rootA)} mm^2 of lug 0.1 above the frame's inner face against ${r2(want)} for a ${fr} fillet: the root ${r2(P.qsLugT + fr)} x ${r2(L.ly1 - L.ly0 + 2 * fr)} where it was ${P.qsLugT} x ${r2(L.ly1 - L.ly0)}; the slot's mouth flared ${r2(fr + 0.2)} for it (the second A03's lugs snapped here when their supports came off)`);
    }
  }
  const back = vol(shell, frame.translate([0, 0, -(P.qsLatchClr + 0.1)]));
  check("the latches stop the frame just off its seat", back > 0.3 && vol(shell, frame) < 1e-6,
    `seated, nothing shared; drawn back ${r2(P.qsLatchClr + 0.1)}, ${r2(back)} mm^3 of lug on the teeth: the foam pushes it ${P.qsLatchClr} back onto them`);
  const span = P.qsBridgeY[1] - P.qsBridgeY[0], bt = P.qsBridgeT, bh = P.qsBridgeFront - Z.glass, E = 2000;
  const pushN = (192 * E * (bh * bt ** 3 / 12) * (P.qsLugClr + P.qsToothOut)) / span ** 3;
  check("the frame goes on with a press, not a force", pushN <= 20,
    `each bridge takes ${r2(pushN)} N to spring ${r2(P.qsLugClr + P.qsToothOut)} out; with the foam's 16 N the frame presses home by hand and nothing is forced`);
}
// The stops: the stack cannot move back more than the fingers' gap, and
// the fingers never touch at assembly, so the latches see the foam and
// nothing more until the camera is dropped.
{
  const g = P.qsStopGap, tol = P.qsStopTol, t = P.qsStopT, w = P.qsStopY[1] - P.qsStopY[0];
  check("the stops leave the stack a hair, never a preload", g - tol >= 0.1 - 1e-9 && g + tol <= 0.5 + 1e-9,
    `the fingers' tips ${g} behind the carrier's back face, ${r2(g - tol)} to ${r2(g + tol)} over +-${tol} of shell, carrier and frame: they never touch when the frame goes on, so the latches only ever carry the foam's push; in a drop the stack moves at most ${r2(g + tol)} before it lands on them`);
  const [px0, , px1] = XY.p4, cl = P.carrierClear;
  const lap = ([a0, a1], [b0, b1]) => Math.max(0, Math.min(a1, b1) - Math.max(a0, b0));
  const left = [px0 - 0.4 - t, px0 - 0.4], right = [px1 + 0.4, px1 + 0.4 + t];
  const bear = Math.min(...[-cl, cl].flatMap((d) => [lap(left, [d, P.carrierW + d]), lap(right, [d, P.carrierW + d])]));
  check("each stop lands on the carrier's edge wherever the carrier floats", bear >= 1.0,
    `${t} mm fingers 0.4 off the module's ends; with the carrier pushed ${cl} away, ${r2(bear)} mm of its back edge under each; that edge bare there is PROVISIONAL`);
  const L = Z.carrierBack - P.qsStopGap - Z.glass, I = w * t ** 3 / 12, E = 2000;
  const shockN = (P.stackMassG / 1000) * 9.81 * P.qsShockG, pcr = (Math.PI ** 2 * E * I) / ((2 * L) ** 2);
  check("the stops stand a drop without buckling", 4 * pcr >= 2 * shockN,
    `four ${t} x ${w} fingers, ${r2(L)} long, as free-standing columns (the worst case): ${r2(4 * pcr)} N against ${r2(shockN)} N, the ${P.stackMassG} g stack at ${P.qsShockG} g`);
  const bt = P.qsBridgeT, bh = P.qsBridgeFront - Z.glass, span = P.qsBridgeY[1] - P.qsBridgeY[0];
  const M = (shockN / 2) * span / 8, stress = M * (bh / 2) / (bt * bh ** 3 / 12);
  check("the latches hold the stack in a drop", stress <= 30,
    `the stack lands on the fingers, the fingers on the frame, the frame on two teeth: each bridge, ${bt} x ${r2(bh)} and ${r2(span)} long, takes ${r2(shockN / 2)} N at its middle in its deep direction, ${r2(stress)} MPa along its layers`);
}
// The face's six screws: a counterbored clearance hole through the plate at
// each station, an insert hole in the face's back behind it, blind with
// face ahead, in full plate, the head flush under the stack.
for (const [px, py] of S.faceScrewXY) {
  const at = `(${r2(px)}, ${r2(py)})`;
  openProbe(`face screw hole through the plate at ${at} open`, cylZ(px, py, Z.plateInner - 0.3, P.screwClearD / 2 - 0.1, P.plate + 0.6, 16), `${P.screwClearD} mm through the ${P.plate} plate`);
  openProbe(`face counterbore at ${at} open`, cylZ(px, py, Z.plateInner - 0.3, P.screwBoreD / 2 - 0.1, S.plateBoreDepth - 0.05 + 0.3, 24), `${P.screwBoreD} mm, ${r2(S.plateBoreDepth)} deep in the plate's inner face for the ${P.screwHeadD} x ${P.screwHeadH} pan head`);
  const seat = cylZ(px, py, Z.plateInner + S.plateBoreDepth + 0.05, P.screwBoreD / 2 + 0.8, 0.5, 24).subtract(cylZ(px, py, Z.plateInner, P.screwClearD / 2 + 0.1, P.plate, 24));
  check(`face screw at ${at} has plate to seat on`, vol(shell, seat) > seat.volume() * 0.95, `the head seats on a full ring of plate ${r2(P.plate - S.plateBoreDepth)} mm thick, clear of the pockets and the ledge`);
  const head = cylZ(px, py, Z.plateInner - 0.2, P.screwHeadD / 2 + 0.5, S.plateBoreDepth + 0.2, 24);
  check(`face screw head at ${at} is clear of the stack`, vol(dummy, head) < 1e-3 && P.screwHeadH <= S.plateBoreDepth, `the head ${P.screwHeadH} tall in a ${r2(S.plateBoreDepth)} counterbore, flush under the stack; ${vol(dummy, head).toFixed(4)} mm^3 of electronics in it`);
  openProbe(`face insert hole at ${at} open`, cylZ(px, py, FACE.back - 0.3, hole - 0.1, FACE.insertHoleDepth + 0.1, 24), `${P.insertHoleD} mm, ${r2(FACE.insertHoleDepth)} deep into the face's back for a ${P.insertLen} insert`, face);
  const inBand = py > FACE.horizon[0] && py < FACE.horizon[1];
  const faceThere = inBand ? FACE.trackTop - FACE.back : P.faceBase;   // in the horizon band the face is the groove's floor
  const ahead = cylZ(px, py, FACE.back + FACE.insertHoleDepth + 0.05, hole + 0.5, faceThere - FACE.insertHoleDepth - 0.1, 24);
  check(`face insert hole at ${at} is blind with face ahead`, vol(face, ahead) > ahead.volume() * 0.95 && faceThere - FACE.insertHoleDepth >= 0.7, `${r2(faceThere - FACE.insertHoleDepth)} mm of face ahead of the hole, full${inBand ? " (under the horizon's floor)" : ""}`);
  const ring = cylZ(px, py, FACE.back + 0.5, hole + 1.0, FACE.insertHoleDepth - 0.6, 32).subtract(cylZ(px, py, FACE.back, hole + 0.1, P.faceBase, 32));
  check(`face insert at ${at} has 1.0 mm of face all round`, vol(face, ring) > ring.volume() * 0.97, `${r2(100 * vol(face, ring) / ring.volume())} % of a 1.0 mm ring round the hole in material: clear of the window, the detent channels and the edge`);
}
// The shutter is drawn in its deck frame and placed on the X- wall
// (shutter.mjs, PLACE): its gates read the shell and the face moved back
// into that frame; what it meets in the body is checked here, in the body.
const realBox = (b) => { const bb = PLACE.toReal(b).boundingBox(); return box(...bb.min, ...bb.max); };
const POD = PLACE.toReal(fuse(shutterPod().adds)).boundingBox();     // the pod's block in the body
const MOUTH = (() => { const T = SHUTTER; return PLACE.toReal(box(T.X - T.rF, T.floorTop, Z.plateInner - 0.5, T.X + T.rF, T.guideBottom, Z.plateFront)).boundingBox(); })();
const T10BOX = realBox(box(SHUTTER.podX0 - 1, SHUTTER.podInnerY - 4, FACE.back - 1, XY.outer[2] + 1, XY.outer[3] + 1, FACE.front + 1));   // the face's corner over the button
const near2 = ([px, py], [x0, y0, x1, y1]) => Math.hypot(Math.max(x0 - px, 0, px - x1), Math.max(y0 - py, 0, py - y1));
// The face is glued to the plate (thirty-ninth cut; the owner, after the
// keys' print failed twice: "ill just glue the face to the body"). The joint
// is two bed faces, the plate's front and the face's back, flat on each
// other: the glue land is what is left of the plate's front outside the
// mouth and the bores, under the face's back outside the window.
{
  const land = vol(face.translate([0, 0, -0.2]), shell) / 0.2;   // the face pressed 0.2 into the plate: overlap over depth is the contact area
  check("the face lies flat on the plate over a glue land", land >= P.glueLandMin,
    `${Math.round(land)} mm^2 of the face's back on the plate's front (at least ${P.glueLandMin}): two bed faces, no channel, no bore, no key; the 0.3 reveal round the face is the glue's squeeze-out line`);
}
check("the face's stations stay off the mouth and the pod", S.faceScrewXY.every((pt) => near2(pt, [POD.min[0], POD.min[1], POD.max[0], POD.max[1]]) >= P.screwBoreD / 2 + 1.0),
  `the pod from X ${r2(POD.min[0])} to ${r2(POD.max[0])}, Y ${r2(POD.min[1])} to ${r2(POD.max[1])} on the X- wall; the nearest station ${r2(Math.min(...S.faceScrewXY.map((pt) => near2(pt, [POD.min[0], POD.min[1], POD.max[0], POD.max[1]]))))} mm from it`);
{
  const M = FACE.mark, [mx0, my0, mx1, my1] = M.box;
  const probe = box(mx0 - 1, my0 - 1, FACE.front - P.frontMarkD - 0.05, mx1 + 1, my1 + 1, FACE.front - P.frontMarkD + 0.05);
  const cut = probe.volume() - vol(face, probe);
  check("the model mark sits in the upper field on the bar's alignment, clear of the lip and the edge", my0 >= FACE.horizon[1] + P.horizonChamfer[0] + 2 && my1 <= FACE.outline[3] - P.faceEdgeR - 2 && mx0 >= FACE.outline[0] + P.faceEdgeR + 5 && mx1 <= FACE.outline[2] - P.faceEdgeR - 5 && Math.abs(mx0 - (FACE.panel[0] + P.markLeft)) < 1e-6 && cut > 20 * 0.1,
    `"kino D4" ${r2(M.modelW)} wide, ${r2(M.h)} tall (the bar's wordmark's size), ${P.frontMarkD} deep in the front at Y ${r2(my0)}, from X ${r2(mx0)} (the bar's wordmark's line) to ${r2(mx1)}; ${r2(my0 - FACE.horizon[1] - P.horizonChamfer[0])} above the horizon's lip, ${r2(FACE.outline[3] - P.faceEdgeR - my1)} under the top edge's round; ${r2(cut / 0.1)} mm^2 cut at the engraving's floor; the brand is on the bar and nowhere else on the face`);
}
check("the latches sit clear of the horizon channel", P.qsBridgeY[1] <= XY.lensY - P.sliderH / 2 - P.horizonPad - 0.4 || P.qsBridgeY[0] >= XY.lensY + P.sliderH / 2 + P.horizonPad + 0.4, `the bridges Y ${r2(P.qsBridgeY[0])} to ${r2(P.qsBridgeY[1])}; the channel runs Y ${r2(XY.lensY - P.sliderH / 2 - P.horizonPad)} to ${r2(XY.lensY + P.sliderH / 2 + P.horizonPad)}, ${P.horizonWallD} mm into a ${P.wall} mm wall`);
check("the latches sit above the bottom corner's round", P.qsBridgeY[0] >= XY.outer[1] + P.cornerR, `the bridges from Y ${r2(P.qsBridgeY[0])}; the round ends at ${r2(XY.outer[1] + P.cornerR)}`);
check("the horizon channel leaves wall", P.wall - P.horizonWallD - P.grooveD >= 2.0, `${r2(P.wall - P.horizonWallD - P.grooveD)} mm of wall under the channel where a layer groove crosses it`);
check("the horizon channel is the pry point for the face and the frame", P.horizonWallD - P.faceInset >= 1.0 && P.horizonWallD - P.bedChamfer >= 1.0,
  `${r2(P.horizonWallD - P.faceInset)} mm of the face's back edge exposed at the channel's front end, ${r2(P.horizonWallD - P.bedChamfer)} of the frame's inner face past its chamfer at the rear end; a nail lifts either part there`);
{
  const [hy0, hy1] = [XY.lensY - P.sliderH / 2 - P.horizonPad, XY.lensY + P.sliderH / 2 + P.horizonPad];
  openProbe("the horizon channel runs out under the frame", box(ox0 - 0.2, hy0 + 0.2, Z.glass - 0.3, ox0 + P.horizonWallD - 0.1, hy1 - 0.2, Z.glass + 2), `open to the joint; the frame's inner face shows in it`);
}
check("the lip stands proud of the face for the thumb", Math.abs(lipProud - ((FACE.front - (FACE.floorZ + P.sliderT)) + P.coverLipAboveFace)) < 1e-9 && P.coverLipAboveFace >= 0.4, `${r2(lipProud)} mm off the cover, ${P.coverLipAboveFace} above the face, closed and stowed; the thumb pushes it down and lifts it back`);
openProbe("the carrier slides in free from the rear up to the wall ribs",
  rbox(-0.05, -0.05, Z.glass + 0.1, P.carrierW + 0.05, P.carrierH + 0.05, S.ledgeZ - P.cavRibLen - 0.05, P.carrierR), `${P.carrierClear} mm a side for ${r2(S.ledgeZ - P.cavRibLen - Z.glass)} mm, then the ribs; the ledge at Z=${r2(S.ledgeZ)} is the stop; the shutter pod ends at Z=${SHUTTER.podBottomZ}`);
{
  // The wall ribs: each stands on its wall over the last cavRibLen, its
  // ramp at the rear; between them the carrier's outline stays free up to
  // the ledge; and each sits on bare carrier edge (the ledge's own rule).
  const st = cavityRibStations(), [cx0, cy0, cx1, cy1] = XY.cavity, z1 = S.ledgeZ - P.cavRibLen + P.cavRibRamp;
  const ribsThere = st.every(([x, y]) => {
    const w = P.cavRibProud * 0.8, L = 1.0;
    const p = y === cy0 ? cube(x - L / 2, cy0 + 0.02, z1 + 0.2, L, w, 0.5) : y === cy1 ? cube(x - L / 2, cy1 - w - 0.02, z1 + 0.2, L, w, 0.5)
      : x === cx0 ? cube(cx0 + 0.02, y - L / 2, z1 + 0.2, w, L, 0.5) : cube(cx1 - w - 0.02, y - L / 2, z1 + 0.2, w, L, 0.5);
    return vol(shell, p) > 0.05;
  });
  const ribsOnly = st.map(([x, y]) => (y === cy0 || y === cy1) ? box(x - P.cavRibBase, y - 1, S.ledgeZ - P.cavRibLen - 0.5, x + P.cavRibBase, y + 1, S.ledgeZ + 0.1) : box(x - 1, y - P.cavRibBase, S.ledgeZ - P.cavRibLen - 0.5, x + 1, y + P.cavRibBase, S.ledgeZ + 0.1));
  const between = rbox(-0.05, -0.05, S.ledgeZ - P.cavRibLen, P.carrierW + 0.05, P.carrierH + 0.05, S.ledgeZ - 0.05, P.carrierR).subtract(fuse(ribsOnly));
  const usbX = [P.usbCX - S.usbOpenW / 2 - 1, P.usbCX + S.usbOpenW / 2 + 1];
  const clearOfUsb = st.every(([x, y]) => y !== cy0 || x + P.cavRibBase < usbX[0] || x - P.cavRibBase > usbX[1]);
  check("the carrier lands on eight wall ribs in the last millimetres, located", ribsThere && vol(shell, between) < 1e-6 && clearOfUsb && P.cavRibProud > P.carrierClear && P.cavRibProud - P.carrierClear <= 0.2 + 1e-9 && P.cavRibLen >= P.carrierT + 1.0,
    `${st.length} ribs ${P.cavRibProud} proud (${r2(P.cavRibProud - P.carrierClear)} into the edge a side) over the last ${P.cavRibLen} before the ledge, a ${P.cavRibRamp} ramp at the rear; between them the outline runs free to the ledge; the bottom wall's ribs clear the USB opening; stations ${st.map(([x, y]) => `(${r2(x)}, ${r2(y)})`).join(" ")}`);
}
openProbe("USB-C plug passes the bottom wall",
  box(P.usbCX - P.usbPlug[0] / 2, oy0 - 0.5, S.usbOpenZ[0] + P.usbPlugClear, P.usbCX + P.usbPlug[0] / 2, cy0 + 0.5, S.usbOpenZ[1] - P.usbPlugClear), `${P.usbPlug[0]} x ${P.usbPlug[1]} overmold, ${P.usbPlugClear} mm a side`);
{
  const [pcx, pcy] = XY.p4Centre;
  openProbe("the frame shows the whole active area with margin",
    box(pcx - S.windowHalf[0] + 0.05, pcy - S.windowHalf[1] + 0.05, Z.frameRear - 0.5, pcx + S.windowHalf[0] - 0.05, pcy + S.windowHalf[1] - 0.05, Z.glass + 0.5),
    `${r2(2 * S.windowHalf[0])} x ${r2(2 * S.windowHalf[1])} window over ${P.activeArea[0]} x ${P.activeArea[1]} (active area centred: PROVISIONAL)`, frame);
  openProbe("the window's chamfer is cut",
    box(pcx - S.windowHalf[0] - P.frameWindowChamfer + 0.3, pcy - S.windowHalf[1] - P.frameWindowChamfer + 0.3, Z.frameRear - 0.5, pcx + S.windowHalf[0] + P.frameWindowChamfer - 0.3, pcy + S.windowHalf[1] + P.frameWindowChamfer - 0.3, Z.frameRear + 0.2),
    `${P.frameWindowChamfer} mm at 45 degrees, widening toward the rear, for the thumb`, frame);
  const lap = [(P.p4W - 2 * S.windowHalf[0]) / 2 - P.frameWindowChamfer, (P.p4H - 2 * S.windowHalf[1]) / 2 - P.frameWindowChamfer];
  check("the frame overlaps the module's border on every side past the chamfer", lap[0] >= 3 && lap[1] >= 2, `${r2(lap[0])} mm in X, ${r2(lap[1])} mm in Y`);
  const winL = pcx - S.windowHalf[0] - P.frameWindowChamfer, winR = pcx + S.windowHalf[0] + P.frameWindowChamfer;
  check("thumb pad and symbol stay on the frame's borders", P.thumbPadX[0] >= ox0 + P.frameEdgeR + 0.5 && P.thumbPadX[1] <= winL - 1 && P.symbolRearAt[0] >= winR + 1 && P.symbolRearAt[0] + P.symbolRearH * 1.23 <= ox1 - P.frameEdgeR,
    `window from X ${r2(winL)} to ${r2(winR)} with its chamfer; the thumb pad X ${P.thumbPadX[0]} to ${P.thumbPadX[1]} on the X- border under the right thumb, the button above it; the symbol from X ${P.symbolRearAt[0]}, ${P.symbolRearH} mm tall, on the X+ border${P.rearFacePlain ? "; BOTH OFF since the fortieth cut, the rear face is plain on the bed" : ""}`);
}
check("layer grooves leave the wall", P.wall - P.grooveD >= 4.0, `${P.grooveD} mm V-grooves at ${P.grooveP} mm pitch in a ${P.wall} mm wall`);
// The cover in its window: the stops, the teeth, the arms.
{
  const [p0x, p0y, p1x, p1y] = FACE.panel, sx0 = p0x + P.sliderClr, sx1 = p1x - P.sliderClr;
  // The rims are the stops: at each stop the cover lies on its rim, and
  // 0.05 past it the cover is in the rim.
  const rimTop = box(p0x + 4, p1y - 0.3, FACE.floorZ + 0.1, p1x - 4, p1y + 1.0, FACE.trackTop - 0.1);
  const rimBot = box(p0x + 4, p0y - 1.0, FACE.floorZ + 0.1, p1x - 4, p0y + 0.3, FACE.trackTop - 0.1);
  const inRim = (rim, c) => vol(face.intersect(rim), c);
  check("closed, the cover lies on the top rim", inRim(rimTop, cover) < 1e-3 && inRim(rimTop, cover.translate([0, 0.05, 0])) > 0.05,
    `its top edge at Y ${r2(FACE.closedY1)}, the window's top rim at ${r2(p1y)}: ${inRim(rimTop, cover.translate([0, 0.05, 0])).toFixed(3)} mm^3 of rim in it 0.05 higher (the rims stood 0.5 off, and the cover hung anywhere in that)`);
  check("stowed, the cover lies on the bottom rim", inRim(rimBot, coverOpen) < 1e-3 && inRim(rimBot, coverOpen.translate([0, -0.05, 0])) > 0.05,
    `its bottom edge at Y ${r2(FACE.openY0)}, the window's bottom rim at ${r2(p0y)}`);
  // At each stop each bump rests on its tooth's far ramp, pressed, so the
  // ramp pushes the cover into the rim; the contact is on the ramp, not on
  // the land and not past the ramp's foot.
  const th = (P.sliderToothDeg * Math.PI) / 180, R = P.sliderBumpR, rad = (x) => (x * Math.PI) / 180;
  const along = (t) => t.restOff - t.restR * Math.sin(rad(t.restDeg));    // the contact's distance down the rest ramp from the land
  const restRamp = (t) => (t.name === "upper" ? t.rampHi : t.rampLo);
  const closed = vol(face, cover), open = vol(face, coverOpen), mid = vol(face, coverMid);
  check("at each stop the bumps rest pressed on the teeth's far ramps", closed > 0.02 && open > 0.02 && FACE.teeth.every((t) => along(t) > 0.05 && along(t) < restRamp(t) - 0.05),
    `${closed.toFixed(3)} mm^3 closed and ${open.toFixed(3)} stowed shared with the teeth (the arms' press, drawn unsprung); ` + FACE.teeth.map((t) => `${t.name}: the bump's R${t.restR} side pressed ${t.press} on the ${t.restDeg} degree ramp, ${r2(along(t))} along its ${r2(restRamp(t))}`).join("; "));
  // Between the stops: free, but for one tooth near each end.
  const sweep = [];
  for (let d = 0.25; d < FACE.travel - 0.1; d += 0.25) sweep.push([d, vol(face, cover.translate([0, -d, 0]))]);
  const free = sweep.filter(([, v]) => v < 1e-3);
  const firstFree = free.length ? free[0][0] : NaN, lastFree = free.length ? free[free.length - 1][0] : NaN;
  const freeRun = sweep.filter(([d]) => d >= firstFree && d <= lastFree).every(([, v]) => v < 1e-3);
  check("between the clicks the cover touches nothing", mid < 1e-4 && freeRun && firstFree <= 4.0 && FACE.travel - lastFree <= 4.0 && sweep.some(([d, v]) => d < firstFree && v > 0.05) && sweep.some(([d, v]) => d > lastFree && v > 0.05),
    `${sweep.length} positions 0.25 apart: a tooth under each bump for the first ${r2(firstFree)} mm and the last ${r2(FACE.travel - lastFree)} mm of the ${r2(FACE.travel)}, nothing between (the leaves pressed the flanks over 16 of 19 mm)`);
  const sideways = [-0.09, 0.09].map((dx) => vol(face, coverMid.translate([dx, 0, 0])));
  check("mid-travel, the cover's play on the rail touches nothing", Math.max(...sideways) < 1e-3, `0.09 either way in X: ${sideways.map((v) => v.toFixed(4)).join(" and ")} mm^3; the bumps ${r2(P.sliderClr + P.sliderChannelD - P.sliderBumpOut)} off the channels' backs`);
  // The rail and its groove: the rail in material the window's full
  // height, the groove open through the cover's back, the rail inside the
  // groove at both stops and between, between cells 2 and 3.
  {
    const railX = (FACE.panel[0] + FACE.panel[2]) / 2 + FACE.railOff, [rw, rh] = P.sliderRail, [gw, gd] = P.sliderGroove;
    const rail = box(railX - rw / 2 + 0.1, FACE.panel[1] + 0.5, FACE.floorZ + 0.05, railX + rw / 2 - 0.1, FACE.panel[3] - 0.5, FACE.floorZ + rh - 0.05);
    check("the rail stands on the floor the window's full height", vol(face, rail) > rail.volume() * 0.98, `${rw} x ${rh} at X ${r2(railX)}, from Y ${r2(FACE.panel[1])} to ${r2(FACE.panel[3])}, joined to both rims`);
    const cb = cover.boundingBox();
    const gx = (cb.min[0] + cb.max[0]) / 2 + FACE.railOff;
    openProbe("the groove is open through the cover's back, end to end", box(gx - gw / 2 + 0.1, cb.min[1] - 0.2, cb.min[2] - 0.2, gx + gw / 2 - 0.1, cb.max[1] + 0.2, cb.min[2] + gd - 0.1), `${gw} x ${gd} in the back, ${FACE.railOff} right of the cover's centre`, cover);
    const railFull = box(railX - rw / 2, FACE.panel[1], FACE.floorZ, railX + rw / 2, FACE.panel[3], FACE.floorZ + rh);
    check("the rail runs in the groove at both stops and between", vol(railFull, cover) < 1e-3 && vol(railFull, coverOpen) < 1e-3 && vol(railFull, coverMid) < 1e-3 && Math.abs(gx - railX) < 1e-3 && (gw - rw) / 2 >= 0.1 - 1e-9 && gd - rh >= 0.2 - 1e-9,
      `${r2((gw - rw) / 2)} a side, ${r2(gd - rh)} over the rail; the groove on the rail; guided over its whole ${P.sliderH} under the thumb, so the push cannot yaw it`);
    const nearest = Math.min(...P.cameraXs.map((x) => Math.abs(x - railX) - FACE.boreR - P.cellSink));
    const cellMid = P.cameraXs.reduce((a, b) => a + b, 0) / P.cameraXs.length;
    check("the rail runs down the middle of the four cells", Math.abs(railX - cellMid) < 1e-9 && Math.abs(gx - cellMid) < 1e-6 && Math.abs(FACE.railOff) < 0.05,
      `the rail and the groove at X ${r2(railX)}, the cells' middle ${r2(cellMid)}; ${Math.abs(FACE.railOff).toFixed(3)} from the window's centre (it stood 1.5 right of it as an orientation key; the thumb lip and the wordmark show which way up)`);
    check("the rail sits between cells 2 and 3", nearest >= 1.0 && P.sliderClr >= (gw - rw) / 2 + 0.1, `${r2(nearest)} mm from the nearest cell's rim; the walls stand ${P.sliderClr} off the cover, more than the rail's ${r2((gw - rw) / 2)}, so the rail is the guide`);
  }
  // The bumps sit under the cover's bevels, and under the channels'
  // ceilings with the cover's play.
  const flankTop = P.sliderT - Math.max(...P.sliderBevel);
  const ceilAtTip = P.sliderChannelTop - (P.sliderBumpOut + 0.1 - P.sliderClr);
  check("the bumps run under the bevels and the channels' ceilings", P.sliderBumpTop <= flankTop - 0.3 + 1e-9 && P.sliderBumpTop - 0.5 <= ceilAtTip - 0.3 + 1e-9 && P.sliderChannelTop <= P.panelDepth - FACE.lipZ[0] + 0.03,
    `the bump ${P.sliderBumpTop} tall, full out to ${r2(P.sliderBumpTop - 0.5)}; the flank to ${r2(flankTop)}; the ceiling ${r2(ceilAtTip)} over the bump's tip with 0.1 of play; the channel's mouth ends at the lip's underside`);
  // The walls: two teeth each, the channel open between them.
  for (const [name, wx, s] of [["left", p0x, -1], ["right", p1x, 1]]) {
    const X = (u) => wx + s * u, xs = (a, b) => [Math.min(X(a), X(b)), Math.max(X(a), X(b))];
    const zLo = FACE.floorZ + P.sliderChannelFloor + 0.05, zHi = FACE.floorZ + P.sliderChannelTop - P.sliderChannelD - 0.1;
    for (const t of FACE.teeth) {
      const [xa, xb] = xs(0.05, P.sliderChannelD - 0.05);
      const tooth = box(xa, t.land[0] + 0.05, zLo, xb, t.land[1] - 0.05, zHi);
      check(`the ${name} wall's ${t.name} tooth stands`, vol(face, tooth) > tooth.volume() * 0.97, `its land from Y ${r2(t.land[0])} to ${r2(t.land[1])} at the wall's face, its ramps ${t.degLo} and ${t.degHi} degrees, ${r2(t.rampLo)} and ${r2(t.rampHi)} long`);
    }
    const [xa, xb] = xs(0.1, P.sliderChannelD - 0.1);
    openProbe(`the ${name} wall's channel is open between the teeth`, box(xa, FACE.teeth[1].base[1] + 0.1, zLo, xb, FACE.teeth[0].base[0] - 0.1, zHi), `${P.sliderChannelD} deep from Y ${r2(FACE.teeth[1].base[1])} to ${r2(FACE.teeth[0].base[0])}`, face);
  }
  // The arms: in PETG, in the print plane. Stiffness at the bump, the
  // strain at the crest and when the cover is pressed in under a lip, the
  // click under the thumb and the hold into the rim against the cover's
  // weight.
  const at = P.sliderArmT, sw = P.sliderArmSlit, rk = P.sliderArmKeyR, L = P.sliderArmRoot - rk - P.sliderBumpY;
  const b = P.sliderT - P.bedChamfer - P.sliderBevel[0] / 2;
  const kOf = (t) => 3 * 2000 * (b * t ** 3 / 12) / L ** 3, k = kOf(at);
  const peak = P.sliderBumpOut - P.sliderClr, fold = P.sliderBevel[0] - P.sliderClr;
  const strain = (d) => 3 * at * d / (2 * L ** 2);
  const phi = (mu) => Math.atan(mu);
  const C = SLIDE.clicks(at);
  const openClick = C.open, closeClick = C.close;
  const hold = (t) => k * t.press * Math.tan(rad(t.restDeg));
  const grams = cover.volume() * 1.27e-3;
  const holdG = (t) => (2 * hold(t)) / (grams * 9.81e-3);
  const [up, lo] = FACE.teeth;
  check("the arms click and hold inside PETG's limit, the closed stop the firmer", strain(fold) <= 0.025 && openClick >= 3.5 && openClick <= 6.5 && openClick >= 1.3 * closeClick && C.unstow >= 2 && holdG(up) >= 5 && holdG(lo) >= 5 && Math.abs(SLIDE.maxPress() - peak) < 0.02,
    `${at} wide, ${r2(L)} from the keyhole to the bump: about ${r2(k)} N/mm (E 2.0 GPa); ${(100 * strain(peak)).toFixed(2)} % strain over a crest (${peak}), ${(100 * strain(fold)).toFixed(2)} % pressed in under a lip (${r2(fold)}). From the tooth-shape model, both arms, friction 0.3: ${r2(openClick)} N to open from closed, ${r2(closeClick)} N to close (the bump's R${P.sliderBumpR} side), ${r2(C.unstow)} N to leave stowed, ${r2(C.stow)} N to stow; ${r2(2 * hold(up))} N into the top rim at rest (${r2(holdG(up))} g on a ${r2(grams)} g cover), ${r2(2 * hold(lo))} N into the bottom rim (${r2(holdG(lo))} g)`);
  for (const [name, edge, dir] of [["left", sx0, 1], ["right", sx1, -1]]) {
    const [xa, xb] = [edge + dir * at, edge + dir * (at + sw)].sort((p, q) => p - q);
    openProbe(`the ${name} arm's slit is open`, box(xa + 0.1, FACE.closedY0 - 0.5, FACE.floorZ - 0.5, xb - 0.1, FACE.closedY0 + P.sliderArmRoot - rk - 0.1, FACE.floorZ + P.sliderT + 1), `${sw} wide from the bottom edge to the keyhole, R${rk} at ${P.sliderArmRoot}, room for the ${r2(fold)} fold`, cover);
    const [ya, yb] = [edge + dir * 0.1, edge + dir * (at - 0.1)].sort((p, q) => p - q);
    const arm = box(ya, FACE.closedY0 + 3.2, FACE.floorZ + P.bedChamfer + 0.05, yb, FACE.closedY0 + P.sliderArmRoot - 0.5, FACE.floorZ + 1.9);
    check(`the ${name} arm stands`, vol(cover, arm) > arm.volume() * 0.97, `${at} x ${P.sliderArmRoot} along the flank`);
  }
  {
    const keyX1 = sx0 + at + 2 * rk, keyY0 = FACE.closedY0 + P.sliderArmRoot - 2 * rk;
    const clear = markBox.x >= sx0 + at + sw + 0.3 && (markBox.x >= keyX1 + 0.3 || markBox.y + markBox.h <= keyY0 - 0.3);
    check("the slits and keyholes clear the wordmark and the bumps stay on their arms", clear && P.sliderBumpRLo >= 0.5 && P.sliderBumpOut <= P.sliderBumpRLo + 0.2,
      `the wordmark starts ${r2(markBox.x - sx0 - at - sw)} past the left slit and ends ${r2(keyY0 - markBox.y - markBox.h)} below the keyhole; each bump cut to its ${at} arm, its sides R${P.sliderBumpRLo} and R${P.sliderBumpR} reaching ${P.sliderBumpOut} past the edge`);
  }
  // The thumb lip's top edge chamfered: a lining rides over it; the thumb
  // still has square face above the face's front.
  check("the thumb lip rides a pocket's lining and keeps a face for the thumb", P.coverLip[1] - P.coverLipChamfer >= 1.5 && P.coverLipAboveFace - P.coverLipChamfer >= 0.5,
    `its top edge chamfered ${P.coverLipChamfer} at 45 degrees; ${r2(P.coverLipAboveFace - P.coverLipChamfer)} of square face above the face's front and the chamfer over it; ${r2(P.coverLip[1] - P.coverLipChamfer)} of lip left across the top; with the closed stop the firmer (${r2(openClick)} N against ${r2(closeClick)})`);
  // A 0.4 mm nozzle: every small feature of the slide measured in lines of
  // nozzleLine. Solid features need three lines (two perimeters and a
  // core), gaps two, walls between a gap and an engraving one.
  {
    const ln = P.nozzleLine, armMin = Math.min(P.sliderArmT, P.sliderArmSoft, P.sliderArmFirm), armMax = Math.max(P.sliderArmT, P.sliderArmSoft, P.sliderArmFirm);
    const wordWall = P.markLeft - (armMax + sw);
    const items = [
      ["the thinnest arm (T08)", armMin, 3 * ln - 0.05], ["the rail", P.sliderRail[0], 3 * ln], ["a tooth's land", P.sliderToothLand, 2 * ln],
      ["a lip, across", P.sliderBevel[0], 2 * ln], ["the bump's tight side, radius", P.sliderBumpRLo, ln], ["the thumb lip, across", P.coverLip[1] - P.coverLipChamfer, 3 * ln],
      ["the slit, a gap", sw, 2 * ln], ["the channel, a gap", P.sliderChannelD, 2 * ln], ["the wall from the firmest slit to the wordmark", wordWall, ln],
      ["the rail's groove, a gap", P.sliderGroove[0], 3 * ln],
    ];
    const bad = items.filter(([, v, need]) => v < need - 1e-9);
    check("the slide prints with a 0.4 mm nozzle", bad.length === 0,
      items.map(([n, v, need]) => `${n} ${r2(v)} (${r2(v / ln)} lines, needs ${r2(need)})`).join("; ") + `. The fit that a 0.4 nozzle's accuracy can close is the rail in its groove, ${r2((P.sliderGroove[0] - P.sliderRail[0]) / 2)} a side: T07 says; 1.9 is the next groove`);
  }
  // Print tolerance: the rail's 0.1 of play and 0.1 of print error a side.
  // The press at each stop can move 0.2 either way on one side; the pair
  // always keeps press, the arm never runs out of slit, and the flank never
  // reaches a wall.
  {
    const tol = 0.2;
    const worstTotal = Math.min(...FACE.teeth.map((t) => 2 * (t.press - 0.1)));
    const worstPeak = peak + tol;
    check("a tenth of print error and the rail's play still click and hold", worstTotal >= 0.15 && worstPeak <= sw - 0.15 && strain(worstPeak) <= 0.025 && P.sliderClr - tol >= 0.1 - 1e-9,
      `the pair's press at a stop never below ${r2(worstTotal)} (one side may reach 0); the press over a crest up to ${r2(worstPeak)} in a ${sw} slit at ${(100 * strain(worstPeak)).toFixed(2)} % strain; the flank at least ${r2(P.sliderClr - tol)} off the wall`);
  }
  // Heat and wear on the PLA face, now: a hot day softens the teeth under
  // their standing load and the crests wear. The design fails safe: with
  // the rest press gone and 0.1 worn off a crest, the rims still stop the
  // cover, the lips still hold it, and it still clicks.
  {
    const W = SLIDE.clicks(at, 0.3, 0.1), wornOpen = W.open, wornClose = W.close;
    const F = k * P.sliderClosedRestPress / Math.cos(rad(P.sliderClosedLeaveDeg)), Lc = P.sliderBumpTop - 0.5 - bumpFootChamfer(P) + 0.5;
    const Es = 1 / ((1 - 0.36 ** 2) / 2000 + (1 - 0.36 ** 2) / 3500);
    const pHertz = Math.sqrt((F * Es) / (Math.PI * P.sliderBumpRLo * Math.max(Lc, 0.5)));
    check("heat and wear on the PLA teeth fail safe", wornOpen >= 2 && wornClose >= 1.2 && pHertz <= 35,
      `with the rest press lost and 0.1 off each crest it still clicks, ${r2(wornOpen)} N to open and ${r2(wornClose)} to close, and the rims and lips stop and hold it as before; the standing contact at the closed stop about ${r2(pHertz)} MPa on PLA (the bump's R${P.sliderBumpRLo} side, a line ${r2(Lc)} long under ${r2(F)} N), about half PLA's compressive yield at room temperature`);
  }
  // The planned materials: the face in PETG, PETG on PETG grips harder
  // (friction about 0.5): the clicks rise, and no ramp may self-lock.
  {
    const PG = SLIDE.clicks(at, 0.5), petgOpen = PG.open, petgClose = PG.close;
    const lock = Math.max(P.sliderClosedLeaveDeg, P.sliderToothDeg) + phi(0.5) * 180 / Math.PI;
    check("with the face in PETG the slide still clicks and nothing self-locks", petgOpen <= 10 && lock <= 75,
      `PETG on PETG at friction 0.5: about ${r2(petgOpen)} N to open and ${r2(petgClose)} to close with B01's arms (T08's about ${r2(SLIDE.clicks(P.sliderArmSoft, 0.5).open)}); the steepest ramp plus friction ${r2(lock)} degrees, far from 90; reprint P3 with the PETG face and choose again`);
  }
  // The lips: the window's whole height but for one gap a side, so the
  // cover is held along its height at both stops, and the stowed bump has
  // its way in from the front.
  const lipCover = (y0, y1) => {
    let n = 0, hit = 0;
    for (let y = y0 + 0.25; y < y1; y += 0.5, n++) {
      const pr = [box(p0x + 0.3, y - 0.05, FACE.trackTop - 0.4, p0x + 0.5, y + 0.05, FACE.trackTop - 0.1), box(p1x - 0.5, y - 0.05, FACE.trackTop - 0.4, p1x - 0.3, y + 0.05, FACE.trackTop - 0.1)];
      if (pr.every((p) => vol(face, p) > p.volume() * 0.9)) hit++;
    }
    return hit / n;
  };
  const lipClosed = lipCover(FACE.closedY0 + P.sliderCornerR, FACE.closedY1 - P.sliderCornerR), lipOpen = lipCover(FACE.openY0 + P.sliderCornerR, FACE.openY1 - P.sliderCornerR);
  // Held at each stop: the longest run of lip that still overlaps the
  // cover's bevel by 0.3 (the corner arcs take some of the 0.7 away). The
  // bar between the arms is rigid, so a lifted end pivots about that run:
  // the far end can rise the lips' 0.2 of play times the cover's height
  // over the run.
  const R3s = P.sliderCornerR, overlap0 = P.sliderBevel[0] - P.sliderClr;
  const arcRecess = (r) => (r < R3s ? R3s - Math.sqrt(R3s ** 2 - (R3s - r) ** 2) : r > P.sliderH - R3s ? R3s - Math.sqrt(R3s ** 2 - (r - (P.sliderH - R3s)) ** 2) : 0);
  const heldRun = (y0) => {
    let best = 0, run = 0;
    for (let r = 0.125; r < P.sliderH; r += 0.25) {
      const y = y0 + r, prs = [box(p0x + 0.3, y - 0.05, FACE.trackTop - 0.4, p0x + 0.5, y + 0.05, FACE.trackTop - 0.1), box(p1x - 0.5, y - 0.05, FACE.trackTop - 0.4, p1x - 0.3, y + 0.05, FACE.trackTop - 0.1)];
      const lip = prs.every((q) => vol(face, q) > q.volume() * 0.9) && overlap0 - arcRecess(r) >= 0.3;
      run = lip ? run + 0.25 : 0; best = Math.max(best, run);
    }
    return best;
  };
  const runClosed = heldRun(FACE.closedY0), runOpen = heldRun(FACE.openY0);
  const lift = (run) => (P.panelDepth - P.sliderT) * P.sliderH / run;
  check("the lips hold the cover at both stops", runClosed >= 5 && runOpen >= 5 && lift(runClosed) <= 0.5 && lift(runOpen) <= 0.5,
    `the longest held run a side ${r2(runClosed)} mm closed and ${r2(runOpen)} stowed: pried at its free end the cover rises at most ${r2(lift(runClosed))} and ${r2(lift(runOpen))} mm, well inside the 1.0 of bevel under each lip (stowed it was 3.9 of 10.5 mm a side, and shaken the cover flew off); the lips over ${Math.round(100 * lipClosed)} % of the straight flank closed, ${Math.round(100 * lipOpen)} % stowed; the gap Y ${r2(FACE.lipGap[0])} to ${r2(FACE.lipGap[1])}`);
  // Loading: at the loading position every height of the cover's flank
  // that meets a lip must get under it by folding its arm within PETG's
  // limit; the corner arcs give some of the 0.7 for free; above the slit
  // nothing folds, so there must be no lip at all.
  {
    const slitEnd = P.sliderArmRoot - rk, need = P.sliderBevel[0] - P.sliderClr, R3 = P.sliderCornerR;
    const recess = (r) => (r < R3 ? R3 - Math.sqrt(R3 ** 2 - (R3 - r) ** 2) : r > P.sliderH - R3 ? R3 - Math.sqrt(R3 ** 2 - (r - (P.sliderH - R3)) ** 2) : 0);
    let worst = 0, worstAt = 0, blocked = [];
    for (let r = 0.25; r < P.sliderH; r += 0.25) {
      const y = FACE.loadY0 + r;
      const pr = box(p0x + 0.3, y - 0.05, FACE.trackTop - 0.4, p0x + 0.5, y + 0.05, FACE.trackTop - 0.1);
      if (vol(face, pr) < pr.volume() * 0.5) continue;                  // no lip here
      const bumpThere = Math.abs(r - P.sliderBumpY) < P.sliderBumpR ? P.sliderBumpOut - P.sliderClr + need : 0;
      const fold = Math.max(0, Math.max(need, bumpThere) - recess(r));
      if (fold === 0) continue;
      if (r >= slitEnd) { blocked.push(r2(r)); continue; }
      const e = strain(fold) * (L / (slitEnd - r)) ** 2;               // a cantilever's root strain for a fold at distance a: 3 t d / 2 a^2
      if (e > worst) [worst, worstAt] = [e, r];
    }
    const bumpY = FACE.loadY0 + P.sliderBumpY;
    const bumpFree = bumpY - P.sliderBumpR > FACE.teeth[1].base[1] && bumpY + P.sliderBumpR < FACE.teeth[0].base[0];
    check("the cover presses in from the front at the loading position", blocked.length === 0 && worst <= 0.025 && bumpFree && FACE.loadY0 > FACE.openY0 && FACE.loadY0 < FACE.closedY0,
      `its bottom edge at Y ${r2(FACE.loadY0)} (stowed ${r2(FACE.openY0)}, closed ${r2(FACE.closedY0)}): its top ${r2(P.sliderH - P.sliderLoadStiff)} and its bumps over the gap; the arms fold ${r2(need)} under the rest of the lips, ${(100 * worst).toFixed(2)} % strain at worst (${r2(worstAt)} up); ${blocked.length ? "a lip over the rigid top at " + blocked.join(", ") : "no lip over the rigid top"}; the bumps drop into the channel at Y ${r2(bumpY)}, clear of the teeth`);
  }
  check("the thumb lip is on the cover's axis", Math.abs(P.coverLipLeft + P.coverLip[0] / 2 - (FACE.panel[2] - FACE.panel[0] - 2 * P.sliderClr) / 2) < 0.5 && markBox.x + markBox.w <= FACE.panel[0] + P.sliderClr + P.coverLipLeft - 0.2,
    `the lip's centre ${r2(P.coverLipLeft + P.coverLip[0] / 2)} from the bar's left end, the bar ${r2(FACE.panel[2] - FACE.panel[0] - 2 * P.sliderClr)} wide: the push cannot yaw it; the wordmark ends ${r2(FACE.panel[0] + P.sliderClr + P.coverLipLeft - markBox.x - markBox.w)} before the lip`);
  check("cover travel is positive and the cover stows on the rim", FACE.travel > 10 && Math.abs(FACE.openY0 - FACE.panel[1]) < 1e-9 && Math.abs(FACE.closedY1 - FACE.panel[3]) < 1e-9, `${r2(FACE.travel)} mm down from Y ${r2(FACE.closedY0)}; stowed bottom edge at Y ${r2(FACE.openY0)}, panel from Y ${r2(FACE.panel[1])}`);
  check("wordmark fits under the lip", markBox.y > FACE.closedY0 + 0.8 && markBox.y + markBox.h < FACE.closedY1 - P.coverLip[1] - 0.6 && markBox.w < (FACE.panel[2] - FACE.panel[0]) - 10,
    `${r2(markBox.w)} x ${r2(markBox.h)} mm engraved ${P.markDepth}; "odd jobs" at ${P.markW} mm has strokes about ${r2(1.3 * P.markW / 30)} mm, floor ${P.markMinStroke}`);
  check("wordmark strokes clear one nozzle line with margin", 1.3 * P.markW / 30 >= P.markMinStroke, `about ${r2(1.3 * P.markW / 30)} mm, engraved ${P.markDepth}`);
  {
    const d = P.sideGripD, h = d * 1.25, n = Math.round((P.sideGripZ[1] - P.sideGripZ[0]) / P.grooveP) + 1;
    const onRhythm = [P.sideGripZ[0], P.sideGripZ[1]].every((z) => Math.abs(((z - P.grooveZ[0]) / P.grooveP) - Math.round((z - P.grooveZ[0]) / P.grooveP)) < 1e-6);
    check("the grip is on the right hand's side wall, the body's grooves cut deeper", onRhythm && 2 * h < P.grooveP && P.wall - d >= 4.0 && P.sideGripZ[0] - h > P.qsBridgeFront + 2.5 && P.sideGripZ[1] + h < Z.plateFront && P.sideGripY[0] >= XY.outer[1] + P.cornerR && P.sideGripY[1] <= XY.outer[3] - P.cornerR,
      `${n} grooves on the X- wall ${d} deep against the body's ${P.grooveD}, Z ${P.sideGripZ[0]} to ${P.sideGripZ[1]}, Y ${P.sideGripY[0]} to ${P.sideGripY[1]}: ${r2(2 * h)} wide on the ${P.grooveP} pitch, ${r2(P.wall - d)} of wall left; clear of the latch's bridge and the face's joint; the front's old grip at the X+ end is gone`);
  }
}
// The shutter: the closed bore, the step all round, the chamber open
// through the plate, the switch's passage through its rear wall back to
// the ledge, the flat floor and the leg channels with their crush ribs;
// the arithmetic that puts the actuator under the flange and the plunger
// inside the chamber; the order of operations swept, the switch from the
// rear; the face only a cover.
const shellV = PLACE.toVirt(shell), faceV = PLACE.toVirt(face), openProbeG = openProbe;
{
  const shell = shellV, face = faceV, openProbe = (n, pr, d, sol = shell) => openProbeG(n, pr, d, sol);
  const X = P.shutterX, Zc = SHUTTER.Zc, T = SHUTTER, rF = T.rF, rG = T.rG;
  const hS = P.shutterSwitchBody[2], wS = P.shutterSwitchBody[0], dS = P.shutterSwitchBody[1];
  openProbe("shutter bore open through the deck, round, from the step up", cylY(X, T.guideBottom + 0.1, Zc, rG - 0.3, P.shutterGuideLen + 0.5, 32),
    `${P.shutterActuatorGuideD} round, ${P.shutterGuideLen} deep, a flat ceiling ${P.shutterGuideCeil} behind its rear half below its last ${P.shutterGuideRound}; the ${P.shutterPressCapD} cap comes up into it from the chamber`);
  {
    const front = box(X - 3, T.guideBottom + 0.2, Zc + rG + P.shutterGuideRib[0] + 0.1, X + 3, oy1 - P.shutterCollarDepth - 0.2, Z.plateFront - 0.1);
    check("the bore is closed toward the face by the shell", vol(shell, front) > front.volume() * 0.97 && Z.plateFront - (Zc + rG) >= 1.2,
      `${r2(Z.plateFront - (Zc + rG))} mm of deck between the bore and the face's back: the face no longer guides the cap (it was the slot's front wall, 0.4 off the cap)`);
  }
  openProbe("shutter chamber open from its rear end out through the plate", box(X - rF + 0.1, T.floorTop + 0.1, T.chamberZ0 + 0.1, X + rF - 0.1, T.guideBottom - 0.1, Z.plateFront + 0.3),
    `${r2(2 * rF)} wide, ${r2(T.chamberH)} tall from the floor at Y ${r2(T.floorTop)} to the step at ${r2(T.guideBottom)}, from Z ${r2(T.chamberZ0)} to the front`);
  openProbe("the switch's passage open from the ledge through the chamber's rear wall", box(X - P.shutterPassageW / 2 + 0.1, T.floorTop + 0.1, T.passageZ0 + 0.1, X + P.shutterPassageW / 2 - 0.1, T.passageTop - 0.1, T.chamberZ0 + 0.5),
    `${P.shutterPassageW} wide, ${r2(T.passageTop - T.floorTop)} tall from the floor's level, from the ledge at Z ${r2(T.passageZ0)} through the front cavity's ceiling and the pod's rear wall into the chamber at ${r2(T.chamberZ0)}: the switch's way in from the cavity (fifty-third cut)`);
  {
    const sides = [-1, 1].map((s) => cube(X + (s < 0 ? -(rF - 0.1) : rG + 0.1), T.guideBottom + 0.1, Zc - 1, rF - rG - 0.2, 0.9, 2));
    const rearLip = box(X - 3, T.guideBottom + 0.1, Zc - rF + 0.1, X + 3, T.guideBottom + 1.0, Zc - rG - P.shutterGuideCeil - 0.1);
    const frontLip = box(X - 3, T.guideBottom + 0.1, Zc + rG + 0.1, X + 3, T.guideBottom + 1.0, Zc + P.shutterActuatorFlangeD / 2 - 0.1);   // the deck between the bore and the plate's front, over the flange's front
    check("the step holds the flange all round", [...sides, rearLip, frontLip].every((l) => vol(shell, l) > l.volume() * 0.95) && T.lip >= 1.2,
      `${r2(rF - rG)} mm of step round the bore, the flange ${r2(T.lip)} over it at the sides, the rear and now the front: the plunger cannot leave through the deck, nor walk toward the face`);
    const half = P.shutterLegX - P.shutterLegSlot[0] / 2 - 0.1;   // the floor between the two channels
    const floor = box(X - half, T.podInnerY + 0.05, Zc - 2.0, X + half, T.seatTop - 0.05, Zc + 2.0);
    check("the floor carries the press", vol(shell, floor) > floor.volume() * 0.98 && P.shutterFloor >= 1.5 && half >= 1.0, `${P.shutterFloor} mm of pod under the switch's base, ${r2(2 * half)} wide between the ${P.shutterLegSlot[0]} leg channels`);
    const pw = P.shutterPassageW / 2;
    const rearSides = [-1, 1].map((s) => box(s < 0 ? X - rF + 0.5 : X + pw + 0.3, T.floorTop + 0.5, T.chamberZ0 - 1.0, s < 0 ? X - pw - 0.3 : X + rF - 0.5, T.guideBottom - 0.5, T.chamberZ0 - 0.1));
    const rearTop = box(X - rF + 0.5, T.passageTop + 0.3, T.chamberZ0 - 1.0, X + rF - 0.5, T.guideBottom - 0.5, T.chamberZ0 - 0.1);
    check("the chamber is closed at the rear but for the passage", [...rearSides, rearTop].every((b) => vol(shell, b) > b.volume() * 0.98) && T.chamberZ0 >= SHUTTER.podBottomZ + 2.0,
      `${r2(T.chamberZ0 - SHUTTER.podBottomZ)} mm of pod behind the flange's rear edge, beside and above the ${P.shutterPassageW} x ${r2(T.passageTop - T.floorTop)} passage`);
    const wS0 = P.shutterSwitchBody[0], dS0 = P.shutterSwitchBody[1], hS0 = P.shutterSwitchBody[2];
    check("the passage guides the switch onto the funnels and leaves it room to rise", P.shutterPassageW - wS0 >= 1.0 && (P.shutterPassageW - wS0) / 2 + P.shutterLegT / 2 <= P.shutterLegSlot[0] / 2 - 0.2 && T.passageTop - (T.floorTop + hS0) >= 0.2 && SHUTTER.podBottomZ - T.passageZ0 >= dS0 + 2.0 && oy1 - T.passageTop >= 2.0 && P.shutterFloorLead >= 0.4,
      `${r2((P.shutterPassageW - wS0) / 2)} of slop a side for the ${wS0} switch: a leg lands ${r2((P.shutterPassageW - wS0) / 2 + P.shutterLegT / 2)} off its line at worst, inside the ${P.shutterLegSlot[0]} channel, and the ${P.shutterLegFunnel} flares take a bent one; ${r2(T.passageTop - (T.floorTop + hS0))} over its top; the passage ${r2(SHUTTER.podBottomZ - T.passageZ0)} long from the pod's rear face (${r2(Z.carrierFront - T.passageZ0)} of it behind the ledge) for the ${dS0} deep switch to rise in blind, ${r2((SHUTTER.podBottomZ - T.passageZ0 - dS0) / 2)} fore and aft; ${r2(oy1 - T.passageTop)} of top wall over the passage; the floor's rear edge chamfered ${P.shutterFloorLead}`);
    const door = box(X - rF + 0.2, T.floorTop + 0.2, Z.plateFront + 0.05, X + rF - 0.2, T.guideBottom - 0.2, Z.plateFront + 0.8);
    check("the face covers the mouth", vol(face, door) > door.volume() * 0.98,
      `the face's back over the ${r2(2 * rF)} x ${r2(T.chamberH)} mouth: a cover for the switch's leads, touching nothing; face off, the button and the switch come out the front`);
  }
  // The leg channels, their crush ribs, and where the front legs stop.
  for (const s of [-1, 1]) {
    const cx = X + s * P.shutterLegX, gap = P.shutterLegT - P.shutterLegCrush, w = P.shutterLegSlot[0] / 2;
    const ribZ0 = T.legStopZ - P.shutterRibLen - (w - gap / 2);   // the rib channel's lead-in starts here; the other channel is plain to its wall
    const zW = s === P.shutterRibSide ? T.legStopZ : T.legStopZ + P.shutterLeadWallAhead;   // this channel's front wall
    openProbe(`leg channel ${s < 0 ? "-X" : "+X"} open through the floor from the pod's rear to its crush ribs`,
      box(cx - w + 0.1, T.podInnerY - 0.2, SHUTTER.podBottomZ - 0.2, cx + w - 0.1, T.floorTop - 0.05, ribZ0 - 0.1),   // within the floor: the chamber's rear wall stands on the floor beside the passage, over the channels' outer halves
      `${P.shutterLegSlot[0]} wide, from the pod's rear face to the crush ribs: the legs ride in it from the rear, the leads hang through it into the cavity`);
    /* Probed at mid-flare, where the channel is the slot plus one funnel
     * width and widens from there to the pod's rear face. */
    const fh = w + P.shutterLegFunnel / 2 - 0.1;
    const funnel = box(cx - fh, T.podInnerY - 0.2, SHUTTER.podBottomZ + P.shutterLegFunnel / 2 - 0.3, cx + fh, T.floorTop - 0.05, SHUTTER.podBottomZ + P.shutterLegFunnel / 2);
    check(`leg channel ${s < 0 ? "-X" : "+X"} flares at the pod's rear`, vol(shell, funnel) < 1e-3 && P.shutterLegFunnel >= 0.8,
      `${r2(P.shutterLegSlot[0] + 2 * P.shutterLegFunnel)} wide at the pod's rear face, ${P.shutterLegSlot[0]} from ${P.shutterLegFunnel} in: a leg off its line is led in (${vol(shell, funnel).toFixed(3)} mm^3 of shell in the probe)`);
    if (s === P.shutterRibSide) {
      const slit = box(cx - gap / 2 + 0.02, T.podInnerY + 0.1, T.legStopZ - P.shutterRibLen + 0.05, cx + gap / 2 - 0.02, T.floorTop - 0.15, T.legStopZ - 0.05);
      const ribL = box(cx - w + 0.1, T.podInnerY + 0.1, T.legStopZ - P.shutterRibLen + 0.05, cx - gap / 2 - 0.05, T.floorTop - 0.15, T.legStopZ - 0.05);
      const ribR = box(cx + gap / 2 + 0.05, T.podInnerY + 0.1, T.legStopZ - P.shutterRibLen + 0.05, cx + w - 0.1, T.floorTop - 0.15, T.legStopZ - 0.05);
      check(`the ${s < 0 ? "-X" : "+X"} channel's crush ribs grip the front leg`, vol(shell, slit) < 1e-3 && [ribL, ribR].every((r) => vol(shell, r) > r.volume() * 0.95) && P.shutterLegCrush > 0 && P.shutterLegCrush <= 0.15 && P.shutterRibLen >= 1.0,
        `over its front ${P.shutterRibLen} the channel is ${r2(gap)} for a ${P.shutterLegT} leg: ${P.shutterLegCrush} of crush, with a 45 degree lead-in behind; the only hold against a tug on the leads`);
    } else {
      /* The lead channel: full width to its front wall, which sits ahead
       * of the rib channel's so a wired front leg's joint never stops the
       * switch short of the ribs. */
      const end = box(cx - w + 0.1, T.podInnerY - 0.2, T.legStopZ - P.shutterRibLen, cx + w - 0.1, T.floorTop + 0.3, zW - 0.05);
      check(`the ${s < 0 ? "-X" : "+X"} channel runs full width to its front wall, ahead of the rib channel's, for the wired leg`, vol(shell, end) < 1e-3 && P.shutterLeadWallAhead >= (P.shutterLeadJoint - 0.7) / 2 + 0.1,
        `${P.shutterLegSlot[0]} wide to Z ${r2(zW)}, ${P.shutterLeadWallAhead} ahead of the rib channel's wall: a ${P.shutterLeadJoint} joint on the front leg stands ${r2((P.shutterLeadJoint - 0.7) / 2)} ahead of the leg's face and stops ${r2(P.shutterLeadWallAhead - (P.shutterLeadJoint - 0.7) / 2)} short of this wall; the bare leg sets the switch`);
    }
    const wall = box(cx - w + 0.1, T.podInnerY + 0.1, zW + 0.05, cx + w - 0.1, T.floorTop - 0.1, zW + 0.6);
    check(`leg channel ${s < 0 ? "-X" : "+X"} ends in a wall behind the plate's front`, vol(shell, wall) > wall.volume() * 0.95 && Z.plateFront - zW >= 1.5,
      `the floor solid from Z ${r2(zW)} on, the front wall ${r2(Z.plateFront - zW)} behind the plate's front face (its inner face at ${r2(Z.plateInner)}; the soldered build's wall is inside the plate): nothing of the switch passes the plate`);
  }
  {
    const switchCentreZ = T.legStopZ - 0.35 - P.shutterLegZ;   // the rib channel's front leg (0.7 along the channel) against its wall
    check("the front legs stop the switch under the cap", Math.abs(switchCentreZ - Zc) <= 0.1, `the rib channel ends at Z ${r2(T.legStopZ)}; the switch's centre at ${r2(switchCentreZ)}, the axis at ${r2(Zc)}`);
  }
  {
    const [rh] = P.shutterGuideRib;
    const ribs = [
      ...[-1, 1].map((s) => cube(X + (s < 0 ? -(rG - 0.05) : rG - rh + 0.05), T.guideBottom + 0.3, Zc - 0.3, rh - 0.1, 0.7, 0.6)),
      ...[-120, -60, 60, 120].map((phi) => cube(-0.3, T.guideBottom + 0.3, rG - rh + 0.05, 0.6, 0.7, rh - 0.1).rotate([0, phi, 0]).translate([X, 0, Zc])),
    ];
    check("the cap runs on six ribs in the bore", ribs.every((r) => vol(shell, r) > r.volume() * 0.9) && (P.shutterActuatorGuideD - P.shutterPressCapD) / 2 - rh > 0 && (P.shutterActuatorGuideD - P.shutterPressCapD) / 2 - rh <= 0.15,
      `six ${P.shutterGuideRib[0]} x ${P.shutterGuideRib[1]} ribs, one each side and two 60 degrees each side of the front and the rear; the ${P.shutterPressCapD} cap ${r2((P.shutterActuatorGuideD - P.shutterPressCapD) / 2 - rh)} off each over ${r2(P.shutterGuideLen - P.shutterCollarDepth)} of guide`);
  }
  // The order of operations, swept: 1. the plunger, deck down, rides in on
  // the floor with its cap under the step, through the mouth, and lifts
  // into the bore at the axis until its flange hangs on the step; 2. the
  // switch, core out, rises into the passage from the cavity and rides in
  // from the rear, flat on the floor under the hanging flange, its legs and
  // their leads hanging through the channels into the cavity, until its
  // front legs are home; 3. the face, before or after the switch. A switch
  // already seated blocks the plunger's ride, so the order is the order
  // (fifty-third cut).
  {
    const rest = plungerAtRest();
    const rFl = P.shutterActuatorFlangeD / 2, aC = P.shutterPressCapD / 2;
    const stadium = (r, y0, y1) => fuse([cylY(X, y0, Zc, r, y1 - y0, 48), box(X - r, y0, Zc, X + r, y1, Z.plateFront + 0.2)]);   // a round part swept from the axis out through the mouth
    const ride = fuse([
      stadium(rFl, T.floorTop + 0.05, T.floorTop + P.shutterFlangeH),
      stadium(aC, T.floorTop + P.shutterFlangeH - 0.01, T.plungerRideTop),
    ]);
    const lift = fuse([cylY(X, T.floorTop + 0.05, Zc, rFl, T.guideBottom - 0.05 - T.floorTop - 0.05, 48), cylY(X, T.floorTop + P.shutterFlangeH, Zc, aC, T.oy1 + P.shutterProud - T.floorTop - P.shutterFlangeH, 48)]);
    check("1. the plunger rides in under the deck and lifts into the bore", vol(shell, ride) < 1e-3 && vol(shell, lift) < 1e-3 && T.guideBottom - T.plungerRideTop >= P.shutterPlungerRide - 1e-9,
      `a ${r2(2 * rFl)} flange and its ${P.shutterPressCapD} cap swept from the mouth to the axis on the floor, the cap's top ${r2(T.guideBottom - T.plungerRideTop)} under the step, then lifted until the flange hangs on the step: ${vol(shell, ride).toFixed(4)} and ${vol(shell, lift).toFixed(4)} mm^3 of shell in them. The chamber is ${r2(T.chamberH)} (flange ${P.shutterFlangeH} + free ${P.shutterSwitchFree} + switch ${hS}); the plunger ${r2(T.plungerH)}`);
    const rimR = P.shutterPressCapD / 2 - P.shutterCapEdge, dishR = P.shutterCapDish[0] / 2;
    const rim = box(X + dishR + 0.1, T.oy1 + P.shutterProud - 0.3, Zc - 1, X + rimR - 0.1, T.oy1 + P.shutterProud - 0.1, Zc + 1);
    const dishProbe = box(X - 1, T.oy1 + P.shutterProud - P.shutterCapDish[1] + 0.05, Zc - 1, X + 1, T.oy1 + P.shutterProud + 1, Zc + 1);
    check("1. the plunger rests on the step, cap proud, dished", vol(shell, rest) < 1e-3 && vol(rest, box(X - 7, T.oy1 + P.shutterProud + 0.05, Zc - 7, X + 7, T.oy1 + P.shutterProud + 1, Zc + 7)) < 1e-3 && vol(rest, rim) > rim.volume() * 0.95 && vol(rest, dishProbe) < 0.05 && rimR - dishR >= 0.8,
      `at rest ${vol(shell, rest).toFixed(4)} mm^3 of shell inside it; its rim at Y ${r2(T.oy1 + P.shutterProud)}, ${P.shutterProud} proud of the deck; the ${P.shutterCapDish[0]} dish ${P.shutterCapDish[1]} deep inside a ${r2(rimR - dishR)} flat rim`);
    const riseZ0 = T.passageZ0 + (SHUTTER.podBottomZ - T.passageZ0 - dS) / 2;   // the switch centred between the ledge and the pod's rear face as it rises
    const rise = box(X - wS / 2, T.floorTop - 12, riseZ0, X + wS / 2, T.floorTop + hS, riseZ0 + dS);
    const switchSweep = box(X - wS / 2, T.floorTop + 0.05, riseZ0, X + wS / 2, T.floorTop + hS, Zc + dS / 2);
    const legSweeps = [-1, 1].map((s) => {   // the legs below the base, the lead channel's with a lead's joint on them and 2 mm of lead under, from the rise to where they stop; the rib channel's bare leg only to its lead-in (the ribs' own gate takes it from there)
      const cx = X + s * P.shutterLegX, rib = s === P.shutterRibSide, half = rib ? P.shutterLegT / 2 + 0.05 : P.shutterLeadJoint / 2;
      const zEnd = rib ? T.legStopZ - P.shutterRibLen - (P.shutterLegSlot[0] / 2 - (P.shutterLegT - P.shutterLegCrush) / 2) - 0.1 : T.legStopZ - 0.4 + P.shutterLeadJoint / 2;   // the lead side to the joint's front face at the seat, which is ahead of the leg's
      return box(cx - half, T.floorTop - P.shutterLegLen - 2.0, riseZ0, cx + half, T.floorTop - 0.05, zEnd);   // a joint hangs below the base it comes out of; the chamber's rear wall stands on the floor over the channels' outer halves
    });
    check("2. the switch rises into the passage and rides in from the rear, flat under the hanging flange, its legs and leads through the floor", vol(shell, rise) < 1e-3 && vol(shell, switchSweep) < 1e-3 && vol(rest, switchSweep) < 1e-3 && legSweeps.every((b) => vol(shell, b) < 1e-3) && T.flangeBottomRest - (T.floorTop + hS) >= 0.2,
      `the ${wS} x ${dS} x ${hS} switch lifted 12 mm into the passage at Z ${r2(riseZ0)}..${r2(riseZ0 + dS)} (${vol(shell, rise).toFixed(4)} mm^3 of shell in the lift), then swept on the floor's level to the seat: ${vol(shell, switchSweep).toFixed(4)} mm^3 of shell and ${vol(rest, switchSweep).toFixed(4)} of plunger in it; ${r2(T.flangeBottomRest - (T.floorTop + hS))} under the flange. The legs swept ${P.shutterLegLen} below the base with 2 mm of lead under them, a ${P.shutterLeadJoint} joint on the lead channel's: ${legSweeps.map((b) => vol(shell, b).toFixed(4)).join(" and ")} mm^3 of shell. Nothing of the switch passes the plate`);
    const seated = box(X - wS / 2, T.seatTop + 0.05, Zc - dS / 2, X + wS / 2, T.seatTop + hS - 0.05, Zc + dS / 2);
    check("the plunger must go in first: a seated switch blocks its ride", vol(seated, ride) > 1.0,
      `${r2(vol(seated, ride))} mm^3 of a seated switch in the plunger's ride: plunger first through the mouth, the switch second through its passage, the face before or after the switch`);
  }
  check("the actuator sits under the flange at rest", Math.abs(T.seatTop + hS + P.shutterSwitchFree - T.flangeBottomRest) < 1e-9 && P.shutterSwitchFree >= 0.2 && P.shutterSwitchFree <= 0.4,
    `seat at Y ${r2(T.seatTop)} + switch ${hS} + ${P.shutterSwitchFree} free = flange bottom ${r2(T.flangeBottomRest)}; the first ${P.shutterSwitchFree} of press is free, the next ${P.shutterSwitchTravel} is the click`);
  // The plunger against the face, through the whole press: nothing.
  {
    const pl = plungerAtRest(), stroke = P.shutterSwitchFree + P.shutterSwitchTravel + 0.3;
    const worst = Math.max(...[0, stroke / 3, (2 * stroke) / 3, stroke].map((dy) => vol(face, pl.translate([0, -dy, 0]))));
    const front = pl.boundingBox().max[2];
    check("the plunger runs its whole press clear of the face", worst < 1e-6 && Z.plateFront - front >= P.shutterFlangeToFace - 1e-6,
      `the round flange's front at Z ${r2(front)}, ${r2(Z.plateFront - front)} short of the face's back (it ran 1.4 into it); nothing of the plunger in the face from rest to ${r2(stroke)} down`);
  }
  // A fingertip on the cap: the pad is soft, so as it presses it wraps
  // round the cap's edge and may bottom on what is around the cap before the
  // switch clicks. A flat round punch (the cap, radius a) into an elastic
  // half-space (the pad, modulus fingerE): at the click force the pad is
  // indented F / (2 a E). Outside the punch its surface sags by
  // (2 d / pi) asin(a / r), so it reaches a surface h below the cap at
  // distance r only once d = h pi / (2 asin(a / r)). Around the cap: the
  // collar's recess, the deck, the face's top now 9.1 from the axis.
  {
    const a = P.shutterPressCapD / 2, rimClick = T.oy1 + P.shutterProud - (P.shutterSwitchFree + P.shutterSwitchTravel);
    const dAct = P.shutterSwitchForce / (2 * a * P.fingerE);
    const faceTopY = face.boundingBox().max[1];
    const around = [
      ["the face's top", Z.plateFront - Zc, rimClick - faceTopY],
      ["the collar's recess", rG, rimClick - (T.oy1 - P.shutterCollarDepth)],
      ["the deck", P.shutterCollarD / 2, rimClick - T.oy1],
    ].map(([n, r, h]) => [n, r, h, (h * Math.PI) / (2 * Math.asin(Math.min(1, a / r)))]);
    const tightest = around.reduce((m, x) => (x[3] < m[3] ? x : m));
    check("a fingertip clicks the switch before it bottoms round the cap", tightest[3] >= dAct + 0.45,
      `the pad indented ${r2(dAct)} mm at the click (${P.shutterSwitchForce} N on the ${P.shutterPressCapD} cap, pad modulus ${P.fingerE} MPa); it would reach ` + around.map(([n, r, h, dc]) => `${n} (${r2(r)} from the axis, ${r2(h)} below the rim at the click) at ${r2(dc)}`).join(", ") + `: ${r2(tightest[3] - dAct)} mm to spare. The owner kept the 4.3 switch, which caps the plunger at the chamber's height; a 6x6x7 switch would leave room for a deeper well and more`);
  }
  const [cx0b, cy0b, cx1b, cy1b] = XY.cavity;
  const podR = [POD.min[0], POD.min[1], POD.max[0], POD.max[1]], mouthR = [MOUTH.min[0], MOUTH.min[1], MOUTH.max[0], MOUTH.max[1]];
  const rectGap = ([a0, b0, a1, b1], [c0, d0, c1, d1]) => Math.hypot(Math.max(c0 - a1, 0, a0 - c1), Math.max(d0 - b1, 0, b0 - d1));
  const xiaos = P.cameraXs.map((x) => [x - P.xiaoBoardW / 2, P.socketCentreY - P.xiaoBoardH / 2, x + P.xiaoBoardW / 2, P.socketCentreY + P.xiaoBoardH / 2]);
  const camPcbs = P.cameraXs.map((x) => [x - P.camModulePcb[0] / 2, XY.lensY - P.camModulePcb[1] / 2, x + P.camModulePcb[0] / 2, XY.lensY + P.camModulePcb[1] / 2]);
  const nearNode = Math.min(...[...xiaos, ...camPcbs].map((r) => rectGap(podR, r)));
  check("the pod joins the left wall and clears the camera nodes", POD.min[0] <= cx0b && nearNode >= 1.5,
    `pod from the wall to X ${r2(POD.max[0])}, Y ${r2(POD.min[1])} up; the nearest XIAO or camera board ${r2(nearNode)} mm from it in plan`);
  const under = P.frontParts.filter(([x0, y0, x1, y1]) => x0 < POD.max[0] + 1 && x1 > POD.min[0] - 1 && y0 < POD.max[1] + 1 && y1 > POD.min[1] - 1);
  check("shutter pod stays above the carrier and its connectors", SHUTTER.podBottomZ >= Z.carrierFront + 1.0 && under.every(([, , , , h]) => SHUTTER.podBottomZ >= Z.carrierFront + h + 0.3) && Math.min(...P.frontParts.map(([, , , y1]) => POD.min[1] - y1)) >= 4.0,
    `pod bottom Z=${r2(SHUTTER.podBottomZ)}, carrier front Z=${r2(Z.carrierFront)}; the pod's inner face at Y ${r2(POD.min[1])}, the highest front part's top at ${Math.max(...P.frontParts.map(([, , , y1]) => y1))}`);
  check("the chamber stays inside the pod and the cavity", X - rF >= T.podX0 + 1.5 && MOUTH.min[0] >= cx0b + 1.5,
    `chamber from X ${r2(MOUTH.min[0])} to ${r2(MOUTH.max[0])} at the deck's X- end; the cavity from X ${r2(cx0b)}`);
  const pockets = P.cameraXs.map((x) => [x - S.headPocket / 2, XY.lensY - S.headPocket / 2, x + S.headPocket / 2, XY.lensY + S.headPocket / 2]);
  check("the mouth in the plate clears the camera pockets and the face's stations", Math.min(...pockets.map((r) => rectGap(mouthR, r))) >= 3.0 && S.faceScrewXY.every((pt) => near2(pt, mouthR) >= P.screwBoreD / 2 + 1.5),
    `the nearest camera pocket ${r2(Math.min(...pockets.map((r) => rectGap(mouthR, r))))} mm from the mouth; the nearest station ${r2(Math.min(...S.faceScrewXY.map((pt) => near2(pt, mouthR))))}`);
  const collarR = P.shutterCollarD / 2 + P.deckRing, axisX = PLACE.pt([P.shutterX, 0, 0])[0];
  check("shutter plunger stem is positive", T.stem > 2.0, `${r2(T.stem)} mm nose above the flange; cap ${P.shutterProud} mm proud of the deck at rest`);
  check("the walls carry the button, grooved whole", P.deckRing >= 1.0 && P.deckRing <= 3.0, `grooves over the whole body; a ${P.deckRing} mm ring round the ${P.shutterCollarD} collar on the X- wall; the name is inside, on the face`);
}
for (const [i, [x0, y0, x1, y1]] of S.strapSlots.entries()) {
  openProbe(`strap slot ${i} open through the frame`, box(x0 + 0.1, y0 + 0.1, Z.frameRear - 0.3, x1 - 0.1, y1 - 0.1, Z.glass + 0.3), `${P.strapSlot[0]} x ${P.strapSlot[1]} mm through the frame's border`, frame);
}
for (const [i, [x0, y0, x1, y1]] of S.strapChannels.entries()) {
  openProbe(`strap tunnel ${i} open inside the wall end`, box(x0 + 0.1, y0 + 0.1, Z.glass + P.strapTunnelSkin + 0.1, x1 - 0.1, y1 - 0.1, Z.glass + P.strapTunnelSkin + P.strapChannelD - 0.1), `${P.strapChannelD} mm square under ${P.strapTunnelSkin} of wall end: the cord loops the shell, the frame's slots are pass-throughs`);
  const skin = box(x0 + P.strapSlot[0] + 0.3, y0 + 0.1, Z.glass + 0.05, x1 - P.strapSlot[0] - 0.3, y1 - 0.1, Z.glass + P.strapTunnelSkin - 0.05);
  check(`strap tunnel ${i} has its skin`, vol(shell, skin) > skin.volume() * 0.9, `the bar the cord pulls on is ${P.strapTunnelSkin} mm of shell between the slots`);
}
{
  const toRect = ([px, py], [x0, y0, x1, y1]) => Math.hypot(Math.max(x0 - px, 0, px - x1), Math.max(y0 - py, 0, py - y1));
  const stations = S.latches.map((L) => [L.xo, (L.y0 + L.y1) / 2]);
  const nearest = Math.min(...S.strapSlots.map((s) => Math.min(...stations.map((p) => toRect(p, s)))));
  const tunnelNearest = Math.min(...S.strapChannels.map((s) => Math.min(...stations.map((p) => toRect(p, s)))));
  check("strap slots and tunnels clear the quickswap's stations and the frame's edge", nearest >= 8.0 && tunnelNearest >= 8.0 && S.strapSlots[0][1] >= oy0 + P.frameEdgeR,
    `the nearest latch ${r2(nearest)} mm from a slot, ${r2(tunnelNearest)} from a tunnel; slots from Y ${r2(S.strapSlots[0][1])}, the round to ${r2(oy0 + P.frameEdgeR)}`);
}
check("the shell's bar between the slots carries a cord", P.strapSlotXs[1] - P.strapSlotXs[0] - P.strapSlot[0] >= 3.0 && P.strapTunnelSkin >= 0.6 && P.wall - P.strapChannelD - 0.5 >= 1.0, `${r2(P.strapSlotXs[1] - P.strapSlotXs[0] - P.strapSlot[0])} mm of wall end between the slots; ${r2(P.wall - P.strapSlot[1] - 0.5)} mm beside the tunnel`);

// The P4 held at the rear: the frame stands off the glass and clamps the
// module's glass margin through a foam gasket in a groove round the window.
const GASK = (() => {
  const [pcx, pcy] = XY.p4Centre, [gIn, gW, gT, gD] = P.gasket;
  return { x0: pcx - S.windowHalf[0] - gIn, y0: pcy - S.windowHalf[1] - gIn, x1: pcx + S.windowHalf[0] + gIn, y1: pcy + S.windowHalf[1] + gIn, gIn, gW, gT, gD };
})();
{
  const [px0, py0, px1, py1] = XY.p4, { x0: gx0, y0: gy0, x1: gx1, y1: gy1, gIn, gW, gT, gD } = GASK;
  check("the frame's inner face stands off the glass", P.glassClear >= 0.3 && vol(frameBare, box(px0, py0, Z.glassFront - P.glassClear + 0.01, px1, py1, Z.glassFront + 1)) < 1e-3,
    `${P.glassClear} mm from the glass front at Z ${r2(Z.glassFront)} to the frame's inner face at Z ${r2(Z.glass)}; nothing of the frame inside the module's outline past that`);
  check("the gasket groove sits on the glass margin past the window's chamfer", gIn > P.frameWindowChamfer + 0.25 && gx0 - gW >= px0 + 0.5 && gy0 - gW >= py0 + 0.5 && gx1 + gW <= px1 - 0.5 && gy1 + gW <= py1 - 0.5,
    `a ${gW} mm strip from ${gIn} to ${r2(gIn + gW)} mm outside the window; ${r2(gy0 - gW - py0)} mm inside the module's long edge, ${r2(gx0 - gW - px0)} inside its short edge; the chamfer reaches ${P.frameWindowChamfer}`);
  openProbe("the gasket groove is open in the frame's inner face", box(gx0 - gW + 0.1, gy0 + 0.1, Z.glass - gD + 0.05, gx0 - 0.1, gy1 - 0.1, Z.glass - 0.05), `${gD} mm deep, ${gW} wide, ${r2(P.rearFrameT - gD)} of frame under it`, frame);
  const space = P.glassClear + gD, squeeze = (t) => 1 - (space + t) / gT;
  check("the gasket's squeeze covers the stack's tolerance", P.rearFrameT - gD >= 1.2 && squeeze(0) >= 0.3 && squeeze(P.stackTol) >= 0.15 && squeeze(-P.stackTol) <= 0.6,
    `${gT} mm foam in ${r2(space)} mm: ${Math.round(squeeze(0) * 100)} % squeezed; ${Math.round(squeeze(P.stackTol) * 100)} to ${Math.round(squeeze(-P.stackTol) * 100)} % over +-${P.stackTol} mm of stack`);
  const ringArea = 2 * (gx1 - gx0 + gW) * gW + 2 * (gy1 - gy0 - gW) * gW;
  const clampN = P.gasketKPa * ringArea / 1000, weightN = P.stackMassG * 9.81 / 1000;
  check("the foam clamps the stack onto the ledge", clampN >= 5 * weightN,
    `${r2(ringArea)} mm^2 of foam at ${P.gasketKPa} kPa (PROVISIONAL) is ${r2(clampN)} N on the glass, ${r2(clampN / weightN)} times the ${P.stackMassG} g stack; no screw anywhere in the body`);
  const lugArea = S.latches.length * (P.qsLugY[1] - P.qsLugY[0] - 0.6) * P.qsLugT;
  check("two latches hold the frame against the foam", clampN / lugArea <= 2.0,
    `${r2(clampN)} N of foam on two lugs' bars over their windows, ${r2(clampN / lugArea)} MPa in tension along them; no screw, a nail in the groove ahead of each bridge pulls it out and the frame lifts off`);
}

// Print orientations: the shell face down; the frame rear face down; the
// rest as drawn, bearing face on the bed.
// Each print names the places where a face may point down past 45 degrees:
// a bridge, a hole or a pocket, where a support could not stand or its scar
// would never show. Everything else must be clean, so the slicer's supports
// stay off and nothing it would grow could mark a visible surface.
const shellZones = [
  [cx0, cy0, Z.glass - 1, cx1, cy1, Z.plateInner + 0.5],
  [P.usbCX - S.usbOpenW / 2 - 1, oy0 - 1, S.usbOpenZ[0] - 1, P.usbCX + S.usbOpenW / 2 + 1, cy0 + 1, S.usbOpenZ[1] + 1],
  ...S.strapChannels.map(([x0, y0, x1, y1]) => [x0 - 0.5, y0 - 0.5, Z.glass - 1, x1 + 0.5, y1 + 0.5, Z.glass + P.strapTunnelSkin + P.strapChannelD + 1]),
  (() => { const b = realBox(box(SHUTTER.podX0 - 1, SHUTTER.podInnerY - 1, SHUTTER.passageZ0 - 1, SHUTTER.podX1, oy1 + 1, Z.plateFront + 1)).boundingBox(); return [...b.min, ...b.max]; })(),   // the pod, and the switch's passage behind it back to the ledge
  ...S.latches.map((L) => [Math.min(L.bi, L.toothX) - 0.3, L.ly0, L.zs - 0.3, Math.max(L.bi, L.toothX) + 0.3, L.ly1, L.zs + 0.3]),   // the latch teeth's flat faces (0.7 mm ledges)'s stops (1.0 mm ledges)
];
const idEdgeW = textWidth(IDS.face, P.idCapEdge);
const faceZones = [
  ...S.faceScrewXY.map(([px, py]) => [px - 2.5, py - 2.5, FACE.back - 0.5, px + 2.5, py + 2.5, FACE.back + FACE.insertHoleDepth + 0.3]),   // the insert holes: the mouth countersinks at the bed, the 3 mm floors as small bridges
  // the detent channels' ceilings fall at 45 degrees into the walls: no zone
  // the signature is in the front, the top face in print: nothing of it faces down
  [P.idFaceX - idEdgeW / 2 - 1, FACE.outline[1] - 1, FACE.back, P.idFaceX + idEdgeW / 2 + 1, FACE.outline[1] + P.idDepthWall + 0.2, FACE.back + P.idCapEdge + 1],   // the letters' 0.3 mm top edges in the edge wall
];
// The frame prints rear face down: what faces down past 45 degrees is the
// latch teeth's flat stops and the P4 hooks' lips (short ledges), and the
// ceilings of what is cut into the rear face on the bed.
const frameZones = (() => {
  const z = [];
  for (const L of S.latches) z.push([Math.min(...L.lug) - 1, L.ly0, L.winZ1 - 0.3, Math.max(...L.lug) + 1, L.ly1, L.winZ1 + 0.3]);   // the lugs' window tops (7.6 mm bridges)
  const [px0, , px1] = XY.p4;
  if (!P.rearFacePlain) z.push([P.thumbPadX[0] - 1.5, P.thumbPadY[0] - 1, Z.frameRear - 0.5, P.thumbPadX[1] + 1.5, P.thumbPadY[1] + 1, Z.frameRear + P.thumbGroove[1] + 0.3]);
  z.push([P.idFrameAt[0] - 10, P.idFrameAt[1] - 2, Z.frameRear - 0.5, P.idFrameAt[0] + 10, P.idFrameAt[1] + P.idCapSmall + 2, Z.frameRear + P.idDepth + 0.3]);
  if (!P.rearFacePlain) z.push([P.symbolRearAt[0] - 1, P.symbolRearAt[1] - 1, Z.frameRear - 0.5, P.symbolRearAt[0] + P.symbolRearH * 1.6 + 1, P.symbolRearAt[1] + P.symbolRearH + 1, Z.frameRear + P.symbolRearD + 0.3]);
  return z;
})();
const printSpec = {
  "A01-KINO_CARRIER_SHELL.stl": [shell, [180, 0, 0], shellZones, 5, "the cavity, the USB opening (a 13.4 mm bridge inside the wall), the strap tunnels, the bore's flat ceiling, the leg channels' crush ribs and the chamber's closed rear end (an 18.6 mm bridge inside the pod, under the face) and the switch's passage through it to the ledge (its end a 7.6 mm bridge in the top wall, inside the cavity); the ledge, the counterbores and the rear insert holes face up"],
  "A03-KINO_CARRIER_REAR_FRAME.stl": [frame, [0, 0, 0], frameZones, 2, "rear face down since the quickswap, so the lugs, the pocket and the fingers grow up from it: the lugs' window tops (9.4 mm bridges: supports OFF, they bridge; the slicer's supports under them took the second A03's lugs with them); the rear face plain since the fortieth cut but for the 3 mm ID (a small bridge in the bed face)"],
  "A02-KINO_CARRIER_FACE.stl": [face, [0, 0, 0], faceZones, 5, "the six insert holes' countersinks at the bed, the A02 letters' top edges in the bottom edge wall (0.3 mm bridges); the lips' undersides are steeper than 45"],
  "B01-KINO_CARRIER_LENS_COVER.stl": [coverPrint, [0, 0, 0], [[(FACE.panel[0] + FACE.panel[2]) / 2 + FACE.railOff - P.sliderGroove[0] / 2 - 0.5, -1e3, FACE.floorZ - 1, (FACE.panel[0] + FACE.panel[2]) / 2 + FACE.railOff + P.sliderGroove[0] / 2 + 0.5, 1e3, FACE.floorZ + P.sliderGroove[1] + 0.3]], 2, "the groove's ceiling in the back (a 1.8 mm bridge at the bed)"],
  "B02-KINO_CARRIER_SHUTTER_BUTTON.stl": [button, [0, 0, 0], [], 1, "nothing: the flange lies on the bed"],
  "B03-KINO_CARRIER_HEAD_BRACKET.stl": [bracket, [0, 0, 0], [
    [BRACKET.x0 - 1, BRACKET.y0 - 1, BRACKET.plateZ0 - 0.1, BRACKET.x1 + 1, BRACKET.y1 + 1, BRACKET.plateZ0 + P.combChamfer + 0.1],   // the plate's back, the hidden face against the module PCBs: bridges between the blocks, supports from the bed under its two ends and the outer windows; the windows' entry chamfers with it
    [BRACKET.x0 - 1, BRACKET.sheetY0 - 1, BRACKET.sheetZ0 - 0.1, BRACKET.x1 + 1, BRACKET.tailY1 + 1, BRACKET.sheetZ0 + 0.1],   // the sheet's back and the blocks' tails: the hidden face over the XIAO row, on supports from the bed (the posts carry the ends); the legs climb to it unsupported
    ...BRACKET.windows.map(([x, y]) => [x - P.bracketTongueRoot - P.bracketTongueRootW - 1, y - P.bracketTongueRoot - P.bracketTongueRootW - 1, BRACKET.plateZ1 - P.bracketTongueGap - 0.1, x + P.bracketTongueRoot + P.bracketTongueRootW + 1, y + P.bracketTongueRoot + P.bracketTongueRootW + 1, BRACKET.tongueZ1 + 0.1]),   // the leaves over the windows: 0.4 cantilevers off the plate's front, 3.0 long, flat in print
    ...BRACKET.holes.map(([hx, hy]) => [hx - P.bracketCboreD / 2 - 0.3, hy - P.bracketCboreD / 2 - 0.3, BRACKET.seatZ - 0.1, hx + P.bracketCboreD / 2 + 0.3, hy + P.bracketCboreD / 2 + 0.3, BRACKET.seatZ + 0.1]),   // the counterbores' seats: 1.0 wide rings bridging over the 2.3 bores
  ], 2, "the plate's back (the hidden face against the module PCBs: bridges between the blocks), the sheet's back with the tails (the hidden face over the XIAO row, on supports from the bed), the leaves (flat 0.4 cantilevers), the counterbore seats (rings over the bores); the part stands feet down on its two posts and two feet, the legs climbing at 45 degrees or more, the windows, the bores and the counterbores vertical holes"],
  "J01-KINO_JIG_FACE.stl": [jig, [90, 0, 0], [
    ...JIG.cones.map(([x, y]) => [x - JIG.coneR0 - 0.5, y - JIG.coneR0 - 0.5, JIG.pinEndZ - 0.5, x + JIG.coneR0 + 0.5, y + JIG.coneR0 + 0.5, JIG.barZ0 + 0.3]),   // the pins: horizontal cylinders with a flat under them, their cones at 45 degrees
    [(P.cameraXs[0] + P.cameraXs[3]) / 2 - P.jigMarkW / 2 - 1, JIG.plateY0, JIG.plateZ1 - 0.3, (P.cameraXs[0] + P.cameraXs[3]) / 2 + P.jigMarkW / 2 + 1, JIG.plateY1, JIG.plateZ1 + P.jigMarkProud + 0.3],   // the wordmark's letters, 0.8 proud of a vertical face: each stroke's underside a 0.8 ledge
    ...[[JIG.plateX0, P.jigPlateR, P.jigPlateR], [JIG.plateX1 - P.jigPlateR, P.jigPlateR, P.jigPlateR], [JIG.barX0, P.jigBarR, P.jigBarR], [JIG.barX1 - P.jigBarR, P.jigBarR, P.jigBarR]].map(([x, r, w]) => [x - 0.5, JIG.plateY0 - 0.5, JIG.barZ0 - 1, x + w + 0.5, JIG.plateY0 + r, JIG.plateZ1 + 1]),   // the plan corners' rounds where they meet the bed: the first layers of an R3 and an R2 quarter round
  ], 3, "the four pins' undersides (flattened to a 3.9 mm bridge) and their 45 degree cones, the wordmark's strokes, 0.8 proud of the handle's face, and the plan corners' rounds where they meet the bed; the part stands on its long edge: the plate's, the bar's and the arms' bottom edges on the bed, the pin face, the mark and the teeth vertical"],
};
const placed = (part, rot, zones) => {
  const b = part.rotate(rot).boundingBox(), t = [-b.min[0], -b.min[1], -b.min[2]];
  const a = (rot[0] * Math.PI) / 180, c = Math.round(Math.cos(a)), s = Math.round(Math.sin(a));   // a rotation about X by a right angle, as the parts are placed
  const rx = ([x, y, z]) => [x, c * y - s * z, s * y + c * z];
  return zones.map(([x0, y0, z0, x1, y1, z1]) => {
    const ps = [[x0, y0, z0], [x1, y1, z1]].flatMap(() => []);
    for (const x of [x0, x1]) for (const y of [y0, y1]) for (const z of [z0, z1]) ps.push(rx([x, y, z]));
    return [0, 1, 2].map((i) => Math.min(...ps.map((p) => p[i])) + t[i]).concat([0, 1, 2].map((i) => Math.max(...ps.map((p) => p[i])) + t[i]));
  });
};
const prints = Object.fromEntries(Object.entries(printSpec).map(([name, [part, rot]]) => [name, toBed(part.rotate(rot))]));
for (const [name, [part, rot, zones, slack, what]] of Object.entries(printSpec)) {
  const m = prints[name];
  const { outside, inside, worst } = overhangOutside(m, placed(part, rot, zones));
  check(`${name} overhangs only where a support's scar would hide`, outside <= slack,
    `${r2(outside)} mm^2 facing down past 45 degrees outside the named places (allowed ${slack}), ${r2(inside)} inside them: ${what}${worst ? `; the largest stray at (${worst.map(r2).join(", ")})` : ""}`);
  const b = m.boundingBox();
  check(`${name} fits the bed`, b.max[0] <= 250 && b.max[1] <= 210, `${r2(b.max[0])} x ${r2(b.max[1])} x ${r2(b.max[2])}`);
}

// ---- Coupons: pieces of the real parts, cut out with boxes, to print before
// the whole. Each is the parent's geometry, so a fit proved here is the fit
// in the part. Same print orientation as the parent. Each carries its ID
// in a face that is up in print, engraved in the font: a gate proves the
// engraving sits in material. `engrave` cuts text into a face at zFace
// whose material lies toward +Z (dir -1: the face is read from -Z, up in a
// face-down print) or toward -Z (dir +1: read from +Z).
const couponText = [];
const engrave = (name, m, text, x, y, zFace, dir, cap = P.idCap, xf = (t) => t) => {
  const probe = xf(dir < 0 ? textSolid(text, x, y, zFace + 0.02, cap, P.idDepth - 0.02, true) : textSolid(text, x, y, zFace - P.idDepth, cap, P.idDepth - 0.02, false));
  const share = vol(m, probe) / probe.volume();
  check(`${name} carries "${text}" in material`, share > 0.98, `${cap} mm letters at (${x}, ${y}) in the face at Z ${r2(zFace)}, ${P.idDepth} deep; ${r2(100 * share)} % of the engraving in material`);
  couponText.push([name, text]);
  return m.subtract(xf(dir < 0 ? textSolid(text, x, y, zFace - 1, cap, P.idDepth + 1, true) : textSolid(text, x, y, zFace - P.idDepth, cap, P.idDepth + 1, false)));
};
const gauge = (() => {
  // T02, the pocket gauge: three real pockets of different widths in one
  // 4.4 mm plate, each labelled with its width in the pocket face (up in
  // print); the one that holds one head sets camBody + 2 x camHeadScatter.
  const pitch = 17, y = 10, plate = box(0, 0, Z.lensFaceZ, 60, 20, Z.plateFront);   // the plate as it is in the lens band: relieved for the head comb
  const cuts = [], ribs = [];
  P.camGaugePockets.forEach((w, i) => {
    const pk = cameraPocket(9 + i * pitch, y, w);
    cuts.push(...pk.cuts); ribs.push(...pk.ribs);
  });
  let m = plate.subtract(fuse(cuts)).add(fuse(ribs));
  P.camGaugePockets.forEach((w, i) => { m = engrave("T02-KINO_COUPON_POCKET_GAUGE.stl", m, w.toFixed(1), 9 + i * pitch - textWidth(w.toFixed(1), 2.5) / 2, y + w / 2 + 1.5, Z.lensFaceZ, -1, 2.5); });
  return engrave("T02-KINO_COUPON_POCKET_GAUGE.stl", m, "T02", 51.0, 8.5, Z.lensFaceZ, -1, 3.0);
})();
const plateGauge = (() => {
  // T12, the ledge ring: the real shell cut 6 mm behind the ledge and 3 mm
  // ahead of it, a 9 mm ring of the four walls with the eight ribs, their
  // ramps and the ledge, open at both ends, printed like the shell (its
  // front end on the bed). The real carrier with its four heads slides in
  // from the rear: the edge rides the ramps and lands on the ribs and the
  // ledge, and all of it can be seen through the open front. (The plate is
  // 27 mm ahead of the ledge: a coupon with both was most of the shell.)
  // One head's clearance in its pocket is T02's.
  const ring = shell.intersect(box(ox0 - 1, oy0 - 1, S.ledgeZ - 6.0, ox1 + 1, oy1 + 1, Math.min(S.ledgeZ + 3.0, SHUTTER.podBottomZ - 0.5)));   // short of the pod's rear face where the pod sits close (the soldered build), so no sliver of its floor rides along
  return engrave("T12-KINO_COUPON_LEDGE_RING.stl", ring, "T12", 14.0, oy0 + 0.75, S.ledgeZ - 6.0, -1, 3.0);
})();
const coupons = (() => {
  const cut = (m, b) => m.intersect(b);
  const t03Box = box(ox0 - 1, oy0 - 1, Z.carrierBack - 2, ox0 + 26, 48, Z.plateFront + 1);   // the lower-left corner: two walls, the ledge, the plate up past the face's screw station at (4, 36)
  const t04Box = box(ox0 - 1, oy0 - 1, Z.glass - 1, 45, oy0 + 14, Z.glass + 14);  // the bottom wall's rear end: two strap slots over their tunnel
  const t06Box = box(ox0 - 1, oy0 - 1, FACE.back - 1, ox0 + 21, 48, FACE.front + 1);   // the face's lower-left corner: the insert station at (4, 13), the window's corner with its chamfers, the left wall's channel and lower tooth
  const t05Z0 = SHUTTER.passageZ0 - 1.5;   // to just behind the passage's end (the ledge, or further back in the soldered build): the passage whole, so the switch's rise and ride are the coupon's test (fifty-third cut)
  const t05Box = realBox(box(SHUTTER.podX0 - 1, SHUTTER.podInnerY - 2, t05Z0, ox1 + 1, oy1 + 1, Z.plateFront + 1));   // the whole pod with the deck over it, the wall corner it joins and the plate with the mouth
  const t07Box = box(FACE.panel[0] - 8, oy0 - 1, FACE.back - 1, FACE.panel[2] + 8, FACE.panel[3] + 3, FACE.front + 1);   // the slide: the face's whole window band, both walls with their lips, channels and four teeth, both rims; the real B01 runs in it
  const t10Box = T10BOX;   // the face's top-right corner over T05: the cover over the mouth and the face's top in front of the cap
  let t03 = cut(shell, t03Box), t04 = cut(shell, t04Box), t05 = cut(shell, t05Box), t06 = cut(face, t06Box), t07 = cut(face, t07Box), t10 = cut(face, t10Box);
  t07 = engrave("T07-KINO_COUPON_TRACK.stl", t07, "T07", FACE.panel[0] + 14, FACE.outline[1] + P.faceEdgeR + 0.6, FACE.front, 1, 3.0);
  t03 = engrave("T03-KINO_COUPON_LEDGE_CORNER.stl", t03, "T03", 8.0, oy0 + 0.75, Z.carrierBack - 2, -1, 3.0);
  t04 = engrave("T04-KINO_COUPON_STRAP_SHELL.stl", t04, "T04", 14.0, oy0 + 0.75, Z.glass, -1, 3.0);
  t05 = engrave("T05-KINO_COUPON_DECK.stl", t05, "T05", PLACE.mirror - (SHUTTER.podX0 + 1.0) - textWidth("T05", 3.0), cy1 + 0.75, t05Z0, -1, 3.0);   // mirrored like the pod, the letters reading right
  t10 = engrave("T10-KINO_COUPON_FACE_SHUTTER.stl", t10, "T10", PLACE.mirror - (SHUTTER.podX0 + 1.5) - textWidth("T10", 3.0), SHUTTER.podInnerY + 1.6, FACE.front, 1, 3.0);   // in the front, over the pod's inner face line (the face prints back down: the front is up); below it the letters met the coupon's cut edge once the lens row moved up (fifty-second cut)
  t06 = engrave("T06-KINO_COUPON_FACE_CORNER.stl", t06, "T06", 5.0, FACE.outline[1] + P.faceEdgeR + 0.6, FACE.front, 1, 3.0);   // in the front, below the window's rim (the face prints back down: the front is up)
  const bar = engrave("T01-KINO_COUPON_SHRINK_BAR.stl", box(0, 0, 0, 100, 10, 3), "T01", 3.0, 3.5, 3, 1, 3.0);
  return {
    "T03-KINO_COUPON_LEDGE_CORNER.stl": toBed(t03.rotate([180, 0, 0])),
    "T02-KINO_COUPON_POCKET_GAUGE.stl": toBed(gauge.rotate([180, 0, 0])),
    "T12-KINO_COUPON_LEDGE_RING.stl": toBed(plateGauge.rotate([180, 0, 0])),
    "T05-KINO_COUPON_DECK.stl": toBed(t05.rotate([180, 0, 0])),
    "T04-KINO_COUPON_STRAP_SHELL.stl": toBed(t04.rotate([180, 0, 0])),
    "T06-KINO_COUPON_FACE_CORNER.stl": toBed(t06),
    "T10-KINO_COUPON_FACE_SHUTTER.stl": toBed(t10),
    "T07-KINO_COUPON_TRACK.stl": toBed(t07),
    "T01-KINO_COUPON_SHRINK_BAR.stl": bar,
  };
})();
// T08 and T09: B01 with softer and stiffer arms, everything else the same,
// the ID engraved on the top right of the lip. One print of the three
// covers settles the click; the one that feels right is B01's sliderArmT.
{
  const sTop = FACE.floorZ + P.sliderT, idX = FACE.panel[0] + P.sliderClr + P.coverLipLeft + P.coverLip[0] + 8, idY = FACE.closedY0 + 4.0;
  for (const [id, armT] of [["T08", P.sliderArmSoft], ["T09", P.sliderArmFirm]]) {
    const name = `${id}-KINO_COUPON_COVER_${id === "T08" ? "SOFT" : "FIRM"}.stl`;
    const v = buildFace({ armT }).cover;
    const CV = SLIDE.clicks(armT), clickV = CV.open, Lv = SLIDE.L;
    const strainV = 3 * armT * (P.sliderBevel[0] - P.sliderClr) / (2 * Lv ** 2);
    const same = [0, FACE.travel / 2, FACE.travel].map((d) => Math.abs(vol(face, v.translate([0, -d, 0])) - vol(face, cover.translate([0, -d, 0]))));
    check(`${id}, B01 with ${armT} arms, runs as B01 and clicks inside PETG's limit`, Math.max(...same) < 1e-3 && strainV <= 0.025 && clickV >= 2 && clickV <= 9,
      `about ${r2(clickV)} N to open and ${r2(CV.close)} to close (B01 ${r2(SLIDE.clicks(P.sliderArmT).open)} and ${r2(SLIDE.clicks(P.sliderArmT).close)}), ${(100 * strainV).toFixed(2)} % strain under a lip; its contact with the face closed, mid-travel and stowed the same as B01's to ${Math.max(...same).toExponential(1)} mm^3`);
    coupons[name] = toBed(engrave(name, v, id, idX, idY, sTop, 1, 3.0));
  }
}
check("every coupon is labelled", ["T01", "T02", "T03", "T04", "T05", "T06", "T07", "T08", "T09", "T10"].every((id) => couponText.some(([, t]) => t === id)), couponText.map(([n, t]) => `${t} in ${n}`).join("; "));
{
  // T07 is the whole track: all four teeth, both lips, the window's two
  // rims, so the real cover runs in it as it runs in the face.
  const t07 = coupons["T07-KINO_COUPON_TRACK.stl"].translate([FACE.panel[0] - 8, FACE.outline[1], FACE.back]);
  const [p0x, , p1x] = FACE.panel, cd = P.sliderChannelD, zT = FACE.floorZ + P.sliderChannelTop - cd - 0.1;
  const teeth = FACE.teeth.flatMap((t) => [box(p0x - cd + 0.05, t.land[0] + 0.05, FACE.floorZ + 0.1, p0x - 0.05, t.land[1] - 0.05, zT), box(p1x + 0.05, t.land[0] + 0.05, FACE.floorZ + 0.1, p1x + cd - 0.05, t.land[1] - 0.05, zT)]);
  const rims = [box(p0x + 10, FACE.panel[1] - 2.0, FACE.back + 0.2, p1x - 10, FACE.panel[1] - 0.2, FACE.front - 1.5), box(p0x + 10, FACE.panel[3] + 0.2, FACE.back + 0.2, p1x - 10, FACE.panel[3] + 1.5, FACE.trackTop - 0.2)];
  check("the track coupon carries all four teeth, both rims and the cover's whole run", teeth.every((l) => vol(t07, l) > l.volume() * 0.97) && rims.every((r) => vol(t07, r) > r.volume() * 0.9) && [cover, coverOpen, coverMid].every((c) => Math.abs(vol(t07, c) - vol(face, c)) < 1e-3) && vol(t07, box((p0x + p1x) / 2 + FACE.railOff - 0.5, FACE.panel[1] + 2, FACE.floorZ + 0.1, (p0x + p1x) / 2 + FACE.railOff + 0.5, FACE.panel[3] - 2, FACE.floorZ + P.sliderRail[1] - 0.1)) > 0.5,
    `the window band from X ${r2(p0x - 8)} to ${r2(p1x + 8)}, Y ${r2(FACE.outline[1])} to ${r2(FACE.panel[3] + 3)}, the rail down it, the teeth in both walls; the real B01 runs and clicks in it as in the face`);
}
{
  // T03 holds a piece of ledge and a piece of the plate's front, the glue
  // land; T04 holds the first two strap slots over their tunnel; T06 is the
  // face's corner over T03.
  check("the ledge coupon carries the ledge and a piece of the glue land", vol(shell, box(cx0 + 0.1, cy0 + 2, S.ledgeZ + 0.1, cx0 + P.ledgeW - 0.1, cy0 + 20, S.ledgeZ + 1)) > 17 * (P.ledgeW - 0.2) * 0.9 * 0.9,
    `the lower-left corner to Y 48: ${P.ledgeW} mm of ledge on two walls, and the plate's flat front round the corner for T06 to glue to`);
  check("the strap coupon carries two strap slots over their tunnel", S.strapSlots.filter(([x0]) => x0 < ox0 + 26).length >= 2,
    `the bottom wall's left end: the cord's slots and the tunnel between them`);
  const t06 = coupons["T06-KINO_COUPON_FACE_CORNER.stl"].translate([FACE.outline[0], FACE.outline[1], FACE.back]);   // back to the body frame: toBed put its corner at the origin
  const lower = FACE.teeth.find((t) => t.name === "lower");
  const lowerTooth = box(FACE.panel[0] - P.sliderChannelD + 0.05, lower.land[0] + 0.05, FACE.floorZ + 0.1, FACE.panel[0] - 0.05, lower.land[1] - 0.05, FACE.floorZ + P.sliderChannelTop - P.sliderChannelD - 0.1);
  check("the face coupon carries the left lower tooth", vol(t06, lowerTooth) > lowerTooth.volume() * 0.97,
    `the tooth's land from Y ${r2(lower.land[0])} to ${r2(lower.land[1])} inside the coupon; its flat back glues to T03 to try the joint`);
}
{
  // T10 is the face's corner over the button: the cover over the mouth and
  // the face's top in front of the cap, so the real switch and B02 in T05
  // with T10 held over it is the button as it will be in the body.
  const t10 = PLACE.toVirt(face.intersect(T10BOX));   // the coupon as cut, in the shutter's frame
  const pl = plungerAtRest(), stroke = P.shutterSwitchFree + P.shutterSwitchTravel + 0.3;
  check("the face's shutter coupon covers the mouth, and the plunger runs clear of it", vol(t10, box(SHUTTER.X - SHUTTER.rF + 0.3, SHUTTER.floorTop + 0.3, FACE.back + 0.1, SHUTTER.X + SHUTTER.rF - 0.3, SHUTTER.guideBottom - 0.3, FACE.back + 0.8)) > 0.97 * (2 * SHUTTER.rF - 0.6) * (SHUTTER.guideBottom - SHUTTER.floorTop - 0.6) * 0.7 && [0, stroke].every((dy) => vol(t10, pl.translate([0, -dy, 0])) < 1e-6),
    `the face's top-right corner from X ${r2(SHUTTER.podX0 - 1)}; held over T05 with the real B02 in it, it is the button as in the body`);
}
{
}
// Bed plates: the coupons that print together, 10 mm apart, as one file each.
const plates = (() => {
  const beside = (a, b, gap = 10) => fuse([a, b.translate([a.boundingBox().max[0] + gap, 0, 0])]);
  return {
    "P1-COUPON_PLATE_T01_T02.stl": beside(coupons["T01-KINO_COUPON_SHRINK_BAR.stl"], coupons["T02-KINO_COUPON_POCKET_GAUGE.stl"]),
    "P2-COUPON_PLATE_T03_T04.stl": beside(coupons["T03-KINO_COUPON_LEDGE_CORNER.stl"], coupons["T04-KINO_COUPON_STRAP_SHELL.stl"]),
    // the three covers, one above the other on one PETG bed at 0.08
    "P3-COUPON_PLATE_B01_T08_T09.stl": [coupons["T08-KINO_COUPON_COVER_SOFT.stl"], toBed(cover), coupons["T09-KINO_COUPON_COVER_FIRM.stl"]].reduce((acc, m) => fuse([acc, m.translate([0, acc.boundingBox().max[1] + 6, 0])])),
  };
})();
for (const [name, m] of Object.entries(plates)) {
  const pieces = name.startsWith("P3") ? 3 : 2;
  check(`${name} is ${pieces === 3 ? "three" : "two"} pieces on the bed`, m.decompose().length === pieces && m.boundingBox().max[0] <= 250 && m.boundingBox().max[1] <= 250, `${r2(m.boundingBox().max[0])} x ${r2(m.boundingBox().max[1])} mm, ${m.decompose().length} pieces`);
}
for (const [name, m] of Object.entries(coupons)) {
  check(`${name} is one piece on the bed`, m.decompose().length === 1 && m.boundingBox().max[0] <= 250, `${r2(m.boundingBox().max[0])} x ${r2(m.boundingBox().max[1])} x ${r2(m.boundingBox().max[2])} mm, ${m.decompose().length} piece(s)`);
}

// ---- Write --------------------------------------------------------------------
const files = {};
for (const [name, m] of Object.entries(prints)) files[name] = writeStl(outDir, name, m);
for (const [name, m] of Object.entries(coupons)) files[name] = writeStl(outDir, name, m);
for (const [name, m] of Object.entries(plates)) files[name] = writeStl(outDir, name, m);
files["KINO_CARRIER_STACK_DUMMY.stl"] = writeStl(outDir, "KINO_CARRIER_STACK_DUMMY.stl", dummy);
for (const [name, m] of [["shell", shell], ["frame", frame], ["face", face], ["cover", cover], ["cover-open", coverOpen], ["bracket", bracket]]) {
  writeStl(outDir, `preview-${name}.stl`, m);
}
writeStl(outDir, "preview-shutter.stl", PLACE.toReal(capPreview()));
writeStl(outDir, "preview-jig.stl", jig);   // the face jig on the body, for the colour previews
{
  const [px0, py0, px1, py1] = XY.p4;
  writeStl(outDir, "preview-glass.stl", box(px0 + 0.5, py0 + 0.5, Z.glassFront - 0.2, px1 - 0.5, py1 - 0.5, Z.glassFront + 2));
}
files["KINO_CARRIER_ASSEMBLED_PREVIEW.stl"] = writeStl(outDir, "KINO_CARRIER_ASSEMBLED_PREVIEW.stl", fuse([shell, frame, dummy, bracket, face, cover]));
files["KINO_CARRIER_OPEN_PREVIEW.stl"] = writeStl(outDir, "KINO_CARRIER_OPEN_PREVIEW.stl", fuse([shell, frame, dummy, bracket, face, coverOpen]));
const report = {
  package: "KINO_CARRIER_BODY", generated: new Date().toISOString(),
  body: { width: r2(XY.bodyW), height: r2(XY.bodyH), depth: r2(FACE.front - Z.frameRear), lensRowY: r2(XY.lensY), cameraXs: P.cameraXs },
  stack: Object.fromEntries(Object.entries(Z).map(([k, v]) => [k, r2(v)])),
  face: { back: r2(FACE.back), front: r2(FACE.front), trackTop: r2(FACE.trackTop), outline: FACE.outline.map(r2), panel: FACE.panel.map(r2), horizon: FACE.horizon.map(r2), coverClosed: [r2(FACE.closedY0), r2(FACE.closedY1)], coverOpen: [r2(FACE.openY0), r2(FACE.openY1)], travel: r2(FACE.travel), horizonD: r2(FACE.horizonD), cellOuterD: r2(2 * FACE.outerR) },
  shutter: { at: "top deck, X- end", xReal: r2(PLACE.pt([P.shutterX, 0, 0])[0]), x: P.shutterX, zc: r2(SHUTTER.Zc), stem: r2(SHUTTER.stem), podInnerY: r2(SHUTTER.podInnerY), capD: P.shutterPressCapD, flangeD: P.shutterActuatorFlangeD, chamberW: r2(2 * SHUTTER.rF), chamberH: r2(SHUTTER.chamberH), free: P.shutterSwitchFree, legCrush: P.shutterLegCrush },
  print: { shrinkPct: P.shrinkPct, ledgeW: P.ledgeW, inserts: 0, screws: { face: "none: glued to the plate", frame: "none: two latches" }, gaugePockets: P.camGaugePockets },
  slide: { bumpClosedY: r2(FACE.bumpClosedY), bumpOpenY: r2(FACE.bumpOpenY), teeth: FACE.teeth.map((t) => ({ name: t.name, land: t.land.map(r2) })), arm: [P.sliderArmT, P.sliderArmSlit, P.sliderArmRoot], bumpOut: P.sliderBumpOut, restPress: P.sliderRestPress, lipGap: FACE.lipGap.map(r2) },
  bracket: { plate: [BRACKET.x0, BRACKET.y0, BRACKET.x1, BRACKET.y1].map(r2), plateZ: [r2(BRACKET.plateZ0), r2(BRACKET.plateZ1)], window: P.combWindow, chamfer: P.combChamfer, ribs: { proud: P.combRibProud, base: P.combRibBase, at: P.combRibAt }, leaves: { z: [r2(BRACKET.tongueZ0), r2(BRACKET.tongueZ1)], faceZ: r2(BRACKET.faceZ), press: P.bracketPress, tip: P.bracketTongueTip, root: P.bracketTongueRoot, t: P.bracketTongueT, w: P.bracketTongueW }, sheet: { y: [r2(BRACKET.sheetY0), r2(BRACKET.sheetY1)], z: [r2(BRACKET.sheetZ0), r2(BRACKET.sheetZ1)] }, blocks: BRACKET.blocks.map((b) => b.map(r2)), tailY1: BRACKET.tailY1, posts: { at: BRACKET.posts, square: P.bracketPost, screw: `M2 x ${BRACKET.screwLen}`, engage: r2(BRACKET.screwEngage), seatZ: r2(BRACKET.seatZ) }, feet: { at: BRACKET.feet, square: P.bracketPost, t: P.bracketFootT, screw: `M2 x ${BRACKET.topScrewLen}`, engage: r2(BRACKET.topScrewEngage) }, legs: BRACKET.legAngles.map((a) => ({ name: a.name, deg: r2(a.deg) })) },
  jig: { bar: [JIG.barX0, JIG.barY0, JIG.barX1, JIG.barY1].map(r2), barZ: [r2(JIG.barZ0), r2(JIG.barZ1)], plate: [JIG.plateX0, JIG.plateY0, JIG.plateX1, JIG.plateY1].map(r2), plateZ: [r2(JIG.plateZ0), r2(JIG.plateZ1)], pin: P.jigPinD, pinEndZ: r2(JIG.pinEndZ), cone: [r2(2 * JIG.coneR0), r2(JIG.coneH)], arm: [P.jigArmT, r2(JIG.armL), P.jigArmClr], tooth: [P.jigToothD, P.jigToothAngle, r2(JIG.toothRootZ), r2(JIG.toothApexZ)], sprung: r2(JIG.sprung), hook: r2(JIG.hook), clampN: r2(JIG.clampN), markW: P.jigMarkW },
  files, gates: { total: checks.length, failed: checks.filter((c) => !c.pass).length }, checks,
};
fs.writeFileSync(path.join(outDir, "carrier-body-release-report.json"), JSON.stringify(report, null, 2));
console.log(`${checks.length} gates, ${report.gates.failed} failed. Body ${report.body.width} x ${report.body.height} x ${report.body.depth} mm.`);
for (const [k, f] of Object.entries(files)) console.log(`  ${k}: ${f.size.join(" x ")} mm, ${f.volumeCm3} cm^3, ${f.triangles} triangles`);
if (report.gates.failed) { for (const c of checks.filter((c) => !c.pass)) console.log(`  FAIL ${c.name}: ${c.details}`); process.exit(1); }
