// Run the Python half of KINO Print's suite: test_*.py beside package.json.
//
// A root `npm test` reaches this workspace too, and most machines that run it
// have no Python. Without Python this prints one line and exits 0, so the
// rest of the repository's tests still run. With CI set (GitHub Actions sets
// CI=true) a missing Python is a failure: the print-test job installs it, and
// a job that quietly skipped its only real tests would pass while proving
// nothing.
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const appDir = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');

// `python` first, as CI's setup-python provides; `python3` where only that
// name exists. A nonzero exit counts as absent: on Windows `python` can be the
// Microsoft Store stub, which prints an advert and exits 9009.
function findPython() {
  for (const name of ['python', 'python3']) {
    const probe = spawnSync(name, ['--version'], { encoding: 'utf8' });
    if (!probe.error && probe.status === 0) return name;
  }
  return null;
}

const python = findPython();
if (!python) {
  if (process.env.CI) {
    console.error('KINO Print: no Python on PATH, and CI is set. The print-test job must install Python 3.12 and pyserial.');
    process.exit(1);
  }
  console.log('KINO Print: Python tests skipped, no Python on PATH. Run them with `npm run test -w @kino/print` after installing Python 3 and pyserial.');
  process.exit(0);
}

const run = spawnSync(python, ['-m', 'unittest', 'discover', '-s', '.', '-p', 'test_*.py', '-v'], {
  cwd: appDir,
  stdio: 'inherit',
});
process.exit(run.status ?? 1);
