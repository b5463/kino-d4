// The Roll page's sentences and the code's shape. Pure.

import type { NetworkStatus, UploadQueueReport } from '../../roll/rollTypes';

/** The detail line under the count: one sentence, the most useful one. */
export function uploadDetail(queue: UploadQueueReport | null, network: NetworkStatus | null): { text: string; action: 'retry' | 'wifi' | null } {
  if (!queue) return { text: 'Waiting for KINO to report.', action: null };
  if (network && network.state !== 'connected') {
    const waiting = queue.pending + queue.failed;
    return {
      text: `No Wi-Fi. KINO still shoots. ${waiting} ${waiting === 1 ? 'photo' : 'photos'} will upload when it's back.`,
      action: 'wifi',
    };
  }
  if (queue.failed > 0) return { text: `${queue.failed} didn't upload.`, action: 'retry' };
  if (network && network.state === 'connected' && !network.internet && queue.pending > 0) {
    return { text: "KINO Roll is unreachable right now. Photos wait on the card and go when it's back.", action: null };
  }
  if (queue.uploading > 0) return { text: 'Uploading now.', action: null };
  if (queue.pending > 0) return { text: `${queue.pending} waiting to upload.`, action: null };
  return { text: 'All uploaded.', action: null };
}

/**
 * A join code as the host's screen shows it. The Roll server mints six
 * characters from an alphabet with the look-alikes taken out (apps/roll-web
 * LandingPage); a camera on its own mints a slug like "amber-001". Both are
 * accepted as typed: letters, digits and dashes, up to the camera's 48.
 */
export function normaliseJoinCode(raw: string): string {
  const kept = raw.replace(/[^A-Za-z0-9-]/g, '').slice(0, 48);
  return /^[A-Za-z0-9]{1,6}$/.test(kept) ? kept.toUpperCase() : kept.toLowerCase();
}

export function joinCodeReady(code: string): boolean {
  return /^[a-z0-9][a-z0-9-]{2,47}$/i.test(code);
}

/** The code's size on the active page: six characters read from across a table; a long slug drops. */
export function codeSizePx(code: string): number {
  if (code.length <= 6) return 96;
  if (code.length <= 10) return 64;
  if (code.length <= 20) return 44;
  return 32;
}

/** What the person does next about a Roll failure, when a button can take them there. */
export type RollFailureAction = 'wifi' | 'setup' | null;

/**
 * A Roll failure as one sentence that says what happened and what to do.
 * Reads the error's `code` (the Roll server's, or the camera's own) and
 * never shows the raw text: "Failed to fetch" and "401" name nothing.
 */
export function rollFailure(err: unknown): { text: string; action: RollFailureAction } {
  const code = typeof err === 'object' && err !== null && 'code' in err ? String((err as { code: unknown }).code) : '';
  const name = err instanceof Error ? err.name : '';
  switch (code) {
    case 'SERVER_UNREACHABLE':
      return { text: "Studio can't reach the Roll server. Check this computer's internet, then try again.", action: null };
    case 'INSECURE_SERVER_URL':
      return { text: 'The Roll server address must start with https://. Change it, then try again.', action: null };
    case 'PROVISIONING_TOKEN_REQUIRED':
    case 'HTTP_401':
    case 'HTTP_403':
      return { text: "The Roll server didn't accept the setup code. Check it with whoever gave it to you, then type it again.", action: null };
    case 'RATE_LIMITED':
    case 'HTTP_429':
      return { text: 'Too many tries. Wait a few minutes, then try again.', action: null };
    case 'DEVICE_NOT_REGISTERED':
    case 'SERVER_NOT_CONFIGURED':
    case 'UNAUTHORIZED':
      return { text: "Roll isn't set up on this KINO. Set it up, then start the Roll.", action: 'setup' };
    case 'NETWORK_UNAVAILABLE':
      return { text: 'KINO needs Wi-Fi for this. Add a network, wait until KINO is on it, then try again.', action: 'wifi' };
    case 'NOT_FOUND':
      return { text: "No Roll has that code. Check it on the host's screen and type it again.", action: null };
    case 'INVALID_ARGUMENT':
      return { text: "That isn't a Roll code. Type it the way the host's screen shows it.", action: null };
    case 'INVALID_STATE':
      return { text: 'KINO is already on a Roll. End that Roll first.', action: null };
    default:
      break;
  }
  if (code === 'SERVER_ERROR' || /^HTTP_5\d\d$/.test(code)) {
    return { text: 'The Roll server had a problem. Try again in a minute.', action: null };
  }
  if (name === 'KinoTimeoutError') {
    return { text: "KINO didn't answer. Check the cable, then try again.", action: null };
  }
  return { text: "KINO didn't do that. Try again.", action: null };
}

/** The Wi-Fi step of Roll setup: what KINO has now, in one sentence. */
export function setupWifiLine(network: NetworkStatus | null): string {
  if (network?.state === 'connected' && network.ssid) return `KINO is on ${network.ssid}.`;
  if (network?.state === 'connecting') return 'KINO is joining its Wi-Fi network.';
  return 'KINO is not on Wi-Fi. Add the network it will use at the event. You can also do this later.';
}

/** The host part of a Roll server address, for the one line that names it. */
/** What the setup code is and where its owner finds it. `server`: the address Studio will send it to. */
export function setupCodeHelp(server: string): string {
  return `It is the PROVISIONING_TOKEN of the Roll server at ${server}, set in that server's environment by you or whoever hosts it. A KINO that came set up for Roll does not need it. Studio sends it once and does not keep it.`;
}

/** For an owner with no Roll server at all. There is no docs address in the app, so the guide is named. */
export const NO_ROLL_SERVER_LINE =
  'No Roll server? Roll needs one. The host guide, docs/roll/HOST_GUIDE.md in the KINO repository, says what the server needs under "For whoever runs the server".';

export function serverName(url: string): string {
  try {
    return new URL(url).host || url;
  } catch {
    return url;
  }
}
