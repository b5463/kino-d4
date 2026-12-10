// What a fresh mock device starts from: config, calibration, the demo clip.

import type { CamId, KinoConfig, Pivot, SoundInfo } from '@kino/kdp';
import { NEUTRAL_CAL } from '@kino/kdp';
import { encodeWav, SOUND_SAMPLE_RATE } from '../deviceAudio';

export function defaultConfig(): KinoConfig {
  return {
    mode: 'wiggle',
    wiggle: {
      resolution: '1600x1200',
      flash: true,
      fps: 10,
      /** Firmware 0.4.23 default, matched here so the mock and a fresh camera
       * agree: continuous 1-2-3-4-snap, as the reference reel plays. */
      loop: 'continuous',
      direction: 'ltr',
      recipeId: 'party-neg',
      previewCam: 'cam2',
      jpegQuality: 86,
      denoise: 1,
      sharpness: 1,
      saveOriginals: true,
    },
    quad: {
      flash: true,
      slots: {
        cam1: { recipeId: 'party-neg', exposureBias: 0, gain: 'auto', flash: 'fire', colorMode: 'recipe', note: '' },
        cam2: { recipeId: 'motion', exposureBias: 0.3, gain: 'low', flash: 'skip', colorMode: 'recipe', note: 'blur' },
        cam3: { recipeId: 'raw-digi', exposureBias: 0, gain: 'auto', flash: 'fire', colorMode: 'recipe', note: 'raw' },
        cam4: { recipeId: 'mono', exposureBias: -0.3, gain: 'high', flash: 'fire', colorMode: 'mono', note: 'b/w' },
      },
    },
    shoot: {
      flashMode: 'auto',
      viewfinder: 'cam2',
      previewQuality: 'normal',
      shutterSound: 'cheap-digi',
      volume: 6,
      displayAfterShotS: 2,
      // Firmware 0.4.73: the finder view on the body's screen. Studio shows
      // no control; it rides a config round trip untouched.
      finder: 'one',
      // ATTACHED LIGHT, the SHOOT button on the body's
      // finder. Firmware-only, like finder.
      attachedLight: false,
    },
    body: {
      // Default is the empty string, not a demo name: an unnamed camera is
      // what a body ships as, and the About screen shows the serial until
      // someone types one. SET_CONFIG merges body fields, so it round-trips
      // like every other one.
      name: '',
      brightness: 7,
      autoDimS: 20,
      sleepS: 120,
      camIdleTimeoutS: 180,
      sounds: { startup: true, ui: false, save: true, warning: true },
      buttons: { fn: 'flash', slide: 'mode' },
    },
  };
}

/** A MEDIA_PIVOT pin off the wire: `{x, y}`, both numbers in 0..1. Undefined when it is not one. */
export function parsePivot(raw: unknown): Pivot | undefined {
  if (!raw || typeof raw !== 'object') return undefined;
  const { x, y } = raw as { x?: unknown; y?: unknown };
  const ok = (v: unknown): v is number => typeof v === 'number' && Number.isFinite(v) && v >= 0 && v <= 1;
  return ok(x) && ok(y) ? { x, y } : undefined;
}

export function neutralCalibration() {
  return {
    reference: 'cam2' as CamId,
    cams: {
      cam1: { ...NEUTRAL_CAL },
      cam2: { ...NEUTRAL_CAL },
      cam3: { ...NEUTRAL_CAL },
      cam4: { ...NEUTRAL_CAL },
    },
    capturedAt: null as string | null,
    saved: true,
    order: ['cam1', 'cam2', 'cam3', 'cam4'] as [CamId, CamId, CamId, CamId],
    orderVerifiedAt: null as string | null,
    spacingMm: [0, 19, 38, 57] as [number, number, number, number],
    spacingSource: 'nominal' as 'nominal' | 'measured',
    flash: {
      level: 'medium' as 'low' | 'medium' | 'high',
      distance: '1-2' as '0.5-1' | '1-2' | '2-3',
      calibratedAt: null as string | null,
    },
  };
}

/** One demo clip so the simulator shows the custom-sound flow populated. */
export function demoSounds(): Map<string, { info: SoundInfo; data: Uint8Array }> {
  const durationMs = 320;
  const frames = Math.round((SOUND_SAMPLE_RATE * durationMs) / 1000);
  const samples = new Float32Array(frames);
  for (let i = 0; i < frames; i++) {
    const t = i / SOUND_SAMPLE_RATE;
    samples[i] = Math.sin(2 * Math.PI * 1318.5 * t) * Math.exp(-t * 9) * 0.6;
  }
  const data = encodeWav(samples, SOUND_SAMPLE_RATE);
  const info: SoundInfo = { id: 'snd-ding', name: 'ding', sizeBytes: data.length, durationMs };
  return new Map([[info.id, { info, data }]]);
}
