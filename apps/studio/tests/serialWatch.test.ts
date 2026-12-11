// Studio recognises KINO without a click: which granted port it may open unasked.
import { describe, expect, it } from 'vitest';
import { portToOpenUnasked } from '../src/customer/useSerialWatch';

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
