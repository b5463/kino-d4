// KDP wire types: device, camera, power, storage, runtime and log reports. Import through ../types.

import type { CamId } from './core';
import type { CameraFocus } from './capabilities';
import type { ShootMode } from './config';

export interface DeviceInfo {
  product: string;
  hardware: string;
  serial: string;
  protocol: number;
  p4Firmware: string;
  cameraFirmware: [string, string, string, string];
  sensors: [string, string, string, string];
  sdPresent: boolean;
  sdFreeMB: number;
  activeMode: ShootMode;
  activeRecipe: string;
}

export type CameraState =
  | 'ready'
  /**
   * CAMERA_ARM accepted: the sensor is primed and waiting for the shared
   * trigger edge. Not `busy` — an armed camera has nothing to do but wait,
   * and one still armed after a burst missed the trigger rather than ran
   * slow. Exits are the capture itself and the arm timeout; there is no
   * CAMERA_DISARM (firmware-contract/commands.md records why).
   */
  | 'armed'
  | 'busy'
  | 'capturing'
  | 'updating'
  | 'rebooting'
  | 'timeout'
  | 'offline'
  | 'error';

export interface CameraInfo {
  id: CamId;
  online: boolean;
  /** Null when `sensorDetected` is false (04 §20 sensor-missing) — the module still answers the bus, but has nothing to report. */
  sensor: string | null;
  sensorDetected: boolean;
  firmware: string;
  state: CameraState;
  latencyMs: number;
  uartErrors: number;
  lastCapture: {
    ageS: number;
    jpegKB: number;
    durationMs: number;
    /**
     * Spread of the shared trigger edge's arrival across the four cameras.
     * NOT exposure alignment: 300 µs here is routine while the sensors were
     * 20 ms apart. It was called `skewUs`, and the same quantity was called
     * `triggerSkewUs` in capture metadata — two names, neither saying GPIO,
     * which is how it kept being read as proof of sync.
     */
    gpioSkewUs: number;
  } | null;
  /**
   * What the preview pump did on this channel. Optional and additive;
   * firmware 0.4.18+.
   *
   * `drops` is keyed by reason and cumulative for the session — two readings
   * give a rate, where a self-clearing counter would lose whatever happened
   * between polls. Before this, a frame the finder refused was indistinguish-
   * able from a camera that was merely slow, which is a diagnosis that costs
   * an hour at the bench. `noLink` counts and is deliberately never logged:
   * on a V1 body three channels are unwired and would otherwise flood the ring.
   */
  viewfinder?: {
    frames: number;
    fpsX10: number;
    drops: Record<string, number>;
  };
  /** Present only on autofocus sensors (capability `autofocus`); undefined
   * on OV3660 modules — absence means "this camera has no focus to report". */
  focus?: CameraFocus;
}

export interface PowerStatus {
  /**
   * Cell voltage, or `null` when the body cannot measure it.
   *
   * `null` is not a placeholder for a number that is coming: on D4-V1 nothing
   * routes a sense divider or a gauge bus to the P4, so the shipped firmware
   * sends `null` for both fields and always will (contract D10). The keys were
   * typed as required `number`, which made every reply from real firmware a
   * lie the compiler endorsed — and `0` is a number a client draws as a flat
   * battery. Check `batteryMeasured` (or `capabilities.powerTelemetry`) before
   * reading either; render '—' rather than inventing a figure.
   */
  batteryV: number | null;
  batteryPct: number | null;
  /**
   * Whether the two figures above are readings. `false` says the body has no
   * gauge, so a client need not infer intent from a null. Optional and
   * additive: firmware that predates the field omits it, and a null with no
   * `batteryMeasured` beside it means the same thing.
   */
  batteryMeasured?: boolean;
  /**
   * Where the panel's idle timeouts have got to (D11): `awake` → `dim` →
   * `asleep`, and nothing else — `handle_power_status()` maps three states and
   * the camera bank is not one of them (`camIdleTimeoutS` shows up as the
   * cameras going offline, not as a display stage).
   *
   * `dim` is tracked and reported on hardware that cannot dim: the Guition
   * carrier drives the backlight from a plain GPIO, so the stage is real and
   * the brightness change is not. A client shows where the timeout stands; it
   * must not conclude the panel is dimmed. Optional — firmware without the
   * stage machine omits it.
   */
  displayStage?: 'awake' | 'dim' | 'asleep';
  /**
   * The rest of what `handle_power_status()` reports beside the stage, all
   * optional and additive: seconds since the last touch or press, whether the
   * panel is lit, and whether the camera bank rail is on (`camIdleTimeoutS`
   * shows up here, not as a display stage). Firmware 0.2.0+.
   */
  idleSeconds?: number;
  displayOn?: boolean;
  cameraBankPowered?: boolean;
  /**
   * `usb` | `battery` on D4-V1, derived from whether a host is talking to the
   * body — the SW6106 feeds the same 5 V rail either way and nothing senses a
   * charger (contract D10). `charging` is therefore never true there.
   */
  state: 'battery' | 'usb' | 'charging';
  charging: boolean;
  /** Charge current in amps when a charger is attached (audit #57). */
  chargingA?: number;
  /** The 5 V rail as the firmware measures it. Optional — a firmware without
   * a rail ADC omits it, and Studio shows '—' rather than inventing 5.00. */
  busV?: number;
  /** Fuse state when the firmware can sense it. */
  fuse?: 'ok' | 'blown';
}

export interface StorageStatus {
  present: boolean;
  totalMB: number;
  freeMB: number;
  // Milestone 1B diagnostics (benchDiagnostics capability). All optional —
  // older firmware omits them; present/totalMB/freeMB stay the stable core.
  mounted?: boolean;
  /** e.g. "FAT32". Null when unknown or not mounted. */
  filesystem?: string | null;
  capacityBytes?: number;
  freeBytes?: number;
  /** Last mount/IO error as a short code or message; null when none. */
  lastError?: string | null;
  /** Mount attempts since boot, successful or not. */
  mountAttempts?: number;
  /** Result of the most recent STORAGE_SELF_TEST this boot. */
  writeTestStatus?: 'none' | 'pass' | 'fail';
}

export interface RuntimeStats {
  uptimeS: number;
  resetReason: string;
  freeHeapKB: number;
  freePsramKB: number;
  /** Die temperatures from the real on-chip sensors. Null = no reading
   * available (node offline, sensor unsupported) — never a fabricated
   * number. Milestone 1B firmware reports p4 and cam1; cam2-4 arrive with
   * their links. */
  tempC: { p4: number | null; cams: [number | null, number | null, number | null, number | null] };
  protocol: {
    droppedPackets: number;
    crcFailures: number;
    cameraTimeouts: number;
    sdErrors: number;
    /**
     * Events this device could not deliver: no room in the queue, or the host
     * did not take the frame inside its 250 ms event write deadline. Both mean
     * nobody was draining the link. Nonzero is not a fault — it is the price
     * of the UI and the request path not stalling behind a log line.
     *
     * Optional and additive; firmware older than 0.4.10 omits it.
     */
    droppedLogEvents?: number;
    /**
     * RESPONSES that never reached the wire — the TX lock was held past its
     * 2 s bound, or the host did not take the whole frame inside the 1.5 s
     * response write deadline. Responses only: a lost event is counted once,
     * in `droppedLogEvents`, so the two never overlap. Nonzero here means a
     * host saw a command time out.
     *
     * Optional and additive; firmware 0.4.10+.
     */
    droppedTxFrames?: number;
  };
  /**
   * The display loop's own liveness. Optional and additive; firmware 0.4.18+.
   *
   * There is no watchdog on the UI task, so before this a wedged display was
   * invisible to a host: the KDP task answers on its own priority and every
   * other field looked healthy. `lastPassAgeMs` growing without bound is a
   * stopped loop (healthy is 20-90 ms, the loop's own delay); `passes === 0`
   * separates "never started" from "stopped".
   *
   * `stalled` is NOT derived from the age. A loop that turns over without
   * presenting has a healthy age and a frozen panel, and telling those two
   * apart is why both fields exist.
   */
  ui?: {
    passes: number;
    lastPassAgeMs: number;
    stalled: boolean;
  };
}

export type LogSource = 'P4' | 'C1' | 'C2' | 'C3' | 'C4' | 'PWR' | 'SD' | 'PROTO';

export interface LogEntry {
  t: number; // epoch ms
  src: LogSource;
  msg: string;
  /**
   * Monotonic microseconds since the device booted (`esp_timer_get_time()`).
   *
   * Additive and optional; older firmware omits it. `t` keeps its meaning
   * unchanged — epoch milliseconds from the device's wall clock, which is
   * 1970-era until a host sets it and can jump when one does.
   *
   * Use `t` to say WHEN. Use `us` to say in WHAT ORDER, and how far apart:
   * during camera bring-up a UART command going out, a node answering and a
   * worker being released can all fall inside one millisecond, and at
   * millisecond resolution the log claims they were simultaneous.
   *
   * No epoch is shared with anything — not with `t`, not with another device,
   * not across a reboot. Only differences within one device's run mean
   * anything.
   */
  us?: number;
}
