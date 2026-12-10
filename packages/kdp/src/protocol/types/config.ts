// KDP wire types: modes and the config envelope. Import through ../types.

import type { CamId } from './core';
import type { FocusMode } from './capabilities';

export type ShootMode = 'wiggle' | 'quad';

/** One entry of GET_MODES. */
export interface ModeOption {
  id: ShootMode;
  /** Display name as the camera spells it ("Wiggle", "Quad"). */
  name: string;
  /**
   * Whether the shutter would accept this mode NOW. Derived, not a constant:
   * the P4 answers from the same predicate `capture_fire()` uses (a mounted
   * card, then a camera node that answered), so `true` means a capture
   * requested this instant would be taken.
   */
  available: boolean;
  /**
   * Why not, in the camera's own words, or `null` when available. The field is
   * always present so a host never has to distinguish absent from null.
   */
  unavailableReason: string | null;
}

/**
 * GET_MODES (0x20). The modes this device will accept in SET_MODE, with
 * whether each one can be shot right now, so a host does not have to assume
 * the whole `ShootMode` union is available.
 *
 * This type described `{ modes: ShootMode[] }` — a bare string array — until
 * 2026-09-01. The P4 has answered objects with an `active` selection since
 * the capture pipeline landed, and nothing caught the divergence: the mock
 * matched the stale type, and the only reader was a conformance case that had
 * never been run against hardware (the suite was browser-only until #155).
 * The richer shape wins because the availability it carries is the point —
 * D21 records the reconciliation.
 */
export interface GetModesResponse {
  /**
   * The stored selection, which survives a reboot. It may name a mode that is
   * currently unavailable — that pair is coherent and is what the camera will
   * shoot once the reason clears.
   */
  active: ShootMode;
  modes: ModeOption[];
}

/**
 * CAMERA_ARM (0x31). `armWindowMs` is how long the sensors stay primed before
 * they fall back to `ready`. The host needs the number: there is no
 * CAMERA_DISARM, so the window and the capture are the only two exits.
 */
export interface CameraArmResponse {
  ok: boolean;
  armWindowMs: number;
}
export type Resolution = '1600x1200' | '2048x1536';

/** Playback loop. Bounce never jumps CAM4 → CAM1; continuous does, on purpose. */
export type WiggleLoop = 'bounce' | 'continuous' | 'sweep';
export type WiggleDirection = 'ltr' | 'rtl';

export interface WiggleConfig {
  resolution: Resolution;
  flash: boolean;
  fps: number; // 5..15 playback
  loop: WiggleLoop;
  direction: WiggleDirection;
  recipeId: string;
  previewCam: CamId;
  jpegQuality: number; // 60..95
  denoise: number; // 0..2
  sharpness: number; // 0..2
  saveOriginals: boolean;
  /** Flash pulse start relative to the trigger, ms. Optional — firmware
   * without configurable flash timing omits it (default 0). */
  flashDelayMs?: number;
  /** Flash pulse duration, ms (default 1.0). Whether a given delay/duration
   * covers every camera's exposure is what the flash-timing bench measures. */
  flashDurationMs?: number;
  /** Focus mode for the group (only meaningful with the `autofocus` capability). */
  focusMode?: FocusMode;
}

export type GainStrategy = 'auto' | 'low' | 'high';
export type SlotColorMode = 'recipe' | 'mono';
export type SlotFlash = 'fire' | 'skip';

export interface QuadSlotConfig {
  recipeId: string;
  exposureBias: number; // EV, -2..+2
  gain: GainStrategy;
  flash: SlotFlash;
  colorMode: SlotColorMode;
  note: string;
}

export interface QuadConfig {
  flash: boolean;
  slots: Record<CamId, QuadSlotConfig>;
}

// General capture + body behavior (spec: Shoot settings / sounds / display).

export const BUILTIN_SHUTTER_SOUNDS = ['click', 'cheap-digi', 'tiny-beep', 'mechanical', 'silent'] as const;
export type BuiltinShutterSound = (typeof BUILTIN_SHUTTER_SOUNDS)[number];

export interface ShootConfig {
  flashMode: 'auto' | 'on' | 'off';
  viewfinder: CamId;
  previewQuality: 'low' | 'normal' | 'high';
  /** A builtin id (BUILTIN_SHUTTER_SOUNDS) or the id of an uploaded SoundInfo. */
  shutterSound: string;
  volume: number; // 0..10 master
  displayAfterShotS: number; // 0 off, 1..3 seconds, -1 hold
  /**
   * The finder view on the body's own screen: one lens, all four, or the
   * live wiggle. Firmware-only (0.4.73): the body reads and writes it,
   * Studio shows no control for it and must carry it through a config
   * round trip untouched. Optional and additive, no protocol version bump.
   */
  finder?: 'one' | 'four' | 'live';
  /**
   * A light fitted to the body that covers or crowds the shutter key: `true`
   * puts a SHOOT button on the body's finder. The key keeps working either
   * way. Firmware-only (firmware-contract D27), default `false`;
   * Studio shows no control and carries it through a round trip untouched.
   */
  attachedLight?: boolean;
}

export interface BodyConfig {
  /**
   * User-set camera name, 0..24 characters, shown on the body's About screen.
   * `config.device` is the serial and stays the identifier; this is the name a
   * person gives the unit.
   *
   * Optional because it is not on the wire before firmware 0.4.9: a
   * `GET_CONFIG` from an older body returns a `body` block without it, and
   * typing it as required would make every such reply a lie. Absent and `''`
   * mean the same thing — no name — and the default is `''`.
   */
  name?: string;
  brightness: number; // 1..10
  autoDimS: number;
  sleepS: number;
  /** Camera bank power-down after inactivity, seconds. 0 = never. */
  camIdleTimeoutS: number;
  sounds: { startup: boolean; ui: boolean; save: boolean; warning: boolean };
  buttons: {
    fn: 'flash' | 'mode' | 'next-look' | 'gallery' | 'favorite';
    slide: 'power-lock' | 'mode' | 'flash';
  };
}

export interface KinoConfig {
  mode: ShootMode;
  wiggle: WiggleConfig;
  quad: QuadConfig;
  shoot: ShootConfig;
  body: BodyConfig;
  /** Roll credentials live on the camera, never in Studio persistence. */
  roll?: {
    credentials?: {
      deviceId: string;
      /** Write-only on SET_CONFIG; omitted from GET_CONFIG and backups. */
      deviceToken?: string;
      hasDeviceToken?: boolean;
      serverUrl: string;
    };
  };
  /**
   * Development override for the Roll API base (contract README D3):
   * `https://host[:port]` (or `http://`, which only an explicitly flagged
   * build will use), no path, no credentials, at most 96 characters. When set
   * and valid it replaces the compiled production default for every API
   * request. Optional: a body without one answers `GET_CONFIG` without the
   * block, and absence means the default.
   */
  network?: {
    apiBase?: string;
  };
}

export const CONFIG_SCHEMA_VERSION = 1;

/**
 * Configuration always travels inside a versioned envelope, so the day a
 * firmware field is renamed there is somewhere to hang the migration.
 *
 * **What is enforced today is equality, not migration.** Both ends compare
 * `schemaVersion` against `CONFIG_SCHEMA_VERSION` and NACK `SCHEMA_MISMATCH`
 * on any difference; no version-to-version conversion exists in firmware, in
 * the mock, or in Studio. The envelope earns its keep by refusing a mismatch
 * loudly instead of half-applying a config, which is the failure it was added
 * to prevent — but a reader should not expect an older envelope to be
 * upgraded. When a rename does land, the migration goes in beside this type
 * and this paragraph changes with it.
 *
 * `configRevision` increments on every accepted write.
 */
export interface ConfigEnvelope {
  schemaVersion: number;
  device: string;
  configRevision: number;
  config: KinoConfig;
}
