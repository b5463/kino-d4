// The workspace on Shoot and in the photo view: the live view's hold, the
// last-shots strip, the wigglegram edit and the hand alignment (#293).
import { describe, expect, it } from 'vitest';
import { holdLive, liveHeld, pauseLive, trackLiveFrame } from '../src/customer/shoot/liveGate';
import { liveLine } from '../src/customer/shoot/LiveView';
import { newestShots } from '../src/customer/shoot/Filmstrip';
import { readNewest } from '../src/device/cardIndex';
import { lensSequence, playingLenses, sequenceIn, toggleLens } from '../src/customer/photos/wiggleEdit';
import { frameOffsets, nudged, signed, startNudges } from '../src/customer/photos/AlignByHand';

const ALL = [true, true, true, true];

describe('the live view lets go of the link for a shot', () => {
  it('is held for exactly as long as the work runs', async () => {
    expect(liveHeld()).toBe(false);
    let during = false;
    await holdLive(async () => {
      during = liveHeld();
    });
    expect(during).toBe(true);
    expect(liveHeld()).toBe(false);
  });

  it('waits for the frame already on the wire', async () => {
    const order: string[] = [];
    let land!: () => void;
    const frame = trackLiveFrame(new Promise<void>((r) => (land = r)).then(() => void order.push('frame')));
    const shot = holdLive(async () => void order.push('shot'));
    land();
    await Promise.all([frame, shot]);
    expect(order).toEqual(['frame', 'shot']);
  });

  it('releases the hold when the shot throws, and a failed frame does not stop the shot', async () => {
    trackLiveFrame(Promise.reject(new Error('timeout'))).catch(() => undefined);
    await expect(holdLive(async () => 'taken')).resolves.toBe('taken');
    await expect(holdLive(async () => Promise.reject(new Error('no')))).rejects.toThrow('no');
    expect(liveHeld()).toBe(false);
  });
});

describe('an open photograph pauses the live view', () => {
  it('until it closes, and a second release changes nothing', () => {
    const release = pauseLive();
    const other = pauseLive();
    expect(liveHeld()).toBe(true);
    release();
    release();
    expect(liveHeld()).toBe(true);
    other();
    expect(liveHeld()).toBe(false);
  });
});

describe('the line on a live view with no picture', () => {
  it('says nothing while frames arrive', () => {
    expect(liveLine(true, false, 0, false)).toBeNull();
    expect(liveLine(true, false, 2, false)).toBeNull();
  });
  it('names the reason, the firmware first', () => {
    expect(liveLine(true, true, 0, false)).toBe('This KINO has no live view. Update KINO.');
    expect(liveLine(false, false, 0, false)).toBe('Live view is off.');
    expect(liveLine(true, false, 0, true)).toBe('KINO is busy.');
    expect(liveLine(true, false, 3, false)).toBe('No live picture from this lens.');
  });
});

describe('the last shots', () => {
  it('are the newest, newest first, and no more than asked', () => {
    const items = [
      { id: 'a', ts: 3 },
      { id: 'b', ts: 9 },
      { id: 'c', ts: null },
      { id: 'd', ts: 5 },
    ];
    expect(newestShots(items, 2).map((i) => i.id)).toEqual(['b', 'd']);
    expect(newestShots(items).map((i) => i.id)).toEqual(['b', 'd', 'a', 'c']);
  });
  it('show an id the card lists twice once', () => {
    expect(newestShots([{ id: 'a', ts: 3 }, { id: 'a', ts: 3 }, { id: 'b', ts: 1 }]).map((i) => i.id)).toEqual(['a', 'b']);
  });
});

describe('the loop a wigglegram plays', () => {
  it('runs one way, or out and back without repeating the ends', () => {
    expect(lensSequence([0, 1, 2, 3], { on: ALL, reverse: false, bounce: false })).toEqual([0, 1, 2, 3]);
    expect(lensSequence([0, 1, 2, 3], { on: ALL, reverse: false, bounce: true })).toEqual([0, 1, 2, 3, 2, 1]);
  });
  it('starts from the right when reversed', () => {
    expect(lensSequence([0, 1, 2, 3], { on: ALL, reverse: true, bounce: true })).toEqual([3, 2, 1, 0, 1, 2]);
  });
  it('skips a lens switched off and a lens with no frame', () => {
    expect(lensSequence([0, 2, 3], { on: [true, true, false, true], reverse: false, bounce: false })).toEqual([0, 3]);
    expect(lensSequence([0, 3], { on: ALL, reverse: false, bounce: true })).toEqual([0, 3]);
  });
  it('never drops below two frames', () => {
    const two = toggleLens([0, 1, 2, 3], toggleLens([0, 1, 2, 3], ALL, 0), 1);
    expect(playingLenses([0, 1, 2, 3], two)).toEqual([2, 3]);
    expect(toggleLens([0, 1, 2, 3], two, 2)).toBe(two);
    expect(playingLenses([0, 1, 2, 3], toggleLens([0, 1, 2, 3], two, 0))).toEqual([0, 2, 3]);
  });
  it('maps to the downloaded frames by lens, not by position', () => {
    // The card held C1, C3, C4: lens 2 has no frame.
    expect(sequenceIn([0, 2, 3, 2], [0, 2, 3])).toEqual([0, 1, 2, 1]);
    expect(sequenceIn([1, 0], [0, null, 3])).toEqual([0]);
  });
});

describe('a nudge by hand', () => {
  it('moves whole pixels and stops at the limit', () => {
    expect(nudged({ x: 0, y: 0, rot: 0 }, 'x', 5)).toEqual({ x: 5, y: 0, rot: 0 });
    expect(nudged({ x: 399, y: 0, rot: 0 }, 'x', 5).x).toBe(400);
    expect(nudged({ x: 0, y: -400, rot: 0 }, 'y', -1).y).toBe(-400);
  });
  it('starts from the alignment on screen, with lens 2 standing still', () => {
    const frames = [{ slot: 'cam1' as const }, { slot: 'cam2' as const }, { slot: 'cam4' as const }];
    const start = [
      { x: 12.4, y: -3, rot: 0.1 },
      { x: 2, y: 1, rot: 0 },
      { x: -20, y: 1, rot: -0.05 },
    ];
    const at = startNudges(frames, start);
    expect(at.cam1).toEqual({ x: 10, y: -4, rot: 0.1 });
    expect(at.cam2).toEqual({ x: 0, y: 0, rot: 0 });
    expect(at.cam3).toEqual({ x: 0, y: 0, rot: 0 });
    expect(at.cam4).toEqual({ x: -22, y: 0, rot: -0.05 });
    expect(startNudges(frames, null).cam1).toEqual({ x: 0, y: 0, rot: 0 });
  });
  it('hands the nudges back in frame order', () => {
    const frames = [{ slot: 'cam4' as const }, { slot: null }, { slot: 'cam1' as const }];
    const nudges = startNudges([], null);
    nudges.cam1 = { x: 3, y: 0, rot: 0 };
    nudges.cam4 = { x: -7, y: 2, rot: 0.05 };
    expect(frameOffsets(frames, nudges)).toEqual([
      { x: -7, y: 2, rot: 0.05 },
      { x: 0, y: 0, rot: 0 },
      { x: 3, y: 0, rot: 0 },
    ]);
  });
  it('turns in hundredths of a degree without drift', () => {
    let at = { x: 0, y: 0, rot: 0 };
    for (let i = 0; i < 3; i++) at = nudged(at, 'rot', 0.05);
    expect(at.rot).toBe(0.15);
    expect(nudged({ x: 0, y: 0, rot: 1.98 }, 'rot', 0.05).rot).toBe(2);
  });
  it('is written with its sign', () => {
    expect(signed(3)).toBe('+3');
    expect(signed(-1)).toBe('-1');
    expect(signed(0)).toBe('0');
    expect(signed(0.1, 2)).toBe('+0.10');
  });
});

describe('the head of the card after a shot', () => {
  const page = (ids: string[]) => ({ total: ids.length, items: ids.map((id, i) => ({ id, ts: 100 - i })) as never, nextCursor: null, hasMore: false });
  it('is read again until the reported shot is listed', async () => {
    const pages = [page(['b', 'a']), page(['b', 'a']), page(['c', 'b', 'a'])];
    let reads = 0;
    const dev = { mediaList: async () => pages[Math.min(reads++, pages.length - 1)]! };
    const items = await readNewest(dev, { limit: 8, want: 'c', waitMs: 0 });
    expect(reads).toBe(3);
    expect(items.map((i) => i.id)).toEqual(['c', 'b', 'a']);
  });
  it('is one read when no shot is waited for, and gives up after its tries', async () => {
    let reads = 0;
    const dev = { mediaList: async () => (reads++, page(['a'])) };
    await readNewest(dev, { limit: 8 });
    expect(reads).toBe(1);
    await readNewest(dev, { limit: 8, want: 'zz', tries: 3, waitMs: 0 });
    expect(reads).toBe(4);
  });
});
