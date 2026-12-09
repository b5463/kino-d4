/* ui.c, part: GALLERY: the grid, draw_gallery. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Gallery                                                             */
/* ------------------------------------------------------------------ */

/*
 * The grid: 3x2 tiles of 252x189, and nothing else in the body.
 *
 * The body used to hold 208x156 tiles, a 20 px caption strip under each, and
 * a 40 px footer for PREV / NEXT and the count, and the pictures came to 39%
 * of the panel. The footer's three things now live in the header bar, which
 * had 700 px of caption plate for a 150 px word, and the caption strip is an
 * overlay along each tile's bottom edge. What that frees goes to the tiles:
 * 252x189 is the widest 4:3 tile three of which fit across 800 with the 6 px
 * block a well needs at each edge and 14 px between columns, and two rows of
 * it fit the 63..478 body with 8 px above and 9 below. THUMB.JPG is 288x224,
 * so a tile shows it at 13/16 - 234x182 - against 198x154 before.
 */
#define G_COLS GALLERY_COLS
#define G_TILE_W GALLERY_TILE_W
#define G_TILE_H GALLERY_TILE_H
/*
 * The grid, on the page's own margins.
 *
 * It was centred in whatever the tiles left over, which put it 8 px from the
 * sides and 11 from the top on a page whose every other element sits 16 from
 * both - so the one screen that is nothing but content was the one screen
 * whose content did not line up with anything. The tile size is the
 * decoder's and cannot move, so the gutters give way instead: 6 across and 8
 * down, which lands all four margins on 16 exactly. Two pixels between the
 * gutters is invisible; the margins are what the eye reads.
 */
#define G_GAP ((UI_W - 2 * PAGE_M - G_COLS * G_TILE_W) / (G_COLS - 1))  /* 6 */
#define G_GAP_Y 8
#define G_X0 PAGE_M
#define G_Y0 (HEAD_H + PAGE_M)
#define G_PITCH (G_TILE_H + G_GAP_Y)
/* The facts plate along the tile's bottom edge: the frame mark and the mode
 * word, on the same dark tone the favourite star sits on. */
#define G_STRIP 20

/* Items 0..5 are tiles, 6 is page-back, 7 is page-forward. */
#define G_IT_PREV 6
#define G_IT_NEXT 7

/* Each tile is a well with a 2 px white mat, so the block round a photograph
 * is 6 px wider on every side than the photograph: 2 of selection plate, 2 of
 * sunken edge, 2 of mat. The gap between tiles has to hold two of them and the
 * screen edge one, and the bottom row's block has to clear the window frame's
 * 2 px bevel. Checked here because the pitch is arithmetic and the margins are
 * literals - the two only agreed by luck before this was written down. */
#define G_BLOCK 6
_Static_assert(G_GAP >= G_BLOCK, "the gallery tile wells touch across a column gap");
_Static_assert(G_PITCH - G_TILE_H >= G_BLOCK, "the gallery tile wells touch across a row gap");
_Static_assert(G_X0 >= G_BLOCK, "the leftmost tile well runs off the screen");
_Static_assert(UI_H - (G_Y0 + G_PITCH + G_TILE_H) == PAGE_M,
               "the gallery grid does not end on the page margin");
_Static_assert(G_Y0 >= BODY_Y + G_BLOCK, "the top row's well runs into the header");
_Static_assert(G_Y0 + G_PITCH + G_TILE_H + G_BLOCK <= UI_H - 2,
               "the bottom row's well runs into the window frame");
_Static_assert(G_STRIP >= 18 && G_STRIP < G_TILE_H / 4,
               "the facts strip does not hold a line of type, or eats the picture");
_Static_assert(2 * PAGE_M + 3 * HD_BTN_W + 2 * HD_BTN_GAP + PAIR_GAP + HD_CAP_PAD + 320 <= UI_W,
               "the paging buttons run into the GALLERY caption and its count");

static void gal_origin(int slot, int *x, int *y) {
  *x = G_X0 + (slot % G_COLS) * (G_TILE_W + G_GAP);
  *y = G_Y0 + (slot / G_COLS) * G_PITCH;
}

/* The favourite mark is ICON_STAR, filled, on a round plate in the tile's
 * corner: the plate keeps it legible over a bright sky. The 11 px bitmap it
 * replaces had to be a bitmap because it was 11 px; at the icon set's 22 px
 * box a polygon keeps all five points. */
#define STAR_PLATE 26

static void gal_blit(const uint16_t *px, int x, int y) {
  blit_rows(px, G_TILE_W, x, y, G_TILE_W, G_TILE_H);
}

static void draw_gallery(void) {
  fill(0, 0, UI_W, UI_H, K_FACE);
  /* The page position goes at the bar's right end, next to the buttons that
   * change it - not next to the title, which it has nothing to do with. Set
   * before the header draws, because the header lays the whole readout. */
  {
    const int pg = gallery_pages();
    if (pg > 1) snprintf(s_head_first, sizeof s_head_first, "%d / %d", gallery_page() + 1, pg);
    else s_head_first[0] = '\0';

    /* And the count, at the group's other end. While a rebuild walks the card
     * it says so instead: an index hit reads no capture folders at all, so
     * there is no number, and a rebuild on a 500-capture card takes seconds -
     * a bar that says nothing for that long is one that has hung. */
    if (gallery_loading()) {
      const int walked = gallery_scan_progress();
      if (walked > 0) snprintf(s_head_last, sizeof s_head_last, "READING CARD %d", walked);
      else snprintf(s_head_last, sizeof s_head_last, "READING CARD");
    } else {
      const int n = gallery_total();
      count_words(s_head_last, sizeof s_head_last, n, "PHOTO", "PHOTOS", "");
    }
  }
  draw_header(SCR_GALLERY);

  const storage_status_t sd = *sd_status();
  const int total = gallery_total();

  if (total == 0) {
    /* "READING CARD" while the scan is still running, because the scan now
     * happens on the gallery task rather than inside this touch handler: the
     * first entry arrives here with a total of zero and would otherwise say
     * "NO PHOTOS YET" for the second it takes to count them. */
    const bool counting = sd.mounted && gallery_loading();
    /* The count matters most here: this is the first open on a card with no
     * order index yet, which is the one case that still walks every capture
     * folder. Without a number the screen says the same thing for seven
     * seconds and reads as a hang. */
    char h1buf[24];
    const int walked = gallery_scan_progress();
    if (counting && walked > 0) snprintf(h1buf, sizeof h1buf, "READING CARD %d", walked);
    else snprintf(h1buf, sizeof h1buf, "READING CARD");
    const char *h1 = !sd.mounted ? "NO CARD" : counting ? h1buf : "NO PHOTOS YET";
    const char *h2 = !sd.mounted   ? "Insert a microSD card to store photos."
                     : counting    ? "Looking through the captures on the card."
                                   : "Press the shutter to take one.";
    text_mid(K_TYPE_TITLE, UI_W / 2, UI_H / 2 - 40, h1, K_INK);
    text_mid(K_TYPE_BODY, UI_W / 2, UI_H / 2 + 8, h2, K_INK_QUIET);
    return;
  }

  const gallery_item_t *slots = gallery_slots();
  for (int i = 0; i < GALLERY_PAGE; i++) {
    if (slots[i].state == TILE_EMPTY) continue;
    int x, y;
    gal_origin(i, &x, &y);
    const bool selected = foc(SCR_GALLERY, i);
    const bool down = s_pressed == i;

    /* Every photograph sits in a well; the focused one gets an ink plate
     * (K_ON). A pressed one is the shared controls' press (ctl_face): its
     * face, here the plate and the mat together, 6 px round the picture, goes
     * to the launch shade. The picture cannot take the press itself - the
     * blit is exactly G_TILE_W wide - and nothing on the tile moves. The 2 px
     * plate alone was tried and is not enough behind a bright photograph; a
     * square outline inside the picture was the press until the controls
     * became one. */
    /* The frame was a bevel drawn tight against the picture: 2 px of shadow
     * with the photograph's own edge immediately inside it, which is a keyline
     * that happens to be bevelled rather than a well. Every other reading
     * surface on this interface - a list, the roll's figures, the storage
     * bar - is white ground inside a sunken edge, and the grid was the last
     * place a picture sat straight on the face.
     *
     * So: a well, with 2 px of its white ground showing all the way round the
     * photograph as a mat. The picture does not move and does not change size -
     * the blit is exactly G_TILE_W wide and a pixel of travel would put its
     * last column on the frame's shadow - the frame moves outwards instead.
     * The selection plate moves out with it and reads 2 px wide now rather
     * than 1, which is the only other visible difference. */
    fill(x - 6, y - 6, G_TILE_W + 12, G_TILE_H + 12, selected && !down ? K_ON : K_FACE);
    if (down) round_rect(x - 6, y - 6, G_TILE_W + 12, G_TILE_H + 12, UI_R, K_ACCENT_MARK);
    else well(x - 4, y - 4, G_TILE_W + 8, G_TILE_H + 8);
    if (slots[i].state == TILE_READY && slots[i].pixels) {
      gal_blit(slots[i].pixels, x, y);
      if (slots[i].sent) {
        /* The Roll has it: safe to delete, which is the one question a
         * person asks a full card. */
        const int bw = text_w(K_TYPE_CAPTION, "SENT") + 2 * GRID;
        round_rect(x + GRID, y + GRID, bw, 20, R_PILL(20), K_INK);
        text(K_TYPE_CAPTION, x + 2 * GRID, y + GRID + (20 - K_TYPE_CAPTION->line_h) / 2, "SENT",
             K_GROUND);
      }
    } else if (slots[i].state == TILE_PENDING) {
      /* Not yet decoded is not the same state as will not decode, and they
       * used to be drawn identically: the same grey word on the same dark
       * well, so a card still being read looked like a card full of damage.
       * A tile waiting for its picture is the empty frame the picture will
       * arrive into - the well's own white, no word - and the cells in the
       * strip below say how many frames the folder has. */
      /* The well's light grey, not its white. White is the brightest value
       * the panel has, and on a page of six photographs a waiting tile in it
       * is the loudest thing on the screen - which is the opposite of what a
       * tile that has nothing to show yet should be. Seen on a contact sheet
       * of the whole product, where it read as a hole in the grid. */
      /* #280: the page itself inside the tile's frame, not a lighter field. */
      fill(x, y, G_TILE_W, G_TILE_H, K_GROUND);
    } else {
      fill(x, y, G_TILE_W, G_TILE_H, K_GROUND);
      text_mid(K_TYPE_CAPTION, x + G_TILE_W / 2, y + G_TILE_H / 2 - 9, "NO IMAGE", K_INK_QUIET);
    }
    /* The facts, on a plate along the picture's bottom edge rather than in a
     * strip under it. No filename, no size, no path: the picture is the
     * content and the rest is file management. The plate is the same dark
     * tone the favourite star already sits on, so a tile carries one kind of
     * mark and not two; it costs the bottom 20 rows of a 189-row picture,
     * which is less than the 32 rows of caption and gap it replaces and is
     * taken from the picture's edge rather than from its size.
     *
     * The mark instead of a sentence: four cells, lit for the frames that
     * are actually in the folder. A full capture reads as four filled cells
     * at a glance and a partial one is obvious without counting.
     *
     * An empty cell is only LOST when the capture actually lost something.
     * This used to paint every unfilled cell red, so a one-camera body showed
     * three "camera did not answer" marks under every photograph it had ever
     * taken correctly - damage reported where there was none. META.JSON says
     * `partial` when frames were asked for and did not arrive; that is the
     * only case worth colouring as a fault.
     *
     * By lens, not by count: `have` is which of C1..C4 are on the card, so a
     * capture short of C2 lights cells 1, 3 and 4. A lens with no file on a
     * capture that lost nothing was not asked, and is an outline. */
    fm_cell_t st[4];
    for (int k = 0; k < 4; k++) {
      st[k] = (slots[i].have & (1u << k)) ? FM_ON : (slots[i].partial ? FM_LOST : FM_ABSENT);
    }
    const int sy0 = y + G_TILE_H - G_STRIP;
    fill(x, sy0, G_TILE_W, G_STRIP, K_GROUND);
    /* The mark is 12 px in a 20 px strip and the type is 18, so each sits in
     * the strip's middle on its own terms: 4 above the cells, 1 above the
     * line. Dark-ground cells, which is the variant the capture banner uses. */
    four_mark(x + 6, sy0 + (G_STRIP - FM_CELL_MIN) / 2, FM_CELL_MIN, st);
    /* The mode, only when it is not the one every photograph has. Six tiles
     * that all say `wiggle` is six copies of a word that distinguishes
     * nothing, and a label that never varies stops being read - which is
     * exactly when it fails to be read on the one tile where it differs. */
    if (slots[i].mode[0] && strcmp(slots[i].mode, "wiggle") != 0) {
      /* In caps and in the interface's light ink. It was set in the accent ink,
       * which is the near-black an accent plate is written in, on a near-black
       * strip - so the one word that tells two kinds of photograph apart was
       * the least legible thing on the screen. */
      char mode[16];
      snprintf(mode, sizeof mode, "%s", slots[i].mode);
      upcase(mode);
      text_right(K_TYPE_CAPTION, x + G_TILE_W - 8, sy0 + (G_STRIP - K_TYPE_CAPTION->line_h) / 2,
                 mode, K_INK);
    }

    if (selected) focus_inset(x, y, G_TILE_W, G_TILE_H, K_ON_INK);

    /* A favourite is marked in the top-right corner of the picture, away from
     * the facts strip along the bottom, which already carries the frame mark
     * and the mode; the top-right corner of a tile is the one place that is
     * empty on every photograph.
     *
     * On its own dark plate, because the mark sits over a photograph and a
     * white star on a bright sky is not a mark. */
    if (slots[i].favorite) {
      const int sx = x + G_TILE_W - GRID - STAR_PLATE, sy = y + GRID;
      round_rect(sx, sy, STAR_PLATE, STAR_PLATE, R_PILL(STAR_PLATE), K_GROUND);
      icon(ICON_STAR, sx + STAR_PLATE / 2, sy + STAR_PLATE / 2, K_INK);
    }
  }

  /*
   * The page buttons, at the bar's right end, mirroring BACK at its left.
   * The two readings that used to be laid here by hand - the count and the
   * page position - are set above and laid by draw_header(), because the
   * readout group has one rhythm and one piece of code that knows it.
   */
  const int pages = gallery_pages();

  if (pages > 1) {
    /* Dead at the ends rather than hidden. A control that disappears moves
     * the other one and teaches nothing; a dead one shows you where you are. */
    const bool has_prev = gallery_page() > 0;
    const bool has_next = gallery_page() < pages - 1;
    const int px = hd_prev_x(), nx = hd_next_x();
    btn_pager(px, HD_BTN_Y, HD_BTN_W, HD_BTN, false, has_prev, s_pressed == G_IT_PREV, K_GROUND);
    btn_pager(nx, HD_BTN_Y, HD_BTN_W, HD_BTN, true, has_next, s_pressed == G_IT_NEXT, K_GROUND);
    if (foc(SCR_GALLERY, G_IT_PREV)) focus_inset(px, HD_BTN_Y, HD_BTN_W, HD_BTN, K_INK);
    if (foc(SCR_GALLERY, G_IT_NEXT)) focus_inset(nx, HD_BTN_Y, HD_BTN_W, HD_BTN, K_INK);
  }
}
