// Outbound byte shaping for the mock device: pieces that own their own state
// and do not reach into the device.

/**
 * Holds outbound frames for `windowMs`, then hands them to `flush` as one
 * write: the 04 §19 coalesced-frames scenario. Only the grouping changes,
 * never the bytes.
 */
export class Coalescer {
  private buffer: Uint8Array[] = [];
  private timer: ReturnType<typeof setTimeout> | null = null;

  constructor(
    private readonly windowMs: number,
    private readonly flush: (bytes: Uint8Array) => void,
  ) {}

  push(bytes: Uint8Array): void {
    this.buffer.push(bytes);
    if (!this.timer) {
      this.timer = setTimeout(() => this.flushNow(), this.windowMs);
    }
  }

  /** Drop what is held without sending it; the link it was for is gone. */
  cancel(): void {
    if (this.timer) clearTimeout(this.timer);
    this.timer = null;
    this.buffer = [];
  }

  private flushNow(): void {
    this.timer = null;
    const chunks = this.buffer;
    this.buffer = [];
    if (chunks.length === 0) return;
    const total = chunks.reduce((a, c) => a + c.length, 0);
    const joined = new Uint8Array(total);
    let offset = 0;
    for (const c of chunks) {
      joined.set(c, offset);
      offset += c.length;
    }
    this.flush(joined);
  }
}

/** ESP32 ROM/bootloader chatter on the same UART — unframed, must resync. */
export function bootSpewBytes(): Uint8Array {
  const banner =
    'rst:0x1 (POWERON_RESET),boot:0x13 (SPI_FAST_FLASH_BOOT)\r\n' +
    'configsip: 0, SPIWP:0xee\r\n' +
    'mode:DIO, clock div:2\r\n' +
    'load:0x3fff0030,len:4832\r\n' +
    'entry 0x400805e4\r\n' +
    'I (312) cpu_start: Pro cpu up.\r\n' +
    'I (418) kino: protocol v1 ready\r\n';
  return new TextEncoder().encode(banner);
}
