// #283 review of the simple shell: a short shot says so in plain words, a
// short set is marked and saved as what it is, a halted update stays on
// offer, the Roll links are labelled, a folder opens from the card root,
// and nothing raw or developer-facing reaches the owner.
import { describe, expect, it } from 'vitest';
import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import type { ReactElement } from 'react';
import type { CameraCaptureResult } from '@kino/kdp';
import { takePhoto } from '../src/pages/Shoot/shutter';
import { takePhotoNote } from '../src/customer/shoot/TakePhoto';
import { cardReadLine, lensesLine, saveOptions, TETHER_FAILED_LINE, tileLensesLine } from '../src/customer/photos/photoGroups';
import { PhotoTile } from '../src/customer/photos/PhotoTile';
import { closeUpdate, updateLine, useUpdateCheckStore } from '../src/customer/kino/useUpdateCheck';
import type { CatalogRelease } from '../src/firmware/catalog';
import { setUpdateState, useUpdateStore } from '../src/state/updateStore';
import { connectCopy, FOLDER_EMPTY_NOTE, folderOpenNote, statusSentence } from '../src/customer/copy';
import { NoKino } from '../src/customer/NoKino';
import { readImportRoot } from '../src/device/localImport';
import { ErrorBoundary, SIMPLE_CRASH_SENTENCE } from '../src/components/ErrorBoundary';
import { signalWord } from '../src/customer/kino/WifiSettings';

const shooter = (result: Partial<CameraCaptureResult>) => ({ captureNow: async () => result });

describe('a shot with a lens missing', () => {
  it('names what was saved and says to take it again, with no inspector', async () => {
    const shot = await takePhoto(shooter({ id: 'WG_0007', status: 'partial', frameCount: 3 }));
    expect(shot.partialFrames).toBe(3);
    const line = takePhotoNote(shot, false);
    expect(line).toBe('Saved with 3 of 4 lenses. Take it again.');
    expect(line).not.toMatch(/inspector/i);
  });

  it('sends the owner to restart KINO when it happens twice in a row', async () => {
    const shot = await takePhoto(shooter({ id: 'WG_0008', status: 'partial', frameCount: 2 }));
    const line = takePhotoNote(shot, true);
    expect(line).toContain('Saved with 2 of 4 lenses.');
    expect(line).toContain('Restart KINO on the KINO page');
  });

  it('leaves a full shot and a failed one as they were', async () => {
    const full = await takePhoto(shooter({ id: 'WG_0009', status: 'complete', frameCount: 4 }));
    expect(full.partialFrames).toBeUndefined();
    expect(takePhotoNote(full, true)).toBe('Saved WG_0009.');
    expect(takePhotoNote({ ok: false, line: 'x' }, false)).toBe("KINO didn't take the photo. Try again.");
  });
});

describe('a set with a lens missing', () => {
  it('is marked "3 of 4 lenses" and a full set is not marked', () => {
    expect(lensesLine(3)).toBe('3 of 4 lenses');
    expect(lensesLine(4)).toBeNull();
    expect(lensesLine(null)).toBeNull();
  });

  it('offers to save the photos it really has', () => {
    expect(saveOptions('quad', false, 3).map((o) => o.label)).toEqual(['One image', 'The three photos']);
    expect(saveOptions('wiggle', false, 1).map((o) => o.label)).toEqual(['GIF', 'The one photo']);
    expect(saveOptions('wiggle', false, 4).map((o) => o.label)).toContain('The four photos');
  });

  const tile = (props: Partial<Parameters<typeof PhotoTile>[0]>) =>
    renderToStaticMarkup(
      createElement(PhotoTile, {
        photo: { id: 'QD_0001', kind: 'quad', ts: null, favorite: false },
        thumbUrl: 'blob:thumb',
        fps: 10,
        loop: 'continuous',
        onOpen: () => undefined,
        ...props,
      }),
    );

  it('marks the tile in the list from the frames on hand', () => {
    expect(tile({ localFrames: ['blob:a', 'blob:b', null, 'blob:d'] })).toContain('3 of 4 lenses');
    expect(tile({ localFrames: ['blob:a', 'blob:b', 'blob:c', 'blob:d'] })).not.toContain('of 4 lenses');
  });

  it('marks the tile from what KINO reported at the shutter before the frames are read', () => {
    expect(tileLensesLine(null, 2)).toBe('2 of 4 lenses');
    expect(tileLensesLine(null, null)).toBeNull();
    // The frames, once read, win over the report.
    expect(tileLensesLine(['a', 'b', 'c', 'd'], 2)).toBeNull();
    expect(tile({})).not.toContain('of 4 lenses');
  });
});

describe('a halted update', () => {
  const release = { release: '0.5.0', compatible: true, channel: 'stable', notes: null } as unknown as CatalogRelease;

  it('stays on offer after Stop for now', () => {
    useUpdateCheckStore.setState({ available: release, check: 'ok', dismissed: false });
    setUpdateState({ halted: true });
    closeUpdate(false);
    expect(useUpdateStore.getState().halted).toBe(false);
    expect(useUpdateCheckStore.getState().available).toBe(release);
    expect(updateLine(useUpdateCheckStore.getState().available, 'ok', '0.4.79')).toBe('KINO 0.5.0 is ready.');
  });

  it('is no longer offered once installed', () => {
    useUpdateCheckStore.setState({ available: release, check: 'ok', dismissed: false });
    closeUpdate(true);
    expect(useUpdateCheckStore.getState().available).toBeNull();
  });
});

/** A directory handle in memory: enough of the File System Access API for readImportRoot. */
type Tree = { [name: string]: Tree | Uint8Array };
function dir(name: string, tree: Tree): FileSystemDirectoryHandle {
  const entries = Object.entries(tree).map(([n, v]) => [
    n,
    v instanceof Uint8Array
      ? { kind: 'file', name: n, getFile: async () => ({ text: async () => '', arrayBuffer: async () => v.buffer }) }
      : dir(n, v),
  ]);
  return {
    kind: 'directory',
    name,
    entries: async function* () {
      yield* entries;
    },
  } as unknown as FileSystemDirectoryHandle;
}
const jpg = () => Uint8Array.from([0xff, 0xd8, 0, 0]);

describe('opening photos from a card or folder', () => {
  it('finds the captures when the card itself is picked', async () => {
    const card = dir('KINO_SD', {
      KINO: { CAPTURES: { WG_0001: { 'C1.JPG': jpg(), 'C2.JPG': jpg() }, QD_0002: { 'C1.JPG': jpg() } } },
      'System Volume Information': {},
    });
    const found = await readImportRoot(card);
    expect(found.map((c) => c.frames.length).sort()).toEqual([1, 2]);
  });

  it('says so when the folder holds no photos, and nothing when the picker was closed', async () => {
    const empty = await readImportRoot(dir('Documents', { notes: {} }));
    expect(folderOpenNote(empty)).toBe(FOLDER_EMPTY_NOTE);
    expect(folderOpenNote(null)).toBeNull();
  });

  const noKino = (onOpenFolder: (() => void) | null, folderNote: string | null = null) =>
    renderToStaticMarkup(createElement(NoKino, { recognised: null, reduced: true, onOpenFolder, folderNote }));

  it('offers the folder only where the browser can open one', () => {
    expect(noKino(() => undefined)).toContain('Open photos from a card or folder.');
    expect(noKino(null)).not.toContain('Open photos from a card or folder.');
    expect(noKino(() => undefined, FOLDER_EMPTY_NOTE)).toContain('No KINO photos in that folder.');
  });

  it('tells a browser without USB to switch, not to plug in', () => {
    expect(connectCopy('disconnected', null, null, false, null).sentence).toBe('Use Chrome or Edge on a computer.');
  });
});

describe('nothing raw reaches the owner', () => {
  it('shows a plain crash page with Reload in the simple shell', () => {
    const boundary = new ErrorBoundary({ what: 'KINO Studio', simple: true, children: null });
    boundary.state = { error: new Error('frames[3] is undefined'), resetKey: undefined };
    const html = renderToStaticMarkup(boundary.render() as ReactElement);
    expect(html).toContain(SIMPLE_CRASH_SENTENCE);
    expect(html).toContain('>Reload</button>');
    expect(html).toContain('class="c-button"');
    expect(html).not.toMatch(/console|frames\[3\]/);
  });

  it('says KINO is not answering after one unanswered read', () => {
    expect(statusSentence('connected', null, 1)).toBe('KINO is not answering. Check the cable. Studio keeps trying.');
    expect(statusSentence('connected', null, 0)).toBeNull();
  });

  it('words card and tether failures without the raw error', () => {
    expect(cardReadLine('MEDIA_LIST: STORAGE_ERROR')).toBe("KINO couldn't read the card. Check the card is in KINO, then open Photos again.");
    expect(cardReadLine('Request 0x30 timed out')).toBe("KINO didn't answer while reading the card. Open Photos again.");
    expect(TETHER_FAILED_LINE).not.toMatch(/:/);
  });

  it('tells a wrong Wi-Fi password apart from a network out of range', () => {
    const base = { state: 'disconnected' as const, ssid: 'loft', ip: null, rssi: null, since: null, internet: false };
    expect(signalWord({ ...base, reason: 'AUTH_FAILED' })).toBe('Wrong password. Add the network again with the right one.');
    expect(signalWord({ ...base, reason: 'NETWORK_NOT_FOUND' })).toBe('Not in range');
    expect(signalWord({ ...base, reason: 'DHCP_TIMEOUT' })).toBe('Not connected');
  });
});
