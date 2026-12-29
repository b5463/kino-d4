/* HELLO, GET_CAPABILITIES, GET_DEVICE_INFO, GET_STORAGE_STATUS,
 * GET_POWER_STATUS, GET_MODES and SET_MODE. */
#include <string.h>

#include "kdp_server_internal.h"

#include "cam_link.h"
#include "capture.h"
#include "clock.h"
#include "config_store.h"
#include "esp_timer.h"
#include "fw_update.h"
#include "kdp_recipes.h"
#include "kdp_sounds.h"
#include "klog.h"
#include "net_link.h"
#include "node_link/node_link.h"
#include "power.h"
#include "pure.h"
#include "storage.h"

void kdp_handle_hello(uint32_t seq, cJSON *req) {
  int proto_min = KDP_PROTOCOL_VERSION;
  int proto_max = KDP_PROTOCOL_VERSION;
  const cJSON *min = cJSON_GetObjectItem(req, "protocolMin");
  const cJSON *max = cJSON_GetObjectItem(req, "protocolMax");
  if (cJSON_IsNumber(min)) proto_min = min->valueint;
  if (cJSON_IsNumber(max)) proto_max = max->valueint;
  if (KDP_PROTOCOL_VERSION < proto_min || KDP_PROTOCOL_VERSION > proto_max) {
    kdp_send_nack(KDP_CMD_HELLO, seq, "BAD_VERSION", "No common protocol version");
    return;
  }

  /* Take the host's clock if it offered one.
   *
   * The D4 has no RTC and no network, so this is the only way it ever learns
   * the date. HELLO is the right carrier because it is the first thing every
   * host sends and the only one guaranteed to arrive before a capture can.
   * Both fields are optional and additive: a host that omits them gets the
   * same reply it always did, and the camera keeps saying its timestamps are
   * unset rather than pretending otherwise. */
  const cJSON *host_ms = cJSON_GetObjectItem(req, "hostEpochMs");
  if (cJSON_IsNumber(host_ms)) {
    const cJSON *off = cJSON_GetObjectItem(req, "hostUtcOffsetMin");
    clock_set(pure_num_i64(host_ms->valuedouble, INT64_MIN, INT64_MAX),
              cJSON_IsNumber(off) ? off->valueint : 0);
  }

  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "product", "KINO");
  cJSON_AddNumberToObject(json, "protocol", KDP_PROTOCOL_VERSION);
  const cJSON *nonce = cJSON_GetObjectItem(req, "nonce");
  if (cJSON_IsNumber(nonce)) cJSON_AddNumberToObject(json, "nonce", nonce->valuedouble);
  cJSON_AddStringToObject(json, "deviceId", kdp_srv_id.device_id);
  cJSON_AddStringToObject(json, "sessionId", kdp_srv_id.session_id);
  /* So a host can see whether its clock was taken, and whether this camera
   * needs one at all. */
  cJSON_AddStringToObject(json, "clockSource", clock_source_str());
  kdp_send_json(KDP_CMD_HELLO, seq, json);
  /* A host got its answer: that confirms a new image (fw_update.h). */
  fw_update_note_hello();
}

void kdp_handle_capabilities(uint32_t seq) {
  cJSON *json = cJSON_CreateObject();
  cJSON_AddNumberToObject(json, "protocol", KDP_PROTOCOL_VERSION);
  cJSON_AddStringToObject(json, "hardware", "kino-v1");
  cJSON_AddStringToObject(json, "firmware", KINO_FW_VERSION);

  // Every flag false until the feature exists; benchDiagnostics is the one
  // Milestone 1B surface this build actually implements.
  cJSON *caps = cJSON_AddObjectToObject(json, "capabilities");
  cJSON_AddNumberToObject(caps, "cameraCount", 4);
  const char *flags[] = {"vsyncTelemetry", "phaseCalibration", "linkBench"};
  for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) {
    cJSON_AddBoolToObject(caps, flags[i], false);
  }
  /* Owned by their modules, so the flag and the handler cannot disagree:
   * each is true exactly when the module answers its commands. */
  /* FW_BEGIN/CHUNK/END/ABORT/STATUS answer for p4 and cam1..cam4 (fw_update.c):
   * the P4 writes its own OTA slot and forwards a node's image down its link. */
  cJSON_AddBoolToObject(caps, "xiaoProxyUpdate", true);
  cJSON_AddBoolToObject(caps, "firmwareUpdate", true);
  cJSON_AddBoolToObject(caps, "recipes", kdp_recipes_capable());
  cJSON_AddBoolToObject(caps, "customSounds", kdp_sounds_capable());
  /* benchDiagnostics gates the Milestone 1B group: STORAGE_SELF_TEST,
   * CAMERA_LINK_STATS(_RESET), CAMERA_SOAK_TEST, GET_HW_VALIDATION and
   * STORAGE_BENCH. All six now have handlers - STORAGE_BENCH was the one that
   * did not, and a host trusting this flag got a NACK for it. */
  cJSON_AddBoolToObject(caps, "benchDiagnostics", true);
  /* Settings round-trip and persist as of this build. */
  cJSON_AddBoolToObject(caps, "configStore", true);
  /* Listing, inspecting, deleting and favouriting work. MEDIA_READ and
   * MEDIA_THUMB do not exist yet, so `gallery` stays false: a client that
   * needs pixels cannot get them. */
  cJSON_AddBoolToObject(caps, "mediaIndex", true);
  /* MEDIA_READ and MEDIA_THUMB return bytes now, so a client can actually
   * get pixels off the camera. */
  cJSON_AddBoolToObject(caps, "gallery", true);
  /*
   * One shutter press captures every online camera into one folder. Both modes
   * use the same four sensors and differ in how a host presents frames it
   * already has, so both are true together or not at all.
   *
   * THESE MEAN "the device supports this capture mode", NOT "the mode has been
   * hardware-validated", and the distinction is unresolved in the contract
   * rather than in this firmware.
   *
   * The roadmap (Gate C) suggested gating them behind measured exposure skew,
   * on the reasoning that a host reading `wiggle: true` may reasonably expect
   * usable wigglegrams and this body has never been shown to produce one.
   * That was checked against Studio and rejected: App.tsx and Sidebar.tsx gate
   * NAVIGATION on supports('wiggle'), so reporting false would remove the
   * Wiggle page and make working, configurable settings unreachable — a worse
   * lie than the one it was meant to fix, and a functional regression for a
   * mode the firmware genuinely implements.
   *
   * So they stay true and the ambiguity is recorded here and in
   * firmware-contract/README.md rather than papered over with an invented
   * flag. What a consumer must NOT infer from them is synchronization:
   * `vsyncTelemetry` is false, all three kino.capture skews are null with a
   * reason, and CAMERA_CAPTURE refuses `action: "timing-test"`. Those three
   * are the honest signal and they are unambiguous.
   */
  cJSON_AddBoolToObject(caps, "wiggle", true);
  cJSON_AddBoolToObject(caps, "quad", true);
  /* The control path: the flash window is held across the exposure, the mode
   * is configurable, and the window is bounded and released on every path.
   * True because the command works. BOARD_FLASH_EN is BOARD_GPIO_NONE since
   * ECN-0003 took GPIO28 for the shutter button, so the window drives no pin
   * (capture.c). */
  cJSON_AddBoolToObject(caps, "flashControl", true);
  /*
   * ...and what it drives. Additive and optional, because `flashControl` alone
   * cannot distinguish "the firmware can fire a flash" from "there is a flash
   * to fire", and today only the first is true. FLASH_EN has no P4 pin at all
   * since ECN-0003 (2026-08-30): the built-in flash is out of D4-V1 and the
   * replacement is a separate external module that does not exist yet. A host
   * that shows a flash control because flashControl is true would otherwise be
   * promising the user light that does not exist.
   *
   * Stays false until that module is fitted AND validated (M5, Gate D) - never
   * because a driver was written.
   */
  cJSON_AddBoolToObject(caps, "flashHardware", false);
  /* Idle dim/sleep and camera-bank power-down are implemented; battery
   * telemetry is not, and cannot be until the hardware carries a sense
   * divider or a gauge. Two flags, because a client that wants to show a
   * battery and a client that wants to set a sleep timeout are asking
   * different questions. */
  cJSON_AddBoolToObject(caps, "powerManagement", true);
  cJSON_AddBoolToObject(caps, "powerTelemetry", false);
  /* False on D4-V1 and not because the driver is missing: contract D11 - the
   * backlight is a plain GPIO with no PWM behind it, so body.brightness has
   * nothing to move. Studio reads this to grey its slider out instead of
   * offering a control that does nothing. */
  cJSON_AddBoolToObject(caps, "brightnessControl", false);
  /* The Screen group (#246, kdp_ui.c): dispatched in every build, so the flag
   * is a constant like the dispatch. A body whose panel did not come up still
   * answers, with INVALID_STATE, rather than claiming the group is gone. */
  cJSON_AddBoolToObject(caps, "screenControl", true);
  /* The focus group (#319): true once a lens with a focus drive has answered
   * on this boot. All three come and go together: a drive that can search
   * can be held and can be parked. Absent, not false, on an OV3660 bank, as
   * the contract has it. */
  if (lensfocus_fitted()) {
    cJSON_AddBoolToObject(caps, "autofocus", true);
    cJSON_AddBoolToObject(caps, "focusLock", true);
    cJSON_AddBoolToObject(caps, "manualFocus", true);
  }

  /*
   * Networking and Roll. Four flags rather than two, for the same reason
   * `flashControl` and `flashHardware` are two: "the firmware can" and "the
   * hardware is reachable" are different questions, and one boolean answering
   * both is what produced the old `NETWORK: NOT FITTED` display.
   *
   *   radioFitted  — an ESP32-C6 is on the Guition carrier. It is.
   *   radioRouted  — this firmware has a transport to it. Read from net_link,
   *                  which is what NETWORK_STATUS reads, because the two used
   *                  to disagree: this said false while NETWORK_STATUS said
   *                  true on the same radio build, and Studio consumes this
   *                  one. A registered driver is the route (net_link.h), so
   *                  the default build answers false and the radio build
   *                  answers true without a second constant to keep in step.
   *
   * `network` and `roll` stay FALSE, and that is deliberate even though the
   * whole 0xa0..0xaa surface now has handlers. Studio's supports() gate is
   * fail-closed: setting these true makes Studio render the Roll and Network
   * pages and issue commands that must then refuse, so the user gets a broken
   * panel instead of an absent one. Issue #133 states the rule directly —
   * these gain the flags "only once each command answers for real", and
   * ROLL_CREATE cannot, because it is an HTTP POST to a server this body has
   * no route to.
   *
   * What the handlers being present buys in the meantime is not this flag: it
   * is that a host asking gets a specific NETWORK_UNAVAILABLE naming the radio
   * state, instead of an UNSUPPORTED_COMMAND that cannot distinguish an
   * unimplemented command from an unrouted chip.
   */
  cJSON_AddBoolToObject(caps, "radioFitted", true);
  {
    net_status_t net;
    net_link_status(&net, esp_timer_get_time() / 1000);
    cJSON_AddBoolToObject(caps, "radioRouted", net.radio_routed);
  }
  cJSON_AddBoolToObject(caps, "network", false);
  cJSON_AddBoolToObject(caps, "roll", false);
  /* Not in Studio's Capabilities interface, but it is the flag
   * supportsRollUpload() reads off the raw object, and it gates the Roll page.
   * False until a capture has actually reached a Roll from this body. */
  cJSON_AddBoolToObject(caps, "rollUpload", false);

  cJSON *limits = cJSON_AddObjectToObject(json, "limits");
  /*
   * Both of these were NL_DEFAULT_BAUD, which made the pair meaningless: the
   * maximum was reported as the lowest supported rate, and the current rate
   * was a constant that stopped being true the moment SET_LINK_BAUD ran.
   *
   * The maximum is the largest rate a node accepts. The current rate is what
   * cam1's channel is on - the link is settled all four together, so one
   * channel speaks for the set, and a body with nothing fitted reports the
   * default, which is where an unprobed channel sits.
   */
  {
    static const uint32_t supported[NL_BAUD_SUPPORTED_N] = NL_BAUD_SUPPORTED_LIST;
    uint32_t max_baud = 0;
    for (int i = 0; i < NL_BAUD_SUPPORTED_N; i++) {
      if (supported[i] > max_baud) max_baud = supported[i];
    }
    const uint32_t now = camlink_baud_ch(0);
    cJSON_AddNumberToObject(limits, "maxUartBaud", (double)max_baud);
    cJSON_AddNumberToObject(limits, "currentUartBaud", (double)(now ? now : NL_DEFAULT_BAUD));
  }
  cJSON_AddStringToObject(limits, "maxResolution", "2048x1536");
  cJSON_AddNumberToObject(limits, "maxGalleryPageSize", 100);

  cJSON_AddNumberToObject(json, "configSchemaVersion", 1);
  kdp_send_json(KDP_CMD_GET_CAPABILITIES, seq, json);
}

void kdp_handle_device_info(uint32_t seq) {
  storage_status_t sd;
  storage_get_status(&sd);

  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "product", "KINO");
  cJSON_AddStringToObject(json, "hardware", KDP_HARDWARE_REV);
  cJSON_AddStringToObject(json, "serial", kdp_srv_id.serial);
  cJSON_AddNumberToObject(json, "protocol", KDP_PROTOCOL_VERSION);
  cJSON_AddStringToObject(json, "p4Firmware", KINO_FW_VERSION);

  /* Every channel answers for itself, as in build_camera_info(): the node's
   * firmware string and sensor name when the sweep has it online, "" when it
   * is offline. This was `i == 0 && cam1.online` with cam2-4 hardcoded "",
   * so a body with four nodes wired reported one node here and four in
   * GET_CAMERA_INFO. */
  cJSON *fw = cJSON_AddArrayToObject(json, "cameraFirmware");
  cJSON *sensors = cJSON_AddArrayToObject(json, "sensors");
  for (int i = 0; i < CAMLINK_CAMS; i++) {
    camlink_info_t info;
    camlink_get_info_ch(i, &info);
    const bool online = info.online;
    cJSON_AddItemToArray(fw, cJSON_CreateString(online ? info.firmware : ""));
    cJSON_AddItemToArray(sensors,
                         cJSON_CreateString(online && info.sensor_detected ? info.sensor : ""));
  }

  cJSON_AddBoolToObject(json, "sdPresent", sd.present);
  cJSON_AddNumberToObject(json, "sdFreeMB", (double)(sd.free_bytes / (1024 * 1024)));
  cJSON_AddStringToObject(json, "activeMode", config_str("mode", "wiggle"));
  cJSON_AddStringToObject(json, "activeRecipe", config_str("wiggle.recipeId", ""));
  kdp_send_json(KDP_CMD_GET_DEVICE_INFO, seq, json);
}

void kdp_handle_storage_status(uint32_t seq) {
  storage_status_t sd;
  storage_get_status(&sd);
  cJSON *json = cJSON_CreateObject();
  cJSON_AddBoolToObject(json, "present", sd.present);
  cJSON_AddNumberToObject(json, "totalMB", (double)(sd.capacity_bytes / (1024 * 1024)));
  cJSON_AddNumberToObject(json, "freeMB", (double)(sd.free_bytes / (1024 * 1024)));
  cJSON_AddBoolToObject(json, "mounted", sd.mounted);
  if (sd.filesystem != NULL) cJSON_AddStringToObject(json, "filesystem", sd.filesystem);
  else cJSON_AddNullToObject(json, "filesystem");
  cJSON_AddNumberToObject(json, "capacityBytes", (double)sd.capacity_bytes);
  cJSON_AddNumberToObject(json, "freeBytes", (double)sd.free_bytes);
  if (sd.last_error != NULL) cJSON_AddStringToObject(json, "lastError", sd.last_error);
  else cJSON_AddNullToObject(json, "lastError");
  cJSON_AddNumberToObject(json, "mountAttempts", sd.mount_attempts);
  cJSON_AddStringToObject(json, "writeTestStatus", sd.write_test);
  kdp_send_json(KDP_CMD_GET_STORAGE_STATUS, seq, json);
}

/**
 * Power status.
 *
 * The contract's required fields are batteryV and batteryPct, and this build
 * cannot measure either: there is no sense divider to the P4 and no fuel
 * gauge on the SW6106 carrier, so nothing in the camera knows the cell's
 * voltage. They are reported as null rather than as 0, because 0 is a number
 * a client will draw as a flat battery - a wrong reading is worse than an
 * absent one. `powerTelemetry` in GET_CAPABILITIES is false so a client can
 * know before it asks. The deviation is recorded in
 * firmware-contract/README.md.
 *
 * What IS knowable is reported: whether a host is talking to us, and where
 * the idle timeouts have got to.
 */
void kdp_handle_power_status(uint32_t seq) {
  power_state_t p;
  power_get(&p);

  cJSON *json = cJSON_CreateObject();
  cJSON_AddNullToObject(json, "batteryV");
  cJSON_AddNullToObject(json, "batteryPct");
  cJSON_AddBoolToObject(json, "batteryMeasured", false);
  /* No way to tell a charging cell from a discharging one either, so the
   * state reports the only distinction the board supports. */
  cJSON_AddStringToObject(json, "state", p.usb_attached ? "usb" : "battery");
  cJSON_AddBoolToObject(json, "charging", false);

  /* Beyond the contract, and useful: this is the half of power management
   * that does work. */
  cJSON_AddStringToObject(json, "displayStage",
                          p.stage == POWER_AWAKE  ? "awake"
                          : p.stage == POWER_DIM ? "dim"
                                                 : "asleep");
  cJSON_AddNumberToObject(json, "idleSeconds", p.idle_s);
  cJSON_AddBoolToObject(json, "displayOn", p.display_on);
  cJSON_AddBoolToObject(json, "cameraBankPowered", p.cam_bank_on);
  kdp_send_json(KDP_CMD_GET_POWER_STATUS, seq, json);
}

/**
 * The shooting modes this body knows about, and which is selected.
 *
 * `available` and `unavailableReason` were CONSTANTS: false, and "No capture
 * pipeline in this build". True in Milestone 1B, untrue since capture landed in
 * 0.3.0, and never revisited. On KD4-D121BC running 0.4.17 this handler said
 * wiggle and quad were both unavailable for want of a capture pipeline, and
 * eleven cases later in the same conformance run CAMERA_CAPTURE stored
 * CAP_000629 - one frame, complete, 2980 ms. Every host that asked the camera
 * what it could do was told it could not shoot.
 *
 * The predicate now comes from capture_fire()'s own gates, in its own order,
 * and lives in capture_unavailable_reason() (pure.c, host-tested) with the
 * reasoning and the rejected stricter reading of `quad`. Both modes get the
 * same answer because capture.c never consults the mode when deciding whether
 * it may shoot - availability is a property of the body, not of the mode - and
 * that is stated where it can be checked rather than assumed here.
 *
 * `active` still comes from the config and is still meaningful when the mode is
 * unavailable: it is a stored selection that survives a reboot and is what the
 * camera will shoot the moment a card and a camera are there. A host reading
 * both fields gets a coherent pair - "active: wiggle, wiggle unavailable
 * because no camera node answered" - and cannot get the incoherent one, an
 * active mode that is unavailable while the other is not, because the two
 * always agree.
 */
void kdp_handle_get_modes(uint32_t seq) {
  static const struct {
    const char *id;
    const char *name;
  } MODES[] = {{"wiggle", "Wiggle"}, {"quad", "Quad"}};

  /* A card that is mounted, and one camera that is both online and has a worker
   * behind it - the same conjunction capture_fire() builds its `ask` mask from,
   * so a mode reported available is a mode the shutter will accept. */
  storage_status_t sd;
  storage_get_status(&sd);
  const uint32_t ready = capture_ready_cams();
  bool any_camera_ready = false;
  for (int i = 0; i < CAPTURE_CAMS; i++) {
    camlink_info_t ci;
    camlink_get_info_ch(i, &ci);
    if (ci.online && (ready & (1u << i)) != 0) {
      any_camera_ready = true;
      break;
    }
  }
  const char *why = capture_unavailable_reason(sd.mounted, any_camera_ready);

  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "active", config_str("mode", "wiggle"));
  cJSON *arr = cJSON_AddArrayToObject(json, "modes");
  for (size_t i = 0; i < sizeof MODES / sizeof MODES[0]; i++) {
    cJSON *m = cJSON_CreateObject();
    cJSON_AddStringToObject(m, "id", MODES[i].id);
    cJSON_AddStringToObject(m, "name", MODES[i].name);
    cJSON_AddBoolToObject(m, "available", why == NULL);
    /* The field stays present either way, null when there is nothing to
     * explain - the shape this file uses everywhere for an absent value, and
     * kinder to a host than a field that comes and goes. */
    if (why != NULL) cJSON_AddStringToObject(m, "unavailableReason", why);
    else cJSON_AddNullToObject(m, "unavailableReason");
    cJSON_AddItemToArray(arr, m);
  }
  kdp_send_json(KDP_CMD_GET_MODES, seq, json);
}

void kdp_handle_set_mode(uint32_t seq, const cJSON *req) {
  const cJSON *mode = cJSON_GetObjectItem(req, "mode");
  if (!cJSON_IsString(mode) || mode->valuestring == NULL) {
    kdp_send_nack(KDP_CMD_SET_MODE, seq, "BAD_REQUEST", "Expected {\"mode\":\"wiggle\"|\"quad\"}");
    return;
  }
  if (strcmp(mode->valuestring, "wiggle") != 0 && strcmp(mode->valuestring, "quad") != 0) {
    kdp_send_nack(KDP_CMD_SET_MODE, seq, "BAD_REQUEST", "Unknown mode");
    return;
  }
  cJSON *patch = cJSON_CreateObject();
  cJSON_AddStringToObject(patch, "mode", mode->valuestring);
  const esp_err_t err = config_merge(patch);
  cJSON_Delete(patch);
  if (err != ESP_OK) {
    kdp_send_nack(KDP_CMD_SET_MODE, seq, "BAD_REQUEST", "Mode could not be stored");
    return;
  }
  klog("P4", "mode %s", mode->valuestring);
  cJSON *json = cJSON_CreateObject();
  cJSON_AddStringToObject(json, "active", config_str("mode", "wiggle"));
  cJSON_AddNumberToObject(json, "configRevision", config_revision());
  kdp_send_json(KDP_CMD_SET_MODE, seq, json);
}
