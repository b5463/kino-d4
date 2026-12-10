// The command router: profile and capability gates, then one case per command.

import {
  ALL_TARGETS,
  CAM_IDS,
  CONFIG_SCHEMA_VERSION,
  Cmd,
  PROTOCOL_VERSION,
  decodeJson,
} from '@kino/kdp';
import type {
  CamId,
  CameraArmResponse,
  CapabilitiesResponse,
  ConfigEnvelope,
  DeviceInfo,
  Frame,
  FwQueryResponse,
  FwStatusResponse,
  GetModesResponse,
  HelloResponse,
  KinoConfig,
  LogSource,
  PowerStatus,
  RuntimeStats,
  TargetId,
} from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { renderPreviewFrame } from '../MockMediaStore';
import { FACTORY_RECIPES } from '../factoryRecipes';
import { FIRMWARE_PROFILES } from '../firmwareProfiles';
import { fitLogEntries } from '../logBudget';
import { validateDeviceRecipe } from '../recipes';
import { startAmbient, stopAmbient } from './ambient';
import {
  benchCapture,
  captureResult,
  handleHwValidation,
  handleLinkBench,
  handleLinkStats,
  handleLinkStatsReset,
  handleSoakTest,
  handleStorageBench,
  handleStorageSelfTest,
} from './bench';
import { handleCalibrate } from './calibration';
import { measureTiming, simulateCapture } from './capture';
import { deepMerge } from './deepMerge';
import { defaultConfig, neutralCalibration } from './defaults';
import { handleFwBegin, handleFwChunk, handleFwEnd } from './firmware';
import { handleCameraFocus } from './focus';
import { FRAME_SOURCE_TIMEOUT_MS, within } from './frameSource';
import { BENCH_COMMANDS, NETWORK_ROLL_COMMANDS, OPTIONAL_COMMANDS, SCREEN_COMMANDS } from './gates';
import { cameraInfo, effectiveCapabilities, powerStage } from './info';
import { handleMedia } from './media';
import {
  API_BASE_MAX,
  API_BASE_RE,
  ARM_WINDOW_MS,
  MAINT_HOLD_MS,
  VIEWFINDER_FPS_WINDOW,
  isCamTarget,
} from './model';
import { handleNetwork, handleRoll } from './networkRoll';
import { respond, respondBytes, respondError, respondScreen } from './outbound';
import { handlePhase } from './phase';
import { handleSelfTest } from './selfTest';
import { handleSound } from './sounds';
import { handleSyncBench } from './syncBench';
import { armUploadDrain, uploadQueueReport } from './uploads';

export function dispatchCommand(d: MockKinoDevice, frame: Frame) {
  const cmd = frame.type as Cmd;

  // Firmware profile gate (issue #72): a profile pinned to a real firmware
  // generation answers exactly that firmware's command surface — HELLO is
  // always alive, everything unimplemented NACKs with the firmware version
  // in the message, exactly like the C dispatcher's default arm.
  const profileCommands = FIRMWARE_PROFILES[d.firmwareProfileId].implementedCommands;
  if (profileCommands !== null && frame.type !== Cmd.HELLO && !profileCommands.includes(frame.type)) {
    respondError(d,
      frame,
      'UNSUPPORTED_COMMAND',
      `Command ${Cmd[cmd] ?? '0x' + frame.type.toString(16)} not implemented in firmware ${d.p4Fw}`,
    );
    return;
  }

  const gated =
    (d.scenarios.unsupportedCommands &&
      OPTIONAL_COMMANDS.includes(frame.type)) ||
    (!d.supportsNetworkRoll() &&
      NETWORK_ROLL_COMMANDS.includes(frame.type)) ||
    (!d.supportsBench() && BENCH_COMMANDS.includes(frame.type)) ||
    (!d.supportsBench() && frame.type === Cmd.SYNC_BENCH) ||
    (!d.supportsScreen() && SCREEN_COMMANDS.includes(frame.type));
  if (gated) {
    respondError(d,
      frame,
      'UNSUPPORTED_COMMAND',
      `Command ${Cmd[cmd] ?? '0x' + frame.type.toString(16)} not implemented in firmware ${d.p4Fw}`,
    );
    return;
  }

  // Maintenance's own deadline, checked on the next command as the body
  // checks it on its read loop; every FW_* command pushes it out.
  if (d.maintenance && d.now() >= d.maintenanceUntil) {
    d.maintenance = false;
    startAmbient(d);
    d.log('P4', 'maintenance ended: no command for 600 s');
  }
  if (d.maintenance && frame.type >= Cmd.FW_QUERY && frame.type <= Cmd.FW_STATUS) {
    d.maintenanceUntil = d.now() + MAINT_HOLD_MS;
  }

  switch (cmd) {
    case Cmd.HELLO: {
      // KINO Twin §12: a boot glitch that swallows the first handshake —
      // one-shot, exercising the same reconnect/retry path a real dropped
      // frame would.
      if (d.scenarios.dropFirstHello) {
        d.scenarios.dropFirstHello = false;
        d.scenarioCb?.();
        return;
      }
      const req = decodeJson<{ nonce?: number; hostEpochMs?: number; hostUtcOffsetMin?: number }>(
        frame.payload,
      );
      /* Take the host's clock the same way firmware does, including the
       * same sanity bound. A device with no RTC has no other source, and a
       * host sending seconds where milliseconds were meant would otherwise
       * date every capture to 1970 and persist it. */
      if (
        typeof req.hostEpochMs === 'number' &&
        req.hostEpochMs >= 1577836800000 &&
        req.hostEpochMs <= 4102444800000
      ) {
        d.clockSource = 'host';
      }
      // 04 §4: selected protocol, nonce echo, device ID, boot/session ID.
      //
      // A device that selects a protocol outside the offered range is the
      // one handshake failure a retry cannot fix, and the host has to say so
      // rather than time out. The framing version is untouched — this is
      // firmware from the future, not a corrupt stream.
      respond(d, frame, {
        product: 'KINO',
        protocol: d.scenarios.protocolMismatch ? 99 : PROTOCOL_VERSION,
        nonce: req.nonce,
        deviceId: d.deviceId,
        sessionId: d.sessionId,
        clockSource: d.clockSource,
      } satisfies HelloResponse);
      return;
    }
    case Cmd.NETWORK_LIST:
    case Cmd.NETWORK_SET:
    case Cmd.NETWORK_DELETE:
    case Cmd.NETWORK_STATUS:
      handleNetwork(d, frame, cmd);
      return;
    case Cmd.ROLL_STATUS:
    case Cmd.ROLL_CREATE:
    case Cmd.ROLL_JOIN:
    case Cmd.ROLL_LEAVE:
      handleRoll(d, frame, cmd);
      return;
    case Cmd.UPLOAD_QUEUE_STATUS:
      respond(d, frame, uploadQueueReport(d));
      return;
    case Cmd.UPLOAD_QUEUE_RETRY: {
      const retried = d.uploads.failed;
      d.uploads.pending += retried;
      d.uploads.failed = 0;
      if (retried > 0) {
        d.log('P4', `upload retry — ${retried} item(s) requeued`);
        // A queue that had already drained is asleep; requeued work wakes it.
        if (d.scenarios.uploadBacklog) armUploadDrain(d);
      }
      respond(d, frame, { ok: true, retried, queue: uploadQueueReport(d) });
      return;
    }
    case Cmd.GET_SCREEN:
      respondScreen(d, frame, d.screenUi.getScreen(decodeJson(frame.payload)));
      return;
    case Cmd.SCREEN_PLATE:
      d.lastActivityAt = d.now();
      respondScreen(d, frame, d.screenUi.screenPlate(decodeJson(frame.payload)));
      return;
    case Cmd.UI_TAP:
      d.lastActivityAt = d.now();
      respondScreen(d, frame, d.screenUi.uiTap(decodeJson(frame.payload)));
      return;
    case Cmd.UI_KEY:
      d.lastActivityAt = d.now();
      respondScreen(d, frame, d.screenUi.uiKey(decodeJson(frame.payload)));
      return;
    case Cmd.UPLOAD_ENQUEUE: {
      const { captureId } = decodeJson<{ captureId?: string }>(frame.payload);
      if (typeof captureId !== 'string' || captureId.length === 0) {
        respondError(d, frame, 'INVALID_ARGUMENT', 'captureId is required');
        return;
      }
      // Queueing into no Roll would silently drop the capture. The camera
      // has to be on one before it accepts work for it.
      if (!d.roll) {
        respondError(d, frame, 'INVALID_STATE', 'Not on a roll');
        return;
      }
      if (!d.media.list().some((c) => c.id === captureId)) {
        respondError(d, frame, 'NOT_FOUND', `No capture ${captureId}`);
        return;
      }
      d.uploads.pending++;
      d.log('P4', `queued ${captureId} for roll ${d.roll.slug}`);
      // A queue that had already drained is asleep; new work wakes it.
      if (d.scenarios.uploadBacklog) armUploadDrain(d);
      respond(d, frame, { ok: true, captureId, queue: uploadQueueReport(d) });
      return;
    }
    case Cmd.GET_CAPABILITIES: {
      respond(d, frame, {
        protocol: PROTOCOL_VERSION,
        hardware: 'kino-v1',
        firmware: d.p4Fw,
        capabilities: effectiveCapabilities(d),
        limits: {
          // M1B firmware honestly caps at its one validated baud (issue #72).
          maxUartBaud: FIRMWARE_PROFILES[d.firmwareProfileId].maxUartBaud,
          currentUartBaud: d.uartBaud,
          maxResolution: '2048x1536',
          maxGalleryPageSize: 100,
        },
        configSchemaVersion: 1,
        // No `firmwareMismatch` here any more: the firmware never sends one
        // and nothing in Studio or the Twin read it. The nodeFwMismatch
        // scenario still shows in GET_DEVICE_INFO / FW_QUERY, where CAM4
        // reports 0.0.9 — which is how a host detects it on hardware.
      } satisfies CapabilitiesResponse);
      return;
    }
    case Cmd.GET_DEVICE_INFO:
      respond(d, frame, {
        product: d.identity.product,
        hardware: d.identity.hardwareRevision,
        serial: d.identity.serial,
        protocol: PROTOCOL_VERSION,
        p4Firmware: d.p4Fw,
        // Offline nodes report empty strings, and the sensor string follows
        // each camera's actual profile — matching the M1B firmware's
        // handle_device_info rather than a hardcoded happy path.
        cameraFirmware: CAM_IDS.map((id) => (d.busUnreachable(id) ? '' : d.camFirmware(id))) as DeviceInfo['cameraFirmware'],
        sensors: CAM_IDS.map((id) =>
          d.busUnreachable(id) ? '' : d.cams[id].sensorProfile === 'OV5640_AF' ? 'OV5640' : 'OV3660',
        ) as DeviceInfo['sensors'],
        sdPresent: !d.scenarios.sdMissing,
        sdFreeMB: d.scenarios.sdMissing || d.scenarios.sdFull ? 0 : d.sdFreeMB,
        activeMode: d.config.mode,
        activeRecipe: d.config.wiggle.recipeId,
      } satisfies DeviceInfo);
      return;
    case Cmd.GET_CAMERA_INFO:
      respond(d, frame, { cameras: CAM_IDS.map((id) => cameraInfo(d, id)) });
      return;
    case Cmd.GET_POWER_STATUS: {
      const stage = powerStage(d);
      const measured = effectiveCapabilities(d).powerTelemetry === true;
      if (!measured) {
        /* What `handle_power_status()` sends on D4-V1 (contract D10): no
         * gauge, no divider, so the two figures are null and say so. The
         * state is the only distinction the board supports — a host is
         * talking to it, which is `usb` — and nothing can sense a charger,
         * so `charging` is never true. The Twin's pack model stays inside
         * the Twin (TwinSnapshot.batteryV); the wire carries what the body
         * knows, not what the simulator does. */
        const status: PowerStatus = {
          batteryV: null,
          batteryPct: null,
          batteryMeasured: false,
          state: 'usb',
          charging: false,
          displayStage: stage.stage,
          idleSeconds: stage.idleSeconds,
          displayOn: stage.displayOn,
          cameraBankPowered: stage.cameraBankPowered,
        };
        respond(d, frame, status);
        return;
      }
      /* A body with telemetry (a Twin override, a future carrier): the pack
       * model goes on the wire, with the same scenarios shaping it. */
      let v = d.batteryV;
      if (d.scenarios.lowBattery) v = 3.42;
      // KINO Twin §20 batterySag: a steady 3.55 V baseline that dips a
      // further 0.25 V for a moment right after a capture draws current.
      else if (d.scenarios.batterySag) v = d.now() < d.batterySagUntil ? 3.3 : 3.55;
      const pct = Math.max(0, Math.min(100, Math.round(((v - 3.3) / (4.2 - 3.3)) * 100)));
      const charging = d.scenarios.chargerConnected;
      const status: PowerStatus = {
        batteryV: Math.round(v * 100) / 100,
        batteryPct: pct,
        batteryMeasured: true,
        state: charging ? 'usb' : 'battery',
        charging,
        chargingA: charging ? 0.6 : 0,
        // The 5 V rail as this firmware "measures" it: nominal, dipping
        // with the battery-sag transient, dead when the fuse is blown.
        busV: d.scenarios.fuseBlown ? 0 : d.scenarios.batterySag && d.now() < d.batterySagUntil ? 4.82 : 5.0,
        fuse: d.scenarios.fuseBlown ? 'blown' : 'ok',
        displayStage: stage.stage,
        idleSeconds: stage.idleSeconds,
        displayOn: stage.displayOn,
        cameraBankPowered: stage.cameraBankPowered,
      };
      respond(d, frame, status);
      return;
    }
    case Cmd.GET_STORAGE_STATUS: {
      const present = !d.scenarios.sdMissing;
      const freeMB = d.scenarios.sdMissing || d.scenarios.sdFull ? 0 : d.sdFreeMB;
      respond(d, frame, {
        present,
        totalMB: 30432,
        freeMB,
        // Milestone 1B optional fields ride only on a bench-capable build,
        // like real pre-1B firmware would omit them.
        ...(d.supportsBench()
          ? {
              mounted: present,
              filesystem: present ? 'FAT' : null,
              capacityBytes: 30432 * 1024 * 1024,
              freeBytes: freeMB * 1024 * 1024,
              lastError: present ? null : 'MOUNT_FAILED',
              mountAttempts: d.storageMountAttempts,
              writeTestStatus: d.storageWriteTest,
            }
          : {}),
      });
      return;
    }
    case Cmd.GET_CONFIG:
      respond(d, frame, {
        schemaVersion: CONFIG_SCHEMA_VERSION,
        device: 'kino-v1',
        configRevision: d.configRevision,
        config: d.config,
      } satisfies ConfigEnvelope);
      return;
    case Cmd.SET_CONFIG: {
      const env = decodeJson<{ schemaVersion?: number; config?: Partial<KinoConfig> }>(frame.payload);
      /* Equality, not migration — the envelope enforces nothing else and
       * ConfigEnvelope says so. Comparing against the exported constant
       * means a schema bump moves one number instead of three. */
      if (env.schemaVersion !== undefined && env.schemaVersion !== CONFIG_SCHEMA_VERSION) {
        respondError(d,
          frame,
          'SCHEMA_MISMATCH',
          `Config schema ${env.schemaVersion} not supported by this firmware (expects ${CONFIG_SCHEMA_VERSION})`,
        );
        return;
      }
      const patch = env.config ?? {};
      /* network.apiBase, as pure_api_base_ok() reads it (README D3): a
       * scheme, a host, an optional numeric port, nothing after, printable
       * ASCII, at most 96 characters. Refused rather than stored-and-ignored
       * so a host learns at the write, not at the first upload that goes to
       * the production default instead. */
      const apiBase = patch.network?.apiBase;
      if (apiBase !== undefined) {
        const ok =
          typeof apiBase === 'string' &&
          apiBase.length <= API_BASE_MAX &&
          API_BASE_RE.test(apiBase) &&
          !/[^\x21-\x7e]/.test(apiBase);
        if (!ok) {
          respondError(d,
            frame,
            'INVALID_ARGUMENT',
            `network.apiBase must be http(s)://host[:port] with no path, at most ${API_BASE_MAX} characters`,
          );
          return;
        }
      }
      const credentials = patch.roll?.credentials;
      if (
        credentials?.deviceToken !== undefined &&
        credentials.deviceId !== undefined &&
        credentials.serverUrl !== undefined
      ) {
        d.rollCredentials = {
          deviceId: credentials.deviceId,
          deviceToken: credentials.deviceToken,
          serverUrl: credentials.serverUrl,
        };
        patch.roll = {
          ...patch.roll,
          credentials: {
            deviceId: credentials.deviceId,
            serverUrl: credentials.serverUrl,
            hasDeviceToken: true,
          },
        };
      }
      d.config = deepMerge(d.config, patch);
      d.configRevision++;
      d.log('P4', `config updated from host (revision ${d.configRevision})`);
      respond(d, frame, { ok: true, configRevision: d.configRevision });
      return;
    }
    case Cmd.SAVE_CONFIG:
      d.log('P4', 'config written to NVS');
      respond(d, frame, { ok: true });
      return;
    case Cmd.RESET_CONFIG:
      d.config = defaultConfig();
      d.rollCredentials = null;
      d.log('P4', 'config reset to defaults');
      respond(d, frame, { ok: true });
      return;
    case Cmd.GET_MODES: {
      /* The shape the P4 actually sends (D21), not the bare string array
       * this mock answered while the type was stale. Availability is
       * derived here too, from the card and the camera the scenario has,
       * so a host tested against the reference device meets the same
       * coherence it meets on hardware. */
      const cardIn = !d.scenarios.sdMissing;
      const camUp = CAM_IDS.some((id) => cameraInfo(d, id).online);
      const why = !cardIn ? 'No card' : !camUp ? 'No camera node answered' : null;
      const modes: GetModesResponse = {
        active: d.config.mode as GetModesResponse['active'],
        modes: (['wiggle', 'quad'] as const).map((id) => ({
          id,
          name: id === 'wiggle' ? 'Wiggle' : 'Quad',
          available: why === null,
          unavailableReason: why,
        })),
      };
      respond(d, frame, modes);
      return;
    }
    case Cmd.SET_MODE: {
      const { mode } = decodeJson<{ mode: 'wiggle' | 'quad' }>(frame.payload);
      d.config.mode = mode;
      d.log('P4', `mode set: ${mode.toUpperCase()}`);
      respond(d, frame, { ok: true });
      return;
    }
    case Cmd.GET_RECIPES:
      respond(d, frame, { factory: FACTORY_RECIPES, custom: [...d.customRecipes.values()] });
      return;
    case Cmd.SET_RECIPE: {
      // `cam` is optional and absence is the original behaviour rather than
      // a default: no cam writes wiggle. A look that is not on the device
      // is refused instead of stored — a config naming a look nobody has is
      // how a slot ends up rendering as the wrong picture at import.
      const { id, cam } = decodeJson<{ id: string; cam?: string }>(frame.payload);
      if (cam !== undefined && cam !== 'all' && !(CAM_IDS as readonly string[]).includes(cam)) {
        respondError(d, frame, 'INVALID_ARGUMENT', `cam must be cam1..cam4 or all, got ${String(cam)}`);
        return;
      }
      const known = FACTORY_RECIPES.some((r) => r.id === id) || d.customRecipes.has(id);
      if (!known) {
        respondError(d, frame, 'NOT_FOUND', `No look ${id}`);
        return;
      }
      if (cam === undefined || cam === 'all') d.config.wiggle.recipeId = id;
      if (cam === 'all') for (const c of CAM_IDS) d.config.quad.slots[c].recipeId = id;
      else if (cam !== undefined) d.config.quad.slots[cam as CamId].recipeId = id;
      d.configRevision++;
      d.log('P4', `look ${id} → ${cam ?? 'wiggle'}`);
      respond(d, frame, { ok: true, id, cam });
      return;
    }
    case Cmd.UPLOAD_RECIPE: {
      const { recipe } = decodeJson<{ recipe: unknown }>(frame.payload);
      const check = validateDeviceRecipe(recipe);
      if (!check.ok) {
        respondError(d, frame, 'INVALID_ARGUMENT', check.error);
        return;
      }
      if (FACTORY_RECIPES.some((r) => r.id === check.recipe.id)) {
        respondError(d, frame, 'FACTORY_LOCKED', 'Factory recipe ids cannot be overwritten');
        return;
      }
      d.customRecipes.set(check.recipe.id, { ...check.recipe, factory: false });
      d.log('P4', `recipe stored: ${check.recipe.name}`);
      respond(d, frame, { ok: true });
      return;
    }
    case Cmd.DELETE_RECIPE: {
      const { id } = decodeJson<{ id: string }>(frame.payload);
      if (FACTORY_RECIPES.some((r) => r.id === id)) {
        respondError(d, frame, 'FACTORY_LOCKED', 'Factory recipes cannot be deleted');
        return;
      }
      // kdp_recipes.c: a look that is not on the card is NOT_FOUND, not a
      // silent `ok` — a host that deletes a look it misspelled learns so.
      if (!d.customRecipes.delete(id)) {
        respondError(d, frame, 'NOT_FOUND', 'No look with that id');
        return;
      }
      d.log('P4', `look deleted: ${id}`);
      respond(d, frame, { ok: true });
      return;
    }
    case Cmd.GET_SOUNDS:
    case Cmd.SOUND_BEGIN:
    case Cmd.SOUND_CHUNK:
    case Cmd.SOUND_END:
    case Cmd.SOUND_READ:
    case Cmd.SOUND_DELETE:
      handleSound(d, frame, cmd);
      return;
    case Cmd.CAMERA_STATUS: {
      const { cam } = decodeJson<{ cam: CamId }>(frame.payload);
      if (cam === 'cam2' && d.scenarios.cam2Timeout) {
        d.camTimeouts++;
        return; // deliberately no response — host times out
      }
      respond(d, frame, cameraInfo(d, cam));
      return;
    }
    case Cmd.CAMERA_TEST: {
      const { cam } = decodeJson<{ cam: CamId }>(frame.payload);
      // KINO Twin §20: offline/power-open NACK CAMERA_OFFLINE — the code
      // `handle_camera_test` uses ("Camera node not connected") — a distinct
      // code from cam2Timeout's CAM_UNREACHABLE, since one is "not there"
      // and the other is "there but not answering in time". These were
      // CAM_OFFLINE / SENSOR_MISSING, the mock's own spellings, until the
      // firmware's names became the ones to keep.
      if (d.busUnreachable(cam)) {
        d.after(400, () => respondError(d, frame, 'CAMERA_OFFLINE', `${cam.toUpperCase()} did not answer test capture`));
        return;
      }
      if (cam === 'cam2' && d.scenarios.cam2Timeout) {
        d.after(400, () => respondError(d, frame, 'CAM_UNREACHABLE', `${cam.toUpperCase()} did not answer test capture`));
        return;
      }
      if (d.cams[cam].fault === 'sensor-missing') {
        d.after(400, () => respondError(d, frame, 'SENSOR_NOT_DETECTED', `${cam.toUpperCase()} node answers but reports no sensor`));
        return;
      }
      const r = benchCapture(d, cam);
      const delay = 350 + (d.cams[cam].fault === 'slow-uart' ? 1200 : 0);
      d.after(delay, () => {
        if (!r.ok) {
          d.log(('C' + cam.slice(-1)) as LogSource, `test capture FAILED — ${r.code}`);
          respondError(d, frame, r.code!, r.message!);
          return;
        }
        const kb = Math.round(r.jpegBytes! / 1024);
        d.log(('C' + cam.slice(-1)) as LogSource, `test capture ok — jpeg ${kb} KB`);
        if (!d.supportsBench()) {
          // Pre-1B firmware shape.
          respond(d, frame, { ok: true, jpegKB: kb, durationMs: r.readyMs });
          return;
        }
        respond(d, frame, captureResult(d, cam, r));
      });
      return;
    }
    case Cmd.CAMERA_CALIBRATE:
      handleCalibrate(d, frame);
      return;
    case Cmd.GET_LOGS:
      // Newest-that-fit, like the firmware: 200 full-length entries
      // serialize past MAX_PAYLOAD, and an unsendable reply is a timeout.
      respond(d, frame, { entries: fitLogEntries(d.logBuffer, 16384 - 64) });
      return;
    case Cmd.CLEAR_LOGS:
      d.logBuffer = [];
      respond(d, frame, { ok: true });
      return;
    case Cmd.SELF_TEST:
      handleSelfTest(d, frame);
      return;
    case Cmd.SYNC_BENCH:
      handleSyncBench(d, frame);
      return;
    case Cmd.STORAGE_SELF_TEST:
      handleStorageSelfTest(d, frame);
      return;
    case Cmd.STORAGE_BENCH:
      handleStorageBench(d, frame);
      return;
    case Cmd.CAMERA_LINK_STATS:
      handleLinkStats(d, frame);
      return;
    case Cmd.CAMERA_LINK_STATS_RESET:
      handleLinkStatsReset(d, frame);
      return;
    case Cmd.CAMERA_SOAK_TEST:
      handleSoakTest(d, frame);
      return;
    case Cmd.GET_HW_VALIDATION:
      handleHwValidation(d, frame);
      return;
    case Cmd.GET_RUNTIME_STATS: {
      const uptimeMs = Math.max(0, d.now() - d.bootedAt);
      const stats: RuntimeStats & { uartBaud: number } = {
        uptimeS: Math.round(uptimeMs / 1000),
        resetReason: d.resetReason,
        freeHeapKB: d.randInt(148, 176),
        freePsramKB: d.randInt(11800, 14200),
        // A node that is not answering has no die temperature to report:
        // null, never a plausible number (the type says so).
        tempC: {
          p4: Math.round(d.rand(38, 46)),
          cams: CAM_IDS.map((id) => (cameraInfo(d, id).online ? Math.round(d.rand(34, 44)) : null)) as [
            number | null,
            number | null,
            number | null,
            number | null,
          ],
        },
        uartBaud: d.uartBaud,
        protocol: {
          droppedPackets: d.decoder.stats.resyncs,
          crcFailures: d.decoder.stats.crcFailures,
          cameraTimeouts: d.camTimeouts,
          sdErrors: d.sdErrors,
          // This device writes to a sink that never blocks, so nothing is
          // ever dropped for want of a draining host — the counters exist
          // so a host reads a zero rather than an absence (0.4.10+).
          droppedLogEvents: 0,
          droppedTxFrames: 0,
        },
        // The display loop's liveness (0.4.18+). The mock's UI loop is the
        // Twin's, which turns over as long as the body is up: a pass every
        // ~50 ms since boot, the last one a moment ago, never stalled.
        ui: {
          passes: Math.floor(uptimeMs / 50),
          lastPassAgeMs: d.randInt(20, 90),
          stalled: false,
        },
      };
      respond(d, frame, stats);
      return;
    }
    case Cmd.ENTER_MAINTENANCE: {
      // The D4-V1 takes the capture lock to enter and waits up to 2 s for
      // it: a capture that ends inside that is waited out, one that does
      // not (or a soak run) is INVALID_STATE. Entering again refreshes the
      // deadline.
      const enter = () => {
        d.maintenanceUntil = d.now() + MAINT_HOLD_MS;
        if (!d.maintenance) {
          d.maintenance = true;
          stopAmbient(d);
          d.log('P4', 'maintenance mode — capture disabled');
        }
        respond(d, frame, { ok: true });
      };
      if (d.maintenance || !d.captureBusy()) {
        enter();
        return;
      }
      const waitMs = d.captureBusyUntil - d.now();
      if (d.soakRunning || waitMs > 2000) {
        respondError(d, frame, 'INVALID_STATE', 'A capture is running');
        return;
      }
      d.after(waitMs, enter);
      return;
    }
    case Cmd.EXIT_MAINTENANCE:
      // Ok while out, too: the updater exits after a halted run without
      // knowing whether the deadline already ended it.
      if (d.maintenance) {
        d.maintenance = false;
        startAmbient(d);
        d.log('P4', 'maintenance mode exited');
      }
      respond(d, frame, { ok: true });
      return;
    case Cmd.REBOOT:
      respond(d, frame, { ok: true });
      d.afterLifecycle(300, () => d.reboot('host-reboot'));
      return;
    case Cmd.FACTORY_RESET:
      d.config = defaultConfig();
      d.customRecipes.clear();
      d.customSounds.clear();
      d.soundSession = null;
      d.calibration = neutralCalibration();
      d.log('P4', 'factory reset — config, recipes, sounds, calibration cleared');
      respond(d, frame, { ok: true });
      d.afterLifecycle(400, () => d.reboot('factory-reset'));
      return;
    case Cmd.FW_QUERY: {
      const targets: Partial<FwQueryResponse['targets']> = {
        p4: { version: d.p4Fw, state: d.fwStates.p4.state },
      };
      for (const id of CAM_IDS) targets[id] = { version: d.camFirmware(id), state: d.fwStates[id].state };
      // Six targets, because TargetId has six. An EMPTY version means "could
      // not read one" and never version zero — this device simulates no C6,
      // so there is nothing to read. `idle` rather than `error`: nothing
      // failed and nothing was attempted.
      targets.c6 = { version: '', state: d.fwStates.c6.state };
      respond(d, frame, { targets: targets as FwQueryResponse['targets'] } satisfies FwQueryResponse);
      return;
    }
    case Cmd.FW_BEGIN:
      handleFwBegin(d, frame);
      return;
    case Cmd.FW_CHUNK:
      handleFwChunk(d, frame);
      return;
    case Cmd.FW_END:
      handleFwEnd(d, frame);
      return;
    case Cmd.FW_ABORT:
      if (d.fwSession) {
        const target = d.fwSession.target;
        d.fwStates[target] = { state: 'idle' };
        if (isCamTarget(target)) d.cams[target].updating = false;
        d.fwSession = null;
        d.emitTelemetry({ t: 'fw', target, state: 'idle' });
      }
      respond(d, frame, { ok: true });
      return;
    case Cmd.FW_STATUS: {
      const { target } = decodeJson<{ target: TargetId }>(frame.payload);
      if (!ALL_TARGETS.includes(target)) {
        respondError(d, frame, 'INVALID_ARGUMENT', 'target must be p4, c6 or cam1..cam4');
        return;
      }
      const st = d.fwStates[target];
      respond(d, frame, {
        target,
        state: st.state,
        version: target === 'p4' ? d.p4Fw : isCamTarget(target) ? d.camFirmware(target) : '',
        ...(st.error ? { error: st.error } : {}),
      } satisfies FwStatusResponse);
      return;
    }
    case Cmd.MEDIA_LIST:
    case Cmd.MEDIA_INFO:
    case Cmd.MEDIA_THUMB:
    case Cmd.MEDIA_READ:
    case Cmd.MEDIA_DELETE:
    case Cmd.MEDIA_FAVORITE:
    case Cmd.MEDIA_PIVOT:
      void handleMedia(d, frame, cmd);
      return;
    case Cmd.CAMERA_PREVIEW: {
      const { cam } = decodeJson<{ cam?: CamId }>(frame.payload);
      if (cam !== undefined && !CAM_IDS.includes(cam)) {
        respondError(d, frame, 'INVALID_ARGUMENT', 'cam must be cam1..cam4');
        return;
      }
      const camId = cam ?? d.config.shoot.viewfinder;
      if (d.busUnreachable(camId)) {
        // `noLink`: the capture request never came back. Counted, never
        // logged — on a V1 body three channels are unwired.
        d.cams[camId].viewfinder.drops.noLink++;
        respondError(d, frame, 'CAM_OFFLINE', `${camId.toUpperCase()} is offline`);
        return;
      }
      {
        const vf = d.cams[camId].viewfinder;
        vf.frames++;
        vf.stamps.push(d.now());
        if (vf.stamps.length > VIEWFINDER_FPS_WINDOW) vf.stamps.shift();
      }
      const phaseMs = d.now() - d.bootedAt;
      const source = d.frameSource;
      void (async () => {
        let bytes: Uint8Array | null = null;
        if (source) {
          // Virtual sensor first (issue #72); a rejection *or a render that
          // never returns* falls back to the synthesized preview, so the
          // wire never goes silent and nothing queues behind this request.
          bytes = await within(
            () => source({ cam: camId, kind: 'preview', width: 320, height: 240, phaseMs }),
            FRAME_SOURCE_TIMEOUT_MS,
          );
        }
        if (bytes === null || bytes.length === 0 || bytes.length > 16_000) {
          bytes = await renderPreviewFrame(Number(camId.slice(-1)) - 1, phaseMs);
        }
        respondBytes(d, frame, bytes);
      })().catch((err) =>
        respondError(d, frame, 'PREVIEW_FAILED', err instanceof Error ? err.message : String(err)),
      );
      return;
    }
    case Cmd.CAMERA_FOCUS: {
      handleCameraFocus(d, frame);
      return;
    }
    case Cmd.CAMERA_CAPTURE: {
      const req = decodeJson<{ action?: string }>(frame.payload);
      if (req.action === 'timing-test') {
        if (d.anyCamDown() || d.scenarios.cam2Timeout) {
          respondError(d, frame, 'CAM_UNREACHABLE', 'All four cameras are required for a timing test');
          return;
        }
        d.after(650, () => {
          d.batteryV = Math.max(3.3, d.batteryV - d.rand(0.002, 0.006)); // flash pulse
          respond(d, frame, measureTiming(d));
        });
        return;
      }
      // KINO Twin §20 sdFull: a 0 MB free card NACKs a capture instead of
      // silently losing it — the core §18 rule (capture → SD first) means
      // this is the one condition allowed to actually refuse a shot.
      if (d.scenarios.sdFull) {
        respondError(d, frame, 'SD_FULL', 'SD card full — 0 MB free');
        return;
      }
      // Maintenance holds the capture lock on the D4-V1: CAMERA_CAPTURE is
      // BUSY until it ends.
      if (d.maintenance) {
        respondError(d, frame, 'BUSY', 'In maintenance: the camera is set aside for an update');
        return;
      }
      // KINO Twin §5: a host-triggered capture runs the same pipeline as
      // the ambient loop (batterySag included), so capture telemetry and
      // the eventual media commit fire whether the shot came from
      // Studio's shutter or the demo's own idle loop. The wire response
      // stays the documented mock `{ ok: true }` either way.
      respond(d, frame, { ok: true });
      simulateCapture(d);
      return;
    }
    case Cmd.CAMERA_PHASE:
      handlePhase(d, frame);
      return;
    case Cmd.LINK_BENCH:
      handleLinkBench(d, frame);
      return;
    case Cmd.SET_LINK_BAUD: {
      if (d.scenarios.legacyFirmware) {
        respondError(d, frame, 'UNSUPPORTED_COMMAND', 'Link baud switching not implemented in this firmware');
        return;
      }
      const { baud } = decodeJson<{ baud: number }>(frame.payload);
      if (![921600, 1500000, 2000000, 3000000, 4000000, 5000000].includes(baud)) {
        respondError(d, frame, 'BAD_BAUD', `Unsupported baud ${baud}`);
        return;
      }
      d.uartBaud = baud;
      d.log('P4', `camera UART baud set to ${baud}`);
      respond(d, frame, { ok: true, baud });
      return;
    }
    case Cmd.CAMERA_ARM: {
      // Arms every camera in the group: the trigger edge is shared, so
      // arming one and not the others is not a state the hardware has.
      const armedUntil = d.now() + ARM_WINDOW_MS;
      for (const id of CAM_IDS) d.cams[id].armedUntil = armedUntil;
      d.log('P4', `cameras armed — ${ARM_WINDOW_MS} ms window`);
      const armed: CameraArmResponse = { ok: true, armWindowMs: ARM_WINDOW_MS };
      respond(d, frame, armed);
      return;
    }
    default:
      // Explicit NACK, never silence — Studio can then say "not supported"
      // instead of waiting for a timeout.
      respondError(d,
        frame,
        'UNSUPPORTED_COMMAND',
        `Command ${Cmd[cmd] ?? '0x' + (cmd as number).toString(16)} not implemented in firmware ${d.p4Fw}`,
      );
  }
}
