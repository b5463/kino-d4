#include "faces.h"

#include <string.h>

faces_params_t faces_params_default(void) {
  faces_params_t p = {20, 0, 0.1f, 1.1f, 20.0f, 0.2f};
  return p;
}

static int32_t le32(const uint8_t *b) {
  return (int32_t)((uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) |
                   ((uint32_t)b[3] << 24));
}

static float lef32(const uint8_t *b) {
  uint32_t u = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) |
               ((uint32_t)b[3] << 24);
  float f;
  memcpy(&f, &u, sizeof f);
  return f;
}

/* Header check shared by the two cascade calls. */
static bool cascade_header(const uint8_t *bytes, size_t len, int *depth, int *trees) {
  if (bytes == NULL || len < 16) return false;
  const int d = le32(bytes + 8), t = le32(bytes + 12);
  if (d < 1 || d > 10 || t < 1 || t > 10000) return false;
  const size_t leaves = (size_t)1 << d;
  const size_t per_tree = 4 * leaves - 4 + 4 * leaves + 4;
  if (len != 16 + (size_t)t * per_tree) return false;
  *depth = d;
  *trees = t;
  return true;
}

size_t faces_cascade_bytes(const uint8_t *bytes, size_t len) {
  int d, t;
  if (!cascade_header(bytes, len, &d, &t)) return 0;
  const size_t leaves = (size_t)1 << d;
  /* codes, then preds and thresholds (floats first keeps them aligned). */
  return (size_t)t * leaves * sizeof(float) + (size_t)t * sizeof(float) +
         (size_t)t * 4 * leaves;
}

bool faces_cascade_unpack(const uint8_t *bytes, size_t len, void *buf, size_t buf_len,
                          faces_cascade_t *out) {
  int d = 0, t = 0;
  if (out == NULL) return false;
  memset(out, 0, sizeof *out);
  const size_t need = faces_cascade_bytes(bytes, len);
  if (need == 0 || buf == NULL || buf_len < need || ((uintptr_t)buf & 3) != 0) return false;
  if (!cascade_header(bytes, len, &d, &t)) return false;
  const size_t leaves = (size_t)1 << d;
  float *preds = (float *)buf;
  float *thresh = preds + (size_t)t * leaves;
  int8_t *codes = (int8_t *)(thresh + t);
  const uint8_t *p = bytes + 16;
  for (int i = 0; i < t; i++) {
    int8_t *c = codes + (size_t)i * 4 * leaves;
    c[0] = c[1] = c[2] = c[3] = 0;
    memcpy(c + 4, p, 4 * leaves - 4);
    p += 4 * leaves - 4;
    for (size_t k = 0; k < leaves; k++) {
      preds[(size_t)i * leaves + k] = lef32(p);
      p += 4;
    }
    thresh[i] = lef32(p);
    p += 4;
  }
  out->depth = d;
  out->trees = t;
  out->codes = codes;
  out->preds = preds;
  out->thresh = thresh;
  return true;
}

/* The cascade's score for a window of side `s` centred at (c, r), or a
 * negative number once a stage rejects it. */
static float classify(const uint8_t *px, int w, const faces_cascade_t *k, int r, int c, int s) {
  const int leaves = 1 << k->depth;
  const int r256 = r * 256, c256 = c * 256;
  const int8_t *codes = k->codes;
  float score = 0.0f;
  for (int t = 0; t < k->trees; t++) {
    int idx = 1;
    for (int d = 0; d < k->depth; d++) {
      const int8_t *n = codes + 4 * idx;
      const int p1 = ((r256 + n[0] * s) >> 8) * w + ((c256 + n[1] * s) >> 8);
      const int p2 = ((r256 + n[2] * s) >> 8) * w + ((c256 + n[3] * s) >> 8);
      idx = 2 * idx + (px[p1] <= px[p2] ? 1 : 0);
    }
    score += k->preds[t * leaves + idx - leaves];
    if (score <= k->thresh[t]) return -1.0f;
    codes += 4 * leaves;
  }
  return score - k->thresh[k->trees - 1];
}

typedef struct {
  float r, c, s, q;
} det_t;

size_t faces_scratch_bytes(int n) { return (size_t)(n > 0 ? n : 0) * sizeof(det_t); }

static float fmax_(float a, float b) { return a > b ? a : b; }
static float fmin_(float a, float b) { return a < b ? a : b; }

static float overlap_of(const det_t *a, const det_t *b) {
  const float x0 = fmax_(a->c - a->s / 2, b->c - b->s / 2);
  const float y0 = fmax_(a->r - a->s / 2, b->r - b->s / 2);
  const float x1 = fmin_(a->c + a->s / 2, b->c + b->s / 2);
  const float y1 = fmin_(a->r + a->s / 2, b->r + b->s / 2);
  const float inter = fmax_(0.0f, x1 - x0) * fmax_(0.0f, y1 - y0);
  return inter / (a->s * a->s + b->s * b->s - inter);
}

/* Merge overlapping detections into faces: the strongest first, everything
 * that overlaps it averaged into it, the scores summed. Sorted in place by
 * score first; `used` is the merged flag, kept in the r field's sign. */
static int cluster(det_t *d, int n, float overlap, float min_score, faces_face_t *out,
                   int max_out) {
  /* Insertion sort by q descending: n is a few hundred at most. */
  for (int i = 1; i < n; i++) {
    const det_t v = d[i];
    int j = i - 1;
    while (j >= 0 && d[j].q < v.q) {
      d[j + 1] = d[j];
      j--;
    }
    d[j + 1] = v;
  }
  int found = 0;
  for (int i = 0; i < n; i++) {
    if (d[i].q < 0.0f) continue; /* merged already */
    const det_t seed = d[i];
    float r = 0, c = 0, s = 0, q = 0;
    int m = 0;
    for (int j = i; j < n; j++) {
      if (d[j].q < 0.0f || overlap_of(&seed, &d[j]) <= overlap) continue;
      r += d[j].r;
      c += d[j].c;
      s += d[j].s;
      q += d[j].q;
      m++;
      d[j].q = -1.0f;
    }
    if (q < min_score) continue;
    const faces_face_t f = {c / m, r / m, s / m, q};
    if (found < max_out) {
      out[found++] = f;
    } else {
      /* Full: the weakest gives way to a stronger one. */
      int weakest = 0;
      for (int k = 1; k < found; k++) {
        if (out[k].score < out[weakest].score) weakest = k;
      }
      if (out[weakest].score < f.score) out[weakest] = f;
    }
  }
  /* Strongest first. */
  for (int i = 1; i < found; i++) {
    const faces_face_t v = out[i];
    int j = i - 1;
    while (j >= 0 && out[j].score < v.score) {
      out[j + 1] = out[j];
      j--;
    }
    out[j + 1] = v;
  }
  return found;
}

int faces_find(const uint8_t *luma, int w, int h, const faces_cascade_t *c,
               const faces_params_t *p, void *scratch, size_t scratch_len,
               faces_face_t *out, int max_out) {
  if (luma == NULL || c == NULL || c->codes == NULL || p == NULL || out == NULL) return 0;
  if (w < 24 || h < 24 || max_out < 1) return 0;
  det_t *d = (det_t *)scratch;
  const int cap = (int)(scratch_len / sizeof(det_t));
  if (d == NULL || cap < 1) return 0;
  const int min_size = p->min_size < 8 ? 8 : p->min_size;
  const int max_size = p->max_size > 0 ? p->max_size : (w < h ? w : h);
  const float shift = p->shift > 0.0f ? p->shift : 0.1f;
  const float step_k = p->scale_step > 1.0f ? p->scale_step : 1.1f;
  int n = 0;
  for (float s = (float)min_size; s <= (float)max_size && n < cap; s *= step_k) {
    const float step = fmax_(shift * s, 1.0f);
    const float edge = s / 2 + 1;
    const int si = (int)s;
    for (float r = edge; r <= (float)h - edge && n < cap; r += step) {
      for (float cc = edge; cc <= (float)w - edge && n < cap; cc += step) {
        const float q = classify(luma, w, c, (int)r, (int)cc, si);
        if (q > 0.0f) {
          const det_t v = {r, cc, s, q};
          d[n++] = v;
        }
      }
    }
  }
  return cluster(d, n, p->overlap, p->min_score, out, max_out);
}

static int round_i(float v) { return (int)(v >= 0 ? v + 0.5f : v - 0.5f); }

/* [lo, hi] at least `min` long, inside [0, full]. */
static void span(float lo, float hi, float min, int full, int *o0, int *o1) {
  if (hi - lo < min) {
    const float mid = (lo + hi) / 2;
    lo = mid - min / 2;
    hi = mid + min / 2;
  }
  if (lo < 0) {
    hi -= lo;
    lo = 0;
  }
  if (hi > (float)full) {
    lo -= hi - (float)full;
    hi = (float)full;
  }
  *o0 = round_i(lo) < 0 ? 0 : round_i(lo);
  *o1 = round_i(hi) > full ? full : round_i(hi);
}

bool faces_window(const faces_face_t *faces, int n, int w, int h, float pad, float min_fraction,
                  int *x0, int *y0, int *x1, int *y1) {
  if (faces == NULL || n < 1) return false;
  const faces_face_t best = faces[0];
  float lx = 1e9f, ly = 1e9f, hx = -1e9f, hy = -1e9f;
  for (int i = 0; i < n; i++) {
    const faces_face_t f = faces[i];
    if (f.size < best.size * 0.5f || f.score < best.score * 0.25f) continue;
    lx = fmin_(lx, f.x - f.size / 2);
    ly = fmin_(ly, f.y - f.size / 2);
    hx = fmax_(hx, f.x + f.size / 2);
    hy = fmax_(hy, f.y + f.size / 2);
  }
  const float grow = best.size * pad;
  span(lx - grow, hx + grow, (float)w * min_fraction, w, x0, x1);
  span(ly - grow, hy + grow, (float)h * min_fraction, h, y0, y1);
  return true;
}
