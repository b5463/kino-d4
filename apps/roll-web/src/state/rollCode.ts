/** A roll code is six characters; the slug alphabet has no 0, O, 1, I or L. */
export const ROLL_CODE_LENGTH = 6;
const ROLL_CODE = /^[23456789A-HJKMNP-Z]{6}$/;

/** Uppercase, no spaces: what a guest types off a card becomes what the URL wants. */
export function normaliseRollCode(raw: string): string {
  return raw.replace(/\s+/g, '').toUpperCase().slice(0, ROLL_CODE_LENGTH);
}

export function isRollCode(code: string): boolean {
  return ROLL_CODE.test(code);
}

/**
 * The roll code in what a QR scan read, or null.
 *
 * The camera and the host page print `<site>/r/<CODE>`. Only the code is taken:
 * the roll opens on the site this app was loaded from, so a QR code cannot send
 * the app anywhere else. A bare six-character code is accepted too.
 */
export function rollCodeFromScan(text: string): string | null {
  const read = text.trim();
  const bare = read.toUpperCase();
  if (isRollCode(bare)) return bare;
  try {
    const url = new URL(read);
    if (url.protocol !== 'https:' && url.protocol !== 'http:') return null;
    const match = /^\/r\/([^/]+)\/?$/.exec(url.pathname);
    if (match === null || match[1] === undefined) return null;
    const code = decodeURIComponent(match[1]);
    return isRollCode(code) ? code : null;
  } catch {
    return null;
  }
}
