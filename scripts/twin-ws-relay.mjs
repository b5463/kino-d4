// KINO Twin WebSocket relay (issue #29): a dumb bus. Every text frame from
// one socket goes to every other socket, verbatim — BroadcastChannel
// semantics over the network, so the Twin wire protocol works unchanged
// across browsers, containers, and machines.
//
//   npm run twin:relay              (127.0.0.1:5179)
//   KINO_TWIN_WS_HOST=0.0.0.0 npm run twin:relay   # reachable on the LAN
//
// Then: Twin tab with ?ws=ws://<relay-host>:5179 — Studio with
// ?twinWs=ws://<relay-host>:5179 on its connect screen.
//
// Dev tool only: no auth, no TLS. It relays a simulated device; expose it
// past localhost only on a network you trust.
//
// Origin check: without one, any website open in the same browser could
// connect and drive the Twin. Accepted:
//   - no Origin header (a node script);
//   - a page from localhost, 127.0.0.1 or [::1], any port;
//   - a page from the IP address the relay itself was reached on (the LAN
//     case: Twin at http://192.168.1.20:5173, relay at ws://192.168.1.20:5179).
//     IP literals only, so a hostname rebound to this machine does not pass.
import { isIP } from 'node:net';
import { fileURLToPath } from 'node:url';
import { WebSocketServer } from 'ws';

const LOCAL_HOSTNAMES = new Set(['localhost', '127.0.0.1', '[::1]']);

/** Hostname of a URL-ish string, lower case, IPv6 in brackets; null when unparseable. */
function hostnameOf(value) {
  try {
    return new URL(value).hostname;
  } catch {
    return null;
  }
}

/**
 * Whether a WebSocket upgrade may connect, from its Origin and Host headers.
 */
export function originAllowed(origin, hostHeader) {
  if (origin === undefined || origin === '') return true;
  const page = hostnameOf(origin);
  if (page === null) return false;
  if (LOCAL_HOSTNAMES.has(page)) return true;
  const relay = hostHeader ? hostnameOf(`ws://${hostHeader}`) : null;
  return page === relay && isIP(page.replace(/^\[|\]$/g, '')) !== 0;
}

export function createTwinRelay({ port = Number(process.env.KINO_TWIN_WS_PORT ?? 5179), host = process.env.KINO_TWIN_WS_HOST ?? '127.0.0.1' } = {}) {
  const server = new WebSocketServer({
    host,
    port,
    verifyClient: ({ origin, req }) => originAllowed(origin, req.headers.host),
  });
  server.on('connection', (socket) => {
    socket.on('message', (data) => {
      const text = data.toString();
      for (const peer of server.clients) {
        if (peer !== socket && peer.readyState === 1) peer.send(text);
      }
    });
    socket.on('error', () => socket.terminate());
  });
  return {
    host,
    /*
     * The port actually bound, not the one asked for.
     *
     * These differ whenever `port: 0` is passed, which is how a caller asks the
     * OS for a free one. Reporting the request instead made port 0 useless, so
     * tests picked from a fixed random window with no retry and collided with
     * anything already holding that port - an EADDRINUSE that surfaces as an
     * unrelated timeout. Await `ready` before reading this: the address only
     * exists once the socket is listening.
     */
    get port() {
      const addr = server.address();
      return addr && typeof addr === 'object' ? addr.port : port;
    },
    /** Resolves once the socket is listening, or rejects if the bind fails. */
    ready: new Promise((resolve, reject) => {
      server.once('listening', resolve);
      server.once('error', reject);
    }),
    close: () =>
      new Promise((resolve) => {
        // ws waits for every client to hang up before close() resolves; a
        // relay being shut down owes its clients nothing but a closed socket.
        for (const client of server.clients) client.terminate();
        server.close(resolve);
      }),
  };
}

if (process.argv[1] && fileURLToPath(import.meta.url) === (await import('node:path')).resolve(process.argv[1])) {
  const relay = createTwinRelay();
  console.log(`kino twin ws relay on ws://${relay.host}:${relay.port}`);
}
