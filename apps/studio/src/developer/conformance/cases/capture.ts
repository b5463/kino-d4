// The shutter over the wire, and the timing test.

import { KinoCommandError, KinoUnsupportedError } from '@kino/kdp';
import type { Case } from '../shared';
import { ShapeError, expectKeys } from '../shared';

export const captureCases: Case[] = [
  {
    /*
     * The shutter, over the wire. This is the product's one indispensable
     * command and the only case here that leaves a photograph behind, which
     * is why it is `active` - a passive conformance run must never fill
     * someone's card.
     */
    name: 'CAMERA_CAPTURE',
    active: true,
    run: async (dev, ctx) => {
      if (ctx.gallery !== true) return 'skipped — no capture pipeline in this firmware';
      /*
       * Wait for the pipeline to be idle before asking.
       *
       * CAMERA_SOAK_TEST runs immediately before this case and its captures
       * are still committing when this one fires: on the bench, 0.4.18
       * answered `A capture is already running` where 0.4.17 happened to be
       * slow enough to pass. That is the suite racing itself, not a device
       * defect, and a bench tool that reports red for its own ordering
       * teaches people to ignore red. One retry after a real settle, because
       * a SECOND refusal is worth reporting: it means something is holding
       * the pipeline that no case in this run started.
       */
      let r;
      try {
        r = await dev.captureNow();
      } catch (err) {
        if (!(err instanceof KinoCommandError) || err.code !== 'BUSY') throw err;
        await new Promise((res) => setTimeout(res, 4000));
        r = await dev.captureNow();
      }
      expectKeys(r, ['ok', 'schema', 'id', 'captureUuid', 'mode', 'frameCount', 'status', 'timing'], 'CAPTURE');
      if (r.schema !== 'kino.capture') throw new ShapeError(`CAPTURE: schema ${r.schema}`);
      if (r.frameCount < 1) throw new ShapeError('CAPTURE: reported ok with no frames');
      if (r.status !== 'complete' && r.status !== 'partial') {
        throw new ShapeError(`CAPTURE: status ${r.status}`);
      }
      /*
       * The three skews must be null, and this is the case worth keeping
       * strict. A body that starts reporting a number here has either grown
       * exposure timing hardware or started guessing, and only one of those
       * is allowed to happen quietly. Dispatch spread is reported under its
       * own name precisely so it can never be mistaken for one of them.
       */
      for (const k of ['gpioTriggerSkewUs', 'vsyncPhaseSkewUs', 'effectiveExposureSkewUs'] as const) {
        if (r.timing[k] !== null) throw new ShapeError(`CAPTURE: ${k} is not null on a body that cannot measure it`);
      }
      if (!r.timing.unavailableReason) throw new ShapeError('CAPTURE: null skews with no reason given');
      // The gallery id, not the capture UUID. The cases below feed this to
      // MEDIA_INFO / MEDIA_THUMB / MEDIA_READ, which address captures by id;
      // seeding the UUID made every one of them report "empty card" against a
      // capture that had just been written.
      ctx.captureId = r.id;
      return `${r.id} · ${r.frameCount} frame(s) · ${r.status} · ${r.totalMs} ms · spread ${r.timing.dispatchSpreadUs} us`;
    },
  },
  {
    /*
     * timing-test, both ways round, in one case.
     *
     * A body that cannot measure exposure must refuse the request, not answer
     * it — and a capture is the wrong outcome too: timing-test is not a
     * request for a photograph. A body that *can* measure has to return the
     * whole TimingResult, which is what the deleted duplicate of this case
     * asserted unconditionally. Both assertions cannot hold on one firmware,
     * so which one applies is decided by the capability the device reports,
     * exactly like the bench cases above.
     */
    name: 'CAMERA_CAPTURE timing-test',
    active: false,
    run: async (dev, ctx) => {
      if (ctx.gallery !== true) return 'skipped — no capture pipeline in this firmware';
      const caps = await dev.getCapabilities();
      if (caps.capabilities.vsyncTelemetry === true) {
        /* A spread across four cameras cannot be measured with three. A body
         * that advertises vsyncTelemetry and has a channel unpopulated
         * refuses the request, which is correct of it and not a protocol
         * failure — so this skips and says which channels answered. A body
         * that reports vsyncTelemetry: false takes the refusal branch below
         * whatever is fitted. */
        if (ctx.onlineCams !== undefined && ctx.onlineCams.length !== 4) {
          return `skipped — needs 4 cameras, ${ctx.onlineCams.length} fitted (${ctx.onlineCams.join(', ') || 'none'})`;
        }
        const r = await dev.timingTest();
        expectKeys(r, ['cams', 'gpioSpreadUs', 'vsyncSpreadUs', 'exposureSpreadUs', 'vsyncMeasured'], 'TIMING');
        if (!Array.isArray(r.cams) || r.cams.length !== 4) throw new ShapeError('TIMING: needs 4 cameras');
        expectKeys(r.cams[0], ['cam', 'gpioUs', 'vsyncPhaseUs', 'exposureUs'], 'TIMING.cams[0]');
        if (!r.vsyncMeasured) {
          throw new ShapeError('TIMING: vsyncMeasured false on a body advertising vsyncTelemetry: true');
        }
        return `measured — gpio ${r.gpioSpreadUs} µs · vsync ${(r.vsyncSpreadUs / 1000).toFixed(2)} ms`;
      }
      try {
        await dev.timingTest();
      } catch (err) {
        if (err instanceof KinoCommandError || err instanceof KinoUnsupportedError) {
          return `refused — ${err.message.slice(0, 60)}`;
        }
        throw err;
      }
      throw new ShapeError('timing-test answered on a body advertising vsyncTelemetry: false');
    },
  },
];
