import { describe, it, expect } from 'vitest';
import {
  parseVersioned,
  SchemaTooNewError,
  deviceInfo,
  deviceCapabilities,
  deviceConfig,
  capture,
  asset,
  roll,
  firmwareManifest,
  ASSET_ROLES,
  ASSET_STATUSES,
  CAPTURE_MODES,
  ROLL_STATUSES,
  ROLL_PRIVACY,
  CAPTURE_STATUSES,
  type SchemaDef,
} from '../src/index';

// ---------------------------------------------------------------------------
// Enum contents (01§2, 03§12, 03§22, 05§8, 05§19)
// ---------------------------------------------------------------------------

describe('enumerations', () => {
  it('lists the asset roles from 05§19 (plus the issue #79 social crops) in spec order', () => {
    expect(ASSET_ROLES).toEqual([
      'thumb',
      'kino-still',
      'original-frame',
      'wiggle-preview',
      'wiggle-webp',
      'wiggle-mp4',
      'gif',
      'contact-sheet',
      'enhanced-still',
      'enhanced-wiggle',
      'social-9x16',
      'social-4x5',
      'social-1x1',
      'metadata',
    ]);
  });

  it('lists the initial capture modes from 03§12', () => {
    expect(CAPTURE_MODES).toEqual(['wiggle', 'quad', 'single']);
  });

  it('lists the roll states from 03§22', () => {
    expect(ROLL_STATUSES).toEqual(['draft', 'live', 'closed', 'archived', 'trash']);
  });

  // The two the API derives from "was a PIN supplied?", and nothing else.
  // `public` is a later addition; a name nothing can produce is a promise.
  it('lists the roll privacy modes the API can write', () => {
    expect(ROLL_PRIVACY).toEqual(['unlisted', 'pin']);
  });

  // Two values, matching the only two the platform writes. The `assets.status`
  // column comment in apps/api still says `pending|uploading|ready|failed`;
  // those two extra names have no writer — upload progress and failure live on
  // `upload_sessions.status`.
  it('lists the asset states the platform actually writes', () => {
    expect(ASSET_STATUSES).toEqual(['pending', 'ready']);
  });

  it('lists the capture states from 05§8', () => {
    expect(CAPTURE_STATUSES).toEqual([
      'created',
      'preview-ready',
      'originals-uploading',
      'complete',
      'processing',
      'ready',
      'partial',
      'failed',
    ]);
  });
});

// ---------------------------------------------------------------------------
// Spec example documents (the exact JSON from the spec pack)
// ---------------------------------------------------------------------------

const deviceInfoExample = {
  // 05§19 "Device". The schema NAME is kino.device-info per 01§3; 05§19 prints
  // "kino.device", a spec inconsistency recorded in the Task 5 report.
  schema: 'kino.device-info',
  version: 1,
  id: 'dev_01',
  serial: 'KD4-00001',
  product: 'KINO D4',
  hardwareRevision: 'D4-V1',
  name: 'House Camera',
};

const capabilitiesExample = {
  // 05§19 "Device capabilities"
  schema: 'kino.device-capabilities',
  version: 1,
  cameraCount: 4,
  cameraSensor: 'OV3660',
  maxResolution: '2048x1536',
  syncMethod: 'vsync-assisted',
  features: {
    wiggle: true,
    quad: true,
    rollUpload: true,
    vsyncTelemetry: true,
  },
};

const deviceConfigExample = {
  // 02§28 config versioning, body shaped like the GET_CONFIG wire envelope
  // (KinoConfig): mode plus the four section objects, roll/network optional.
  schema: 'kino.device-config',
  version: 1,
  revision: 7,
  config: {
    mode: 'wiggle',
    wiggle: { resolution: '1600x1200', flash: true, fps: 10, loop: 'continuous', direction: 'ltr', recipeId: 'party-neg' },
    quad: { flash: true, slots: {} },
    shoot: { flashMode: 'auto', viewfinder: 'cam2', volume: 6 },
    body: { name: '', brightness: 7, autoDimS: 20, sleepS: 120, camIdleTimeoutS: 180 },
  },
};

const rollExample = {
  // 05§19 "Roll"
  schema: 'kino.roll',
  version: 1,
  id: 'roll_01',
  slug: '7F3K9Q',
  title: 'Friday House Party',
  status: 'live',
  privacy: 'unlisted',
  downloadsEnabled: true,
};

const captureExample = {
  // 05§19 "Capture" (captureUuid expanded to a full UUID)
  schema: 'kino.capture',
  version: 1,
  id: 'cap_0042',
  captureUuid: 'b96c1111-0000-4000-8000-000000000000',
  rollId: 'roll_01',
  deviceId: 'dev_01',
  mode: 'wiggle',
  look: 'party-neg',
  capturedAt: '2026-08-14T23:42:18+02:00',
  frameCount: 4,
  resolution: '1600x1200',
  timing: {
    gpioTriggerSkewUs: 140,
    vsyncPhaseSkewUs: 1200,
    effectiveExposureSkewUs: null,
  },
  status: 'ready',
  visible: true,
};

const assetExample = {
  // 05§19 "Asset" (sha256 expanded to a real 64-hex digest)
  schema: 'kino.asset',
  version: 1,
  id: 'asset_01',
  captureId: 'cap_0042',
  role: 'wiggle-preview',
  mime: 'image/webp',
  width: 1280,
  height: 960,
  bytes: 412032,
  sha256: 'c'.repeat(64),
  status: 'ready',
};

const firmwareManifestExample = {
  // 04§12 firmware manifest (sha256 digests expanded)
  schema: 'kino.firmware-manifest',
  version: 1,
  release: '0.6.1',
  protocolMin: 1,
  protocolMax: 1,
  compatibleHardware: ['D4-V1'],
  targets: {
    main: { file: 'p4-app.bin', sha256: 'a'.repeat(64) },
    cameraNode: { file: 'xiao-app.bin', sha256: 'b'.repeat(64) },
  },
  updateOrder: ['cameraNode', 'main'],
};

// ---------------------------------------------------------------------------
// One `it` per schema, parsing the exact spec example
// ---------------------------------------------------------------------------

describe('kino.device-info', () => {
  it('parses the spec example device (05§19)', () => {
    const out = parseVersioned(deviceInfo, deviceInfoExample);
    expect(out.id).toBe('dev_01');
    expect(out.serial).toBe('KD4-00001');
    expect(out.hardwareRevision).toBe('D4-V1');
    expect(out.name).toBe('House Camera');
  });

  it('accepts a device with no user-assigned name', () => {
    const { name: _name, ...unnamed } = deviceInfoExample;
    expect(parseVersioned(deviceInfo, unnamed).name).toBeUndefined();
  });
});

describe('kino.device-capabilities', () => {
  it('parses the spec example capabilities (05§19)', () => {
    const out = parseVersioned(deviceCapabilities, capabilitiesExample);
    expect(out.cameraCount).toBe(4);
    expect(out.features.wiggle).toBe(true);
    expect(out.syncMethod).toBe('vsync-assisted');
  });

  it('parses the 01§2 D4 V1 capability report without a fixed camera count', () => {
    const out = parseVersioned(deviceCapabilities, {
      schema: 'kino.device-capabilities',
      version: 1,
      product: 'KINO D4',
      hardwareRevision: 'D4-V1',
      cameraCount: 4,
      cameraSensor: 'OV3660',
      maxResolution: '2048x1536',
      syncMethod: 'vsync-assisted',
      cameraTransport: 'uart',
      storage: ['microsd'],
      network: ['wifi'],
      display: true,
      speaker: true,
    });
    expect(out.cameraCount).toBe(4);
    expect(out.maxResolution).toBe('2048x1536');
  });

  it('accepts a future device reporting a different camera count and sync method (01§2)', () => {
    const out = parseVersioned(deviceCapabilities, {
      schema: 'kino.device-capabilities',
      version: 1,
      cameraCount: 12,
      cameraSensor: 'IMX999',
      maxResolution: '4056x3040',
      syncMethod: 'hardware',
      cameraTransport: 'mipi',
      features: { wiggle: true, burst: true },
    });
    expect(out.cameraCount).toBe(12);
    expect(out.syncMethod).toBe('hardware');
  });

  it('tolerates unknown future capability fields (07§14)', () => {
    const doc = {
      schema: 'kino.device-capabilities',
      version: 1,
      cameraCount: 4,
      features: { wiggle: true, futureThing: true },
      limits: { maxResolution: '2048x1536' },
      someFutureTopLevelField: 'x',
    };
    expect(parseVersioned(deviceCapabilities, doc).cameraCount).toBe(4);
  });

  it('tolerates non-boolean values inside features (07§14)', () => {
    const out = parseVersioned(deviceCapabilities, {
      schema: 'kino.device-capabilities',
      version: 1,
      cameraCount: 4,
      features: { wiggle: true, videoModes: ['1080p30', '720p60'], maxBurst: 8 },
    });
    expect(out.features.wiggle).toBe(true);
    expect(out.features.maxBurst).toBe(8);
  });

  it('tolerates unknown fields inside nested capability objects (07§14)', () => {
    const out = parseVersioned(deviceCapabilities, {
      schema: 'kino.device-capabilities',
      version: 1,
      cameraCount: 4,
      limits: { maxResolution: '2048x1536', maxFutureThing: 3 },
    });
    expect(out.limits?.maxFutureThing).toBe(3);
  });

  it('still rejects a document that is missing cameraCount', () => {
    expect(() =>
      parseVersioned(deviceCapabilities, { schema: 'kino.device-capabilities', version: 1 }),
    ).toThrow();
  });
});

describe('kino.device-config', () => {
  it('parses a config shaped like the wire envelope (02§28, KinoConfig)', () => {
    const out = parseVersioned(deviceConfig, deviceConfigExample);
    expect(out.revision).toBe(7);
    expect(out.config.mode).toBe('wiggle');
    expect(out.config.wiggle).toMatchObject({ resolution: '1600x1200', flash: true });
    expect(out.config.body).toMatchObject({ brightness: 7 });
    expect(out.config.roll).toBeUndefined();
    expect(out.config.network).toBeUndefined();
  });

  it('preserves section fields and sections it does not model (04§8)', () => {
    const out = parseVersioned(deviceConfig, {
      ...deviceConfigExample,
      revision: 12,
      config: {
        ...deviceConfigExample.config,
        wiggle: { fps: 10, direction: 'ltr', loop: 'bounce', jpegQuality: 86 },
        network: { apiBase: 'https://kino.acronym.sk' },
        roll: { credentials: { deviceId: 'dev_01', serverUrl: 'https://kino.acronym.sk', hasDeviceToken: true } },
        future: { added: 'by later firmware' },
      },
    });
    expect(out.config.wiggle).toEqual({ fps: 10, direction: 'ltr', loop: 'bounce', jpegQuality: 86 });
    expect(out.config.network).toEqual({ apiBase: 'https://kino.acronym.sk' });
    expect(out.config.roll).toMatchObject({ credentials: { hasDeviceToken: true } });
    expect((out.config as Record<string, unknown>).future).toEqual({ added: 'by later firmware' });
  });

  it('carries shoot.attachedLight as a boolean and keeps the other shoot keys', () => {
    const withLight = {
      ...deviceConfigExample,
      config: { ...deviceConfigExample.config, shoot: { ...deviceConfigExample.config.shoot, attachedLight: true, finder: 'one' } },
    };
    const out = parseVersioned(deviceConfig, withLight);
    expect(out.config.shoot).toMatchObject({ attachedLight: true, finder: 'one', volume: 6 });
    const wrong = {
      ...deviceConfigExample,
      config: { ...deviceConfigExample.config, shoot: { ...deviceConfigExample.config.shoot, attachedLight: 'on' } },
    };
    expect(() => parseVersioned(deviceConfig, wrong)).toThrow();
  });

  it('rejects a body missing one of the four sections, or with a section that is not an object', () => {
    const { body: _body, ...withoutBody } = deviceConfigExample.config;
    expect(() => parseVersioned(deviceConfig, { ...deviceConfigExample, config: withoutBody })).toThrow();
    expect(() =>
      parseVersioned(deviceConfig, { ...deviceConfigExample, config: { ...deviceConfigExample.config, wiggle: 'auto' } }),
    ).toThrow();
  });

  it('no longer expects the top-level resolution/flash that never existed on the wire', () => {
    expect(() =>
      parseVersioned(deviceConfig, {
        schema: 'kino.device-config',
        version: 1,
        revision: 1,
        config: { mode: 'wiggle', resolution: '1600x1200', flash: 'auto' },
      }),
    ).toThrow();
  });
});

describe('kino.roll', () => {
  it('parses the spec example roll (05§19)', () => {
    const out = parseVersioned(roll, rollExample);
    expect(out.slug).toBe('7F3K9Q');
    expect(out.status).toBe('live');
    expect(out.privacy).toBe('unlisted');
    expect(out.downloadsEnabled).toBe(true);
  });

  it('accepts every roll state from 03§22', () => {
    for (const status of ROLL_STATUSES) {
      expect(parseVersioned(roll, { ...rollExample, status }).status).toBe(status);
    }
  });

  it('rejects an unknown roll state', () => {
    expect(() => parseVersioned(roll, { ...rollExample, status: 'exploded' })).toThrow();
  });

  it('accepts a PIN-protected roll and refuses a privacy mode nothing can write', () => {
    expect(parseVersioned(roll, { ...rollExample, privacy: 'pin' }).privacy).toBe('pin');
    // 03§9 defers public rolls; the API has no code path that writes this.
    expect(() => parseVersioned(roll, { ...rollExample, privacy: 'public' })).toThrow();
  });
});

describe('kino.capture', () => {
  it('parses the spec example capture with null effective exposure skew (05§19, 04§13)', () => {
    const out = parseVersioned(capture, captureExample);
    expect(out.timing?.effectiveExposureSkewUs).toBeNull();
    expect(out.timing?.gpioTriggerSkewUs).toBe(140);
    expect(out.timing?.vsyncPhaseSkewUs).toBe(1200);
  });

  it('carries an unavailableReason when timing is not measurable (04§13)', () => {
    const out = parseVersioned(capture, {
      ...captureExample,
      timing: {
        gpioTriggerSkewUs: null,
        vsyncPhaseSkewUs: null,
        effectiveExposureSkewUs: null,
        unavailableReason: 'firmware does not report VSYNC telemetry',
      },
    });
    expect(out.timing?.unavailableReason).toBe('firmware does not report VSYNC telemetry');
    expect(out.timing?.gpioTriggerSkewUs).toBeNull();
  });

  it('omits timing entirely when the device reported none', () => {
    const { timing: _timing, ...noTiming } = captureExample;
    expect(parseVersioned(capture, noTiming).timing).toBeUndefined();
  });

  it('rejects a partial timing block — missing data must be null, not absent (04§13)', () => {
    // The locked rule is "null + reason, never fabricate". Omitting a key is not
    // an allowed substitute for null: absent reads as "no such concept", null
    // reads as "measured, unavailable". A timing block must carry all three.
    expect(() =>
      parseVersioned(capture, { ...captureExample, timing: { gpioTriggerSkewUs: 140 } }),
    ).toThrow();
    expect(() =>
      parseVersioned(capture, {
        ...captureExample,
        timing: { gpioTriggerSkewUs: 140, vsyncPhaseSkewUs: 1200 },
      }),
    ).toThrow();
    expect(() =>
      parseVersioned(capture, {
        ...captureExample,
        timing: { unavailableReason: 'no telemetry' },
      }),
    ).toThrow();
  });

  it('keeps unknown future keys inside a timing block (07§14)', () => {
    const out = parseVersioned(capture, {
      ...captureExample,
      timing: { ...captureExample.timing, shutterOpenSkewUs: 7 },
    });
    expect(out.timing?.shutterOpenSkewUs).toBe(7);
  });

  it('does not hard-code a 4-frame media model (03§12)', () => {
    expect(parseVersioned(capture, { ...captureExample, mode: 'single', frameCount: 1 }).frameCount).toBe(1);
    expect(parseVersioned(capture, { ...captureExample, frameCount: 12 }).frameCount).toBe(12);
  });

  it('rejects a non-positive or fractional frameCount', () => {
    expect(() => parseVersioned(capture, { ...captureExample, frameCount: 0 })).toThrow();
    expect(() => parseVersioned(capture, { ...captureExample, frameCount: 2.5 })).toThrow();
  });

  it('rejects a malformed resolution', () => {
    expect(() => parseVersioned(capture, { ...captureExample, resolution: '1600*1200' })).toThrow();
  });

  it('accepts every capture state from 05§8', () => {
    for (const status of CAPTURE_STATUSES) {
      expect(parseVersioned(capture, { ...captureExample, status }).status).toBe(status);
    }
  });

  it('defaults visible to true when the field is absent', () => {
    const { visible: _visible, ...noVisible } = captureExample;
    const out = parseVersioned(capture, noVisible);
    const visible: boolean = out.visible;
    expect(visible).toBe(true);
  });

  it('accepts a capture not yet assigned to a roll', () => {
    expect(parseVersioned(capture, { ...captureExample, rollId: null }).rollId).toBeNull();
  });
});

describe('kino.asset', () => {
  it('parses the spec example asset (05§19)', () => {
    const out = parseVersioned(asset, assetExample);
    expect(out.role).toBe('wiggle-preview');
    expect(out.bytes).toBe(412032);
    expect(out.mime).toBe('image/webp');
  });

  it('accepts every asset role from 05§19', () => {
    for (const role of ASSET_ROLES) {
      expect(parseVersioned(asset, { ...assetExample, role }).role).toBe(role);
    }
  });

  it('rejects an unknown asset role', () => {
    expect(() => parseVersioned(asset, { ...assetExample, role: 'hologram' })).toThrow();
  });

  it('rejects a sha256 that is not a 64-char lowercase hex digest', () => {
    expect(() => parseVersioned(asset, { ...assetExample, sha256: 'abc' })).toThrow();
    expect(() => parseVersioned(asset, { ...assetExample, sha256: 'C'.repeat(64) })).toThrow();
  });

  it('rejects an asset state nothing writes', () => {
    // The stale column comment's names, refused on purpose.
    expect(() => parseVersioned(asset, { ...assetExample, status: 'uploading' })).toThrow();
    expect(() => parseVersioned(asset, { ...assetExample, status: 'failed' })).toThrow();
  });

  it('accepts a per-camera derived row and a capture-level one', () => {
    // `thumb` holds a capture-level row at null plus one per camera; the camera
    // number is 1-based and may be sparse (D23).
    const perCamera = parseVersioned(asset, { ...assetExample, role: 'thumb', frameIndex: 3 });
    expect(perCamera.frameIndex).toBe(3);
    expect(parseVersioned(asset, { ...assetExample, frameIndex: null }).frameIndex).toBeNull();
    expect(parseVersioned(asset, assetExample).frameIndex).toBeUndefined();
  });

  it('rejects a frame index that is not a camera number', () => {
    // 0 is not a camera; the slots are 1-based.
    expect(() => parseVersioned(asset, { ...assetExample, frameIndex: 0 })).toThrow();
    expect(() => parseVersioned(asset, { ...assetExample, frameIndex: 1.5 })).toThrow();
  });

  it('accepts a non-image asset with no pixel dimensions', () => {
    const { width: _w, height: _h, ...metadataAsset } = assetExample;
    const out = parseVersioned(asset, { ...metadataAsset, role: 'metadata', mime: 'application/json' });
    expect(out.width).toBeUndefined();
  });
});

describe('kino.firmware-manifest', () => {
  it('parses the firmware manifest example (04§12)', () => {
    const out = parseVersioned(firmwareManifest, firmwareManifestExample);
    expect(out.release).toBe('0.6.1');
    expect(out.targets.main?.file).toBe('p4-app.bin');
    expect(out.updateOrder).toEqual(['cameraNode', 'main']);
  });

  it('parses the catalog manifest example with channel and per-target versions (05§19)', () => {
    const out = parseVersioned(firmwareManifest, {
      schema: 'kino.firmware-manifest',
      version: 1,
      release: '0.6.1',
      channel: 'stable',
      compatibleHardware: ['D4-V1'],
      protocolMin: 1,
      protocolMax: 1,
      targets: {
        main: { version: '0.6.1', file: 'p4-app.bin', sha256: 'a'.repeat(64) },
        cameraNode: { version: '0.6.1', file: 'xiao-app.bin', sha256: 'b'.repeat(64) },
      },
    });
    expect(out.targets.cameraNode?.version).toBe('0.6.1');
    expect(out.updateOrder).toBeUndefined();
  });

  it('accepts an unknown future target name (targets is an open record)', () => {
    const out = parseVersioned(firmwareManifest, {
      ...firmwareManifestExample,
      targets: {
        ...firmwareManifestExample.targets,
        coprocessor: { file: 'copro.bin', sha256: 'd'.repeat(64) },
      },
      updateOrder: ['coprocessor', 'cameraNode', 'main'],
    });
    expect(out.targets.coprocessor?.file).toBe('copro.bin');
  });

  it('rejects a target with a malformed sha256', () => {
    expect(() =>
      parseVersioned(firmwareManifest, {
        ...firmwareManifestExample,
        targets: { main: { file: 'p4-app.bin', sha256: 'not-a-digest' } },
        updateOrder: ['main'],
      }),
    ).toThrow();
  });

  it('rejects an updateOrder entry that is not a target of this manifest', () => {
    // A typo here would otherwise parse clean and make the flasher silently
    // skip a node — the worst failure mode for an OTA.
    expect(() =>
      parseVersioned(firmwareManifest, {
        ...firmwareManifestExample,
        updateOrder: ['cameraNod', 'main'],
      }),
    // ZodError.message is the JSON-serialised issue list, so the quotes around
    // the offending name arrive escaped — match around them.
    ).toThrow(/updateOrder entry .*cameraNod.* is not one of this manifest's targets/);
  });

  it('accepts an updateOrder that pins only a subset of the targets', () => {
    // Subset is legal: the manifest may fix the order of what matters and leave
    // the remaining targets to Studio.
    const out = parseVersioned(firmwareManifest, {
      ...firmwareManifestExample,
      updateOrder: ['cameraNode'],
    });
    expect(out.updateOrder).toEqual(['cameraNode']);
    expect(Object.keys(out.targets)).toEqual(['main', 'cameraNode']);
  });
});

// ---------------------------------------------------------------------------
// Migration fixtures — one per schema. At v1 `migrations` is `{}` and a v1
// document migrates to itself; the fixture asserts the wiring exists so a
// future v2 has a proven path (01§3, 05§20).
// ---------------------------------------------------------------------------

const migrationFixtures: Array<[string, SchemaDef<{ schema: string; version: number }>, unknown]> = [
  ['kino.device-info', deviceInfo, deviceInfoExample],
  ['kino.device-capabilities', deviceCapabilities, capabilitiesExample],
  ['kino.device-config', deviceConfig, deviceConfigExample],
  ['kino.roll', roll, rollExample],
  ['kino.capture', capture, captureExample],
  ['kino.asset', asset, assetExample],
  ['kino.firmware-manifest', firmwareManifest, firmwareManifestExample],
];

describe('migration wiring', () => {
  for (const [name, def, example] of migrationFixtures) {
    it(`${name} is registered at version 1 with a migration table`, () => {
      expect(def.schema).toBe(name);
      expect(def.version).toBe(1);
      expect(def.migrations).toEqual({});
    });

    it(`${name} accepts a version 1 document through parseVersioned`, () => {
      const out = parseVersioned(def, example);
      expect(out.schema).toBe(name);
      expect(out.version).toBe(1);
    });

    it(`${name} rejects a document from a newer schema version`, () => {
      expect(() =>
        parseVersioned(def, { ...(example as Record<string, unknown>), version: 2 }),
      ).toThrow(SchemaTooNewError);
    });

    it(`${name} rejects a document carrying a different schema name`, () => {
      expect(() =>
        parseVersioned(def, { ...(example as Record<string, unknown>), schema: 'kino.something-else' }),
      ).toThrow();
    });
  }
});

// ---------------------------------------------------------------------------
// Unknown-future-field tolerance across portable documents (07§14)
// ---------------------------------------------------------------------------

describe('unknown future fields on portable documents (07§14)', () => {
  for (const [name, def, example] of migrationFixtures) {
    it(`${name} keeps parsing when a future field is added`, () => {
      const out = parseVersioned(def, {
        ...(example as Record<string, unknown>),
        someFutureTopLevelField: { added: 'in a later release' },
      });
      expect(out.version).toBe(1);
    });

    it(`${name} preserves the unknown field on the parsed output`, () => {
      // Parsing must not be the only thing that survives: a `.strip()`
      // regression would silently drop the field, and Studio would then erase
      // it on the next read-modify-write round trip.
      const future = { added: 'in a later release', nested: { deep: [1, 2, 3] } };
      const out = parseVersioned(def, {
        ...(example as Record<string, unknown>),
        someFutureTopLevelField: future,
      });
      expect((out as Record<string, unknown>).someFutureTopLevelField).toEqual(future);
    });
  }
});
