const assert = require('node:assert/strict');
const test = require('node:test');

const { checkStartRequest, resolvePython } = require('../electron/guards.cjs');

const request = (nozzleTemp) => ({ port: 'COM11', file: 'C:/part.gcode', nozzleTemp, antiOoze: true });

test('a start request inside the nozzle range passes through', () => {
  for (const value of [180, 230, 280]) {
    assert.deepEqual(checkStartRequest(request(value)), request(value));
  }
});

test('a start request outside the nozzle range is refused', () => {
  for (const value of [0, 179, 281, 2300, -230, 230.5, Number.NaN, Infinity, '230', null, undefined]) {
    assert.throws(() => checkStartRequest(request(value)), /180 to 280/, `accepted ${String(value)}`);
  }
});

test('a start request without a port or a file is refused', () => {
  assert.throws(() => checkStartRequest({ ...request(230), port: '' }), /port/);
  assert.throws(() => checkStartRequest({ ...request(230), file: undefined }), /G-code/);
  assert.throws(() => checkStartRequest(undefined), /missing/);
});

test('KINO_PRINT_PYTHON wins and is the only interpreter tried', () => {
  const tried = [];
  const found = resolvePython({
    env: { KINO_PRINT_PYTHON: 'D:/py/python.exe' },
    platform: 'win32',
    exists: () => true,
    probe: (command) => { tried.push(command); return true; },
  });
  assert.deepEqual(found, { command: 'D:/py/python.exe', args: [] });
  assert.deepEqual(tried, ['D:/py/python.exe']);
});

test('without the old fixed path, Windows falls back to the py launcher, then python', () => {
  const launcher = resolvePython({ env: {}, platform: 'win32', exists: () => false, probe: (command) => command === 'py' });
  assert.deepEqual(launcher, { command: 'py', args: ['-3'] });
  const plain = resolvePython({ env: {}, platform: 'win32', exists: () => false, probe: (command) => command === 'python' });
  assert.deepEqual(plain, { command: 'python', args: [] });
});

test('the old fixed path is still used where it exists', () => {
  const found = resolvePython({ env: {}, platform: 'win32', exists: () => true, probe: () => true });
  assert.equal(found.command, 'C:/Python314/python.exe');
});

test('no interpreter gives an error that says what to install', () => {
  assert.throws(
    () => resolvePython({ env: {}, platform: 'win32', exists: () => false, probe: () => false }),
    /Python 3 was not found.*KINO_PRINT_PYTHON/,
  );
  assert.throws(
    () => resolvePython({ env: { KINO_PRINT_PYTHON: 'X:/nope.exe' }, platform: 'win32', exists: () => false, probe: () => false }),
    /did not start from KINO_PRINT_PYTHON/,
  );
});
