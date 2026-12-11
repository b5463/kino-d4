/**
 * A register of the firmware's long-lived tasks, so GET_RUNTIME_STATS can
 * report how close each one came to overflowing its stack.
 *
 * ## Why a registry
 *
 * `uxTaskGetSystemState()` would enumerate every task without anyone
 * registering anything, but it needs `configUSE_TRACE_FACILITY`, which is
 * **not set** in this project's sdkconfig. Turning it on costs RAM in every
 * TCB and changes FreeRTOS configuration in a build that is about to be
 * flashed for a first hardware bring-up — the wrong moment to alter the
 * scheduler's own footprint. `INCLUDE_uxTaskGetStackHighWaterMark` is already
 * 1, so the per-task query works today given a handle; a handle is all this
 * provides.
 *
 * One line at each `xTaskCreate` site, no change to any task's structure.
 *
 * ## The unit, derived rather than assumed
 *
 * `uxTaskGetStackHighWaterMark()` returns the smallest amount of free stack
 * the task has ever had. FreeRTOS's own header says the unit is *words*:
 *
 *     "@return The smallest amount of free stack space there has been (in
 *      words, so actual spaces on the stack rather than bytes)"
 *
 * On this target it is **bytes**, and that is worth spelling out because the
 * two differ by 4x and a wrong label turns a comfortable margin into an
 * apparent near-overflow:
 *
 *   - `prvTaskCheckFreeStackSpace()` in `tasks.c` counts untouched stack
 *     BYTES, then does `ulCount /= sizeof(StackType_t)`.
 *   - The ESP-IDF RISC-V port defines `portSTACK_TYPE uint8_t`, so
 *     `sizeof(StackType_t) == 1` and that division is by one.
 *
 * Therefore words == bytes here. It would NOT be true on a port where
 * `StackType_t` is 32-bit, so the field is named for the unit and this note
 * exists so nobody has to re-derive it.
 */
#ifndef P4_TASKMON_H
#define P4_TASKMON_H

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* The radio build registers twenty-one tasks in steady state, counted from
 * the xTaskCreate sites rather than remembered:
 *
 *   kdp_server, cam_probe, cap1, cap2, cap3, cap4, capture, buttons, ui,
 *   touch, gallery, audio, icons, vf_cam1, vf_cam2, vf_cam3, vf_cam4, c6link,
 *   power, upqueue, wifi_retry (created on the first lost association)
 *
 * The count said "thirteen" and the ceiling was 20, so the build had already
 * grown into it exactly: one more task and registrations start being dropped,
 * which shows up as tasks missing from GET_RUNTIME_STATS rather than as an
 * error anyone is looking at. 36 leaves room for the tasks that come and go:
 * 25 stay for the life of the boot and six report a final reading when they
 * end (selftest, soak, audcal_rec, calib, finder, match). A slot is a name, a handle and two small fields, so the
 * headroom costs tens of bytes. Registration past this is dropped and
 * reported rather than overwriting a slot. */
#define TASKMON_MAX 36

/*
 * The stack each long-lived task is created with, in bytes, next to the
 * watermark it produces (GET_RUNTIME_STATS tasks[].stackBytes beside
 * minFreeBytes). Every xTaskCreate site uses its row here and registers
 * with the same row, so the report and the source cannot drift apart.
 *
 * Raised 2026-12-01 (#259) from the 0.4.65 watermarks after a boot, a
 * four-camera capture, a 60 s config poll and the overview mix: audio
 * 1,472 B free of 4,096; gallery 1,716 of 5,120; kdp_server 2,152 of
 * 12,288; ui 2,408 of 8,192. Under 2 KB is one deep call from a
 * stack-overflow panic, and the UI and gallery tasks run snprintf into
 * locals in their draw paths. Stacks are internal SRAM, and the first
 * try (6, 8, 16, 12 KB: 13 KB more) cut the largest internal DMA block
 * from 23 KB to 7 KB, the range where the camera links starve (#257).
 * So: audio and gallery, which never touch flash (no NVS, OTA or
 * partition call in either file), take their stacks from PSRAM through
 * xTaskCreate*WithCaps, the way cardwatch and calib already do, and are
 * generous at no internal cost; kdp_server and ui write NVS and the OTA
 * slot, so their stacks stay internal and are raised by 2 KB each; the
 * radio supervisor (c6link) by 1 KB, from 1,936 B free.
 */
#define TASK_STACK_AUDIO 8192 /* PSRAM stack */
#define TASK_STACK_BUTTONS 4096
#define TASK_STACK_CAP_WORKER 8192 /* internal: in PSRAM, CAM1 refused 3 captures of 4 (#257) */
#define TASK_STACK_CAPTURE 10240
#define TASK_STACK_GALLERY 8192 /* PSRAM stack */
#define TASK_STACK_KDP_NET 8192
#define TASK_STACK_KDP_SERVER 14336
#define TASK_STACK_LID 4096
#define TASK_STACK_CAM_PROBE 8192
#define TASK_STACK_C6LINK 6144 /* 1,936 B free of 5,120 on 0.4.66's first image */
#define TASK_STACK_WIFI_RETRY 4096
#define TASK_STACK_POWER 4096
#define TASK_STACK_TOUCH 4096
#define TASK_STACK_UI 10240
#define TASK_STACK_UPQUEUE 8192
#define TASK_STACK_VF_CAM 8192 /* PSRAM stack */

/**
 * Record a task so its stack can be reported later.
 *
 * `name` should match the name given to xTaskCreate so a reader can line the
 * report up against the source. Safe to call before any of this is used, from
 * any task, and safe to call with a NULL handle — which is what xTaskCreate
 * leaves when a caller passes NULL for the handle argument, and is recorded as
 * an explicit omission rather than silently skipped.
 */
void taskmon_register(const char *name, TaskHandle_t handle);

/** The same, with the stack the task was created with (a TASK_STACK_* row),
 * so the report can put the size beside the watermark. */
void taskmon_register_sized(const char *name, TaskHandle_t handle, uint32_t stack_bytes);

/**
 * Take a registered task's last reading and stop tracking its handle.
 *
 * A task that ends with `vTaskDelete(NULL)` leaves the registry holding a
 * handle to a freed TCB, and `uxTaskGetStackHighWaterMark()` on that handle is
 * a use-after-free: it reported `icons` at 0 free bytes on the first P4 bring-up,
 * which reads as a task that all but overflowed. The number was freed memory.
 *
 * So a self-deleting task calls this immediately BEFORE `vTaskDelete(NULL)`,
 * while its own stack is still valid. The reading is frozen and reported
 * afterwards as a finished measurement rather than dropped — what the icon
 * builder peaked at is worth keeping — and `exited` marks it so nobody reads a
 * boot-time number as live telemetry.
 */
void taskmon_task_done(const char *name);

/** The same, with the stack the task was created with. For a task nobody
 * registered: one that runs for a moment and whose handle is not worth
 * tracking. Its row is its last run's final reading. */
void taskmon_task_done_sized(const char *name, uint32_t stack_bytes);

/** One row of the report. */
typedef struct {
  const char *name;
  /** Minimum free stack the task has ever had, in BYTES on this target — see
   * the header note. 0 when no handle was retained for this task. */
  uint32_t min_free_bytes;
  /** The stack the task was created with, in bytes; 0 when it registered
   * without saying. */
  uint32_t stack_bytes;
  /** False when the task registered without a handle, so the row exists and
   * says it has no measurement rather than reporting a plausible zero. */
  bool measured;
  /** The task has finished and deleted itself; `min_free_bytes` is its final
   * reading, taken before it went, and will not change again. */
  bool exited;
} taskmon_row_t;

/** Fills `rows` (up to `cap`) and returns how many were written. */
int taskmon_snapshot(taskmon_row_t *rows, int cap);

/** Registered tasks that could not be measured, for the report's honesty. */
int taskmon_unmeasured(void);

#endif
