/* ui.c, part: WI-FI (the networks in range) and PASSWORD (the keyboard). Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Wi-Fi on the camera (#312)                                          */
/*                                                                     */
/* CONNECTION said "Set up Wi-Fi in Studio over USB-C." and had no     */
/* keyboard on purpose. The owner's word, 2026-12-20: the camera joins  */
/* a network by itself. Two screens under CONNECTION: the networks the  */
/* radio hears, and a keyboard for one passphrase.                      */
/*                                                                     */
/* The passphrase lives in s_kb.text from the first key to JOIN or to   */
/* the way out, and nowhere else: JOIN hands it to wifi_creds_set() and */
/* kb_wipe() zeroes it; go() wipes it on every other way off the        */
/* screen. It is never logged and never in the config.                  */
/* ------------------------------------------------------------------ */

/* --- The list ----------------------------------------------------- */

/* Five networks and LOOK AGAIN, six rows at ROW_H. */
#define WF_ROWS 5
#define WF_IT_SCAN WF_ROWS
#define WF_IT_COUNT (WF_ROWS + 1)
#define WF_ROW_Y(i) (LIST_TOP_DEFAULT + (i) * ROW_H)
#define WF_ROW_H (ROW_H - ROW_GAP)
_Static_assert(WF_ROW_Y(WF_IT_COUNT - 1) + WF_ROW_H <= UI_H - PAGE_M, "the WI-FI rows run off the page");
_Static_assert(WF_ROW_H >= 52, "a WI-FI row is under the 52 px floor");

typedef struct {
  char ssid[NET_SSID_LEN];
  int rssi;
  net_security_t security;
  bool saved;
} wf_row_t;

/*
 * What the list shows, as wifi_list_refresh() last built it. The scan's
 * entries and the saved networks are read there, outside a draw: the first
 * is net_link's lock, the second NVS (#248). All of it in PSRAM: 20 scan
 * entries are 1.3 KB, and the UI task's stack has 2.4 KB to spare (#259).
 */
static EXT_RAM_BSS_ATTR wf_row_t s_wf[WF_ROWS];
static EXT_RAM_BSS_ATTR int s_wf_n;
static EXT_RAM_BSS_ATTR net_scan_entry_t s_wf_scan[NET_SCAN_MAX];
static EXT_RAM_BSS_ATTR wifi_cred_view_t s_wf_saved[WIFI_CREDS_MAX];
/* The network the camera last asked for from this screen: its row says
 * JOINING, and WRONG PASSWORD when the access point refused it. */
static EXT_RAM_BSS_ATTR char s_wf_try[NET_SSID_LEN];
/* The radio refused the scan this screen asked for. */
static EXT_RAM_BSS_ATTR bool s_wf_refused;
/* What wifi_poll() last saw, to redraw on a change and not on a clock. */
static EXT_RAM_BSS_ATTR int s_wf_seen_state, s_wf_seen_reason;
static EXT_RAM_BSS_ATTR int64_t s_wf_poll_us;

static int64_t wf_now_ms(void) { return esp_timer_get_time() / 1000; }

/* Higher is nearer the top: the network the camera is on, then the saved
 * ones, then by signal. */
static int wf_rank(const wf_row_t *r, const net_status_t *net) {
  int k = r->rssi; /* -100..0 */
  if (r->saved) k += 200;
  if (net->state == NET_IP_READY && strcmp(net->ssid, r->ssid) == 0) k += 400;
  return k;
}

static void wifi_list_refresh(void) {
  assert(!s_in_render && "NVS read inside a draw");
  net_status_t net;
  net_link_status(&net, wf_now_ms());
  const size_t found = net_link_scan_results(s_wf_scan, NET_SCAN_MAX);
  const size_t saved = wifi_creds_list(s_wf_saved, WIFI_CREDS_MAX);

  s_wf_n = 0;
  for (size_t i = 0; i < found; i++) {
    const net_scan_entry_t *e = &s_wf_scan[i];
    if (e->hidden || e->ssid[0] == '\0') continue;
    wf_row_t row = {.rssi = e->rssi, .security = e->security, .saved = false};
    snprintf(row.ssid, sizeof row.ssid, "%.*s", (int)sizeof row.ssid - 1, e->ssid);
    for (size_t k = 0; k < saved; k++) {
      if (strcmp(s_wf_saved[k].ssid, row.ssid) == 0) row.saved = true;
    }
    /* One row a name: a house with three access points is one network. */
    int at = -1;
    for (int k = 0; k < s_wf_n; k++) {
      if (strcmp(s_wf[k].ssid, row.ssid) == 0) at = k;
    }
    if (at >= 0) {
      if (row.rssi > s_wf[at].rssi) s_wf[at].rssi = row.rssi;
      /* The name is as locked as its most locked access point. An open
       * access point that borrows a protected network's name must not turn
       * the row into a one-press join with no password. */
      if (s_wf[at].security == NET_SEC_OPEN && row.security != NET_SEC_OPEN) s_wf[at].security = row.security;
      continue;
    }
    /* Into its place by rank; the weakest falls off the end. */
    int pos = s_wf_n;
    while (pos > 0 && wf_rank(&row, &net) > wf_rank(&s_wf[pos - 1], &net)) pos--;
    if (pos >= WF_ROWS) continue;
    const int last = s_wf_n < WF_ROWS ? s_wf_n : WF_ROWS - 1;
    for (int k = last; k > pos; k--) s_wf[k] = s_wf[k - 1];
    s_wf[pos] = row;
    if (s_wf_n < WF_ROWS) s_wf_n++;
  }
  s_wf_seen_state = (int)net.state;
  s_wf_seen_reason = (int)net.reason;
}

/* Opening the list asks the radio to look. Not on the way back from the
 * keyboard: the list the person chose from stays as they left it. */
static void wifi_scan_begin(void) {
  s_wf_refused = !net_link_scan_start(wf_now_ms());
  if (s_wf_refused) klog("P4", "wifi list: the radio refused the scan");
}

/* What a row says at its far end, and whether a tap on it opens the keyboard. */
typedef enum { WF_JOINED, WF_JOINING, WF_WRONG, WF_FAILED, WF_SAVED, WF_OPEN, WF_LOCKED } wf_say_t;

static wf_say_t wf_say(const wf_row_t *r, const net_status_t *net) {
  if (net->state == NET_IP_READY && strcmp(net->ssid, r->ssid) == 0) return WF_JOINED;
  if (strcmp(s_wf_try, r->ssid) == 0) {
    if (net->state == NET_WIFI_CONNECTING || net->state == NET_WIFI_ASSOCIATED || net->state == NET_IP_WAIT)
      return WF_JOINING;
    if (net->reason == NET_REASON_AUTH_FAILED) return WF_WRONG;
    if (net->reason == NET_REASON_NETWORK_NOT_FOUND || net->reason == NET_REASON_ASSOC_FAILED ||
        net->reason == NET_REASON_DHCP_TIMEOUT)
      return WF_FAILED;
  }
  if (r->saved) return WF_SAVED;
  return r->security == NET_SEC_OPEN ? WF_OPEN : WF_LOCKED;
}

/* An SSID is bytes; the face is ASCII. What it cannot set shows as "?". */
static void wf_name(char *out, size_t cap, const char *ssid) {
  size_t n = 0;
  for (; ssid[n] != '\0' && n + 1 < cap; n++) {
    const unsigned char c = (unsigned char)ssid[n];
    out[n] = (c >= 32 && c <= 126) ? (char)c : '?';
  }
  out[n] = '\0';
}

static void draw_wifi(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_WIFI);
  draw_list_frame();

  const net_status_t net = *net_status();
  const bool looking = net.state == NET_WIFI_SCANNING;

  for (int i = 0; i < s_wf_n; i++) {
    const wf_row_t *r = &s_wf[i];
    const int y = WF_ROW_Y(i);
    const uint16_t ink =
        ctl_face(LIST_X, y, LIST_W, WF_ROW_H, UI_R, s_pressed == i ? CTL_DOWN : CTL_REST, K_GROUND);
    const char *say = "";
    switch (wf_say(r, &net)) {
      case WF_JOINED: say = "JOINED"; break;
      case WF_JOINING: say = "JOINING"; break;
      case WF_WRONG: say = "WRONG PASSWORD"; break;
      case WF_FAILED: say = "DID NOT JOIN"; break;
      case WF_SAVED: say = "SAVED"; break;
      case WF_OPEN: say = "OPEN"; break;
      default: say = "NEEDS PASSWORD"; break;
    }
    const int sw = text_w(K_TYPE_CAPTION, say);
    text_right(K_TYPE_CAPTION, LIST_X + LIST_W - INSET_TEXT, y + (WF_ROW_H - K_TYPE_CAPTION->line_h) / 2, say, ink);
    char name[NET_SSID_LEN], fitted[NET_SSID_LEN + 4];
    wf_name(name, sizeof name, r->ssid);
    /* A name is data: all capitals takes the display face (text_face). */
    const ui_font_t *nf = text_face(K_TYPE_BODY_L, name);
    text_fit(fitted, sizeof fitted, nf, name, LIST_W - 2 * INSET_TEXT - sw - 2 * GRID);
    text(nf, LIST_X + INSET_TEXT, y + (WF_ROW_H - nf->line_h) / 2, fitted, ink);
    if (foc(SCR_WIFI, i)) focus_inset(LIST_X, y, LIST_W, WF_ROW_H, ink);
  }

  if (s_wf_n == 0) {
    /* Nothing to list: one line where the first row would be. */
    const char *line = looking ? "Looking for networks."
                     : s_wf_refused ? "The radio is not ready. Press LOOK AGAIN."
                                    : "No networks found. Press LOOK AGAIN.";
    text_mid(K_TYPE_BODY_L, UI_W / 2, WF_ROW_Y(2) + (WF_ROW_H - K_TYPE_BODY_L->line_h) / 2, line, K_INK);
  }

  btn_text(LIST_X, WF_ROW_Y(WF_IT_SCAN), LIST_W, WF_ROW_H,
           looking ? CTL_DEAD : s_pressed == WF_IT_SCAN ? CTL_DOWN : CTL_REST, K_GROUND,
           looking ? "LOOKING" : "LOOK AGAIN", ICON_N);
}

/* --- The keyboard ------------------------------------------------- */

/*
 * Ten keys across the page's 768 px, four rows of characters and a row of
 * five double keys. A key is 72 x 60 px, 8.5 x 7.1 mm on this glass; its
 * target is the whole cell, so the gaps between keys press the nearer key.
 */
#define KB_COLS 10
#define KB_ROWS 4
#define KB_KEY_W 72
#define KB_KEY_H 60
#define KB_GAP_X 5
#define KB_GAP_Y 6
#define KB_X0 (PAGE_M + (UI_W - 2 * PAGE_M - (KB_COLS * KB_KEY_W + (KB_COLS - 1) * KB_GAP_X)) / 2)
#define KB_FIELD_Y (BODY_Y + GRID)
#define KB_FIELD_H 52
#define KB_Y0 (KB_FIELD_Y + KB_FIELD_H + GRID)
#define KB_KEY_X(c) (KB_X0 + (c) * (KB_KEY_W + KB_GAP_X))
#define KB_KEY_Y(r) (KB_Y0 + (r) * (KB_KEY_H + KB_GAP_Y))
#define KB_WIDE_W (2 * KB_KEY_W + KB_GAP_X)
_Static_assert(KB_KEY_Y(KB_ROWS) + KB_KEY_H <= UI_H - PAGE_M, "the keyboard runs off the page");
_Static_assert(KB_KEY_H >= 52 && KB_KEY_W >= 52, "a key is under the 52 px floor");

#define KB_IT_SHIFT (KB_ROWS * KB_COLS)
#define KB_IT_SYM (KB_IT_SHIFT + 1)
#define KB_IT_SPACE (KB_IT_SHIFT + 2)
#define KB_IT_DEL (KB_IT_SHIFT + 3)
#define KB_IT_JOIN (KB_IT_SHIFT + 4)
#define KB_IT_COUNT (KB_IT_SHIFT + 5)

enum { KB_LOWER, KB_UPPER, KB_SYMBOLS, KB_LAYERS };
/* Every printable ASCII character is on one of the three: a passphrase may
 * hold any of them. A space in the symbols layer is an empty cell. */
static const char KB_LAYER[KB_LAYERS][KB_ROWS][KB_COLS + 1] = {
    {"1234567890", "qwertyuiop", "asdfghjkl-", "zxcvbnm._@"},
    {"1234567890", "QWERTYUIOP", "ASDFGHJKL-", "ZXCVBNM._@"},
    {"!@#$%^&*()", "-_=+[]{}\\|", ";:'\",.<>/?", "`~        "},
};

static EXT_RAM_BSS_ATTR struct {
  char ssid[NET_SSID_LEN];
  net_security_t security;
  char text[PURE_WPA_PASSPHRASE_MAX + 1];
  int len;
  int layer;
  bool symbols; /* the symbols layer is up; `layer` remembers the case under it */
} s_kb;

static void kb_wipe(void) {
  /* Every byte of the text, not a terminator at [0]: a core file reads the
   * whole array. The network's name stays: it is no secret, and the field
   * still names it while the screen slides away. */
  memset(s_kb.text, 0, sizeof s_kb.text);
  s_kb.len = 0;
  s_kb.layer = KB_LOWER;
  s_kb.symbols = false;
}

static void kb_open(const wf_row_t *r) {
  kb_wipe();
  snprintf(s_kb.ssid, sizeof s_kb.ssid, "%s", r->ssid);
  s_kb.security = r->security;
}

/* The character under item `it` on the layer showing, or 0 for none. */
static char kb_char(int it) {
  if (it < 0 || it >= KB_IT_SHIFT) return 0;
  const char c = KB_LAYER[s_kb.symbols ? KB_SYMBOLS : s_kb.layer][it / KB_COLS][it % KB_COLS];
  return c == ' ' ? 0 : c;
}

/* The bottom row's five places, JOIN at the hand's end: the thumb's rest. */
static int kb_wide_x(int item) {
  const int k = item - KB_IT_SHIFT; /* 0 SHIFT .. 4 JOIN */
  const int slot = s_right_hand ? k : 4 - k;
  return KB_X0 + slot * (KB_WIDE_W + KB_GAP_X);
}

static int kb_hit(int x, int y) {
  const int px = KB_KEY_W + KB_GAP_X, py = KB_KEY_H + KB_GAP_Y;
  const int gx = x - (KB_X0 - KB_GAP_X / 2), gy = y - (KB_Y0 - KB_GAP_Y / 2);
  if (gx < 0 || gy < 0) return -1;
  const int col = gx / px, row = gy / py;
  if (col >= KB_COLS || row > KB_ROWS) return -1;
  if (row < KB_ROWS) {
    const int it = row * KB_COLS + col;
    return kb_char(it) != 0 ? it : -1;
  }
  for (int it = KB_IT_SHIFT; it < KB_IT_COUNT; it++) {
    const int bx = kb_wide_x(it);
    if (x >= bx - KB_GAP_X / 2 && x < bx + KB_WIDE_W + (KB_GAP_X + 1) / 2) return it;
  }
  return -1;
}

/* One key of the bottom row. A dead key stays dead under a thumb. */
static void kb_wide(int item, ctl_t state, const char *label) {
  const ctl_t st = state == CTL_DEAD ? CTL_DEAD : s_pressed == item ? CTL_DOWN : state;
  btn_text(kb_wide_x(item), KB_KEY_Y(KB_ROWS), KB_WIDE_W, KB_KEY_H, st, K_GROUND, label, ICON_N);
}

static void draw_wifi_key(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_WIFI_KEY);
  draw_list_frame();

  /* The field: what has been typed, in the clear. A passphrase typed blind
   * on glass is typed three times; the screen is in the owner's hand. */
  const int fx = PAGE_M, fw = UI_W - 2 * PAGE_M;
  fill(fx, KB_FIELD_Y, fw, KB_FIELD_H, K_GROUND);
  frame(fx, KB_FIELD_Y, fw, KB_FIELD_H, 2, K_INK);
  const int ty = KB_FIELD_Y + (KB_FIELD_H - K_TYPE_BODY_L->line_h) / 2;
  const int room = fw - 2 * INSET_TEXT - 6;
  if (s_kb.len == 0) {
    char name[NET_SSID_LEN], hint[NET_SSID_LEN + 24], fitted[NET_SSID_LEN + 24];
    wf_name(name, sizeof name, s_kb.ssid);
    snprintf(hint, sizeof hint, "Password for %s", name);
    text_fit(fitted, sizeof fitted, K_TYPE_BODY_L, hint, room);
    text(K_TYPE_BODY_L, fx + INSET_TEXT, ty, fitted, dim_ink(K_INK_QUIET, K_GROUND));
  } else {
    /* The end of it, when it is longer than the field: the end is where the
     * next key lands. */
    const ui_font_t *pf = text_face(K_TYPE_BODY_L, s_kb.text);
    const char *show = s_kb.text;
    while (*show != '\0' && text_w(pf, show) > room) show++;
    text(pf, fx + INSET_TEXT, KB_FIELD_Y + (KB_FIELD_H - pf->line_h) / 2, show, K_INK);
    fill(fx + INSET_TEXT + text_w(pf, show) + 3, KB_FIELD_Y + 12, 2, KB_FIELD_H - 24, K_INK);
  }

  char one[2] = {0, 0};
  for (int it = 0; it < KB_IT_SHIFT; it++) {
    one[0] = kb_char(it);
    if (one[0] == 0) continue;
    const int x = KB_KEY_X(it % KB_COLS), y = KB_KEY_Y(it / KB_COLS);
    const uint16_t ink = ctl_face(x, y, KB_KEY_W, KB_KEY_H, UI_R, s_pressed == it ? CTL_DOWN : CTL_REST, K_GROUND);
    text_mid(K_TYPE_BODY_L, x + KB_KEY_W / 2, y + (KB_KEY_H - K_TYPE_BODY_L->line_h) / 2, one, ink);
    if (foc(SCR_WIFI_KEY, it)) focus_inset(x, y, KB_KEY_W, KB_KEY_H, ink);
  }

  const bool upper = s_kb.layer == KB_UPPER;
  /* SHIFT has nothing to shift on the symbols layer. */
  kb_wide(KB_IT_SHIFT, s_kb.symbols ? CTL_DEAD : upper ? CTL_ON : CTL_REST, "SHIFT");
  kb_wide(KB_IT_SYM, CTL_REST, s_kb.symbols ? "ABC" : "#+=");
  kb_wide(KB_IT_SPACE, CTL_REST, "SPACE");
  kb_wide(KB_IT_DEL, s_kb.len > 0 ? CTL_REST : CTL_DEAD, "DELETE");
  kb_wide(KB_IT_JOIN, s_kb.len >= PURE_WPA_PASSPHRASE_MIN ? CTL_REST : CTL_DEAD, "JOIN");
}

/* --- What the presses do ------------------------------------------ */

/* Ask the radio for `ssid` with what is stored for it. */
static void wifi_join(const char *ssid) {
  snprintf(s_wf_try, sizeof s_wf_try, "%s", ssid);
  /* A press here is a person saying "join this": it un-parks the recovery
   * machine, as NETWORK_SET does (kdp_net.c). */
  net_hosted_request_retry();
  if (net_link_connect(ssid, wf_now_ms())) {
    klog("P4", "joining %s, asked on the camera", ssid);
  } else {
    toast("The radio is not ready. Try again");
    audio_warning();
  }
}

/* The store's refusals in words. True when the network was stored. */
static bool wifi_store(const char *ssid, const char *passphrase, net_security_t security) {
  const esp_err_t err = wifi_creds_set(ssid, passphrase, security, true);
  if (err == ESP_OK) {
    /* The name and nothing else: a length is not nothing (kdp_net.c). */
    klog("P4", "wifi network saved on the camera: %s", ssid);
    wifi_saved_refresh();
    return true;
  }
  toast(err == ESP_ERR_NO_MEM ? "8 networks saved. Remove one in Studio"
                              : "The network could not be saved");
  audio_warning();
  return false;
}
_Static_assert(WIFI_CREDS_MAX == 8, "the full-store toast names 8 networks");

/* A press on the list. True when it started a move. */
static bool wifi_activate(int item) {
  if (item == WF_IT_SCAN) {
    net_status_t net;
    net_link_status(&net, wf_now_ms());
    if (net.state != NET_WIFI_SCANNING) wifi_scan_begin();
    return false;
  }
  if (item < 0 || item >= s_wf_n) return false;
  const wf_row_t *r = &s_wf[item];
  net_status_t net;
  net_link_status(&net, wf_now_ms());
  switch (wf_say(r, &net)) {
    case WF_JOINED:
      toast("The camera is on this network");
      return false;
    case WF_JOINING:
      return false;
    case WF_WRONG:
    case WF_LOCKED:
      kb_open(r);
      go(SCR_WIFI_KEY, MOTION_OPEN_MS);
      return true;
    case WF_OPEN:
      if (wifi_store(r->ssid, NULL, NET_SEC_OPEN)) wifi_join(r->ssid);
      return false;
    default: /* saved, or saved and it did not join: try what is stored */
      wifi_join(r->ssid);
      return false;
  }
}

/* A press on the keyboard. True when it started a move. */
static bool wifi_key_activate(int item) {
  const char c = kb_char(item);
  if (c != 0) {
    if (s_kb.len < PURE_WPA_PASSPHRASE_MAX) {
      s_kb.text[s_kb.len++] = c;
      s_kb.text[s_kb.len] = '\0';
    } else {
      toast("A password is 63 characters at most");
    }
    return false;
  }
  switch (item) {
    case KB_IT_SHIFT:
      if (!s_kb.symbols) s_kb.layer = s_kb.layer == KB_UPPER ? KB_LOWER : KB_UPPER;
      return false;
    case KB_IT_SYM:
      s_kb.symbols = !s_kb.symbols;
      return false;
    case KB_IT_SPACE:
      if (s_kb.len < PURE_WPA_PASSPHRASE_MAX) {
        s_kb.text[s_kb.len++] = ' ';
        s_kb.text[s_kb.len] = '\0';
      }
      return false;
    case KB_IT_DEL:
      if (s_kb.len > 0) s_kb.text[--s_kb.len] = '\0';
      return false;
    case KB_IT_JOIN: {
      if (!pure_wifi_passphrase_ok(s_kb.text, false, false)) {
        toast("A password is 8 to 63 characters");
        audio_warning();
        return false;
      }
      char ssid[NET_SSID_LEN];
      snprintf(ssid, sizeof ssid, "%s", s_kb.ssid);
      const bool stored = wifi_store(ssid, s_kb.text, s_kb.security);
      kb_wipe();
      if (stored) wifi_join(ssid);
      go(SCR_WIFI, MOTION_BACK_MS);
      return true;
    }
    default: return false;
  }
}
_Static_assert(PURE_WPA_PASSPHRASE_MIN == 8 && PURE_WPA_PASSPHRASE_MAX == 63,
               "the keyboard's two toasts name 8 and 63");

/* On WI-FI, the list follows the radio: a scan ending, a join landing or
 * failing. Twice a second, and a redraw only on a change. */
static void wifi_poll(void) {
  if (s_screen != SCR_WIFI) return;
  const int64_t now = esp_timer_get_time();
  if (now - s_wf_poll_us < 500000) return;
  s_wf_poll_us = now;
  net_status_t net;
  net_link_status(&net, now / 1000);
  if ((int)net.state == s_wf_seen_state && (int)net.reason == s_wf_seen_reason) return;
  wifi_list_refresh();
  ui_render(render_screen, NULL);
}
