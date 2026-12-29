/*
 * Host tests for firmware/p4/main/lens_focus_rules.h - the parts of the lens
 * focus that need no hardware (#319).
 *
 *   make -C firmware/p4/host_tests test-focus
 *
 * What is guarded: a config with no focus mode, or one this firmware does not
 * know, must not start searches (party-fixed); a lens that is searching or
 * loading is never reported locked; positions survive the 8-bit/10-bit trip;
 * and one lens that locked onto the background does not move the bank.
 */
#include <stdio.h>
#include <string.h>

#include "lens_focus_rules.h"

static int failed;
#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
      failed++; \
    } \
  } while (0)

int main(void) {
  /* the mode */
  CHECK(lfr_mode(NULL) == LFR_FIXED);
  CHECK(lfr_mode("") == LFR_FIXED);
  CHECK(lfr_mode("continuous") == LFR_FIXED);
  CHECK(lfr_mode("party-fixed") == LFR_FIXED);
  CHECK(lfr_mode("party-auto") == LFR_AUTO);
  CHECK(lfr_mode("manual") == LFR_MANUAL);
  CHECK(strcmp(lfr_mode_name(LFR_AUTO), "party-auto") == 0);
  CHECK(strcmp(lfr_mode_name(LFR_FIXED), "party-fixed") == 0);
  CHECK(strcmp(lfr_mode_name(LFR_MANUAL), "manual") == 0);
  CHECK(lfr_mode_valid("party-auto") && lfr_mode_valid("party-fixed") && lfr_mode_valid("manual"));
  CHECK(!lfr_mode_valid(NULL) && !lfr_mode_valid("") && !lfr_mode_valid("auto"));
  /* every valid name round-trips */
  CHECK(strcmp(lfr_mode_name(lfr_mode("party-auto")), "party-auto") == 0);
  CHECK(strcmp(lfr_mode_name(lfr_mode("manual")), "manual") == 0);

  /* the node's state on the wire */
  CHECK(strcmp(lfr_contract_state("focused"), "locked") == 0);
  CHECK(strcmp(lfr_contract_state("held"), "locked") == 0);
  CHECK(strcmp(lfr_contract_state("searching"), "searching") == 0);
  CHECK(strcmp(lfr_contract_state("failed"), "failed") == 0);
  CHECK(strcmp(lfr_contract_state("load-failed"), "failed") == 0);
  CHECK(strcmp(lfr_contract_state("idle"), "idle") == 0);
  CHECK(strcmp(lfr_contract_state("loading"), "idle") == 0);
  CHECK(strcmp(lfr_contract_state("busy"), "idle") == 0);
  CHECK(strcmp(lfr_contract_state("none"), "idle") == 0);
  CHECK(strcmp(lfr_contract_state(NULL), "idle") == 0);
  CHECK(strcmp(lfr_contract_state(""), "idle") == 0);

  /* positions: the node's ten bits, the contract's eight */
  CHECK(lfr_to_contract(-1) == -1);
  CHECK(lfr_to_contract(0) == 0);
  CHECK(lfr_to_contract(313) == 78);
  CHECK(lfr_to_contract(1023) == 255);
  CHECK(lfr_to_contract(5000) == 255);
  CHECK(lfr_to_node(-5) == 0);
  CHECK(lfr_to_node(78) == 312);
  CHECK(lfr_to_node(255) == 1020);
  CHECK(lfr_to_node(900) == 1020);
  for (int c = 0; c <= 255; c++) CHECK(lfr_to_contract(lfr_to_node(c)) == c);

  /* the median the bank is parked on */
  CHECK(lfr_median(NULL, 3) == -1);
  {
    int none[1] = {7};
    CHECK(lfr_median(none, 0) == -1);
    int one[1] = {313};
    CHECK(lfr_median(one, 1) == 313);
    int two[2] = {400, 300};
    CHECK(lfr_median(two, 2) == 300); /* the lower middle */
    int three[3] = {320, 900, 310};
    CHECK(lfr_median(three, 3) == 320); /* the lens on the background does not drag it */
    int four[4] = {57, 327, 185, 71};  /* cam4's four results on one scene, 2026-12-28 */
    CHECK(lfr_median(four, 4) == 71);
    int same[4] = {300, 300, 300, 300};
    CHECK(lfr_median(same, 4) == 300);
  }

  /* where the lenses are parked: they agree on one subject first */
  CHECK(lfr_clamp_node(-40) == 0 && lfr_clamp_node(1500) == 1023 && lfr_clamp_node(512) == 512);
  {
    int p[4];
    /* a box at 1 m: 14, 24, 81, 64 of 255, one subject, each its own */
    const int box[4] = {56, 96, 324, 256};
    CHECK(lfr_agree(box, 4, p) == 96 && p[0] == 56 && p[1] == 96 && p[2] == 324 && p[3] == 256);
    /* 2 m with one stray: 39, 57, 60 and 171 */
    const int stray[4] = {156, 228, 240, 684};
    CHECK(lfr_agree(stray, 4, p) == 228 && p[0] == 156 && p[2] == 240 && p[3] == 228);
    /* CAP_002975: 109, 94 on the desk, 6, 28 on the monitor. Two and two: the nearer */
    const int depth[4] = {436, 376, 24, 112};
    CHECK(lfr_agree(depth, 4, p) == 376 && p[0] == 436 && p[1] == 376 && p[2] == 376 && p[3] == 376);
    /* three far and one near: the three */
    const int three[4] = {40, 600, 80, 120};
    CHECK(lfr_agree(three, 4, p) == 80 && p[1] == 80 && p[0] == 40 && p[3] == 120);
    /* a lens that found nothing goes with the group */
    const int none1[4] = {200, -1, 240, 260};
    CHECK(lfr_agree(none1, 4, p) == 240 && p[1] == 240 && p[0] == 200);
    /* the edge: 280 apart is one subject, 281 is two */
    const int edge[2] = {100, 380}, over[2] = {100, 381};
    CHECK(lfr_agree(edge, 2, p) == 100 && p[0] == 100 && p[1] == 380);
    CHECK(lfr_agree(over, 2, p) == 381 && p[0] == 381 && p[1] == 381);
    /* one lens alone, and none */
    const int one[4] = {-1, -1, 512, -1}, nil[4] = {-1, -1, -1, -1};
    CHECK(lfr_agree(one, 4, p) == 512 && p[0] == 512 && p[2] == 512);
    CHECK(lfr_agree(nil, 4, p) == -1 && p[0] == -1 && p[3] == -1);
  }

  if (failed) {
    printf("%d check(s) failed\n", failed);
    return 1;
  }
  printf("lens_focus_rules: all checks pass\n");
  return 0;
}
