/* ui.c, part: the start's mark drawing. Included by ui.c only. */

/* ------------------------------------------------------------------ */
/* The start                                                           */
/* ------------------------------------------------------------------ */

/*
 * The start (#245, redrawn twice under #280): the ODD JOBS mark on the launch
 * shade, the glass in four quarters that cut to the page as the four cameras
 * answer, and the menu landing in steps. render_start() has the picture.
 *
 * The first start was a boot field, a lattice of 900 glyphs that grew over
 * 3.8 s and coloured a quadrant per camera. It said which camera answered in
 * colour alone and ended on a menu that cut in. The second was the mark over
 * four small cells that travelled into the SHOOT card's mark, all fades and
 * eases; the owner asked for something else entirely.
 *
 * The mark is the 128 px bake, placed by its own axis: the slit that runs
 * down from the peak, ST_MARK_AXIS px into the bake, stands on the panel's
 * centre line. The symbol is a house with a tail to its lower left, so
 * neither its box nor its weight is where it reads as centred: on its
 * coverage centroid the peak stood 6 px right of the centre line, and on its
 * box's middle 24 px right, and the owner called both off (#280). With the
 * slit on the line, the start's quarters change the mark's ink in the slit.
 * The centroid still places it down the panel, within a pixel of the box's
 * middle.
 */
#define ST_MARK_W UI_MARK_ODD_JOBS_128_W
#define ST_MARK_H UI_MARK_ODD_JOBS_128_H
#define ST_MARK_AXIS 103 /* the slit's middle column in the bake: it is columns 101..105 */
#define ST_MARK_X (UI_W / 2 - ST_MARK_AXIS)
#define ST_MARK_Y (UI_H / 2 - (UI_MARK_ODD_JOBS_128_CY_Q8 + 128) / 256)
#define ST_NUM_SC 2 /* a quarter's lens number: K_TYPE_TITLE at this multiple */

/*
 * a to b at k (0..255), each channel rounded to nearest.
 *
 * mix() truncates each channel, so every level sits a step toward `a`, and
 * red and blue (5 bits) lose more than green (6 bits). The start's fades pass
 * through every level and must land exactly on their ends, so they round.
 */
static uint16_t mix_even(uint16_t a, uint16_t b, int k) {
  if (k <= 0) return a;
  if (k >= 255) return b;
  const int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  const int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  const int r = ar + (((br - ar) * k + 128) >> 8);
  const int g = ag + (((bg - ag) * k + 128) >> 8);
  const int bl = ab + (((bb - ab) * k + 128) >> 8);
  return (uint16_t)((r << 11) | (g << 5) | bl);
}

/*
 * K_GROUND to `ink` at visibility k (0..255), through neutral greys.
 *
 * The inks are warm, and a straight mix to a warm cream passes through
 * khaki: at a fifth of the way K_INK on the ground is 4A4841, which reads as
 * olive on the dark panel, and where green's sixth bit rounds up it leans
 * green outright. So the dark half is code-neutral grey of the same
 * lightness, and the warmth comes in with the light, on k squared.
 */
static uint16_t fade_in(uint16_t ink, int k) {
  if (k <= 0) return K_GROUND;
  if (k >= 255) return ink;
  /* #280: a straight line from the ground. On the near-black ground the dark
   * half was pulled to grey so green's sixth bit could not tint it; the
   * ground is blue now, and a fade that starts grey leaves the ground on its
   * first step. */
  return mix_even(K_GROUND, ink, k);
}

/** The ODD JOBS mark at its place, `dy` px down, in `ink`. Coverage, never
 *  stepped, never redrawn: a fade moves the ink, not the pixels. */
static void odd_mark(int dy, uint16_t ink) {
  mask_blit(UI_MARK_ODD_JOBS_128, ST_MARK_W, ST_MARK_H, ST_MARK_W, ST_MARK_X, ST_MARK_Y + dy, ink);
}

/*
 * The maker's mark while the camera goes away (#245): going to sleep,
 * restarting and switching off show the ODD JOBS mark the start opens on, at
 * the same place, so a camera opens and closes on one picture. It was the
 * KINO D4 wordmark (logo_kino_d4.h); that bake is not drawn any more, which
 * gives back the flash the 128 px mark costs.
 *
 * `k` is its visibility, 0 the ground alone, 255 full: through the neutral
 * greys (fade_in()), like the start.
 */
static void leave_mark(int k) {
  if (k > 0) odd_mark(0, fade_in(K_MARK, k));
}
