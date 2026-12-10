// KDP wire types: calibration. Import through ../types.

import type { CamId } from './core';

export interface CamCalibration {
  ev: number; // exposure compensation, EV
  r: number; // red multiplier
  g: number; // green multiplier
  b: number; // blue multiplier
  x: number; // alignment offset, px
  y: number; // alignment offset, px
  rot: number; // rotational correction, degrees
  /** PARTY FIXED focus position for this camera (VCM steps), stored by the
   * device from a locked AF result. Absent without the autofocus capability. */
  focusPosition?: number | null;
}

export type FlashLevel = 'low' | 'medium' | 'high';
export type FlashDistance = '0.5-1' | '1-2' | '2-3';

export interface CalibrationData {
  reference: CamId;
  cams: Record<CamId, CamCalibration>;
  capturedAt: string | null;
  saved: boolean;
  /** Physical left-to-right position → logical camera. */
  order: [CamId, CamId, CamId, CamId];
  orderVerifiedAt: string | null;
  /** Measured optical centers, mm from CAM1. */
  spacingMm: [number, number, number, number];
  spacingSource: 'nominal' | 'measured';
  flash: { level: FlashLevel; distance: FlashDistance; calibratedAt: string | null };
}

export const NEUTRAL_CAL: CamCalibration = {
  ev: 0,
  r: 1,
  g: 1,
  b: 1,
  x: 0,
  y: 0,
  rot: 0,
};

export interface CalibrationEvent {
  step: 'capture' | 'analyze' | 'result' | 'error';
  cam?: CamId;
  message?: string;
  offsets?: Record<CamId, CamCalibration>;
}
