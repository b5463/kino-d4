# @kino/roll-web

KINO Roll's web app: the guest gallery a party opens from the camera's QR, the
host's dashboard, and a projector page. A PWA (`vite-plugin-pwa`), so a guest
can keep it on a phone. It reads everything from [`apps/api`](../api/README.md).

Version: `apps/roll-web/package.json`, also listed in [`versions.json`](../../versions.json).

## Pages

`src/routes.tsx` maps the address to a page.

| Address | Page | Who |
|---|---|---|
| `/` | landing | anyone |
| `/r/<slug>` | the roll's feed, newest shutter time first; live over SSE | guest |
| `/r/<slug>/c/<captureId>` | one photo: the wiggle, the four frames behind it, favourite, save | guest |
| `/r/<slug>/display` | projector page: cycles the newest captures, keeps the screen awake | a screen at the party |
| `/host/new` | start a roll: name, optional PIN; shows the host link once | host |
| `/host` | dashboard: cameras, hide and restore, trash, PIN, guest link, ZIP export | host |

A host link carries its token in the URL fragment. The dashboard trades it
once for a signed httpOnly cookie (`POST /api/host/session`) and keeps no copy
in the browser. A roll PIN is digits only, 4 to 64.

## Run

The app needs the API, which needs PostgreSQL, Redis and MinIO:

```bash
npm run dev:all                      # repository root: services, migrations, api :3000, worker, roll-web :5173, studio :5175
npm run dev:all -- --only api,worker,roll-web
```

Or on its own against an API already on port 3000:

```bash
npm run dev -w @kino/roll-web        # http://localhost:5173/, /api proxied to :3000
```

Demo captures for a local roll come from the test uploader, never a camera:

```bash
npm run test:uploader -- --title "Demo roll" --captures 12
```

It prints the roll's slug; open `http://localhost:5173/r/<slug>`.

## Test

```bash
npm run test -w @kino/roll-web       # vitest + jsdom, no services
npm run lint -w @kino/roll-web
```

Root `npm run test:unit` includes these.

## Docs

- [`docs/roll/HOST_GUIDE.md`](../../docs/roll/HOST_GUIDE.md): the dashboard, written for whoever runs the party
- [`docs/roll/ROLL_PWA_MOBILE_ACCEPTANCE.md`](../../docs/roll/ROLL_PWA_MOBILE_ACCEPTANCE.md): accepting the guest app on a real phone
- [`docs/runbooks/event-day.md`](../../docs/runbooks/event-day.md): the whole night, stack up to tunnel down
- [`apps/api/README.md`](../api/README.md): every route this app calls
