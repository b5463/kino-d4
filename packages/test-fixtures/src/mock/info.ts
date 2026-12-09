// What the device reports about itself: camera info, capabilities, power stage.

import type { CamId, CameraInfo, Capabilities } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';

export function cameraInfo(d: MockKinoDevice, id: CamId): CameraInfo {
  const cam = d.cams[id];
  const offline = d.busUnreachable(id);
  const sensorMissing = cam.fault === 'sensor-missing';
  const timeout = id === 'cam2' && d.scenarios.cam2Timeout;
  const rebooting = cam.rebootUntil > d.now();
  return {
    id,
    online: !offline && !rebooting,
    sensor: sensorMissing ? null : cam.sensorProfile === 'OV5640_AF' ? 'OV5640' : 'OV3660',
    sensorDetected: !offline && !rebooting && !sensorMissing,
    ...(cam.focus ? { focus: { ...cam.focus } } : {}),
    firmware: d.camFirmware(id),
    state: offline
      ? 'offline'
      : rebooting
        ? 'rebooting'
        : cam.updating
          ? 'updating'
          : timeout
            ? 'timeout'
            : sensorMissing
              ? 'error'
              : cam.armedUntil > d.now()
                ? 'armed'
                : 'ready',
    latencyMs: offline ? 0 : timeout ? 900 : Math.round(d.rand(2, 9) * 10) / 10,
    uartErrors: cam.uartErrors,
    // What the preview pump did on this channel (0.4.18+): counted for all
    // four whatever the link says, like build_camera_info() does.
    viewfinder: {
      frames: cam.viewfinder.frames,
      fpsX10: d.viewfinderFpsX10(id),
      drops: { ...cam.viewfinder.drops },
    },
    lastCapture: offline
      ? null
      : {
          ageS: Math.round((d.now() - cam.lastCaptureAt) / 1000),
          jpegKB: cam.jpegKB,
          durationMs: cam.durationMs,
          gpioSkewUs: cam.gpioSkewUs,
        },
  };
}

/**
 * The capability report, base flags merged with any Twin override (§11).
 *
 * One function rather than an object literal inside GET_CAPABILITIES, so a
 * handler that has to behave according to a flag — GET_POWER_STATUS on
 * `powerTelemetry` — reads the same object the host was shown. A device
 * that reports a flag one way and acts another is the drift the report
 * exists to prevent.
 */
export function effectiveCapabilities(d: MockKinoDevice): Capabilities & Record<string, boolean | number> {
  const legacy = d.scenarios.legacyFirmware;
  // Checked against kdp's Capabilities; syncBench is the one flag the
  // reference device adds (see below).
  const base = {
    cameraCount: 4,
    wiggle: true,
    quad: true,
    gallery: true,
    flashControl: true,
    // A firmware that predates the timing work reports these false;
    // Studio must degrade gracefully rather than time out.
    vsyncTelemetry: !legacy,
    phaseCalibration: !legacy,
    xiaoProxyUpdate: !legacy,
    linkBench: !legacy,
    customSounds: !legacy,
    // True, not `!legacy`, because the four recipe handlers below are
    // unconditional: neither the legacy nor the unsupportedCommands
    // scenario removes them, and a device that claimed otherwise while
    // still answering would be the drift this report exists to prevent.
    // A firmware profile that predates 0.4.8 turns the flag off through
    // its own capability map instead.
    recipes: true,
    // OV5640_AF capability group (audit #55): derived from the actual
    // per-camera sensor profiles, never assumed from a model name.
    autofocus: !legacy && d.hasAutofocus(),
    focusLock: !legacy && d.hasAutofocus(),
    manualFocus: !legacy && d.hasAutofocus(),
    // 04 §7 Network/Roll. Same predicate the dispatcher gates on, so
    // what the device claims and what it answers cannot drift apart.
    rollUpload: d.supportsNetworkRoll(),
    network: d.supportsNetworkRoll(),
    roll: d.supportsNetworkRoll(),
    // The reference device's own flag (commands.md: "syncBench is the only
    // flag the reference device reports that the interface does not
    // declare"). Firmware never emits it and dispatches SYNC_BENCH without a
    // gate; here it rides the same predicate as the gate on the command so
    // the legacy scenario's claim and answer agree.
    syncBench: d.supportsBench(),
    // Milestone 1B bench diagnostics — same predicate as the gate on
    // STORAGE_SELF_TEST / CAMERA_LINK_STATS(_RESET) / CAMERA_SOAK_TEST /
    // GET_HW_VALIDATION below.
    benchDiagnostics: d.supportsBench(),
    // The Screen group (#246): same predicate as the gate on GET_SCREEN,
    // SCREEN_PLATE, UI_TAP and UI_KEY below.
    screenControl: d.supportsScreen(),
    // True for the demo device, which is a body whose backlight is on a
    // PWM channel — `body.brightness` is stored and echoed and there is
    // no panel here to darken, so nothing dims either way. It reports
    // true so the enabled path of Studio's slider has a device to run
    // against; D4-V1 hardware cannot dim (contract D11) and the 0.4.9
    // firmware profile turns the flag off through its capability map.
    brightnessControl: true,
    // The seven flags D17 records the firmware advertising, stated here so
    // the demo device stops under-advertising what every real profile
    // already says. Each is a hardware or build fact, not a demo choice:
    /** GET/SET/SAVE/RESET_CONFIG answer (0.2.0+). */
    configStore: true,
    /** MEDIA_LIST/INFO/DELETE/FAVORITE answer; `gallery` above is the pixels. */
    mediaIndex: true,
    /** autoDimS / sleepS / camIdleTimeoutS act — the half of power that works. */
    powerManagement: true,
    /**
     * False, and the firmware hardcodes it false: nothing on D4-V1 routes a
     * sense divider or a gauge bus to the P4 (contract D10). GET_POWER_STATUS
     * reads this same object, so batteryV/batteryPct are null on the wire
     * unless a Twin override flips it — the internal pack model is for the
     * Twin's POWER tab, not for the protocol.
     */
    powerTelemetry: false,
    /**
     * False since ECN-0003: GPIO28 / JP1 21 went to the shutter and the
     * flash became an external module with no P4 pin. `flashControl` above
     * stays true — the firmware holds the window open with nothing on the
     * other end, which is exactly the distinction the two flags exist for.
     */
    flashHardware: false,
    /** The ESP32-C6 is on the Guition carrier whatever the build links. */
    radioFitted: true,
    /**
     * A route to that radio is what the network group needs, so this rides
     * the same predicate as `network`: the default D4-V1 build has none and
     * every real profile overrides it to false; the demo device, which
     * answers NETWORK_STATUS "connected", cannot honestly say otherwise.
     */
    radioRouted: d.supportsNetworkRoll(),
  } satisfies Capabilities & { syncBench: boolean };
  // KINO Twin §11: editable to test future firmware/hardware.
  return { ...base, ...(d.capabilityOverrides ?? {}) };
}

/**
 * Where the panel's idle timeouts have got to (contract D11), from the
 * body's own activity clock: `awake` → `dim` at `autoDimS` → `asleep` at
 * `sleepS`, 0 meaning never. The camera bank has its own timeout and is not
 * a stage. Tracked on hardware that cannot dim, exactly as the firmware
 * tracks it — the stage is real, the brightness change is not.
 */
export function powerStage(d: MockKinoDevice): {
  stage: 'awake' | 'dim' | 'asleep';
  idleSeconds: number;
  displayOn: boolean;
  cameraBankPowered: boolean;
} {
  const idleSeconds = Math.max(0, Math.floor((d.now() - d.lastActivityAt) / 1000));
  const { autoDimS, sleepS, camIdleTimeoutS } = d.config.body;
  const stage = sleepS > 0 && idleSeconds >= sleepS ? 'asleep' : autoDimS > 0 && idleSeconds >= autoDimS ? 'dim' : 'awake';
  return {
    stage,
    idleSeconds,
    displayOn: stage !== 'asleep',
    cameraBankPowered: !(camIdleTimeoutS > 0 && idleSeconds >= camIdleTimeoutS),
  };
}
