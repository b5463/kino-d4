/* ui.c, part: PAIR (the code a camera pairs with) and ROLL's own button. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* A roll without Studio (#312)                                        */
/*                                                                     */
/* ROLL said "Make a roll in Studio over USB-C." and offered nothing,   */
/* because the camera could not make the call. With Wi-Fi joined on the */
/* glass it can: ROLL offers PAIR THIS CAMERA once, and START A ROLL    */
/* after. roll_pair.h has the pairing; this is what it looks like.      */
/*                                                                     */
/* Nothing here reaches the network. The calls are jobs on the network  */
/* worker; the polls below read what became of them.                    */
/* ------------------------------------------------------------------ */

/* --- PAIR ---------------------------------------------------------- */

#define PR_IT_RETRY 0
#define PR_IT_COUNT 1
#define PR_BTN_Y (UI_H - PAGE_M - RL_BTN_H - 3 * GRID)
/* A character of the code: six across the right column. */
#define PR_CELL_W 52
#define PR_CELL_H 68
#define PR_CELL_GAP 6

static roll_pair_view_t s_pair_view;
static int s_pair_min_seen;
static int64_t s_pair_poll_us;

static const char *pair_fail_line(roll_why_t why) {
  switch (why) {
    case ROLL_WHY_BUSY: return "The camera is busy with Studio.";
    case ROLL_WHY_NOT_READY: return "No Wi-Fi or no clock yet.";
    case ROLL_WHY_UNREACHABLE: return "The roll server did not answer.";
    case ROLL_WHY_EXPIRED: return "The code ran out.";
    case ROLL_WHY_TAKEN: return "The server already holds this camera.";
    case ROLL_WHY_REFUSED: return "The server refused this camera.";
    case ROLL_WHY_STORE: return "The camera could not save the pairing.";
    default: return "The roll server gave an answer the camera does not know.";
  }
}

static void draw_pair(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  draw_header(SCR_PAIR);

  const roll_pair_view_t *v = &s_pair_view;

  if (v->state == ROLL_PAIR_WAITING) {
    /* The link as a QR on the left, as ROLL draws a roll's; the code on the
     * right, for the page that asks for it. Encoded once per link. */
    static qr_t s_pqr;
    static char s_pqr_url[ROLL_PAIR_URL_LEN];
    static bool s_pqr_ok;
    if (strcmp(s_pqr_url, v->verify_url) != 0) {
      memcpy(s_pqr_url, v->verify_url, sizeof s_pqr_url);
      s_pqr_url[sizeof s_pqr_url - 1] = '\0';
      s_pqr_ok = v->verify_url[0] != '\0' && qr_encode(v->verify_url, &s_pqr);
    }
    fill(RL_M, RL_TOP, RL_QR_COL_W, UI_H - RL_TOP - PAGE_M, K_GROUND);
    frame(RL_M, RL_TOP, RL_QR_COL_W, UI_H - RL_TOP - PAGE_M, 2, K_INK);
    int side = 0;
    if (s_pqr_ok) side = draw_qr_centred(&s_pqr, RL_QR_CX, RL_TOP + 12, RL_QR_BOX - 40);
    text_mid(K_TYPE_BODY, RL_QR_CX, UI_H - PAGE_M - 24 - 12,
             side > 0 ? "Scan with a phone to approve." : "Open the pairing page on a phone.", K_INK);

    int y = RL_TOP;
    text(K_TYPE_CAPTION, RL_RX, y, "CODE", K_INK_QUIET);
    y += K_TYPE_CAPTION->line_h + GRID;
    /* One box a character, the way a page asks for a code: six of them
     * fill the column. The hero face holds five letters and no more
     * (ui_font.h), so the code is set in TITLE. A longer code from a later
     * server is one line of text. */
    const int n = (int)strlen(v->code);
    if (n > 0 && n * PR_CELL_W + (n - 1) * PR_CELL_GAP <= RL_RW) {
      char one[2] = {0, 0};
      for (int i = 0; i < n; i++) {
        const int cx = RL_RX + i * (PR_CELL_W + PR_CELL_GAP);
        fill(cx, y, PR_CELL_W, PR_CELL_H, K_GROUND);
        frame(cx, y, PR_CELL_W, PR_CELL_H, 2, K_INK);
        one[0] = v->code[i];
        text_mid(K_TYPE_TITLE, cx + PR_CELL_W / 2, y + (PR_CELL_H - K_TYPE_TITLE->line_h) / 2, one, K_INK);
      }
    } else {
      text(K_TYPE_TITLE, RL_RX, y + (PR_CELL_H - K_TYPE_TITLE->line_h) / 2, v->code, K_INK);
    }
    y += PR_CELL_H + 2 * GRID;
    text(K_TYPE_BODY, RL_RX, y, "The page asks for this code", K_INK);
    y += 24 + 4;
    text(K_TYPE_BODY, RL_RX, y, "and the server's setup code.", K_INK);
    y += 24 + 2 * GRID;
    char left[40];
    const int min = (v->left_s + 59) / 60;
    snprintf(left, sizeof left, "Runs out in %d min.", min);
    text(K_TYPE_BODY, RL_RX, y, left, K_INK_QUIET);
    return;
  }

  /* One sentence, centred, and under it the way on when there is one. */
  const char *line = v->state == ROLL_PAIR_FAILED ? pair_fail_line(v->why)
                   : v->state == ROLL_PAIR_DONE ? "Paired."
                                                : "Asking the roll server for a code.";
  const int ly = body_top(K_TYPE_BODY_L->line_h + 3 * GRID + RL_BTN_H);
  text_mid(K_TYPE_BODY_L, UI_W / 2, ly, line, K_INK);
  if (v->state == ROLL_PAIR_FAILED) {
    btn_text(RL_BTN_X, PR_BTN_Y, RL_BTN_W, RL_BTN_H, s_pressed == PR_IT_RETRY ? CTL_DOWN : CTL_REST, K_FACE,
             "TRY AGAIN", ICON_N);
  }
}

/* --- What the presses do, and the polls ---------------------------- */

/* A press on ROLL's button. True when it started a move. */
static bool roll_activate(int item) {
  if (item != RL_IT_ACT || s_roll_making) return false;
  if (s_roll_offer == ROLL_OFFER_PAIR) {
    roll_pair_begin();
    roll_pair_view(&s_pair_view);
    go(SCR_PAIR, MOTION_OPEN_MS);
    return true;
  }
  if (s_roll_offer == ROLL_OFFER_START) {
    roll_make_begin();
    roll_ui_refresh();
  }
  return false;
}

static void pair_activate(int item) {
  if (item != PR_IT_RETRY || s_pair_view.state != ROLL_PAIR_FAILED) return;
  roll_pair_begin();
  roll_pair_view(&s_pair_view);
}

/* A roll that did not start says why, once. */
static const char *roll_make_fail_toast(roll_why_t why) {
  switch (why) {
    case ROLL_WHY_BUSY: return "Busy with Studio. Try again";
    case ROLL_WHY_NOT_READY: return "No Wi-Fi or clock yet. Try again";
    case ROLL_WHY_UNREACHABLE: return "The roll server did not answer";
    case ROLL_WHY_REFUSED: return "The server refused this camera";
    default: return "The roll could not be started";
  }
}

/* ROLL and PAIR follow the network worker: twice a second, and a redraw only
 * on a change. The pairing's own clock runs on every pass while PAIR is up. */
static void roll_ui_poll(void) {
  const int64_t now = esp_timer_get_time();

  if (s_screen == SCR_PAIR) {
    roll_pair_tick();
    if (now - s_pair_poll_us < 500000) return;
    s_pair_poll_us = now;
    roll_pair_view_t v;
    roll_pair_view(&v);
    const int min = (v.left_s + 59) / 60;
    const bool changed = v.state != s_pair_view.state || v.why != s_pair_view.why || min != s_pair_min_seen;
    s_pair_view = v;
    s_pair_min_seen = min;
    if (v.state == ROLL_PAIR_DONE) {
      toast("Paired. Start a roll");
      go(SCR_ROLL, MOTION_BACK_MS);
      return;
    }
    if (changed) ui_render(render_screen, NULL);
    return;
  }

  if (s_screen != SCR_ROLL) return;
  if (now - s_roll_poll_us < 500000) return;
  s_roll_poll_us = now;

  roll_make_view_t mk;
  roll_make_view(&mk);
  if (mk.state == ROLL_MAKE_FAILED) {
    toast(roll_make_fail_toast(mk.why));
    audio_warning();
    roll_make_ack();
  }
  const roll_offer_t offer0 = s_roll_offer;
  const bool making0 = s_roll_making, active0 = s_roll_active_seen;
  roll_ui_refresh();
  if (offer0 != s_roll_offer || making0 != s_roll_making || active0 != s_roll_active_seen ||
      mk.state == ROLL_MAKE_FAILED) {
    ui_render(render_screen, NULL);
  }
}
