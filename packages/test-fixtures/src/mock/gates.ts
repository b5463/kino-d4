// Command groups a firmware build may not have. The dispatcher gates on these
// lists and GET_CAPABILITIES reports the same conditions.

import { Cmd } from '@kino/kdp';

/**
 * Commands a firmware build may not have. 04 §6: never silence, always a
 * NACK with a reason, so Studio says "not supported" instead of waiting out
 * a timeout. `unsupportedCommands` turns the whole optional surface off at
 * once; `legacyFirmware` is the narrower pre-timing build.
 */
export const OPTIONAL_COMMANDS: number[] = [
  Cmd.CAMERA_PHASE,
  Cmd.LINK_BENCH,
  Cmd.SET_LINK_BAUD,
  Cmd.GET_SOUNDS,
  Cmd.SOUND_BEGIN,
  Cmd.SOUND_CHUNK,
  Cmd.SOUND_END,
  Cmd.SOUND_READ,
  Cmd.SOUND_DELETE,
];

/**
 * The Network/Roll group. Unlike the commands above, these have no legacy
 * check further down, so the gate here is the only thing enforcing them —
 * and it has to use exactly the condition GET_CAPABILITIES reports for
 * `network`/`roll`/`rollUpload`. A device that advertises no network support
 * and then answers NETWORK_LIST is a worse mock than one that has no
 * network support at all.
 *
 * SYNC_BENCH is not in this list any more. It was never a network command:
 * firmware dispatches it unconditionally since 0.4.31 and it needs no
 * radio. It is gated below with the diagnostics, on the same predicate as
 * the mock-only `syncBench` flag, so the claim and the answer still agree.
 */
export const NETWORK_ROLL_COMMANDS: number[] = [
  Cmd.NETWORK_LIST,
  Cmd.NETWORK_SET,
  Cmd.NETWORK_DELETE,
  Cmd.NETWORK_STATUS,
  Cmd.ROLL_STATUS,
  Cmd.ROLL_CREATE,
  Cmd.ROLL_JOIN,
  Cmd.ROLL_LEAVE,
  Cmd.UPLOAD_QUEUE_STATUS,
  Cmd.UPLOAD_QUEUE_RETRY,
  Cmd.UPLOAD_ENQUEUE,
];

export const SCREEN_COMMANDS: number[] = [Cmd.GET_SCREEN, Cmd.SCREEN_PLATE, Cmd.UI_TAP, Cmd.UI_KEY];

export const BENCH_COMMANDS: number[] = [
  Cmd.STORAGE_SELF_TEST,
  Cmd.STORAGE_BENCH,
  Cmd.CAMERA_LINK_STATS,
  Cmd.CAMERA_LINK_STATS_RESET,
  Cmd.CAMERA_SOAK_TEST,
  Cmd.GET_HW_VALIDATION,
];
