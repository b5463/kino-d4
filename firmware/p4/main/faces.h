/**
 * Where the faces are, so the wigglegram can pin one (#230).
 *
 * The match that aligns a wigglegram's four frames pins whatever sits in its
 * window. A centred window pins the most textured thing in the middle of
 * the picture; the reference this camera is judged against pins the face,
 * even when a hat brim or a phone in a hand sits nearer the lens and fills
 * the middle. This finds the faces so the window can be theirs - on the
 * camera, because the camera has to do everything Studio does.
 *
 * The detector is pico (Markus et al., "Object Detection with Pixel
 * Intensity Comparisons Organized in Decision Trees", 2014): a cascade of
 * depth-6 decision trees whose nodes compare two pixels of the candidate
 * window, read from the `facefinder` cascade Nenad Markus publishes under
 * the MIT licence (packages/media/assets/facefinder, embedded in the image;
 * THIRD_PARTY_NOTICES.md). It needs no matrix library and no float
 * transcendental. This is a fresh implementation of the published algorithm
 * over that cascade's binary layout, the same one packages/media/src/faces.ts
 * is, so the camera and Studio find the same faces.
 *
 * No ESP-IDF in here, so the host tests can run it; the tables it unpacks
 * into are the caller's, because on the P4 they belong in PSRAM.
 */
#ifndef KINO_FACES_H
#define KINO_FACES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** The cascade, unpacked: node codes, leaf predictions and stage thresholds
 *  each in one array. Filled by faces_cascade_unpack(). */
typedef struct {
  int depth;
  int trees;
  /** Per tree 4 * (1 << depth) int8: four per node (two pixel coordinates in
   *  1/256 of the window), node 0 unused. */
  const int8_t *codes;
  /** Per tree (1 << depth) leaf predictions. */
  const float *preds;
  /** Per tree the running score below which the window is rejected. */
  const float *thresh;
} faces_cascade_t;

/** One face: its centre and its size (the square's side), in plane pixels,
 *  and the summed score of the detections it merged; higher is surer. */
typedef struct {
  float x;
  float y;
  float size;
  float score;
} faces_face_t;

typedef struct {
  /** Smallest face side, px. 20 is the cascade's floor. */
  int min_size;
  /** Largest face side, px. 0: the plane's shorter side. */
  int max_size;
  /** Window step as a fraction of its size. 0.1. */
  float shift;
  /** Size ratio between scales. 1.1. */
  float scale_step;
  /** Clusters below this score are dropped. */
  float min_score;
  /** Overlap (intersection over union) at which two detections are one face. 0.2. */
  float overlap;
} faces_params_t;

/** The defaults above. */
faces_params_t faces_params_default(void);

/**
 * How many bytes faces_cascade_unpack() needs for `bytes`, 0 when the file
 * is not a cascade (an 8-byte header, depth and tree count as little-endian
 * int32, then per tree the codes, the leaves and the threshold, and a length
 * that agrees with all of that).
 */
size_t faces_cascade_bytes(const uint8_t *bytes, size_t len);

/** Unpack into `buf` (at least faces_cascade_bytes(), 4-byte aligned). */
bool faces_cascade_unpack(const uint8_t *bytes, size_t len, void *buf, size_t buf_len,
                          faces_cascade_t *out);

/**
 * Every face in the `w` x `h` 8-bit luma plane, strongest first, up to
 * `max_out`. `scratch` holds the raw detections before they are merged;
 * faces_scratch_bytes() says how much, and a scratch that fills simply
 * stops the scan early with what it has. Returns the count.
 */
int faces_find(const uint8_t *luma, int w, int h, const faces_cascade_t *c,
               const faces_params_t *p, void *scratch, size_t scratch_len,
               faces_face_t *out, int max_out);

/** Scratch for `n` raw detections. 512 is plenty for a photograph. */
size_t faces_scratch_bytes(int n);

/**
 * The window to measure on when faces were found: the faces' bounding box,
 * grown by `pad` of the largest face on each side (the hair, the shoulders),
 * never narrower than `min_fraction` of the plane on either axis (a small
 * face alone is too little texture for a coarse sweep), shifted to stay
 * inside the plane. Faces under half the size or a quarter the score of the
 * strongest are left out: the poster behind the people. False when there is
 * no face to pin, and the caller keeps its centred window.
 */
bool faces_window(const faces_face_t *faces, int n, int w, int h, float pad, float min_fraction,
                  int *x0, int *y0, int *x1, int *y1);

#endif /* KINO_FACES_H */
