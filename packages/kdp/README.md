# @kino/kdp

The KINO Device Protocol on the host side: frames, CRC-32, the command
numbers, typed payloads, the request lifecycle, and the transports Studio and
the bench scripts use to reach a camera. This source is normative: when prose
and `src/protocol/` disagree, the code wins
([`docs/README.md`](../../docs/README.md#authority-order)). The firmware's C
side of the same framing is `firmware/components/kdp_core/`.

Version: `packages/kdp/package.json`, also listed in [`versions.json`](../../versions.json).

## The frame

Little-endian, from `src/protocol/packet.ts`:

| Field | Bytes |
|---|---:|
| magic `KI` (`0x4b 0x49`) | 2 |
| version | 1 |
| type | 1 |
| flags | 1 |
| reserved | 1 |
| sequence | 4 |
| payload length | 4 |
| payload | n, at most 16 384 |
| CRC-32 over header and payload | 4 |

The 14-byte header plus CRC is 18 bytes of overhead. The decoder is a byte
stream state machine: it never assumes one read is one frame, resynchronises on
the magic after corruption, and refuses a length past `MAX_PAYLOAD`. Sequence 0
is reserved for events; a request sequence wraps to 1.

## Where things are

| Path | Holds |
|---|---|
| `src/protocol/commands.ts` | command numbers, frame types and flags |
| `src/protocol/packet.ts`, `crc32.ts` | encoder, stream decoder, CRC |
| `src/protocol/KinoProtocolClient.ts` | requests, replies, timeouts, events |
| `src/protocol/timing.ts` | the three timing measurements kept apart: GPIO distribution skew, VSYNC phase skew, effective exposure skew |
| `src/protocol/flash.ts` | flash-pulse overlap maths for Studio's flash-timing bench |
| `src/protocol/types/` | typed payloads by group: core, config, capabilities, media, recipes, sounds, firmware, jobs, bench, calibration, screen, session, status |
| `src/transport/SerialTransport.ts` | Web Serial, for Studio in Chrome or Edge |
| `src/transport/NodeSerialTransport.ts` | Node serial, for the bench scripts in `scripts/` |
| `src/transport/WebSocketTransport.ts`, `BroadcastTransport.ts` | KDP over a WebSocket or a `BroadcastChannel` |
| `src/transport/MockTransport.ts` | the in-process transport the tests use |

There is no build step: workspaces import the TypeScript source.

## Test

```bash
npm run test -w @kino/kdp            # vitest, no hardware
npm run lint -w @kino/kdp
```

The firmware side runs the same contract fixtures under gcc:
`make -C firmware/components/kdp_core/host_tests test`.

## Changing the protocol

A command, payload or timing change moves this package, the firmware, the
reference device in [`@kino/test-fixtures`](../test-fixtures/README.md) and
[`firmware-contract/`](../../firmware-contract/README.md) together. The steps
are in [`docs/DEVELOPMENT.md`](../../docs/DEVELOPMENT.md); the one-page summary
is [`docs/reference/KDP_PROTOCOL.md`](../../docs/reference/KDP_PROTOCOL.md).
