/**
 * The guest PIN as a host chooses it.
 *
 * The API takes 4 to 64 characters (`apps/api/src/routes/host-rolls.ts`). The
 * guest gate opens a number pad (`PinGate`, `inputMode="numeric"`), so a PIN
 * with a letter in it is one a guest's phone does not offer the keys for. A
 * host therefore sets digits only, 4 to 64 of them. The gate itself still sends
 * whatever is typed, so a roll that got a letter PIN before this rule still
 * opens.
 */
export const PIN_MIN = 4;
export const PIN_MAX = 64;

/** Drops everything but digits, so a pasted "12 34" becomes "1234". */
export function digitsOnly(value: string): string {
  return value.replace(/\D/g, '');
}

/** What is wrong with a PIN, in the host's words, or null when it is fine. */
export function pinProblem(pin: string): string | null {
  if (!/^\d*$/.test(pin)) return 'The PIN is digits only. Guests type it on a number pad.';
  if (pin.length < PIN_MIN) {
    return `The PIN is ${String(PIN_MIN)} digits or more. Add digits, or leave it empty for no PIN.`;
  }
  if (pin.length > PIN_MAX) return `The PIN is ${String(PIN_MAX)} digits at most.`;
  return null;
}
