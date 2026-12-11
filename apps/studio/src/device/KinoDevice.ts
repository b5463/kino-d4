import { Cmd } from '@kino/kdp';
import type { KinoProtocolClient } from '@kino/kdp';
import type {
  CamId,
  CamCalibration,
  CameraInfo,
  CameraLinkStats,
  CameraTestResult,
  CapabilitiesResponse,
  CaptureInfo,
  ConfigEnvelope,
  DeviceInfo,
  FlashDistance,
  FlashLevel,
  FwBeginRequest,
  FwBeginResponse,
  FwEndResponse,
  FwQueryResponse,
  FwStatusResponse,
  GetModesResponse,
  HelloResponse,
  KinoConfig,
  LogEntry,
  LinkBenchResult,
  MediaListRequest,
  MediaListResponse,
  MediaPivotRequest,
  MediaPivotResponse,
  Pivot,
  PhaseResult,
  PowerStatus,
  RecipesResponse,
  HwValidationReport,
  RuntimeStats,
  ScreenPlateResponse,
  ScreenShotInfo,
  ShootMode,
  SoundBeginRequest,
  SoundBeginResponse,
  SoundInfo,
  SoundsResponse,
  StorageBenchRequest,
  StorageBenchResult,
  StorageSelfTestResult,
  StorageStatus,
  TargetId,
  UiKey,
  UiKeyResponse,
  UiTapResponse,
} from '@kino/kdp';
import { CONFIG_SCHEMA_VERSION, SCREEN_CHUNK_MAX } from '@kino/kdp';
import type { CameraFocus, FocusMode, TimingResult } from '@kino/kdp';
import { readbackDiff } from '../utils/diffConfig';
import type { ConfigDiff } from '../utils/diffConfig';
import type { Recipe } from '../recipes/recipeTypes';

/** What a config write actually achieved. See `KinoDevice.applyConfig`. */
export interface ConfigApplyResult {
  /** The config as the camera reports it after the save. */
  envelope: ConfigEnvelope;
  /** Requested fields the camera stored differently. Empty on a clean write. */
  refused: ConfigDiff[];
}
import type {
  NetworkListResponse,
  NetworkSetRequest,
  NetworkStatus,
  RollCreateResponse,
  PublishedRollJoinRequest,
  RollView,
  UploadEnqueueResponse,
  UploadQueueReport,
  UploadQueueRetryResponse,
} from '../roll/rollTypes';

/**
 * Typed command facade over the protocol client. Pages talk to this — never
 * to raw frames. Logical targets only (P4, CAM1..CAM4); pin/GPIO mapping is
 * firmware's business.
 */
export class KinoDevice {
  readonly client: KinoProtocolClient;

  constructor(client: KinoProtocolClient) {
    this.client = client;
  }

  /** Nonce proves the reply belongs to this attempt, not a stale buffer. */
  hello(nonce: number, timeoutMs = 500) {
    return this.client.request<HelloResponse>(Cmd.HELLO, { nonce }, timeoutMs);
  }

  getCapabilities() {
    return this.client.request<CapabilitiesResponse>(Cmd.GET_CAPABILITIES);
  }

  getDeviceInfo() {
    return this.client.request<DeviceInfo>(Cmd.GET_DEVICE_INFO);
  }

  getCameraInfo() {
    return this.client.request<{ cameras: CameraInfo[] }>(Cmd.GET_CAMERA_INFO);
  }

  getPowerStatus() {
    return this.client.request<PowerStatus>(Cmd.GET_POWER_STATUS);
  }

  getStorageStatus() {
    return this.client.request<StorageStatus>(Cmd.GET_STORAGE_STATUS);
  }

  getConfig() {
    return this.client.request<ConfigEnvelope>(Cmd.GET_CONFIG);
  }

  /**
   * SET_CONFIG + SAVE_CONFIG, then read the config back and say what the
   * camera did not keep.
   *
   * The read-back is not belt and braces: SET_CONFIG may clamp a value to the
   * firmware's range and still ACK, so an accepted write is not the same as
   * the write that was asked for. Nothing compared the two, and the only
   * symptom was the unsaved marker returning immediately after a successful
   * save with no field named.
   */
  async applyConfig(patch: Partial<KinoConfig>): Promise<ConfigApplyResult> {
    await this.client.request(Cmd.SET_CONFIG, { schemaVersion: CONFIG_SCHEMA_VERSION, config: patch });
    await this.client.request(Cmd.SAVE_CONFIG);
    const envelope = await this.getConfig();
    return { envelope, refused: readbackDiff(patch, envelope.config) };
  }

  /**
   * RESET_CONFIG — every setting back to the firmware's defaults, without the
   * reboot and the credential wipe FACTORY_RESET performs.
   */
  resetConfig() {
    return this.client.request(Cmd.RESET_CONFIG, undefined, 6000);
  }

  setMode(mode: ShootMode) {
    return this.client.request(Cmd.SET_MODE, { mode });
  }

  /**
   * GET_MODES (0x20): which modes SET_MODE will accept and whether each can be
   * shot right now, in the camera's own words. The mode cards render this
   * instead of assuming the whole `ShootMode` union is available.
   */
  getModes() {
    return this.client.request<GetModesResponse>(Cmd.GET_MODES);
  }

  getRecipes() {
    return this.client.request<RecipesResponse<Recipe>>(Cmd.GET_RECIPES);
  }

  /**
   * No `cam`: the wiggle look (every firmware). With `cam`: one QUAD slot, or
   * 'all' for every slot and wiggle — firmware 0.4.8+, older builds ignore the
   * field and set wiggle only (firmware-contract D18).
   */
  setActiveRecipe(id: string, cam?: CamId | 'all') {
    return this.client.request(Cmd.SET_RECIPE, cam ? { id, cam } : { id });
  }

  uploadRecipe(recipe: Recipe) {
    return this.client.request(Cmd.UPLOAD_RECIPE, { recipe });
  }

  deleteRecipe(id: string) {
    return this.client.request(Cmd.DELETE_RECIPE, { id });
  }

  // ---- sounds ----

  getSounds() {
    return this.client.request<SoundsResponse>(Cmd.GET_SOUNDS);
  }

  soundBegin(req: SoundBeginRequest) {
    return this.client.request<SoundBeginResponse>(Cmd.SOUND_BEGIN, req, 8000);
  }

  soundChunk(sessionId: number, offset: number, data: Uint8Array) {
    const payload = new Uint8Array(8 + data.length);
    const view = new DataView(payload.buffer);
    view.setUint32(0, sessionId, true);
    view.setUint32(4, offset, true);
    payload.set(data, 8);
    return this.client.requestBinary<{ ok: boolean; received: number }>(Cmd.SOUND_CHUNK, payload, 8000);
  }

  soundEnd() {
    return this.client.request<{ ok: boolean; sound: SoundInfo }>(Cmd.SOUND_END, undefined, 8000);
  }

  soundRead(id: string, offset: number, length: number) {
    return this.client.requestBytes(Cmd.SOUND_READ, { id, offset, length }, 8000);
  }

  soundDelete(id: string) {
    return this.client.request(Cmd.SOUND_DELETE, { id });
  }

  cameraStatus(cam: CamId) {
    return this.client.request<CameraInfo>(Cmd.CAMERA_STATUS, { cam }, 2000);
  }

  /** Pre-1B firmware answers only {ok, jpegKB, durationMs}; benchDiagnostics
   * builds fill the full CameraTestResult. Read the extras as optional. */
  cameraTest(cam: CamId) {
    return this.client.request<
      { ok: boolean; jpegKB: number; durationMs: number } & Partial<CameraTestResult>
    >(Cmd.CAMERA_TEST, { cam }, 8000);
  }

  /** One viewfinder JPEG frame from the given camera (default viewfinder). */
  previewFrame(cam?: CamId) {
    return this.client.requestBytes(Cmd.CAMERA_PREVIEW, cam ? { cam } : undefined, 4000);
  }

  /**
   * One synchronized test capture reporting all three timing metrics:
   * GPIO distribution, VSYNC phase and effective exposure skew.
   */
  timingTest() {
    return this.client.request<TimingResult>(Cmd.CAMERA_CAPTURE, { action: 'timing-test' }, 8000);
  }

  /**
   * Take a picture: every online camera, one folder on the card.
   *
   * Answers when the frames are stored, not when the capture starts, so the
   * timeout has to cover four concurrent transfers over a 921600-baud link -
   * a UXGA frame is 200-400 KB and that is seconds, not milliseconds. The
   * device also emits EVT_CAPTURE, which is how a host learns about a shot
   * someone took on the camera itself.
   */
  captureNow() {
    return this.client.request<import('@kino/kdp').CameraCaptureResult>(
      Cmd.CAMERA_CAPTURE,
      {},
      15000,
    );
  }

  /** Read current sensor frame phases without changing them. */
  measurePhase() {
    return this.client.request<PhaseResult>(Cmd.CAMERA_PHASE, { action: 'measure' }, 6000);
  }

  /** Restart sensors with compensating delays to align frame timelines. */
  rephaseSensors() {
    return this.client.request<{ started: boolean }>(Cmd.CAMERA_PHASE, { action: 'rephase' }, 8000);
  }

  resetPhase() {
    return this.client.request<PhaseResult>(Cmd.CAMERA_PHASE, { action: 'reset' }, 6000);
  }

  /** Stress all four camera UARTs concurrently at a candidate baud. */
  linkBench(baud: number, bytes = 262_144) {
    return this.client.request<LinkBenchResult>(Cmd.LINK_BENCH, { baud, bytes }, 20000);
  }

  setLinkBaud(baud: number) {
    return this.client.request<{ ok: boolean; baud: number }>(Cmd.SET_LINK_BAUD, { baud }, 6000);
  }

  getCalibration() {
    return this.client.request<import('@kino/kdp').CalibrationData>(Cmd.CAMERA_CALIBRATE, { action: 'get' });
  }

  startCalibration() {
    return this.client.request<{ started: boolean }>(Cmd.CAMERA_CALIBRATE, { action: 'start' });
  }

  applyCalibration(offsets: Record<CamId, CamCalibration>) {
    return this.client.request(Cmd.CAMERA_CALIBRATE, { action: 'apply', offsets });
  }

  resetCalibration() {
    return this.client.request(Cmd.CAMERA_CALIBRATE, { action: 'reset' });
  }

  calibrationBlink(cam: CamId) {
    return this.client.request(Cmd.CAMERA_CALIBRATE, { action: 'order-blink', cam });
  }

  // ---- focus (audit #55, capability `autofocus`) ----

  focusTrigger() {
    return this.client.request<{ cams: Record<string, CameraFocus> }>(Cmd.CAMERA_FOCUS, { action: 'trigger' }, 5_000);
  }

  /**
   * Hold the current focus for the capture group, or release it.
   *
   * Both directions are the same `lock` action with a boolean — the firmware
   * has no separate unlock — so `focusUnlock` below is this call with `false`
   * and exists because "release the lock" is what the caller means and there
   * was no sender for it at all.
   */
  focusLock(locked: boolean) {
    return this.client.request<{ ok: boolean; locked: boolean }>(Cmd.CAMERA_FOCUS, { action: 'lock', locked });
  }

  focusUnlock() {
    return this.focusLock(false);
  }

  focusSet(cam: CamId, position: number) {
    return this.client.request<{ ok: boolean; position: number }>(Cmd.CAMERA_FOCUS, { action: 'set', cam, position });
  }

  focusMode(mode: FocusMode) {
    return this.client.request<{ ok: boolean; mode: FocusMode }>(Cmd.CAMERA_FOCUS, { action: 'mode', mode });
  }

  focusStoreFixed() {
    return this.client.request<{ ok: boolean; stored: CamId[] }>(Cmd.CAMERA_FOCUS, { action: 'store-fixed' });
  }

  saveCameraOrder(order: [CamId, CamId, CamId, CamId]) {
    return this.client.request(Cmd.CAMERA_CALIBRATE, { action: 'order-save', order });
  }

  saveLensSpacing(spacingMm: [number, number, number, number], spacingSource: 'nominal' | 'measured') {
    return this.client.request(Cmd.CAMERA_CALIBRATE, { action: 'spacing-save', spacingMm, spacingSource });
  }

  flashTest(flash: { level: FlashLevel; distance: FlashDistance }) {
    return this.client.request<{ results: { cam: CamId; clippedPct: number }[]; suggested: FlashLevel }>(
      Cmd.CAMERA_CALIBRATE,
      { action: 'flash-test', flash },
      8000,
    );
  }

  saveFlashCalibration(flash: { level: FlashLevel; distance: FlashDistance }) {
    return this.client.request(Cmd.CAMERA_CALIBRATE, { action: 'flash-save', flash });
  }

  getLogs() {
    return this.client.request<{ entries: LogEntry[] }>(Cmd.GET_LOGS);
  }

  clearDeviceLogs() {
    return this.client.request(Cmd.CLEAR_LOGS);
  }

  startSelfTest() {
    return this.client.request<{ started: boolean }>(Cmd.SELF_TEST);
  }

  getRuntimeStats() {
    return this.client.request<RuntimeStats>(Cmd.GET_RUNTIME_STATS);
  }

  // ---- bench diagnostics (Milestone 1B, capability `benchDiagnostics`) ----

  /** Non-destructive SD write/read-back/verify; reports the failing phase. */
  storageSelfTest() {
    return this.client.request<StorageSelfTestResult>(Cmd.STORAGE_SELF_TEST, undefined, 10000);
  }

  /**
   * Sustained SD throughput. The timeout is generous because the request is
   * sized in megabytes and passes: a slow card writing 3×16 MB legitimately
   * outlives every other command's deadline.
   */
  storageBench(req: StorageBenchRequest) {
    return this.client.request<StorageBenchResult>(Cmd.STORAGE_BENCH, req, 120000);
  }

  cameraLinkStats(cam: CamId) {
    return this.client.request<CameraLinkStats>(Cmd.CAMERA_LINK_STATS, { cam });
  }

  resetCameraLinkStats(cam: CamId) {
    return this.client.request<{ ok: boolean }>(Cmd.CAMERA_LINK_STATS_RESET, { cam });
  }

  /** Runtime hardware-validation registry: what this unit has bench-proven. */
  getHwValidation() {
    return this.client.request<HwValidationReport>(Cmd.GET_HW_VALIDATION);
  }

  // ---- the body's own screen (#246), gated by `screenControl` ----

  /** Render the screen once on the body and describe the render. BUSY while a
   * move or the boot sequence owns the panel. */
  getScreen() {
    return this.client.request<ScreenShotInfo>(Cmd.GET_SCREEN, {}, 3000);
  }

  /** One page of render `shot`. INVALID_STATE once the body drew again. */
  getScreenPage(shot: number, offset: number, length: number = SCREEN_CHUNK_MAX) {
    return this.client.requestBytes(Cmd.GET_SCREEN, { shot, offset, length }, 3000);
  }

  screenPlate(on: boolean) {
    return this.client.request<ScreenPlateResponse>(Cmd.SCREEN_PLATE, { on });
  }

  /** A tap in logical 800x480 coordinates, through the path a finger takes. */
  uiTap(x: number, y: number, holdMs?: number) {
    return this.client.request<UiTapResponse>(Cmd.UI_TAP, holdMs === undefined ? { x, y } : { x, y, holdMs });
  }

  uiKey(key: UiKey, longPress?: boolean) {
    return this.client.request<UiKeyResponse>(Cmd.UI_KEY, longPress === undefined ? { key } : { key, longPress });
  }

  /** 10 s: the body waits up to 2 s for its capture lock, and one that has just
   * started answered after the default 3 s (KD4-D121BC, 2026-12-11). */
  enterMaintenance() {
    return this.client.request(Cmd.ENTER_MAINTENANCE, undefined, 10000);
  }

  exitMaintenance() {
    return this.client.request(Cmd.EXIT_MAINTENANCE);
  }

  reboot() {
    return this.client.request(Cmd.REBOOT);
  }

  factoryReset() {
    return this.client.request(Cmd.FACTORY_RESET, undefined, 6000);
  }

  fwQuery() {
    return this.client.request<FwQueryResponse>(Cmd.FW_QUERY);
  }

  /** 20 s: a body 15 s into its start began CAM1's session and answered after
   * the 8 s this used to wait (KD4-D121BC, 2026-12-11). */
  fwBegin(req: FwBeginRequest) {
    return this.client.request<FwBeginResponse>(Cmd.FW_BEGIN, req, 20000);
  }

  fwChunk(sessionId: number, offset: number, data: Uint8Array) {
    const payload = new Uint8Array(8 + data.length);
    const view = new DataView(payload.buffer);
    view.setUint32(0, sessionId, true);
    view.setUint32(4, offset, true);
    payload.set(data, 8);
    return this.client.requestBinary<{ ok: boolean; received: number }>(Cmd.FW_CHUNK, payload, 8000);
  }

  fwEnd() {
    return this.client.request<FwEndResponse>(Cmd.FW_END, undefined, 15000);
  }

  fwAbort() {
    return this.client.request(Cmd.FW_ABORT);
  }

  fwStatus(target: TargetId) {
    return this.client.request<FwStatusResponse>(Cmd.FW_STATUS, { target });
  }

  // ---- media ----

  /**
   * One page of the card index. 20 s: firmware before 0.4.83 spent about
   * 430 ms a row on a full card, and a page that is slow is not a camera that
   * has gone.
   */
  mediaList(req: MediaListRequest = {}) {
    return this.client.request<MediaListResponse>(Cmd.MEDIA_LIST, req, 20000);
  }

  mediaInfo(id: string) {
    return this.client.request<CaptureInfo>(Cmd.MEDIA_INFO, { id }, 10000);
  }

  /**
   * One page of a stored thumbnail. Omitting `offset`/`length` asks for the
   * first page, which is what a caller whose thumbnails fit in 8192 bytes
   * wants; anything larger has to be paged, or the reply arrives truncated.
   */
  mediaThumb(id: string, offset?: number, length?: number) {
    return this.client.requestBytes(
      Cmd.MEDIA_THUMB,
      offset === undefined && length === undefined ? { id } : { id, offset: offset ?? 0, length },
      8000,
    );
  }

  mediaRead(id: string, file: string, offset: number, length: number) {
    return this.client.requestBytes(Cmd.MEDIA_READ, { id, file, offset, length }, 8000);
  }

  mediaDelete(id: string) {
    return this.client.request(Cmd.MEDIA_DELETE, { id });
  }

  mediaFavorite(id: string, favorite: boolean) {
    return this.client.request(Cmd.MEDIA_FAVORITE, { id, favorite });
  }

  /** Pin a wigglegram on a point (fractions of the aiming lens's frame); null removes the pin. Firmware 0.4.73. */
  mediaPivot(id: string, pivot: Pivot | null) {
    return this.client.request<MediaPivotResponse>(Cmd.MEDIA_PIVOT, { id, pivot } satisfies MediaPivotRequest);
  }

  // ---- network / roll / upload queue (04 §7) ----

  networkList() {
    return this.client.request<NetworkListResponse>(Cmd.NETWORK_LIST);
  }

  /**
   * The one command that carries a Wi-Fi passphrase, and the only place it is
   * allowed to exist outside the field it was typed into (05 §13). Omitting
   * `password` for a known SSID keeps the stored one.
   */
  networkSet(req: NetworkSetRequest) {
    return this.client.request<{ ok: boolean } & NetworkListResponse>(Cmd.NETWORK_SET, req, 8000);
  }

  networkDelete(ssid: string) {
    return this.client.request<{ ok: boolean } & NetworkListResponse>(Cmd.NETWORK_DELETE, { ssid });
  }

  networkStatus() {
    return this.client.request<NetworkStatus>(Cmd.NETWORK_STATUS);
  }

  rollStatus() {
    return this.client.request<RollView>(Cmd.ROLL_STATUS);
  }

  rollCreate(name: string) {
    return this.client.request<RollCreateResponse>(Cmd.ROLL_CREATE, { name }, 8000);
  }

  rollJoin(join: string | PublishedRollJoinRequest) {
    return this.client.request<RollView>(Cmd.ROLL_JOIN, typeof join === 'string' ? { slug: join } : join, 8000);
  }

  rollLeave() {
    return this.client.request<{ ok: boolean } & RollView>(Cmd.ROLL_LEAVE, undefined, 8000);
  }

  uploadQueueStatus() {
    return this.client.request<UploadQueueReport>(Cmd.UPLOAD_QUEUE_STATUS);
  }

  uploadQueueRetry() {
    return this.client.request<UploadQueueRetryResponse>(Cmd.UPLOAD_QUEUE_RETRY);
  }

  /**
   * Push one capture already on the card into the active Roll's upload queue
   * (02 §16). The camera decides when it actually goes out — this only says
   * that it should.
   */
  uploadEnqueue(captureId: string) {
    return this.client.request<UploadEnqueueResponse>(Cmd.UPLOAD_ENQUEUE, { captureId }, 8000);
  }
}
