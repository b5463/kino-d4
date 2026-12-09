// How the mock device asks an outside renderer for frames, and the guard
// that keeps a stuck renderer from hanging a request.

import type { CamId } from '@kino/kdp';

/**
 * A virtual sensor (issue #72): supplies real JPEG bytes for previews,
 * capture frames, and thumbnails — the Twin renders its 3D scene from each
 * camera's optical center and feeds the result here. Null (or a thrown
 * error) falls back to the synthesized placeholder art, so protocol tests
 * and the Node environment stay deterministic.
 */
export interface MockFrameRequest {
  cam: CamId;
  kind: 'preview' | 'capture' | 'thumb';
  width: number;
  height: number;
  phaseMs: number;
  /** The flash fires during this exposure (issue #75): config.wiggle.flash
   * held at capture time, minus the flashUnavailable fault. The frame source
   * lights the photograph accordingly; previews never flash. */
  flash?: boolean;
}
export type MockFrameSource = (req: MockFrameRequest) => Promise<Uint8Array | null> | Uint8Array | null;

/**
 * A virtual sensor gets this long to hand back a frame before the device
 * gives up on it and answers from synthesis instead.
 *
 * The frame source is a callback into a renderer the device does not own —
 * in KINO Twin it is a WebGL readback on the browser's main thread. A
 * rejection was already handled, but a render that simply never settles was
 * not: CAMERA_PREVIEW awaited it before responding, so one stuck render left
 * the request unanswered, the client's slot occupied, and every command
 * behind it timing out. Adding subjects to the Twin stage makes renders slow
 * enough to overlap, which is when that showed up.
 */
export const FRAME_SOURCE_TIMEOUT_MS = 1500;

/**
 * Resolves to null when `produce` throws, rejects, or takes longer than
 * `ms`, so awaiting a frame source can never hang a request. It takes a
 * thunk rather than a promise because a source is free to throw
 * synchronously, and that has to fall back to synthesis too.
 */
export function within<T>(produce: () => Promise<T> | T, ms: number): Promise<T | null> {
  let timer: ReturnType<typeof setTimeout> | undefined;
  const guard = new Promise<null>((resolve) => {
    timer = setTimeout(() => resolve(null), ms);
  });
  const attempt = (async () => produce())().catch(() => null);
  return Promise.race([attempt, guard]).finally(() => {
    if (timer !== undefined) clearTimeout(timer);
  });
}
