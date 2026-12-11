# KINO Studio desktop

Studio in its own window, `KINO Studio.exe`. It is Studio's own build (`apps/studio`), not a copy. Plug KINO in: Studio opens its port on its own, at start and when the cable goes in. With several Espressif ports and none chosen before, press Connect KINO once. No Chrome or Edge needed.

## Commands

| Command | What it does |
| --- | --- |
| `npm run start -w @kino/studio-desktop` | Builds Studio, opens it in the app window |
| `npm run dev -w @kino/studio-desktop` | Studio's dev server on :5175 in the app window, with hot reload |
| `npm run dist:win -w @kino/studio-desktop` | Builds Studio and writes `release/KINO Studio/KINO Studio.exe` (about 330 MB, mostly Electron) |
| `npm run test -w @kino/studio-desktop` | The main-process guards, `node --test` |

Electron's binary comes from its install script. After `npm install --ignore-scripts`, run `node node_modules/electron/install.js` once.

## What the shell does

- Serves Studio's build from `app://studio`, a secure origin. Web Serial and the folder picker need one.
- Picks the serial port. One Espressif port (303A) is KINO and is opened without asking. With several, the app asks. The body and its lenses all report `303A:1001`, and opening a lens restarts it.
- Remembers the chosen port in `serial-ports.json` under the app's user data, by its device instance id. A remembered port is taken without asking, lenses plugged in or not, and only remembered ports may be opened or listed by `getPorts()`, so a re-plug reconnects to KINO and never to a lens.
- Has no Windows title bar. The window buttons sit on Studio's page and the 40 px strip at the top drags the window.
- Forwards `/api/` (the firmware catalog) to the Roll server: `KINO_ROLL_SERVER`, default `https://kino.acronym.sk`.
- Sends calls to the Roll server (`KINO_ROLL_SERVER`) and to a loopback bench API with the server's own origin, and maps the answer back. The server's CORS rule decides everything else. Every other site sees `app://studio`. A Roll server set inside Studio that differs from `KINO_ROLL_SERVER` is refused by its CORS rule: start the app with `KINO_ROLL_SERVER` set to it.
- Opens https links in the system browser. Nothing else navigates the window.

## Known gaps

- The `.exe` carries Electron's icon. The window and taskbar use KINO's (`assets/icon-512.png`).
- Not signed, so Windows SmartScreen warns on first start.
- No installer and no auto-update yet: copy the `KINO Studio` folder.
