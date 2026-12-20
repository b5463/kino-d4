/* ui.c, part: draw_placed, render_start, open_frame, go and go_back, item_count. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Navigation                                                          */
/* ------------------------------------------------------------------ */

static void fire_shutter(void);
static void shutter_now(void);

/* MOTION_OPEN_MS and MOTION_BACK_MS are in ui_motion.h, included at the
 * top: the photograph screen's page step starts a move and is declared long
 * before this section. */


/**
 * A row becoming a screen.
 *
 * The row IS the screen's header, from the first frame.
 *
 * That sentence is the whole design and it took three wrong answers to find.
 * The first slid two finished frames past each other, which is all a
 * compositor can do, so the word on the card could not grow with it. The
 * second drew the move here and flew the word to where the title would be -
 * better, and still wrong, because for most of the move the screen was a
 * large empty rectangle of the pressed row's orange with a small label in the
 * corner of it, and a big flat field of accent is the loudest thing an
 * interface can put on a panel.
 *
 * What the reference actually does is simpler than either. The destination is
 * revealed INSIDE the growing card, cropped to it and anchored to its top
 * edge - so at the first frame the row's rectangle is filled with the top
 * 50 px of the screen it opens, which is that screen's header, with its title
 * in it. The header then rises and unrolls into the whole page. Nothing has
 * to travel and nothing has to be retypeset: the title was always in the
 * right place, because the card's top edge is where the header lives.
 *
 * Two things sell it:
 *
 *   the row's colour   washes off over the first third, so the card visibly
 *                      starts as the thing that was touched and becomes the
 *                      thing that was opened
 *   the list parts     everything above lifts and everything below drops, as
 *                      two rigid blocks on the card's own curve
 *
 * The blocks were staggered per row once. It tore: a near row starting before
 * a far one overtook it, so the card clipped the menu's own card and the gaps
 * between rows went uneven for the length of the move. A stagger is a
 * flourish and this is a single gesture; it moves as one thing now.
 *
 * The caller stashes the frame the card holds - see go() for why it cannot be
 * stashed here.
 */
/*
 * One frame of the open move, at phase `t` (0 = the row, 1 = the screen).
 *
 * Lifted out of the loop so the renderer can price it. A transition's cost is
 * not one number: this frame draws five sliding cards and a blit-plus-scrim
 * whose area grows from one row to the whole panel, so the last frame does
 * several times the work of the first. Time-based interpolation over a cost
 * curve like that is what "choppy" actually means - the frames are not late
 * on average, they are late at the end, and the end is where the eye is.
 */
/**
 * Draw something through a view: its own (0, 0) lands at canvas (dx, dy), and
 * only the canvas rectangle (cx, cy, cw, ch) is drawn. Nested inside the
 * current target's window, so it works on the whole canvas and on one tile
 * alike, and the drawing code needs to know nothing about either.
 */
static void draw_placed(void (*draw)(void), int dx, int dy, int cx, int cy, int cw, int ch) {
  const gfx_target_t *t = gfx_target();
  int x0 = cx > t->x0 ? cx : t->x0, y0 = cy > t->y0 ? cy : t->y0;
  int x1 = cx + cw < CV_X1(t) ? cx + cw : CV_X1(t);
  int y1 = cy + ch < CV_Y1(t) ? cy + ch : CV_Y1(t);
  if (x0 >= x1 || y0 >= y1) return;
  if (s_dl.rec) {
    /* Recording: the view becomes each command's shift and clip. */
    const int16_t sx = s_dl.sx, sy = s_dl.sy, cx0 = s_dl.cx0, cy0 = s_dl.cy0, cx1 = s_dl.cx1,
                  cy1 = s_dl.cy1;
    s_dl.sx = (int16_t)dx; s_dl.sy = (int16_t)dy;
    s_dl.cx0 = (int16_t)x0; s_dl.cy0 = (int16_t)y0; s_dl.cx1 = (int16_t)x1; s_dl.cy1 = (int16_t)y1;
    draw();
    s_dl.sx = sx; s_dl.sy = sy; s_dl.cx0 = cx0; s_dl.cy0 = cy0; s_dl.cx1 = cx1; s_dl.cy1 = cy1;
    return;
  }
  const gfx_target_t view = {cv_ptr(t, x0, y0), x0 - dx, y0 - dy, x1 - x0, y1 - y0, t->stride};
  gfx_target_view(&view);
  draw();
  gfx_target_view(NULL);
}

/* The screen inside the card, whichever it is, drawn as that screen. */
static void draw_card_screen(void) {
  const screen_t keep = s_screen;
  s_screen = s_anim.card;
  draw_screen();
  s_screen = keep;
}
/* The card as the picture of its screen taken at the start of the move. */
static void draw_stash_copy(void) {
  const uint16_t *px = gfx_stash_px();
  if (px != NULL) blit_rows(px, UI_W, 0, 0, UI_W, UI_H);
}

/*
 * One frame of a row becoming a screen, or a screen becoming a row again.
 *
 * DRAWN, not composited. This used to blit the two ends of the move out of
 * retained copies in PSRAM - the menu from one, the arriving screen from
 * another - which cost a read of most of the screen on every frame, on the
 * bus that is this board's limit, and two whole renders plus a rotate before
 * the first frame could show. Now the menu's columns and the screen inside
 * the card are drawn with their own screen code through a moved, clipped
 * view (draw_placed), straight into the tile being rendered. Nothing is read
 * back, nothing is prepared, and a frame costs what its pixels cost to draw.
 */
/*
 * One frame of the start (#245), at `*ctx` ms from its first frame.
 *
 * Two clocks: ms from the first frame for the mark and the cells, and the
 * build's own `b` from the frame it began, in the full build's ms however
 * long this one runs (a finger shortens it, every beat in step). Pure:
 * everything it reads anim_tick() wrote before the frame, and a cell is
 * filled from st_fill[], never from the link.
 *
 * The last frame of the build is the menu, pixel for pixel: the rows at
 * rest, the card's face, its words in K_ACCENT_INK and the cells where
 * menu_words() puts the four-mark. host_preview checks it on both hands.
 */
/* The mark through a view: draw_placed() clips it to one quarter. */
static uint16_t s_st_mark_ink;
static void draw_start_mark(void) { odd_mark(0, s_st_mark_ink); }

/*
 * #280, the third start. Nothing fades and nothing travels: every change is a
 * cut on its own frame.
 *
 * The wait. The whole glass is the launch shade with the ODD JOBS mark on its
 * centre in the shade's ink. The glass is four quarters, one a lens, CAM1 top
 * left, each with its number in its outer corner. A quarter cuts to the page
 * when its lens answers, and the mark is cut where the quarters meet: the
 * shade's ink over a quarter still waiting, K_INK over one that is in. A
 * lens silent at MOTION_START_WAIT_MS cuts its quarter to K_FAULT. So the
 * four-mark is the size of the glass, and a lens is told by its place, its
 * number and its cut, not by a colour alone.
 *
 * The build. The numbers go. The plate drops from the top edge in four steps
 * of a quarter of its height, the mark goes as the first row lands, the rows
 * land one a step from the top, the plate's four-mark lands with its last
 * step and its words last.
 */
static void render_start(void *ctx) {
  const int32_t ms = *(const int32_t *)ctx;
  const float b = s_anim.st_exit < 0 ? -1.0f
                                     : (float)(ms - s_anim.st_exit) * (float)MOTION_START_BUILD_MS /
                                           (float)start_build_ms();
  fill(0, 0, UI_W, UI_H, K_GROUND);

  int cx, cy, cw, ch;
  menu_rect(0, &cx, &cy, &cw, &ch);

  if (b < 0.0f) {
    const int qw = UI_W / 2, qh = UI_H / 2;
    const bool numbered = ms >= MOTION_START_SLOTS_FROM_MS;
    const bool waited = ms >= MOTION_START_WAIT_MS;
    for (int k = 0; k < 4; k++) {
      const int qx = (k % 2) * qw, qy = (k / 2) * qh;
      const bool in = start_cell_k(k, ms) > 0.0f;
      const bool lost = !in && waited && ((s_anim.st_missing >> k) & 1u);
      const uint16_t face = in ? K_GROUND : lost ? K_FAULT : K_ACCENT;
      const uint16_t ink = in ? K_INK : lost ? K_GROUND : K_ACCENT_INK;
      fill(qx, qy, qw, qh, face);
      if (numbered) {
        char n[4];
        snprintf(n, sizeof n, "%02d", k + 1);
        const int nw = ST_NUM_SC * text_w(K_TYPE_TITLE, n), nh = ST_NUM_SC * K_TYPE_TITLE->line_h;
        text_big(K_TYPE_TITLE, k % 2 ? UI_W - MZ_PAD - nw : MZ_PAD, k / 2 ? UI_H - PAGE_M - nh : PAGE_M, n,
                 ink, ST_NUM_SC);
      }
      s_st_mark_ink = ink;
      draw_placed(draw_start_mark, 0, 0, qx, qy, qw, qh);
    }
    return;
  }

  /* The plate: a quarter of its height a step, from the top edge. */
  const int step = MOTION_START_TRAVEL_MS / 6;
  int n = b < (float)MOTION_START_TRAVEL_FROM_MS ? 0 : 1 + (int)((b - (float)MOTION_START_TRAVEL_FROM_MS) / (float)step);
  if (n > 4) n = 4;
  if (n > 0) fill(cx, cy, cw, n < 4 ? ch * n / 4 : ch, K_ACCENT);
  if (b < (float)MOTION_START_ROWS_FROM_MS + (float)(MOTION_START_ROWS_MS / 6)) odd_mark(0, K_INK);

  /* The rows, one a step, each whole on the frame it lands. */
  for (int i = 1; i < 6; i++) {
    if (b < (float)MOTION_START_ROWS_FROM_MS + (float)(i * (MOTION_START_ROWS_MS / 6))) continue;
    int x, y, w, h;
    menu_rect(i, &x, &y, &w, &h);
    draw_placed(draw_menu, 0, 0, x, y, w, h);
  }
  if (n < 4) return;

  /* The plate's four-mark, as menu_words() puts it: a lens that answered is
   * a filled cell, one that did not an outline. A lens heard during the
   * build fills over what is left of it (start_cell_k()). */
  int gx, gy;
  card_mark_at(cx, cy, cw, &gx, &gy);
  for (int k = 0; k < 4; k++) {
    const int x = gx + (k % 2) * (MZ_MARK_CELL + MZ_MARK_GAP), y = gy + (k / 2) * (MZ_MARK_CELL + MZ_MARK_GAP);
    const int fk8 = (int)(start_cell_k(k, ms) * 255.0f + 0.5f);
    if (fk8 > 0) fill(x, y, MZ_MARK_CELL, MZ_MARK_CELL, mix_even(K_ACCENT, K_ACCENT_INK, fk8));
    frame(x, y, MZ_MARK_CELL, MZ_MARK_CELL, MZ_MARK_KEY, K_ACCENT_INK);
  }
  if (b >= (float)MOTION_START_WORDS_FROM_MS) menu_words(0, cx, cy, cw, ch, K_ACCENT_INK, true, false);
}

/*
 * The row move's curve at p, the card's progress toward the full screen (1)
 * from the row (0). Opening, p is the move's time; going back it is 1 - time.
 *
 * By hand the curve is applied to the time and flipped for the direction, so
 * a back move leaves fast and settles into the row. motion_by_hand(p) going
 * back would start dead and slam the card into the row at the end. Untouched,
 * smootherstep, which is symmetric and needs no flip.
 */
static float move_ease(float p) {
  if (!s_anim.by_hand) return ease_ui(p);
  return s_anim.opening ? motion_by_hand(p) : 1.0f - motion_by_hand(1.0f - p);
}

static void open_frame(int row, float t) {
  int rx, ry, rw, rh;
  menu_rect(row, &rx, &ry, &rw, &rh);
  /* The colour the card wears while the wash is on it: the pressed face on
   * the way in, the RESTING face on the way back - so the last frame of a
   * back move is the row as it will sit, and the settled menu that follows
   * changes nothing. It landed on the pressed colour before, and snapped. */
  const uint16_t tint = menu_face(row, s_anim.opening);

  const float e = move_ease(t);
  int ox = lerpi(rx, 0, e), oy = lerpi(ry, 0, e);
  int ow = lerpi(rw, UI_W, e), oh = lerpi(rh, UI_H, e);
  if (ox < 0) ox = 0;
  if (oy < 0) oy = 0;
  if (ow > UI_W - ox) ow = UI_W - ox;
  if (oh > UI_H - oy) oh = UI_H - oy;

  /*
   * The ground, only where it will still be ground.
   *
   * This cleared the whole canvas and then drew the growing card over most
   * of it. The card's rectangle is drawn whole by draw_card_screen() below,
   * so only the four bands round it need the ground - nothing at the start
   * of the move, everything but a shrinking frame as it goes.
   */
  fill(0, 0, UI_W, oy, K_GROUND);
  fill(0, oy + oh, UI_W, UI_H - oy - oh, K_GROUND);
  fill(0, oy, ox, oh, K_GROUND);
  fill(ox + ow, oy, UI_W - ox - ow, oh, K_GROUND);

  /*
   * The menu, parting - drawn through moved views of the menu's own drawing.
   *
   * Everything that is not the touched item is a rigid block: it translates
   * and nothing about it changes, so each block is the menu drawn with its
   * origin moved and clipped to where the block now is.
   *
   * Two columns, so two kinds of parting. Opening the card, the rows column
   * leaves as one block toward its own edge. Opening a row, the card leaves
   * toward ITS edge while the rows above lift and the rows below drop - the
   * list still parts around the row, and the card gets out of the way
   * sideways, which is the direction it has.
   */
  {
    int cx0, cy0, cw0, ch0, r5x, r5y, r5w, r5h;
    menu_rect(0, &cx0, &cy0, &cw0, &ch0);
    menu_rect(5, &r5x, &r5y, &r5w, &r5h);
    /* #280: one column, so one kind of parting. Everything above the touched
     * item lifts off the top and everything below it drops off the foot, the
     * plate with the rows above. Opening the plate, the five rows drop. */
    const int travel = (int)(e * (float)UI_H);
    const int top_h = ry - cy0;
    if (top_h > 0) draw_placed(draw_menu, 0, -travel, 0, cy0 - travel, UI_W, top_h);
    const int bot_y = ry + rh;
    const int bot_h = (r5y + r5h) - bot_y;
    if (bot_h > 0) draw_placed(draw_menu, 0, travel, 0, bot_y + travel, UI_W, bot_h);
  }

  /* The screen, drawn into the card and hung from its top edge: its row 0 at
   * the card's row oy, its columns where they are, cut to the card. */
  draw_placed(s_anim.snap ? draw_stash_copy : draw_card_screen, 0, oy, ox, oy, ow, oh);

  /*
   * The row's colour, washing off - and the row's own words with it.
   *
   * The first frame used to paint the card in the pressed colour and the
   * label was simply gone: it had been on the row and now the row was a
   * plate. The words are drawn over the wash in an ink that fades with it,
   * so they dissolve into the screen arriving beneath them. On the way back
   * they condense out of it, in the resting ink, onto the resting face.
   *
   * By hand the card outruns the clock: on the move's time the wash would
   * still sit on a card 71 % of the way out, and a back move would land and
   * then turn back into a row. So it follows the card. On an open it is gone
   * by the time the card is halfway out: a fifth, as on the untouched move,
   * was two frames on the fast start of the curve, and the pink cut out.
   * Going back it condenses over the card's last fifth, where the curve is
   * slow, and is whole on the frame the card lands.
   */
  const float wash = 1.0f - (s_anim.by_hand ? span01(e, 0.0f, s_anim.opening ? 0.5f : 0.22f)
                                            : span01(t, 0.0f, 0.34f));
  if (wash > 0.01f) {
    const int k = (int)(wash * 255.0f);
    scrim(ox, oy, ow, oh, tint, k);
    menu_words(row, rx, ry, rw, rh, mix(tint, menu_ink(row, s_anim.opening), k), true, true);
  }

  /* The rest of an undim or a wake, carried by the move (go()): over
   * everything, as draw_screen() lays the dim. */
  if (s_anim.scrim_k > 0) scrim(0, 0, UI_W, UI_H, K_GROUND, s_anim.scrim_k);
}

static void open_anim(int row, bool opening, screen_t card, int ms) {
  anim_start_open(row, opening, card, ms);
}

/** Which menu row leads to `s`, or -1 if none does. */
static int menu_item_of(screen_t s) {
  for (int i = 0; i < 6; i++) {
    if (MENU_DEST[i] == s) return i;
  }
  return -1;
}

/*
 * Going somewhere, and the motion that says so.
 *
 * Two sentences, and which one is true depends on what you touched:
 *
 *   you opened this row          the screen unfolds out of the row
 *   you went one level deeper    the screen pushes in from the right
 *
 * The first is the better sentence wherever it is available, because the menu
 * is a list of things that open rather than a stack of screens: the row you
 * touched becomes the thing you are looking at, and going back puts it away
 * where you found it. The push is what is left over - the moves between
 * screens with no row behind them - and it carries the tree's one direction,
 * deeper is rightward.
 *
 * A dissolve would say neither. It says "this changed", which is all it can
 * say, and on a device with one screen and no window chrome the thing you
 * most need to know is where you are and how to get back.
 */
/*
 * Whether the scrim on the glass is on its way off: a lift running, or the
 * stage back to AWAKE with no sleep pending while a scrim is still drawn - a
 * press on a dimmed or a sleeping screen, which this pass would answer with
 * a lift. power_activity() sets the stage on the task that saw the press,
 * before the key reaches this one.
 */
static bool scrim_leaving(void) {
  if (s_lift_us != 0) return true;
  if (s_dim_k <= 0 && s_lift_mark <= 0) return false;
  power_state_t p;
  power_get(&p);
  return p.stage == POWER_AWAKE && !power_sleep_pending();
}

/*
 * A pending move takes the scrim at `k`, to finish over `ms` of the move,
 * and nothing else lifts it: the pass skips lift_step while a move runs. Only
 * a row move draws it (open_frame); a slide carries its scrim in the
 * snapshot. Never lowers what the move already carries.
 */
static void move_takes_scrim(int k, int32_t ms) {
  s_lift_us = 0;
  s_dim_k = 0;
  s_lift_mark = 0;
  if (s_anim.kind != ANIM_OPEN || k <= s_anim.scrim0) return;
  s_anim.scrim0 = k;
  s_anim.scrim_k = k;
  s_anim.scrim_ms = ms;
}

static void go(screen_t s, int ms) {
  if (s == SCR_GALLERY) gallery_refresh();
  if (s == SCR_CONNECTION) wifi_saved_refresh(); /* before the move draws it */
  /* WI-FI opened from CONNECTION looks; back from the keyboard it shows the
   * list the person chose from. Both read it before the move draws it. */
  if (s == SCR_WIFI) {
    if (s_screen == SCR_CONNECTION) wifi_scan_begin();
    wifi_list_refresh();
  }
  /* Every way off the keyboard takes the passphrase with it, before the
   * leaving screen is drawn for the slide. */
  if (s_screen == SCR_WIFI_KEY && s != SCR_WIFI_KEY) kb_wipe();
  /* ROLL reads what it can offer before the move draws it. Every way off
   * PAIR ends the pairing: the code is only good while it is on the glass. */
  if (s == SCR_ROLL) roll_ui_refresh();
  if (s_screen == SCR_PAIR && s != SCR_PAIR) roll_pair_cancel();
  /* The panes' settling clock: see SH_SETTLE_US. */
  if (s == SCR_SHOOT && s_screen != SCR_SHOOT) s_shoot_since_us = esp_timer_get_time();
  if (s_screen == SCR_PHOTO && s != SCR_PHOTO) photo_release();

  const screen_t from = s_screen;
  /* LOOK opened from the finder returns to the finder: that is a step back
   * too, and the slide has to say so. */
  const bool back = SCREEN_PARENT[from] == s || (from == SCR_LOOK && s == SCR_SHOOT) ||
                    (from == SCR_PHOTO && s == SCR_SHOOT && s_review_from_shot) ||
                    (from == SCR_STATUS && s == s_status_from);
  /* The row this move is about: the one being opened, or the one being put
   * back. Either way it is the menu row for whichever end is not the menu. */
  const int row = from == SCR_MENU ? menu_item_of(s) : (back && s == SCR_MENU ? menu_item_of(from) : -1);

  const bool opening = from == SCR_MENU;

  /* Read before the leaving screen is drawn: it goes into the snapshot with
   * the scrim the glass is showing. */
  const bool leaving = scrim_leaving();

  /*
   * A row move is drawn from state and needs nothing prepared: its first
   * frame follows the release by one pass. The push between two screens
   * with no row behind them still composites, so it gets the screen being
   * left into the canvas - while s_screen still names it and the pressed
   * control is still pressed - and the snapshot it starts from.
   */
  if (row < 0) {
    gfx_render_canvas(render_screen, NULL);
    gfx_snapshot();
  }

  /*
   * A scrim on its way off ends here, and the move carries what is left of
   * it. The pass skips lift_step while a move runs, so a lift left going
   * would land after the move as one step, and a lift started on this pass
   * would draw the landed frame dark and cut on the next.
   *
   * The slide carries it in its snapshot: the leaving screen was drawn above
   * with the scrim, the arriving one is drawn clear below. The row move has
   * no snapshot - open_frame() draws the menu and the card from state - so it
   * takes the level as s_anim.scrim0 and finishes it over MOTION_UNDIM_MS
   * (MOTION_WAKE_MS from darker than a dim: a wake) through s_anim.scrim_k.
   * A dim still arriving or a sleep winding down keeps its scrim.
   */
  const int carry = leaving ? s_dim_k : 0;
  if (leaving) {
    s_lift_us = 0;
    s_dim_k = 0;
    s_lift_mark = 0;
  }

  /* The chip on LOOK leads to STATUS and back: LOOK still remembers the
   * finder across that, and forgets it if STATUS is left any other way. */
  if (from == SCR_LOOK && s != SCR_LOOK && s != SCR_STATUS) s_look_from_shoot = false;
  if (from == SCR_STATUS && s != SCR_STATUS) {
    if (s != SCR_LOOK) s_look_from_shoot = false;
    s_status_from = SCR_COUNT;
  }
  if (from == SCR_PHOTO && s != SCR_PHOTO) s_review_from_shot = false;
  s_screen = s;
  s_pressed = -1;

  if (row >= 0) {
    /* Inside the card: the screen arriving when a row opens, the screen being
     * left when it closes. */
    open_anim(row, opening, opening ? s : from, ms);
    if (carry > 0) move_takes_scrim(carry, carry > DIM_SCRIM_K ? MOTION_WAKE_MS : MOTION_UNDIM_MS);
  } else {
    /* Beside the parent, not out of a row: the drawn slide (anim_start_slide).
     * The leaving screen is on the canvas and in the snapshot from above. */
    anim_start_slide(s, !back, ms);
  }
  /* The finder stops with the move that leaves it, not after it. ui_pass()
   * returns early while a move runs, so its viewfinder_run() came 340 ms
   * late and the four lenses kept sending and decoding previews under the
   * move's frames: the back move out of SHOOT ran at 45 fps where every
   * other row's ran at 58 to 63. After the stash above: it is drawn from the
   * tiles. The pumps finish the frame they are on and take no other. */
  if (from == SCR_SHOOT && s != SCR_SHOOT) viewfinder_run(false);
}

static void go_back(void) {
  /* One level up, deterministically. Back on the viewfinder and back on the
   * menu both land on the menu, which is the camera's home. Three routes
   * remember where they came from. Two go back to the finder: LOOK opened
   * off the finder's own bar, and the review after a shot. STATUS opened
   * from a header's chip goes back to that header's screen. */
  if ((s_screen == SCR_LOOK && s_look_from_shoot) || (s_screen == SCR_PHOTO && s_review_from_shot)) {
    go(SCR_SHOOT, MOTION_BACK_MS);
    return;
  }
  if (s_screen == SCR_STATUS && s_status_from != SCR_COUNT) {
    go(s_status_from, MOTION_BACK_MS);
    return;
  }
  go(SCREEN_PARENT[s_screen], MOTION_BACK_MS);
}

/* Number of focusable items on a screen. */
static int item_count(screen_t s) {
  switch (s) {
    case SCR_MENU: return 6;
    case SCR_SHOOT: return 3;
    /* The TARGET row is the last band, so WIGGLE simply stops short of it
     * and every index below keeps its meaning in both modes. */
    case SCR_LOOK: return mode_is_quad() ? LK_IT_COUNT : LK_IT_TARGET;
    case SCR_GALLERY: return gallery_pages() > 1 ? 8 : GALLERY_PAGE;
    case SCR_PHOTO: return 3;
    case SCR_SETTINGS: return settings_rows();
    case SCR_DISPLAY: return DSP_IT_COUNT;
    case SCR_CONNECTION: return CN_IT_COUNT;
    case SCR_SOUND: return SN_IT_COUNT;
    case SCR_STORAGE: return ST_IT_COUNT;
    case SCR_POWER: return PW_IT_COUNT;
    case SCR_WIFI: return WF_IT_COUNT;
    case SCR_WIFI_KEY: return KB_IT_COUNT;
    case SCR_ROLL: return s_roll_btn_y >= 0 ? RL_IT_COUNT : 0;
    case SCR_PAIR: return s_pair_view.state == ROLL_PAIR_FAILED ? PR_IT_COUNT : 0;
    case SCR_STATUS: {
      int count = 0;
      for (int k = 0; k < sts_action_count(); k++)
        if (sts_action_y(k) >= 0) count++;
      return count;
    }
    default: return 0;
  }
}
