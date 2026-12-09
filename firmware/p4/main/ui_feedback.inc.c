/* ui.c, part: capture strip, lens hint, card pill, timer state. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* Capture strip, lens hint, card pill, self-timer state               */
/* ------------------------------------------------------------------ */

/**
 * What the shutter is doing, over whatever screen is up.
 *
 * Deliberately a strip and not a screen: the camera must be ready for the
 * next photograph immediately, and a full review application after every
 * press is what stops that.
 */
/**
 * The capture, told with the four-frame mark.
 *
 * The cells are driven by the capture's real stages rather than by a timer:
 * one lights when the shutter fires, two when the frames are coming back,
 * three while they are going to the card, and all four land in the launch
 * shade when they are on it, then settle to ink. It is honest progress and
 * it happens to have exactly four steps, which is the whole reason the mark
 * works here.
 *
 * The wording is the camera's, not an operating system's: 4/4 SAVED, and a
 * count rather than an apology when a camera missed.
 */
/*
 * The strip: four cells, a word, an accent down the left edge.
 *
 * The camera's one way of saying something is happening. A capture uses it,
 * and so does the first photograph's calibration - one object rather than
 * two, because the two were a dark strip and a centred grey dialog and
 * nothing about the difference between them was a difference in what the
 * camera was doing.
 *
 * Full width everywhere. There is nothing in the bottom of the shoot screen
 * to protect - it is all picture, and a report about the photograph is
 * allowed to sit over the photograph for a moment.
 */
/*
 * The camera working: the four, and one line about what they are doing.
 *
 * A card on the page margin, where the viewfinder's own status panels sit,
 * and it replaces them for as long as it is up. It used to be a full-bleed
 * strip with a square corner, a hairline across the top and a five-pixel tab
 * down its left edge - which is a status bar from an interface made of
 * rectangles, sitting on a screen where everything else is a card with the
 * same corner. The accent stays, as a bar at the card's left end: it is the
 * one thing that says which KIND of work this is, and a colour with no shape
 * to hold it is a stripe.
 *
 * On PHOTO it is a card inside the photo well, one grid step in from its
 * edges, at PH_STRIP_Y. The column beside the well holds FAVOURITE, SEND TO
 * ROLL and DELETE; drawn across the page, the strip covered the foot of
 * FAVOURITE.
 */
#define PH_STRIP_Y (PH_TOP + PH_H - GRID - SH_PN_H)
static void draw_strip(const fm_cell_t *st, const char *line, uint16_t accent, int gap) {
  AUDIT_CHROME(true);
  int h = SH_PN_H, y = SH_PN_Y, x = PAGE_M, w = UI_W - 2 * PAGE_M;
  if (s_screen == SCR_PHOTO) {
    x = ph_well_x() + GRID;
    w = PH_W - 2 * GRID;
    y = PH_STRIP_Y;
  }
  /* #280: the page with an ink frame; the accent is a bar down its edge. */
  fill(x, y, w, h, K_GROUND);
  frame(x, y, w, h, 2, K_INK);
  fill(x, y, 6, h, accent);

  const int cell = 12;
  const int mx = x + 18;
  four_mark_gap(mx, y + (h - cell) / 2, cell, st, gap);
  text(K_TYPE_CAPTION, mx + 4 * (cell + FM_GAP) + 12, y + (h - K_TYPE_CAPTION->line_h) / 2, line, K_INK);
  AUDIT_CHROME(false);
}

/** The camera at work on something that is not a capture. All four cells
 *  lit, because this is about the four and not about one of them. */
/*
 * What the lenses see, as a word on the finder.
 *
 * lid.c reads a mean off every finder pane to know where the cover is. Its
 * thresholds are unmeasured (lid.h says so, and gates the sleep on
 * lid_acting() for that reason), and on the bench a body facing the desk
 * read "closed" with the cover off - so nothing here trusts an absolute
 * level. Both hints are transitions seen while on SHOOT: the panes were lit
 * and then all went dark (the cover went on), or one pane was lit and went
 * dark while the others stayed lit (a finger, a cap on one lens). A body
 * switched on in a dim room, or a lens that is dark from the start, says
 * nothing; those are STATUS matters, not a word over the picture. Polled
 * every half second, two polls before it is said, cleared the moment the
 * panes disagree with it.
 */
static char s_lens_hint[40];
static void lens_hint_poll(void) {
  static int64_t last_us;
  static bool seen_lit;      /* every pane lit at some point this SHOOT session */
  static bool was_lit[4];    /* this pane lit at some point this SHOOT session */
  static int dark_cand = -1, dark_n, cover_n;
  const int64_t now = esp_timer_get_time();
  if (now - last_us < 500000) return;
  last_us = now;
  char next[40] = "";
  if (s_screen != SCR_SHOOT) {
    seen_lit = false;
    memset(was_lit, 0, sizeof was_lit);
    dark_cand = -1;
    dark_n = cover_n = 0;
  } else if (!anim_active()) {
    lid_state_t l;
    lid_get(&l);
    int hi = 0, answered = 0, lit = 0, dark = -1, ndark = 0;
    for (int i = 0; i < 4; i++) {
      if (l.mean[i] < 0) continue;
      answered++;
      if (l.mean[i] > hi) hi = l.mean[i];
      if (l.mean[i] >= 40) {
        lit++;
        was_lit[i] = true;
      }
    }
    if (answered >= 3 && lit == answered) seen_lit = true;
    for (int i = 0; i < 4; i++) {
      if (l.mean[i] < 0 || !was_lit[i]) continue;
      if (hi >= 60 && l.mean[i] * 3 < hi) {
        dark = i;
        ndark++;
      }
    }
    if (seen_lit && l.state == PURE_LID_CLOSED) {
      cover_n++;
      if (cover_n >= 2) snprintf(next, sizeof next, "TAKE THE LENS COVER OFF");
    } else {
      cover_n = 0;
      if (ndark == 1 && dark == dark_cand) dark_n++;
      else dark_n = 0;
      dark_cand = ndark == 1 ? dark : -1;
      if (ndark == 1 && dark_n >= 2) {
        static const char *const POS[4] = {"FIRST", "SECOND", "THIRD", "FOURTH"};
        snprintf(next, sizeof next, "CHECK THE %s LENS", POS[dark]);
      }
    }
  }
  if (strcmp(next, s_lens_hint) != 0) {
    snprintf(s_lens_hint, sizeof s_lens_hint, "%s", next);
    ui_render(render_screen, NULL);
  }
}

/*
 * The card pill: a card that will cost the next photograph, said over the
 * finder in the lens hint's slot, before the press instead of after it. From
 * the pass's cached sd_status(), so no card access in a draw, and in the
 * words of the STATUS conditions.
 *
 * It states and never gates. capture.c stays the one gate on the shutter.
 * With no card mounted or no room, a press is refused there with its own
 * strip line and audio_warning, as before, and the pill pulses
 * (s_pill_pulse_us). A card that failed its write test still shoots; the
 * pill only says to change it, and pulses if the write then fails. So FULL is
 * capture.c's own test, not the 6 MB a photograph the bars count in: the
 * reserve pure_capture_reserve_bytes() bounds a capture at, for four frames
 * at the configured size. With a lens out a capture needs one frame less, so
 * the pill can say FULL up to one frame's bound before the refusal does.
 * COND_CARD_LOW at WARN is not a fault and gets no pill: the bar says it.
 */
static const char *sh_card_pill(const storage_status_t *sd) {
  if (!sd->mounted) {
    if (sd->removed) return "CARD OUT. PUT IT BACK";
    if (sd->present) return "CARD CANNOT BE READ";
    return "NO CARD. PUT ONE IN";
  }
  if (sd->write_test != NULL && strcmp(sd->write_test, "fail") == 0)
    return "CARD FAILED. CHANGE THE CARD";
  uint32_t w = 0, h = 0;
  /* capture.c's default too. Unparseable reserves for the largest frame,
   * as there. */
  if (!pure_parse_resolution(config_str("wiggle.resolution", "1600x1200"), &w, &h)) w = h = 0;
  /* capture.c's SD_FULL line, in the pill's capitals: one wording for one fact. */
  if (sd->free_bytes < pure_capture_reserve_bytes(4, w, h))
    return "CARD FULL. DELETE PHOTOS OR CHANGE THE CARD";
  return NULL;
}

/*
 * First use (#247): nobody has found the shutter yet. True while the card
 * holds no photograph (gallery_media_count() is 0, not "not counted yet")
 * and none was taken this boot, and nothing is being taken now. The hint
 * pill says where the shutter is; it yields to the self-timer and the card
 * pill, and outranks the lens hint, because a covered lens costs one
 * picture and a person who cannot find the shutter takes none.
 */
static bool sh_first_use(void) {
  return gallery_media_count() == 0 && capture_count() == 0 && capture_stage() == CAPTURE_IDLE;
}
/* The hint is on the glass: first use, and the slot is not taken above it. */
static bool sh_first_use_shown(void) {
  return s_screen == SCR_SHOOT && !timer_counting() && sh_card_pill(sd_status()) == NULL &&
         sh_first_use();
}
/* When a refusal for the card last landed on SHOOT; 0 for none. */
static int64_t s_pill_pulse_us;
/* How far the pill stands out at this moment of its pulse, in px a side. One
 * float a frame, none a pixel. */
static int pill_pulse_px(void) {
  if (s_pill_pulse_us == 0) return 0;
  const int64_t ms = (esp_timer_get_time() - s_pill_pulse_us) / 1000;
  if (ms < 0 || ms >= MOTION_PILL_PULSE_MS) return 0;
  const float k = ms < MOTION_PILL_PULSE_UP_MS
                      ? motion_smooth((float)ms / MOTION_PILL_PULSE_UP_MS)
                      : 1.0f - motion_smooth((float)(ms - MOTION_PILL_PULSE_UP_MS) /
                                             MOTION_PILL_PULSE_BACK_MS);
  return (int)(k * MOTION_PILL_PULSE_PX + 0.5f);
}
/* Whether that pulse is running, so ui_pass paces SHOOT for it. */
static bool pill_pulsing(void) {
  return s_pill_pulse_us != 0 &&
         esp_timer_get_time() - s_pill_pulse_us < (int64_t)MOTION_PILL_PULSE_MS * 1000;
}

/*
 * The self-timer: with TIMER 10 S on SHOOT's bar, a shutter press starts ten
 * seconds, counted down on the finder with a tick a second and four a second
 * for the last three; either key or a tap on the picture during it cancels
 * (key_acts, ui_pass), and so does leaving the finder. The camera is for groups, and the person holding it wants to be in
 * the picture.
 *
 * It used to be a long press. Every key acts on its down edge, so a held
 * shutter took a photograph and then armed the timer 600 ms later: a second
 * photograph ten seconds on that nobody asked for. A long press does nothing
 * now (key_acts).
 */
#define TIMER_S 10
static int64_t s_timer_end_us;
static int s_timer_last_s;
static int s_timer_last_q; /* quarter-seconds left, for the last three seconds' ticks */
/*
 * The countdown's ring: ten dots on 300 degrees round the digit, the open
 * 60 at the foot, over the caption. Offsets from the digit's centre at radius
 * TIMER_RING_R, clockwise from the gap's left end; dot j goes out in the
 * (j + 1)th second. A table, so the draw does no trigonometry.
 */
#define TIMER_RING_R 56
#define TIMER_DOT 8
static const int8_t TIMER_RING[TIMER_S][2] = {
    {-28, 48}, {-50, 25}, {-56, -7}, {-43, -36}, {-16, -54},
    {16, -54}, {43, -36}, {56, -7},  {50, 25},   {28, 48},
};
static bool s_shot_queued; /* a second press while saving: fired when the report lands */
static bool capture_in_flight(void) {
  const capture_stage_t c = capture_stage();
  return (c != CAPTURE_IDLE && c != CAPTURE_DONE) || s_shot_queued;
}

static bool timer_counting(void) { return s_timer_end_us != 0; }

static void timer_cancel(const char *why) {
  if (s_timer_end_us == 0) return;
  s_timer_end_us = 0;
  if (why != NULL) toast(why);
  ui_render(render_screen, NULL);
}
