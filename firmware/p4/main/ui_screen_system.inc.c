/* ui.c, part: CONNECTION, STORAGE, ABOUT, POWER. Included by ui.c only. */

/* --- Connection --------------------------------------------------- */

/*
 * The radio's real state, not "Not fitted".
 *
 * "Not fitted" was wrong twice over: the ESP32-C6 IS on the Guition module,
 * and what is missing is the P4's route to it, which is a wiring question
 * rather than an absent part. A user reading "Not fitted" goes looking for a
 * component to add. So the screen reports the two facts separately - the chip
 * is there, and the firmware cannot reach it - the same way the capabilities
 * split `flashControl` from `flashHardware`.
 *
 * Every value comes from net_link, so this screen becomes correct on its own
 * once the transport lands. Nothing here is hard-coded to the V1 state.
 */
#define CN_IT_TZ_MINUS 0
#define CN_IT_TZ_PLUS 1
#define CN_IT_WIFI 2 /* the button that opens WI-FI (#312) */
#define CN_IT_COUNT 3
/*
 * The stack, computed from the top: six facts at 42 px, a 16 px gap, the
 * TIME ZONE band with its two 52 px buttons, 8 px, and the one-line note.
 * The facts are 42 px, under the 52 px floor, because a fact is not a
 * target; the two buttons are, and they are 64 x 52. A row added above
 * moves everything below it and the assert says when the note no longer
 * fits the page.
 */
#define CN_FACTS 6
/* The one fact table not at FACT_PITCH (UI-14). Six rows at 46 fit today;
 * with the MAO row ODD-17 adds above them they do not, and a pitch that
 * changes when a row arrives is two layouts. Facts are not targets. */
#define CN_PITCH 42
#define CN_TZ_Y (LIST_TOP_DEFAULT + CN_FACTS * CN_PITCH + 2 * GRID)
#define CN_TZ_H 52
#define CN_TZ_BTN 64
#define CN_NOTE_Y (CN_TZ_Y + CN_TZ_H + GRID)
#define CN_NOTE_H 24 /* K_TYPE_BODY's line; the renderer's safe-area audit checks the drawn box */
_Static_assert(CN_NOTE_Y + CN_NOTE_H <= UI_H - PAGE_M, "the CONNECTION note runs off the page");
/* With a radio the note's place is a button, the page's full width: the way
 * into WI-FI (#312). Whether it was drawn, for the hit test. */
#define CN_WIFI_H 52
_Static_assert(CN_NOTE_Y + CN_WIFI_H <= UI_H - PAGE_M, "the WI-FI button runs off the page");
static bool s_cn_wifi;
/* The zone pair at the hand's end of its band, - left of + for both hands,
 * PAIR_GAP between. They sat one at each far edge, whichever hand. */
static int cn_tz_inner_x(void) { return from_hand(PAGE_M, CN_TZ_BTN); }
static int cn_tz_outer_x(void) { return from_hand(PAGE_M + CN_TZ_BTN + PAIR_GAP, CN_TZ_BTN); }
static int cn_tz_plus_x(void) { return s_right_hand ? cn_tz_inner_x() : cn_tz_outer_x(); }
static int cn_tz_minus_x(void) { return s_right_hand ? cn_tz_outer_x() : cn_tz_inner_x(); }

/*
 * How many networks are saved, as wifi_saved_refresh() last read it. The count
 * is NVS reads, and NVS waits behind any other task's NVS write: not in a draw
 * (#248). Read when CONNECTION is opened and on the conditions' two-second
 * clock, so a network Studio saves shows within two seconds. PSRAM.
 */
static EXT_RAM_BSS_ATTR unsigned s_wifi_saved;
static void wifi_saved_refresh(void) {
  assert(!s_in_render && "NVS read inside a draw");
  s_wifi_saved = (unsigned)wifi_creds_count();
}

static void draw_connection(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_CONNECTION);
  /* Six facts, the zone band and the line under them, from the header. */
  s_list_top = LIST_TOP_DEFAULT;

  const net_status_t net = *net_status();

  /* Radio: whether it is there and works, in one word a person can act on.
   * The chip's name and "Not routed" went to the log and KDP: the person
   * holding the camera cannot route anything. */
  const char *radio;
  if (!net.radio_fitted) radio = "None";
  else {
    switch (net.state) {
      case NET_C6_NOT_ROUTED: radio = "Not working"; break;
      case NET_C6_ABSENT: radio = "Not answering"; break;
      case NET_C6_BOOTING: radio = "Starting"; break;
      case NET_ERROR: radio = "Not working"; break;
      default: radio = "Ready"; break; /* LINK_READY and anything past it */
    }
  }

  /* Signal: three words, not dBm. -60 and better is a strong link, under
   * -72 a weak one. Only on a network. */
  const char *signal = "-";
  if (net.state == NET_IP_READY) signal = net.rssi >= -60 ? "STRONG" : net.rssi >= -72 ? "OK" : "WEAK";

  /* Wi-Fi: the SSID and signal when there is one, and otherwise a state a
   * user can act on. Association without an address says "Getting address"
   * rather than "Connected" - claiming connected there is how a camera
   * insists it is online while nothing resolves. */
  char wifi[64];
  switch (net.state) {
    case NET_IP_READY:
      /* The network's name. Channel and dBm stay in KDP: SIGNAL says how
       * good the link is in words. */
      snprintf(wifi, sizeof wifi, "%s", net.ssid);
      break;
    case NET_WIFI_ASSOCIATED:
    case NET_IP_WAIT:
      snprintf(wifi, sizeof wifi, "Getting address");
      break;
    case NET_WIFI_CONNECTING:
      snprintf(wifi, sizeof wifi, "Connecting");
      break;
    case NET_WIFI_SCANNING:
      snprintf(wifi, sizeof wifi, "Scanning");
      break;
    case NET_WIFI_IDLE:
      /* The one failure a person fixes on this screen's own button. */
      snprintf(wifi, sizeof wifi, "%s", net.reason == NET_REASON_AUTH_FAILED ? "Wrong password" : "Disconnected");
      break;
    default:
      /* No radio route: the honest word is unavailable, not disconnected.
       * "Disconnected" implies a connection is available to make. */
      snprintf(wifi, sizeof wifi, "Unavailable");
      break;
  }

  char saved[16];
  snprintf(saved, sizeof saved, "%u", s_wifi_saved);

  /*
   * Six readings at a 42 px pitch.
   *
   * The address in particular is the first thing anyone asks at a bench,
   * and "Online" without one is the state this firmware is careful
   * everywhere else NOT to claim. The coprocessor's firmware version had a
   * row and it read "-" on every body: no version exchange happens on this
   * one, so the row said nothing and is gone.
   *
   * The tighter pitch is legitimate HERE: a fact is not a target. The two
   * TIME ZONE buttons under the facts are, and they are 52 px tall.
   */
  const char *addr = net.ip[0] != '\0' ? net.ip : "-";
  const struct {
    const char *title;
    const char *value;
    bool enabled;
  } ROWS[] = {
      {"Radio", radio, net.radio_fitted},
      {"Wi-Fi", wifi, net.radio_routed},
      {"Signal", signal, net.state == NET_IP_READY},
      {"Address", addr, net.ip[0] != '\0'},
      {"Saved networks", saved, true},
      /* KDP traffic in the last 5 s, so the row names the talker, not the
       * port: a charger on the same socket is not "Connected". */
      {"Studio", usb_attached() ? "Connected" : "Not connected", true},
  };
  _Static_assert(sizeof ROWS / sizeof ROWS[0] == CN_FACTS, "CN_FACTS counts the rows drawn");
  const int n = CN_FACTS;
  const int pitch = CN_PITCH;

  fill(0, BODY_Y, UI_W, UI_H - BODY_Y, K_FACE);
  for (int i = 0; i < n; i++) {
    fact_row(LIST_X, LIST_W, LIST_Y + i * pitch, pitch, ROWS[i].title, ROWS[i].value,
             ROWS[i].enabled, i == n - 1);
  }

  /* Under the zone band: with no radio to use, one line that says which of
   * the two things is wrong; with one, the button into WI-FI. The line read
   * "Set up Wi-Fi in Studio over USB-C." until the owner asked for the camera
   * to join by itself (#312). */
  const int y = CN_NOTE_Y;
  if (!net.radio_fitted) {
    text(K_TYPE_BODY, PAGE_M, y, "No radio on this body. Photos leave over USB-C.", K_INK_QUIET);
  } else if (!net.radio_routed) {
    text(K_TYPE_BODY, PAGE_M, y, "The radio is not working. Photos leave over USB-C.", K_INK_QUIET);
  } else {
    btn_text(LIST_X, y, LIST_W, CN_WIFI_H, s_pressed == CN_IT_WIFI ? CTL_DOWN : CTL_REST, K_GROUND,
             net.state == NET_IP_READY ? "CHANGE WI-FI NETWORK" : "CHOOSE A WI-FI NETWORK", ICON_N);
  }
  s_cn_wifi = net.radio_fitted && net.radio_routed;

  /* The zone the clock prints with. SNTP gives UTC and nothing else, and a
   * body that never met Studio dated every photograph an ocean away; two
   * buttons in half-hour steps is the whole of what a person needs. */
  {
    const int off = clock_offset_min();
    char zone[32];
    snprintf(zone, sizeof zone, "TIME ZONE   UTC%c%02d:%02d", off < 0 ? '-' : '+', abs(off) / 60,
             abs(off) % 60);
    /* Framed like every other button, inverted under a finger. */
    const int mx = cn_tz_minus_x(), px = cn_tz_plus_x();
    const int gy = CN_TZ_Y + (CN_TZ_H - K_TYPE_BODY_L->line_h) / 2;
    const uint16_t mi = ctl_face(mx, CN_TZ_Y, CN_TZ_BTN, CN_TZ_H, UI_R,
                                 s_pressed == CN_IT_TZ_MINUS ? CTL_DOWN : CTL_REST, K_GROUND);
    text_mid(K_TYPE_BODY_L, mx + CN_TZ_BTN / 2, gy, "-", mi);
    const uint16_t pi = ctl_face(px, CN_TZ_Y, CN_TZ_BTN, CN_TZ_H, UI_R,
                                 s_pressed == CN_IT_TZ_PLUS ? CTL_DOWN : CTL_REST, K_GROUND);
    text_mid(K_TYPE_BODY_L, px + CN_TZ_BTN / 2, gy, "+", pi);
    /* The reading on the far side, on the facts' own edge. */
    const int zy = CN_TZ_Y + (CN_TZ_H - K_TYPE_CAPTION->line_h) / 2;
    const uint16_t zi = clock_offset_known() ? K_INK : K_INK_QUIET;
    if (s_right_hand) text(K_TYPE_CAPTION, LIST_X, zy, zone, zi);
    else text_right(K_TYPE_CAPTION, LIST_X + LIST_W, zy, zone, zi);
  }
}

/* --- Storage ------------------------------------------------------ */

/* The two live rows on the storage screen, in the order they are drawn. DELETE
 * ALL PHOTOS is above FORMAT CARD because it is the one someone actually
 * wants: it clears the pictures and leaves the sounds, the looks, the config
 * and the upload queue alone, where FORMAT takes everything. */
#define ST_IT_DELETE_ALL 0
#define ST_IT_FORMAT 1
#define ST_IT_COUNT 2

/*
 * Three facts, the gauge with its two readings under them, then the two rows
 * that act. The facts and the gauge are one group - what the card is and how
 * full it is - and the actions are another; the gauge used to sit under the
 * action rows, 150 px from the numbers it illustrated.
 */
#define ST_FACT_H FACT_PITCH
#define ST_GAUGE_H 18     /* the capacity bar */
#define ST_READ_GAP GRID  /* gauge to its two readings */
#define ST_READ_H 24      /* K_TYPE_BODY's line, which _Static_assert cannot read */
#define ST_GAUGE_Y_AT(top) ((top) + 3 * ST_FACT_H + 2 * GRID)
#define ST_ACT_Y_AT(top, i) \
  (ST_GAUGE_Y_AT(top) + ST_GAUGE_H + ST_READ_GAP + ST_READ_H + 3 * GRID + (i) * ROW_H)
#define ST_GAUGE_Y ST_GAUGE_Y_AT(LIST_Y)
/* The action rows, from the readings' baseline down. Draw and hit test both
 * read this. */
#define ST_ACT_Y(i) ST_ACT_Y_AT(LIST_Y, i)
/* One edge for the page: the facts, the gauge and the lines under it start
 * where the two rows' words do, LIST_X + INSET_TEXT, and end as far in on
 * the right. They were at the page margin, 18 px left of the rows. */
#define ST_X (LIST_X + INSET_TEXT)
#define ST_W (LIST_W - 2 * INSET_TEXT)
_Static_assert(ST_ACT_Y_AT(LIST_TOP_DEFAULT, ST_IT_COUNT - 1) + ROW_H - ROW_GAP <= UI_H - PAGE_M,
               "the STORAGE action rows run off the page");

static void draw_storage(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_STORAGE);
  /*
   * Five rows, then the gauge and its two readings.
   *
   * The three gaps and the gauge height are named because their sum is the
   * only thing keeping the last line off the bottom of the panel, and for a
   * while it was not keeping it off: 320 of rows plus 28 + 26 + 8 + 24 is
   * 406 px of content in a 401 px body, so body_top() gave up on centring,
   * pinned the list to the top, and the two readings ended 1 px past the
   * bottom edge with their descenders in the bezel. Nobody saw it on a
   * screenshot - a clipped descender looks like a font - and the renderer's
   * safe-area audit is what found it.
   *
   * The 5 px came off the gauge and the gaps rather than off the margin: the
   * bar is a capacity ratio, and 18 px reads that as well as 26 did while
   * sitting closer to the rhythm of the rows above it.
   */
  /* This list fills the body, so body_top() always pinned it here anyway; the
   * renderer's safe-area audit is what guards the last line. */
  s_list_top = LIST_TOP_DEFAULT;

  const storage_status_t sd = *sd_status();
  char freeb[24], capb[24], cnt[16];
  human_bytes(freeb, sizeof freeb, sd.free_bytes);
  human_bytes(capb, sizeof capb, sd.capacity_bytes);
  /*
   * The card's own count, not the gallery screen's.
   *
   * gallery_total() is how many captures the gallery LIST holds, capped at
   * MAX_SCAN (240) and zero until the first walk has published. On a card of
   * hundreds it under-reports, and before the walk it reads 0 - which is what
   * put "0" on this row over a card holding a thousand photographs and, worse,
   * disabled Delete All along with it. storage_media_count_cached() counts
   * capture directories holding a committed META.JSON, exhaustively, and
   * remembers the answer so this draw path pays nothing.
   */
  /*
   * From the gallery's index, not a card walk.
   *
   * storage_media_count_cached() walks the card, and calling it from this draw
   * path was the 0.4.39 regression: every shutter invalidates the count, so on
   * a 1,325-directory card the walk ran on every redraw holding the card lock
   * and grouped captures went from 4 s to 75 s. The index answers from RAM.
   * The storage counter remains for reconciliation and recovery.
   */
  const int media = gallery_media_count();
  if (media < 0) snprintf(cnt, sizeof cnt, "-");
  else snprintf(cnt, sizeof cnt, "%d", media);

  /* While the wipe runs, the Photos row counts down instead of the label
   * saying nothing for the minute a card of 500 captures takes. One line, in
   * the row that owns the number, because the alternative is a progress dialog
   * that has to be dismissed before the camera is usable again. */
  char busy[24] = "";
  if (gallery_deleting()) {
    int done = 0, total = 0;
    gallery_delete_progress(&done, &total);
    snprintf(busy, sizeof busy, "DELETING %d OF %d", done, total);
  }
  const bool wiping = busy[0] != '\0';

  draw_list_frame();
  /* A card in the slot that did not mount is not "None": the chip over it
   * says CARD UNREADABLE. */
  fact_row(ST_X, ST_W, LIST_Y, ST_FACT_H, "Card",
           sd.mounted ? capb : sd.present ? "Unreadable" : "None", true, false);
  /* Low space is said where the number is, not discovered at a failed
   * shutter. 512 MB is about 650 four-camera captures at the bench median of
   * 0.77 MB per capture; below it the row appends LOW. */
  char freerow[40];
  const bool low = sd.mounted && sd.free_bytes < (512ull << 20);
  snprintf(freerow, sizeof freerow, "%s%s", sd.mounted ? freeb : "-", low ? "  LOW" : "");
  fact_row(ST_X, ST_W, LIST_Y + ST_FACT_H, ST_FACT_H, "Free space", freerow, true, false);
  /* No count without a card: the index can still hold the last card's. */
  fact_row(ST_X, ST_W, LIST_Y + 2 * ST_FACT_H, ST_FACT_H, "Photos",
           !sd.mounted ? "-" : wiping ? busy : cnt, sd.mounted, true);
  /* Both destructive rows are live only with a card mounted, and neither is
   * live while the other is running: a FORMAT pressed into a running wipe
   * would be two things deleting the same directory. */
  /* Both erase: the danger tone, as their dialogs' action rows. */
  draw_row_face(LIST_X, LIST_W, ST_ACT_Y(0), ROW_H - ROW_GAP, 3, false,
                foc(SCR_STORAGE, ST_IT_DELETE_ALL), s_pressed == ST_IT_DELETE_ALL,
                sd.mounted && !wiping && media > 0, "Delete all photos", NULL, true, ROW_DANGER);
  /* Live with a card in the slot, mounted or not: a card the camera cannot
   * read is the one this row exists for. storage_format() mounts an
   * unreadable card by formatting it. */
  /* Unmounted, the line says what a format does for that card: the reason
   * it is not read is already above the rows. */
  draw_row_face(LIST_X, LIST_W, ST_ACT_Y(1), ROW_H - ROW_GAP, 4, false,
                foc(SCR_STORAGE, ST_IT_FORMAT), s_pressed == ST_IT_FORMAT, sd.present && !wiping,
                "Format card",
                sd.mounted ? "Erases every photo"
                           : (sd.present ? "Erases the card so KINO can read it" : "No card in the slot"),
                true, ROW_DANGER);

  /*
   * The 145 px under the list.
   *
   * Everything here was already in storage_status_t and none of it was drawn:
   * the filesystem, the write test, the mount attempt count and the last error.
   * The bar is not decoration either - it is the used/capacity ratio, which is
   * the one thing "28.5 GB free" does not tell you at a glance, and the
   * question this screen exists to answer is whether there is room for tonight.
   *
   * Strictly BELOW the five rows. The two destructive rows are hit-tested at
   * LIST_Y + (3 + i) * ROW_H, so a row added above them would move both
   * rectangles away from what is drawn and put FORMAT CARD under the finger
   * aiming at DELETE ALL. Nothing here is a target and nothing here moved the
   * list.
   */
  const int by = ST_GAUGE_Y;

  if (!sd.mounted) {
    /* Why, not just that. `present` separates "no card in the slot" from
     * "a card the driver has tried and failed to mount", which are different
     * problems and the screen used to show the same "None" for both. An empty
     * slot and a pulled card both read not present, and storage.c sets an
     * error for both, so presence is asked first: "take the card out" under
     * "No card in the slot" would name a card that is not there. */
    text(K_TYPE_BODY_L, ST_X, by, sd.present ? "The card cannot be read" : "No card in the slot",
         K_INK);
    char detail[80];
    if (!sd.present) {
      /* storage_watch tries the slot every 10 s, so a card put in mounts
       * without a press. */
      snprintf(detail, sizeof detail, "Put a microSD card in. KINO finds it.");
    } else if (sd.last_error != NULL && strcmp(sd.last_error, "NO_FILESYSTEM") == 0) {
      snprintf(detail, sizeof detail,
               "Cards over 32 GB come in a format KINO does not read. FORMAT CARD fixes it.");
    } else if (sd.last_error != NULL && sd.last_error[0] != '\0') {
      /* The error code goes to the log and the KDP status, not the glass. */
      snprintf(detail, sizeof detail, "Tried %u time%s. Take the card out and put it back.",
               (unsigned)sd.mount_attempts, sd.mount_attempts == 1 ? "" : "s");
    } else {
      /* A card in the slot that has not mounted and has not failed yet. The
       * attempt count stays in the log and the KDP status. */
      snprintf(detail, sizeof detail, "Take the card out and put it back.");
    }
    text(K_TYPE_BODY, ST_X, by + 30, detail, K_INK_QUIET);
    return;
  }

  /* The gauge. A track and a fill, both with the product's corner on them.
   * The fill is ink, like every reading; it turns red under 5 % free, where
   * the card is the next thing that will stop a photograph. */
  const int bx = ST_X, bw = ST_W, bh = ST_GAUGE_H;
  const uint64_t total_b = sd.capacity_bytes;
  const uint64_t used = total_b > sd.free_bytes ? total_b - sd.free_bytes : 0;
  fill(bx, by, bw, bh, K_GROUND);
  frame(bx, by, bw, bh, 2, K_INK);
  if (total_b > 0) {
    /* 64-bit before the divide: a 32 GB card times bw overflows 32 bits. */
    int fw = (int)((used * (uint64_t)(bw - 6)) / total_b);
    /* A card with anything at all on it shows at least one pixel: a bar that
     * is empty at 40 MB used looks like a bar that is not working. */
    if (fw < bh - 6 && used > 0) fw = bh - 6;
    const bool nearly_full = sd.free_bytes < total_b / 20;
    round_rect(bx + 3, by + 3, fw, bh - 6, R_PILL(bh - 6), nearly_full ? K_FAULT : K_INK);
  }

  char usedb[24];
  human_bytes(usedb, sizeof usedb, used);
  char line[80];
  snprintf(line, sizeof line, "%s used", usedb);
  text(K_TYPE_BODY, bx, by + bh + ST_READ_GAP, line, K_INK_QUIET);
  /* The write test is the only thing here that says the card can be WRITTEN
   * to, which is the property a capture depends on and free space is not.
   * Said as what it means; the file system and the test's own word go to
   * KDP. */
  const char *const wt = sd.write_test != NULL ? sd.write_test : "none";
  text_right(K_TYPE_BODY, bx + bw, by + bh + ST_READ_GAP,
             strcmp(wt, "pass") == 0   ? "Saves photos fine"
             : strcmp(wt, "fail") == 0 ? "Failed a write. Change it"
                                       : "Not checked yet",
             K_INK_QUIET);
}

/* --- About -------------------------------------------------------- */

/*
 * What this unit is and what it is running.
 *
 * The screen used to be three rows and 240 px of face grey, and the third row -
 * Device, the serial - was BLANK on hardware. It read `config_str("device",
 * "-")`, and `device` is a key nothing in this firmware ever writes; the only
 * reason it ever looked right was that the preview harness faked a value. So
 * the row that mattered most was the one that never worked.
 *
 * It now comes from kdp_device_serial(), which is the same string
 * GET_DEVICE_INFO answers as `serial` - so a support question asked from the
 * panel and one asked from Studio name the same camera. Around it goes the rest
 * of what someone on this screen is actually trying to establish, and nothing
 * that is not already a fact the firmware holds.
 *
 * Two columns, because per-camera node firmware cannot fit any other way: eight
 * full-width 52 px rows need 416 px and there are 405 px below the header. The
 * left column is the body, the right column is the four cameras.
 */
#define AB_LX LIST_X
#define AB_LW 470
#define AB_RX (AB_LX + AB_LW + 2 * GRID)
#define AB_RW (UI_W - AB_RX - LIST_X)
#define AB_ROW FACT_PITCH      /* seven of these fit where six of ROW_H do */
/* The four camera rows are the second exception to FACT_PITCH (UI-14). At 46
 * the help QR under them drops from 3 px modules to 2, and at 2 px it does
 * not decode from a render, let alone through a phone's lens. The help URL
 * is a version-5 symbol at level M, 37 modules and a 4-module quiet zone each side:
 * 45 x 3 = 135 px. */
#define AB_CAM_ROW (5 * GRID)
#define AB_QR_MIN 135
/* Eight body rows when a name is set; the cameras' heading, four rows and the
 * help QR at 3 px a module with its 18 px caption on the right. */
_Static_assert(LIST_TOP_DEFAULT + 8 * AB_ROW <= UI_H - PAGE_M, "the ABOUT body rows run off the page");
_Static_assert(LIST_TOP_DEFAULT + AB_ROW + 4 * AB_CAM_ROW + GRID + AB_QR_MIN + 18 + 6 <= UI_H - PAGE_M,
               "the ABOUT help QR has no room for 3 px modules under the cameras");

/**
 * Refill s_cams, at most every two seconds, or within 100 ms of a camera
 * answering or dropping. ui_pass() only, never a draw.
 *
 * camlink_get_info_ch() bounds its wait at 20 ms per channel and then reads
 * unlocked anyway (cam_link.c), so four channels is up to 80 ms of contention
 * on the channel locks. A capture keeps running under any screen and
 * request() holds a channel lock across a whole round trip, so this runs
 * between frames, where a wait delays a pass and not a picture.
 *
 * Two seconds because nothing on these rows moves faster than that. Node
 * firmware and the sensor model do not change while someone reads a screen,
 * and `online` going stale by two seconds is still news by the time it is
 * shown.
 *
 * Except when `online` itself has changed. camlink_online_mask() is one
 * atomic byte and costs nothing to ask every pass. When it disagrees with
 * the copy, the copy is read again now: a start cut by a finger lands the
 * menu with the lenses heard so far, and the rest must fill as they answer,
 * not two seconds later. Held to once per 100 ms so a link that flaps cannot
 * put the channel-lock waits on every pass.
 */
static void cams_refresh(void) {
  assert(!s_in_render && "camlink lock inside a draw");
  static int64_t s_when_us;
  const int64_t now = esp_timer_get_time();
  uint8_t had = 0;
  for (int i = 0; i < 4; i++)
    if (s_cams[i].online) had |= (uint8_t)(1u << i);
  const int64_t gap_us = (camlink_online_mask() & 0xFu) != had ? 100000 : 2000000;
  /* A clock behind the last read is host_preview starting a scene at 0. */
  if (s_when_us != 0 && now >= s_when_us && now - s_when_us <= gap_us) return;
  s_when_us = now;
  for (int i = 0; i < 4; i++) camlink_get_info_ch(i, &s_cams[i]);
}

/** "3h 12m", or "4m" under the hour. Boot-relative, which is what uptime is. */
static void about_uptime(char *out, size_t cap) {
  const int64_t s = esp_timer_get_time() / 1000000;
  int h = (int)(s / 3600);
  const int m = (int)((s / 60) % 60);
  /* Clamped so the formatter has a bound the compiler can see. 99999 hours is
   * eleven years of uptime; a board that reaches it has a more interesting
   * problem than a clipped About row. */
  if (h > 99999) h = 99999;
  if (h > 0) snprintf(out, cap, "%dh %dm", h, m);
  else snprintf(out, cap, "%dm", m);
}

static void draw_about(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_ABOUT);

  /* body.name, and only when someone has set one.
   *
   * Copied rather than held: config_str() hands back a slot in a four-deep
   * ring shared by every task, and any second read is free to land in the same
   * slot. 24 characters is the limit SET_CONFIG enforces; 32 is room for it and
   * the NUL with margin. */
  char name[32];
  config_str_copy("body.name", name, sizeof name);
  const bool named = name[0] != '\0';

  const storage_status_t sd = *sd_status();

  /* card is sized off human_bytes's two 24-byte outputs plus the joining
   * words, not off what a 32 GB card happens to format to. */
  char card[64], up[16], proto[16];
  if (sd.mounted) {
    char freeb[24], capb[24];
    human_bytes(freeb, sizeof freeb, sd.free_bytes);
    human_bytes(capb, sizeof capb, sd.capacity_bytes);
    snprintf(card, sizeof card, "%s free of %s", freeb, capb);
  } else {
    snprintf(card, sizeof card, "%s", sd.present ? "Unreadable" : "None");
  }
  about_uptime(up, sizeof up);
  snprintf(proto, sizeof proto, "KDP %d", KDP_PROTOCOL_VERSION);

  /* The serial. Still shown when a name is set: the name is what a person
   * calls the camera, the serial is what a support question needs, and neither
   * substitutes for the other. Empty only if the KDP server has not started,
   * which cannot happen from this screen - app_main() starts it long before
   * ui_start() - so a dash here would be a state nobody can reach. */
  const char *serial = kdp_device_serial();

  /* ---- left column: the body ----
   *
   * The name first, when someone has set one: it is the row a person put
   * there, and it goes where a person looks first. It was a box of its own
   * under the table. */
  typedef struct {
    const char *title;
    const char *value;
  } ab_row_t;
  ab_row_t ROWS[8];
  int n = 0;
  if (named) ROWS[n++] = (ab_row_t){"Name", name};
  ROWS[n++] = (ab_row_t){"Model", "KINO D4"};
  ROWS[n++] = (ab_row_t){"Hardware", KDP_HARDWARE_REV};
  ROWS[n++] = (ab_row_t){"Firmware", KINO_FW_VERSION};
  ROWS[n++] = (ab_row_t){"Serial", serial[0] != '\0' ? serial : "-"};
  ROWS[n++] = (ab_row_t){"Protocol", proto};
  ROWS[n++] = (ab_row_t){"Card", card};
  ROWS[n++] = (ab_row_t){"Uptime", up};

  s_list_top = LIST_TOP_DEFAULT;
  for (int i = 0; i < n; i++) {
    fact_row(AB_LX, AB_LW, LIST_Y + i * AB_ROW, AB_ROW, ROWS[i].title, ROWS[i].value, true,
             i == n - 1);
  }

  /* ---- right column: the four cameras ----
   *
   * CAMERAS was a bare grey word sitting above a well, which on a two-column
   * screen is ambiguous about which column it names. It is the legend of a
   * group box now, and the box encloses the well AND the two lines of note
   * under it - the note is about these four rows and nothing else, and there
   * was no mark on the screen that said so. */
  text(K_TYPE_CAPTION, AB_RX, LIST_Y + (AB_ROW - K_TYPE_CAPTION->line_h) / 2, "CAMERAS", K_INK_QUIET);
  fill(AB_RX, LIST_Y + AB_ROW - 1, AB_RW, 1, K_RULE);
  const int cy0 = LIST_Y + AB_ROW;
  const int ch = 4 * AB_CAM_ROW;
  const int note_y = cy0 + ch + GRID;

  for (int i = 0; i < 4; i++) {
    /* By pointer, not by value: the struct is about 128 bytes and this loop
     * runs four times in a draw path with 10 KB of stack. */
    const camlink_info_t *info = &s_cams[i];

    char label[8];
    snprintf(label, sizeof label, "CAM%d", i + 1);

    /* Firmware and sensor when the node answered; "No answer" when it did not.
     * NOT "not fitted": camlink cannot tell an empty header from a node that
     * is wedged, and the two want different things done about them. */
    char val[40]; /* firmware[16] + sensor[16] + the two spaces */
    if (info->online) {
      snprintf(val, sizeof val, "%s  %s", info->firmware,
               info->sensor[0] != '\0' ? info->sensor : "no sensor");
    } else {
      snprintf(val, sizeof val, "No answer");
    }
    fact_row(AB_RX, AB_RW, cy0 + i * AB_CAM_ROW, AB_CAM_ROW, label, val, info->online, i == 3);
  }

  /* Node firmware is per camera and the four can differ - a node reflashed on
   * its own is the normal way that happens - which is the whole reason this is
   * four rows and not one summary line. */
  /* Help in one scan: the serial and the firmware, prefilled into a new
   * issue, so support never asks "which version". Encoded once; the struct is
   * 4 KB and lives in PSRAM, not in the .bss the C6 reserve is paid from. */
  {
    static qr_t *qr;
    static bool encoded;
    if (qr == NULL) qr = heap_caps_calloc(1, sizeof *qr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (qr != NULL && !encoded) {
      char url[160];
      snprintf(url, sizeof url, "https://github.com/b5463/kino-d4/issues/new?title=%s+%s",
               serial[0] != '\0' ? serial : "KD4", KINO_FW_VERSION);
      encoded = qr_encode(url, qr);
    }
    const int room = UI_H - PAGE_M - note_y - K_TYPE_CAPTION->line_h - 6;
    const int box = room < AB_RW ? room : AB_RW;
    if (encoded && qr != NULL && box >= 64) {
      /* Flush right in the column, plate edge on the rows' right edge, so
       * the maker has the left of it. The caption centres under the plate
       * unless that would cross the page margin. */
      const int total = qr->size + 2 * QR_QUIET;
      const int side = box / total * total;
      const int qx = AB_RX + AB_RW - side;
      draw_qr_centred(qr, qx + side / 2, note_y, box);
      const int cw = text_w(K_TYPE_CAPTION, "SCAN FOR HELP");
      const int ccx = qx + side / 2 + cw / 2 > AB_RX + AB_RW ? AB_RX + AB_RW - cw / 2 : qx + side / 2;
      text_mid(K_TYPE_CAPTION, ccx, note_y + box + 4, "SCAN FOR HELP", K_INK_QUIET);
    }
  }

  /* The maker. ODD JOBS made this camera, and its symbol signs the screen
   * that says what the camera is: the carrier's traced outline, baked to
   * coverage by tools/mkmask.mjs and drawn in ink like every mark. Set on
   * the column's left edge, top-aligned with the QR plate beside it. */
  text(K_TYPE_CAPTION, AB_RX, note_y, "MADE BY", K_INK_QUIET);
  const int mark_y = note_y + K_TYPE_CAPTION->line_h + GRID;
  mask_blit(UI_MARK_ODD_JOBS_40, UI_MARK_ODD_JOBS_40_W, UI_MARK_ODD_JOBS_40_H, UI_MARK_ODD_JOBS_40_W,
            AB_RX, mark_y, K_MARK);
  text(K_TYPE_LABEL, AB_RX, mark_y + UI_MARK_ODD_JOBS_40_H + GRID, "ODD JOBS", K_INK);
}

/* ------------------------------------------------------------------ */
/* Power                                                               */
/* ------------------------------------------------------------------ */

/* The two rows, in item order. */
#define PW_IT_RESTART 0
#define PW_IT_SHUTDOWN 1
#define PW_IT_RESET 2
#define PW_IT_COUNT 3

/*
 * POWER: the one thing it can do, the one thing it cannot, and the reset.
 *
 * It was three rows floating in the middle of the panel: a dead SHUT DOWN
 * row at the top, RESTART under it, and CANCEL - which is Back, already on
 * the header of every screen. Now the list hangs from the header like every
 * other list, RESTART is first because it is the row that does something, and
 * the shut-down instruction keeps its row so the body's one physical control
 * is written down where someone looks for it.
 *
 * There was a RUNNING ON group under the rows, USB or BATTERY. The board has
 * no sense pin that tells a charger from the cells, and the reading behind it
 * was KDP traffic, so a camera on a charger said "On the cells". It is gone,
 * and the room under the list stays empty: there is no true power reading on
 * this board to put there.
 */
static void draw_power(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_POWER);
  s_list_top = LIST_TOP_DEFAULT;
  draw_list_frame();
  draw_row(PW_IT_RESTART, foc(SCR_POWER, PW_IT_RESTART), s_pressed == PW_IT_RESTART, true,
           "Restart", "Opens the menu after", true);
  /* Drawn disabled: power.c controls the backlight and the camera bank and
   * has no power-off at all, and there is no soft latch in the pin map for
   * one. The slide is the switch. */
  draw_row(PW_IT_SHUTDOWN, foc(SCR_POWER, PW_IT_SHUTDOWN), s_pressed == PW_IT_SHUTDOWN, false,
           "Shut down", "Hold the power slide", false);
  /* It erases: the danger tone, as STORAGE's two rows. */
  draw_row_face(LIST_X, LIST_W, LIST_Y + PW_IT_RESET * ROW_H, ROW_H - ROW_GAP, PW_IT_RESET, true,
                foc(SCR_POWER, PW_IT_RESET), s_pressed == PW_IT_RESET, true, "Factory reset",
                "Settings, networks, roll", true, ROW_DANGER);
}
