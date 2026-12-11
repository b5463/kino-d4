// Studio recognises KINO without a click: which granted port it may open unasked.
import { describe, expect, it } from 'vitest';
import { portToOpenUnasked, retryUnasked, UNASKED_RETRIES } from '../src/customer/useSerialWatch';

const port = (usbVendorId?: number) => ({ getInfo: () => ({ usbVendorId }) });

describe('the port Studio opens unasked', () => {
  it('is the one Espressif port', () => {
    const kino = port(0x303a);
    expect(portToOpenUnasked([port(0xc019), kino])).toBe(kino);
  });

  it('is nothing when the body and its lenses are all plugged in', () => {
    expect(portToOpenUnasked([port(0x303a), port(0x303a)])).toBeNull();
  });

  it('is nothing when no port is granted, or none is Espressif', () => {
    expect(portToOpenUnasked([])).toBeNull();
    expect(portToOpenUnasked([port(0xc019)])).toBeNull();
  });

  it('takes a granted port that reports no USB ids', () => {
    const p = port(undefined);
    expect(portToOpenUnasked([p])).toBe(p);
  });
});

// KD4-D121BC, 2026-12-11: Studio started while the body was still booting,
// the one handshake failed and nothing tried again.
describe('an unasked open that failed', () => {
  it('is tried again while the body may still be starting', () => {
    expect(retryUnasked('error', null, 0)).toBe(true);
    expect(retryUnasked('error', 'hardware', UNASKED_RETRIES - 1)).toBe(true);
  });

  it('stops after the last try, on a protocol mismatch, and once connected', () => {
    expect(retryUnasked('error', null, UNASKED_RETRIES)).toBe(false);
    expect(retryUnasked('error', 'protocol-mismatch', 0)).toBe(false);
    expect(retryUnasked('connected', null, 0)).toBe(false);
    expect(retryUnasked('disconnected', null, 0)).toBe(false);
  });
});
