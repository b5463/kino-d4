// What the desktop shell decides before it serves a file, forwards a request
// or opens a serial port. No Electron imports, so `node --test` loads it alone.

const path = require('node:path');

/** The page's origin: Studio's bundle served by the app:// handler. */
const APP_ORIGIN = 'app://studio';

/** Studio's own default (apps/studio/src/roll/RollServerClient.ts). */
const DEFAULT_ROLL_SERVER = 'https://kino.acronym.sk';

/** Espressif's USB Serial/JTAG: the P4 body and every XIAO node answer as 303A:1001. */
const ESPRESSIF_VID = '303a';

/**
 * The file under `root` that `pathname` names, or null when it would leave
 * `root`. `/` is index.html. A URL is attacker-shaped input even here: an
 * external link that slipped past the navigation guard must not read the disk.
 */
function resolveAsset(root, pathname) {
  let decoded;
  try {
    decoded = decodeURIComponent(pathname);
  } catch {
    return null;
  }
  if (decoded.includes('\0')) return null;
  const relative = decoded === '/' || decoded === '' ? 'index.html' : decoded.replace(/^\/+/, '');
  const base = path.resolve(root);
  const file = path.resolve(base, relative);
  if (file !== base && !file.startsWith(base + path.sep)) return null;
  return file;
}

/**
 * Studio asks a same-origin `/api/...` for the firmware catalog: on the web it
 * is served by the Roll server. In the app that path is forwarded there.
 * Returns the upstream URL, or null for anything that is not `/api/`.
 */
function apiUpstream(url, server) {
  if (!url.pathname.startsWith('/api/')) return null;
  const base = new URL(server);
  if (base.protocol !== 'https:' && !(base.protocol === 'http:' && isLoopback(base.hostname))) return null;
  return new URL(url.pathname + url.search, base).toString();
}

function isLoopback(hostname) {
  return hostname === 'localhost' || hostname === '127.0.0.1' || hostname === '[::1]';
}

/**
 * The Roll API answers CORS only for its own origin. A request from the app
 * is sent as if from the server's own origin; the server's answer is mapped
 * back to the app's origin. The server still decides methods and headers.
 * Only the configured Roll server and a loopback bench API are treated so:
 * any other site keeps seeing the app's own origin and its own CORS rule.
 * Returns the origin to send, or null to leave the request alone.
 */
function originToSend(requestOrigin, url, rollServer) {
  if (requestOrigin !== APP_ORIGIN) return null;
  let target;
  try {
    target = new URL(url);
  } catch {
    return null;
  }
  const loopback = target.protocol === 'http:' && isLoopback(target.hostname);
  if (!loopback && target.origin !== new URL(rollServer).origin) return null;
  if (target.protocol !== 'https:' && !loopback) return null;
  return target.origin;
}

/** Response headers with an allow-origin for `sentOrigin` turned into the app's. */
function mapAllowOrigin(headers, sentOrigin) {
  const out = { ...headers };
  for (const key of Object.keys(out)) {
    if (key.toLowerCase() !== 'access-control-allow-origin') continue;
    const value = [].concat(out[key])[0];
    if (value === sentOrigin) out[key] = [APP_ORIGIN];
  }
  return out;
}

/**
 * A USB id as four hex digits. Electron hands `select-serial-port` the ids as
 * decimal strings ("12346" for 303A); a device permission check hands numbers.
 */
function usbId(value) {
  if (value === undefined || value === null || value === '') return '';
  const n = typeof value === 'number' ? value : /^\d+$/.test(String(value)) ? Number(value) : parseInt(String(value), 16);
  return Number.isFinite(n) ? n.toString(16).padStart(4, '0') : '';
}

/** The words a person sees for a port in the chooser. */
function portLabel(port) {
  const name = port.portName || port.displayName || 'Serial port';
  return usbId(port.vendorId) === ESPRESSIF_VID ? `${name} (Espressif, KINO or a lens)` : name;
}

/**
 * Which port `navigator.serial.requestPort()` gets. One Espressif port is
 * KINO: it is taken without asking. So is the one port chosen before, when
 * it is plugged in. Several unknown ones are the body and its lenses on a
 * bench, and opening a lens restarts it, so the person chooses, once. Returns
 * `{ portId }`, `{ ask: ports }` (Espressif first), or `{ none: true }`.
 */
function choosePort(ports, remembered = []) {
  if (!ports || ports.length === 0) return { none: true };
  const espressif = ports.filter((p) => usbId(p.vendorId) === ESPRESSIF_VID);
  if (espressif.length === 1) return { portId: espressif[0].portId };
  const known = ports.filter((p) => isRemembered(remembered, p));
  if (known.length === 1) return { portId: known[0].portId };
  const rest = ports.filter((p) => !espressif.includes(p));
  return { ask: [...espressif, ...rest] };
}

/**
 * What is kept of a chosen port so the next session may open it unasked.
 * Electron names a port two ways: `select-serial-port` gives camelCase with
 * `deviceInstanceId` (Windows); the device permission check, which also runs
 * on every open(), gives `{ device_instance_id, name }` there and snake_case
 * USB ids elsewhere. The instance id is one physical port, so the body and a
 * lens never share a key.
 */
function portKey(port) {
  const instance = port.deviceInstanceId || port.device_instance_id;
  if (instance) return { instance: String(instance).toUpperCase() };
  return {
    vendorId: usbId(port.vendorId ?? port.vendor_id),
    productId: usbId(port.productId ?? port.product_id),
    serialNumber: port.serialNumber || port.serial_number || '',
  };
}

/**
 * True when `device` is a port the person chose before. Only those may be
 * opened or listed by `getPorts()`, so Studio's reconnect never opens a lens.
 */
function isRemembered(remembered, device) {
  const key = JSON.stringify(portKey(device));
  return remembered.some((r) => JSON.stringify(r) === key);
}

/** True for an Espressif port, in either shape Electron names one. */
function isEspressif(device) {
  const instance = device.deviceInstanceId || device.device_instance_id;
  if (instance) return /VID_303A/i.test(String(instance));
  return usbId(device.vendorId ?? device.vendor_id) === ESPRESSIF_VID;
}

/**
 * May the page open or list this port without the person choosing it?
 * A port chosen before: yes. On a machine where nothing was ever chosen,
 * any Espressif port: yes, so a KINO that is plugged in is recognised with no
 * click (Studio itself opens one only when it is the only one). Once a port
 * has been chosen, only that one, so a lens is never opened by a reconnect.
 */
function mayOpenUnasked(remembered, device) {
  if (isRemembered(remembered, device)) return true;
  return remembered.length === 0 && isEspressif(device);
}

/** Browser permissions the app grants its own page; every other one is refused. */
const ALLOWED_PERMISSIONS = new Set(['serial', 'clipboard-sanitized-write', 'fileSystem']);

/** `devOrigin` is Vite's address when the window runs against `npm run dev`. */
function allowPermission(permission, origin, devOrigin = null) {
  if (!ALLOWED_PERMISSIONS.has(permission)) return false;
  const from = origin || '';
  return from.startsWith(APP_ORIGIN) || Boolean(devOrigin && from.startsWith(devOrigin));
}

/** Links the window may hand to the system browser: https only. */
function isExternalLink(url) {
  try {
    return new URL(url).protocol === 'https:';
  } catch {
    return false;
  }
}

module.exports = {
  APP_ORIGIN,
  DEFAULT_ROLL_SERVER,
  ESPRESSIF_VID,
  resolveAsset,
  apiUpstream,
  originToSend,
  mapAllowOrigin,
  portLabel,
  usbId,
  choosePort,
  portKey,
  isRemembered,
  isEspressif,
  mayOpenUnasked,
  allowPermission,
  isExternalLink,
};
