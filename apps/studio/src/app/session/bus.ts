// Device events, fanned out to whichever pages are listening.

import { Evt } from '@kino/kdp';
import type {
  CalibrationEvent,
  CaptureEvent,
  KinoProtocolClient,
  LogEntry,
  PhaseResult,
  SelfTestEvent,
  SessionChange,
} from '@kino/kdp';
import { clearSoundCache } from '../../device/sounds';
import { clearThumbCache } from '../../device/media';
import { resetDrafts } from '../../state/draftStore';
import { resetDeviceBusy } from '../../state/deviceBusy';
import { appendLog } from '../../state/logStore';
import { session } from './state';

type BusEvent = 'calibration' | 'selftest' | 'capture' | 'phase';

const busHandlers: Record<BusEvent, Set<(payload: never) => void>> = {
  calibration: new Set(),
  selftest: new Set(),
  capture: new Set(),
  phase: new Set(),
};

export function onCalibrationEvent(cb: (e: CalibrationEvent) => void): () => void {
  busHandlers.calibration.add(cb as (payload: never) => void);
  return () => busHandlers.calibration.delete(cb as (payload: never) => void);
}

export function onSelfTestEvent(cb: (e: SelfTestEvent) => void): () => void {
  busHandlers.selftest.add(cb as (payload: never) => void);
  return () => busHandlers.selftest.delete(cb as (payload: never) => void);
}

export function onCaptureEvent(cb: (e: CaptureEvent) => void): () => void {
  busHandlers.capture.add(cb as (payload: never) => void);
  return () => busHandlers.capture.delete(cb as (payload: never) => void);
}

export type PhaseEvent = { step: 'rephase'; cam: string } | ({ step: 'result' } & PhaseResult);

export function onPhaseEvent(cb: (e: PhaseEvent) => void): () => void {
  busHandlers.phase.add(cb as (payload: never) => void);
  return () => busHandlers.phase.delete(cb as (payload: never) => void);
}

/**
 * Two different boot IDs are only a restart if the same unit produced them.
 * Unplug camera A and plug in camera B and the IDs differ for the ordinary
 * reason — telling the user their camera "restarted" would be a lie, and the
 * state that belonged to A is dropped by the serial check in `populateAll`
 * regardless. Firmware that predates device IDs (04 §17) reports none, and is
 * given the benefit of the doubt.
 */
export function isSameCamera(previousDeviceId: string | null, change: SessionChange): boolean {
  if (previousDeviceId === null || change.deviceId === undefined) return true;
  return change.deviceId === previousDeviceId;
}

export function wireEvents(c: KinoProtocolClient) {
  // 04 §17: a new boot ID means the camera restarted under us. Anything this
  // session cached about it — drafts edited against the old run, a bench
  // claim, cached sounds — belongs to a device that no longer exists. The
  // client has already failed every in-flight job by the time this fires.
  c.onSessionChanged((change) => {
    // A different unit answering is not a restart — see `isSameCamera`.
    if (!isSameCamera(session.lastDeviceId, change)) return;
    appendLog({
      t: Date.now(),
      src: 'P4',
      msg: `camera restarted (session ${change.previous} → ${change.current}) — cached state dropped`,
    });
    clearSoundCache();
    clearThumbCache();
    resetDrafts();
    resetDeviceBusy();
    // Dropping the caches is only half of it. The device store still holds
    // config, capabilities, the firmware label, looks and calibration read
    // from a boot that no longer exists — and on an in-place restart there is
    // no reconnect to re-read them. Mark the state stale and let the poller
    // drain it: that is the one place a full re-read can take the exclusive
    // claim without racing the connect sequence that also calls populateAll.
    session.staleAfterRestart = true;
  });
  c.onEvent<LogEntry>(Evt.LOG, (entry) => appendLog(entry));
  c.onEvent<CalibrationEvent>(Evt.CALIBRATION, (e) => {
    for (const cb of busHandlers.calibration) (cb as (p: CalibrationEvent) => void)(e);
  });
  c.onEvent<SelfTestEvent>(Evt.SELF_TEST, (e) => {
    for (const cb of busHandlers.selftest) (cb as (p: SelfTestEvent) => void)(e);
  });
  c.onEvent<CaptureEvent>(Evt.CAPTURE, (e) => {
    for (const cb of busHandlers.capture) (cb as (p: CaptureEvent) => void)(e);
  });
  c.onEvent<PhaseEvent>(Evt.PHASE, (e) => {
    for (const cb of busHandlers.phase) (cb as (p: PhaseEvent) => void)(e);
  });
}
