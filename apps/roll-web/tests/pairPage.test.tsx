// @vitest-environment jsdom

import { act } from 'react';
import { createRoot, type Root } from 'react-dom/client';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { PairError, PairPage, type ApprovePairing } from '../src/pages/PairPage';
import { matchRoute } from '../src/routes';

const reactTestGlobal = globalThis as typeof globalThis & { IS_REACT_ACT_ENVIRONMENT?: boolean };
reactTestGlobal.IS_REACT_ACT_ENVIRONMENT = true;

describe('/pair', () => {
  let container: HTMLDivElement;
  let root: Root;

  beforeEach(() => {
    container = document.createElement('div');
    document.body.append(container);
    root = createRoot(container);
    window.history.replaceState(null, '', '/pair?code=k7m-2xq');
  });

  afterEach(async () => {
    await act(async () => root.unmount());
    container.remove();
    window.history.replaceState(null, '', '/');
  });

  const field = (id: string): HTMLInputElement => {
    const input = container.querySelector<HTMLInputElement>(`#${id}`);
    if (input === null) throw new Error(`no #${id}`);
    return input;
  };

  async function submit(setup: string): Promise<void> {
    field('pair-setup').value = setup;
    const form = container.querySelector('form');
    if (form === null) throw new Error('no form');
    await act(async () => {
      form.dispatchEvent(new Event('submit', { bubbles: true, cancelable: true }));
    });
  }

  it('is a route', () => {
    expect(matchRoute('/pair')).toEqual({ name: 'pair' });
  });

  it('fills the code from the link the camera shows, normalised', async () => {
    await act(async () => root.render(<PairPage approve={vi.fn()} />));
    expect(field('pair-code').value).toBe('K7M2XQ');
  });

  it('approves with the code and the setup code, then names the camera', async () => {
    const approve = vi.fn<ApprovePairing>().mockResolvedValue({ serial: 'KD4-D121BC', product: 'KINO D4' });
    await act(async () => root.render(<PairPage approve={approve} />));
    await submit('the-setup-code');

    expect(approve).toHaveBeenCalledWith('K7M2XQ', 'the-setup-code');
    expect(container.textContent).toContain('KD4-D121BC');
    expect(container.textContent).toContain('START A ROLL');
    // The setup code is in no field and no text once the call is over.
    expect(container.innerHTML).not.toContain('the-setup-code');
  });

  it('says the setup code is wrong on 401, and clears it', async () => {
    const approve = vi.fn<ApprovePairing>().mockRejectedValue(new PairError(401));
    await act(async () => root.render(<PairPage approve={approve} />));
    await submit('wrong');

    expect(container.querySelector('[role="alert"]')?.textContent).toContain('setup code is wrong');
    expect(field('pair-setup').value).toBe('');
  });

  it('says no camera is waiting on 404, and that it is already paired on 409', async () => {
    const approve = vi
      .fn<ApprovePairing>()
      .mockRejectedValueOnce(new PairError(404))
      .mockRejectedValueOnce(new PairError(409));
    await act(async () => root.render(<PairPage approve={approve} />));
    await submit('s');
    expect(container.querySelector('[role="alert"]')?.textContent).toContain('No camera is waiting');
    await submit('s');
    expect(container.querySelector('[role="alert"]')?.textContent).toContain('already paired');
  });

  it('does not call the server without a setup code', async () => {
    const approve = vi.fn<ApprovePairing>();
    await act(async () => root.render(<PairPage approve={approve} />));
    await submit('  ');
    expect(approve).not.toHaveBeenCalled();
  });
});
