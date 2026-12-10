# @kino/studio

KINO Studio: the browser app that talks to a D4 over one USB cable. It speaks
the KINO Device Protocol through `@kino/kdp` and Web Serial, so it needs
desktop Chrome or Edge. Nothing in it reaches around the protocol to a port.

Version: `apps/studio/package.json`, also listed in [`versions.json`](../../versions.json).

## Three shells

`src/app/shell.ts` decides which one opens.

| Address | Shell | For |
|---|---|---|
| `/` | simple shell (default) | the owner: photos off the camera, the shutter, firmware updates, the Roll setup |
| `?dev=1`, or the **Developer mode** switch | full workbench | the bench: all four sensors, looks, calibration, sync and skew bench, storage, logs, recovery |
| `/service`, `?service=1` | Service | the engineering surface at its own address: every bench, table, counter and worksheet, under a permanent band so a screenshot of it is never taken for the product |

`?dev=1` applies to one visit. The switch is remembered in `localStorage`
(`kino-studio-shell`). `?dev=0` forces the simple shell.

## Run

```bash
npm ci                          # repository root
npm run dev -w @kino/studio     # http://localhost:5175/
```

The port is fixed in `vite.config.ts`: roll-web 5173, studio 5175. The build
uses a relative base, so `dist/` works from any path:

```bash
npm run build -w @kino/studio
npm run preview -w @kino/studio
```

Firmware builds from Studio go through `npm run firmware:daemon` at the
repository root ([`docs/FIRMWARE_BUILDER.md`](../../docs/FIRMWARE_BUILDER.md)).

## Test

```bash
npm run test -w @kino/studio    # vitest, no hardware
npm run lint -w @kino/studio    # tsc -b --noEmit
```

The suites run against `MockKinoDevice` from
[`@kino/test-fixtures`](../../packages/test-fixtures/README.md), which answers
KDP the way the firmware does. Root `npm run test:unit` includes them.

## Where things are

| Path | Holds |
|---|---|
| `src/app/` | shell choice, the app frame, `ServiceShell.tsx` |
| `src/customer/` | the simple shell |
| `src/developer/` | bench, bring-up, conformance and power-load logic for the workbench |
| `src/device/` | `KinoDevice.ts`, the device facade over `KinoProtocolClient`; media, backup, sounds, tether, local card import |
| `src/firmware/` | catalog, manifests, hashing, the updater, the build-daemon client |
| `src/roll/` | the Roll server client and the camera's Roll operations |
| `src/skew/` | skew statistics and report, sync-edge integrity |
| `src/recipes/` | look types and the cube LUT |

## Docs

- [`docs/STUDIO_DEVICE_INTEGRATION.md`](../../docs/STUDIO_DEVICE_INTEGRATION.md): how Studio drives the camera
- [`docs/reference/STUDIO_SPEC.md`](../../docs/reference/STUDIO_SPEC.md) and [`PRODUCT.md`](../../PRODUCT.md): what it is meant to be and how it speaks
- [`firmware-contract/README.md`](../../firmware-contract/README.md): the commands it sends
- [`docs/TROUBLESHOOTING.md`](../../docs/TROUBLESHOOTING.md): browser, USB and protocol failures
