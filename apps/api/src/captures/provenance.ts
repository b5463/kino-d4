/**
 * Capture-time provenance (audit #59). `kino.capture` is passthrough by
 * design — a firmware build may send exposure settings, flash state,
 * firmware versions, a calibration version — and everything beyond the
 * typed surface used to be silently dropped at insert. It lands here
 * instead, alongside the device identity as it was at the shutter press
 * (the devices row can be renamed or re-registered later; this cannot).
 */
const CAPTURE_TYPED_KEYS = new Set([
  'schema',
  'version',
  'id',
  'captureUuid',
  'rollId',
  'deviceId',
  'mode',
  'look',
  'capturedAt',
  'frameCount',
  'resolution',
  'timing',
  'status',
  'visible',
  'assets',
]);

/**
 * How much of the passthrough remainder is kept: 8 KiB of JSON.
 *
 * The remainder is *unvalidated client input* — `kino.capture` is passthrough by
 * design, so whatever the firmware sends beyond the typed surface lands in a
 * jsonb column verbatim. Without a ceiling, one capture-create could store as
 * much of it as the JSON body limit allows, per capture, and every reader of that
 * row (the metadata job, the host dashboard) pays for it afterwards.
 *
 * 8 KiB is generous against the real thing: the fields this exists for — exposure
 * settings, flash state, firmware versions, a calibration block — are a few
 * hundred bytes. Anything past that is not provenance, it is a payload.
 */
const MAX_PROVENANCE_BYTES = 8 * 1024;

export function captureProvenance(
  doc: Record<string, unknown>,
  device: { serial: string; product: string | null; hardwareRevision: string | null },
): Record<string, unknown> {
  const extra: Record<string, unknown> = {};
  for (const [key, value] of Object.entries(doc)) {
    if (!CAPTURE_TYPED_KEYS.has(key)) extra[key] = value;
  }

  const identity = {
    device: { serial: device.serial, product: device.product, hardware: device.hardwareRevision },
  };

  /**
   * Measured on the serialised remainder, because bytes in the column is the
   * thing being bounded, and dropped **whole** rather than trimmed key by key: a
   * half-kept provenance block is a record that looks complete and is not, which
   * is worse than a record that says plainly what it refused. The device identity
   * is never part of the measurement — it is the server's own observation and is
   * kept in every case.
   */
  const size = Buffer.byteLength(JSON.stringify(extra), 'utf8');
  if (size > MAX_PROVENANCE_BYTES) {
    return {
      ...identity,
      extraDropped: { bytes: size, limit: MAX_PROVENANCE_BYTES },
    };
  }

  return { ...identity, ...extra };
}
