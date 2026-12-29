// One focus across the lenses of an autofocus bank (#319). See lens_focus.h.
#include "lens_focus.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "cam_link.h"
#include "config_store.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h" /* xTaskCreateWithCaps */
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "klog.h"
#include "lens_focus_rules.h"
#include "viewfinder.h"

/* One exchange with a node. A focus request is a few register writes. */
#define EXCHANGE_MS 500
/* The same exchange in front of the trigger. A lens that is parked answers a
 * repeat in a few ms; one that does not answer must not hold the press. With
 * 500 here a lens that had gone quiet on its socket cost a press 536 ms
 * (KD4-D121BC, cam3, 2026-12-28). */
#define PRESS_EXCHANGE_MS 120
/* The whole search, all lenses at once. The node gives a search up at 5 s;
 * this is that plus the polling. */
#define SEARCH_BUDGET_MS 5500
/* A node that has just woken is still loading its focus program: 4.0 s
 * measured, from the node's own log. */
#define LOAD_WAIT_MS 6000
#define FOCUS_TASK_STACK 4096
#define SEARCH_POLL_MS 100
/* A parked lens's coil settles before the frame that counts. */
#define SETTLE_MS 60

typedef struct {
  char session[20];   /* the node boot this record belongs to */
  bool no_drive;      /* this node answered UNSUPPORTED_COMMAND in this session */
  bool probed;
  char node_state[12];
  int node_position;  /* 0..1023, -1 unknown */
  int manual;         /* CAMERA_FOCUS set, node units, -1 none */
} lens_t;

static lens_t s_lens[LENSFOCUS_CAMS];
static bool s_inited, s_hold, s_ever_fitted;
/* Node units: the median of the last search that found anything. A lens with
 * no result of its own is parked here. */
static int s_last = -1;
/* What each lens's own search found on the host's last searches (0..255),
 * oldest overwritten: store-fixed keeps the middle of them, because one
 * search of one lens strays (lens 2, eight searches of one box: 10 to 81). */
#define HIST 8
static uint8_t s_hist[LENSFOCUS_CAMS][HIST];
static uint8_t s_hist_n[LENSFOCUS_CAMS], s_hist_at[LENSFOCUS_CAMS];
/* Lens records and searches belong to whoever holds this. A press raises
 * s_abort first, so a background search lets go inside one poll. */
static SemaphoreHandle_t s_mu;
static volatile bool s_abort;
static TaskHandle_t s_task;
static int s_exchange_ms = EXCHANGE_MS; /* written only with s_mu held */

static void take(void) {
  if (s_mu != NULL) xSemaphoreTake(s_mu, portMAX_DELAY);
}
static void give(void) {
  if (s_mu != NULL) xSemaphoreGive(s_mu);
}

static void init_once(void) {
  if (s_inited) return;
  for (int i = 0; i < LENSFOCUS_CAMS; i++) {
    s_lens[i].node_position = -1;
    s_lens[i].manual = -1;
  }
  s_inited = true;
}

/* The lens's record, emptied when its node has restarted: a node comes up
 * with its lens at rest and its focus program loading. */
static lens_t *lens_for(int cam, const camlink_info_t *info) {
  init_once();
  lens_t *l = &s_lens[cam];
  if (strncmp(l->session, info->session, sizeof l->session) != 0) {
    const int manual = l->manual;
    memset(l, 0, sizeof *l);
    snprintf(l->session, sizeof l->session, "%s", info->session);
    l->node_position = -1;
    l->manual = manual; /* the person's setting outlives a lens-bank sleep */
  }
  return l;
}

/* One NL_CMD_FOCUS exchange; the reply's focus object into the record. */
static esp_err_t exchange(int cam, lens_t *l, const char *req) {
  char resp[200], code[24];
  const esp_err_t err = camlink_focus_ch(cam, req, resp, sizeof resp, s_exchange_ms, code, sizeof code);
  l->probed = true;
  if (err != ESP_OK) {
    if (strcmp(code, "UNSUPPORTED_COMMAND") == 0) l->no_drive = true;
    if (strcmp(code, "NOT_READY") == 0) snprintf(l->node_state, sizeof l->node_state, "loading");
    return err;
  }
  cJSON *json = cJSON_Parse(resp);
  if (json == NULL) return ESP_ERR_INVALID_RESPONSE;
  const cJSON *f = cJSON_GetObjectItem(json, "focus");
  const cJSON *st = cJSON_GetObjectItem(f, "state");
  const cJSON *pos = cJSON_GetObjectItem(f, "position");
  if (cJSON_IsString(st)) snprintf(l->node_state, sizeof l->node_state, "%s", st->valuestring);
  if (cJSON_IsNumber(pos)) l->node_position = pos->valueint;
  cJSON_Delete(json);
  return ESP_OK;
}

/* The lens, if it can be focused now: online, an autofocus sensor, and a
 * node that knows the command. Asks the node once per boot of it. */
static lens_t *drive(int cam) {
  camlink_info_t info;
  camlink_get_info_ch(cam, &info);
  if (!info.online || !info.autofocus) return NULL;
  lens_t *l = lens_for(cam, &info);
  if (!l->probed) (void)exchange(cam, l, NULL);
  if (l->no_drive) return NULL;
  s_ever_fitted = true;
  return l;
}

bool lensfocus_fitted(void) {
  for (int i = 0; i < LENSFOCUS_CAMS; i++) (void)drive(i);
  /* Sticky: with the lens bank asleep nothing is online, and a host that
   * asks then must not lose its focus controls. */
  return s_ever_fitted;
}

const char *lensfocus_mode(void) {
  return lfr_mode_name(lfr_mode(config_str("wiggle.focusMode", LENSFOCUS_DEFAULT_MODE)));
}

void lensfocus_cam(int cam, lensfocus_cam_t *out) {
  memset(out, 0, sizeof *out);
  out->position = -1;
  snprintf(out->state, sizeof out->state, "idle");
  if (cam < 0 || cam >= LENSFOCUS_CAMS) return;
  init_once();
  const lens_t *l = &s_lens[cam];
  camlink_info_t info;
  camlink_get_info_ch(cam, &info);
  out->fitted = info.online && info.autofocus && !l->no_drive && l->probed;
  if (!out->fitted) return;
  snprintf(out->state, sizeof out->state, "%s", lfr_contract_state(l->node_state));
  out->locked = strcmp(out->state, "locked") == 0;
  /* At rest the lens has not been driven: null on the wire. */
  if (out->locked && l->node_position >= 0) out->position = lfr_to_contract(l->node_position);
}

static bool park(int cam, lens_t *l, int node_position) {
  char req[48];
  snprintf(req, sizeof req, "{\"action\":\"set\",\"position\":%d}", node_position);
  const bool was = strcmp(l->node_state, "held") == 0 && l->node_position == node_position;
  if (exchange(cam, l, req) != ESP_OK) return false;
  return !was; /* true when the lens was told to move */
}

/* All of `mask` at once: start, watch, then hold every lens on what its own
 * search found, once the lenses agree on a subject (lfr_agree): a lens that
 * found nothing, or one outside the agreeing group, is parked on the
 * group's median instead.
 * Returns false when a press ended it; the press parks the lenses itself. */
static bool search_held(uint32_t mask, lensfocus_report_t *out);

/* The finder stands still for the length of a search. A finder frame puts
 * the node's sensor on a small size, and the focus processor does not sweep
 * on one (focus.c): with the finder live every search would run out its 5 s
 * and find nothing. The bench never showed it, because a host on the port
 * stops the finder. */
static bool search(uint32_t mask, lensfocus_report_t *out) {
  (void)viewfinder_hold(VF_HOLD_MS);
  const bool done = search_held(mask, out);
  viewfinder_release();
  return done;
}

static bool search_held(uint32_t mask, lensfocus_report_t *out) {
  lens_t *l[LENSFOCUS_CAMS] = {0};
  uint32_t pending = 0;
  for (int i = 0; i < LENSFOCUS_CAMS; i++) {
    if (s_abort) return false;
    if ((mask & (1u << i)) == 0 || (l[i] = drive(i)) == NULL) continue;
    if (exchange(i, l[i], "{\"action\":\"trigger\"}") == ESP_OK) {
      pending |= 1u << i;
      out->searched |= 1u << i;
    }
  }
  const int64_t end = esp_timer_get_time() + (int64_t)SEARCH_BUDGET_MS * 1000;
  while (pending != 0 && esp_timer_get_time() < end) {
    if (s_abort) return false;
    vTaskDelay(pdMS_TO_TICKS(SEARCH_POLL_MS));
    for (int i = 0; i < LENSFOCUS_CAMS; i++) {
      if ((pending & (1u << i)) == 0) continue;
      if (s_abort) return false;
      if (exchange(i, l[i], NULL) != ESP_OK || strcmp(l[i]->node_state, "searching") != 0) {
        pending &= ~(1u << i);
      }
    }
  }
  int own[LENSFOCUS_CAMS];
  for (int i = 0; i < LENSFOCUS_CAMS; i++) own[i] = -1;
  for (int i = 0; i < LENSFOCUS_CAMS; i++) {
    if ((out->searched & (1u << i)) == 0) continue;
    if (strcmp(l[i]->node_state, "focused") == 0 && l[i]->node_position >= 0) {
      out->focused |= 1u << i;
      out->found_at[i] = lfr_to_contract(l[i]->node_position);
      own[i] = l[i]->node_position;
    }
  }
  int agreed[LENSFOCUS_CAMS];
  const int subject = lfr_agree(own, LENSFOCUS_CAMS, agreed);
  if (subject >= 0) s_last = subject;
  bool moved = false;
  for (int i = 0; i < LENSFOCUS_CAMS; i++) {
    if ((out->searched & (1u << i)) == 0) continue;
    /* A press parks the lenses itself, on its own shorter exchange. */
    if (s_abort) return false;
    if (s_last >= 0) {
      moved |= park(i, l[i], subject >= 0 ? agreed[i] : s_last);
    } else if (strcmp(l[i]->node_state, "idle") != 0) {
      /* Nothing found now or before: back to rest, not wherever the sweep
       * stopped. */
      (void)exchange(i, l[i], "{\"action\":\"release\"}");
      moved = true;
    }
  }
  if (moved) vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
  for (int i = 0; i < LENSFOCUS_CAMS; i++) {
    if (l[i] != NULL && (out->searched & (1u << i)) != 0 && l[i]->node_position >= 0 &&
        strcmp(l[i]->node_state, "held") == 0) {
      out->position[i] = lfr_to_contract(l[i]->node_position);
    }
  }
  return true;
}

static void report_clear(lensfocus_report_t *out) {
  memset(out, 0, sizeof *out);
  for (int i = 0; i < LENSFOCUS_CAMS; i++) out->position[i] = out->found_at[i] = -1;
}

static void log_report(const char *what, const lensfocus_report_t *r) {
  char line[64];
  size_t at = 0;
  for (int i = 0; i < LENSFOCUS_CAMS; i++) {
    const int n = r->position[i] >= 0
        ? snprintf(line + at, sizeof line - at, " %d%s", r->position[i],
                   (r->focused & (1u << i)) != 0 ? "" : "*")
        : snprintf(line + at, sizeof line - at, " -");
    if (n < 0 || (size_t)n >= sizeof line - at) break;
    at += (size_t)n;
  }
  char each[48];
  at = 0;
  each[0] = '\0';
  for (int i = 0; i < LENSFOCUS_CAMS && r->searched != 0; i++) {
    const int n = r->found_at[i] >= 0 ? snprintf(each + at, sizeof each - at, " %d", r->found_at[i])
                                      : snprintf(each + at, sizeof each - at, " -");
    if (n < 0 || (size_t)n >= sizeof each - at) break;
    at += (size_t)n;
  }
  /* A star: parked there, not found by its own search. */
  klog("P4", "focus %s: %d of %d found in %lu ms, lens at%s%s%s", what,
       __builtin_popcount(r->focused), __builtin_popcount(r->searched), (unsigned long)r->ms, line,
       each[0] != '\0' ? ", each found" : "", each);
}

void lensfocus_before_capture(uint32_t ask, lensfocus_report_t *out) {
  report_clear(out);
  init_once();
  const int64_t t0 = esp_timer_get_time();
  const lfr_mode_t mode = lfr_mode(config_str("wiggle.focusMode", LENSFOCUS_DEFAULT_MODE));
  /* A search in the background lets go inside one poll. */
  s_abort = true;
  take();
  s_abort = false;
  s_exchange_ms = PRESS_EXCHANGE_MS;
  bool moved = false;
  for (int i = 0; i < LENSFOCUS_CAMS; i++) {
    lens_t *l;
    if ((ask & (1u << i)) == 0 || (l = drive(i)) == NULL) continue;
    int want = -1; /* node units */
    if (s_hold && strcmp(l->node_state, "held") == 0 && l->node_position >= 0) {
      /* A host's trigger or set is held until it lets go, in every mode. */
      want = l->node_position;
    } else if (mode == LFR_AUTO) {
      /* Where the last search or set left this lens. A parked lens is
       * parked again, which costs nothing on the node. A lens caught in a
       * search, or one whose node restarted, goes to the last median. With
       * no search behind it yet the lens shoots where it stands. */
      if (strcmp(l->node_state, "held") == 0 && l->node_position >= 0) want = l->node_position;
      else if (s_last >= 0) want = s_last;
      /* Caught in the first search there has been: the node goes on sweeping
       * unless it is told to stop, and the frame would be taken mid-sweep. */
      else want = strcmp(l->node_state, "searching") == 0 ? -1 : -2;
    } else if (mode == LFR_FIXED) {
      char key[24];
      snprintf(key, sizeof key, "body.focus.cam%d", i + 1);
      const int stored = config_int(key, -1);
      want = stored >= 0 ? lfr_to_node(stored) : -1;
    } else {
      want = l->manual;
    }
    out->ran = true;
    if (want == -2) {
      /* Still on its own search result; nothing to write. */
    } else if (want >= 0) {
      moved |= park(i, l, want);
    } else if (strcmp(l->node_state, "idle") != 0 && strcmp(l->node_state, "loading") != 0) {
      /* Nothing stored for this lens: its rest position, far focus. */
      (void)exchange(i, l, "{\"action\":\"release\"}");
      moved = true;
    }
    if (strcmp(l->node_state, "held") == 0 || strcmp(l->node_state, "focused") == 0) {
      out->position[i] = lfr_to_contract(l->node_position);
    }
  }
  s_exchange_ms = EXCHANGE_MS;
  give();
  if (moved) vTaskDelay(pdMS_TO_TICKS(SETTLE_MS));
  out->ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
  if (moved) log_report(lfr_mode_name(mode), out);
}

/* The search nobody waits for. */
static void focus_task(void *arg) {
  (void)arg;
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (lfr_mode(config_str("wiggle.focusMode", LENSFOCUS_DEFAULT_MODE)) != LFR_AUTO || s_hold) continue;
    lensfocus_report_t r;
    report_clear(&r);
    take();
    /* A bank that has just woken: until no lens is still loading. */
    const int64_t t0 = esp_timer_get_time();
    bool loading = true;
    while (loading && !s_abort && esp_timer_get_time() - t0 < (int64_t)LOAD_WAIT_MS * 1000) {
      loading = false;
      for (int i = 0; i < LENSFOCUS_CAMS; i++) {
        lens_t *l = drive(i);
        if (l == NULL) continue;
        /* A loading node answers a status request, with that state; it
         * refuses only the commands that move the lens. */
        (void)exchange(i, l, NULL);
        if (strcmp(l->node_state, "loading") == 0) loading = true;
      }
      if (loading) vTaskDelay(pdMS_TO_TICKS(100));
    }
    const int64_t t1 = esp_timer_get_time();
    const bool done = !s_abort && search((1u << LENSFOCUS_CAMS) - 1, &r);
    give();
    r.ms = (uint32_t)((esp_timer_get_time() - t1) / 1000);
    if (done && r.searched != 0) log_report("search", &r);
  }
}

void lensfocus_init(void) {
  if (s_mu != NULL) return;
  s_mu = xSemaphoreCreateMutex();
  /* The stack from PSRAM: internal RAM is the body's scarce pool, and this
   * task only talks to nodes. */
  if (xTaskCreateWithCaps(focus_task, "lens_focus", FOCUS_TASK_STACK, NULL, 3, &s_task,
                          MALLOC_CAP_SPIRAM) != pdPASS) {
    s_task = NULL;
    klog("P4", "focus: no background search, the task did not start");
  }
}

void lensfocus_kick(void) {
  /* Not gated on a lens having answered before: after a start the first
   * kick is the bank waking, and the task is what asks the lenses. On a bank
   * with no focus drive it finds none and goes back to sleep. */
  if (s_task != NULL) xTaskNotifyGive(s_task);
}

esp_err_t lensfocus_search_all(lensfocus_report_t *out) {
  report_clear(out);
  const int64_t t0 = esp_timer_get_time();
  s_abort = true;
  take();
  s_abort = false;
  (void)search((1u << LENSFOCUS_CAMS) - 1, out);
  give();
  out->ran = out->searched != 0;
  out->ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
  if (!out->ran) return ESP_ERR_NOT_FOUND;
  log_report("search (host)", out);
  for (int i = 0; i < LENSFOCUS_CAMS; i++) {
    if (out->found_at[i] < 0) continue;
    s_hist[i][s_hist_at[i]] = (uint8_t)out->found_at[i];
    s_hist_at[i] = (uint8_t)((s_hist_at[i] + 1) % HIST);
    if (s_hist_n[i] < HIST) s_hist_n[i]++;
  }
  s_hold = true;
  return ESP_OK;
}

static void forget_found(void) {
  memset(s_hist_n, 0, sizeof s_hist_n);
  memset(s_hist_at, 0, sizeof s_hist_at);
}

void lensfocus_hold(bool hold) {
  s_hold = hold;
  /* Letting go ends the subject the searches were on. */
  if (!hold) forget_found();
}
bool lensfocus_held(void) { return s_hold; }

esp_err_t lensfocus_set(int cam, int position, const char **code) {
  *code = "UNSUPPORTED_COMMAND";
  if (cam < 0 || cam >= LENSFOCUS_CAMS) return ESP_ERR_INVALID_ARG;
  s_abort = true;
  take();
  s_abort = false;
  lens_t *l = drive(cam);
  if (l == NULL) {
    give();
    return ESP_ERR_NOT_SUPPORTED;
  }
  const int want = lfr_to_node(position);
  char req[48];
  snprintf(req, sizeof req, "{\"action\":\"set\",\"position\":%d}", want);
  const esp_err_t err = exchange(cam, l, req);
  give();
  if (err != ESP_OK) {
    *code = strcmp(l->node_state, "loading") == 0 ? "BUSY" : "CAM_UNREACHABLE";
    return err;
  }
  /* The drive read back is the only witness the node has: a coil that does
   * not take the write reads something else. */
  if (l->node_position != want) {
    *code = "VCM_STUCK";
    return ESP_FAIL;
  }
  l->manual = want;
  /* A lens put somewhere by hand: what is stored is where it stands. */
  s_hist_n[cam] = s_hist_at[cam] = 0;
  s_hold = true;
  return ESP_OK;
}

uint32_t lensfocus_store_fixed(void) {
  uint32_t stored = 0;
  cJSON *patch = cJSON_CreateObject();
  cJSON *body = cJSON_AddObjectToObject(patch, "body");
  cJSON *focus = cJSON_AddObjectToObject(body, "focus");
  bool any_found = false;
  for (int i = 0; i < LENSFOCUS_CAMS; i++) any_found |= s_hist_n[i] > 0;
  for (int i = 0; i < LENSFOCUS_CAMS; i++) {
    lensfocus_cam_t c;
    lensfocus_cam(i, &c);
    if (!c.fitted || !c.locked || c.position < 0) continue;
    /* After searches, a lens none of them found anything for stands on the
     * others' median: not its own focus, and not stored as one. A lens put
     * there by hand is. */
    if (any_found && s_hist_n[i] == 0 && s_lens[i].manual < 0) continue;
    /* After searches from the host: the middle of what this lens's own
     * searches found, not the shared place it was parked on afterwards. */
    int position = c.position;
    if (s_hist_n[i] > 0) {
      int v[HIST];
      for (int k = 0; k < s_hist_n[i]; k++) v[k] = s_hist[i][k];
      position = lfr_median(v, s_hist_n[i]);
    }
    char key[8];
    snprintf(key, sizeof key, "cam%d", i + 1);
    cJSON_AddNumberToObject(focus, key, position);
    stored |= 1u << i;
  }
  if (stored != 0 && (config_merge(patch) != ESP_OK || config_save() != ESP_OK)) stored = 0;
  if (stored != 0) forget_found();
  cJSON_Delete(patch);
  return stored;
}
