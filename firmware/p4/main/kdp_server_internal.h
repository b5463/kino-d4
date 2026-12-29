/*
 * The KDP server's shared state and helpers, for its own translation units
 * only: kdp_server.c (transport and dispatch), kdp_server_tx.c (the wire),
 * kdp_media_store.c, and one kdp_cmd_*.c per command family. Nothing else
 * includes this.
 *
 * The rule the file statics relied on still holds: the server dispatches one
 * command at a time on one task, so scratch shared between these files needs
 * no lock of its own.
 */
#ifndef P4_KDP_SERVER_INTERNAL_H
#define P4_KDP_SERVER_INTERNAL_H

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"
#include "capture.h"
#include "driver/temperature_sensor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "gallery_index.h"
#include "kdp/decoder.h"
#include "kdp/protocol.h"
#include "kdp_module.h"
#include "kdp_net.h"
#include "kdp_server.h"

/* ---- transport state, defined in kdp_server.c and kdp_server_tx.c ---- */
extern kdp_identity_t kdp_srv_id;
extern kdp_decoder_t kdp_srv_decoder;
extern uint8_t *kdp_srv_tx;
extern SemaphoreHandle_t kdp_srv_tx_lock;
extern _Atomic uint32_t kdp_srv_log_dropped;
extern _Atomic uint32_t kdp_srv_tx_dropped;
/* The P4 die sensor; NULL when it would not install (kdp_cmd_diag.c). */
extern temperature_sensor_handle_t kdp_srv_tsens;

/* ---- small helpers, kdp_server.c ---- */
uint32_t kdp_heap_kb(void);
uint32_t kdp_psram_kb(void);
long kdp_clamp_num(const cJSON *n, double lo, double hi, long dflt);

/* ---- the wire, kdp_server_tx.c ---- */
void kdp_send_raw(uint8_t type, uint8_t flags, uint32_t seq, const uint8_t *payload,
                     uint32_t len);
void kdp_send_json(uint8_t type, uint32_t seq, cJSON *json);
void kdp_send_event(uint8_t evt, cJSON *json);
void kdp_send_nack(uint8_t type, uint32_t seq, const char *code, const char *message);
void kdp_send_net(uint8_t type, uint32_t seq, kdp_net_reply_t reply);
void kdp_send_module(uint8_t type, uint32_t seq, kdp_module_reply_t reply);
void kdp_log_drain_task(void *arg);
void kdp_log_emitter(int64_t t_ms, int64_t t_us, const char *src, const char *msg);

/* One LOG event on its way to the drain task. The path and why it has a
 * queue in it: kdp_server_tx.c. */
typedef struct {
  int64_t t_ms;
  int64_t t_us;
  char src[6];
  char msg[96]; /* KLOG_MSG_MAX */
} kdp_log_evt_t;

#define LOG_EVT_QUEUE_LEN 32
extern QueueHandle_t kdp_srv_log_q;

/* ---- the network worker, kdp_cmd_network.c ---- */
typedef struct {
  uint8_t cmd;
  uint32_t seq;
  cJSON *req; /* owned by the job; NULL is legal */
  /* Not a host's command: the camera's own network call (kdp_net_job_run).
   * Run, and nothing is sent to the host. */
  void (*fn)(void);
} kdp_net_job_t;

#define NET_JOB_QUEUE_LEN 2
extern QueueHandle_t kdp_srv_net_jobs;

/* ---- the bench capture core, kdp_cmd_camera_test.c ---- */
typedef struct {
  bool ok;
  const char *err_code; /* one of the §14 codes when !ok */
  char err_msg[96];
  char capture_uuid[40];
  char capture_id[16];
  char dir[64];
  uint32_t jpeg_bytes;
  uint32_t t_request_to_node_ms;
  uint32_t t_capture_ms;
  uint32_t t_transfer_ms;
  uint32_t t_sd_ms;
  uint32_t t_total_ms;
  char crc_node[12];
  char crc_transfer[12];
  char crc_stored[12];
  bool crc_match;
  uint32_t p4_heap_before, p4_heap_after;
  uint32_t p4_psram_before, p4_psram_after;
  int32_t node_heap_kb, node_psram_kb;
} capture_result_t;

/* ---- media, kdp_media_store.c and kdp_cmd_media.c ---- */
#define CAPTURES_DIR "/sdcard/KINO/CAPTURES"
#define MEDIA_MAX_LIST 512

/* Must match gallery.c's MAX_SCAN: it is the same index being read, and a
 * reader that sized its buffer smaller would truncate the file and under-count
 * the card - the failure this whole change exists to remove. */
#define MEDIA_INDEX_MAX 4096

typedef void (*kdp_media_handler_t)(uint32_t seq, const cJSON *req);

/* kdp_cmd_device.c */
void kdp_handle_hello(uint32_t seq, cJSON *req);
void kdp_handle_capabilities(uint32_t seq);
void kdp_handle_device_info(uint32_t seq);
void kdp_handle_storage_status(uint32_t seq);
void kdp_handle_power_status(uint32_t seq);
void kdp_handle_get_modes(uint32_t seq);
void kdp_handle_set_mode(uint32_t seq, const cJSON *req);

/* kdp_cmd_config.c */
void kdp_handle_get_config(uint32_t seq);
void kdp_handle_set_config(uint32_t seq, const cJSON *req);
void kdp_handle_save_config(uint32_t seq);
void kdp_handle_reset_config(uint32_t seq);

/* kdp_cmd_fw.c */
void kdp_handle_fw_query(uint32_t seq);
void kdp_handle_fw_begin(uint32_t seq, cJSON *req);
void kdp_handle_fw_chunk(uint32_t seq, const uint8_t *payload, uint32_t len);
void kdp_handle_fw_end(uint32_t seq);
void kdp_handle_fw_abort(uint32_t seq);
void kdp_handle_enter_maintenance(uint32_t seq);
void kdp_handle_exit_maintenance(uint32_t seq);
void kdp_handle_fw_status(uint32_t seq, cJSON *req);
void kdp_handle_reboot(uint32_t seq, const cJSON *req);
void kdp_handle_factory_reset(uint32_t seq);

/* kdp_media_store.c */
int kdp_media_scan(char (*names)[64], int cap, int *on_card);
cJSON *kdp_media_meta(const char *id);
long kdp_media_file_size(const char *id, const char *name);
cJSON *kdp_media_summary(const char *id);
bool kdp_media_id_ok(const char *id);
int kdp_media_index_page(int cursor, int limit, gidx_entry_t *out, int *total, bool *stale);

/* kdp_cmd_media.c */
void kdp_with_card(uint8_t cmd, uint32_t seq, const cJSON *req, kdp_media_handler_t fn);
/** Close the file MEDIA_READ keeps open once it has gone unread. Called from the server loop. */
void kdp_media_idle(void);
void kdp_handle_media_read(uint32_t seq, const cJSON *req);
void kdp_handle_media_thumb(uint32_t seq, const cJSON *req);
void kdp_handle_media_list(uint32_t seq, const cJSON *req);
void kdp_handle_media_info(uint32_t seq, const cJSON *req);
void kdp_handle_media_delete(uint32_t seq, const cJSON *req);
void kdp_handle_media_pivot(uint32_t seq, const cJSON *req);
void kdp_handle_media_favorite(uint32_t seq, const cJSON *req);

/* kdp_cmd_camera.c */
void kdp_handle_camera_info(uint32_t seq);
int kdp_cam_index_from_request(cJSON *req);
void kdp_handle_camera_status(uint32_t seq, cJSON *req);
void kdp_handle_camera_preview(uint32_t seq, cJSON *req);
void kdp_handle_camera_focus(uint32_t seq, cJSON *req);
/* One lens as the contract's CameraFocus; NULL for a lens with no focus
 * drive, which is every OV3660. The caller owns the object. */
cJSON *kdp_focus_object(int cam);
void kdp_handle_link_stats(uint32_t seq, cJSON *req);
void kdp_handle_link_stats_reset(uint32_t seq, cJSON *req);
void kdp_handle_camera_capture(uint32_t seq, cJSON *req);
void kdp_on_capture_done(const capture_report_t *r);
void kdp_handle_set_link_baud(uint32_t seq, cJSON *req);

/* kdp_cmd_camera_test.c */
const char *kdp_cam_id_str(int cam);
void kdp_handle_camera_test(uint32_t seq, cJSON *req);
void kdp_run_capture_cam1(int jpeg_quality, bool keep_files, capture_result_t *r);

/* kdp_cmd_soak.c */
void kdp_handle_soak_test(uint32_t seq, cJSON *req);

/* kdp_cmd_diag.c */
void kdp_handle_get_logs(uint32_t seq);
void kdp_handle_clear_logs(uint32_t seq);
void kdp_handle_runtime_stats(uint32_t seq);
void kdp_handle_self_test(uint32_t seq);
void kdp_handle_hw_validation(uint32_t seq);

/* kdp_cmd_bench.c */
void kdp_handle_storage_bench(uint32_t seq, const cJSON *req);
void kdp_handle_storage_self_test(uint32_t seq);
void kdp_handle_c6_reset_bench(uint32_t seq);
void kdp_handle_sync_bench(uint32_t seq, const cJSON *req);

/* kdp_cmd_network.c */
void kdp_net_job_submit(uint8_t cmd, uint32_t seq, const cJSON *req);
void kdp_net_task(void *arg);

#endif
