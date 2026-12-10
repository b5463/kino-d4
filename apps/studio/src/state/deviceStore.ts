import { create } from 'zustand';
import { useShallow } from 'zustand/react/shallow';
import type {
  CalibrationData,
  Capabilities,
  DeviceLimits,
  CameraInfo,
  DeviceInfo,
  GetModesResponse,
  KinoConfig,
  PowerStatus,
  RuntimeStats,
  SoundInfo,
  StorageStatus,
} from '@kino/kdp';
import { compareVersions } from '../firmware/manifest';
import type { Recipe } from '../recipes/recipeTypes';
import type { NetworkStatus, RollView } from '../roll/rollTypes';

/**
 * How current the polled values are.
 *
 * The poller used to swallow every error, so a camera that started NACKing
 * left the last good power, storage and camera state on screen indefinitely
 * with nothing to say they were minutes old — the operator reads a number and
 * believes it is now. This is the marker that says otherwise, and it also
 * carries the case where the poll deliberately stands down because a bench
 * holds the link.
 */
export interface PollHealth {
  /** When the poller last completed a read. Null before the first one. */
  lastOkAt: number | null;
  /** Consecutive failed polls. Zero means the last one worked. */
  failures: number;
  /** Why the most recent poll failed; null when it did not. */
  lastError: string | null;
  /**
   * Reads in a row that timed out with no answer at all. A NACK is an answer
   * and resets it. Above zero the strip says NOT ANSWERING; the third one is
   * the disconnect (`SILENT_POLLS_LIMIT`).
   */
  unanswered: number;
  /** Label of the operation holding the exclusive claim, when standing down. */
  pausedBy: string | null;
}

/** The poll interval, in ms. Exported so "how stale" has one definition. */
export const POLL_PERIOD_MS = 4000;

/**
 * Age of the polled values in ms, or null when nothing is stale.
 *
 * One missed poll is a busy device, not a fault (a NACK, an injected timeout),
 * so nothing is called stale until two periods have gone by without a read.
 */
export function pollAgeMs(poll: PollHealth, now: number): number | null {
  if (poll.failures === 0 && poll.pausedBy === null) return null;
  if (poll.lastOkAt === null) return null;
  const age = now - poll.lastOkAt;
  return age > POLL_PERIOD_MS * 2 ? age : null;
}

// Everything in this store is device-reported truth, refreshed by the
// session poller or by explicit commands. Unsaved form drafts live in page
// state, never here.
export interface DeviceState {
  info: DeviceInfo | null;
  cameras: CameraInfo[];
  power: PowerStatus | null;
  storage: StorageStatus | null;
  /**
   * NETWORK_STATUS / ROLL_STATUS, polled on the slow tick beside power and
   * storage. Null means unanswered — not offline, and not "no Roll". A
   * connected camera with no Roll reports `{ active: false, roll: null }`;
   * only a NACK or a timeout leaves these null, and every reader has to
   * keep the two apart.
   */
  network: NetworkStatus | null;
  roll: RollView | null;
  /**
   * GET_MODES: what SET_MODE accepts and whether each mode can be shot now.
   * Null when the firmware NACKed or never answered — the Shoot page then
   * falls back to the two modes every body has, none marked unavailable.
   */
  modes: GetModesResponse | null;
  config: KinoConfig | null;
  factoryRecipes: Recipe[];
  customRecipes: Recipe[];
  sounds: SoundInfo[];
  soundLimits: { maxCustom: number; maxSoundKB: number } | null;
  calibration: CalibrationData | null;
  stats: RuntimeStats | null;
  capabilities: Capabilities | null;
  /**
   * How `capabilities` came to be what it is. `loaded` = the device answered
   * GET_CAPABILITIES; `legacy` = the firmware NACKed the command (predates
   * negotiation, deliberate fallback to everything-on); `unknown` = the query
   * timed out even after retry — grant nothing rather than everything.
   */
  capabilitiesState: 'loaded' | 'legacy' | 'unknown' | null;
  limits: DeviceLimits | null;
  firmwareLabel: string | null;
  configRevision: number;
}

const freshPoll: PollHealth = { lastOkAt: null, failures: 0, lastError: null, unanswered: 0, pausedBy: null };

/**
 * Freshness of everything in `useDeviceStore` that the poller owns. Its own
 * store: it changes on every 4 s tick, and inside the device store that
 * re-rendered every page reading the whole store, open dialogs included.
 */
export const usePollStore = create<{ poll: PollHealth }>(() => ({ poll: { ...freshPoll } }));

const initial: DeviceState = {
  info: null,
  cameras: [],
  power: null,
  storage: null,
  network: null,
  roll: null,
  modes: null,
  config: null,
  factoryRecipes: [],
  customRecipes: [],
  sounds: [],
  soundLimits: null,
  calibration: null,
  stats: null,
  capabilities: null,
  capabilitiesState: null,
  limits: null,
  firmwareLabel: null,
  configRevision: 0,
};

export const useDeviceStore = create<DeviceState>(() => initial);

/**
 * The named fields of the device store, as one object. The component
 * re-renders when one of them changes and not when another field does:
 * `useDeviceStore()` with no selector re-rendered a page on every write to
 * the store, the poller's power, storage and stats included. The gates below
 * (`supports`, `allRecipes`, ...) take the result when it carries their fields.
 */
export function useDeviceFields<K extends keyof DeviceState>(...keys: K[]): Pick<DeviceState, K> {
  return useDeviceStore(
    useShallow((s) => {
      const out = {} as Pick<DeviceState, K>;
      for (const k of keys) out[k] = s[k];
      return out;
    }),
  );
}

/** What the capability gates read. */
export type CapabilityFields = Pick<DeviceState, 'capabilities' | 'capabilitiesState'>;
/** What the recipe lookups read. */
export type RecipeFields = Pick<DeviceState, 'factoryRecipes' | 'customRecipes'>;

export function setDeviceState(patch: Partial<DeviceState>) {
  useDeviceStore.setState(patch);
}

/** Plain JSON data, compared by value. */
function sameData(a: unknown, b: unknown): boolean {
  if (a === b) return true;
  if (typeof a !== 'object' || typeof b !== 'object' || a === null || b === null) return false;
  if (Array.isArray(a) !== Array.isArray(b)) return false;
  const ka = Object.keys(a);
  const kb = Object.keys(b);
  if (ka.length !== kb.length) return false;
  return ka.every((k) => sameData((a as Record<string, unknown>)[k], (b as Record<string, unknown>)[k]));
}

/**
 * A poller write. A value that reads the same as the one held keeps the held
 * object, and a tick where nothing moved writes nothing: every poll answer is
 * a fresh object, and storing it re-rendered every page on the store.
 */
export function setPolledState(patch: Partial<DeviceState>) {
  const held = useDeviceStore.getState() as unknown as Record<string, unknown>;
  const changed: Record<string, unknown> = {};
  for (const [k, v] of Object.entries(patch)) {
    if (!sameData(held[k], v)) changed[k] = v;
  }
  if (Object.keys(changed).length > 0) useDeviceStore.setState(changed as Partial<DeviceState>);
}

export function clearDeviceState() {
  useDeviceStore.setState({ ...initial });
  usePollStore.setState({ poll: { ...freshPoll } });
}

/** A poll finished: the values on screen are current again. */
export function pollSucceeded() {
  usePollStore.setState({
    poll: { lastOkAt: Date.now(), failures: 0, lastError: null, unanswered: 0, pausedBy: null },
  });
}

/**
 * A poll failed. The values stay — they are all there is — but not silently.
 * `timedOut` is a read nobody answered, as opposed to one that was refused.
 */
export function pollFailed(reason: string, timedOut = false) {
  const poll = usePollStore.getState().poll;
  usePollStore.setState({
    poll: {
      ...poll,
      failures: poll.failures + 1,
      lastError: reason,
      unanswered: timedOut ? poll.unanswered + 1 : 0,
      pausedBy: null,
    },
  });
}

/** The poller stood down because `label` holds the exclusive claim. */
export function pollPaused(label: string) {
  const poll = usePollStore.getState().poll;
  if (poll.pausedBy === label) return;
  usePollStore.setState({ poll: { ...poll, pausedBy: label } });
}

export function allRecipes(state: RecipeFields): Recipe[] {
  return [...state.factoryRecipes, ...state.customRecipes];
}

export function recipeName(state: RecipeFields, id: string): string {
  return allRecipes(state).find((r) => r.id === id)?.name ?? id;
}

/**
 * What a KNOWN capability means when the device did not send it.
 *
 * `keyof Capabilities` exists only at compile time, so "known key" has to be
 * written down to be checkable at run time. Every entry here is `false`
 * because a loaded capability set is the device's answer: a flag it left out
 * is a no, which is what this gate's documentation has always claimed and
 * what the code did not do — it returned `true` for a missing key and put
 * live Network and Roll pages in front of a 0.2.0 body that NACKs both.
 *
 * `brightnessControl` is the single true-on-absent entry, and it is a
 * different question rather than an exception: firmware older than 0.4.9
 * never answered it (contract D11/D19), and greying the slider on a body that
 * never said it cannot dim would be inventing a limit. Only an explicit
 * `false` disables that control.
 *
 * `cameraCount` is deliberately absent — it is a count, not a gate, and no
 * caller asks `supports(state, 'cameraCount')`.
 */
const CAPABILITY_DEFAULTS: Partial<Record<keyof Capabilities, boolean>> = {
  wiggle: false,
  quad: false,
  gallery: false,
  flashControl: false,
  vsyncTelemetry: false,
  phaseCalibration: false,
  xiaoProxyUpdate: false,
  linkBench: false,
  customSounds: false,
  recipes: false,
  autofocus: false,
  focusLock: false,
  manualFocus: false,
  benchDiagnostics: false,
  network: false,
  roll: false,
  rollUpload: false,
  configStore: false,
  flashHardware: false,
  mediaIndex: false,
  powerManagement: false,
  powerTelemetry: false,
  radioFitted: false,
  radioRouted: false,
  brightnessControl: true,
};

/**
 * Capability gate, fail-closed (audit #58, #CN-3).
 *
 * - `loaded`: the device advertised its set. A boolean it sent is respected.
 *   A KNOWN key it omitted takes its `CAPABILITY_DEFAULTS` entry — `false`
 *   for all but `brightnessControl`. Absence is an answer, not an unknown.
 * - A key this build has never heard of stays `true`: a newer camera will
 *   report flags by names not in `Capabilities`, and 07§14 says an unknown
 *   field must be inert rather than fatal. It is not a gate, so it does not
 *   close one.
 * - `legacy`: the firmware NACKed GET_CAPABILITIES entirely (predates
 *   negotiation). Everything-on is the deliberate, documented degradation;
 *   individual commands then NACK.
 * - `unknown`/null: the query timed out or nothing is connected. Granting the
 *   full surface to a device that never answered is how a flaky link
 *   impersonates a full-featured camera — gate closed.
 */
export function supports(state: CapabilityFields, name: keyof Capabilities): boolean {
  if (state.capabilitiesState === 'legacy') return true;
  if (!state.capabilities) return false;
  // Read through `unknown`: a device may report a flag under a name
  // `Capabilities` has never declared, and the interface has no index
  // signature to admit one.
  const value = (state.capabilities as unknown as Record<string, unknown>)[name];
  if (typeof value === 'boolean') return value;
  // A non-boolean under a known name (a shape from a newer camera) is treated
  // the same as an absent one: the device did not answer this question.
  return CAPABILITY_DEFAULTS[name] ?? true;
}

/**
 * Roll upload gate (02 §27). `rollUpload` is a declared `Capabilities` flag
 * now, so this is `supports(state, 'rollUpload')` and nothing else — kept as a
 * named function only because the call sites read better for it. It used to
 * reach into the untyped reported object with its own copy of the three-state
 * rule, which is one gate with two implementations waiting to disagree.
 */
export function supportsRollUpload(state: CapabilityFields): boolean {
  return supports(state, 'rollUpload');
}

/** The first firmware whose MEDIA_PIVOT writes a pin into META.JSON. */
export const MEDIA_PIVOT_FIRMWARE = '0.4.73';

/**
 * MEDIA_PIVOT gate. No capability flag covers it, so this is the P4's
 * reported version against the release that added the command. Older
 * firmware NACKs UNSUPPORTED_COMMAND; Studio pins locally on those and
 * sends nothing. Nothing connected is nothing to send to.
 */
export function supportsMediaPivot(state: Pick<DeviceState, 'info'>): boolean {
  const version = state.info?.p4Firmware;
  if (!version) return false;
  return compareVersions(version, MEDIA_PIVOT_FIRMWARE) >= 0;
}
