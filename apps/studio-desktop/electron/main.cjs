// KINO Studio as a desktop app: Studio's own build in a window, served from
// app://studio so Web Serial and the folder picker get a secure origin.
const { app, BrowserWindow, Menu, dialog, net, protocol, session, shell } = require('electron');
const fs = require('node:fs');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const {
  APP_ORIGIN,
  DEFAULT_ROLL_SERVER,
  allowPermission,
  apiUpstream,
  choosePort,
  isExternalLink,
  isRemembered,
  mayOpenUnasked,
  mapAllowOrigin,
  originToSend,
  portKey,
  portLabel,
  resolveAsset,
} = require('./guards.cjs');

protocol.registerSchemesAsPrivileged([
  { scheme: 'app', privileges: { standard: true, secure: true, supportFetchAPI: true, corsEnabled: true, stream: true } },
]);

app.setName('KINO Studio');
if (process.platform === 'win32') app.setAppUserModelId('com.kino.studio');

// One window: a second launch brings the first to the front.
if (!app.requestSingleInstanceLock()) app.quit();

const devServerUrl = process.env.VITE_DEV_SERVER_URL;
const rollServer = process.env.KINO_ROLL_SERVER || DEFAULT_ROLL_SERVER;
// Packaged: resources/app/studio. From the repository: Studio's own build.
const studioDir = () =>
  app.isPackaged ? path.join(__dirname, '..', 'studio') : path.join(__dirname, '..', '..', 'studio', 'dist');
const portsFile = () => path.join(app.getPath('userData'), 'serial-ports.json');

/** How long a closing window waits for Studio to let go of the camera. */
const RELEASE_LIMIT_MS = 1500;

let mainWindow = null;

function readRemembered() {
  try {
    const list = JSON.parse(fs.readFileSync(portsFile(), 'utf8'));
    return Array.isArray(list) ? list : [];
  } catch {
    return [];
  }
}

function remember(port) {
  const list = readRemembered();
  if (isRemembered(list, port)) return;
  fs.mkdirSync(path.dirname(portsFile()), { recursive: true });
  fs.writeFileSync(portsFile(), JSON.stringify([...list, portKey(port)], null, 2), 'utf8');
}

function serveApp() {
  protocol.handle('app', async (request) => {
    const url = new URL(request.url);
    if (url.host !== 'studio') return new Response('Not found', { status: 404 });
    const upstream = apiUpstream(url, rollServer);
    if (upstream) {
      return net.fetch(upstream, {
        method: request.method,
        headers: request.headers,
        body: request.method === 'GET' || request.method === 'HEAD' ? undefined : request.body,
        duplex: 'half',
      });
    }
    const file = resolveAsset(studioDir(), url.pathname);
    if (!file || !fs.existsSync(file) || fs.statSync(file).isDirectory()) {
      return new Response('Not found', { status: 404 });
    }
    return net.fetch(pathToFileURL(file).toString());
  });
}

function guardSession(ses) {
  const allow = (permission, origin) => allowPermission(permission, origin, devServerUrl ? new URL(devServerUrl).origin : null);
  ses.setPermissionCheckHandler((_wc, permission, origin) => allow(permission, origin));
  ses.setPermissionRequestHandler((wc, permission, done, details) => done(allow(permission, details?.requestingUrl || wc.getURL())));
  // getPorts() sees only ports the person chose before, never a lens's.
  ses.setDevicePermissionHandler(
    (details) => details.deviceType === 'serial' && allow('serial', details.origin) && mayOpenUnasked(readRemembered(), details.device),
  );

  ses.on('select-serial-port', (event, ports, _wc, callback) => {
    event.preventDefault();
    const pick = choosePort(ports, readRemembered());
    const take = (port) => {
      remember(port);
      callback(port.portId);
    };
    if (pick.portId) {
      take(ports.find((p) => p.portId === pick.portId));
      return;
    }
    if (pick.none) {
      void dialog.showMessageBox(mainWindow, {
        type: 'info',
        title: 'KINO Studio',
        message: 'No KINO found.',
        detail: 'Plug KINO in with the USB-C cable, then press Connect KINO again.',
      });
      callback('');
      return;
    }
    const cancelId = pick.ask.length;
    void dialog
      .showMessageBox(mainWindow, {
        type: 'question',
        title: 'KINO Studio',
        message: 'Which port is KINO?',
        detail: 'Opening a lens port restarts that lens. The body is the one with the screen.',
        buttons: [...pick.ask.map(portLabel), 'Cancel'],
        cancelId,
        noLink: true,
      })
      .then(({ response }) => (response < cancelId ? take(pick.ask[response]) : callback('')));
  });

  // The Roll API: sent as from its own origin, answered back to the app's.
  const rewritten = new Map();
  ses.webRequest.onBeforeSendHeaders((details, done) => {
    const headers = details.requestHeaders;
    const send = originToSend(headers.Origin, details.url, rollServer);
    if (send) {
      headers.Origin = send;
      rewritten.set(details.id, send);
    }
    done({ requestHeaders: headers });
  });
  ses.webRequest.onHeadersReceived((details, done) => {
    const sent = rewritten.get(details.id);
    if (!sent) {
      done({});
      return;
    }
    rewritten.delete(details.id);
    done({ responseHeaders: mapAllowOrigin(details.responseHeaders || {}, sent) });
  });
  ses.webRequest.onErrorOccurred((details) => rewritten.delete(details.id));
}

function createWindow() {
  mainWindow = new BrowserWindow({
    width: 1440,
    height: 900,
    minWidth: 390,
    minHeight: 640,
    backgroundColor: '#1a22e0',
    title: 'KINO Studio',
    // No Windows title bar: the window buttons sit on Studio's own page, and
    // the page's top strip drags the window (customer.css, titlebar-area).
    titleBarStyle: 'hidden',
    titleBarOverlay: { color: 'rgba(0,0,0,0)', symbolColor: '#f1ece2', height: 40 },
    icon: path.join(__dirname, '..', 'assets', 'icon-512.png'),
    autoHideMenuBar: true,
    webPreferences: {
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
    },
  });

  // Links leave for the system browser; the window stays on Studio.
  mainWindow.webContents.setWindowOpenHandler(({ url }) => {
    if (isExternalLink(url)) void shell.openExternal(url);
    return { action: 'deny' };
  });
  mainWindow.webContents.on('will-navigate', (event, url) => {
    const allowed = url.startsWith(`${APP_ORIGIN}/`) || (devServerUrl && url.startsWith(devServerUrl));
    if (allowed) return;
    event.preventDefault();
    if (isExternalLink(url)) void shell.openExternal(url);
  });

  void mainWindow.loadURL(devServerUrl || `${APP_ORIGIN}/index.html`);
  // Let Studio release the camera before the window goes: a port Chromium
  // closes on its own restarts KINO (#292). Bounded, so a hung page still closes.
  let released = false;
  mainWindow.on('close', (event) => {
    if (released || !mainWindow) return;
    event.preventDefault();
    released = true;
    const win = mainWindow;
    const release = win.webContents
      .executeJavaScript('window.kinoStudioRelease ? window.kinoStudioRelease().then(() => true) : false', true)
      .catch(() => false);
    const limit = new Promise((resolve) => setTimeout(resolve, RELEASE_LIMIT_MS));
    void Promise.race([release, limit]).then(() => {
      if (!win.isDestroyed()) win.close();
    });
  });
  mainWindow.on('closed', () => {
    mainWindow = null;
  });
}

app.on('second-instance', () => {
  if (!mainWindow) return;
  if (mainWindow.isMinimized()) mainWindow.restore();
  mainWindow.focus();
});

app.whenReady().then(() => {
  Menu.setApplicationMenu(null);
  serveApp();
  guardSession(session.defaultSession);
  createWindow();
});

app.on('window-all-closed', () => app.quit());
