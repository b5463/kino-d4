/*
 * preview --state FILE --out-dir DIR: the walked screens, drawn from the
 * state a body reported (#246, state_store.inc.c).
 *
 * One <screen>.ppm per walked screen, for scripts/kino-ui-compare.mjs to hold
 * against the screenshot kino-ui-walk.mjs took of the same screen. The hand
 * is the state's body.hand; a file holds one body, so one hand.
 *
 * A picture is not state. The finder's tiles and the gallery's thumbnails
 * are drawn twice, once all black and once all white, and every pixel the
 * two renders disagree on is written to <screen>.mask.pgm (255 = depends on
 * a picture). The compare leaves those pixels out and says how many. That
 * is the drawing code's own account of where a picture shows, scaled blits
 * and anything blended over them included, and no rectangle kept by hand.
 * What the finder measures off the picture (the pin's window, the depth
 * word) is drawn inside the same area and is not drawn here.
 *
 * What the screens draw and no KDP reply carries is read from the file's
 * `ui` block, each with the default named below:
 *
 *   ui.launchIndex        the launch shade, when HELLO.sessionId is absent
 *   ui.clockOffsetMin     0     CONNECTION's time zone
 *   ui.clockOffsetKnown   true
 *   ui.audioReady         true  SOUND's amplifier note
 *   ui.rollServer         network.apiBase is a usable https URL
 *   ui.shootSettling      false SHOOT's first 1.5 s: no words on an empty pane
 *   ui.finderState.<n>    live with a frame, no-link without
 *   ui.timerOn            false SHOOT's TIMER panel
 *   ui.lookTarget         0     LOOK's QUAD target
 *   ui.lensHint           ""    SHOOT's CHECK THE ... LENS pill, the words
 *   ui.gallery.loading, .scanProgress, .page
 *   ui.gallery.slots.<n>  state ready|pending|no-image|empty, have, sent
 *   ui.queue.burstDone, .lastUploadAgoMs
 *   ui.card.writeTestMs, .removed
 *   ui.safeMode, ui.safeModeCrashes, ui.brownout
 */

static const struct {
  const char *name;
  screen_t scr;
} ST_SCREENS[] = {
    {"menu", SCR_MENU},         {"shoot", SCR_SHOOT},     {"look", SCR_LOOK},
    {"gallery", SCR_GALLERY},   {"roll", SCR_ROLL},       {"settings", SCR_SETTINGS},
    {"display", SCR_DISPLAY},   {"sound", SCR_SOUND},     {"connection", SCR_CONNECTION},
    {"storage", SCR_STORAGE},   {"about", SCR_ABOUT},     {"status", SCR_STATUS},
    {"power", SCR_POWER},         {"wifi", SCR_WIFI},       {"wifiKey", SCR_WIFI_KEY},
    {"pair", SCR_PAIR},
};

/* Every picture the screens blit, one flat value. */
static void st_pictures(uint16_t v) {
  for (int c = 0; c < 4; c++) {
    for (int i = 0; i < VF_W * VF_H; i++) g_vf[c][i] = v;
  }
  for (int s = 0; s < GALLERY_PAGE; s++) {
    for (int i = 0; i < GALLERY_TILE_W * GALLERY_TILE_H; i++) g_tile[s][i] = v;
  }
  g_vf_filled = true;
}

/* The gallery's page: MEDIA_LIST's items for what the card holds, and
 * ui.gallery.slots.<n> for what the gallery task made of each. */
static void st_slots(void) {
  memset(g_slot, 0, sizeof g_slot);
  for (int i = 0; i < GALLERY_PAGE; i++) {
    if (g_page * GALLERY_PAGE + i >= g_fake_total) continue;
    gallery_item_t *it = &g_slot[i];
    const char *state = st_s(st_find("ui.gallery.slots.%d.state", i), "ready");
    if (strcmp(state, "empty") == 0) continue;
    it->state = strcmp(state, "pending") == 0 ? TILE_PENDING : strcmp(state, "ready") == 0 ? TILE_READY : TILE_NO_IMAGE;
    it->pixels = it->state == TILE_READY ? g_tile[i] : NULL;
    snprintf(it->id, sizeof it->id, "%s", st_s(st_find("MEDIA_LIST.items.%d.id", i), ""));
    /* gallery.c: a tile still waiting has not had its META.JSON read, so it
     * has no mode and no lenses yet. */
    if (it->state == TILE_PENDING) {
      it->have = (uint8_t)st_d(st_find("ui.gallery.slots.%d.have", i), 0);
      continue;
    }
    snprintf(it->mode, sizeof it->mode, "%s", st_s(st_find("MEDIA_LIST.items.%d.kind", i), "wiggle"));
    it->frames = (int)st_d(st_find("MEDIA_LIST.items.%d.frameCount", i), 4);
    it->partial = strcmp(st_s(st_find("MEDIA_LIST.items.%d.status", i), ""), "partial") == 0;
    it->favorite = st_b(st_find("MEDIA_LIST.items.%d.favorite", i), false);
    /* Which lenses a short capture holds is in no reply: the first `frames`
     * unless the file says. A full one is all four, as gallery.c has it. */
    const int lenses = it->frames >= 4 && !it->partial ? 0xF : (1 << (it->frames < 0 ? 0 : it->frames)) - 1;
    it->have = (uint8_t)st_d(st_find("ui.gallery.slots.%d.have", i), lenses);
    it->sent = st_b(st_find("ui.gallery.slots.%d.sent", i), false);
  }
}

/* The stubs' drivers and ui.c's session state, from the file, for the screen
 * named in st_scr. Everything the patched stubs read at call time is not
 * here. */
static void st_apply(void) {
  /* The body's uptime is the idle clock: ABOUT prints it. */
  const st_val_t *up = st_find("GET_RUNTIME_STATS.uptimeS");
  if (up != NULL && up->type == 'n') prev_idle_clock_us = (int64_t)(up->num * 1000000.0);
  const int64_t now_ms = prev_idle_clock_us / 1000;

  g_fw_version = st_s(st_find("GET_DEVICE_INFO.p4Firmware"), st_s(st_find("GET_CAPABILITIES.firmware"), "unknown"));
  g_audio_ready = st_b(st_find("ui.audioReady"), true);
  g_flash_fitted = st_b(st_find("GET_CAPABILITIES.capabilities.flashHardware"), false);
  /* A walk is KDP traffic, so the header reads STUDIO unless the reply says
   * the body saw no host. The walk's taps keep the glass awake. */
  g_usb_link = strcmp(st_s(st_find("GET_POWER_STATUS.state"), "usb"), "usb") == 0;
  g_power_stage = POWER_AWAKE;
  g_idle_s = 0;

  const char *src = st_s(st_find("HELLO.clockSource"), "unset");
  g_clock_source = strcmp(src, "host") == 0        ? CLOCK_HOST
                   : strcmp(src, "network") == 0   ? CLOCK_NETWORK
                   : strcmp(src, "persisted") == 0 ? CLOCK_PERSISTED
                                                   : CLOCK_UNSET;
  g_saved_networks = (size_t)st_d(st_find("NETWORK_STATUS.savedNetworks"), 0);

  g_roll_active = st_b(st_find("ROLL_STATUS.active"), false);
  memset(&g_roll, 0, sizeof g_roll);
  snprintf(g_roll.roll_id, sizeof g_roll.roll_id, "%s", st_s(st_find("ROLL_STATUS.roll.rollId"), ""));
  snprintf(g_roll.slug, sizeof g_roll.slug, "%s", st_s(st_find("ROLL_STATUS.roll.slug"), ""));
  snprintf(g_roll.guest_url, sizeof g_roll.guest_url, "%s", st_s(st_find("ROLL_STATUS.roll.guestUrl"), ""));
  snprintf(g_roll.name, sizeof g_roll.name, "%s", st_s(st_find("ROLL_STATUS.roll.name"), ""));
  g_roll.role = strcmp(st_s(st_find("ROLL_STATUS.roll.role"), "guest"), "host") == 0 ? ROLL_ROLE_HOST : ROLL_ROLE_GUEST;
  g_roll.joined_at_ms = (int64_t)st_d(st_find("ROLL_STATUS.roll.joinedAt"), 0);

  /* ROLL_STATUS carries the queue; UPLOAD_QUEUE_STATUS is the same report
   * for a file that has only that. */
  const char *q = st_find("ROLL_STATUS.queue") != NULL ? "ROLL_STATUS.queue" : "UPLOAD_QUEUE_STATUS";
  memset(&g_queue, 0, sizeof g_queue);
  g_queue.pending = (int)st_d(st_find("%s.pending", q), 0);
  g_queue.uploading = (int)st_d(st_find("%s.uploading", q), 0);
  g_queue.failed = (int)st_d(st_find("%s.failed", q), 0);
  g_queue.uploaded = (int)st_d(st_find("%s.uploaded", q), 0);
  g_queue.card_pending = (int)st_d(st_find("%s.cardPending", q), 0);
  g_queue.scan_complete = st_b(st_find("%s.scanComplete", q), false);
  g_queue.draining = st_b(st_find("%s.draining", q), false);
  g_queue.halted = st_b(st_find("%s.halted", q), false);
  snprintf(g_queue.last_error, sizeof g_queue.last_error, "%s", st_s(st_find("%s.lastError", q), ""));
  /* "offline" is the radio, said in place of the queue's own word. */
  const char *server = st_s(st_find("ROLL_STATUS.serverState"), "unknown");
  g_queue.server_state = strcmp(server, "reachable") == 0     ? UPLOAD_SERVER_REACHABLE
                         : strcmp(server, "unreachable") == 0 ? UPLOAD_SERVER_UNREACHABLE
                                                              : UPLOAD_SERVER_UNKNOWN;
  g_queue.burst_done = (int)st_d(st_find("ui.queue.burstDone"), 0);
  const st_val_t *ago = st_find("ui.queue.lastUploadAgoMs");
  g_queue.last_upload_ms = ago != NULL && ago->type == 'n' ? now_ms - (int64_t)ago->num : 0;

  g_fake_total = (int)st_d(st_find("MEDIA_LIST.total"), 0);
  g_page = (int)st_d(st_find("ui.gallery.page"), 0);
  st_slots();

  /* main.c: the boot count names the KDP session and picks the shade. */
  unsigned long boots = 0;
  const st_val_t *shade = st_find("ui.launchIndex");
  if (shade != NULL && shade->type == 'n') boots = (unsigned long)shade->num;
  else if (sscanf(st_s(st_find("HELLO.sessionId"), ""), "boot-%lu", &boots) != 1) boots = 0;
  ui_set_launch_index((uint32_t)boots);

  s_pressed = -1;
  s_timer_on = st_b(st_find("ui.timerOn"), false);
  s_look_target = (int)st_d(st_find("ui.lookTarget"), 0);
  s_fm.valid = false;
  snprintf(s_lens_hint, sizeof s_lens_hint, "%s", st_s(st_find("ui.lensHint"), ""));
  s_shoot_since_us = st_b(st_find("ui.shootSettling"), false) ? prev_idle_clock_us : prev_idle_clock_us - 10 * SH_SETTLE_US;

  for (int i = 0; i < 4; i++) camlink_get_info_ch(i, &s_cams[i]);
  conditions_scan(s_cams, false);
  wifi_saved_refresh();
}

static void st_write_mask(const char *path, const uint8_t *mask) {
  FILE *f = fopen(path, "wb");
  if (f == NULL || fprintf(f, "P5\n%d %d\n255\n", UI_W, UI_H) < 0 ||
      fwrite(mask, 1, (size_t)UI_W * UI_H, f) != (size_t)UI_W * UI_H) {
    fprintf(stderr, "cannot write %s\n", path);
    g_write_failed = true;
  }
  if (f != NULL && fclose(f) != 0) g_write_failed = true;
}

static int st_main(const char *file, const char *dir) {
  if (!st_load(file)) return 2;
  st_on = true;
  if (mkdir(dir, 0777) != 0 && errno != EEXIST) {
    fprintf(stderr, "cannot create %s\n", dir);
    return 2;
  }
  snprintf(g_out, sizeof g_out, "%s", dir);
  const size_t px = (size_t)UI_W * UI_H;
  g_canvas = calloc(px, sizeof(uint16_t));
  uint16_t *dark = calloc(px, sizeof(uint16_t));
  uint8_t *mask = calloc(px, 1);
  if (g_canvas == NULL || dark == NULL || mask == NULL) return 2;
  /* The audits judge the fixed scenes (make render). This is a comparison. */
  g_audit_off = true;

  for (size_t s = 0; s < sizeof ST_SCREENS / sizeof ST_SCREENS[0]; s++) {
    snprintf(st_scr, sizeof st_scr, "%s", ST_SCREENS[s].name);
    char path[600];

    st_apply();
    st_pictures(0x0000);
    s_screen = ST_SCREENS[s].scr;
    draw_screen();
    memcpy(dark, g_canvas, px * sizeof(uint16_t));

    st_apply(); /* the clock crept while the first one drew */
    st_pictures(0xFFFF);
    s_screen = ST_SCREENS[s].scr;
    draw_screen();
    long n = 0;
    for (size_t i = 0; i < px; i++) {
      mask[i] = dark[i] != g_canvas[i] ? 255 : 0;
      if (mask[i]) n++;
    }

    snprintf(path, sizeof path, "%s/%s.ppm", dir, st_scr);
    write_ppm(path, dark, UI_W, UI_H);
    snprintf(path, sizeof path, "%s/%s.mask.pgm", dir, st_scr);
    st_write_mask(path, mask);
    printf("  %s: %ld px depend on a picture\n", st_scr, n);
    memset(g_img_mask, 0, sizeof g_img_mask);
    g_screen_drawn = false;
  }
  st_scr[0] = '\0';
  return g_write_failed ? 1 : 0;
}
