// Checks the main process makes before it starts anything. No Electron
// imports here, so `node --test` can load this file on its own.

// The same range the UI offers and print_worker.py enforces.
const NOZZLE_MIN = 180;
const NOZZLE_MAX = 280;

const ACTIVE_STATES = ['connecting', 'heating', 'printing', 'paused', 'stopping'];

// The renderer is not trusted with a heater target: the value ends up in M109.
function checkStartRequest(request) {
  if (!request || typeof request !== 'object') throw new Error('Print request is missing.');
  const { port, file, nozzleTemp, antiOoze } = request;
  if (typeof port !== 'string' || port === '') throw new Error('No printer port selected.');
  if (typeof file !== 'string' || file === '') throw new Error('No G-code file selected.');
  if (!Number.isInteger(nozzleTemp) || nozzleTemp < NOZZLE_MIN || nozzleTemp > NOZZLE_MAX) {
    throw new Error(`Nozzle temperature must be a whole number from ${NOZZLE_MIN} to ${NOZZLE_MAX}°C. Print not started.`);
  }
  return { port, file, nozzleTemp, antiOoze: Boolean(antiOoze) };
}

// Returns { command, args } for the first interpreter that answers
// `--version`, or throws with what to do. `probe(command, args)` returns true
// when the interpreter runs; `exists(path)` is fs.existsSync.
function resolvePython({ env, platform, probe, exists }) {
  const candidates = [];
  if (env.KINO_PRINT_PYTHON) {
    candidates.push({ command: env.KINO_PRINT_PYTHON, args: [] });
  } else {
    // The path this app was first built against; kept first so that machine
    // keeps the interpreter that has pyserial installed.
    const legacy = 'C:/Python314/python.exe';
    if (platform === 'win32' && exists(legacy)) candidates.push({ command: legacy, args: [] });
    if (platform === 'win32') candidates.push({ command: 'py', args: ['-3'] });
    else candidates.push({ command: 'python3', args: [] });
    candidates.push({ command: 'python', args: [] });
  }
  for (const candidate of candidates) {
    if (probe(candidate.command, [...candidate.args, '--version'])) return candidate;
  }
  throw new Error(env.KINO_PRINT_PYTHON
    ? `Python did not start from KINO_PRINT_PYTHON (${env.KINO_PRINT_PYTHON}). Point it at python.exe.`
    : 'Python 3 was not found. Install Python 3 with pyserial, or set KINO_PRINT_PYTHON to python.exe.');
}

module.exports = { NOZZLE_MIN, NOZZLE_MAX, ACTIVE_STATES, checkStartRequest, resolvePython };
