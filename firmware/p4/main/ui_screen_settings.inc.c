/* ui.c, part: settings tables and summaries, STATUS, SETTINGS, DISPLAY, SOUND. Included by ui.c only. */

static const char *const SET_ROWS[6] = {"Display", "Sound",   "Connection",
                                        "Storage", "About",   "Status"};
static const screen_t SET_DEST[6] = {SCR_DISPLAY, SCR_SOUND, SCR_CONNECTION,
                                     SCR_STORAGE, SCR_ABOUT, SCR_STATUS};

/* The values the DISPLAY and SOUND bands offer, and the words they are drawn
 * with. One table each: the SETTINGS summary reads a setting with the same
 * words its own screen does, and the press writes the same number the band
 * drew. Durations are in capitals like every other value on a band. */
static const int DIM_S[3] = {15, 30, 60};
static const int SLEEP_S[3] = {60, 120, 300};
static const char *const SECS_15[3] = {"15 S", "30 S", "60 S"};
static const char *const SECS_60[3] = {"1 MIN", "2 MIN", "5 MIN"};
static const int VOL_LEVEL[3] = {3, 6, 9};
static const char *const VOL_NAMES[3] = {"LOW", "MEDIUM", "HIGH"};

static int nearest_idx(int v, const int *opts) {
  int best = 0, bd = 1 << 30;
  for (int i = 0; i < 3; i++) {
    const int d = v > opts[i] ? v - opts[i] : opts[i] - v;
    if (d < bd) { bd = d; best = i; }
  }
  return best;
}

/*
 * Six rows when the camera has something to say, five when it does not.
 *
 * The conditions used to be a panel at the foot of this screen, and the panel
 * had room for two of them - so a camera with four things wrong showed two and
 * the words "and 2 more", and there was nowhere in the product to read the
 * rest. D4_INTERACTION.md called that out before it was built: the conditions
 * are a list, and a list belongs on a screen.
 */
static int settings_rows(void) { return conditions_count() > 0 ? 6 : 5; }

/*
 * Five rows, each carrying what it is set to.
 *
 * They were five bare names with a chevron at the far right - five doors, and
 * the only way to learn the camera's state was to open all of them and come
 * back. A settings list that shows its values is the state of the machine on
 * one screen, which is what someone opens SETTINGS to find out: is the sound
 * on, is it on the network, how much card is left.
 *
 * Every value is read the same way its own screen reads it. Nothing here
 * paraphrases a setting or keeps a second copy of one - a summary that drifts
 * from the screen it summarises is worse than no summary.
 */
static void settings_summary(int i, char *out, size_t cap) {
  out[0] = 0;
  if (i == 5) {
    /* The worst one, by name. A count on its own ("3 conditions") is a number
     * a person has to open the screen to understand; the title of the worst
     * of them is the thing they would have opened it to read. */
    const cond_t *w = conditions_at(0);
    const int n = conditions_count();
    if (w == NULL) return;
    if (n > 1) snprintf(out, cap, "%s, and %d more", w->title, n - 1);
    else snprintf(out, cap, "%s", w->title);
    return;
  }
  switch (i) {
    case 0: /* Display: the sleep timeout, which is the one that changes behaviour */
      snprintf(out, cap, "%s", SECS_60[nearest_idx(config_int("body.sleepS", 120), SLEEP_S)]);
      break;
    case 1: { /* Sound: off when both families are, else the volume it is set to */
      const bool shut = config_bool("body.sounds.save", true);
      const bool ui = config_bool("body.sounds.ui", true);
      if (!shut && !ui) snprintf(out, cap, "OFF");
      else snprintf(out, cap, "%s", VOL_NAMES[nearest_idx(config_int("shoot.volume", 6), VOL_LEVEL)]);
      break;
    }
    case 2: { /* Connection: the network it is actually on */
      const net_status_t net = *net_status();
      if (net.state == NET_IP_READY && net.ssid[0]) snprintf(out, cap, "%s", net.ssid);
      else snprintf(out, cap, "Not connected");
      break;
    }
    case 3: { /* Storage: what is left, in the words the header chip uses */
      const storage_status_t sd = *sd_status();
      card_words(out, cap, &sd);
      break;
    }
    default: snprintf(out, cap, "%s", KINO_FW_VERSION); break;
  }
}

/*
 * What is wrong with the camera, under what it is set to.
 *
 * This is the third of the screen that was empty grey, and conditions are the
 * right thing to put in it: a list of settings is where someone goes to find
 * out about the body, and the body's own state was the one thing they could
 * not find out there. No new screen, because a screen needs a baked title
 * bitmap and the baker is a Playwright job with a hard-coded path on somebody
 * else's desktop - which is its own finding, and why this is in the space the
 * list already had rather than behind a sixth row.
 *
 * When nothing is wrong it says so. A status area that is blank when all is
 * well is indistinguishable from one that is broken.
 */

/* ------------------------------------------------------------------ */
/* Status                                                              */
/* ------------------------------------------------------------------ */

/**
 * Everything the camera has to say about itself, in one list.
 *
 * This was two lines and the words "and 2 more" at the foot of SETTINGS, on a
 * panel that had room for two conditions however many there were - so a body
 * with four things wrong could not be read anywhere in the product. The chip
 * in the header has always carried the true count; this is where the count
 * goes when you touch it.
 *
 * Each condition gets a row in the list grammar, its severity as the tone of
 * its mark rather than of the whole row: a screen of red cards reads as a
 * camera on fire, and three of these six are notes.
 */
/*
 * The one thing a person can DO on STATUS: ask for the cameras to be measured
 * again. Calibration runs once, on the first photograph, and nothing on the
 * camera could ask for it a second time - a lens knocked, a body reassembled,
 * and the offsets stayed. This clears the stored result; the next photograph
 * measures, as the first one did. Drawn at the foot, and only while there is
 * a result to clear and room under the list for the row.
 */
#define STS_IT_RESTART_CAMS 0
#define STS_IT_REMEASURE 1
/* The actions are framed controls directly under the list: RESTART THE
 * CAMERAS always - half of every support call ends with "turn it off and
 * on", and the camera bank cycle is that for the four lenses - and MEASURE
 * CAMERAS AGAIN under it once there is a measurement to redo. They hung from
 * the foot as bare type, 150 px from the list they belong to. */
#define STS_ACT_H (ROW_H - ROW_GAP)
/* Where the list ends: the last condition row's foot, or the second line of
 * NOTHING TO REPORT. */
static int sts_body_bottom(void) {
  const int n = conditions_count();
  if (n == 0) return UI_H / 2 + GRID + 24; /* K_TYPE_BODY's line */
  return LIST_TOP_DEFAULT + (n < 6 ? n : 6) * ROW_H - ROW_GAP;
}
/* Action k's top edge, or -1 when the list leaves it no room on the page.
 * Draw and hit test both read this. */
static int sts_action_y(int k) {
  const int y = sts_body_bottom() + 2 * GRID + k * ROW_H;
  return y + STS_ACT_H <= UI_H - PAGE_M ? y : -1;
}
static int sts_action_count(void) { return config_bool("body.calibration.done", false) ? 2 : 1; }
static int64_t s_cams_restart_us; /* when RESTART THE CAMERAS was pressed; the banner's clock */
#define CAMS_RESTART_BANNER_US ((int64_t)MOTION_CAMS_RESTART_BANNER_MS * 1000)
/* RESTART THE CAMERAS, from the STATUS row or a dead pane's button: one
 * action, no confirm from either. Both start the boot grace and re-arm the
 * finder's settle clock, so back on SHOOT the panes wait out the boot instead
 * of offering the restart again. Inside the grace nothing is cycled: the
 * draw hides the pane's button then, and this is the fence for the row.
 * Nor while a photograph is being taken: the cycle cuts all four nodes in
 * the middle of their transfers. The draw hides the button then too; this
 * catches a press that beat the repaint, and the row. */
static void cams_restart(void) {
  if (fw_update_busy() || maint_active()) {
    /* A bank cycle mid-update cuts a node in the middle of its flash write. */
    toast("Updating. Keep the camera on.");
    return;
  }
  if (capture_in_flight()) {
    toast("Wait for the photo to save");
    return;
  }
  if (cams_starting()) {
    toast("The cameras are starting");
    return;
  }
  power_cam_bank_cycle();
  s_cams_restart_us = s_cams_boot_us = s_shoot_since_us = esp_timer_get_time();
  audio_done();
}
static void draw_status_action(void) {
  const int n = sts_action_count();
  for (int k = 0; k < n; k++) {
    const int y = sts_action_y(k);
    if (y < 0) continue;
    const bool restart = k == STS_IT_RESTART_CAMS;
    const bool down = s_pressed == k;
    /* The one frame on the screen: the frame is what says press. */
    const uint16_t ink = ctl_face(LIST_X, y, LIST_W, STS_ACT_H, UI_R, down ? CTL_DOWN : CTL_REST, K_GROUND);
    const int tx = LIST_X + INSET_TEXT;
    text(K_TYPE_LABEL, tx, y + 6, restart ? "RESTART THE CAMERAS" : "MEASURE CAMERAS AGAIN", ink);
    text(K_TYPE_BODY, tx, y + 6 + K_TYPE_LABEL->line_h - 4,
         restart ? "Switches the four lenses off and on" : "The next photograph measures them",
         down ? ink : dim_ink(K_INK, K_GROUND));
    if (foc(SCR_STATUS, k)) focus_inset(LIST_X, y, LIST_W, STS_ACT_H, ink);
  }
}

static void draw_status(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_STATUS);

  const int n = conditions_count();
  if (n == 0) {
    /* The screen is reachable from the header chip's own count, so it can be
     * opened at the moment the last condition clears. */
    s_list_top = LIST_TOP_DEFAULT;
    text_mid(K_TYPE_TITLE, UI_W / 2, UI_H / 2 - K_TYPE_TITLE->line_h, "NOTHING TO REPORT", K_INK);
    text_mid(K_TYPE_BODY, UI_W / 2, UI_H / 2 + GRID, "The camera has no complaints.", K_INK_QUIET);
    draw_status_action();
    return;
  }

  const int rows = n < 6 ? n : 6;
  /*
   * From the header, like every other list. Lists used to be centred when
   * they did not fill the page (body_top), which put the first row of POWER
   * and STATUS a third of the way down and the first row of SETTINGS at the
   * top - the same control in a different place on every screen, which is
   * the one thing a thumb cannot learn. A list hangs from the header now,
   * and the room under a short one is room.
   */
  s_list_top = LIST_TOP_DEFAULT;

  for (int i = 0; i < rows; i++) {
    const cond_t *c = conditions_at(i);
    const int y = LIST_Y + i * ROW_H;
    const int h = ROW_H - ROW_GAP;
    /* A reading, not a control: no plate under it. A filled row looked
     * pressable and nothing happened. A hairline to the next one, as
     * between facts. */
    if (i < rows - 1) fill(LIST_X, y + h + ROW_GAP / 2, LIST_W, 1, K_RULE);

    /* The severity twice, in one colour: a bar down the row's edge, which
     * reads across the room, and the word at the right, which reads up
     * close. An alert is not a destination, so no chevron. */
    fill(LIST_X, y + 10, 4, h - 20, sev_ink(c->sev));
    text_right(K_TYPE_CAPTION, LIST_X + LIST_W - INSET_TEXT, y + 12, sev_word(c->sev), sev_ink(c->sev));
    if (c->id == COND_CAMERA_DOWN || c->id == COND_LENS_HOT) {
      /* Which ones: the four cells the SHOOT bar uses, left to right as the
       * lenses are on the body. */
      fm_cell_t st[4];
      for (int k = 0; k < 4; k++) st[k] = (c->mask & (1u << k)) ? FM_LOST : FM_ON;
      const int cell = 12;
      const int mw = 4 * cell + 3 * FM_GAP;
      four_mark(LIST_X + LIST_W - INSET_TEXT - text_w(K_TYPE_CAPTION, sev_word(c->sev)) - 2 * GRID - mw, y + 12, cell,
                st);
    }

    char name[48];
    snprintf(name, sizeof name, "%s", c->title);
    upcase(name);
    const int tx = LIST_X + INSET_TEXT;
    text(K_TYPE_LABEL, tx, y + 6, name, K_INK);
    /* What to do about it, which is the only reason to list a condition at
     * all - a fault a person can do nothing about is a log line. */
    char det[64];
    text_fit(det, sizeof det, K_TYPE_BODY, c->detail, LIST_W - 2 * INSET_TEXT - 70);
    text(K_TYPE_BODY, tx, y + 6 + K_TYPE_LABEL->line_h - 4, det, dim_ink(K_INK, K_GROUND));
  }
  draw_status_action();
}

static void draw_settings(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_SETTINGS);
  const int rows = settings_rows();
  s_list_top = LIST_TOP_DEFAULT;
  draw_list_frame();
  for (int i = 0; i < rows; i++) {
    char v[40];
    settings_summary(i, v, sizeof v);
    draw_row(i, foc(SCR_SETTINGS, i), s_pressed == i, true, SET_ROWS[i],
             v[0] ? v : NULL, true);
  }
}

/* --- Display ------------------------------------------------------ */

/*
 * Four bands, one table.
 *
 * The screen carried two and wrote its geometry and its item arithmetic out
 * twice - once in the draw, once in the hit test, with the band boundaries as
 * bare 3s and 6s in both. Adding two more rows that way is four more places to
 * get an index wrong, so the rows are a table and the draw and the hit test
 * both walk it. A row moved here moves in both.
 *
 * The item indices are the row bases plus the segment, in reading order:
 * 0..2 DIM, 3..5 SLEEP, 6..9 MOTION LIMIT, 10..14 AFTER SHOT, 15..17 CAM IDLE,
 * 18..19 ATTACHED LIGHT. DSP_IT_COUNT is what item_count() returns and what
 * the focus clamp in ui_task bounds against.
 *
 * Six settings on four lines. DIM and SLEEP share the first, half a line
 * each, since #338 gave the second to MOTION LIMIT; CAM IDLE and ATTACHED
 * LIGHT share the fourth, ATTACHED LIGHT at the hand's end. AFTER SHOT and
 * the fourth line stand where they stood. A fifth full line does not fit
 * over the brightness note at the 52 px band floor.
 */
#define DSP_ROWS 6
#define DSP_LINES 4
#define DSP_IT_DIM 0
#define DSP_IT_SLEEP 3
#define DSP_IT_MOTION 6
#define DSP_IT_SHOT 10
#define DSP_IT_IDLE 15
#define DSP_IT_LIGHT 18
#define DSP_IT_COUNT 20

/* Label, band, and the pitch between rows. The brightness note sits under the
 * fourth band, so all five have to fit BODY_Y..UI_H with room to read. */
#define DSP_Y0 (BODY_Y + 12)
/* A group is its legend and, GROUP_LEGEND_H under the legend's top, its
 * band. The pitch leaves DSP_GROUP_GAP between a band's foot and the next
 * legend's line: a legend's capitals stand 6 px over their own band and
 * 16 px under the band before. They stood 9 px over their own and 5 px under
 * the last one's box, so each word read as the caption of the group above.
 * Four groups and the brightness note end at 463 of 480, inside the 16 px
 * page margin. */
#define DSP_BAND_H 52 /* 6.1 mm on this glass; 44 was 5.2 */
#define DSP_GROUP_GAP 14
#define DSP_PITCH (GROUP_LEGEND_H + DSP_BAND_H + DSP_GROUP_GAP)
#define DSP_X (PAGE_M + INSET_TEXT)
#define DSP_W (UI_W - 2 * DSP_X)
#define DSP_LABEL_Y(r) (DSP_Y0 + (r) * DSP_PITCH)
#define DSP_BAND_Y(r) (DSP_LABEL_Y(r) + GROUP_LEGEND_H)
/* The brightness note, a fifth group at the same pitch: its legend line and
 * one BODY line (24 px) where a band would be. The assert and the draw both
 * use this height, so the assert checks what is drawn. */
#define DSP_NOTE_H (GROUP_LEGEND_H + 24)
#define DSP_NOTE_Y DSP_LABEL_Y(DSP_LINES)
/* A half line: two bands GRID * 2 apart across DSP_W. */
#define DSP_HALF_GAP (2 * GRID)
#define DSP_HALF_W ((DSP_W - DSP_HALF_GAP) / 2)

_Static_assert(DSP_GROUP_GAP > GROUP_LEGEND_H - 14,
               "a DISPLAY legend is nearer the band above it than its own");
_Static_assert(DSP_NOTE_Y + DSP_NOTE_H <= UI_H - PAGE_M, "the DISPLAY note runs off the page");

/* DIM_S, SLEEP_S and their names sit with SET_ROWS, where the SETTINGS
 * summary reads them too. */

/* shoot.displayAfterShotS, including the -1 that means HOLD - the result
 * screen stays until it is acknowledged. Written as the contract's own values
 * so the row and the setting cannot drift apart. */
static const int SHOT_S[5] = {0, 1, 2, 3, -1};
static const char *const SHOT_NAMES[5] = {"OFF", "1 S", "2 S", "3 S", "HOLD"};

/* shoot.attachedLight: a light on the body that covers the shutter key. ON
 * puts a SHOOT button on the finder. Stored as a bool; 0 and 1 here. */
static const int LIGHT_V[2] = {0, 1};
static const char *const LIGHT_NAMES[2] = {"OFF", "ON"};

/* body.camIdleTimeoutS: how long before the camera bank is powered down.
 * 0 is NEVER, which is the contract's own encoding, not a sentinel invented
 * here - so NEVER is a value like the other two and not a missing setting. */
static const int IDLE_S[3] = {60, 300, 0};
static const char *const IDLE_NAMES[3] = {"1 MIN", "5 MIN", "NEVER"};

/* body.shutterMaxMs (#332): the longest exposure a photograph may take, in
 * ms, 0 for no limit. The lens trades the rest into gain, so a shorter one
 * stops a moving guest and gives a darker picture in a dim room. The values
 * are halvings of the 157 ms a dark room meters to, because halving is what
 * the lens does: 80, 40 and 20 ms are where its exposure lands. Drawn as the
 * shutter fractions a camera prints. */
static const int MOTION_MS[4] = {0, 80, 40, 20};
static const char *const MOTION_NAMES[4] = {"OFF", "1/12 S", "1/25 S", "1/50 S"};

static const struct {
  const char *label;
  const char *const *names;
  const int *values;
  int count;
  int base;
  int line; /* which of the DSP_LINES lines the band is on */
  int half; /* 0 the full line, 1 the far half, 2 the hand's half */
} DSP_ROW[DSP_ROWS] = {
    {"DIM AFTER", SECS_15, DIM_S, 3, DSP_IT_DIM, 0, 1},
    {"SLEEP AFTER", SECS_60, SLEEP_S, 3, DSP_IT_SLEEP, 0, 2},
    {"MOTION LIMIT", MOTION_NAMES, MOTION_MS, 4, DSP_IT_MOTION, 1, 0},
    {"AFTER SHOT", SHOT_NAMES, SHOT_S, 5, DSP_IT_SHOT, 2, 0},
    {"LENSES OFF AFTER", IDLE_NAMES, IDLE_S, 3, DSP_IT_IDLE, 3, 1},
    {"ATTACHED LIGHT", LIGHT_NAMES, LIGHT_V, 2, DSP_IT_LIGHT, 3, 2},
};

/* Band r's left edge and width. The draw and the hit test both read these. */
static int dsp_band_x(int r) {
  if (DSP_ROW[r].half == 0) return DSP_X;
  const bool hand_right = (DSP_ROW[r].half == 2) == s_right_hand;
  return hand_right ? DSP_X + DSP_W - DSP_HALF_W : DSP_X;
}
static int dsp_band_w(int r) { return DSP_ROW[r].half == 0 ? DSP_W : DSP_HALF_W; }

/* Exact match, not nearest.
 *
 * nearest_idx() is right for a duration: 45 s stored by a host is honestly
 * shown as the 60 s segment. It is wrong for these two, where the values are
 * not a scale - -1 is further from 3 than 0 is, arithmetically, and 0 means
 * NEVER rather than "the shortest timeout". A value the row does not carry
 * lights nothing, which is what an unrecognised setting should look like. */
static int exact_idx(int v, const int *opts, int count) {
  for (int i = 0; i < count; i++)
    if (opts[i] == v) return i;
  return -1;
}

static int dsp_selected(int row) {
  switch (row) {
    case 0: return nearest_idx(config_int("body.autoDimS", 30), DIM_S);
    case 1: return nearest_idx(config_int("body.sleepS", 120), SLEEP_S);
    /* Exact: a limit a host set that the band does not carry lights nothing. */
    case 2: return exact_idx(config_int("body.shutterMaxMs", 0), MOTION_MS, 4);
    case 3: return exact_idx(config_int("shoot.displayAfterShotS", 2), SHOT_S, 5);
    case 4: return exact_idx(config_int("body.camIdleTimeoutS", 300), IDLE_S, 3);
    default: return config_bool("shoot.attachedLight", false) ? 1 : 0;
  }
}

static void draw_display(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_DISPLAY);

  const int f0 = s_focus_shown ? s_focus[SCR_DISPLAY] : -1;
  for (int r = 0; r < DSP_ROWS; r++) {
    /* Each band under its own word, on the band's left edge. */
    const int bx = dsp_band_x(r), ln = DSP_ROW[r].line;
    text(K_TYPE_CAPTION, bx, DSP_LABEL_Y(ln), DSP_ROW[r].label, K_INK);
    draw_segments(bx, DSP_BAND_Y(ln), dsp_band_w(r), DSP_BAND_H, DSP_ROW[r].names, DSP_ROW[r].count,
                  dsp_selected(r), band_rel(s_pressed, DSP_ROW[r].base, DSP_ROW[r].count),
                  band_rel(f0, DSP_ROW[r].base, DSP_ROW[r].count));
  }

  /* The backlight is a plain GPIO, on or off. A brightness control here would
   * be a slider that moves and changes nothing, so it is greyed-out text on
   * the dialog face - which is exactly how 1998 said "this does not apply".
   * GET_CAPABILITIES says the same thing to Studio as brightnessControl.
   *
   * A group like the four live rows, because it is the fifth setting on this
   * screen and not a footnote about the other four: a legend, and one grey
   * sentence where a band would be, which says there is nothing here to
   * press. */
  const int ny = DSP_NOTE_Y;
  /* One line, inside the safe area: what the backlight cannot do, and the
   * two things about it a person has to know. */
  text(K_TYPE_CAPTION, DSP_X, ny, "BRIGHTNESS AND POWER", K_INK_QUIET);
  text(K_TYPE_BODY, DSP_X, ny + GROUP_LEGEND_H,
       "On or off, not dimmable. Tap the screen to wake. Hold the slide to switch off.",
       K_INK_QUIET);
}

/* --- Sound -------------------------------------------------------- */

/* The five sounds audio.c synthesises, then whatever clips are on the card.
 * The ids are the wire values of shoot.shutterSound; the names are what the
 * row shows. The two lists are separate because a built-in cannot be deleted
 * and a clip cannot be compiled in. */
static const char *const SND_BUILTIN_ID[5] = {"click", "cheap-digi", "tiny-beep", "mechanical",
                                              "silent"};
static const char *const SND_BUILTIN_NAME[5] = {"CLICK", "CHEAP DIGI", "TINY BEEP", "MECHANICAL",
                                                "SILENT"};
#define SND_BUILTINS 5

static int snd_count(void) { return SND_BUILTINS + kdp_sounds_count(); }

/**
 * Clip `index` in the picker's flat order: the five built-ins, then the card's.
 *
 * `id` and `name` may each be NULL, which is what kdp_recipes_name() has always
 * documented and this did not honour - it passed both straight to snprintf and
 * then called upcase() on `name` unconditionally. A caller wanting only the id
 * segfaulted on the first CUSTOM clip, and there was no such caller until
 * snd_position() below, which is how the preview found it: the harness renders
 * with two fake card clips, so the crash was immediate and total rather than
 * latent on a card nobody had.
 */
static bool snd_at(int index, char *id, size_t id_cap, char *name, size_t name_cap) {
  if (id != NULL && id_cap > 0) id[0] = '\0';
  if (name != NULL && name_cap > 0) name[0] = '\0';
  if (index < 0) return false;
  if (index < SND_BUILTINS) {
    if (id != NULL && id_cap > 0) snprintf(id, id_cap, "%s", SND_BUILTIN_ID[index]);
    if (name != NULL && name_cap > 0) snprintf(name, name_cap, "%s", SND_BUILTIN_NAME[index]);
    return true;
  }
  if (!kdp_sounds_info(index - SND_BUILTINS, id, id_cap, name, name_cap)) return false;
  if (name != NULL && name_cap > 0) upcase(name);
  return true;
}

static void snd_display(char *out, size_t cap) {
  char cur[KDP_SOUND_ID_MAX];
  config_str_copy("shoot.shutterSound", cur, sizeof cur);
  for (int i = 0, n = snd_count(); i < n; i++) {
    char id[KDP_SOUND_ID_MAX], name[KDP_SOUND_NAME_MAX];
    if (snd_at(i, id, sizeof id, name, sizeof name) && strcmp(id, cur) == 0) {
      snprintf(out, cap, "%s", name);
      return;
    }
  }
  /* A clip named in the config that is no longer on the card. Its id, for the
   * same reason the LOOK picker shows an unknown look's id. */
  snprintf(out, cap, "%s", cur[0] ? cur : SND_BUILTIN_NAME[0]);
  upcase(out);
}

/**
 * Where the selected clip sits in the list, as "3 / 7". Empty when the config
 * names a clip the camera does not have, for the same reason look_position()
 * is: a position in a list you are not in is a number that means nothing.
 *
 * The same treatment as the LOOK picker, because it is the same control with
 * the same complaint - cycling one at a time with no idea how long the list is.
 */
static void snd_position(char *out, size_t cap) {
  out[0] = '\0';
  char cur[KDP_SOUND_ID_MAX];
  config_str_copy("shoot.shutterSound", cur, sizeof cur);
  for (int i = 0, n = snd_count(); i < n; i++) {
    char id[KDP_SOUND_ID_MAX];
    if (snd_at(i, id, sizeof id, NULL, 0) && strcmp(id, cur) == 0) {
      snprintf(out, cap, "%d / %d", i + 1, n);
      return;
    }
  }
}

static void snd_step(int delta) {
  const int n = snd_count();
  char cur[KDP_SOUND_ID_MAX];
  config_str_copy("shoot.shutterSound", cur, sizeof cur);

  int at = -1;
  for (int i = 0; i < n; i++) {
    char id[KDP_SOUND_ID_MAX], name[KDP_SOUND_NAME_MAX];
    if (snd_at(i, id, sizeof id, name, sizeof name) && strcmp(id, cur) == 0) {
      at = i;
      break;
    }
  }
  const int next = at < 0 ? (delta > 0 ? 0 : n - 1) : (((at + delta) % n) + n) % n;

  char id[KDP_SOUND_ID_MAX], name[KDP_SOUND_NAME_MAX];
  if (!snd_at(next, id, sizeof id, name, sizeof name)) return;
  cfg_set_str("shoot.shutterSound", id);
  /* Played, not described. Choosing a shutter sound off a list of names is
   * choosing blind, and this is the one control on the camera whose whole
   * subject is what it sounds like. */
  audio_shutter();
  toast(name);
}

/* Item ranges: the shutter-sound picker 0..1, the two toggles 2 and 3,
 * volume 4..6. */
#define SN_IT_PREV 0
#define SN_IT_NEXT 1
#define SN_IT_SHUTTER 2
#define SN_IT_BUTTON 3
#define SN_IT_VOL 4
#define SN_IT_COUNT 7

#define SN_BTN BTN_SQ /* 6.1 mm on this glass */
#define SN_VOL_H 52 /* the volume band, at the same floor as DISPLAY's */
/* The picker row's face: its buttons 6 px clear of the row above and of its
 * own rule. In a 56 px face their frame sat 2 px over the rule. */
#define SN_PICK_PAD 6
#define SN_PICK_H (SN_BTN + 2 * SN_PICK_PAD)
/* Row i's top: the picker row, then the two switch rows at the list pitch. */
#define SN_ROW_Y(i) (LIST_Y + ((i) > 0 ? SN_PICK_H + ROW_GAP + ((i) - 1) * ROW_H : 0))

/* The picker pair at the hand's end of its row, PREV left of NEXT for both
 * hands, as LOOK's. Its far edge is INSET_TEXT in from the page margin: the
 * one edge the switches and the volume band end on too. */
static int sn_pair_inner_x(void) { return from_hand(PAGE_M + INSET_TEXT, SN_BTN); }
static int sn_pair_outer_x(void) { return from_hand(PAGE_M + INSET_TEXT + SN_BTN + PAIR_GAP, SN_BTN); }
static int sn_next_x(void) { return s_right_hand ? sn_pair_inner_x() : sn_pair_outer_x(); }
static int sn_prev_x(void) { return s_right_hand ? sn_pair_outer_x() : sn_pair_inner_x(); }
static int sn_btn_y(void) { return SN_ROW_Y(0) + SN_PICK_PAD; }
/* Where the picker row's words run: from the type edge to the pair, or for
 * the left hand from past the pair to the type's far edge. */
static int sn_pick_text_x(void) {
  return s_right_hand ? LIST_X + INSET_TEXT : sn_pair_outer_x() + SN_BTN + 3 * GRID;
}
static int sn_pick_text_w(void) {
  return (s_right_hand ? sn_pair_outer_x() - 2 * GRID : LIST_X + LIST_W - INSET_TEXT) - sn_pick_text_x();
}
/* The VOLUME band. The group starts at sn_vol_y(), the three segments sit
 * 24 px into it, and the draw and the hit test both read them from here - the
 * convention the picker buttons above already keep, and the one this band
 * skipped. */
#define SN_VOL_X (LIST_X + INSET_TEXT) /* on the VOLUME legend's edge, as DISPLAY's bands are */
#define SN_VOL_W (LIST_W - 2 * INSET_TEXT)
static int sn_vol_y(void) { return SN_ROW_Y(3) + 18; }
static int sn_vol_band_y(void) { return sn_vol_y() + 24; }
static int sn_vol_seg_w(void) { return SN_VOL_W / 3; }
static int sn_vol_seg_x(int i) { return SN_VOL_X + i * sn_vol_seg_w(); }

static void draw_sound(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_SOUND);
  /* Three rows, the volume group below them, and two lines of note. */
  s_list_top = LIST_TOP_DEFAULT;

  const bool shut = config_bool("body.sounds.save", true);
  const bool ui = config_bool("body.sounds.ui", true);

  draw_list_frame();

  /* Which sound the shutter makes, above the two rows that decide whether a
   * sound is made at all. Those two used to be titled "Shutter sound" and
   * "Button sound", which now collides with the picker - they are renamed to
   * what they actually do, which is switch a sound on and off. */
  /*
   * The clip is the row's VALUE, not a second thing laid over the row.
   *
   * The two picker buttons used to sit at the row's vertical centre with the
   * clip name right-aligned beside them, which worked while a row was one
   * line with nothing in the middle of it. A row is two lines now - a name
   * and what it is set to - so the buttons were drawn straight through the
   * word SHUTTER SOUND. The row already has a place for the clip; it goes
   * there, and the buttons take the right-hand end that the chevron would
   * have had.
   */
  char clip[KDP_SOUND_NAME_MAX + 32];
  {
    char name[KDP_SOUND_NAME_MAX];
    snd_display(name, sizeof name);
    char pos[24];
    snd_position(pos, sizeof pos);
    if (pos[0] != '\0') snprintf(clip, sizeof clip, "%s   %s", name, pos);
    else snprintf(clip, sizeof clip, "%s", name);
  }
  /* No index on this screen's rows: none of them is a destination, and the
   * number made a second type edge. The picker row is drawn here, not by
   * draw_row(): it is taller, and its words give way to the pair. */
  {
    const int py = SN_ROW_Y(0), tx = sn_pick_text_x();
    fill(0, py + SN_PICK_H, UI_W, 2, K_INK);
    const int ty = py + (SN_PICK_H - (K_TYPE_LABEL->line_h - 4 + K_TYPE_BODY->line_h)) / 2;
    text(K_TYPE_LABEL, tx, ty, "SHUTTER SOUND", K_INK);
    const ui_font_t *vf = text_face(K_TYPE_BODY, clip);
    char v[KDP_SOUND_NAME_MAX + 32];
    text_fit(v, sizeof v, vf, clip, sn_pick_text_w());
    text(vf, tx, ty + K_TYPE_LABEL->line_h - 4 + K_TYPE_BODY->ascent - vf->ascent, v, dim_ink(K_INK, K_GROUND));
  }
  {
    const int by = sn_btn_y(), nx = sn_next_x(), px = sn_prev_x();
    const bool pd = s_pressed == SN_IT_PREV, nd = s_pressed == SN_IT_NEXT;
    picker_pair(px, nx, by, UI_R, K_GROUND, true, pd, nd);
    if (foc(SCR_SOUND, SN_IT_PREV)) focus_inset(px, by, SN_BTN, SN_BTN, K_INK);
    if (foc(SCR_SOUND, SN_IT_NEXT)) focus_inset(nx, by, SN_BTN, SN_BTN, K_INK);
  }

  draw_row_at(LIST_X, LIST_W, SN_ROW_Y(1), ROW_H - ROW_GAP, 1, false, foc(SCR_SOUND, SN_IT_SHUTTER),
              s_pressed == SN_IT_SHUTTER, true, "Play shutter sound", NULL, false);
  draw_toggle(LIST_X + LIST_W - INSET_TEXT - 52, SN_ROW_Y(1) + (ROW_H - ROW_GAP - 28) / 2, shut, false);
  draw_row_at(LIST_X, LIST_W, SN_ROW_Y(2), ROW_H - ROW_GAP, 2, false, foc(SCR_SOUND, SN_IT_BUTTON),
              s_pressed == SN_IT_BUTTON, true, "Play button sound", NULL, false);
  draw_toggle(LIST_X + LIST_W - INSET_TEXT - 52, SN_ROW_Y(2) + (ROW_H - ROW_GAP - 28) / 2, ui, false);

  const int y = sn_vol_y();
  /* The same treatment as DISPLAY's bands: the legend on the band's left
   * edge, GROUP_LEGEND_H over it, and the band's own frame the only one. */
  text(K_TYPE_CAPTION, SN_VOL_X, sn_vol_band_y() - GROUP_LEGEND_H, "VOLUME", K_INK);
  draw_segments(SN_VOL_X, sn_vol_band_y(), SN_VOL_W, SN_VOL_H, VOL_NAMES, 3,
                nearest_idx(config_int("shoot.volume", 6), VOL_LEVEL), band_rel(s_pressed, SN_IT_VOL, 3),
                band_rel(s_focus_shown ? s_focus[SCR_SOUND] : -1, SN_IT_VOL, 3));

  /*
   * The 155 px below the volume band.
   *
   * Two things the screen had no way to say. First, where the list the picker
   * cycles comes from: five built-ins are compiled in and the rest are on the
   * card, so a picker that gains three entries after a card swap is explained
   * rather than mysterious, and a picker with none of them says the card is
   * why. Second, and more important, whether the audio hardware came up at
   * all - this screen offered a volume band and two toggles without ever
   * consulting audio_ready(), so on a body whose I2S did not start it was three
   * live-looking controls over silence.
   *
   * Below the volume band on purpose: the band is hit-tested at
   * sn_vol_band_y() for SN_VOL_H, so everything here is clear of the only
   * touch targets on the lower half of the screen.
   */
  const int ny = y + 24 + SN_VOL_H + 30;
  char line[72];

  if (!audio_ready()) {
    /* Named as hardware, not as a setting. "Muted" would read as something a
     * user did and can undo from this screen, and it is not. */
    text(K_TYPE_BODY_L, SN_VOL_X, ny, "No audio output on this body", K_INK);
    text(K_TYPE_BODY, SN_VOL_X, ny + 30,
         "The settings above are stored, and nothing plays until the amplifier starts.",
         K_INK_QUIET);
    return;
  }

  const int custom = kdp_sounds_count();
  if (custom > 0) {
    snprintf(line, sizeof line, "%d built-in sounds, and %d clip%s from the card.", SND_BUILTINS,
             custom, custom == 1 ? "" : "s");
  } else {
    snprintf(line, sizeof line, "%d built-in sounds. No clips on the card.", SND_BUILTINS);
  }
  /* On the rows' type edge, with VOLUME and the band: the page has one left
   * edge. At PAGE_M they were 18 px left of every word above them. */
  text(K_TYPE_BODY, SN_VOL_X, ny, line, K_INK_QUIET);
  text(K_TYPE_BODY, SN_VOL_X, ny + 20, "Upload your own in Studio over USB-C.", K_INK_QUIET);
}
