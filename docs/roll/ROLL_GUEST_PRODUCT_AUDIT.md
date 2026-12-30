# Roll guest product audit

State of the guest-facing product against the Roll product brief (guest-first, Wiggle-first, live). Audited 2026-08-22 on `apps/roll-web` + `apps/api`. "Exists" means implemented and tested on this branch, not specified.

## The core test

"Scan the QR at a party, is it immediately fun and useful?" — the mechanics exist: QR → live feed → capture detail → save/share, with live arrival over SSE and no account, email, or install required. What would a shared Drive folder NOT give? Today: live arrival, Wiggle playback, QR entry, hearts, My Picks, host moderation, PIN privacy, a TV display mode, and one-tap wiggle/social saves. Still missing from that answer: NFC entry and guest-level analytics.

## Exists

| Brief item | Where |
|---|---|
| Guest entry by QR/URL, no account | `guestUrlFor` (`apps/api/src/rolls/rolls.ts`), roll-web routes |
| Live arrival (real SSE, no mock) | `docs/roll/ROLL_REALTIME_ARCHITECTURE.md` |
| Progressive capture states | thumb-first upload → `preview-ready`; per-derivative `processing.completed` |
| Wiggle playback (loop, pause, frame view) | `apps/roll-web/src/components/WigglePlayer.tsx` |
| Capability-aware assets; single frame renders as a still, no broken Wiggle UI | `mode` + ready-assets-only feed (`captures/feed.ts`) |
| Save | Labelled SAVE PHOTO (still-only) and SAVE WIGGLE (MP4, rendered on first request) on capture detail, behind the host's downloads switch (`CaptureDetail.tsx`, `POST .../renders`) |
| Share | Native Web Share with clipboard fallback (`CaptureDetail.tsx`) |
| Reactions (hearts) | `captures/reactions.ts`, anonymous session |
| PIN-protected Rolls; unguessable slugs | `PinGate.tsx`, `auth/pins.ts`, slug generator |
| Host moderation with live propagation | `captures/moderation.ts` → `capture.hidden`/`capture.deleted` events |
| Live vs archive (open/closed Roll) | roll status ladder, `RollClosed.tsx` |
| Offline resilience: reconnect + head refetch, cached thumbnails | `useRollEvents.ts`, `cache/assets.ts` |
| Idempotent device upload, weak-network proof | `test:uploader --drop-part --dup-retry` |
| Load/liveness test | `npm run party:sim` (issue #75) |
| Twin as a real capture source + camera QR | `docs/roll/ROLL_TWIN_INTEGRATION.md` (issue #75; removed with KINO Twin, in git history) |
| No social network (no follows, profiles, DMs) | by omission, deliberate |
| MY PICKS — local favorites view | Picks tab in `RollFeedPage.tsx`; `apps/roll-web/src/state/picks.ts` mirrors the guest's hearts locally, host moderation drops stale picks (issue #79). Since #339 the tab lists the roll's most hearted photographs from `GET /api/rolls/:slug/picks`; the local mirror only fills the heart on a tile |
| "N new" pill instead of force-prepend | `useRollFeed.buffer`/`flushPending`; a scrolled guest gets the pill, tapping it flushes to the top (issue #79) |
| DISPLAY MODE (TV/projector) + QR overlay | `/r/:slug/display` (`RollDisplayPage.tsx`), `?qr=1` corner QR (`ScanQr.tsx`), screen wake lock (issue #79) |
| Social-format outputs (9:16, 4:5, 1:1) | `render-social-formats` (`apps/worker/src/jobs/socialFormats.ts`), roles `social-9x16/4x5/1x1`, rendered on first request (issue #79) |
| SAVE WIGGLE as MP4 one-tap on the capture card | SAVE WIGGLE in `CaptureDetail.tsx`; `POST /api/rolls/:slug/captures/:captureId/renders` when the MP4 does not exist yet (issue #79) |

## Gaps (follow-up candidates, kept in the GitHub project)

| Brief item | State |
|---|---|
| NFC entry | Not implemented (QR/URL only). |
| Privacy tiers PUBLIC/UNLISTED/PRIVATE | Implemented tiers are effectively UNLISTED (unguessable slug) and PIN_PROTECTED; no PUBLIC directory (deliberate) and no PRIVATE mode distinct from PIN. |
| Guest analytics (opens, plays, time-to-visibility) | Server metrics exist (`plugins/metrics.ts`); no product-level guest analytics. Party-sim measures time-to-visibility in dev. |
| Restrained AI enhancement in the pipeline | `ai-enhance` job scaffold exists (`apps/worker/src/jobs/aiEnhance.ts`); not part of the default derivative chain. |

## Firmware reality

At the audit date, 2026-08-22, Milestone 1 firmware had no Wi-Fi or Roll upload, and the Twin's `d4-m1b` profile refuses group capture and Roll commands. The development path ran through the Twin bridge.

Since then: firmware 0.4.4 was the first whose photographs reached a Roll from the body over Wi-Fi ([`firmware/README.md`](../../firmware/README.md)). The device side of the upload is defined in [ROLL_DEVICE_CONTRACT.md](ROLL_DEVICE_CONTRACT.md).
