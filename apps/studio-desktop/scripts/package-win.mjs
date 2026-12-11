// Builds release/KINO Studio: Electron's runtime renamed, the main process
// and Studio's production build under resources/app. Same layout as KINO Print.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const scriptDir = path.dirname(fileURLToPath(import.meta.url));
const appRoot = path.resolve(scriptDir, '..');
const workspaceRoot = path.resolve(appRoot, '..', '..');
const electronDist = path.join(workspaceRoot, 'node_modules', 'electron', 'dist');
const studioDist = path.join(workspaceRoot, 'apps', 'studio', 'dist');
const target = path.join(appRoot, 'release', 'KINO Studio');
const packagedApp = path.join(target, 'resources', 'app');

if (!target.startsWith(appRoot + path.sep)) throw new Error('Release path escaped the application directory.');
if (!fs.existsSync(path.join(electronDist, 'electron.exe'))) throw new Error('Electron runtime is not installed. Run npm install first.');
if (!fs.existsSync(path.join(studioDist, 'index.html'))) throw new Error("Studio's build is missing. Run npm run build -w @kino/studio first.");

fs.rmSync(target, { recursive: true, force: true });
fs.mkdirSync(target, { recursive: true });
fs.cpSync(electronDist, target, { recursive: true });
// Electron's sample app would shadow ours.
fs.rmSync(path.join(target, 'resources', 'default_app.asar'), { force: true });
fs.renameSync(path.join(target, 'electron.exe'), path.join(target, 'KINO Studio.exe'));

fs.mkdirSync(packagedApp, { recursive: true });
for (const name of ['electron', 'assets']) {
  fs.cpSync(path.join(appRoot, name), path.join(packagedApp, name), { recursive: true });
}
// Source maps stay out of the shipped app.
fs.cpSync(studioDist, path.join(packagedApp, 'studio'), {
  recursive: true,
  filter: (src) => !src.endsWith('.map'),
});
const pkg = JSON.parse(fs.readFileSync(path.join(appRoot, 'package.json'), 'utf8'));
fs.writeFileSync(
  path.join(packagedApp, 'package.json'),
  JSON.stringify({ name: pkg.name, version: pkg.version, main: pkg.main, private: true }, null, 2),
);

console.log(`Packaged KINO Studio ${pkg.version}: ${path.join(target, 'KINO Studio.exe')}`);
