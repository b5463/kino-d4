// KDP wire types: capability negotiation. Import through ../types.

import type { Resolution } from './config';

// ---- Capability negotiation ----
// Studio must never assume a command exists. Firmware advertises what it
// implements; unsupported features render as "not supported by firmware
// x.y.z" instead of timing out.

export interface Capabilities {
  cameraCount: number;
  wiggle: boolean;
  quad: boolean;
  gallery: boolean;
  flashControl: boolean;
  /** Firmware can report per-sensor VSYNC phase. */
  vsyncTelemetry: boolean;
  /** Firmware can re-phase sensors to align frame timelines. */
  phaseCalibration: boolean;
  /** P4 can forward firmware images to the XIAOs. */
  xiaoProxyUpdate: boolean;
  /** UART link benchmark and baud switching. */
  linkBench: boolean;
  /** Custom sound clips can be stored and used as the shutter sound. */
  customSounds: boolean;
  /**
   * The look/recipe family exists: `GET_RECIPES`, `SET_RECIPE`,
   * `UPLOAD_RECIPE`, `DELETE_RECIPE`. Optional — firmware older than 0.4.8
   * omits it, and an absent flag means the commands NACK
   * `UNSUPPORTED_COMMAND`, not that the answer is unknown. A look is stored
   * and selected here; nothing in this firmware applies one to a sensor.
   */
  recipes?: boolean;
  /**
   * OV5640_AF capability group (audit #55). Absent on OV3660 firmware — the
   * whole focus surface disappears with it. Never assume these from the
   * sensor name; the firmware declares what it actually drives.
   */
  autofocus?: boolean;
  /** AF can lock the lens for a capture group (Wiggle: focus → lock → arm → capture). */
  focusLock?: boolean;
  /** The VCM position can be set directly (MANUAL mode). */
  manualFocus?: boolean;
  /**
   * Milestone 1B bench diagnostics (issue #66): STORAGE_SELF_TEST,
   * CAMERA_LINK_STATS(_RESET), CAMERA_SOAK_TEST, GET_HW_VALIDATION, and the
   * extended CAMERA_TEST / GET_STORAGE_STATUS payloads. Optional: firmware
   * predating 1B omits it.
   */
  benchDiagnostics?: boolean;
  /**
   * Network / Roll command group (KDP 0xa0–0xa9). `network` covers
   * NETWORK_LIST/SET/DELETE/STATUS; `roll` covers ROLL_* and the upload
   * queue, and `rollUpload` the queue on its own. All three optional:
   * firmware without the group omits them, and absence is an answer, not an
   * unknown.
   *
   * `rollUpload` shipped before this interface was settled and was read off
   * the untyped reported object for a while. It is declared here now because
   * a flag the firmware advertises (D17 lists it) and the type does not is
   * exactly how a gate ends up with two implementations that disagree.
   */
  network?: boolean;
  roll?: boolean;
  rollUpload?: boolean;
  // The seven flags D17 records GET_CAPABILITIES as advertising and this
  // interface never declared. Optional for the ordinary reason — firmware
  // that predates a flag omits it — and each follows the same rule as the
  // rest: absent is a "no", not an "unknown". A host that reads a missing
  // flag as permission gets a panel issuing commands the body will NACK.
  /** The settings store answers: GET/SET/SAVE/RESET_CONFIG (D17, from 0.2.0). */
  configStore?: boolean;
  /**
   * A flash emitter is fitted and reachable from the body. Reported apart from
   * `flashControl` on purpose (D17): the firmware can hold a flash window open
   * with no LED on the other end of it — D4-V1 since ECN-0003, where GPIO28
   * went to the shutter and the flash became an external module.
   */
  flashHardware?: boolean;
  /**
   * The gallery index answers: MEDIA_LIST/INFO/DELETE/FAVORITE (D17). Separate
   * from `gallery`, which is pixels — MEDIA_READ and MEDIA_THUMB. 0.2.0 could
   * list captures it could not hand over.
   */
  mediaIndex?: boolean;
  /** `autoDimS`, `sleepS` and `camIdleTimeoutS` actually cut power (D10/D17). */
  powerManagement?: boolean;
  /**
   * The body can measure the cell. False on D4-V1, where no sense divider or
   * gauge bus reaches the P4, so `PowerStatus.batteryV` and `batteryPct` are
   * `null` (D10). Reported apart from `powerManagement` because a client
   * drawing a battery and a client setting a sleep timeout ask different
   * questions.
   */
  powerTelemetry?: boolean;
  /**
   * An ESP32-C6 radio coprocessor is soldered on. Reported apart from
   * `radioRouted` for the reason D17 gives: one boolean answering both
   * produced the old "NETWORK: NOT FITTED" display, which sent people looking
   * for a chip that was already on the carrier.
   */
  radioFitted?: boolean;
  /** The firmware has a transport to that radio. A build-time opt-in on D4-V1. */
  radioRouted?: boolean;
  /**
   * `BodyConfig.brightness` moves the backlight. False on D4-V1, where the
   * Guition carrier drives the panel backlight from a plain GPIO and the only
   * achievable states are lit and dark (contract D11) — the setting is stored
   * and echoed, and nothing dims.
   *
   * The one flag in this interface that a host must read as true when absent,
   * and the exception is deliberate: firmware older than 0.4.9 never answered
   * the question, and greying the slider on a body that never stated it cannot
   * dim would be inventing a limit. Only an explicit `false` disables the
   * control. Studio's `supports()` carries this as a named default rather than
   * as a general "missing means yes" rule — see D19.
   */
  brightnessControl?: boolean;
  /**
   * The body's own screen answers over KDP (#246): GET_SCREEN, SCREEN_PLATE,
   * UI_TAP and UI_KEY. Absent on firmware older than the group; absence is a
   * "no" like every other optional flag.
   */
  screenControl?: boolean;
}

/** Focus modes (audit #55). PARTY AUTO: AF then lock then capture. PARTY
 * FIXED: the stored calibrated position for common party distance. MANUAL:
 * direct lens position. Continuous per-camera AF is deliberately absent —
 * four independently hunting lenses destroy Wiggle frame consistency. */
export type FocusMode = 'party-auto' | 'party-fixed' | 'manual';

export type FocusState = 'idle' | 'searching' | 'locked' | 'failed';

export interface CameraFocus {
  mode: FocusMode;
  state: FocusState;
  /** VCM step position, null until the lens has been driven. */
  vcmPosition: number | null;
  /** Estimated subject distance in meters; null when unknown/unmeasured. */
  estimatedDistanceM: number | null;
  /** Locked for the capture group. */
  locked: boolean;
}

export interface DeviceLimits {
  maxUartBaud: number;
  currentUartBaud: number;
  maxResolution: Resolution;
  maxGalleryPageSize: number;
}

export interface CapabilitiesResponse {
  protocol: number;
  hardware: string;
  firmware: string;
  capabilities: Capabilities;
  limits: DeviceLimits;
  configSchemaVersion: number;
}

export type CapabilityName = keyof Capabilities;
