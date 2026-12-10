# @kino/test-fixtures

The reference device and its fixtures. `MockKinoDevice` speaks KDP on the device side, so the decoder, `KinoProtocolClient`, the device facade and Studio's UI run against it unchanged. KINO Twin and `scripts/kino-ui-walk.mjs --mock` use the same class. The contract it implements is [`firmware-contract/README.md`](../../firmware-contract/README.md).

## Where the reference device lives

`src/MockKinoDevice.ts` holds the device's state, the frame decoder on its input, and the public controls tests and Twin call (scenarios, faults, firmware profiles). It hands every decoded command to `src/mock/dispatch.ts`. The command handling lives in `src/mock/`:

| File | Owns |
|---|---|
| `dispatch.ts` | The command router: firmware-profile and capability gates, then one case per command. Commands without their own module are answered here: `HELLO`, `GET_CAPABILITIES`, `GET_DEVICE_INFO`, `GET_CAMERA_INFO`, `GET_POWER_STATUS`, `GET_STORAGE_STATUS`, `GET_CONFIG`, `SET_CONFIG`, `SAVE_CONFIG`, `RESET_CONFIG`, `GET_MODES`, `SET_MODE`, `GET_RECIPES`, `SET_RECIPE`, `UPLOAD_RECIPE`, `DELETE_RECIPE`, `CAMERA_STATUS`, `CAMERA_TEST`, `CAMERA_PREVIEW`, `CAMERA_CAPTURE`, `CAMERA_ARM`, `GET_LOGS`, `CLEAR_LOGS`, `GET_RUNTIME_STATS`, `ENTER_MAINTENANCE`, `EXIT_MAINTENANCE`, `REBOOT`, `FACTORY_RESET`, `FW_QUERY`, `FW_ABORT`, `FW_STATUS`, `SET_LINK_BAUD`, `UPLOAD_ENQUEUE`, `UPLOAD_QUEUE_RETRY`. `GET_SCREEN`, `SCREEN_PLATE`, `UI_TAP` and `UI_KEY` are routed here to `src/MockScreen.ts` |
| `gates.ts` | The optional command groups (bench, network and Roll, screen) a firmware build may lack; the dispatcher NACKs them and `GET_CAPABILITIES` reports the same lists |
| `info.ts` | `GET_CAMERA_INFO` per camera, the capability report with Twin overrides, the power stage |
| `capture.ts` | One four-camera capture from trigger to `CAPTURE_DONE`, and the timing it reports |
| `bench.ts` | `STORAGE_SELF_TEST`, `STORAGE_BENCH`, `CAMERA_LINK_STATS`, `CAMERA_LINK_STATS_RESET`, `CAMERA_SOAK_TEST`, `GET_HW_VALIDATION`, `LINK_BENCH`; the per-camera diagnostic capture `CAMERA_TEST` shares |
| `calibration.ts` | `CAMERA_CALIBRATE` and the stored result |
| `focus.ts` | `CAMERA_FOCUS`: autofocus runs and manual lens positions |
| `phase.ts` | `CAMERA_PHASE`: per-camera sensor phase offsets |
| `syncBench.ts` | `SYNC_BENCH`: the blocking reply real builds send, and the job form |
| `selfTest.ts` | `SELF_TEST`: the six checks in the firmware's order and their events |
| `firmware.ts` | `FW_BEGIN`, `FW_CHUNK`, `FW_END` and the apply and reboot chain |
| `media.ts` | `MEDIA_LIST`, `MEDIA_INFO`, `MEDIA_THUMB`, `MEDIA_READ`, `MEDIA_DELETE`, `MEDIA_FAVORITE`, `MEDIA_PIVOT` |
| `sounds.ts` | `GET_SOUNDS`, `SOUND_BEGIN`, `SOUND_CHUNK`, `SOUND_END`, `SOUND_READ`, `SOUND_DELETE` |
| `wav.ts` | The WAV header check `wav_probe()` makes, with its refusal strings |
| `networkRoll.ts` | `NETWORK_LIST`, `NETWORK_SET`, `NETWORK_DELETE`, `NETWORK_STATUS`, `ROLL_STATUS`, `ROLL_CREATE`, `ROLL_JOIN`, `ROLL_LEAVE` |
| `uploads.ts` | The Roll upload queue: backlog, drain timer, the `UPLOAD_QUEUE_STATUS` report |
| `outbound.ts` | Device to host: replies, events, and the transport faults a scenario injects (corruption, split writes, coalescing, link drop) |
| `wire.ts` | Outbound byte shaping that keeps its own state, such as the coalescing window |
| `frameSource.ts` | How the device asks an outside renderer (Twin) for JPEG frames, and the timeout that keeps a stuck renderer from hanging a request |
| `model.ts` | State shapes, limits and timing constants |
| `defaults.ts` | The starting config, calibration and demo sound of a fresh device |
| `ambient.ts` | Background log lines an idle body writes |
| `deepMerge.ts`, `rng.ts` | A config merge helper and a seeded PRNG (mulberry32), so a job reports the same numbers twice |

Beside the device in `src/`: `MockMediaStore.ts` (the card's captures), `MockScreen.ts` (the Screen group: flat RGB565 stand-ins for the body's screens, not pixel copies), `firmwareProfiles.ts` (which command surface each firmware generation answers), `scenarios.ts` (the fault switches Twin's FAULTS panel and the tests toggle), `factoryRecipes.ts` and `recipes.ts` (looks and their validator).

To find the handler for a command, search `src/mock/dispatch.ts` for `case Cmd.<NAME>`.

## Tests

```bash
npm run test -w @kino/test-fixtures
```
