# Studio + Twin acceptance tests

Issue #72. Two layers: the automated contract test, and the no-code virtual
walk. Labels: REAL (works now, verified), SIMULATED (works now, simulation
clearly labeled), FUTURE (waits on a later firmware milestone),
BLOCKED_BY_HARDWARE (waits on the physical bench).

## Automated contract test — REAL

`packages/test-fixtures/tests/firmwareIntegration.test.ts` (runs in CI):

1. Pin the device to the `d4-m1b` profile. It models firmware 0.1.0, not the
   current firmware; the test's `describe` block still calls it
   "current-firmware profile". The closest profile to the current firmware is
   `d4-settings-0-4-9` ([`TWIN_FIRMWARE_MODEL.md`](TWIN_FIRMWARE_MODEL.md)).
2. HELLO — product, protocol, nonce echo, session id.
3. GET_DEVICE_INFO / GET_CAPABILITIES / GET_STORAGE_STATUS /
   GET_CAMERA_INFO — the M1B shapes (CAM2–4 offline, one capability).
4. Unimplemented commands NACK with the firmware version.
5. CAMERA_TEST — checksummed capture result.
6. A frame-source capture produces REAL bytes: `MEDIA_READ` returns exactly
   the rendered JPEG, `MEDIA_THUMB` the rendered thumb, `CAMERA_PREVIEW`
   the rendered preview; all four cameras rendered.
7. REBOOT → reconnect → session changed.
8. OTA install of a `0.1.0` image over `FW_BEGIN/CHUNK/END` (SHA-256
   verified) switches the device to the `d4-m1b` profile.

Plus: the kdp_core host checks (framing), Twin's unit tests and Studio's,
including the conformance suite's capability-gated bench cases. Each runner
prints its own count.

## Virtual user acceptance walk (brief §46)

| Step | Status |
|---|---|
| Open Twin, see the D4 in 3D | REAL |
| STAGE tab → ADD PERSON | REAL |
| Distance preset 1.5 m | REAL |
| DIM PARTY lighting | REAL (SIMULATED light model) |
| See the person on the rear display viewfinder | SIMULATED render, labeled |
| Press SHUTTER (header / SCREEN tab) | REAL — framed-KDP capture path |
| Watch capture stages on display + 3D | REAL |
| Image generated | REAL JPEG from the virtual sensors |
| Open Studio, CONNECT KINO TWIN | REAL (same-origin tabs — `npm run preview:all` or one dev origin) |
| See the capture in the gallery, inspect metadata | REAL under `d4-sim-full` and every profile from `d4-capture-0-3` on; not available under `d4-m1b`, which has no media surface |
| Updates → FIRMWARE BUILDER → BUILD P4 / CAMNODE | REAL — canonical Docker build, real checks (daemon running) |
| LOAD BUILT PACKAGE → UPDATE → watch D4 reboot | REAL against Twin under `d4-sim-full`. No other profile's command list carries `FW_BEGIN`..`FW_STATUS`; the physical body has answered them since 0.4.58 |
| Reconnect, confirm firmware version + narrowed capabilities | REAL |
| Move the subject closer, parallax increases across CAM1–4 | REAL (four views under `d4-sim-full`; one camera online under the firmware-generation profiles) |
| Faults have consequences | REAL — FAULTS tab: offline/sd/crc faults change captures, NACKs, telemetry |
| Distinguish SIMULATED from MEASURED | REAL — transport suffixes + per-value labels |

## Brief §50 answers

Yes to every question. Two need a qualifier:

- *"Can Studio eventually use the same firmware artifact for real
  hardware?"* — yes. The artifact and manifest are the repository build.
  The physical body has taken `FW_BEGIN/CHUNK/END` since 0.4.58 and the
  maintenance pair Studio sends first since 0.4.62
  ([`FIRMWARE_BUILDER.md`](FIRMWARE_BUILDER.md#flash)). Direct `idf.py flash`
  uses the same binaries.
- *"Can I see that capture in Studio?"* — yes under `d4-sim-full` and under
  every profile from `d4-capture-0-3` on. The `d4-m1b` profile NACKs the
  gallery, as the 0.1.0 build did.

## BLOCKED_BY_HARDWARE

Everything in `firmware/HARDWARE_VALIDATION.md`: nothing in this integration
claims bench validation. The Twin's numbers stay SIMULATED until the
physical D4 produces measured ones.
