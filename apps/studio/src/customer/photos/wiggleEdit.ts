/**
 * The edit a wigglegram carries in the photo view: which lenses play, which
 * way, whether it comes back, how fast. The player and every export read the
 * same sequence, so what is saved is what was on screen.
 */
export interface WiggleEdit {
  /** By lens, left to right. A lens with no frame is skipped whatever this says. */
  on: boolean[];
  reverse: boolean;
  bounce: boolean;
  fps: number;
}

/** Fewer than two frames is a still, not a wigglegram. */
export const MIN_FRAMES = 2;

/** Lens indices that have a frame and are switched on, left to right. */
export function playingLenses(available: number[], on: boolean[]): number[] {
  return available.filter((lens) => on[lens] !== false);
}

/**
 * The lens order one loop plays. One way: 1 2 3 4. Back and forth:
 * 1 2 3 4 3 2, the ends not repeated. Reversed, the same from the right.
 */
export function lensSequence(available: number[], edit: Pick<WiggleEdit, 'on' | 'reverse' | 'bounce'>): number[] {
  const kept = playingLenses(available, edit.on);
  const order = edit.reverse ? [...kept].reverse() : kept;
  if (!edit.bounce || order.length < 3) return order;
  return [...order, ...order.slice(1, -1).reverse()];
}

/** Switch a lens on or off. Refused when it would leave fewer than two playing. */
export function toggleLens(available: number[], on: boolean[], lens: number): boolean[] {
  const next = [0, 1, 2, 3].map((i) => (i === lens ? on[i] === false : on[i] !== false));
  return playingLenses(available, next).length < MIN_FRAMES ? on : next;
}

/** A lens sequence as positions in another list (the frames as downloaded). Lenses not found are dropped. */
export function sequenceIn(lenses: number[], lensOf: (number | null)[]): number[] {
  return lenses.map((lens) => lensOf.indexOf(lens)).filter((i) => i >= 0);
}
