// Which Studio opens for an address: the simple shell unless the person
// asked for the full one. The address beats the remembered switch.
import { describe, expect, it } from 'vitest';
import { chooseShell, wantsService, withoutShellParams } from '../src/app/shell';

describe('the shell for an address', () => {
  it('opens the simple shell on a plain visit', () => {
    expect(chooseShell('/studio/', '', null)).toBe('customer');
    expect(chooseShell('/', '', null)).toBe('customer');
    expect(chooseShell('/studio/', '?twinWs=ws://localhost:8787', null)).toBe('customer');
  });

  it('opens the full Studio at ?dev=1 without a remembered switch', () => {
    expect(chooseShell('/studio/', '?dev=1', null)).toBe('engineering');
    expect(chooseShell('/studio/', '?dev', null)).toBe('engineering');
    expect(chooseShell('/studio/', '?dev=true', null)).toBe('engineering');
  });

  it('opens the full Studio when Developer mode was switched on in this browser', () => {
    expect(chooseShell('/studio/', '', 'engineering')).toBe('engineering');
    expect(chooseShell('/studio/', '', 'customer')).toBe('customer');
    expect(chooseShell('/studio/', '', 'anything else')).toBe('customer');
  });

  it('lets the address override the remembered switch for one visit', () => {
    expect(chooseShell('/studio/', '?dev=0', 'engineering')).toBe('customer');
    expect(chooseShell('/studio/', '?customer=1', 'engineering')).toBe('customer');
    expect(chooseShell('/studio/', '?dev=1', 'customer')).toBe('engineering');
  });

  it('keeps every Service address working, whatever else is set', () => {
    for (const [path, search] of [
      ['/studio/service', ''],
      ['/studio/service/', ''],
      ['/studio/legacy', ''],
      ['/studio/', '?service=1'],
      ['/studio/', '?legacy=1'],
      ['/studio/', '?service=1&customer=1'],
      ['/studio/', '?service=1&dev=0'],
    ] as const) {
      expect(wantsService(path, search), `${path}${search}`).toBe(true);
      expect(chooseShell(path, search, null), `${path}${search}`).toBe('service');
      expect(chooseShell(path, search, 'customer'), `${path}${search}`).toBe('service');
    }
    expect(wantsService('/studio/', '')).toBe(false);
  });

  it('drops the shell parameters and keeps the rest when the switch reloads the page', () => {
    expect(withoutShellParams('http://localhost:4400/studio/?dev=1&twinWs=ws%3A%2F%2Flocalhost%3A8787#x')).toBe(
      'http://localhost:4400/studio/?twinWs=ws%3A%2F%2Flocalhost%3A8787#x',
    );
    expect(withoutShellParams('http://localhost:4400/studio/?customer=1')).toBe('http://localhost:4400/studio/');
  });
});
