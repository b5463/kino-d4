/*
 * The state a body reported, for `preview --state` (#246).
 *
 * scripts/kino-ui-walk.mjs --state writes one JSON file: every KDP reply the
 * screens draw from, keyed by command name (GET_CONFIG, GET_CAMERA_INFO,
 * NETWORK_STATUS ...), a `ui` block for what no reply carries, and
 * `screens.<name>` holding the replies read again just before that screen's
 * screenshot. The stubs in preview.c answer from it when st_on is set, so the
 * 13 walked screens are drawn from the body's state and not from the fixed
 * scenes. st_on is false for every fixed scene: nothing here runs for them.
 *
 * The file is flattened to dotted paths ("GET_CONFIG.config.body.hand",
 * "GET_CAMERA_INFO.cameras.1.online"). A lookup tries the screen's own copy
 * first ("screens.shoot.GET_CAMERA_INFO...") and then the top level.
 */
#include <stdarg.h>

typedef struct {
  char *path;
  char type; /* s string, n number, t true, f false, z null, o object, a array */
  char *str;
  double num; /* a number's value; an array's or object's member count */
} st_val_t;

static bool st_on;
static st_val_t *st_v;
static int st_n, st_cap;
static char st_scr[24]; /* the screen being drawn, "" for none */
static const char *st_src; /* the text being read, for st_fail()'s offset */
static bool st_bad;

static void st_fail(const char *why, const char *at) {
  if (!st_bad) fprintf(stderr, "state file: %s at byte %ld\n", why, (long)(at - st_src));
  st_bad = true;
}

static void st_add(const char *path, char type, const char *str, double num) {
  if (st_n == st_cap) {
    st_cap = st_cap > 0 ? st_cap * 2 : 1024;
    st_v = realloc(st_v, (size_t)st_cap * sizeof *st_v);
    if (st_v == NULL) {
      fprintf(stderr, "state file: out of memory\n");
      exit(1);
    }
  }
  st_v[st_n].path = strdup(path);
  st_v[st_n].type = type;
  st_v[st_n].str = str != NULL ? strdup(str) : NULL;
  st_v[st_n].num = num;
  st_n++;
}

static const char *st_ws(const char *p) {
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
  return p;
}

/* A JSON string into `out`, UTF-8. Returns the byte after the closing quote. */
static const char *st_string(const char *p, char *out, size_t cap) {
  size_t n = 0;
  if (*p != '"') {
    st_fail("expected a string", p);
    return p;
  }
  p++;
  while (*p != '\0' && *p != '"') {
    unsigned c = (unsigned char)*p++;
    if (c == '\\') {
      const char e = *p != '\0' ? *p++ : '\0';
      if (e == 'n') c = '\n';
      else if (e == 't') c = '\t';
      else if (e == 'r') c = '\r';
      else if (e == 'b') c = '\b';
      else if (e == 'f') c = '\f';
      else if (e == 'u') {
        char hex[5] = {0};
        for (int i = 0; i < 4 && *p != '\0'; i++) hex[i] = *p++;
        c = (unsigned)strtoul(hex, NULL, 16);
        if (c >= 0x800) {
          if (n + 3 < cap) {
            out[n++] = (char)(0xE0 | (c >> 12));
            out[n++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[n++] = (char)(0x80 | (c & 0x3F));
          }
          continue;
        }
        if (c >= 0x80) {
          if (n + 2 < cap) {
            out[n++] = (char)(0xC0 | (c >> 6));
            out[n++] = (char)(0x80 | (c & 0x3F));
          }
          continue;
        }
      } else {
        c = (unsigned char)e; /* \" \\ \/ */
      }
    }
    if (n + 1 < cap) out[n++] = (char)c;
  }
  out[n] = '\0';
  if (*p != '"') st_fail("unterminated string", p);
  else p++;
  return p;
}

static const char *st_value(const char *p, char *path, size_t len) {
  enum { PATH_CAP = 512 };
  p = st_ws(p);
  if (st_bad) return p;
  if (*p == '{' || *p == '[') {
    const bool obj = *p == '{';
    const int self = st_n;
    st_add(path, obj ? 'o' : 'a', NULL, 0);
    int count = 0;
    p = st_ws(p + 1);
    while (!st_bad && *p != '\0' && *p != (obj ? '}' : ']')) {
      char key[128];
      if (obj) {
        p = st_ws(st_string(p, key, sizeof key));
        if (*p != ':') {
          st_fail("expected ':'", p);
          return p;
        }
        p++;
      } else {
        snprintf(key, sizeof key, "%d", count);
      }
      const int w = snprintf(path + len, PATH_CAP - len, "%s%s", len > 0 ? "." : "", key);
      if (w < 0 || (size_t)w >= PATH_CAP - len) {
        st_fail("a path is too long", p);
        return p;
      }
      p = st_ws(st_value(p, path, len + (size_t)w));
      path[len] = '\0';
      count++;
      if (*p == ',') p = st_ws(p + 1);
    }
    if (*p == '\0') st_fail("unterminated object or array", p);
    else p++;
    st_v[self].num = count;
    return p;
  }
  if (*p == '"') {
    char *buf = malloc(strlen(p) + 1);
    if (buf == NULL) exit(1);
    p = st_string(p, buf, strlen(p) + 1);
    st_add(path, 's', buf, 0);
    free(buf);
    return p;
  }
  if (strncmp(p, "true", 4) == 0) {
    st_add(path, 't', NULL, 1);
    return p + 4;
  }
  if (strncmp(p, "false", 5) == 0) {
    st_add(path, 'f', NULL, 0);
    return p + 5;
  }
  if (strncmp(p, "null", 4) == 0) {
    st_add(path, 'z', NULL, 0);
    return p + 4;
  }
  char *end = NULL;
  const double d = strtod(p, &end);
  if (end == p) {
    st_fail("unexpected character", p);
    return p;
  }
  st_add(path, 'n', NULL, d);
  return end;
}

/* Read and flatten `file`. False when it cannot be read or is not JSON. */
static bool st_load(const char *file) {
  FILE *f = fopen(file, "rb");
  if (f == NULL) {
    fprintf(stderr, "cannot read %s\n", file);
    return false;
  }
  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *text = malloc((size_t)size + 1);
  if (text == NULL || fread(text, 1, (size_t)size, f) != (size_t)size) {
    fprintf(stderr, "cannot read %s\n", file);
    fclose(f);
    return false;
  }
  fclose(f);
  text[size] = '\0';
  const char *p = text;
  if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
  char path[512] = "";
  st_src = text;
  st_value(p, path, 0);
  st_src = NULL;
  free(text);
  if (st_bad || st_n == 0 || st_v[0].type != 'o') {
    fprintf(stderr, "%s is not a JSON object\n", file);
    return false;
  }
  return true;
}

static const st_val_t *st_exact(const char *path) {
  for (int i = 0; i < st_n; i++) {
    if (strcmp(st_v[i].path, path) == 0) return &st_v[i];
  }
  return NULL;
}

/* The value at a path, the drawn screen's own copy before the top level's.
 * NULL when the file has neither. */
static const st_val_t *st_find(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static const st_val_t *st_find(const char *fmt, ...) {
  char path[512];
  int pre = 0;
  if (st_scr[0] != '\0') pre = snprintf(path, sizeof path, "screens.%s.", st_scr);
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(path + pre, sizeof path - (size_t)pre, fmt, ap);
  va_end(ap);
  const st_val_t *v = pre > 0 ? st_exact(path) : NULL;
  return v != NULL ? v : st_exact(path + pre);
}

static const char *st_s(const st_val_t *v, const char *fallback) {
  return v != NULL && v->type == 's' ? v->str : fallback;
}
static double st_d(const st_val_t *v, double fallback) {
  return v != NULL && v->type == 'n' ? v->num : fallback;
}
static bool st_b(const st_val_t *v, bool fallback) {
  if (v == NULL || (v->type != 't' && v->type != 'f')) return fallback;
  return v->type == 't';
}
/* An array's length, 0 when it is not one. */
static int st_len(const st_val_t *v) { return v != NULL && v->type == 'a' ? (int)v->num : 0; }

/* The config the body answered GET_CONFIG with. A key it does not hold reads
 * as absent, and the caller's fallback stands, as config_store.c's does. */
static const st_val_t *st_cfg(const char *path) { return st_find("GET_CONFIG.config.%s", path); }

/* The firmware version the screens print. A pointer and not a literal so a
 * state render prints the body's own (GET_DEVICE_INFO.p4Firmware). */
static const char *g_fw_version = "host-preview";
