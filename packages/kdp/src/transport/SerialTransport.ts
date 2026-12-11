import type { Transport } from './Transport';

export const KINO_SERIAL_OPTIONS: SerialOptions = {
  baudRate: 921600,
  dataBits: 8,
  stopBits: 1,
  parity: 'none',
  flowControl: 'none',
  bufferSize: 65536,
};

export function webSerialSupported(): boolean {
  return typeof navigator !== 'undefined' && 'serial' in navigator;
}

/**
 * Read errors Web Serial reports for one bad stretch of line. The port stays
 * open and hands out a fresh `readable`; only the bytes in flight are lost.
 */
const RECOVERABLE_READ_ERRORS: ReadonlySet<string> = new Set([
  'BufferOverrunError',
  'BreakError',
  'FramingError',
  'ParityError',
]);

/**
 * Web Serial byte transport. The port itself is chosen by the user through
 * navigator.serial.requestPort() — this class never picks a port on its own.
 */
/** Time for the RTS change to reach the camera before the port closes. */
const RTS_SETTLE_MS = 50;

export class SerialTransport implements Transport {
  readonly kind = 'serial' as const;

  private readonly port: SerialPort;
  private reader: ReadableStreamDefaultReader<Uint8Array> | null = null;
  private writer: WritableStreamDefaultWriter<Uint8Array> | null = null;
  private dataCb: ((data: Uint8Array) => void) | null = null;
  private closeCb: ((reason?: string) => void) | null = null;
  private closing = false;

  constructor(port: SerialPort) {
    this.port = port;
  }

  async open(): Promise<void> {
    await this.port.open(KINO_SERIAL_OPTIONS);
    if (!this.port.readable || !this.port.writable) {
      throw new Error('Serial port opened but streams are unavailable');
    }
    this.writer = this.port.writable.getWriter();
    void this.readLoop();
  }

  private async readLoop() {
    while (this.port.readable && !this.closing) {
      this.reader = this.port.readable.getReader();
      try {
        while (true) {
          const { value, done } = await this.reader.read();
          if (done) break;
          if (value && value.length > 0) this.deliver(value);
        }
      } catch (err) {
        // A line error: take the next reader and keep the session. Anything
        // else (USB unplugged) is fatal — fall through to close.
        const name = (err as { name?: unknown } | null)?.name;
        if (typeof name !== 'string' || !RECOVERABLE_READ_ERRORS.has(name)) break;
      } finally {
        this.reader.releaseLock();
        this.reader = null;
      }
    }
    if (!this.closing) {
      this.closing = true;
      try {
        this.writer?.releaseLock();
        // The stream died: the cable is out or the port is gone. Nothing to protect.
        await this.port.close();
      } catch {
        // Port may already be gone.
      }
      this.closeCb?.('Serial connection lost');
    }
  }

  /** A consumer that throws must not read as a dead port. */
  private deliver(data: Uint8Array) {
    try {
      this.dataCb?.(data);
    } catch (err) {
      if (typeof console !== 'undefined') console.error('[kdp] serial data handler failed', err);
    }
  }

  async write(data: Uint8Array): Promise<void> {
    if (!this.writer) throw new Error('Serial port is not open');
    // `write()` resolving only means the chunk was queued. Waiting for
    // `ready` observes backpressure, so a slow port slows the caller instead
    // of growing an unbounded queue the request timeouts know nothing about.
    await this.writer.ready;
    await this.writer.write(data);
  }

  async close(): Promise<void> {
    if (this.closing) return;
    this.closing = true;
    try {
      await this.reader?.cancel();
    } catch {
      // Reader may already be released.
    }
    try {
      this.writer?.releaseLock();
    } catch {
      // Already released.
    }
    this.writer = null;
    try {
      await this.closePort();
    } catch {
      // Already closed.
    }
    this.closeCb?.();
  }

  /**
   * Close without restarting the camera (#292). Chromium drops DTR before RTS
   * when a port closes, and for that instant the P4's USB-Serial-JTAG block
   * sees RTS without DTR, which is its "reset the chip" pattern: every
   * session ended in a restart (reset reason usb) that power-cycled the four
   * lenses. With RTS already low the close passes through no such state.
   * Measured on KD4-D121BC: plain close, uptime 1 s; RTS low first, uptime
   * runs on and the next request is answered at once.
   */
  private async closePort(): Promise<void> {
    try {
      if (this.port.setSignals) {
        await this.port.setSignals({ requestToSend: false });
        await new Promise((resolve) => setTimeout(resolve, RTS_SETTLE_MS));
      }
    } catch {
      // The port is gone or has no control lines; close it as it is.
    }
    await this.port.close();
  }

  onData(cb: (data: Uint8Array) => void): void {
    this.dataCb = cb;
  }

  onClose(cb: (reason?: string) => void): void {
    this.closeCb = cb;
  }
}
