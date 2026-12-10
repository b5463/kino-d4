# @kino/worker

KINO Roll's background processes. It consumes the BullMQ queue the API fills
(queue `kino`, key prefix `JOB_QUEUE_PREFIX`), reads and writes the same
PostgreSQL database, and writes derivatives to object storage. It never
writes under a capture's `original/` key: originals are immutable.

Version: `apps/worker/package.json`, also listed in [`versions.json`](../../versions.json).

## Jobs

The names are `JOB_NAMES` in `src/jobs/types.ts`. A job whose name the build
does not know fails loudly instead of vanishing.

| Job | Does |
|---|---|
| `generate-thumbnail` | the feed tile |
| `generate-gallery-still` | the still a guest sees first |
| `render-wiggle-webp` | the looping wiggle, frames 1-2-3-4-3-2 |
| `render-wiggle-mp4` | the same as MP4, rendered when a guest asks to save it |
| `render-social-formats` | 9:16, 4:5 and 1:1 crops, on request |
| `extract-metadata` | `metadata.json`; host-only, never on the guest surface |
| `export-roll` | the host's ZIP of a whole roll |
| `purge-trash` | deletes what has been in the trash past the grace period, and abandoned uploads; first, when `ROLL_RETENTION_DAYS` is set, moves a closed roll's photos to the trash after that many days (0, the default, keeps them) |

`render-contact-sheet`, `generate-recap` and `ai-enhance` are names only: no
producer enqueues them and no handler exists (removed 2026-12; git history
keeps the code).

The sweeper (`src/sweeper.ts`) closes one gap: the API writes a `queued` row
before it adds the job, so a job Redis lost would pin its capture in
`processing`. Every few minutes the worker re-adds the job for any old
`queued` row whose job BullMQ does not hold.

## Run

```bash
docker compose -f infra/docker-compose.dev.yml up -d
npm run db:migrate -w @kino/api
npm run dev -w @kino/worker          # tsx src/dev.ts
```

`npm run dev:all` at the repository root does all three and starts the API
and the web apps beside it. Configuration is `src/config.ts`: `DATABASE_URL`,
`REDIS_URL`, `JOB_QUEUE_PREFIX`, `LOG_LEVEL`, `ROLL_RETENTION_DAYS` and the S3
keys, each with a dev default matching the compose file. The API README's
[port table](../api/README.md#port-mappings) applies here too.

## Test

```bash
npm run test -w @kino/worker         # vitest, needs the compose stack
npm run lint -w @kino/worker
```

These suites are outside root `npm run test:unit` because they need the
services.

## Docs

- [`docs/ARCHITECTURE.md`](../../docs/ARCHITECTURE.md): where the worker sits
- [`docs/reference/PHOTO_PIPELINE.md`](../../docs/reference/PHOTO_PIPELINE.md): what happens to a capture after upload
- [`docs/runbooks/thumbnail-backfill.md`](../../docs/runbooks/thumbnail-backfill.md): re-deriving old captures
- [`infra/README.md`](../../infra/README.md): production deployment and scoped storage accounts
