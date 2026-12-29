// The rules of lens_focus.c that need no hardware (#319). Host-tested.
#ifndef KINO_LENS_FOCUS_RULES_H
#define KINO_LENS_FOCUS_RULES_H

#include <string.h>

typedef enum { LFR_AUTO = 0, LFR_FIXED, LFR_MANUAL } lfr_mode_t;

/* `wiggle.focusMode`. Anything unknown is party-fixed, the default: the
 * mode in which no lens moves unless a position was stored for it. */
static inline lfr_mode_t lfr_mode(const char *s) {
  if (s != NULL && strcmp(s, "party-auto") == 0) return LFR_AUTO;
  if (s != NULL && strcmp(s, "manual") == 0) return LFR_MANUAL;
  return LFR_FIXED;
}

static inline const char *lfr_mode_name(lfr_mode_t m) {
  return m == LFR_FIXED ? "party-fixed" : m == LFR_MANUAL ? "manual" : "party-auto";
}

static inline int lfr_mode_valid(const char *s) {
  return s != NULL && (strcmp(s, "party-auto") == 0 || strcmp(s, "party-fixed") == 0 ||
                       strcmp(s, "manual") == 0);
}

/* The node's focus state to the contract's FocusState. A lens that found
 * focus and a lens parked on a position are both "locked": it will not move
 * until told. "loading" and "busy" have nothing to show a person yet. */
static inline const char *lfr_contract_state(const char *node) {
  if (node == NULL) return "idle";
  if (strcmp(node, "focused") == 0 || strcmp(node, "held") == 0) return "locked";
  if (strcmp(node, "searching") == 0) return "searching";
  if (strcmp(node, "failed") == 0 || strcmp(node, "load-failed") == 0) return "failed";
  return "idle";
}

/* The node's drive is ten bits, the contract's position eight. */
static inline int lfr_to_contract(int node) {
  if (node < 0) return -1;
  return node > 1023 ? 255 : node / 4;
}
static inline int lfr_to_node(int contract) {
  if (contract < 0) contract = 0;
  if (contract > 255) contract = 255;
  return contract * 4;
}

/* The middle of `n` positions, the lower middle of an even count: a lens
 * that found nothing is parked where most of the others stopped, and one
 * lens that locked onto the background does not drag it. -1 for none.
 * Sorts `v` in place; n is at most four. */
static inline int lfr_median(int *v, int n) {
  if (v == NULL || n <= 0) return -1;
  for (int i = 1; i < n; i++) {
    for (int j = i; j > 0 && v[j - 1] > v[j]; j--) {
      const int t = v[j];
      v[j] = v[j - 1];
      v[j - 1] = t;
    }
  }
  return v[(n - 1) / 2];
}

#define LFR_NODE_MAX 1023

static inline int lfr_clamp_node(int p) { return p < 0 ? 0 : p > LFR_NODE_MAX ? LFR_NODE_MAX : p; }

/*
 * Where each lens is parked after a search, node units: the lenses agree on
 * one subject first.
 *
 * Each lens searches alone, and in a scene with depth they do not choose
 * alike: the owner's desk in front of a monitor, 2026-12-29 (CAP_002975),
 * was shot with the lenses on 109, 94, 6 and 28 of 255, two on the desk and
 * two on the monitor. A wigglegram wants one subject sharp in all four.
 *
 * Four heads in one bracket also do not focus one subject at one position:
 * 14, 24, 81 and 64 on a box at 1 m, 39, 53, 60 and 60 at 2 m, and one
 * shared position left a lens soft. So lenses within LFR_SAME of each other
 * are taken to be on one subject and each keeps its own result. The widest
 * spread seen on one subject is 67 of 255; LFR_SAME is 70.
 *
 * The subject is the largest such group. With two groups the same size it
 * is the nearer one (the higher drive): what stands in front of a party
 * camera is what the picture is of. A lens outside the group, or one that
 * found nothing (`found` < 0), is parked on the group's median.
 *
 * `park[i]` is filled for every i. Returns the group's median, or -1 with
 * `park` all -1 when no lens found anything.
 */
#define LFR_SAME 280
#define LFR_LENSES_MAX 8
static inline int lfr_agree(const int *found, int n, int *park) {
  int best_low = -1, best_count = 0;
  if (n > LFR_LENSES_MAX) n = LFR_LENSES_MAX;
  for (int i = 0; i < n; i++) {
    if (found[i] < 0) continue;
    int count = 0;
    for (int j = 0; j < n; j++) {
      if (found[j] >= found[i] && found[j] <= found[i] + LFR_SAME) count++;
    }
    if (count > best_count || (count == best_count && found[i] > best_low)) {
      best_count = count;
      best_low = found[i];
    }
  }
  if (best_count == 0) {
    for (int i = 0; i < n; i++) park[i] = -1;
    return -1;
  }
  int group[LFR_LENSES_MAX], g = 0;
  for (int i = 0; i < n; i++) {
    if (found[i] >= best_low && found[i] <= best_low + LFR_SAME) group[g++] = found[i];
  }
  const int subject = lfr_clamp_node(lfr_median(group, g));
  for (int i = 0; i < n; i++) {
    park[i] = (found[i] >= best_low && found[i] <= best_low + LFR_SAME) ? found[i] : subject;
  }
  return subject;
}

#endif
