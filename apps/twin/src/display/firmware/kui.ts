// The kino-ui.wasm export surface, and strings across its boundary.

/** The exports of kino-ui.wasm the Twin calls. Pointers are numbers. */
export interface Kui {
  memory: WebAssembly.Memory;
  _initialize?: () => void;
  kui_init(): number;
  kui_boot(nowMs: number): void;
  kui_pass(nowMs: number, down: number, lx: number, ly: number): number;
  kui_pass_elapsed_ms(): number;
  kui_canvas(): number;
  kui_frame_count(): number;
  kui_frame_ptr(i: number): number;
  kui_frame_at_ms(i: number): number;
  kui_rgba(src: number): number;
  kui_screen(): number;
  kui_version(): number;
  kui_scratch(i: number): number;
  kui_scratch_cap(): number;
  kui_button(id: number, longPress: number): void;
  kui_set_audio_ready(ready: number): void;
  kui_cfg_clear(): void;
  kui_cfg_set(key: number, val: number): void;
  kui_set_serial(s: number): void;
  kui_looks_clear(): void;
  kui_look_add(id: number, name: number): void;
  kui_sounds_clear(): void;
  kui_sound_add(id: number, name: number): void;
  kui_vf_ptr(cam: number): number;
  /** Frames landed in the tiles of `mask`; the shim ages them from here. Absent on modules before 0.4.57. */
  kui_vf_landed?(mask: number): void;
  kui_set_vf_dead(mask: number): void;
  kui_vf_wanted(): number;
  kui_set_capture_stage(stage: number): void;
  kui_set_capture_count(n: number): void;
  kui_set_capture_report(ok: number, id: number, stored: number, online: number, bytes: number, totalMs: number, err: number): void;
  kui_set_capture_frames(asked: number, arrived: number): void;
  kui_set_local_hour(hour: number): void;
  kui_perf(which: number): number;
  kui_gallery_set(total: number, page: number, pages: number, loading: number): void;
  kui_gallery_deleting(deleting: number, done: number, total: number): void;
  kui_gallery_slot(i: number, id: number, label: number, mode: number, frames: number, partial: number, favorite: number, state: number): void;
  kui_gallery_tile_ptr(i: number): number;
  kui_photo_frame_ptr(i: number, gen: number): number;
  kui_photo_frames_done(gen: number, have: number): void;
  kui_set_power(stage: number, idleS: number, displayOn: number, camBankOn: number, usb: number): void;
  kui_set_cam(cam: number, online: number, fw: number, sensor: number, tempC: number, latencyMs: number): void;
  kui_set_storage(present: number, mounted: number, capacity: number, free: number, lastError: number): void;
  kui_set_net(state: number, reason: number, routed: number, ssid: number, ip: number, rssi: number, channel: number, saved: number): void;
  kui_set_roll(active: number, rollId: number, slug: number, guestUrl: number, name: number, role: number, joinedAtMs: number): void;
  kui_set_queue(pending: number, uploading: number, failed: number, uploaded: number, scanComplete: number, draining: number, halted: number, server: number, lastUploadMs: number, burstDone: number, lastError: number): void;
}

const encoder = new TextEncoder();
export const decoder = new TextDecoder();

/** `s` into scratch slot `slot`, NUL-terminated and cut to fit; returns its pointer. */
export function writeStr(x: Kui, slot: number, s: string): number {
  const ptr = x.kui_scratch(slot);
  const cap = x.kui_scratch_cap();
  const bytes = encoder.encode(s);
  const n = Math.min(bytes.length, cap - 1);
  const view = new Uint8Array(x.memory.buffer, ptr, cap);
  view.set(bytes.subarray(0, n));
  view[n] = 0;
  return ptr;
}

/** The NUL-terminated string at `ptr`; empty for a null pointer or no module. */
export function readCstr(x: Kui | null, ptr: number): string {
  if (!x || !ptr) return '';
  const mem = new Uint8Array(x.memory.buffer);
  let end = ptr;
  while (mem[end] !== 0) end++;
  return decoder.decode(mem.subarray(ptr, end));
}
