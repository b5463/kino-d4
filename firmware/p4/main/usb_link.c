#include "usb_link.h"

#include "esp_timer.h"

#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "kdp/packet.h"

/*
 * The receive ring holds one whole KDP frame and 4 KiB more (#303).
 *
 * The driver's interrupt copies each USB packet into this ring and does not
 * check that it went in: with the ring full the packet is gone. KDP is
 * request and reply, so one frame is in flight at a time, but a FW_CHUNK
 * frame is 8200 B and the ring was 4096 B. Any 50 ms in which kdp_server's
 * reader did not run lost part of a block, the frame never closed, and the
 * host's update failed with "No response to FW_CHUNK" (KD4-D121BC,
 * 2026-12-12: 3 body transfers of 13). A ring the largest frame fits in
 * cannot overflow however late the reader is.
 *
 * At this size the allocation is over CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL
 * (16384) and comes from PSRAM, so it gives back the 4 KiB of internal RAM
 * the old ring held.
 */
#define USB_RX_RING (KDP_MAX_FRAME + 4096)
_Static_assert(USB_RX_RING > 16384, "the receive ring must stay a PSRAM allocation");

esp_err_t usb_link_init(void) {
  usb_serial_jtag_driver_config_t config = {
      .rx_buffer_size = USB_RX_RING,
      .tx_buffer_size = 4096,
  };
  return usb_serial_jtag_driver_install(&config);
}

/* When a host last sent us anything. USB-Serial-JTAG has no link-state line
 * to read on this part, so "connected" is inferred from traffic. */
static volatile int64_t s_last_rx;

int usb_link_read(uint8_t *buf, size_t cap, uint32_t timeout_ms) {
  const int got = usb_serial_jtag_read_bytes(buf, cap, pdMS_TO_TICKS(timeout_ms));
  if (got > 0) s_last_rx = esp_timer_get_time();
  return got;
}

bool usb_link_connected(void) {
  if (s_last_rx == 0) return false;
  /* Five seconds: Studio polls status far faster than that, so a live session
   * never flickers, and a cable pulled mid-session clears within one screen
   * refresh of the status panel. */
  return (esp_timer_get_time() - s_last_rx) < 5000000;
}

/*
 * Never hand the driver more than this in one call.
 *
 * usb_serial_jtag_write_bytes() copies the whole request into the driver's TX
 * ring buffer as ONE item. An item larger than the ring can never fit, so the
 * call returns 0 without waiting and the caller read that as "host gone" and
 * dropped the frame. The ring is 4096 bytes (usb_link_init), which is why
 * every reply over about 4 KB - GET_LOGS, GET_RECIPES - timed out at the host
 * while everything smaller worked, and why the host saw no frame at all rather
 * than a truncated one. A quarter of the ring keeps the driver draining while
 * the next slice is queued.
 *
 * There was a second, unbounded writer here - usb_link_write(), a portMAX_DELAY
 * loop for responses. It is gone: nothing on this board may wait forever on a
 * host that stopped reading, because whatever lock the caller holds waits with
 * it (kdp_server.c, s_tx_lock). Its "host gone" test was dead code as well,
 * since a portMAX_DELAY write cannot return zero - it just does not return.
 */
#define USB_WRITE_SLICE 1024

int usb_link_write_timeout(const uint8_t *data, size_t len, uint32_t timeout_ms) {
  const int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
  size_t written = 0;
  while (written < len) {
    const int64_t left_us = deadline - esp_timer_get_time();
    if (left_us <= 0) break;
    /* The deadline is for the whole call, so each driver wait gets what is
     * left of it. Below one tick, wait one tick rather than zero: a zero
     * timeout returns immediately and would turn the last few hundred
     * microseconds of budget into a spin. */
    TickType_t ticks = pdMS_TO_TICKS((uint32_t)(left_us / 1000));
    if (ticks == 0) ticks = 1;
    const size_t want = len - written < USB_WRITE_SLICE ? len - written : USB_WRITE_SLICE;
    const int n = usb_serial_jtag_write_bytes(data + written, want, ticks);
    if (n <= 0) break; /* host gone or the FIFO stayed full for the whole wait */
    written += (size_t)n;
  }
  return (int)written;
}
