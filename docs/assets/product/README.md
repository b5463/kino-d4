# Product media

Three kinds of file belong here, and each is labelled so nobody has to guess which they are looking at.

**Captures of the running application.** A screenshot of Studio or Roll actually running. If the data behind it came from the simulator or the test uploader rather than a camera, the filename says `demo` or `simulated` and so does the caption.

**Firmware screen renders.** The camera's own screens, drawn by the firmware's own code on a workstation. Named `firmware-*-render.png`. These are not photographs of the panel and the caption must say so. Regenerate them with

```bash
make -C firmware/p4/host_preview && firmware/p4/host_preview/preview out/
```

which writes every screen as PPM for both hands (`out/` is the right hand, `out/left/` the left), including the failure states and the frames of every transition. Convert the ones you need to PNG with any converter that reads PPM, for example Pillow:

```bash
python3 -c "from PIL import Image; Image.open('out/menu.ppm').save('docs/assets/product/firmware-menu-render.png', optimize=True)"
```

The renderer is also a gate: it exits non-zero if any screen sets type outside the page margin, sets a word under its contrast floor, or leaves a touch target under 52 px, so a render that came out of a passing run is a render that passed all three.

**Photographs of the hardware.** None yet. The shot list is below.

## Current assets

| File | What it is | Captured |
|---|---|---|
| `firmware-menu-render.png` | The menu: SHOOT plate and five rows, two camera stubs silent | 2026-12-10, 0.4.81 |
| `firmware-start-render.png` | The start, all four cameras answered: four quarters cut to the page, the ODD JOBS mark | 2026-12-10, 0.4.81 |
| `firmware-start-three-render.png` | The same start with the third camera silent: its quarter in the fault colour | 2026-12-10, 0.4.81 |
| `firmware-shoot-render.png` | The finder, a test gradient in place of the picture | 2026-12-10, 0.4.81 |
| `firmware-shoot-light-render.png` | The finder with ATTACHED LIGHT on: the SHOOT button under MENU | 2026-12-10, 0.4.81 |
| `firmware-look-render.png` | LOOK: the recipe, what it does at capture, colour and mode | 2026-12-10, 0.4.81 |
| `firmware-gallery-render.png` | GALLERY: six test thumbnails a page with their four-marks | 2026-12-10, 0.4.81 |
| `firmware-roll-active-render.png` | ROLL: QR, code, status, photo and upload counts | 2026-12-10, 0.4.81 |
| `firmware-connection-render.png` | SETTINGS › CONNECTION: radio, Wi-Fi, signal, address, Studio, time zone | 2026-12-10, 0.4.81 |
| `firmware-about-render.png` | ABOUT: the unit, the four cameras, the maker | 2026-12-10, 0.4.81 |
| `roll-feed-demo.png` | Roll guest feed at 1280 × 800, 12 test-uploader captures | 2026-09-09, **recapture after the Roll web redesign** |
| `roll-photo-demo.png` | Roll photo page at 1280 × 800, same captures | 2026-09-09, **recapture after the Roll web redesign** |
| `studio-connected.png` | Studio's full workbench against a simulated camera | 2026-08, **stale; recapture after the Studio redesign** |

Every firmware render is the right hand at launch shade 0, the shade every render uses, from the working tree of 2026-12-10 (firmware 0.4.81 plus the uncommitted 0.4.82 capture change, which draws nothing different). The host build has no sensor, no wall clock and two silent camera stubs, so the finder shows a gradient, the thumbnails are test images, and most headers read `2 LENSES DOWN`. Roll names, codes, network names and addresses in them are invented by `preview.c`.

**The start pair is one picture in two states, and the pairing is the point.** Each quarter is a camera and cuts to the page when it answers; a camera silent at 1.6 s cuts to the fault colour. Showing only the healthy one would make it look like decoration. They are frames 14 of `start_all4` and 16 of `start_three`.

Pictures of the body are not kept here. The current carrier body renders are written by its generator into `hardware/cad/KINO_CARRIER_BODY/previews/`, and every revision's renders are archived under `docs/assets/making-of/`.

The Roll pair was recaptured on the day the tile geometry was repaired — the previous versions showed a flat four-column grid with `40 min ago` under every tile, which is two UI generations old.

### What the test uploader's frames look like

A flat colour field with a white bar that shifts position between the four frames. That is deliberate: it makes parallax visible and makes a wrong frame order obvious. It is not a photograph and it does not pretend to be, which is why every caption on those files says demo.

## Physical shot list

Still needed, and only a real camera can produce them:

| Filename | Required content |
|---|---|
| `d4-front.jpg` | Straight front view, the four lenses and the sliding cover visible |
| `d4-back.jpg` | Display, controls, ports, and something for scale |
| `d4-internals.jpg` | Open body with labelled boards, battery and harness routing |
| `d4-camera-bar.jpg` | Lens spacing and how rigidly the row is mounted |
| `real-wiggle.gif` | A genuine four-camera capture, with consent from anyone in it |

`d4-front.jpg` used to ask for the flash. There is no flash: `ECN-0003` dropped the assembly and gave its enable pin to the shutter, so do not go looking for one to photograph.

Do not commit empty placeholders or generated product photography.

## Capture rules

- Strip EXIF location and device-owner metadata.
- Remove serial numbers, Wi-Fi names, tokens, and private Roll details.
- Get consent from every recognisable person.
- Keep originals outside the repository; commit a sensibly sized derivative.
- Say whether a result came from D4 hardware, the Studio simulator, or a firmware render.
- Preserve aspect ratio. Do not stretch a logo or a UI capture.
