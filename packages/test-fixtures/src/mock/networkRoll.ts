// NETWORK_* and ROLL_* commands: saved networks, association, Roll credential.

import { Cmd, decodeJson } from '@kino/kdp';
import type { Frame } from '@kino/kdp';
import type { MockKinoDevice } from '../MockKinoDevice';
import { MASKED_PASSWORD, ROLL_WORDS } from './model';
import type { SavedNetwork } from './model';
import { respond, respondError } from './outbound';
import { uploadQueueReport } from './uploads';

// ---- network / roll (04 §7) ----

/**
 * 05 §13: a saved password is write-only. The camera needs it to join, and
 * nothing that leaves the camera — list reply, log line, backup — ever
 * contains it. The device reports whether one is stored, never what it is.
 */
export function networkView(n: SavedNetwork) {
  return {
    ssid: n.ssid,
    password: MASKED_PASSWORD,
    hasPassword: n.password.length > 0,
    security: n.security,
    autoJoin: n.autoJoin,
    lastSeen: n.lastSeen,
  };
}

export function handleNetwork(d: MockKinoDevice, frame: Frame, cmd: Cmd) {
  switch (cmd) {
    case Cmd.NETWORK_LIST: {
      const req = decodeJson<{ scan?: boolean }>(frame.payload);
      const networks = d.networks.map((n) => networkView(n));
      if (req.scan !== true) {
        respond(d, frame, { networks });
        return;
      }
      /* `{ scan: true }` (README D3): one bounded scan, run inline, and the
       * reply says what it found. The radio is the wifiLost scenario's:
       * with it armed the scan comes back empty but complete, which is what
       * a radio that hears nothing reports. */
      const scanMs = d.randInt(900, 1600);
      const heard = d.scenarios.wifiLost
        ? []
        : [
            ...d.networks.map((n, i) => ({
              ssid: n.ssid,
              bssid: `a4:cf:12:${(0x30 + i).toString(16)}:5e:${(0x10 + i).toString(16)}`,
              rssi: d.randInt(-70, -44),
              channel: [1, 6, 11][i % 3],
              security: n.security,
              hidden: false,
            })),
            { ssid: 'neighbour-2g', bssid: 'c8:3a:35:7f:00:1c', rssi: d.randInt(-88, -76), channel: 11, security: 'wpa2', hidden: false },
            { ssid: '', bssid: '3c:84:6a:12:9b:40', rssi: d.randInt(-84, -70), channel: 6, security: 'wpa3', hidden: true },
          ];
      d.after(Math.min(scanMs, 200), () => {
        d.log('P4', `wifi scan: ${heard.length} network(s) in ${scanMs} ms`);
        respond(d, frame, { networks, scanMs, scanComplete: true, available: heard });
      });
      return;
    }
    case Cmd.NETWORK_SET: {
      const req = decodeJson<{
        ssid?: string;
        password?: string;
        security?: SavedNetwork['security'];
        autoJoin?: boolean;
      }>(frame.payload);
      const ssid = typeof req.ssid === 'string' ? req.ssid.trim() : '';
      if (!ssid || ssid.length > 32) {
        respondError(d, frame, 'INVALID_ARGUMENT', 'SSID must be 1-32 characters');
        return;
      }
      const security = req.security ?? 'wpa2';
      const password = typeof req.password === 'string' ? req.password : '';
      const existing = d.networks.find((n) => n.ssid === ssid);
      // Editing a known network without sending a passphrase is the normal
      // case, not a malformed request: NETWORK_LIST only ever handed the host
      // a mask, so it has nothing to send back. The length rule therefore
      // applies to a passphrase actually being set — checking it first made
      // the keep-what-is-stored path below unreachable.
      const keepsStored = existing !== undefined && password.length === 0 && existing.password.length > 0;
      if (security !== 'open' && !keepsStored && password.length < 8) {
        respondError(d, frame, 'INVALID_ARGUMENT', 'WPA passphrase must be at least 8 characters');
        return;
      }
      if (existing) {
        if (password.length > 0) existing.password = password;
        existing.security = security;
        existing.autoJoin = req.autoJoin ?? existing.autoJoin;
      } else {
        d.networks.push({
          ssid,
          password,
          security,
          autoJoin: req.autoJoin ?? true,
          lastSeen: null,
        });
      }
      // Deliberately no password in the log line.
      d.log('P4', `wifi network saved: ${ssid}`);
      respond(d, frame, { ok: true, networks: d.networks.map((n) => networkView(n)) });
      return;
    }
    case Cmd.NETWORK_DELETE: {
      const { ssid } = decodeJson<{ ssid: string }>(frame.payload);
      const before = d.networks.length;
      d.networks = d.networks.filter((n) => n.ssid !== ssid);
      if (d.networks.length === before) {
        respondError(d, frame, 'INVALID_ARGUMENT', `No saved network ${ssid}`);
        return;
      }
      d.log('P4', `wifi network removed: ${ssid}`);
      respond(d, frame, { ok: true, networks: d.networks.map((n) => networkView(n)) });
      return;
    }
    case Cmd.NETWORK_STATUS: {
      const req = decodeJson<{ probe?: boolean }>(frame.payload);
      // KINO Twin §20: wifiLost overrides any saved auto-join network.
      const active = d.scenarios.wifiLost ? null : d.networks.find((n) => n.autoJoin) ?? null;
      const status: Record<string, unknown> = active
        ? {
            state: 'connected',
            ssid: active.ssid,
            ip: '192.168.1.74',
            rssi: d.randInt(-68, -42),
            since: d.bootedAt,
            internet: true,
          }
        : { state: 'disconnected', ssid: null, ip: null, rssi: null, since: null, internet: false };
      if (req.probe !== true) {
        respond(d, frame, status);
        return;
      }
      /* `{ probe: true }` (README D3): a timed DNS lookup of the API host
       * and one unauthenticated GET /api/healthz through the Roll client,
       * reported step by step so a failure names the step. The base is the
       * stored override, else the credential's server, else production. */
      const base = d.config.network?.apiBase ?? d.rollCredentials?.serverUrl ?? 'https://kino.acronym.sk';
      const host = base.replace(/^https?:\/\//, '').replace(/:\d+$/, '');
      const probe: Record<string, unknown> = { base, host };
      if (!active) {
        probe.detail = 'no address: the radio is not associated';
        respond(d, frame, { ...status, probe });
        return;
      }
      const dnsMs = d.randInt(18, 60);
      probe.dnsMs = dnsMs;
      if (d.scenarios.rollServerUnreachable) {
        probe.dnsOk = false;
        probe.dnsRc = 202;
        probe.detail = 'DNS lookup failed';
        respond(d, frame, { ...status, probe });
        return;
      }
      const httpMs = d.randInt(120, 420);
      Object.assign(probe, {
        dnsOk: true,
        family: 'inet',
        httpMs,
        httpStatus: 200,
        totalMs: dnsMs + httpMs,
        tls: base.startsWith('https://'),
        body: '{"ok":true}',
      });
      d.after(Math.min(dnsMs + httpMs, 200), () => respond(d, frame, { ...status, probe }));
      return;
    }
    default:
      respondError(d, frame, 'UNSUPPORTED_COMMAND', 'Unhandled network command');
  }
}

export function rollView(d: MockKinoDevice) {
  // KINO Twin §18 camera-side network state, orthogonal to whether a roll
  // is currently joined. `serverState` is the firmware's four-way answer:
  // `offline` when the radio has no address (nothing could be asked),
  // `unknown` when nothing has been asked since boot, and otherwise what
  // the last HTTP exchange found. `serverReachable` is the same fact as a
  // boolean, false the moment the server stopped answering (0.4.43).
  const online = !d.scenarios.wifiLost && d.networks.some((n) => n.autoJoin);
  const asked = d.roll !== null || d.uploads.uploaded > 0 || d.uploads.failed > 0;
  const serverState: 'offline' | 'reachable' | 'unreachable' | 'unknown' = !online
    ? 'offline'
    : d.scenarios.rollServerUnreachable
      ? 'unreachable'
      : asked
        ? 'reachable'
        : 'unknown';
  const network = {
    serverReachable: online && !d.scenarios.rollServerUnreachable,
    serverState,
    tokenStatus: d.scenarios.rollTokenExpired ? ('token-expired' as const) : ('ok' as const),
  };
  if (!d.roll) return { active: false, roll: null, queue: uploadQueueReport(d), ...network };
  return {
    active: true,
    roll: {
      rollId: d.roll.rollId,
      slug: d.roll.slug,
      guestUrl: d.roll.guestUrl,
      name: d.roll.name,
      role: d.roll.role,
      joinedAt: d.roll.joinedAt,
    },
    queue: uploadQueueReport(d),
    ...network,
  };
}

export function handleRoll(d: MockKinoDevice, frame: Frame, cmd: Cmd) {
  switch (cmd) {
    case Cmd.ROLL_STATUS:
      respond(d, frame, rollView(d));
      return;
    case Cmd.ROLL_CREATE: {
      if (d.roll) {
        respondError(d, frame, 'INVALID_STATE', `Already on roll ${d.roll.slug}`);
        return;
      }
      const req = decodeJson<{ name?: string }>(frame.payload);
      d.rollCounter++;
      const word = ROLL_WORDS[(d.rollCounter - 1) % ROLL_WORDS.length];
      const slug = `${word}-${String(d.rollCounter).padStart(3, '0')}`;
      d.roll = {
        rollId: `roll_${String(d.rollCounter).padStart(4, '0')}`,
        slug,
        guestUrl: `https://kino.roll/${slug}`,
        name: (req.name ?? 'Untitled roll').slice(0, 60),
        role: 'host',
        joinedAt: d.now(),
      };
      d.log('P4', `roll created: ${slug}`);
      // Firmware answers the full RollView (kdp_net.c `roll_view()`); Studio's
      // `startRoll` (apps/studio/src/roll/rollOps.ts) still reads the five
      // roll fields flat off the reply (`RollCreateResponse`). Both, so a
      // host written against either shape parses this — the flat five are
      // the same values `roll` carries.
      respond(d, frame, {
        rollId: d.roll.rollId,
        slug: d.roll.slug,
        guestUrl: d.roll.guestUrl,
        name: d.roll.name,
        role: d.roll.role,
        ...rollView(d),
      });
      return;
    }
    case Cmd.ROLL_JOIN: {
      const req = decodeJson<{
        slug?: string;
        code?: string;
        rollId?: string;
        guestUrl?: string;
        name?: string;
        role?: 'host' | 'guest';
        uploadScope?: 'upload';
      }>(frame.payload);
      const slug = (req.slug ?? req.code ?? '').trim().toLowerCase();
      if (!/^[a-z0-9][a-z0-9-]{2,47}$/.test(slug)) {
        respondError(d, frame, 'INVALID_ARGUMENT', 'Roll code must be a slug like amber-001');
        return;
      }
      if (d.roll) {
        respondError(d, frame, 'INVALID_STATE', `Already on roll ${d.roll.slug}`);
        return;
      }
      d.rollCounter++;
      d.roll = {
        rollId: req.rollId ?? `roll_${slug}`,
        slug,
        guestUrl: req.guestUrl ?? `https://kino.roll/${slug}`,
        name: req.name ?? slug,
        role: req.role ?? 'guest',
        joinedAt: d.now(),
      };
      d.log('P4', `joined roll: ${slug}`);
      respond(d, frame, rollView(d));
      return;
    }
    case Cmd.ROLL_LEAVE: {
      if (!d.roll) {
        respondError(d, frame, 'INVALID_STATE', 'Not on a roll');
        return;
      }
      d.log('P4', `left roll: ${d.roll.slug}`);
      d.roll = null;
      respond(d, frame, { ok: true, ...rollView(d) });
      return;
    }
    default:
      respondError(d, frame, 'UNSUPPORTED_COMMAND', 'Unhandled roll command');
  }
}
