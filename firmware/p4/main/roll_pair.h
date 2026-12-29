/**
 * Pairing with a code, and a roll started from the glass (#312).
 *
 * The camera holds no secret that lets it register itself: since #146
 * `POST /api/studio/devices/register` wants the provisioning bearer, and that
 * never goes on a camera. Pairing is how a camera with a screen and no Studio
 * gets its device credential all the same:
 *
 *   1. `POST /api/device/pairing` - the camera names its serial and gets a
 *      six-character code, a link, and a poll token. No credential yet.
 *   2. The owner opens the link and approves the code with the provisioning
 *      secret. The camera shows the code and the link as a QR.
 *   3. `POST /api/device/pairing/claim` - the camera polls with its poll
 *      token; once approved the reply carries deviceId and deviceToken, which
 *      go where Studio's `roll.credentials` go (roll_state_set_credential).
 *
 * `docs/roll/ROLL_DEVICE_CONTRACT.md` has the wire shapes.
 *
 * ## Threads
 *
 * The UI task calls everything declared here and none of it blocks: the HTTP
 * calls run as jobs on kdp_net_task (kdp_net_job_run), the task that already
 * carries ROLL_CREATE for Studio. The view functions copy a few bytes under a
 * spinlock and are safe inside a draw.
 *
 * ## What stays in RAM
 *
 * The poll token, for as long as a pairing is open. It is wiped when the
 * pairing ends, any way it ends. It is never logged; neither is the device
 * token, which this module holds only between the reply and the store.
 *
 * ## Both builds
 *
 * The no-radio build compiles stubs: nothing can be asked, and the view says
 * idle. The ROLL screen does not offer the buttons there (roll_api_ready).
 */
#ifndef P4_ROLL_PAIR_H
#define P4_ROLL_PAIR_H

#include <stdbool.h>

/** What the ROLL screen can offer a camera with no roll. */
typedef enum {
  ROLL_OFFER_STUDIO, /* no radio, or no server address: a roll comes from Studio */
  ROLL_OFFER_WIFI,   /* a server address, and no Wi-Fi address or clock yet */
  ROLL_OFFER_PAIR,   /* the server is in reach and the camera has no credential */
  ROLL_OFFER_START,  /* the server is in reach and the camera is paired */
} roll_offer_t;

/** Takes net_link's lock and roll_state's: on a poll, never inside a draw. */
roll_offer_t roll_offer(void);

typedef enum {
  ROLL_PAIR_IDLE,    /* nothing asked */
  ROLL_PAIR_ASKING,  /* the first call is on the air */
  ROLL_PAIR_WAITING, /* the code is up; polling for the approval */
  ROLL_PAIR_DONE,    /* the credential is stored */
  ROLL_PAIR_FAILED,  /* see `why` */
} roll_pair_state_t;

typedef enum {
  ROLL_WHY_NONE,
  ROLL_WHY_BUSY,        /* the network worker had no room; ask again */
  ROLL_WHY_NOT_READY,   /* no server address, no Wi-Fi address, or no clock */
  ROLL_WHY_UNREACHABLE, /* no reply at all */
  ROLL_WHY_SERVER,      /* a reply that is not one of the contract's */
  ROLL_WHY_EXPIRED,     /* the code ran out, or the server forgot it */
  ROLL_WHY_TAKEN,       /* 409: this serial already holds a credential */
  ROLL_WHY_REFUSED,     /* 401 or 403: the server refused this camera */
  ROLL_WHY_STORE,       /* the credential or the roll would not store */
} roll_why_t;

/** The server's code is six characters; room for a longer one. */
#define ROLL_PAIR_CODE_LEN 12
/** The link the QR carries. The contract caps it at 160 characters. */
#define ROLL_PAIR_URL_LEN 161

typedef struct {
  roll_pair_state_t state;
  roll_why_t why;
  char code[ROLL_PAIR_CODE_LEN];
  char verify_url[ROLL_PAIR_URL_LEN];
  /** Whole seconds until the code runs out; 0 when not WAITING. */
  int left_s;
} roll_pair_view_t;

/** What the pairing screen draws. Cheap; safe inside a draw. */
void roll_pair_view(roll_pair_view_t *out);

/** Ask the server for a code. From any state but ASKING and WAITING. */
void roll_pair_begin(void);

/**
 * Call on every UI pass while the pairing screen is up. While WAITING it
 * posts one claim every interval the server named, and ends the pairing when
 * the code's time is up. Does nothing in the other states.
 */
void roll_pair_tick(void);

/** Leave the pairing: the code, the link and the poll token are wiped. A claim
 * already on the air still stores a credential it is handed - the server has
 * minted it by then, and dropping it would strand the camera. */
void roll_pair_cancel(void);

typedef enum {
  ROLL_MAKE_IDLE,
  ROLL_MAKE_WORKING,
  ROLL_MAKE_FAILED, /* see `why`; a made roll shows as roll_state_active() */
} roll_make_state_t;

typedef struct {
  roll_make_state_t state;
  roll_why_t why;
} roll_make_view_t;

/** What START A ROLL draws. Cheap; safe inside a draw. */
void roll_make_view(roll_make_view_t *out);

/** `POST /api/device/rolls` and adopt the answer, as ROLL_CREATE does. */
void roll_make_begin(void);

/** The failure was shown; back to IDLE. */
void roll_make_ack(void);

#endif /* P4_ROLL_PAIR_H */
