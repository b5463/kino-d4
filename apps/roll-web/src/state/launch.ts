import { useEffect } from 'react';

/** Rows in the camera's K_LAUNCH tables: acid, red, cream, black. */
export const LAUNCH_ROWS = 4;

/** The row to draw: the camera's, or 0 for none said or one this build has no colours for. */
export function launchRow(reported: number | null | undefined): number {
  return typeof reported === 'number' && Number.isInteger(reported) && reported > 0 && reported < LAUNCH_ROWS
    ? reported
    : 0;
}

/**
 * Puts the page in a launch shade. Row 0 is theme.css itself, so it is the
 * attribute removed, not `data-launch="0"`.
 */
export function wearLaunch(reported: number | null | undefined): void {
  const row = launchRow(reported);
  if (row === 0) delete document.documentElement.dataset.launch;
  else document.documentElement.dataset.launch = String(row);
}

/**
 * A roll page wears its camera's shade once the roll has been read.
 *
 * `undefined` is "not read yet" and changes nothing: going from the feed to a
 * capture must not flash acid while the capture page reads the same roll.
 */
export function useLaunchShade(reported: number | null | undefined): void {
  useEffect(() => {
    if (reported !== undefined) wearLaunch(reported);
  }, [reported]);
}
