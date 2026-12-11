// Session orchestrator: owns the transport + protocol client + device
// facade, runs the connect/handshake sequence, keeps stores fed, and
// survives device reboots during firmware updates. React components never
// touch a transport directly — they call into this module.
//
// The code lives in session/*.ts; this file is the one import path.

export { onCalibrationEvent, onCaptureEvent, onPhaseEvent, onSelfTestEvent, isSameCamera } from './session/bus';
export type { PhaseEvent } from './session/bus';
export { cancelExpectedReboot, expectDeviceReboot, getDevice, isSessionStale, isSimulated } from './session/state';
export {
  connectSerial,
  reconnectIfPortStaysOpen,
  connectSerialPort,
  connectTransport,
  disconnect,
  factoryResetAndReconnect,
  rebootAndReconnect,
  recheckSession,
  waitForPhase,
} from './session/connect';
export {
  drainStaleSession,
  refreshAll,
  refreshCalibration,
  refreshConfig,
  refreshDeviceInfo,
  refreshModes,
  refreshRecipes,
  refreshSounds,
} from './session/populate';
export { applyConfigChecked, resetConfigToDefaults } from './session/configWrites';
