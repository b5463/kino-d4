/*
 * The wire under the Roll upload procedure: one HTTPS request, and streaming
 * a capture off the card into a part PUT. See roll_http.h for the rules that
 * are not negotiable.
 *
 * The C6 transport is not routed on this carrier
 * (firmware/C6_HARDWARE_MAP.md), so no part PUT from this file has moved over
 * a radio on a KINO body. The client, the certificate bundle and the clock
 * rule ARE exercised: firmware/C6_BRINGUP.md records a certificate-verified
 * GET /api/healthz through roll_http_perform() on a named unit. Treat the
 * request path as bench-tested and the upload path as untested.
 */
#include "roll_http.h"

#ifdef KINO_RADIO

#include <stdio.h>
#include <string.h>

#include "clock.h"
#include "config_store.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "hardware_validation.h"
#include "hwv_rules.h"
#include "klog.h"
#include "mbedtls/sha256.h"
#include "net_hosted.h"
#include "net_link.h"
#include "pure.h"
#include "roll_state.h"
#include "storage.h"

static const char *TAG = "rollhttp";

/*
 * Where the API is.
 *
 * A build-time value with no default, because there is no public KINO API
 * hostname recorded anywhere in this repository and inventing one would put a
 * plausible wrong address in a shipped binary. The bench passes
 * `-DKINO_ROLL_API_BASE=https://...`; without it every call refuses with a
 * reason that says exactly that, which is a better failure than a DNS timeout
 * against a hostname nobody chose.
 */
#ifndef KINO_ROLL_API_BASE
#define KINO_ROLL_API_BASE ""
#endif

/*
 * Whether an `http://` base may be used at all.
 *
 * 0 BY DEFAULT. This read "1 by default, a production build sets it to 0",
 * and the symbol was plumbed nowhere: it appeared only in this file and
 * roll_http.h, so the `#ifndef` default was the only value any build could
 * ever have. Every buildable image accepted an `http://` base out of NVS and
 * put the device bearer token on the air in cleartext. A switch nothing can
 * set is not a switch.
 *
 * Secure by default is the only safe direction here, because `network.apiBase`
 * lives in NVS rather than in the image: a bench value survives a reflash, so
 * a permissive default ships silently on any unit that was ever benched.
 *
 * A BENCH BUILD OPTS IN, explicitly, on the command line:
 *
 *   idf.py -DKINO_ALLOW_HTTP_API_BASE=1 \
 *          -DKINO_ROLL_API_BASE=http://192.168.1.20:3000 \
 *          -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.radio" build
 *
 * See firmware/p4/main/CMakeLists.txt, which forwards it the same way it
 * forwards KINO_ROLL_API_BASE. With it unset an http base is refused and the
 * reason says so, rather than being quietly upgraded to https against a
 * server that has none.
 */
#ifndef KINO_ALLOW_HTTP_API_BASE
#define KINO_ALLOW_HTTP_API_BASE 0
#endif

/** Bytes moved per card read and per socket write. 16 KiB is a compromise:
 * large enough that a 300 KB frame is twenty round trips rather than three
 * hundred, small enough that a capture waiting for the card waits one read.
 *
 * "waits one read" is now true. put_file held the storage lock across the
 * whole part, socket writes included, so a capture pressing the shutter
 * waited for esp_http_client_write - bounded by HTTP_TIMEOUT_MS, 15 s, not by
 * a card read. The lock is taken per read and released before each write. */
#define CHUNK_BYTES 16384

/** One CHUNK_BYTES buffer, in PSRAM (#244, audit FW-42).
 *
 * malloc(16384) is at CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL, so both buffers in
 * this file used to land in internal SRAM: 32 KB of the pool the C6 recovery
 * reserve and every DMA buffer come from, held for a whole hash or part PUT.
 * Neither needs internal memory. Each is used by one task, read by the CPU and
 * by esp_http_client (which copies), and filled by fread. The P4's SDMMC DMA
 * reaches PSRAM when the buffer is cache-line aligned, so the 64-byte
 * alignment keeps whole-sector reads on the direct path. Internal only when
 * PSRAM is exhausted, which is the old behaviour. Free with free(). */
static uint8_t *chunk_alloc(void) {
  uint8_t *buf = heap_caps_aligned_alloc(64, CHUNK_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return buf != NULL ? buf : malloc(CHUNK_BYTES);
}

/** Network timeout for one request. The queue's own backoff is what handles a
 * server that is slow or gone, so this only has to be long enough for a TLS
 * handshake on a party's Wi-Fi and short enough that a wedged connection does
 * not hold the worker for a minute. */
#define HTTP_TIMEOUT_MS 15000

/** How long the worker waits for the card before giving up on a step. Same
 * value and the same reason as upload_queue.c's: ride out the holders that
 * finish, never queue behind a four-camera capture. */
#define CARD_WAIT_MS 200

/* ------------------------------------------------------------------ */
/* Preconditions                                                      */
/* ------------------------------------------------------------------ */

/**
 * Whether `base`'s scheme is allowed in this build. Warns once either way, so
 * a log from a unit says which policy it was running under.
 */
static bool scheme_allowed(const char *base) {
  if (strncmp(base, "http://", 7) != 0) return true;
#if KINO_ALLOW_HTTP_API_BASE
  static bool warned;
  if (!warned) {
    warned = true;
    ESP_LOGW(TAG,
             "API base is http://; the device token travels in cleartext. "
             "This image was built with KINO_ALLOW_HTTP_API_BASE=1, which is "
             "a bench opt-in and not the default");
  }
  return true;
#else
  static bool refused;
  if (!refused) {
    refused = true;
    ESP_LOGE(TAG,
             "http:// API base refused: this build allows https:// only. "
             "A bench that needs http rebuilds with "
             "-DKINO_ALLOW_HTTP_API_BASE=1");
  }
  return false;
#endif
}

bool roll_http_api_base(char *out, size_t cap) {
  if (out == NULL || cap == 0) return false;
  out[0] = '\0';

  /*
   * Copied WITH THE LENGTH CHECKED, not just copied.
   *
   * This used to read through config_str(), which hands back a slot in a
   * shared 48-byte ring: a stored value longer than 47 characters came back
   * ALREADY CUT SHORT, and a cut-short URL still validates.
   * "https://kino.example.internal:3000" arrived as
   * "https://kino.example.internal:30" — a legal base pointing at a port
   * nobody configured, and the camera would have spent the party connecting to
   * it. config_str_copy() reports the STORED length instead, so a value that
   * does not fit is refused rather than half-believed. Refused, not truncated
   * further: there is no shorter URL that is the right one.
   */
  const size_t stored_len = config_str_copy("network.apiBase", out, cap);
  if (stored_len >= cap) {
    static bool warned;
    if (!warned) {
      warned = true;
      ESP_LOGW(TAG, "network.apiBase is %u characters and does not fit in %u; using the "
                    "compiled default",
               (unsigned)stored_len, (unsigned)cap);
    }
    out[0] = '\0';
  } else if (out[0] != '\0' && pure_api_base_ok(out) && scheme_allowed(out)) {
    return true;
  }

  /* A stored value that does not validate is ignored, not repaired: a
   * half-right URL silently fixed up is a request to the wrong server. */
  pure_strcopy(out, cap, KINO_ROLL_API_BASE);
  return out[0] != '\0' && pure_api_base_ok(out) && scheme_allowed(out);
}

bool roll_http_ready(char *why, size_t cap) {
  char base[PURE_API_BASE_MAX + 1];
  if (!roll_http_api_base(base, sizeof base)) {
    snprintf(why, cap, "no Roll API base URL in this build or its config");
    return false;
  }

  net_status_t st;
  net_link_status(&st, esp_timer_get_time() / 1000);
  if (!net_link_can_upload(&st)) {
    snprintf(why, cap, "no address: %s", net_state_name(st.state));
    return false;
  }

  /*
   * Third and separate, because "the network is up but the camera does not
   * know what year it is" is a different problem from both of the above and
   * the fix is different too.
   *
   * Asked of the clock, not of the cached network reason. The reason is a
   * DISPLAY field: net_time.c sets it when it holds TLS and clears it when the
   * hold comes off, and it is the wrong thing to make a decision from — a
   * clock set by a host over KDP outranks the network, so SNTP never runs, so
   * for a whole boot nothing was ever going to clear a reason that had already
   * stopped being true. clock_trustworthy_for_tls() is the same question with
   * no cache in front of it.
   */
  if (!clock_trustworthy_for_tls()) {
    snprintf(why, cap, "no trustworthy clock yet; TLS not attempted");
    return false;
  }
  return true;
}

/* ------------------------------------------------------------------ */
/* The bearer header                                                  */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* The token's origin                                                 */
/* ------------------------------------------------------------------ */

/* network.apiBase changed origin before roll_state was up (KDP answers a
 * second before it). A token with no recorded origin cannot then be given to
 * the base in effect: nobody knows it was issued there. */
static bool s_base_moved_early;

static void credential_drop(const char *issued_for, const char *now) {
  (void)roll_state_clear_credential();
  ESP_LOGW(TAG, "device credential erased: issued for %s, API base is now %s", issued_for, now);
  klog("P4", "device credential erased: issued for %s, base is now %s. Register again",
       issued_for, now);
}

bool roll_http_credential_allowed(const char *base) {
  char is[PURE_API_ORIGIN_MAX], rec[PURE_API_ORIGIN_MAX];
  if (!pure_api_origin(base, is, sizeof is)) return false;
  if (!roll_state_has_credential()) return false;
  if (!roll_state_credential_origin(rec, sizeof rec)) {
    if (s_base_moved_early) {
      credential_drop("an earlier API base", is);
      return false;
    }
    /* Stored before 0.4.77: it belongs to the base in effect. Not sent until
     * that is on record. */
    if (roll_state_set_credential_origin(is) != ESP_OK) return false;
    klog("P4", "device credential bound to %s", is);
    return true;
  }
  if (strcmp(rec, is) == 0) return true;
  credential_drop(rec, is);
  return false;
}

void roll_http_credential_bind(void) {
  char base[PURE_API_BASE_MAX + 1], is[PURE_API_ORIGIN_MAX];
  if (!roll_state_has_credential()) return;
  if (!roll_http_api_base(base, sizeof base) || !pure_api_origin(base, is, sizeof is)) return;
  if (roll_state_set_credential_origin(is) == ESP_OK) {
    klog("P4", "device credential bound to %s", is);
  }
}

bool roll_http_credential_bind_to(const char *origin) {
  char base[PURE_API_BASE_MAX + 1], is[PURE_API_ORIGIN_MAX];
  const bool has = roll_http_api_base(base, sizeof base) && pure_api_origin(base, is, sizeof is);
  /* The issuing origin goes on record first, so a base that moves from here
   * on is judged against it and never adopts the token. */
  if (origin != NULL && origin[0] != '\0' && roll_state_set_credential_origin(origin) == ESP_OK &&
      pure_api_origin_keeps(origin, has ? is : NULL)) {
    klog("P4", "device credential bound to %s", origin);
    return true;
  }
  (void)roll_state_clear_credential();
  klog("P4", "device credential not kept: issued by %s, base is now %s",
       origin != NULL && origin[0] != '\0' ? origin : "?", has ? is : "none");
  return false;
}

void roll_http_credential_boot(void) {
  char base[PURE_API_BASE_MAX + 1];
  if (roll_http_api_base(base, sizeof base)) (void)roll_http_credential_allowed(base);
}

void roll_http_base_mark(roll_http_base_mark_t *m) {
  if (m == NULL) return;
  if (!roll_http_api_base(m->base, sizeof m->base)) m->base[0] = '\0';
}

void roll_http_base_changed(const roll_http_base_mark_t *m, bool credential_new) {
  if (credential_new) {
    /* Studio registered with the server it also names in this patch. */
    roll_http_credential_bind();
    return;
  }
  char now[PURE_API_BASE_MAX + 1];
  char was[PURE_API_ORIGIN_MAX], is[PURE_API_ORIGIN_MAX], rec[PURE_API_ORIGIN_MAX];
  const bool had = m != NULL && pure_api_origin(m->base, was, sizeof was);
  const bool has = roll_http_api_base(now, sizeof now) && pure_api_origin(now, is, sizeof is);
  if (had == has && (!had || strcmp(was, is) == 0)) return; /* same origin */
  if (!roll_state_ready()) {
    if (had) s_base_moved_early = true;
    return;
  }
  if (!roll_state_has_credential()) return;
  if (roll_state_credential_origin(rec, sizeof rec)) {
    /* With no usable base now nothing is sent; the record waits for the next
     * base and is judged against it. */
    if (has && strcmp(rec, is) != 0) credential_drop(rec, is);
    return;
  }
  /* No origin on record: the token belongs to the base it lived under. */
  if (had && has) {
    credential_drop(was, is);
  } else {
    (void)roll_state_set_credential_origin(had ? was : is);
  }
}

/** The one frame that holds the device token. roll_state wipes its copy
 * before returning and this builds the header and nothing else. */
static esp_err_t attach_bearer(const char *device_id, const char *device_token, void *ctx) {
  (void)device_id;
  esp_http_client_handle_t client = ctx;
  char header[16 + ROLL_DEVICE_TOKEN_LEN];
  snprintf(header, sizeof header, "Bearer %s", device_token);
  const esp_err_t err = esp_http_client_set_header(client, "Authorization", header);
  memset(header, 0, sizeof header);
  return err;
}

/* ------------------------------------------------------------------ */
/* One request                                                        */
/* ------------------------------------------------------------------ */

static void fail_out(roll_http_out_t *out, const char *text) {
  out->status = 0;
  out->body_len = 0;
  rq_redact(out->detail, sizeof out->detail, text);
}

/** Build the client for `path`. NULL on any failure, with `out` filled. */
static esp_http_client_handle_t open_client(const char *method, const char *path,
                                           bool authenticate, roll_http_out_t *out) {
  char base[PURE_API_BASE_MAX + 1];
  if (!roll_http_api_base(base, sizeof base)) {
    fail_out(out, "no Roll API base");
    return NULL;
  }
  /* Where this request goes, for a caller that stores a token from the reply. */
  if (!pure_api_origin(base, out->origin, sizeof out->origin)) out->origin[0] = '\0';
  char url[256];
  const int n = snprintf(url, sizeof url, "%s%s", base, path);
  if (n < 0 || (size_t)n >= sizeof url) {
    fail_out(out, "the request URL does not fit");
    return NULL;
  }

  esp_http_client_config_t cfg = {
      .url = url,
      .timeout_ms = HTTP_TIMEOUT_MS,
      /* Verification, always. See roll_http.h. */
      .crt_bundle_attach = esp_crt_bundle_attach,
      .method = HTTP_METHOD_GET,
      .disable_auto_redirect = true,
  };
  if (strcmp(method, "POST") == 0) cfg.method = HTTP_METHOD_POST;
  if (strcmp(method, "PUT") == 0) cfg.method = HTTP_METHOD_PUT;

  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == NULL) {
    fail_out(out, "could not open an HTTP client");
    return NULL;
  }

  if (authenticate) {
    /* To the origin the token was issued for and nowhere else: `base` is the
     * string the URL above was built from. */
    const esp_err_t err = roll_http_credential_allowed(base)
                              ? roll_state_apply_credential_to(attach_bearer, client)
                              : ESP_ERR_NOT_FOUND;
    if (err != ESP_OK) {
      esp_http_client_cleanup(client);
      /* 401 rather than 0, so rq_classify_status() halts the queue instead of
       * retrying forever: no credential and a dead credential need the same
       * action from the user, and neither is transient. */
      out->status = 401;
      out->body_len = 0;
      rq_redact(out->detail, sizeof out->detail, "no device credential stored");
      return NULL;
    }
  }
  return client;
}

/*
 * One connection, kept between requests.
 *
 * Every request used to build a client, connect, shake hands and tear it all
 * down. Measured on KD4-D121BC through a tunnel (2026-12-29, the proxy's own
 * log): 1.7 to 2.3 s from one request's answer to the next one's arrival
 * that the server did not spend, fourteen times a capture, so about 26 s of
 * a 45 s upload was handshakes.
 *
 * The client is kept and its connection left open when the reply was read to
 * its end. The next request to the same base goes down the same connection.
 * Three rules keep this from costing anything it did not cost before:
 *
 *  - a connection idle past KEEP_IDLE_US is closed first, not tried: a proxy
 *    drops an idle connection without saying so, and the price of finding
 *    out is HTTP_TIMEOUT_MS;
 *  - a request that fails on a reused connection before any reply arrived is
 *    sent once more on a fresh one, and only that second failure is reported
 *    (keep_retry()), so a connection the far end closed is never a failed
 *    attempt for the queue;
 *  - one task at a time. A second task finding it taken (the heartbeat under
 *    an upload) gets a client of its own, as before.
 */
#define KEEP_IDLE_US (8 * 1000000LL)
static esp_http_client_handle_t s_keep;
static char s_keep_base[PURE_API_BASE_MAX + 1];
static bool s_keep_warm;       /* connected, and the last reply read to its end */
static int64_t s_keep_used_us; /* when that reply ended */
static bool s_keep_busy;
static portMUX_TYPE s_keep_mux = portMUX_INITIALIZER_UNLOCKED;

static bool keep_claim(void) {
  bool got = false;
  portENTER_CRITICAL(&s_keep_mux);
  if (!s_keep_busy) {
    s_keep_busy = true;
    got = true;
  }
  portEXIT_CRITICAL(&s_keep_mux);
  return got;
}

static void keep_release(void) {
  portENTER_CRITICAL(&s_keep_mux);
  s_keep_busy = false;
  portEXIT_CRITICAL(&s_keep_mux);
}

/**
 * The client for this request: the kept one when it is free, a new one
 * otherwise. `*reused` is true when the request will go down a connection
 * that is already open. NULL on any failure, with `out` filled.
 */
static esp_http_client_handle_t take_client(const char *method, const char *path, bool authenticate,
                                           roll_http_out_t *out, bool *reused) {
  *reused = false;
  if (!keep_claim()) return open_client(method, path, authenticate, out);

  char base[PURE_API_BASE_MAX + 1];
  if (s_keep != NULL && (!roll_http_api_base(base, sizeof base) || strcmp(base, s_keep_base) != 0)) {
    esp_http_client_cleanup(s_keep);
    s_keep = NULL;
    s_keep_warm = false;
  }
  if (s_keep == NULL) {
    s_keep = open_client(method, path, authenticate, out);
    if (s_keep == NULL) {
      keep_release();
      return NULL;
    }
    if (!roll_http_api_base(s_keep_base, sizeof s_keep_base)) s_keep_base[0] = '\0';
    s_keep_warm = false;
    return s_keep;
  }

  if (s_keep_warm && esp_timer_get_time() - s_keep_used_us > KEEP_IDLE_US) {
    esp_http_client_close(s_keep);
    s_keep_warm = false;
  }
  char url[256];
  const int n = snprintf(url, sizeof url, "%s%s", s_keep_base, path);
  esp_http_client_method_t m = HTTP_METHOD_GET;
  if (strcmp(method, "POST") == 0) m = HTTP_METHOD_POST;
  if (strcmp(method, "PUT") == 0) m = HTTP_METHOD_PUT;
  esp_err_t err = (n < 0 || (size_t)n >= sizeof url) ? ESP_ERR_INVALID_SIZE : esp_http_client_set_url(s_keep, url);
  if (err == ESP_OK) err = esp_http_client_set_method(s_keep, m);
  /* Nothing of the last request travels with this one. */
  (void)esp_http_client_delete_header(s_keep, "Content-Type");
  (void)esp_http_client_delete_header(s_keep, "Authorization");
  bool no_credential = false;
  if (err == ESP_OK && authenticate) {
    err = roll_http_credential_allowed(s_keep_base)
              ? roll_state_apply_credential_to(attach_bearer, s_keep)
              : ESP_ERR_NOT_FOUND;
    no_credential = err != ESP_OK;
  }
  if (err != ESP_OK) {
    /* The kept client is not trusted after a failed set-up: drop it. */
    esp_http_client_cleanup(s_keep);
    s_keep = NULL;
    s_keep_warm = false;
    keep_release();
    if (no_credential) {
      out->status = 401;
      out->body_len = 0;
      rq_redact(out->detail, sizeof out->detail, "no device credential stored");
    } else {
      fail_out(out, "could not set up the request");
    }
    return NULL;
  }
  if (!pure_api_origin(s_keep_base, out->origin, sizeof out->origin)) out->origin[0] = '\0';
  *reused = s_keep_warm;
  return s_keep;
}

/**
 * Hand the client back. `answered` is true when a whole reply arrived on it.
 * The connection stays open only then, and only when the reply was read to
 * its end: anything left unread would be taken for the start of the next
 * reply. A 204 has no body by definition; the client's own test calls it
 * unfinished because it carries no length.
 */
static void give_client(esp_http_client_handle_t client, bool answered) {
  if (client != s_keep) {
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return;
  }
  const bool whole = answered && (esp_http_client_get_status_code(client) == 204 ||
                                  esp_http_client_is_complete_data_received(client));
  if (whole) {
    s_keep_warm = true;
    s_keep_used_us = esp_timer_get_time();
  } else {
    esp_http_client_close(client);
    s_keep_warm = false;
  }
  keep_release();
}

/**
 * True when `host` (with an optional `:port`) is four dotted decimal numbers
 * rather than a name. Used to keep a bare-IP bench base from claiming the
 * resolver works.
 */
static bool dotted_quad(const char *host) {
  int groups = 0;
  const char *p = host;
  while (*p >= '0' && *p <= '9') {
    while (*p >= '0' && *p <= '9') p++;
    groups++;
    if (*p != '.') break;
    p++;
  }
  return groups == 4 && (*p == '\0' || *p == ':');
}

/** Read the body into `req->response`, then record what happened. */
static void finish(esp_http_client_handle_t client, const roll_http_req_t *req,
                   roll_http_out_t *out) {
  const int status = esp_http_client_get_status_code(client);
  int read = 0;
  if (req->response != NULL && req->response_cap > 1) {
    read = esp_http_client_read_response(client, req->response, (int)req->response_cap - 1);
    if (read < 0) read = 0;
    req->response[read] = '\0';
  }
  out->status = status;
  out->body_len = (size_t)read;
  net_hosted_count_bytes((uint64_t)read, 0);

  /*
   * Two rows earn themselves on any completed exchange, whatever the caller
   * wanted from it.
   *
   * DNS: the request reached a server, so the host NAME resolved — but only if
   * the base carried a name. A base of `http://192.168.1.5:3000`, which is
   * what a LAN bench is pointed at, uses no resolver at all, and marking
   * C6_DNS on one records DNS as working on the one bench run that never
   * exercised it. The resolved address is not kept anywhere by the time we get
   * here, so the rule is fed the fact that a connection was made.
   *
   * TLS: the base URL is compiled in, and esp_http_client was handed
   * esp_crt_bundle_attach with no way to switch verification off. So an
   * https base plus a real response is a certificate-verified exchange. It is
   * checked against the scheme rather than the status alone, because a 200
   * over plain http proves nothing about certificates.
   */
  char base[PURE_API_BASE_MAX + 1];
  const bool have_base = roll_http_api_base(base, sizeof base);
  const bool over_tls = have_base && strncmp(base, "https://", 8) == 0;
  const char *host = base;
  if (over_tls) {
    host += 8;
  } else if (have_base && strncmp(base, "http://", 7) == 0) {
    host += 7;
  }
  if (have_base && !dotted_quad(host) && hwv_rule_dns(true, 1u)) {
    hwv_mark_validated(HWV_C6_DNS, "API host name resolved");
  }
  if (hwv_rule_tls(over_tls, status)) {
    hwv_mark_validated(HWV_C6_TLS, "certificate-verified HTTPS response");
  }

  if (status >= 400) {
    /*
     * The API's own `{code, message}` is the most useful thing a user can be
     * shown, and it is also the most likely place a URL with a token in it
     * would be echoed back — so it goes through rq_redact() like everything
     * else. Truncated to the error field rather than kept whole.
     *
     * Then sanitised, and in that order. The body is bytes off a socket: a
     * server that answers a 502 with a gzip page, or a proxy that answers with
     * nothing useful at all, puts control bytes in here. They travel into the
     * job's last_error, upload_store.c writes that through cJSON, and cJSON
     * escapes each one as six characters — 95 of them is 570 bytes of a record
     * bounded at 768, so the record then exceeds the bound and
     * upload_store_decode() refuses it for the rest of its life. Sanitising
     * last, after redaction, also means a multi-byte sequence that redaction's
     * own truncation cut in half does not survive either.
     */
    char text[RQ_ERROR_LEN];
    snprintf(text, sizeof text, "%s %s -> %d %s", req->method, req->path, status,
             req->response != NULL ? req->response : "");
    char safe[RQ_ERROR_LEN];
    rq_redact(safe, sizeof safe, text);
    rq_sanitise_detail(out->detail, sizeof out->detail, safe);

    /* The `code` is read from the WHOLE body, not from `detail`: detail is
     * truncated to 96 bytes and has already been through redaction and
     * sanitising, any of which can cut a code in half. Two 409s need opposite
     * cures and this is what tells them apart (rq_classify_response). */
    (void)rq_error_code(req->response, out->code, sizeof out->code);
  }
}

static bool perform_once(const roll_http_req_t *req, roll_http_out_t *out);

void roll_http_perform(const roll_http_req_t *req, roll_http_out_t *out) {
  memset(out, 0, sizeof *out);

  char why[RQ_ERROR_LEN];
  if (!roll_http_ready(why, sizeof why)) {
    fail_out(out, why);
    return;
  }

  /* Twice at most: the second pass is the fresh connection a request gets
   * when the kept one turned out to be closed (see take_client()). */
  for (int pass = 0; pass < 2; pass++) {
    if (pass > 0) memset(out, 0, sizeof *out);
    if (!perform_once(req, out)) break;
  }
}

/** One pass. True when it failed on a reused connection and wants another. */
static bool perform_once(const roll_http_req_t *req, roll_http_out_t *out) {
  bool reused = false;
  esp_http_client_handle_t client =
      take_client(req->method, req->path, req->authenticate, out, &reused);
  if (client == NULL) return false;

  const size_t body_len = req->json_body != NULL ? strlen(req->json_body) : 0;
  if (body_len > 0) esp_http_client_set_header(client, "Content-Type", "application/json");

  /*
   * open / write / fetch_headers, not esp_http_client_perform().
   *
   * perform() reads the whole response itself and, with no event handler
   * registered to receive it, discards the body; a read_response() after it
   * returns nothing. Measured on KD4-D121BC against the local API: every reply
   * arrived with body_len 0, so a 200 carrying {deviceId, deviceToken} was
   * parsed as an empty document and reported as "the register reply had no
   * credential". The upload path (roll_http_put_file) already used this
   * sequence, which is why it was the only one that could have worked.
   */
  char text[RQ_ERROR_LEN];
  esp_err_t err = esp_http_client_open(client, (int)body_len);
  if (err != ESP_OK) {
    /* With the TLS layer's own reason. "open ESP_ERR_HTTP_CONNECT" is the
     * same line for a name that does not resolve, a refused certificate and
     * a handshake out of memory, and those need three different fixes. */
    int tls_code = 0, tls_flags = 0;
    (void)esp_http_client_get_and_clear_last_tls_error(client, &tls_code, &tls_flags);
    snprintf(text, sizeof text, "%s %s: open %s, tls -0x%04x, verify 0x%x, errno %d", req->method, req->path,
             esp_err_to_name(err), (unsigned)(tls_code < 0 ? -tls_code : tls_code), (unsigned)tls_flags,
             esp_http_client_get_errno(client));
    fail_out(out, text);
    give_client(client, false);
    return reused;
  }
  if (body_len > 0) {
    const int wrote = esp_http_client_write(client, req->json_body, (int)body_len);
    if (wrote != (int)body_len) {
      snprintf(text, sizeof text, "%s %s: short write %d/%u", req->method, req->path, wrote,
               (unsigned)body_len);
      fail_out(out, text);
      give_client(client, false);
      return reused;
    }
  }
  if (esp_http_client_fetch_headers(client) < 0) {
    snprintf(text, sizeof text, "%s %s: no response headers", req->method, req->path);
    fail_out(out, text);
    give_client(client, false);
    return reused;
  }
  net_hosted_count_bytes(0, (uint64_t)body_len);
  finish(client, req, out);
  give_client(client, true);
  return false;
}

/* ------------------------------------------------------------------ */
/* The card                                                           */
/* ------------------------------------------------------------------ */

size_t roll_http_file_size(const char *file_path) { return roll_http_file_size_ex(file_path, NULL); }

size_t roll_http_file_size_ex(const char *file_path, bool *card_busy) {
  if (card_busy != NULL) *card_busy = false;
  if (!storage_acquire(STORAGE_USER_UPLOAD, CARD_WAIT_MS)) {
    if (card_busy != NULL) *card_busy = true;
    return 0;
  }
  size_t bytes = 0;
  FILE *f = fopen(file_path, "rb");
  if (f != NULL) {
    if (fseek(f, 0, SEEK_END) == 0) {
      const long end = ftell(f);
      if (end > 0) bytes = (size_t)end;
    }
    fclose(f);
  }
  storage_release(STORAGE_USER_UPLOAD);
  return bytes;
}

bool roll_http_sha256_file(const char *file_path, size_t offset, size_t len, char *hex,
                           size_t cap) {
  return roll_http_sha256_file_ex(file_path, offset, len, hex, cap, NULL);
}

bool roll_http_sha256_file_ex(const char *file_path, size_t offset, size_t len, char *hex,
                              size_t cap, bool *card_busy) {
  if (card_busy != NULL) *card_busy = false;
  if (cap < 65) return false;
  if (!storage_acquire(STORAGE_USER_UPLOAD, CARD_WAIT_MS)) {
    if (card_busy != NULL) *card_busy = true;
    return false;
  }

  bool ok = false;
  uint8_t *buf = chunk_alloc();
  FILE *f = buf != NULL ? fopen(file_path, "rb") : NULL;
  mbedtls_sha256_context ctx;
  mbedtls_sha256_init(&ctx);

  if (f != NULL && fseek(f, (long)offset, SEEK_SET) == 0 &&
      mbedtls_sha256_starts(&ctx, 0) == 0) {
    size_t left = len;
    ok = true;
    while (left > 0) {
      /* Yielding mid-hash costs the whole hash, which is why the check is
       * here rather than only in the PUT: a capture must not wait for a
       * megabyte to be hashed, and re-hashing later is cheap. */
      if (storage_yield_requested(STORAGE_USER_UPLOAD)) {
        ok = false;
        if (card_busy != NULL) *card_busy = true;
        break;
      }
      const size_t want = left < CHUNK_BYTES ? left : CHUNK_BYTES;
      const size_t got = fread(buf, 1, want, f);
      if (got == 0 || mbedtls_sha256_update(&ctx, buf, got) != 0) {
        ok = false;
        break;
      }
      left -= got;
    }
  }

  uint8_t digest[32];
  if (ok && mbedtls_sha256_finish(&ctx, digest) == 0) {
    for (int i = 0; i < 32; i++) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    hex[64] = '\0';
  } else {
    ok = false;
  }

  mbedtls_sha256_free(&ctx);
  if (f != NULL) fclose(f);
  free(buf);
  storage_release(STORAGE_USER_UPLOAD);
  return ok;
}

static bool put_file_once(const char *path, const char *file_path, size_t offset, size_t len,
                          roll_http_out_t *out);

void roll_http_put_file(const char *path, const char *file_path, size_t offset, size_t len,
                        roll_http_out_t *out) {
  memset(out, 0, sizeof *out);

  char why[RQ_ERROR_LEN];
  if (!roll_http_ready(why, sizeof why)) {
    fail_out(out, why);
    return;
  }
  /* Twice at most, as roll_http_perform(): a part that died on a reused
   * connection is read from the card again and sent on a fresh one. */
  for (int pass = 0; pass < 2; pass++) {
    if (pass > 0) memset(out, 0, sizeof *out);
    if (!put_file_once(path, file_path, offset, len, out)) break;
  }
}

/** One pass. True when it failed on a reused connection and wants another. */
static bool put_file_once(const char *path, const char *file_path, size_t offset, size_t len,
                          roll_http_out_t *out) {
  uint8_t *buf = chunk_alloc();
  if (buf == NULL) {
    fail_out(out, "no memory for an upload buffer");
    return false;
  }

  /*
   * A part PUT used to discard its reply body, because a 204 has nothing in
   * it worth keeping. It does now: 409 UPLOAD_NOT_OPEN arrives HERE, on the
   * part PUT, and without the body there is no `code` to tell it from 409
   * UPLOAD_IN_PROGRESS — so the session-is-gone case burned twelve attempts
   * on a step that could never land. finish() reads into this and nothing
   * else; it is wiped before returning, like every other buffer a reply
   * touches, because any of them can echo a URL back.
   */
  char response[ROLL_HTTP_MAX_RESPONSE];
  const roll_http_req_t req = {.method = "PUT",
                               .path = path,
                               .authenticate = true,
                               .response = response,
                               .response_cap = sizeof response};
  bool reused = false;
  esp_http_client_handle_t client = take_client("PUT", path, true, out, &reused);
  if (client == NULL) {
    free(buf);
    return false;
  }
  esp_http_client_set_header(client, "Content-Type", "application/octet-stream");

  if (esp_http_client_open(client, (int)len) != ESP_OK) {
    fail_out(out, "could not open the part upload");
    give_client(client, false);
    free(buf);
    return reused;
  }

  /*
   * The card is held for the READ and given back for the WRITE.
   *
   * It used to be taken once, before the loop, and released after it - so the
   * hold spanned every esp_http_client_write() in the part, and one of those
   * can block for HTTP_TIMEOUT_MS, 15 s. roll_http.h claimed the bound was
   * "one card read"; the real bound was the network's. A shutter press
   * arriving mid-part waited on a socket.
   *
   * The handle is closed with each release rather than kept open across it.
   * The lock is not only bus arbitration: the FAT mount has max_files = 4
   * (storage.h), so a descriptor held while the lock is free is a descriptor a
   * capture may not be able to get. The extra cost is one f_open per 16 KiB -
   * a directory lookup, a few milliseconds - which an upload can afford and a
   * capture cannot.
   */
  size_t left = len;
  size_t sent = 0;
  const char *stopped = NULL;
  bool dropped = false; /* the connection, not the card: worth a fresh one */
  while (left > 0) {
    const size_t want = left < CHUNK_BYTES ? left : CHUNK_BYTES;
    size_t got = 0;

    if (!storage_acquire(STORAGE_USER_UPLOAD, CARD_WAIT_MS)) {
      /* Someone with priority has it. Same meaning as the yield below, so the
       * same detail: transient, ours, and it must not spend an attempt. */
      stopped = ROLL_HTTP_CARD_YIELD_DETAIL;
      break;
    }
    /* Photography wins, immediately. Abandoning a part costs nothing: the
     * contract's part PUT is idempotent and the asset init replays. */
    if (storage_yield_requested(STORAGE_USER_UPLOAD)) {
      storage_release(STORAGE_USER_UPLOAD);
      stopped = ROLL_HTTP_CARD_YIELD_DETAIL;
      break;
    }
    FILE *f = fopen(file_path, "rb");
    if (f == NULL || fseek(f, (long)(offset + sent), SEEK_SET) != 0) {
      if (f != NULL) fclose(f);
      storage_release(STORAGE_USER_UPLOAD);
      stopped = "the capture file would not open";
      break;
    }
    got = fread(buf, 1, want, f);
    fclose(f);
    storage_release(STORAGE_USER_UPLOAD);

    if (got == 0) {
      stopped = "the capture file is shorter than its record";
      break;
    }
    const int wrote = esp_http_client_write(client, (const char *)buf, (int)got);
    if (wrote < 0 || (size_t)wrote != got) {
      stopped = "the connection dropped mid-part";
      dropped = true;
      break;
    }
    sent += got;
    left -= got;
  }
  net_hosted_count_bytes(0, (uint64_t)sent);

  if (stopped != NULL) {
    fail_out(out, stopped);
    give_client(client, false);
    free(buf);
    return reused && dropped;
  }

  bool again = false;
  if (esp_http_client_fetch_headers(client) < 0) {
    fail_out(out, "no response to the part upload");
    give_client(client, false);
    again = reused;
  } else {
    finish(client, &req, out);
    give_client(client, true);
  }
  free(buf);
  memset(response, 0, sizeof response);
  ESP_LOGI(TAG, "part %s: %u bytes -> %d%s", path, (unsigned)sent, out->status, reused ? " (kept connection)" : "");
  return again;
}

#endif /* KINO_RADIO */
