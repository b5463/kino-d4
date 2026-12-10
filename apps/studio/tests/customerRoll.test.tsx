// #230: Roll. The upload sentence for every real queue state, the code's
// shape as the server and the camera actually mint it, and the active page
// against a long code.
import { describe, expect, it } from 'vitest';
import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { codeSizePx, joinCodeReady, normaliseJoinCode, rollFailure, serverName, setupWifiLine, uploadDetail } from '../src/customer/roll/rollCopy';
import { RollSetup } from '../src/customer/roll/RollSetup';
import { ActiveRoll } from '../src/customer/roll/ActiveRoll';
import type { NetworkStatus } from '../src/roll/rollTypes';

const wifi: NetworkStatus = { state: 'connected', ssid: 'venue', ip: null, rssi: -55, since: null, internet: true };
const noWifi: NetworkStatus = { ...wifi, state: 'disconnected', internet: false };
const noInternet: NetworkStatus = { ...wifi, internet: false };
const q = (patch: Partial<{ pending: number; uploading: number; failed: number; uploaded: number }>) => ({ pending: 0, uploading: 0, failed: 0, uploaded: 118, draining: false, ...patch });

describe('the upload sentence', () => {
  it('says one thing at a time, the most useful one', () => {
    expect(uploadDetail(q({}), wifi).text).toBe('All uploaded.');
    expect(uploadDetail(q({ pending: 6 }), wifi).text).toBe('6 waiting to upload.');
    expect(uploadDetail(q({ uploading: 1, pending: 2 }), wifi).text).toBe('Uploading now.');
    expect(uploadDetail(q({ failed: 2 }), wifi)).toEqual({ text: "2 didn't upload.", action: 'retry' });
    expect(uploadDetail(null, wifi).text).toBe('Waiting for KINO to report.');
  });

  it('treats no Wi-Fi as a fact, not an error, and names the unreachable server', () => {
    expect(uploadDetail(q({ pending: 14 }), noWifi)).toEqual({ text: "No Wi-Fi. KINO still shoots. 14 photos will upload when it's back.", action: 'wifi' });
    expect(uploadDetail(q({ pending: 3 }), noInternet).text).toBe("KINO Roll is unreachable right now. Photos wait on the card and go when it's back.");
  });
});

describe('the code', () => {
  it('accepts the server’s six characters and the camera’s own slug', () => {
    expect(normaliseJoinCode(' ab c2 3d ')).toBe('ABC23D');
    expect(normaliseJoinCode('amber-001')).toBe('amber-001');
    expect(normaliseJoinCode('Summer Party!! 2026')).toBe('summerparty2026');
    expect(joinCodeReady('ABC23D')).toBe(true);
    expect(joinCodeReady('amber-001')).toBe(true);
    expect(joinCodeReady('ab')).toBe(false);
  });

  it('drops the size for a long code instead of truncating it', () => {
    expect(codeSizePx('NXVJHK')).toBe(96);
    expect(codeSizePx('amber-001')).toBe(64);
    expect(codeSizePx('summer-party-2026')).toBe(44);
    expect(codeSizePx('summer-party-at-the-lake-house-2026')).toBe(32);
  });
});

describe('the active page', () => {
  const roll = { rollId: 'r1', slug: 'summer-party-at-the-lake-house-2026', guestUrl: 'https://kino.roll/x', name: 'Saturday', role: 'host' as const, joinedAt: Date.UTC(2026, 8, 26, 18, 14) };
  const render = (props: Partial<Parameters<typeof ActiveRoll>[0]>) =>
    renderToStaticMarkup(
      createElement(ActiveRoll, {
        roll,
        queue: q({ pending: 6 }),
        network: wifi,
        guestUrl: roll.guestUrl,
        hostUrl: null,
        downloadsOn: null,
        pin: null,
        busy: false,
        onRetry: () => undefined,
        onSetupWifi: () => undefined,
        onEnd: async () => undefined,
        ...props,
      }),
    );

  it('shows the whole long code, the count and no PIN it does not know', () => {
    const html = render({});
    expect(html).toContain('summer-party-at-the-lake-house-2026');
    expect(html).toContain('--code-size:32px');
    expect(html).toContain('118');
    expect(html).toContain('6 waiting to upload.');
    expect(html).not.toContain('Guest PIN');
    expect(html).not.toContain('Change');
    expect(html).toContain('End Roll');
  });

  it('labels the guest link, and offers the host link only when this session has it', () => {
    const guestOnly = render({});
    expect(guestOnly).toContain('Copy guest link');
    expect(guestOnly).not.toContain('Copy host link');
    expect(guestOnly).not.toContain('The host link controls');
    expect(guestOnly).not.toContain('>Copy link<');

    const both = render({ hostUrl: 'https://kino.roll/host/secret' });
    expect(both).toContain('Copy guest link');
    expect(both).toContain('Copy host link');
    expect(both).toContain('The host link controls this Roll');
  });

  it('shows the PIN and downloads only when this session set them', () => {
    const html = render({ pin: '4471', downloadsOn: true });
    expect(html).toContain('Guest PIN 4471');
    expect(html).toContain('Downloads on');
  });
});

describe('a Roll failure', () => {
  const coded = (code: string, message = 'raw text nobody should read') => Object.assign(new Error(message), { code });

  it('says what happened and what to do, for every code the server and the camera send', () => {
    const cases: [string, RegExp, 'wifi' | 'setup' | null][] = [
      ['SERVER_UNREACHABLE', /can't reach the Roll server\. Check this computer's internet/, null],
      ['INSECURE_SERVER_URL', /must start with https:\/\//, null],
      ['PROVISIONING_TOKEN_REQUIRED', /didn't accept the setup code\. Check it/, null],
      ['HTTP_401', /didn't accept the setup code/, null],
      ['RATE_LIMITED', /Too many tries\. Wait a few minutes/, null],
      ['HTTP_429', /Too many tries/, null],
      ['DEVICE_NOT_REGISTERED', /isn't set up on this KINO\. Set it up/, 'setup'],
      ['SERVER_NOT_CONFIGURED', /isn't set up on this KINO/, 'setup'],
      ['UNAUTHORIZED', /isn't set up on this KINO/, 'setup'],
      ['NETWORK_UNAVAILABLE', /needs Wi-Fi for this\. Add a network/, 'wifi'],
      ['NOT_FOUND', /No Roll has that code\. Check it/, null],
      ['INVALID_ARGUMENT', /isn't a Roll code\. Type it/, null],
      ['INVALID_STATE', /already on a Roll\. End that Roll first/, null],
      ['SERVER_ERROR', /Roll server had a problem\. Try again in a minute/, null],
      ['HTTP_503', /Roll server had a problem/, null],
    ];
    for (const [code, text, action] of cases) {
      const failure = rollFailure(coded(code));
      expect(failure.text, code).toMatch(text);
      expect(failure.action, code).toBe(action);
      expect(failure.text, code).not.toContain('raw text');
    }
  });

  it('never shows the browser or protocol text for a failure it has no code for', () => {
    expect(rollFailure(new TypeError('Failed to fetch')).text).toBe("KINO didn't do that. Try again.");
    expect(rollFailure('boom').text).toBe("KINO didn't do that. Try again.");
    const timeout = Object.assign(new Error('No response to ROLL_CREATE — command timed out'), { name: 'KinoTimeoutError' });
    expect(rollFailure(timeout).text).toBe("KINO didn't answer. Check the cable, then try again.");
  });
});

describe('Roll setup', () => {
  it('states the Wi-Fi the camera has in one sentence', () => {
    expect(setupWifiLine(wifi)).toBe('KINO is on venue.');
    expect(setupWifiLine({ ...noWifi, state: 'connecting' })).toBe('KINO is joining its Wi-Fi network.');
    expect(setupWifiLine(noWifi)).toMatch(/^KINO is not on Wi-Fi\. Add the network/);
    expect(setupWifiLine(null)).toMatch(/^KINO is not on Wi-Fi/);
  });

  it('names the server by its host', () => {
    expect(serverName('https://kino.acronym.sk')).toBe('kino.acronym.sk');
    expect(serverName('http://localhost:3000/')).toBe('localhost:3000');
    expect(serverName('not a url')).toBe('not a url');
  });

  it('asks for a setup code in plain words and offers Wi-Fi, with no token or URL jargon', () => {
    const html = renderToStaticMarkup(
      createElement(RollSetup, {
        info: { serial: 'KD4-0001', product: 'KINO D4', hardware: 'D4-V1' } as Parameters<typeof RollSetup>[0]['info'],
        network: noWifi,
        hasNetwork: true,
        again: false,
        onSetupWifi: () => {},
        onDone: () => {},
        onCancel: null,
      }),
    );
    expect(html).toContain('Set up Roll.');
    expect(html).toContain('Setup code. It is the PROVISIONING_TOKEN of the Roll server at kino.acronym.sk');
    expect(html).toContain('A KINO that came set up for Roll does not need it.');
    expect(html).toContain('No Roll server? Roll needs one.');
    expect(html).toContain('docs/roll/HOST_GUIDE.md');
    expect(html).toContain('Add Wi-Fi');
    expect(html).toContain('Roll server: kino.acronym.sk.');
    // The setup code is named for what it is on the server; nothing else from the wire shows.
    expect(html).not.toMatch(/bearer|register|apiBase|deviceToken/i);
    // Nothing to send yet: the button waits for the code.
    expect(html).toMatch(/<button type="submit"[^>]*disabled=""[^>]*>Set up Roll<\/button>/);
  });
});
