# @kino/schemas

The versioned `kino.*` documents that cross a process boundary: written by one
program, read by another, possibly of a different version. This source is
normative: when prose and `src/` disagree, the code wins
([`docs/README.md`](../../docs/README.md#authority-order)).

Version: `packages/schemas/package.json`, also listed in [`versions.json`](../../versions.json).

## Documents

| Schema | Export | File |
|---|---|---|
| `kino.capture` | `capture` | `src/media.ts` |
| `kino.asset` | `asset` | `src/media.ts` |
| `kino.roll` | `roll` | `src/media.ts` |
| `kino.device-info` | `deviceInfo` | `src/device.ts` |
| `kino.device-capabilities` | `deviceCapabilities` | `src/device.ts` |
| `kino.device-config` | `deviceConfig` | `src/config.ts` |
| `kino.firmware-manifest` | `firmwareManifest` | `src/firmware.ts` |

Where they are read today: the API parses every uploaded `kino.capture`
(`apps/api/src/routes/device-captures.ts`) and serves `kino.firmware-manifest`;
Studio's firmware catalog reads the manifest. The package also exports the
shared vocabularies `ASSET_ROLES` and `CAPTURE_STATUSES`.

`src/retention.ts` holds the trash grace period (`TRASH_GRACE_DAYS`) the API and the
worker share.

## Reading a document

Parse with `parseVersioned(schema, value)`, never an ad-hoc zod object. It
checks the envelope (`schema`, `version`) first. An
older document is migrated forward; a newer one is refused with
`SchemaTooNewError`; a version with no migration path raises
`MissingMigrationError`. New schemas are declared with `defineSchema` in
`src/registry.ts`. A document field is a claim, never a capability: the API
takes the roll from the URL and the device from the credential, not from the
body ([`apps/api/README.md`](../../apps/api/README.md#captures-and-uploads)).

There is no build step: workspaces import the TypeScript source.

## Test

```bash
npm run test -w @kino/schemas        # vitest: registry and schemas
npm run lint -w @kino/schemas
```

## Changing a schema

A change to a document's shape bumps its version and adds a migration. The
rules are in [`docs/VERSIONING.md`](../../docs/VERSIONING.md).
