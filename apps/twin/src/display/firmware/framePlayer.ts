// The frames a pass presented, played onto the screen canvas at their times.

import { DISPLAY_H, DISPLAY_W } from '../deviceUi';
import type { Kui } from './kui';

interface QueuedFrame {
  atMs: number;
  image: ImageData;
}

export class FramePlayer {
  private frameRaf: number | null = null;
  private frameQueue: QueuedFrame[] = [];
  private imagePool: ImageData[] = [];
  private readonly listeners = new Set<() => void>();

  constructor(private readonly ctx: CanvasRenderingContext2D | null) {}

  /** A new frame was presented; redraw whatever shows the screen. */
  onFrame(cb: () => void): () => void {
    this.listeners.add(cb);
    return () => this.listeners.delete(cb);
  }

  /** Drop everything queued: the module the frames came from is gone. */
  clear(): void {
    if (this.frameRaf !== null && typeof cancelAnimationFrame === 'function') cancelAnimationFrame(this.frameRaf);
    this.frameRaf = null;
    this.frameQueue = [];
    this.imagePool = [];
  }

  /**
   * Draw the frames the pass presented, each at its virtual time relative to
   * `base`. Returns the last frame's offset. The ring is reused by the next
   * pass, so every frame is copied out now and drawn later.
   */
  play(x: Kui, base: number): number {
    if (!this.ctx) return 0;
    const n = x.kui_frame_count();
    let last = 0;
    for (let i = 0; i < n; i++) {
      const at = x.kui_frame_at_ms(i);
      last = at;
      const ptr = x.kui_rgba(x.kui_frame_ptr(i));
      const rgba = new Uint8ClampedArray(x.memory.buffer, ptr, DISPLAY_W * DISPLAY_H * 4);
      /* Into a buffer taken from the pool rather than a fresh one: a
       * transition is a dozen frames and each is 1.5 MB, so allocating per
       * frame put 20 MB through the collector on every navigation - which
       * lands as a pause in the middle of the animation it was allocated
       * for. */
      const image = this.takeImage();
      image.data.set(rgba);
      this.frameQueue.push({ atMs: base + at, image });
    }
    this.pump();
    return last;
  }

  /** A frame buffer to copy into. Recycled once the frame has been drawn. */
  private takeImage(): ImageData {
    const free = this.imagePool.pop();
    return free ?? new ImageData(DISPLAY_W, DISPLAY_H);
  }

  private pump(): void {
    const ctx = this.ctx;
    if (!ctx) return;
    const now = performance.now();
    let latest: QueuedFrame | null = null;
    while (this.frameQueue.length > 0 && this.frameQueue[0].atMs <= now + 1) {
      if (latest) this.imagePool.push(latest.image);
      latest = this.frameQueue.shift()!;
    }
    if (latest) {
      ctx.putImageData(latest.image, 0, 0);
      this.imagePool.push(latest.image);
      for (const cb of this.listeners) cb();
    }
    if (this.frameQueue.length === 0) {
      this.frameRaf = null;
      return;
    }
    if (this.frameRaf === null && typeof requestAnimationFrame === 'function') {
      this.frameRaf = requestAnimationFrame(() => {
        this.frameRaf = null;
        this.pump();
      });
    }
  }
}
