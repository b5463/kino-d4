import { describe, expect, it } from 'vitest';
import { addressGroupKey, addressKey } from '../src/net/addressKey';
import { TokenMissCache } from '../src/auth/tokenMissCache';
import { guestMissKey, guestSweepKey } from '../src/auth/slugGuard';
import { pinAddressAttemptKey, pinGroupAttemptKey } from '../src/auth/pinLockout';
import { StreamRegistry } from '../src/events/streams';

describe('addressKey', () => {
  it('returns an IPv4 address unchanged', () => {
    expect(addressKey('203.0.113.7')).toBe('203.0.113.7');
    expect(addressKey('10.0.0.1')).toBe('10.0.0.1');
  });

  it('returns an IPv4-mapped IPv6 address as the IPv4 address', () => {
    expect(addressKey('::ffff:203.0.113.7')).toBe('203.0.113.7');
    expect(addressKey('::FFFF:203.0.113.7')).toBe('203.0.113.7');
    expect(addressKey('::ffff:cb00:7107')).toBe('203.0.113.7');
    expect(addressKey('0:0:0:0:0:ffff:cb00:7107')).toBe('203.0.113.7');
  });

  it('returns an IPv6 address as its /64, lower case, without leading zeros', () => {
    expect(addressKey('2001:db8:1:2:3:4:5:6')).toBe('2001:db8:1:2::/64');
    expect(addressKey('2001:0DB8:0001:0002:aaaa:bbbb:cccc:dddd')).toBe('2001:db8:1:2::/64');
    expect(addressKey('2001:db8:1:2::')).toBe('2001:db8:1:2::/64');
    expect(addressKey('2001:db8:1:2::9')).toBe('2001:db8:1:2::/64');
  });

  it('expands a compressed address before cutting it', () => {
    expect(addressKey('2001:db8::1')).toBe('2001:db8:0:0::/64');
    expect(addressKey('::1')).toBe('0:0:0:0::/64');
    expect(addressKey('::')).toBe('0:0:0:0::/64');
    expect(addressKey('2001:db8:1::2:3:4:5')).toBe('2001:db8:1:0::/64');
    expect(addressKey('64:ff9b::192.0.2.1')).toBe('64:ff9b:0:0::/64');
  });

  it('gives two hosts of one /64 the same key and the next /64 another', () => {
    expect(addressKey('2001:db8:1:2::1')).toBe(addressKey('2001:db8:1:2:ffff:ffff:ffff:ffff'));
    expect(addressKey('2001:db8:1:3::1')).not.toBe(addressKey('2001:db8:1:2::1'));
  });

  it('drops a zone id', () => {
    expect(addressKey('fe80::1%eth0')).toBe('fe80:0:0:0::/64');
    expect(addressKey('fe80::abcd%12')).toBe('fe80:0:0:0::/64');
  });

  it('returns anything that is not an address as it came', () => {
    for (const raw of ['', 'unknown', 'not an ip', '1.2.3', '1.2.3.4.5', '2001:db8', ':::', '12345::1', '1::2::3', 'g::1']) {
      expect(addressKey(raw)).toBe(raw);
    }
  });

  it('is what the address-keyed counters and the stream cap key on', () => {
    expect(guestSweepKey('2001:db8:1:2::1')).toBe(guestSweepKey('2001:db8:1:2::2'));
    expect(guestMissKey('::ffff:10.1.2.3', 'ABC234')).toBe(guestMissKey('10.1.2.3', 'ABC234'));
    expect(pinAddressAttemptKey('rol_x', '2001:db8:1:2::1')).toBe(
      pinAddressAttemptKey('rol_x', '2001:db8:1:2::2'),
    );

    const registry = new StreamRegistry({ perIp: 1, perRoll: 10, perProcess: 40 });
    const open = (ip: string): (() => void) | null =>
      registry.admit({ ip, rollId: 'roll-1', audience: 'guest', close: () => {} });
    expect(open('2001:db8:1:2::1')).not.toBeNull();
    expect(open('2001:db8:1:2::2')).toBeNull(); // same /64
    expect(open('2001:db8:1:3::1')).not.toBeNull();
  });
});

describe('addressGroupKey', () => {
  it('returns an IPv4 address, plain or mapped, as the address itself', () => {
    expect(addressGroupKey('203.0.113.7')).toBe('203.0.113.7');
    expect(addressGroupKey('::ffff:203.0.113.7')).toBe('203.0.113.7');
    expect(addressGroupKey('::ffff:cb00:7107')).toBe('203.0.113.7');
    expect(addressGroupKey('203.0.113.7')).toBe(addressKey('203.0.113.7'));
  });

  it('returns an IPv6 address as its /48, lower case, without leading zeros', () => {
    expect(addressGroupKey('2001:db8:1:2:3:4:5:6')).toBe('2001:db8:1::/48');
    expect(addressGroupKey('2001:0DB8:00AB:0002::9')).toBe('2001:db8:ab::/48');
    expect(addressGroupKey('2001:db8::1')).toBe('2001:db8:0::/48');
    expect(addressGroupKey('::1')).toBe('0:0:0::/48');
    expect(addressGroupKey('fe80::1%eth0')).toBe('fe80:0:0::/48');
  });

  it('gives every /64 of one /48 the same group and the next /48 another', () => {
    expect(addressGroupKey('2001:db8:1:2::1')).toBe(addressGroupKey('2001:db8:1:ffff::1'));
    expect(addressKey('2001:db8:1:2::1')).not.toBe(addressKey('2001:db8:1:ffff::1'));
    expect(addressGroupKey('2001:db8:2:2::1')).not.toBe(addressGroupKey('2001:db8:1:2::1'));
    expect(pinGroupAttemptKey('rol_x', '2001:db8:1:2::1')).toBe(
      pinGroupAttemptKey('rol_x', '2001:db8:1:9::7'),
    );
  });

  it('returns anything that is not an address as it came', () => {
    for (const raw of ['', 'unknown', '1.2.3', '2001:db8', '1::2::3']) {
      expect(addressGroupKey(raw)).toBe(raw);
    }
  });
});

describe('TokenMissCache', () => {
  it('remembers a miss until its TTL and not after', () => {
    const cache = new TokenMissCache(30_000, 10);
    cache.add('a', 1_000);
    expect(cache.has('a', 1_001)).toBe(true);
    expect(cache.has('a', 30_999)).toBe(true);
    expect(cache.has('a', 31_000)).toBe(false);
    expect(cache.size).toBe(0);
    expect(cache.has('never-added', 1_001)).toBe(false);
  });

  it('holds at most maxEntries, dropping the oldest', () => {
    const cache = new TokenMissCache(30_000, 3);
    for (const hash of ['a', 'b', 'c', 'd']) cache.add(hash, 1_000);
    expect(cache.size).toBe(3);
    expect(cache.has('a', 1_001)).toBe(false);
    expect(cache.has('d', 1_001)).toBe(true);

    // Adding a hash again makes it the newest.
    cache.add('b', 2_000);
    cache.add('e', 2_000);
    expect(cache.has('b', 2_001)).toBe(true);
    expect(cache.has('c', 2_001)).toBe(false);
  });
});
