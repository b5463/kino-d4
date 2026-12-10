// KDP wire types: HELLO. Import through ../types.

/** What Studio offers the device (04 §4): protocol range, nonce, version. */
export interface HelloRequest {
  protocolMin: number;
  protocolMax: number;
  nonce: number;
  client: string | null;
  /**
   * The host's wall clock, so the device can date the pictures it takes.
   *
   * Optional and additive. The D4 has no RTC, no battery-backed clock and no
   * network, so HELLO is the only moment it can learn the date — and a device
   * that is never told keeps saying its timestamps are unset rather than
   * inventing one. Firmware rejects anything outside 2020..2100, which is
   * what a seconds-for-milliseconds mix-up looks like.
   */
  hostEpochMs?: number;
  /** The host's offset from UTC, so the device can write local time. Omitted
   * means the device writes +00:00 rather than guessing a timezone. */
  hostUtcOffsetMin?: number;
}

export interface HelloResponse {
  product: string;
  /** The protocol the device selected out of the offered range. */
  protocol: number;
  /** Echo of the nonce Studio sent, proving this is a live reply. */
  nonce?: number;
  /** Stable identity of the unit. Optional: older firmware omits it. */
  deviceId?: string;
  /**
   * New value on every device boot (04 §17). A different session ID on a
   * reconnect means the device rebooted and any cached state is stale.
   */
  sessionId?: string | number;
  /**
   * What the device's clock is worth right now, in precedence order
   * `host > network > persisted > unset` (`clock.h`).
   *
   * `host` — a host set it this session. `network` — an SNTP answer from the
   * C6 radio; better than a time carried across a power cycle, worse than one
   * a bench operator typed in, and kept distinct because
   * `clock_trustworthy_for_tls()` decides whether a certificate may be
   * validated against it at all. `persisted` — restored across a power cycle
   * and drifting, so it is a lower bound rather than a reading. `unset` — the
   * device has never been told the time and its timestamps are uptime since
   * the epoch. Absent on firmware without a clock at all.
   *
   * A consumer must not collapse `network` into `host` (that claims a person
   * set the time) or into `persisted` (that claims it drifts).
   */
  clockSource?: 'host' | 'network' | 'persisted' | 'unset';
}
