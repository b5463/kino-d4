const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const {
  APP_ORIGIN,
  allowPermission,
  apiUpstream,
  choosePort,
  isExternalLink,
  isRemembered,
  mayOpenUnasked,
  mapAllowOrigin,
  originToSend,
  portKey,
  resolveAsset,
  usbId,
} = require('../electron/guards.cjs');

const root = path.resolve('/kino/studio');

test('assets stay inside the build', () => {
  assert.equal(resolveAsset(root, '/'), path.join(root, 'index.html'));
  assert.equal(resolveAsset(root, '/assets/App.js'), path.join(root, 'assets', 'App.js'));
  assert.equal(resolveAsset(root, '/../secret.txt'), null);
  assert.equal(resolveAsset(root, '/%2e%2e/%2e%2e/windows/win.ini'), null);
  assert.equal(resolveAsset(root, '/a%00.js'), null);
  assert.equal(resolveAsset(root, '/%E0%A4%A'), null);
});

test('only /api/ is forwarded, and only to https or loopback', () => {
  const url = new URL('app://studio/api/firmware/releases?channel=stable');
  assert.equal(apiUpstream(url, 'https://kino.example'), 'https://kino.example/api/firmware/releases?channel=stable');
  assert.equal(apiUpstream(url, 'http://localhost:3000'), 'http://localhost:3000/api/firmware/releases?channel=stable');
  assert.equal(apiUpstream(url, 'http://kino.example'), null);
  assert.equal(apiUpstream(new URL('app://studio/assets/x.js'), 'https://kino.example'), null);
});

test('the Roll API sees its own origin, the page gets the app origin back', () => {
  const server = 'https://kino.example';
  assert.equal(originToSend(APP_ORIGIN, 'https://kino.example/api/device/rolls', server), 'https://kino.example');
  assert.equal(originToSend(APP_ORIGIN, 'http://localhost:3000/api/device/rolls', server), 'http://localhost:3000');
  assert.equal(originToSend('https://elsewhere.example', 'https://kino.example/api', server), null);
  assert.equal(originToSend(APP_ORIGIN, 'http://kino.example/api', 'http://kino.example'), null);
  // Any other site keeps seeing the app's own origin.
  assert.equal(originToSend(APP_ORIGIN, 'https://bank.example/account', server), null);
  const mapped = mapAllowOrigin({ 'access-control-allow-origin': ['https://kino.example'], vary: ['Origin'] }, 'https://kino.example');
  assert.deepEqual(mapped['access-control-allow-origin'], [APP_ORIGIN]);
  // A server that refused keeps refusing.
  assert.deepEqual(mapAllowOrigin({ vary: ['Origin'] }, 'https://kino.example'), { vary: ['Origin'] });
});

const body = { portId: 'a', portName: 'COM4', vendorId: '12346', productId: '4097', serialNumber: 'F4:12:FA:00:00:01' };
const lens = { portId: 'b', portName: 'COM5', vendorId: '12346', productId: '4097', serialNumber: 'F4:12:FA:00:00:02' };
const other = { portId: 'c', portName: 'COM3', vendorId: '49177', productId: '1025' };

test('one Espressif port is KINO; several are asked, Espressif first', () => {
  assert.deepEqual(choosePort([other, body]), { portId: 'a' });
  assert.deepEqual(choosePort([]), { none: true });
  assert.deepEqual(choosePort([other, body, lens]), { ask: [body, lens, other] });
  assert.deepEqual(choosePort([other]), { ask: [other] });
  // The port chosen before is taken unasked, lenses plugged in or not.
  assert.deepEqual(choosePort([other, lens, body], [portKey(body)]), { portId: 'a' });
});

test('USB ids: decimal strings from Electron and numbers become four hex digits', () => {
  assert.equal(usbId('12346'), '303a');
  assert.equal(usbId(12346), '303a');
  assert.equal(usbId('4097'), '1001');
  assert.equal(usbId(undefined), '');
});

test('only a port chosen before may be opened or listed', () => {
  const inst = 'USB\\VID_303A&PID_1001&MI_00\\7&17E3813B&1&0000';
  const chosen = { ...body, deviceInstanceId: inst };
  const remembered = [portKey(chosen)];
  // The shape the permission check gets on Windows.
  assert.equal(isRemembered(remembered, { device_instance_id: inst, name: 'USB JTAG/serial debug unit' }), true);
  assert.equal(isRemembered(remembered, { device_instance_id: inst.replace('17E3813B', '2AAAAAAA'), name: 'x' }), false);
  // Without an instance id: USB ids and serial number, either spelling.
  const usb = [portKey(body)];
  assert.equal(isRemembered(usb, { vendor_id: 12346, product_id: 4097, serial_number: body.serialNumber }), true);
  assert.equal(isRemembered(usb, lens), false);
  assert.equal(isRemembered([], body), false);
});

test('a plugged-in KINO is recognised with no click; after a choice, only that port', () => {
  const kino = { device_instance_id: 'USB\\VID_303A&PID_1001&MI_00\\7&17E3813B&1&0000', name: 'x' };
  const hub = { device_instance_id: 'USB\\VID_C019&PID_0401&MI_01\\7&4625D74&0&0001', name: 'HM HUB' };
  const lensPort = { device_instance_id: 'USB\\VID_303A&PID_1001&MI_00\\7&2AAAAAAA&1&0000', name: 'x' };
  assert.equal(mayOpenUnasked([], kino), true);
  assert.equal(mayOpenUnasked([], hub), false);
  assert.equal(mayOpenUnasked([], { vendor_id: 12346, product_id: 4097 }), true);
  const remembered = [portKey(kino)];
  assert.equal(mayOpenUnasked(remembered, kino), true);
  assert.equal(mayOpenUnasked(remembered, lensPort), false);
});

test('permissions: a short list, for the app page only', () => {
  assert.equal(allowPermission('serial', 'app://studio'), true);
  assert.equal(allowPermission('serial', 'https://evil.example'), false);
  assert.equal(allowPermission('media', 'app://studio'), false);
  assert.equal(allowPermission('serial', 'http://localhost:5175/', 'http://localhost:5175'), true);
});

test('external links: https only', () => {
  assert.equal(isExternalLink('https://github.com/b5463/kino-d4/issues/new'), true);
  assert.equal(isExternalLink('file:///C:/Windows/win.ini'), false);
  assert.equal(isExternalLink('javascript:alert(1)'), false);
});
