/**
 * The live view and the shutter share one link. A shot holds the live view:
 * the frame already on the wire finishes, no new one starts, and the capture
 * has the link to itself. Counted, so two holders never release each other.
 */
let holds = 0;
let inFlight: Promise<unknown> | null = null;

/** True while something asked the live view to stay off the link. */
export function liveHeld(): boolean {
  return holds > 0;
}

/** The live view names each frame request here so a hold can wait it out. */
export function trackLiveFrame<T>(frame: Promise<T>): Promise<T> {
  inFlight = frame;
  const clear = () => {
    if (inFlight === frame) inFlight = null;
  };
  frame.then(clear, clear);
  return frame;
}

/** Keep the live view off the link until the returned function is called. Calling it twice releases once. */
export function pauseLive(): () => void {
  holds += 1;
  let released = false;
  return () => {
    if (released) return;
    released = true;
    holds -= 1;
  };
}

/** Run `work` with the live view off the link. */
export async function holdLive<T>(work: () => Promise<T>): Promise<T> {
  holds += 1;
  try {
    await inFlight?.catch(() => undefined);
    return await work();
  } finally {
    holds -= 1;
  }
}
