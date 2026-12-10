import { useEffect, useState } from 'react';

/**
 * The plate gives way going down the roll and returns on the first upward
 * move, so the photographs get the screen without navigation ever being
 * more than one gesture away.
 */
export function useHideOnScroll(): boolean {
  const [barHidden, setBarHidden] = useState(false);
  useEffect(() => {
    let previous = window.scrollY;
    // One read and at most one state write per animation frame. Unthrottled,
    // this ran `setBarHidden` on every scroll event the browser could emit —
    // a React render per frame of a flick, competing with the virtualiser's
    // own work on the same thumb movement.
    let frame: number | null = null;
    const onScroll = (): void => {
      if (frame !== null) return;
      frame = requestAnimationFrame(() => {
        frame = null;
        const y = window.scrollY;
        setBarHidden(y > 120 && y > previous);
        previous = y;
      });
    };
    window.addEventListener('scroll', onScroll, { passive: true });
    return () => {
      if (frame !== null) cancelAnimationFrame(frame);
      window.removeEventListener('scroll', onScroll);
    };
  }, []);
  return barHidden;
}
