import { useEffect, useState } from 'react';
import type { WiggleDirection, WiggleLoop } from '@kino/kdp';
import { useReducedMotion } from '../../hooks/useReducedMotion';

/**
 * Feel names and the frame rate each one means on the camera. The names are
 * the control; the number is a delayed tooltip. The values are the firmware's
 * own 5..15 range, so what plays here is what the camera will play.
 */
export const FEELS = [
  { name: 'Dreamy', fps: 6 },
  { name: 'Slow', fps: 8 },
  { name: 'Normal', fps: 10 },
  { name: 'Fast', fps: 12 },
  { name: 'Hyper', fps: 14 },
] as const;

export type FeelName = (typeof FEELS)[number]['name'];

/** The feel a stored fps belongs to. */
export function feelForFps(fps: number): FeelName {
  if (fps <= 6) return 'Dreamy';
  if (fps <= 8) return 'Slow';
  if (fps <= 11) return 'Normal';
  if (fps <= 13) return 'Fast';
  return 'Hyper';
}

export function fpsForFeel(name: FeelName): number {
  return FEELS.find((f) => f.name === name)?.fps ?? 10;
}

/** Which lens starts the sequence when an end cell is clicked; inner cells say nothing. */
export function directionForCell(index: number): WiggleDirection | null {
  if (index === 0) return 'ltr';
  if (index === 3) return 'rtl';
  return null;
}

export function sequenceOrder(loop: WiggleLoop, direction: WiggleDirection, count = 4): number[] {
  const up = Array.from({ length: count }, (_, i) => i);
  const base = loop === 'bounce' ? [...up, ...up.slice(1, -1).reverse()] : up;
  return direction === 'rtl' ? base.map((i) => count - 1 - i) : base;
}

/**
 * A display frame's worth of lead on each step. At 10 fps on a 60 Hz screen a
 * step falls on every sixth paint; without the lead, a paint that lands a
 * few microseconds short of the boundary holds one paint too many, the next
 * holds one too few, and the swing limps. With it, every hold is the same.
 */
const LEAD_MS = 4;

/**
 * The position in the sequence at time `t`: counted from the start, not
 * stepped from the last paint, so a slow paint or a hidden tab costs no
 * drift and the holds stay equal. Exported for the test.
 */
export function stepAt(elapsedMs: number, frameMs: number, length: number): number {
  return Math.floor((elapsedMs + LEAD_MS) / frameMs) % length;
}

/**
 * Which lens is "on" right now, stepping at the feel's rate with hard cuts.
 * One sequencer feeds both the cells and the photograph, so the ringed cell
 * and the frame shown are always the same lens.
 *
 * Hard cuts, on purpose: the reference reel this camera is measured against
 * changes picture every hold with nothing between — no blend, no in-between
 * frame. What makes it smooth is alignment and an even cadence, and the
 * cadence is this: a frame clock against the screen's paints, not a timer.
 *
 * Reduced motion: a 10 Hz strobe is exactly what that setting turns off, so
 * the sequence holds on its first frame and the setting stays editable.
 */
export function useWiggleStep(fps: number, loop: WiggleLoop, direction: WiggleDirection, count = 4, paused = false): number {
  const reduced = useReducedMotion();
  const [step, setStep] = useState(0);
  const sequence = sequenceOrder(loop, direction, count);

  useEffect(() => {
    setStep(0);
    if (reduced || paused || count < 2 || typeof requestAnimationFrame !== 'function') return;
    const frameMs = Math.max(1000 / Math.max(fps, 1), 40);
    const length = sequenceOrder(loop, direction, count).length;
    let start: number | null = null;
    let current = 0;
    let raf = 0;
    const tick = (now: number) => {
      if (start === null) start = now;
      const next = stepAt(now - start, frameMs, length);
      if (next !== current) {
        current = next;
        setStep(next);
      }
      raf = requestAnimationFrame(tick);
    };
    raf = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf);
  }, [fps, loop, direction, reduced, paused, count]);

  return sequence[step % sequence.length] ?? 0;
}
