/* ui.c, part: ROLL: the QR, draw_roll. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Roll                                                                */
/* ------------------------------------------------------------------ */

/*
 * Draw a QR centred at `cx`, scaled to the largest whole module pitch that
 * fits `box` pixels, with the 4-module quiet zone the spec requires.
 *
 * The quiet zone is not optional and not decoration: without it a phone
 * cannot find the symbol's edges against the surrounding UI, and the failure
 * looks like a camera whose screen "does not scan" rather than a missing
 * margin. Drawn as an explicit white block for the same reason.
 */
#define QR_QUIET 4

static int draw_qr_centred(const qr_t *qr, int cx, int top, int box) {
  const int total = qr->size + 2 * QR_QUIET;
  const int pitch = box / total;
  if (pitch < 1) return 0; /* no room - the caller shows the code as text */

  const int side = total * pitch;
  const int x0 = cx - side / 2;

  /* Dark modules on a light plate, the polarity every reader expects: the
   * plate (symbol and quiet zone together) is K_INK and the modules are
   * K_GROUND, 17.4:1. It was drawn inverted - light modules on a near-black
   * plate - which some phone readers refuse (#176). */
  fill(x0, top, side, side, K_INK);

  const int m0 = x0 + QR_QUIET * pitch;
  const int n0 = top + QR_QUIET * pitch;
  /* The modules are a 1-bit row-major bitmap, most significant bit first,
   * which is draw_bits()'s format - so the symbol is one command in the
   * display list rather than four hundred fills. Same pixels. */
  draw_bits(qr->modules[0], qr->size, qr->size, QR_ROW_BYTES, m0, n0, pitch, K_GROUND);
  return side;
}

/*
 * Only about Roll. The card statistics the old screen carried moved to
 * Settings > Storage, where they belong.
 *
 * Four states, and the difference between them is what a user needs:
 *
 *   no roll   - nothing to show, and how to get one
 *   active    - the QR a guest scans, plus what is waiting
 *   offline   - the same, but honest that nothing is moving
 *   paused    - something is wrong and retrying will not fix it
 *
 * The old screen said "NOT CONNECTED / This body has no radio fitted", which
 * was wrong on both counts: the radio IS fitted, and a Roll assigned from
 * Studio works over USB with no radio at all.
 */
/*
 * Two columns, because the panel is 800 px wide and landscape.
 *
 * The screen used to put the title, a 225 px QR and four lines of statistics
 * down a 220 px strip in the middle, leaving 290 px of bare face grey on each
 * side. That is not a stylistic complaint: the QR's module pitch IS the
 * feature. A guest scans this from wherever they happen to be standing, and
 * pitch is what decides whether that works across a room or only at arm's
 * length. Given the whole height the symbol goes from 225 px to 360 px a side -
 * a 5 px module becomes an 8 px one - and the numbers that used to be 18 px
 * grey text get the other column at a size that reads from a step back.
 *
 * Left column is the symbol and nothing else. Right column is what a host
 * wants: the roll's name, the code to type when scanning fails, what is on the
 * card, what has left it, and whether anything is moving.
 */
#define RL_M PAGE_M                            /* outer margin */
#define RL_QR_COL_W 400                        /* left column */
#define RL_TOP LIST_TOP_DEFAULT
/* The right column's stack, in px: the title at TITLE's 41 px line, the four
 * facts, and under them the bar and two BODY lines (24 px). */
#define RL_TITLE_H (41 + 2 * GRID)
#define RL_FACTS_H (4 * FACT_PITCH + 2 * GRID)
#define RL_TAIL_H (8 + 2 * GRID + 24 + 8 + 24)
/*
 * The caption under the symbol, and the margin under that.
 *
 * This was 34 - an 8 px gap and an 18 px line, with nothing left for the page
 * margin - which was right for the bitmap face and wrong the moment the type
 * became Inter at 24: the address under the QR ended 13 px past the bottom of
 * the panel. 8 + 24 + PAGE_M is what it actually needs. The safe-area audit
 * in the renderer is what will catch the next drift, since a number written
 * down here cannot see the font.
 */
#define RL_CAP_H (8 + 24 + PAGE_M)
#define RL_QR_BOX (UI_H - RL_TOP - RL_CAP_H)
#define RL_QR_CX (RL_M + RL_QR_COL_W / 2)
#define RL_RX (RL_M + RL_QR_COL_W + 3 * GRID)  /* right column */
#define RL_RW (UI_W - RL_M - RL_RX)
/* The symbol has to clear the panel with its caption under it. Checked rather
 * than trusted: RL_QR_BOX is the only number here that a change to HEAD_H
 * silently invalidates, and the failure mode is a QR running off the bottom. */
_Static_assert(RL_TOP + RL_QR_BOX + RL_CAP_H <= UI_H, "the ROLL QR falls off the bottom");
_Static_assert(RL_RW > 300, "the ROLL right column is too narrow for its numbers");
_Static_assert(RL_TOP + RL_TITLE_H + RL_FACTS_H + RL_TAIL_H <= UI_H - PAGE_M,
               "the ROLL right column runs off the page");


/*
 * The button under NO ACTIVE ROLL (#312). ui_screen_pair.inc.c has what it
 * opens and the poll that keeps these current.
 */
/* ROLL's one item, when it has one: the button under NO ACTIVE ROLL. */
#define RL_IT_ACT 0
#define RL_IT_COUNT 1
#define RL_BTN_W 400
#define RL_BTN_H 52
#define RL_BTN_X ((UI_W - RL_BTN_W) / 2)

/* What ROLL offers, as roll_ui_refresh() last read it: roll_offer() takes
 * net_link's lock and roll_state's, so it is read on a poll, never in a draw. */
static roll_offer_t s_roll_offer;
static bool s_roll_making;
static bool s_roll_active_seen;
/* Where draw_roll() put the button this frame; -1 for none. For the hit test. */
static int s_roll_btn_y = -1;
static int64_t s_roll_poll_us;

static void roll_ui_refresh(void) {
  assert(!s_in_render && "a lock taken inside a draw");
  s_roll_offer = roll_offer();
  roll_make_view_t mk;
  roll_make_view(&mk);
  s_roll_making = mk.state == ROLL_MAKE_WORKING;
  s_roll_active_seen = roll_state_active();
}

/* The button's label, or NULL when this state offers none. */
static const char *roll_btn_label(void) {
  if (s_roll_making) return "STARTING";
  if (s_roll_offer == ROLL_OFFER_PAIR) return "PAIR THIS CAMERA";
  if (s_roll_offer == ROLL_OFFER_START) return "START A ROLL";
  return NULL;
}

/* The line over the button, or the first of the two lines without one. */
static const char *roll_offer_line(void) {
  switch (s_roll_offer) {
    case ROLL_OFFER_WIFI: return "Join Wi-Fi to start a roll here.";
    case ROLL_OFFER_PAIR: return "Pair once. Then rolls start here.";
    case ROLL_OFFER_START: return "Guests scan its code to see the photos.";
    default: return "Make a roll in Studio over USB-C.";
  }
}

static void draw_roll(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_ROLL);
  s_roll_btn_y = -1; /* set again below when this frame has the button */

  roll_state_t roll;
  const bool active = roll_state_get(&roll);

  upload_queue_report_t q;
  upload_queue_status(&q);

  const net_status_t net = *net_status();
  const bool online = net_link_can_upload(&net);

  if (!active) {
    /* No Roll. Say how to get one rather than only that there isn't one - and
     * do not offer a CREATE button, because ROLL_CREATE is an HTTP POST this
     * body cannot make. A control that cannot work is the same defect as a
     * shutter that logs instead of capturing. */
    /* This state's whole job is telling someone how to start a roll, so it
     * gets the panel rather than three lines in the top third. */
    /* The heading and its two lines are one block, centred in the space above
     * the card well rather than pinned under the header - pinned, it left a
     * 150 px hole in the middle of the panel with the well at the foot. */
    /*
     * One block, not three things floating.
     *
     * The heading, its two lines and the card fact were spaced by three
     * separate calculations and left 90 px of nothing above the heading and
     * another 95 between the lines and the well - on a screen that was 71%
     * bare ground, which is the most of any in the product. They are measured
     * as one block now and centred as one, the way every other screen's body
     * is.
     */
    const int wh = 76;
    const int lead = K_TYPE_BODY_L->line_h + 4;
    /* The middle of the block is two lines, or one line over the button
     * when the camera can do something about it itself (#312). */
    const char *btn = roll_btn_label();
    const int mid_h = btn != NULL ? lead + GRID + RL_BTN_H : 2 * lead;
    const int block_h = K_TYPE_TITLE->line_h + 22 + mid_h + 28 + wh;
    int hy = body_top(block_h);
    text_mid(K_TYPE_TITLE, UI_W / 2, hy, "NO ACTIVE ROLL", K_INK);
    hy += K_TYPE_TITLE->line_h + 22;

    text_mid(K_TYPE_BODY_L, UI_W / 2, hy, roll_offer_line(), K_INK);
    if (btn != NULL) {
      s_roll_btn_y = hy + lead + GRID;
      btn_text(RL_BTN_X, s_roll_btn_y, RL_BTN_W, RL_BTN_H,
               s_roll_making ? CTL_DEAD : s_pressed == RL_IT_ACT ? CTL_DOWN : CTL_REST, K_GROUND, btn, ICON_N);
    } else {
      text_mid(K_TYPE_BODY_L, UI_W / 2, hy + lead,
               s_roll_offer == ROLL_OFFER_WIFI ? "SETTINGS, then CONNECTION."
                                               : "It appears here with a code guests scan.",
               K_INK);
    }
    const int wy = hy + mid_h + 28;

    /* The card line, in a well at the foot, and made to mean something. The
     * count alone answers "how many" but not the question someone on this
     * screen is actually asking, which is what becomes of them. Photos on the
     * card are not stranded for want of a roll - they import over USB-C either
     * way - and saying so is the difference between a number and an answer. */
    /* The index's count, exact and from RAM - gallery_total() is the shown
     * list's length, capped, and 0 before the first walk (gallery.h). */
    const int n = gallery_media_count() < 0 ? 0 : gallery_media_count();
    well(RL_M, wy, UI_W - 2 * RL_M, wh);
    if (n > 0) {
      char line[56];
      count_words(line, sizeof line, n, "PHOTO", "PHOTOS", " ON THE CARD");
      text_mid(K_TYPE_LABEL, UI_W / 2, wy + 12, line, K_INK);
      text_mid(K_TYPE_BODY, UI_W / 2, wy + 44,
               "They import over USB-C, and upload if a roll is assigned later.", K_INK_QUIET);
    } else {
      text_mid(K_TYPE_LABEL, UI_W / 2, wy + 12, "NO PHOTOS ON THE CARD", K_INK);
      text_mid(K_TYPE_BODY, UI_W / 2, wy + 44, "Press the shutter to take one.", K_INK_QUIET);
    }
    return;
  }

  /*
   * The QR. This is the point of the screen: a guest scans the camera and is
   * on the Roll, with no laptop involved.
   *
   * Encoded once per Roll and cached, not once per repaint. Two reasons, and
   * the second is the one that matters: the screen repaints every 90 ms while
   * anything is busy, and qr_encode() puts about 1.4 KB of bitfields and
   * codeword buffers on the caller's stack - which here is the UI task's. Nine
   * mask evaluations of a 57x57 grid on every frame would also be pure waste
   * for a symbol that changes only when the Roll does.
   *
   * The cache is keyed on the URL, so a ROLL_LEAVE followed by a new
   * assignment re-encodes and a repaint never does.
   */
  static qr_t s_qr;
  static char s_qr_url[ROLL_GUEST_URL_LEN];
  static bool s_qr_ok;
  if (strcmp(s_qr_url, roll.guest_url) != 0) {
    snprintf(s_qr_url, sizeof s_qr_url, "%s", roll.guest_url);
    s_qr_ok = roll.guest_url[0] != '\0' && qr_encode(roll.guest_url, &s_qr);
    if (!s_qr_ok) {
      klog("P4", "roll guest url did not encode as a QR (%u chars)",
           (unsigned)strlen(roll.guest_url));
    }
  }

  /* ---- left column: the symbol, at whatever pitch the height allows ---- */
  if (s_qr_ok) {
    /* The QR on its own rounded card, with what it is for under it: the
     * guests see this half from across a table, the owner reads the other.
     * The quiet zone is inside draw_qr_centred's box; the card is outside it. */
    fill(RL_M, RL_TOP, RL_QR_COL_W, UI_H - RL_TOP - PAGE_M, K_GROUND);
    frame(RL_M, RL_TOP, RL_QR_COL_W, UI_H - RL_TOP - PAGE_M, 2, K_INK);
    const int side = draw_qr_centred(&s_qr, RL_QR_CX, RL_TOP + 12, RL_QR_BOX - 40);
    if (side > 0) {
      const char *addr = roll.guest_url;
      if (strncmp(addr, "https://", 8) == 0) addr += 8;
      else if (strncmp(addr, "http://", 7) == 0) addr += 7;
      text_mid(K_TYPE_CAPTION, RL_QR_CX, RL_TOP + 12 + side + 10, "SCAN TO JOIN", K_INK);
      if (text_w(K_TYPE_BODY, addr) <= RL_QR_COL_W - 24) {
        /* The quiet voice measured on the card it sits on, not a fixed grey:
         * K_INK_QUIET on the old row was 4.41:1 (#176). */
        text_mid(K_TYPE_BODY, RL_QR_CX, RL_TOP + 12 + side + 10 + K_TYPE_CAPTION->line_h + 2, addr,
                 dim_ink(K_INK, K_GROUND));
      }
    }
  } else {
    /* The URL did not encode, so the column shows the code itself, big. A
     * guest can still type it, which is worth more than a QR-shaped block no
     * phone reads - and at this size it is legible from where the QR would
     * have been scanned from, which is the point of giving it the column. */
    char code[sizeof roll.slug + 4];
    const ui_font_t *cf = fit_face(code, sizeof code, roll.slug, RL_QR_COL_W - 20);
    const int cy = RL_TOP + RL_QR_BOX / 2 - cf->line_h;
    text_mid(cf, RL_QR_CX, cy, code, K_INK);
    text_mid(K_TYPE_BODY, RL_QR_CX, cy + cf->line_h + 16, "Enter this code to join", K_INK_QUIET);
    text_mid(K_TYPE_BODY, RL_QR_CX, cy + cf->line_h + 38,
             "The join link is too long to encode.", K_INK_QUIET);
  }

  /* ---- right column: the roll, and what is happening to it ----
   *
   * The roll's name, then four fact rows: Code, Status (one word and a
   * lamp), Photos (the card's count) and Uploaded ("N of M"). Under them one
   * or two lines, first match wins: a halted queue reads "N waiting, saved on
   * the camera."; no server reads "N saved on the camera."; work that can be
   * sent reads "Uploading, N to go." (or "Starting, ...") over a bar; work
   * with no way to send it reads "N waiting, saved on the camera." and when
   * it will go; a card scan still running reads "Counting the card."; an
   * empty queue reads "All uploaded" and how long ago the last one landed,
   * or "Nothing waiting." when it cannot send. No queue internals reach a
   * guest at a party. */
  const int64_t now = esp_timer_get_time() / 1000;
  const bool server_quiet = online && q.server_state == UPLOAD_SERVER_UNREACHABLE;
  const bool can_send = online && !server_quiet && !q.halted;
  /* A Roll joined and no server to send to: every upload parks FAILED, and
   * the screen said "Online" and "All uploaded" over it. Gated on the
   * condition alone, not on `failed`: that count also holds captures retired
   * off any Roll, which park whether or not there is a server. Radio builds
   * only raise it. */
  const bool no_server = conditions_has(COND_ROLL_NO_SERVER);
  const int waiting = q.pending + q.card_pending;

  /*
   * The right column in the grammar every other screen uses: the roll's
   * name as the title, then facts in rows - CODE, STATUS, PHOTOS, UPLOADED -
   * and under them one sentence about what is happening and, while it is
   * happening, a bar. It was a stack of five type sizes with a lamp in the
   * middle, and nothing on it lined up with anything else on the camera.
   */
  const char *title = roll.name[0] != '\0' ? roll.name : roll.slug;
  int y = RL_TOP;
  char fitted_title[sizeof roll.name + sizeof roll.slug];
  const ui_font_t *tf = fit_face(fitted_title, sizeof fitted_title, title, RL_RW);
  text(tf, RL_RX, y, fitted_title, K_INK);
  y += tf->line_h + 2 * GRID;

  /* The lamp: ink when online, red when something stops it, and a quiet
   * ring - nothing lit - when offline. */
  const char *word;
  uint16_t lamp;
  bool lamp_ring = false;
  if (q.halted) {
    word = "Paused";
    lamp = K_FAULT;
  } else if (no_server) {
    word = "No server";
    lamp = K_FAULT;
  } else if (server_quiet) {
    word = "KINO not answering";
    lamp = K_FAULT;
  } else if (online) {
    word = "Online";
    lamp = K_INK;
  } else {
    word = "Offline";
    lamp = K_INK_QUIET;
    lamp_ring = true;
  }
  const int total = gallery_media_count();
  char photos[16], sent[32];
  if (total < 0) snprintf(photos, sizeof photos, "-");
  else snprintf(photos, sizeof photos, "%d", total);
  if (total < 0 || !q.scan_complete) {
    snprintf(sent, sizeof sent, "counting");
  } else {
    /* Parked uploads are on the card and not on the Roll: they are not done. */
    int done = total - waiting - q.uploading - q.failed;
    if (done < 0) done = 0;
    snprintf(sent, sizeof sent, "%d of %d", done, total);
  }

  const int ph = FACT_PITCH;
  fact_row(RL_RX, RL_RW, y, ph, "Code", roll.slug, true, false);
  fact_row(RL_RX, RL_RW, y + ph, ph, "Status", word, true, false);
  /* The lamp, left of the status word: colour beside the word, never instead. */
  {
    const int lw = text_w(K_TYPE_BODY_L, word);
    const int lx = RL_RX + RL_RW - lw - 2 * GRID - 10;
    const int ly = y + ph + (ph - 10) / 2;
    fill(lx, ly, 10, 10, lamp);
    if (lamp_ring) fill(lx + 2, ly + 2, 6, 6, K_FACE);
  }
  fact_row(RL_RX, RL_RW, y + 2 * ph, ph, "Photos", photos, true, false);
  fact_row(RL_RX, RL_RW, y + 3 * ph, ph, "Uploaded", sent, true, true);
  y += 4 * ph + 2 * GRID;

  char l1[48] = "", l2[48] = "";
  bool bar = false;
  int bar_done = 0, bar_total = 0;
  if (q.halted) {
    snprintf(l1, sizeof l1, "%d waiting, saved on the camera.", waiting);
    snprintf(l2, sizeof l2, "Check the roll in Studio.");
  } else if (no_server) {
    /* Ahead of every "All uploaded": with nowhere to send, nothing went. */
    snprintf(l1, sizeof l1, "%d saved on the camera.", waiting + q.uploading + q.failed);
    snprintf(l2, sizeof l2, "Set the Roll server in Studio.");
  } else if (waiting > 0 || q.uploading > 0) {
    if (can_send) {
      bar = true;
      bar_done = q.burst_done;
      bar_total = q.burst_done + waiting + q.uploading;
      snprintf(l1, sizeof l1, "%s, %d to go.", q.uploading > 0 ? "Uploading" : "Starting", waiting + q.uploading);
    } else {
      snprintf(l1, sizeof l1, "%d waiting, saved on the camera.", waiting);
      snprintf(l2, sizeof l2, "%s",
               server_quiet ? "They go when KINO answers." : "They go when Wi-Fi returns.");
    }
  } else if (!q.scan_complete) {
    snprintf(l1, sizeof l1, "Counting the card.");
  } else if (q.last_upload_ms > 0) {
    const int64_t ago_s = (now - q.last_upload_ms) / 1000;
    if (ago_s < 60) snprintf(l1, sizeof l1, "All uploaded, %llds ago.", (long long)ago_s);
    else if (ago_s < 3600) snprintf(l1, sizeof l1, "All uploaded, %lldm ago.", (long long)(ago_s / 60));
    else snprintf(l1, sizeof l1, "All uploaded, %lldh ago.", (long long)(ago_s / 3600));
  } else if (can_send) {
    snprintf(l1, sizeof l1, "All uploaded.");
  } else {
    snprintf(l1, sizeof l1, "Nothing waiting.");
    if (!online) snprintf(l2, sizeof l2, "Uploads resume when Wi-Fi returns.");
  }

  if (bar) {
    const int bh = 8;
    round_rect(RL_RX, y, RL_RW, bh, R_PILL(bh), K_RULE);
    if (bar_total > 0) {
      const int fw = (int)((int64_t)RL_RW * bar_done / bar_total);
      if (fw > bh) round_rect(RL_RX, y, fw, bh, R_PILL(bh), K_INK);
    }
    y += bh + 2 * GRID;
  }
  if (l1[0]) y += text_block(K_TYPE_BODY, RL_RX, y, RL_RW, l1, K_INK) + GRID;
  if (l2[0]) text_block(K_TYPE_BODY, RL_RX, y, RL_RW, l2, K_INK_QUIET);
}
