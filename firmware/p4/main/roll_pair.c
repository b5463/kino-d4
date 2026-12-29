/*
 * Pairing with a code, and a roll started from the glass. See roll_pair.h.
 */
#include "roll_pair.h"

#include <string.h>

#ifndef KINO_RADIO

roll_offer_t roll_offer(void) { return ROLL_OFFER_STUDIO; }
void roll_pair_view(roll_pair_view_t *out) { memset(out, 0, sizeof *out); }
void roll_pair_begin(void) {}
void roll_pair_tick(void) {}
void roll_pair_cancel(void) {}
void roll_make_view(roll_make_view_t *out) { memset(out, 0, sizeof *out); }
void roll_make_begin(void) {}
void roll_make_ack(void) {}

#else /* KINO_RADIO */

#include <stdio.h>

#include "cJSON.h"
#include "clock.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kdp_server.h"
#include "klog.h"
#include "roll_client.h"
#include "roll_http.h"
#include "roll_state.h"

/** The server's numbers, clamped: a reply cannot make the camera poll every
 * millisecond or hold a code up for a day. */
#define PAIR_INTERVAL_MIN_S 2
#define PAIR_INTERVAL_MAX_S 30
#define PAIR_LIFE_MIN_S 30
#define PAIR_LIFE_MAX_S 1800
/** Claims that got no reply at all, in a row, before the pairing gives up. At
 * the 3 s interval and the 15 s HTTP timeout this is a minute or more of a
 * dead uplink; a single lost reply only costs one interval. */
#define PAIR_SILENT_MAX 6

#define PAIR_ID_LEN 48
#define PAIR_POLL_TOKEN_LEN 64

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

/* Everything below is read and written under s_mux, a few bytes at a time. */
static struct {
  roll_pair_state_t state;
  roll_why_t why;
  char code[ROLL_PAIR_CODE_LEN];
  char verify_url[ROLL_PAIR_URL_LEN];
  char pairing_id[PAIR_ID_LEN];
  char poll_token[PAIR_POLL_TOKEN_LEN];
  int64_t expires_us;
  int64_t next_claim_us;
  int interval_s;
  int silent;
  bool claim_on_air;
  /* Bumped by begin and cancel. A job that finds another number than the one
   * it started under belongs to a pairing that is over. */
  uint32_t gen;
} s_pair;

static struct {
  roll_make_state_t state;
  roll_why_t why;
} s_make;

static void serial_of_this_camera(char *out, size_t cap) {
  /* The derivation main.c and roll_client.c use: a fact about the chip. */
  uint8_t mac[6] = {0};
  (void)esp_efuse_mac_get_default(mac);
  snprintf(out, cap, "KD4-%02X%02X%02X", mac[3], mac[4], mac[5]);
}

static roll_why_t why_of_status(int status) {
  if (status == 0) return ROLL_WHY_UNREACHABLE;
  if (status == 401 || status == 403) return ROLL_WHY_REFUSED;
  if (status == 404 || status == 410) return ROLL_WHY_EXPIRED;
  if (status == 409) return ROLL_WHY_TAKEN;
  return ROLL_WHY_SERVER;
}

/* The pairing ends: nothing of it stays but the state and the reason. */
static void pair_end_locked(roll_pair_state_t state, roll_why_t why) {
  const uint32_t gen = s_pair.gen;
  memset(&s_pair, 0, sizeof s_pair);
  s_pair.gen = gen;
  s_pair.state = state;
  s_pair.why = why;
}

/* One unauthenticated JSON POST. The reply text lands in `response`. */
static void post_json(const char *path, cJSON *body, char *response, size_t cap, roll_http_out_t *out) {
  memset(out, 0, sizeof *out);
  response[0] = '\0';
  char *text = body != NULL ? cJSON_PrintUnformatted(body) : NULL;
  cJSON_Delete(body);
  if (text == NULL) return; /* status 0: reads as no reply */
  const roll_http_req_t req = {
      .method = "POST",
      .path = path,
      .json_body = text,
      .authenticate = false,
      .response = response,
      .response_cap = cap,
  };
  roll_http_perform(&req, out);
  /* The claim's body carries the poll token. */
  memset(text, 0, strlen(text));
  cJSON_free(text);
}

/* ------------------------------------------------------------------ */
/* Step 1: ask for a code                                             */
/* ------------------------------------------------------------------ */

static void pair_start_job(void) {
  taskENTER_CRITICAL(&s_mux);
  const uint32_t gen = s_pair.gen;
  const bool wanted = s_pair.state == ROLL_PAIR_ASKING;
  taskEXIT_CRITICAL(&s_mux);
  if (!wanted) return;

  char why[64];
  if (!roll_api_ready(why, sizeof why)) {
    klog("P4", "pairing not started: %s", why);
    taskENTER_CRITICAL(&s_mux);
    if (s_pair.gen == gen) pair_end_locked(ROLL_PAIR_FAILED, ROLL_WHY_NOT_READY);
    taskEXIT_CRITICAL(&s_mux);
    return;
  }

  char serial[16];
  serial_of_this_camera(serial, sizeof serial);
  cJSON *body = cJSON_CreateObject();
  if (body != NULL) {
    cJSON_AddStringToObject(body, "serial", serial);
    cJSON_AddStringToObject(body, "product", "KINO D4");
    cJSON_AddStringToObject(body, "hardwareRevision", "v1");
    cJSON_AddStringToObject(body, "name", serial);
  }

  char response[ROLL_HTTP_MAX_RESPONSE];
  roll_http_out_t http;
  post_json("/api/device/pairing", body, response, sizeof response, &http);

  char pairing_id[PAIR_ID_LEN] = {0}, poll_token[PAIR_POLL_TOKEN_LEN] = {0};
  char code[ROLL_PAIR_CODE_LEN] = {0}, url[ROLL_PAIR_URL_LEN] = {0};
  int life_s = 0, interval_s = 0;
  bool ok = false;
  if (http.status >= 200 && http.status < 300) {
    cJSON *reply = cJSON_Parse(response);
    if (reply != NULL) {
      roll_client_copy(pairing_id, sizeof pairing_id, reply, "pairingId");
      roll_client_copy(poll_token, sizeof poll_token, reply, "pollToken");
      roll_client_copy(code, sizeof code, reply, "code");
      roll_client_copy(url, sizeof url, reply, "verifyUrl");
      const cJSON *life = cJSON_GetObjectItem(reply, "expiresInS");
      const cJSON *every = cJSON_GetObjectItem(reply, "intervalS");
      life_s = cJSON_IsNumber(life) ? life->valueint : 0;
      interval_s = cJSON_IsNumber(every) ? every->valueint : 0;
      /* A value cut short by its buffer is a value the server did not send:
       * roll_client_copy truncates, so the lengths are checked here. */
      const char *full_id = roll_client_str(reply, "pairingId");
      const char *full_tok = roll_client_str(reply, "pollToken");
      const char *full_code = roll_client_str(reply, "code");
      const char *full_url = roll_client_str(reply, "verifyUrl");
      bool link_ok = full_url != NULL && strncmp(full_url, "https://", 8) == 0;
#if KINO_ALLOW_HTTP_API_BASE
      /* The bench server speaks http (roll_http.c, scheme_allowed). */
      if (full_url != NULL && strncmp(full_url, "http://", 7) == 0) link_ok = true;
#endif
      ok = full_id != NULL && full_tok != NULL && full_code != NULL && link_ok &&
           full_id[0] != '\0' && strlen(full_id) < sizeof pairing_id &&
           full_tok[0] != '\0' && strlen(full_tok) < sizeof poll_token &&
           full_code[0] != '\0' && strlen(full_code) < sizeof code &&
           strlen(full_url) < sizeof url;
      cJSON_Delete(reply);
    }
  }
  memset(response, 0, sizeof response);

  if (life_s < PAIR_LIFE_MIN_S) life_s = PAIR_LIFE_MIN_S;
  if (life_s > PAIR_LIFE_MAX_S) life_s = PAIR_LIFE_MAX_S;
  if (interval_s < PAIR_INTERVAL_MIN_S) interval_s = PAIR_INTERVAL_MIN_S;
  if (interval_s > PAIR_INTERVAL_MAX_S) interval_s = PAIR_INTERVAL_MAX_S;

  const int64_t now = esp_timer_get_time();
  taskENTER_CRITICAL(&s_mux);
  if (s_pair.gen == gen) {
    if (ok) {
      s_pair.state = ROLL_PAIR_WAITING;
      s_pair.why = ROLL_WHY_NONE;
      memcpy(s_pair.code, code, sizeof s_pair.code);
      memcpy(s_pair.verify_url, url, sizeof s_pair.verify_url);
      memcpy(s_pair.pairing_id, pairing_id, sizeof s_pair.pairing_id);
      memcpy(s_pair.poll_token, poll_token, sizeof s_pair.poll_token);
      s_pair.interval_s = interval_s;
      s_pair.expires_us = now + (int64_t)life_s * 1000000;
      s_pair.next_claim_us = now + (int64_t)interval_s * 1000000;
      s_pair.silent = 0;
    } else {
      pair_end_locked(ROLL_PAIR_FAILED,
                      http.status >= 200 && http.status < 300 ? ROLL_WHY_SERVER : why_of_status(http.status));
    }
  }
  taskEXIT_CRITICAL(&s_mux);
  memset(poll_token, 0, sizeof poll_token);

  /* The code is on the glass for anyone in the room; the log may have it. The
   * poll token is the secret, and it is not here. */
  if (ok) klog("P4", "pairing: code %s, %d s", code, life_s);
  else klog("P4", "pairing: no code (%d %s)", http.status, http.code);
}

/* ------------------------------------------------------------------ */
/* Step 3: ask whether the code was approved                          */
/* ------------------------------------------------------------------ */

static void pair_claim_job(void) {
  char pairing_id[PAIR_ID_LEN], poll_token[PAIR_POLL_TOKEN_LEN];
  taskENTER_CRITICAL(&s_mux);
  const uint32_t gen = s_pair.gen;
  const bool wanted = s_pair.state == ROLL_PAIR_WAITING && s_pair.claim_on_air;
  memcpy(pairing_id, s_pair.pairing_id, sizeof pairing_id);
  memcpy(poll_token, s_pair.poll_token, sizeof poll_token);
  taskEXIT_CRITICAL(&s_mux);
  if (!wanted) {
    memset(poll_token, 0, sizeof poll_token);
    return;
  }

  cJSON *body = cJSON_CreateObject();
  if (body != NULL) {
    cJSON_AddStringToObject(body, "pairingId", pairing_id);
    cJSON_AddStringToObject(body, "pollToken", poll_token);
  }
  memset(poll_token, 0, sizeof poll_token);

  char response[ROLL_HTTP_MAX_RESPONSE];
  roll_http_out_t http;
  post_json("/api/device/pairing/claim", body, response, sizeof response, &http);

  /* 200 carries the credential. It is stored whatever became of the pairing
   * meanwhile: the server has minted it, and under first-write-wins a token
   * dropped here is a camera that cannot pair again without the operator. */
  bool stored = false, had_credential = false;
  if (http.status == 200) {
    cJSON *reply = cJSON_Parse(response);
    if (reply != NULL) {
      const char *device_id = roll_client_str(reply, "deviceId");
      const char *token = roll_client_str(reply, "deviceToken");
      if (device_id != NULL && token != NULL && device_id[0] != '\0' && token[0] != '\0') {
        had_credential = true;
        stored = roll_state_set_credential(device_id, token) == ESP_OK &&
                 roll_http_credential_bind_to(http.origin);
      }
      cJSON_Delete(reply);
    }
  }
  memset(response, 0, sizeof response);

  taskENTER_CRITICAL(&s_mux);
  const bool current = s_pair.gen == gen;
  if (current) {
    s_pair.claim_on_air = false;
    if (http.status == 200) {
      /* A 200 with no credential in it is a server speaking another contract. */
      pair_end_locked(stored ? ROLL_PAIR_DONE : ROLL_PAIR_FAILED,
                      stored ? ROLL_WHY_NONE : had_credential ? ROLL_WHY_STORE : ROLL_WHY_SERVER);
    } else if (http.status == 202 || http.status == 429) {
      s_pair.silent = 0; /* pending, or asked too often: wait the interval */
    } else if (http.status == 0 || http.status >= 500) {
      /* A lost reply or a server restarting. The next claim asks again, and
       * a claim the server already answered mints again (the contract). */
      if (++s_pair.silent >= PAIR_SILENT_MAX) pair_end_locked(ROLL_PAIR_FAILED, ROLL_WHY_UNREACHABLE);
    } else {
      pair_end_locked(ROLL_PAIR_FAILED, why_of_status(http.status));
    }
  }
  taskEXIT_CRITICAL(&s_mux);

  if (http.status == 200) {
    klog("P4", stored ? "pairing: the camera has its credential"
                      : "pairing: the credential did not store");
  } else if (http.status != 202) {
    klog("P4", "pairing: claim answered %d %s", http.status, http.code);
  }
}

/* ------------------------------------------------------------------ */
/* What the UI calls                                                  */
/* ------------------------------------------------------------------ */

roll_offer_t roll_offer(void) {
  char base[PURE_API_BASE_MAX + 1];
  if (!roll_http_api_base(base, sizeof base)) return ROLL_OFFER_STUDIO;
  char why[64];
  if (!roll_api_ready(why, sizeof why)) return ROLL_OFFER_WIFI;
  return roll_state_has_credential() ? ROLL_OFFER_START : ROLL_OFFER_PAIR;
}

void roll_pair_view(roll_pair_view_t *out) {
  const int64_t now = esp_timer_get_time();
  taskENTER_CRITICAL(&s_mux);
  out->state = s_pair.state;
  out->why = s_pair.why;
  memcpy(out->code, s_pair.code, sizeof out->code);
  memcpy(out->verify_url, s_pair.verify_url, sizeof out->verify_url);
  const int64_t left_us = s_pair.state == ROLL_PAIR_WAITING ? s_pair.expires_us - now : 0;
  taskEXIT_CRITICAL(&s_mux);
  out->left_s = left_us > 0 ? (int)((left_us + 999999) / 1000000) : 0;
}

void roll_pair_begin(void) {
  taskENTER_CRITICAL(&s_mux);
  const bool open = s_pair.state == ROLL_PAIR_ASKING || s_pair.state == ROLL_PAIR_WAITING;
  if (!open) {
    s_pair.gen++;
    pair_end_locked(ROLL_PAIR_ASKING, ROLL_WHY_NONE);
  }
  taskEXIT_CRITICAL(&s_mux);
  if (open) return;

  if (!kdp_net_job_run(pair_start_job)) {
    taskENTER_CRITICAL(&s_mux);
    pair_end_locked(ROLL_PAIR_FAILED, ROLL_WHY_BUSY);
    taskEXIT_CRITICAL(&s_mux);
  }
}

void roll_pair_tick(void) {
  const int64_t now = esp_timer_get_time();
  bool post = false;
  taskENTER_CRITICAL(&s_mux);
  if (s_pair.state == ROLL_PAIR_WAITING && !s_pair.claim_on_air) {
    if (now >= s_pair.expires_us) {
      pair_end_locked(ROLL_PAIR_FAILED, ROLL_WHY_EXPIRED);
    } else if (now >= s_pair.next_claim_us) {
      s_pair.claim_on_air = true;
      s_pair.next_claim_us = now + (int64_t)s_pair.interval_s * 1000000;
      post = true;
    }
  }
  taskEXIT_CRITICAL(&s_mux);
  if (!post) return;

  if (!kdp_net_job_run(pair_claim_job)) {
    /* No room on the worker this time: Studio is using it. Ask again at the
     * next interval. */
    taskENTER_CRITICAL(&s_mux);
    s_pair.claim_on_air = false;
    taskEXIT_CRITICAL(&s_mux);
  }
}

void roll_pair_cancel(void) {
  taskENTER_CRITICAL(&s_mux);
  s_pair.gen++;
  pair_end_locked(ROLL_PAIR_IDLE, ROLL_WHY_NONE);
  taskEXIT_CRITICAL(&s_mux);
}

/* ------------------------------------------------------------------ */
/* START A ROLL                                                       */
/* ------------------------------------------------------------------ */

static void make_end(roll_make_state_t state, roll_why_t why) {
  taskENTER_CRITICAL(&s_mux);
  s_make.state = state;
  s_make.why = why;
  taskEXIT_CRITICAL(&s_mux);
}

static void make_job(void) {
  char why[64];
  if (!roll_api_ready(why, sizeof why)) {
    klog("P4", "roll not started: %s", why);
    make_end(ROLL_MAKE_FAILED, ROLL_WHY_NOT_READY);
    return;
  }
  if (roll_state_active()) { /* Studio made one meanwhile */
    make_end(ROLL_MAKE_IDLE, ROLL_WHY_NONE);
    return;
  }
  /* Never the self-registration roll_api_create() falls back to: without a
   * credential that call is a 401 by design (#146). The glass offers this
   * only on a paired camera; this is the same rule, held where the call is. */
  if (!roll_state_has_credential()) {
    make_end(ROLL_MAKE_FAILED, ROLL_WHY_REFUSED);
    return;
  }

  /* The server names a roll that arrives without a title. */
  roll_api_assoc_t assoc;
  if (!roll_api_create(NULL, &assoc)) {
    klog("P4", "roll not started: %d %s", assoc.status, assoc.detail);
    make_end(ROLL_MAKE_FAILED, why_of_status(assoc.status));
    return;
  }
  /* roll_state_assign() checks the reply the way it checks one Studio hands
   * over: a malformed guestUrl does not reach the QR (kdp_net.c, adopt_assoc). */
  const esp_err_t err = roll_state_assign(assoc.roll_id, assoc.slug, assoc.guest_url, assoc.name,
                                          ROLL_ROLE_HOST, clock_now_ms());
  if (err != ESP_OK) {
    klog("P4", "roll not started: the server's roll would not store (%d)", (int)err);
    make_end(ROLL_MAKE_FAILED, err == ESP_ERR_INVALID_ARG ? ROLL_WHY_SERVER : ROLL_WHY_STORE);
    return;
  }
  klog("P4", "roll created on the camera: %s", assoc.slug);
  make_end(ROLL_MAKE_IDLE, ROLL_WHY_NONE);
}

void roll_make_view(roll_make_view_t *out) {
  taskENTER_CRITICAL(&s_mux);
  out->state = s_make.state;
  out->why = s_make.why;
  taskEXIT_CRITICAL(&s_mux);
}

void roll_make_begin(void) {
  taskENTER_CRITICAL(&s_mux);
  const bool working = s_make.state == ROLL_MAKE_WORKING;
  if (!working) {
    s_make.state = ROLL_MAKE_WORKING;
    s_make.why = ROLL_WHY_NONE;
  }
  taskEXIT_CRITICAL(&s_mux);
  if (working) return;
  if (!kdp_net_job_run(make_job)) make_end(ROLL_MAKE_FAILED, ROLL_WHY_BUSY);
}

void roll_make_ack(void) {
  taskENTER_CRITICAL(&s_mux);
  if (s_make.state == ROLL_MAKE_FAILED) {
    s_make.state = ROLL_MAKE_IDLE;
    s_make.why = ROLL_WHY_NONE;
  }
  taskEXIT_CRITICAL(&s_mux);
}

#endif /* KINO_RADIO */
