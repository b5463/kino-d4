/* ui.c, part: dialogs: spec, geometry, draw_dialog. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Dialog                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
  const char *title;
  const char *body;
  const char *sub;
  const char *go;
  bool destructive;
} dlg_spec_t;

_Static_assert(MOTION_UNDO_MS == 30000, "the DELETE dialog says the undo lasts 30 s");

/*
 * The open photograph's gallery tile, or NULL when its page is not the one in
 * RAM or the tile has not decoded. The DELETE question shows it, and nothing
 * is decoded for it: no tile, no picture, and the question as it was.
 */
static const uint16_t *photo_thumb(void) {
  const int at = photo_slot();
  if (at < 0) return NULL;
  const gallery_item_t *it = &gallery_slots()[at];
  return it->state == TILE_READY ? it->pixels : NULL;
}

static void dialog_spec(dlg_spec_t *d) {
  static char sub[64];
  switch (s_dialog) {
    case DLG_RESTART:
      /* Where it lands, said as it is: a boot opens the menu (s_screen's
       * first value), not SHOOT. The old line promised SHOOT. */
      *d = (dlg_spec_t){"RESTART", "Restart the camera?", "KINO restarts and opens the menu.", "RESTART", false};
      break;
    case DLG_DELETE:
      /* The delete goes to the trash and the toast offers UNDO for
       * MOTION_UNDO_MS. "This cannot be undone" above a thirty-second undo
       * was a warning the next screen contradicted. The photograph itself is
       * on the question (dlg_thumb_on(), #247), and the safe answer says what
       * it does to it (dlg_safe_word()). */
      count_words(sub, sizeof sub, s_photo_frames, "frame", "frames", ". Undo for 30 s after.");
      *d = (dlg_spec_t){"DELETE", "Delete this photo?", sub, "DELETE", true};
      break;
    case DLG_DELETE_ALL:
      /* How many, large (dlg_count()), because that is the number a person
       * checks before pressing this (#247). It says nothing about sounds, looks or
       * settings on purpose: they are not touched, and listing what survives
       * a destructive action reads as a warning about them. */
      *d = (dlg_spec_t){"DELETE ALL", "Delete every photo?", "This cannot be undone.", "DELETE ALL", true};
      break;
    case DLG_UPDATED:
      snprintf(sub, sizeof sub, "Now on %s. Nothing to do.", KINO_FW_VERSION);
      *d = (dlg_spec_t){"UPDATED", "KINO has been updated.", sub, "OK", false};
      break;
    case DLG_FORMAT:
      /* The count is large here too (dlg_count()): a format takes every
       * photograph DELETE ALL would. */
      *d = (dlg_spec_t){"FORMAT CARD", "Erase the card?", "Every photo on it is deleted.", "FORMAT", true};
      break;
    case DLG_FACTORY:
      /* Photos are not listed as surviving, for the reason DELETE ALL gives:
       * a list of what stays reads as a warning about it. */
      *d = (dlg_spec_t){"FACTORY RESET", "Reset the camera?", "Settings, networks and roll are erased.", "RESET", true};
      break;
    case DLG_WELCOME:
      /* Shown once, on a body that has never been through a first boot: what
       * to do first, and where the rest is written down. */
      /* Short lines: the box is 460 px and the body face runs 10 px a letter.
       * The first wording ran 110 px past the box's edge. */
      *d = (dlg_spec_t){"FIRST START", "Take a photograph first.",
                        "It measures the cameras. See STATUS.", "GOT IT", false};
      break;
    default:
      /* DLG_NONE, which draw_dialog() is never called with. It used to be a
       * SHUT DOWN question no row opens; an empty spec cannot put a line on
       * the glass that nothing else documents. */
      *d = (dlg_spec_t){"", "", NULL, "OK", false};
      break;
  }
}

/* The safe answer, a question's lower row. On DELETE it says what it does to
 * the photograph on the question: KEEP, not a CANCEL that names nothing. */
static const char *dlg_safe_word(void) {
  if (s_dialog == DLG_DELETE) return "Keep";
  return "Cancel";
}

/*
 * Open a question. Its shape is decided here, once, and not again until it
 * closes: draw and hit test both read it, and the gallery state behind it
 * moves while it is up - a tile decodes or is dropped, the card's count
 * arrives. A question that grew under a resting thumb moved its rows about
 * half the growth down in the hit test while the glass still showed the old
 * frame, so the top of KEEP or CANCEL pressed DELETE or FORMAT.
 */
static void dialog_open(dialog_t d) {
  s_dialog = d;
  /* On the safe row; a note has one row, item 1. */
  s_dlg_focus = (d == DLG_WELCOME || d == DLG_UPDATED) ? 1 : 0;
  s_dlg_thumb = d == DLG_DELETE && photo_thumb() != NULL;
}

/* The two notes ask nothing: one row, GOT IT or OK, and it closes the note.
 * A CANCEL under it offered a choice that did not exist. */
static int dlg_rows(void) { return (s_dialog == DLG_WELCOME || s_dialog == DLG_UPDATED) ? 1 : 2; }

/* DELETE's room for the photograph: kept from the open (dialog_open()). */
static bool dlg_thumb_on(void) { return s_dialog == DLG_DELETE && s_dlg_thumb; }

/* The two erasures, which keep a line for the count they take. */
static bool dlg_erasure(void) { return s_dialog == DLG_DELETE_ALL || s_dialog == DLG_FORMAT; }

/* The count an erase takes, set large under the title (#247): DELETE ALL and
 * FORMAT CARD. False on every other question, and while the gallery has no
 * answer yet - a guessed number is worse than none. Its line is kept either
 * way (dlg_extra_h()), so a count that arrives fills it and moves nothing. */
static bool dlg_count(int *n) {
  if (!dlg_erasure()) return false;
  *n = gallery_media_count();
  return *n >= 0;
}

/*
 * A question, and its answers as ROWS.
 *
 * The answers were two chips side by side in a card - which is what a dialog
 * looks like in most interfaces, and which is exactly the problem: nothing
 * else on this camera asks you to choose between two things laid out that
 * way. Every other choice on the product is a list of full-width rows, and a
 * confirm is the most consequential list there is. Giving the card the same
 * corner as everything else made it a rounded outsider; building it out of
 * draw_row_at(), the same function the settings list is made of, makes it a
 * member.
 *
 * Which also fixes the reachability problem two chips had: a 148 px target
 * beside another 148 px target, on a panel held one-handed, against a
 * full-width row.
 */
#define DLG_W 460
/* Centred, like every other device's confirm. It sat on the hand's side for
 * a while and read as a panel that had slid in, not a question. */
static int dlg_x(void) { return (UI_W - DLG_W) / 2 - 3 * GRID; }
#define DLG_PAD (3 * GRID)
#define DLG_ROW_H (ROW_H - ROW_GAP)
#define DLG_ROW_GAP 8
#define DLG_TOP (3 * GRID)
/* The photograph on DELETE: its gallery tile at half size. */
#define DLG_THUMB_W (GALLERY_TILE_W / 2)
#define DLG_THUMB_H (GALLERY_TILE_H / 2)
/* What a question carries between its title and its sentence: the
 * photograph (dlg_thumb_on()), or the count (dlg_erasure()), or nothing.
 * Fixed while the question is up: it reads no live gallery state. */
static int dlg_extra_h(void) {
  if (dlg_thumb_on()) return DLG_THUMB_H + GRID;
  if (dlg_erasure()) return K_TYPE_TITLE->line_h;
  return 0;
}
/* Title, the extra, question, optional line, then the rows (dlg_rows()) and
 * the bottom pad. */
#define DLG_H(sub) (DLG_TOP + K_TYPE_CAPTION->line_h + GRID + dlg_extra_h() + K_TYPE_BODY_L->line_h + \
                    ((sub) ? K_TYPE_BODY->line_h + GRID : 0) + 3 * GRID + dlg_rows() * DLG_ROW_H + \
                    (dlg_rows() - 1) * DLG_ROW_GAP + DLG_PAD)
_Static_assert(GALLERY_TILE_W / 2 <= DLG_W - 2 * DLG_PAD, "the photograph is wider than the question");
#define DLG_Y(sub) ((UI_H - DLG_H(sub)) / 2)
#define DLG_ROW_X (dlg_x() + DLG_PAD)
#define DLG_ROW_W (DLG_W - 2 * DLG_PAD)
/* Row POSITION `i`, top to bottom. The item at a position is dlg_item_at(). */
#define DLG_ROW_Y(sub, i) \
  (DLG_Y(sub) + DLG_H(sub) - DLG_PAD - (dlg_rows() - (i)) * DLG_ROW_H - (dlg_rows() - 1 - (i)) * DLG_ROW_GAP)
/*
 * Cancel is the BOTTOM row. A thumb coming up from its rest at the foot of
 * the panel reaches the bottom row first, and the row it reaches first has to
 * be the one a person who misread the question can press without loss. Item
 * 0 is still Cancel and item 1 the action, so nothing that commits moves.
 */
static int dlg_item_at(int pos) { return pos == 0 ? 1 : 0; }

static void draw_dialog(void) {
  /* Scrim over whatever is behind, so the decision is the only live thing.
   * Heavy enough that the screen underneath reads as unavailable rather than
   * merely tinted - a half-lit list still invites a press. */
  scrim(0, 0, UI_W, UI_H, K_GROUND, 205);

  dlg_spec_t d;
  dialog_spec(&d);
  const bool sub = d.sub != NULL;
  const int y0 = DLG_Y(sub);

  const int dx = dlg_x();
  fill(dx + 12, y0 + 12, DLG_W, DLG_H(sub), K_ACCENT_MARK);
  fill(dx, y0, DLG_W, DLG_H(sub), K_GROUND);
  frame(dx, y0, DLG_W, DLG_H(sub), 2, K_INK);

  /* The title in the technical caps every screen titles things in, coloured
   * by what is about to happen; then the question, then the one line that
   * says what it costs. */
  int ty = y0 + DLG_TOP;
  text(K_TYPE_CAPTION, dx + DLG_PAD, ty, d.title, d.destructive ? K_FAULT_INK : K_TITLE);
  ty += K_TYPE_CAPTION->line_h + GRID;
  /* What the question is about, before the question (#247): DELETE shows
   * the photograph, the two erasures how many photographs they take, in the
   * TITLE face, because that number is the one a person checks. The room
   * is fixed at the open (dialog_open()): a tile dropped since leaves the
   * gallery's waiting tone in it, a count not in yet leaves its line empty,
   * and dlg_content_poll() repaints when either changes. */
  int n;
  if (dlg_thumb_on()) {
    const uint16_t *thumb = photo_thumb();
    if (thumb != NULL) blit_half(thumb, GALLERY_TILE_W, dx + DLG_PAD, ty, DLG_THUMB_W, DLG_THUMB_H);
    else fill(dx + DLG_PAD, ty, DLG_THUMB_W, DLG_THUMB_H, K_OFF);
    ty += DLG_THUMB_H + GRID;
  } else if (dlg_erasure()) {
    if (dlg_count(&n)) {
      char big[24];
      count_words(big, sizeof big, n, "PHOTO", "PHOTOS", "");
      text(K_TYPE_TITLE, dx + DLG_PAD, ty, big, K_INK);
    }
    ty += K_TYPE_TITLE->line_h;
  }
  text(K_TYPE_BODY_L, dx + DLG_PAD, ty, d.body, K_INK);
  ty += K_TYPE_BODY_L->line_h;
  if (sub) text(K_TYPE_BODY, dx + DLG_PAD, ty + GRID, d.sub, K_INK_QUIET);

  /*
   * The answers, as rows.
   *
   * Same function, same shape and same rhythm as the settings list, because
   * a confirm is a list of two things you can do and there is no reason for
   * it to be a different kind of object. Both answers are dark at rest: the
   * destructive one says so in red words and turns red under the finger; the
   * safe one is a list row, and Cancel sits one step lighter on K_OFF.
   *
   * The action is the top row and Cancel the bottom one: see dlg_item_at().
   */
  draw_row_face(DLG_ROW_X, DLG_ROW_W, DLG_ROW_Y(sub, 0), DLG_ROW_H, 1, false, s_dlg_focus == 1,
                s_pressed == 1, true, d.go, NULL, true, d.destructive ? ROW_DANGER : ROW_PLAIN);
  /* A note has no second row. */
  if (dlg_rows() < 2) return;
  /* One step lighter than a list row: the dialog's own face is close to the
   * row tone, and Cancel has to read as a row on it. KEEP on DELETE. */
  draw_row_face(DLG_ROW_X, DLG_ROW_W, DLG_ROW_Y(sub, 1), DLG_ROW_H, 0, false, s_dlg_focus == 0,
                s_pressed == 0, true, dlg_safe_word(), NULL, false, ROW_CANCEL);
}
