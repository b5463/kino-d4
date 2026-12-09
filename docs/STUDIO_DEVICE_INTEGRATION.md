# Studio device integration

How Studio talks to any KINO (issue #72).

## One contract, three transports

```text
Studio page → KinoDevice facade → KinoProtocolClient → Transport
                                            ├─ SerialTransport    (physical D4, Web Serial)
                                            ├─ BroadcastTransport (KINO Twin, same origin)
                                            └─ WebSocketTransport (KINO Twin, over the relay)
```

There is no `if (twin)` anywhere in device operations: the connect screen
offers `CONNECT KINO TWIN` when a Twin tab is detected on the origin, and
everything after `connectWith()` is transport-blind. Telemetry provenance is
carried by the transport kind (`· TWIN`, `· USB` suffixes) and by per-value
labels (`SIMULATED`, `MEASURED`, `NOT REPORTED`).

Studio has no simulator of its own. It used to ship an in-tab demo device on
a `MockTransport`; KINO Twin replaced it (issue #110), and the reference
`MockKinoDevice` is now test infrastructure that Twin and the suites drive,
not something the product bundles. `MockTransport` remains a valid
`TransportKind` and the test suites open sessions through
`session.ts` → `connectTransport()`, which is the only seam that still
reaches it.

## Working against a narrower firmware

A firmware build may implement fewer commands than Studio knows. `populateAll`
(`apps/studio/src/app/session.ts`) tolerates `UNSUPPORTED_COMMAND` on
each optional read individually — power, config, recipes, calibration and
runtime stats degrade to "absent" instead of failing the connection.

The narrowest case is the Milestone 1B build, firmware 0.1.0 (the Twin's
`d4-m1b` profile). Studio connects to it and renders what exists: camera
health, storage, bench diagnostics, logs, self test. Everything else shows its
capability-gated "not supported by firmware x.y.z" state. Current firmware
answers far more; the dispatched and unimplemented commands are listed in
[`firmware-contract/README.md`](../firmware-contract/README.md), D17, and the
Twin profile closest to it is `d4-settings-0-4-9`
([`TWIN_FIRMWARE_MODEL.md`](TWIN_FIRMWARE_MODEL.md)).

The conformance suite (Developer → CONFORMANCE) is the acceptance harness:
its bench-diagnostics cases run against Twin today and against physical
firmware unchanged; unsupported classifications are expected states, not
failures.

## Captures

Twin captures arrive exactly like camera captures: `Evt.CAPTURE` → gallery
merge notice → `MEDIA_LIST/THUMB/READ`. With the Twin stage running, the
bytes Studio downloads are the actual virtual-sensor renders (verified by
the integration contract test). Under the `d4-m1b` profile the gallery is
unsupported, as it was on the 0.1.0 build. Firmware from 0.3.0 on serves the
`MEDIA_*` group.

## Firmware

Updates flow: package (built locally via the FIRMWARE BUILDER, downloaded
from the Roll catalog, or loaded from disk) → compatibility check against
the connected device → maintenance mode → `FW_BEGIN/CHUNK/END` per target →
device-side SHA-256 → reboot → reconnect → health check. Twin runs this
end-to-end under `d4-sim-full`. The physical body has answered `FW_BEGIN`..
`FW_STATUS` since 0.4.58 and the maintenance pair since 0.4.62
([`FIRMWARE_BUILDER.md`](FIRMWARE_BUILDER.md#flash)).
