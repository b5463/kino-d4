/* ui.c, part: hit testing. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Hit testing                                                         */
/* ------------------------------------------------------------------ */

static bool in(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static int hit_dialog(int x, int y) {
  dlg_spec_t d;
  dialog_spec(&d);
  const bool sub = d.sub != NULL;
  for (int i = 0; i < dlg_rows(); i++) {
    if (in(x, y, DLG_ROW_X, DLG_ROW_Y(sub, i), DLG_ROW_W, DLG_ROW_H)) return dlg_item_at(i);
  }
  return -1;
}

/*
 * The header band. The whole of it goes back - a band is a bigger target
 * than any button - except the page pair on the gallery, whose targets run
 * the band's full height and split down the gap between them, with half a
 * cluster gap of slop on either side so a thumb landing on a bevel turns the
 * page rather than leaving the screen. The chip, when one is drawn, is its
 * own target inside the plate and opens STATUS (hd_chip_at()).
 */
static int hit_header(screen_t s, int x) {
  if (hd_chip_at(s, x)) return IT_CHIP;
  if (hd_paging(s)) {
    const int px = hd_prev_x(), nx = hd_next_x();
    const int lo = (px < nx ? px : nx), hi = (px < nx ? nx : px) + HD_BTN_W;
    if (x >= lo - HD_BTN_GAP / 2 && x < hi + HD_BTN_GAP / 2) {
      const int split = lo + HD_BTN_W + PAIR_GAP / 2;
      const int left_item = px < nx ? G_IT_PREV : G_IT_NEXT;
      const int right_item = px < nx ? G_IT_NEXT : G_IT_PREV;
      return x < split ? left_item : right_item;
    }
  }
  return IT_BACK;
}

/* A drawn button, its slop, and the run from it to the hand's edge: on the
 * two screens whose chrome sits on picture, the margin outside the button is
 * a target too, because nothing else is there. */
static bool hit_hand_button(int x, int y, int bx, int by, int bw, int bh) {
  if (in(x, y, bx - HIT_SLOP, by - HIT_SLOP, bw + 2 * HIT_SLOP, bh + 2 * HIT_SLOP)) return true;
  if (y < by - HIT_SLOP || y >= by + bh + HIT_SLOP) return false;
  return s_right_hand ? x >= bx + bw : x < bx;
}

/*
 * A control drawn dead takes no press: no launch shade under the finger and
 * no tick, because the shade says the camera is about to do it. The release
 * still answers, with the toast that says why. SEND TO ROLL off a Roll is the
 * one: it showed the shade and ticked, then refused.
 */
static bool press_dead(int item) {
  if (s_dialog != DLG_NONE) return false;
  /* The keyboard's dead keys: nothing to delete, too short to join, no
   * case on the symbols layer. LOOK AGAIN while the radio is looking. */
  if (s_screen == SCR_WIFI_KEY) {
    return (item == KB_IT_DEL && s_kb.len == 0) || (item == KB_IT_JOIN && s_kb.len < PURE_WPA_PASSPHRASE_MIN) ||
           (item == KB_IT_SHIFT && s_kb.symbols);
  }
  if (s_screen == SCR_WIFI && item == WF_IT_SCAN) return s_wf_seen_state == (int)NET_WIFI_SCANNING;
  if (s_screen == SCR_ROLL && item == RL_IT_ACT) return s_roll_making;
  return s_screen == SCR_PHOTO && item == P_IT_ROLL && !roll_state_active();
}

static int hit_test(int x, int y) {
  /* A dialog takes every press on the glass, wherever it lands. One line
   * here rather than a guard on every control, because a guard that has to be
   * remembered on every new control is a guard that will be forgotten on
   * one. */
  if (s_dialog != DLG_NONE) return hit_dialog(x, y);

  switch (s_screen) {
    case SCR_MENU:
      /* From menu_rect(), the same function that drew them: the card and the
       * five rows are different sizes now and a fixed W/H hit map would land
       * a press on the wrong one. */
      for (int i = 0; i < 6; i++) {
        int tx, ty, tw, th;
        menu_rect(i, &tx, &ty, &tw, &th);
        if (in(x, y, tx, ty, tw, th)) return i;
      }
      return -1;

    case SCR_SHOOT:
      /* The plate, its slop, and the corner beyond it to the hand's edge:
       * every part of that looks pressable because it is, and the picture
       * under it is the one part of the finder nobody frames with. */
      /* The view button first, on its drawn face: MENU's slop reaches across
       * the gap between the two, and a press on VIEW's face is VIEW's. */
      if (in(x, y, sh_view_x(), SH_VIEW_Y, SH_VIEW_W, SH_VIEW_H)) return SH_IT_VIEW;
      if (hit_hand_button(x, y, sh_back_x(), SH_BACK_Y, SH_BACK_W, SH_BACK_H)) return SH_IT_BACK;
      /* VIEW's own slop, on the three sides MENU does not have. */
      if (in(x, y, sh_view_x() - HIT_SLOP, SH_VIEW_Y - HIT_SLOP, SH_VIEW_W + 2 * HIT_SLOP,
             SH_VIEW_H + 2 * HIT_SLOP))
        return SH_IT_VIEW;
      /* The decisions group on the bar, as one control. Its extent was set
       * by the draw. */
      if (y >= UI_H - SH_LOOK_HIT_H && x >= s_sh_set_x0 && x < s_sh_set_x1) return SH_IT_LOOK;
      /* The timer panel, in the same 52 px band and out to the hand's edge:
       * the margin beyond it is nothing else's. */
      if (y >= UI_H - SH_LOOK_HIT_H && (s_right_hand ? x >= s_sh_set_x1 : x < s_sh_set_x0))
        return SH_IT_TIMER;
      /* A dead pane's button, on the panes the draw put one on: the face
       * only, from the layout the draw used. */
      for (int i = 0; i < 4; i++) {
        if (!(s_sh_dead & (1u << i))) continue;
        int ly, bx, by;
        sh_dead_layout(i, &ly, &bx, &by);
        if (in(x, y, bx, by, SH_DEAD_BTN_W, SH_DEAD_BTN_H)) return SH_IT_PANE0 + i;
      }
      /* The SHOOT button, after the panes' own buttons: its slop is the
       * picture's, and a dead pane's face is that pane's. */
      if (s_sh_fire && hit_hand_button(x, y, sh_fire_x(), SH_FIRE_Y, SH_FIRE_W, SH_FIRE_H)) return SH_IT_FIRE;
      return -1;

    case SCR_PHOTO: {
      if (hit_hand_button(x, y, hd_btn_x(), HD_BTN_Y, HD_BTN_W, HD_BTN)) return IT_BACK;
      /* The same PH_BTN_Y/PH_BTN_W the draw uses. */
      const int cx = ph_col_x();
      if (in(x, y, cx, PH_BTN_Y(0), PH_BTN_W, PH_BTN_H)) return P_IT_DELETE;
      if (in(x, y, cx, PH_BTN_Y(1), PH_BTN_W, PH_BTN_H)) return P_IT_ROLL;
      if (in(x, y, cx, PH_BTN_Y(2), PH_BTN_W, PH_BTN_H)) return P_IT_FAV;
      if (in(x, y, cx, PH_PN_Y, PH_PN_W, PH_PN_H)) return P_IT_PREV;
      if (in(x, y, cx + PH_PN_W + PH_BTN_GAP, PH_PN_Y, PH_PN_W, PH_PN_H)) return P_IT_NEXT;
      return -1;
    }

    default: break;
  }

  /* Every other screen has the standard header, and the whole of it goes
   * back: a 26 px chevron is a smaller target than a thumb is wide. The
   * gallery's page pair is the exception, and hit_header() carries it. */
  if (y < HEAD_H) return hit_header(s_screen, x);

  switch (s_screen) {
    case SCR_LOOK: {
      /* The same three helpers the drawing uses, so a block moved there moves
       * here. This screen has had a hit map outlive its layout twice. */
      const bool quad = mode_is_quad();

      /* The picker, at the hero card's foot on the hand's side. */
      const int by = lk_pick_y(quad);
      if (in(x, y, lk_prev_x(), by, LK_PICK_BTN, LK_PICK_BTN)) return LK_IT_PREV;
      if (in(x, y, lk_next_x(), by, LK_PICK_BTN, LK_PICK_BTN)) return LK_IT_NEXT;

      /* The columns under it, in the order the draw put them. With no flash
       * there are two and no FLASH item can be hit. */
      const int ty = lk_trio_y(quad) + LK_CAP_H;
      static const int BASE[3] = {LK_IT_MODE, LK_IT_FLASH, LK_IT_COLOR};
      static const int COUNT[3] = {2, 3, 2};
      if (y >= ty && y < ty + LK_CTL_H) {
        for (int c = 0; c < lk_cols(); c++) {
          const int g = lk_group_of_col(c);
          const int cx = lk_col_x(c);
          const int cw = lk_col_w() / COUNT[g];
          for (int i = 0; i < COUNT[g]; i++) {
            if (in(x, y, cx + i * cw, ty, cw, LK_CTL_H)) return BASE[g] + i;
          }
        }
      }

      /* And the target row, in QUAD. */
      if (quad) {
        const int gy = lk_tgt_y(quad) + LK_CAP_H;
        if (y >= gy && y < gy + LK_CTL_H) {
          const int cw = LK_W / 5;
          for (int i = 0; i < 5; i++) {
            if (in(x, y, PAGE_M + i * cw, gy, cw, LK_CTL_H)) return LK_IT_TARGET + i;
          }
        }
      }
      return -1;
    }
    case SCR_GALLERY: {
      if (gallery_total() == 0) return -1;
      for (int i = 0; i < GALLERY_PAGE; i++) {
        int gx, gy;
        gal_origin(i, &gx, &gy);
        /* The tile itself: the facts are on it now, not in a strip under it. */
        if (in(x, y, gx, gy, G_TILE_W, G_TILE_H)) return i;
      }
      /* PREV and NEXT are in the header and were tested above, before the
       * band's own back target. */
      return -1;
    }
    case SCR_SETTINGS: {
      const int rows = settings_rows();
      for (int i = 0; i < rows; i++)
        if (in(x, y, LIST_X, LIST_Y + i * ROW_H, LIST_W, ROW_H)) return i;
      return -1;
    }

    case SCR_DISPLAY: {
      /* The same table the draw walks, and the same cw arithmetic
       * draw_segments() uses, so a band with five segments is tested at five
       * segments rather than at the three the old literal assumed. */
      for (int r = 0; r < DSP_ROWS; r++) {
        const int by = DSP_BAND_Y(DSP_ROW[r].line);
        if (y < by || y >= by + DSP_BAND_H) continue;
        const int bx = dsp_band_x(r), cw = dsp_band_w(r) / DSP_ROW[r].count;
        for (int i = 0; i < DSP_ROW[r].count; i++) {
          if (in(x, y, bx + i * cw, by, cw, DSP_BAND_H)) return DSP_ROW[r].base + i;
        }
      }
      return -1;
    }
    case SCR_SOUND: {
      /* The picker's buttons before the row they sit in, or the row would
       * swallow them. The rest of row 0 is not a target - the row is a label
       * and a value, and only the arrows do anything. */
      const int by = sn_btn_y();
      if (in(x, y, sn_prev_x(), by, SN_BTN, SN_BTN)) return SN_IT_PREV;
      if (in(x, y, sn_next_x(), by, SN_BTN, SN_BTN)) return SN_IT_NEXT;
      if (in(x, y, LIST_X, SN_ROW_Y(1), LIST_W, ROW_H)) return SN_IT_SHUTTER;
      if (in(x, y, LIST_X, SN_ROW_Y(2), LIST_W, ROW_H)) return SN_IT_BUTTON;
      for (int i = 0; i < 3; i++)
        if (in(x, y, sn_vol_seg_x(i), sn_vol_band_y(), sn_vol_seg_w(), SN_VOL_H))
          return SN_IT_VOL + i;
      return -1;
    }
    case SCR_STORAGE:
      /* Rows 0..2 are readings and take no press. The two that act are drawn
       * at 3 and 4, so the item number is the row minus three - one place, so
       * the draw and the hit test cannot disagree about which of two
       * destructive rows was pressed. */
      for (int i = 0; i < ST_IT_COUNT; i++)
        if (in(x, y, LIST_X, ST_ACT_Y(i), LIST_W, ROW_H)) return i;
      return -1;

    case SCR_STATUS:
      for (int k = 0; k < sts_action_count(); k++) {
        const int ay = sts_action_y(k);
        if (ay >= 0 && in(x, y, LIST_X, ay, LIST_W, STS_ACT_H)) return k;
      }
      return -1;

    case SCR_CONNECTION:
      if (in(x, y, cn_tz_minus_x(), CN_TZ_Y, CN_TZ_BTN, CN_TZ_H)) return CN_IT_TZ_MINUS;
      if (in(x, y, cn_tz_plus_x(), CN_TZ_Y, CN_TZ_BTN, CN_TZ_H)) return CN_IT_TZ_PLUS;
      /* Only when the draw put the button there (s_cn_wifi). */
      if (s_cn_wifi && in(x, y, LIST_X, CN_NOTE_Y, LIST_W, CN_WIFI_H)) return CN_IT_WIFI;
      return -1;

    case SCR_WIFI:
      for (int i = 0; i < s_wf_n; i++)
        if (in(x, y, LIST_X, WF_ROW_Y(i), LIST_W, WF_ROW_H)) return i;
      if (in(x, y, LIST_X, WF_ROW_Y(WF_IT_SCAN), LIST_W, WF_ROW_H)) return WF_IT_SCAN;
      return -1;

    case SCR_WIFI_KEY: return kb_hit(x, y);

    case SCR_ROLL:
      if (s_roll_btn_y >= 0 && in(x, y, RL_BTN_X, s_roll_btn_y, RL_BTN_W, RL_BTN_H)) return RL_IT_ACT;
      return -1;

    case SCR_PAIR:
      if (s_pair_view.state == ROLL_PAIR_FAILED && in(x, y, RL_BTN_X, PR_BTN_Y, RL_BTN_W, RL_BTN_H))
        return PR_IT_RETRY;
      return -1;

    case SCR_POWER:
      for (int i = 0; i < PW_IT_COUNT; i++)
        if (in(x, y, LIST_X, LIST_Y + i * ROW_H, LIST_W, ROW_H)) return i;
      return -1;

    default: return -1;
  }
}
