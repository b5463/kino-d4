import { useEffect, useRef, useState } from 'react';
import { saveBlob, type HostApi, type HostExportEstimate } from '../api/hostClient';
import { EXPORT_POLL_LIMIT_MS, exportWording, waitedFor } from '../host/format';

export interface RollExport {
  /** What the ZIP will cost, or null when the server has no estimate route. */
  estimate: HostExportEstimate | null;
  /** A watch is running. Gates Prepare ZIP only; the rest of the page stays live. */
  exporting: boolean;
  /** The line under the button, or null before the first export. */
  exportState: string | null;
  /** When the current wait began, or null when nothing is being waited for. */
  exportSince: number | null;
  exportUrl: string | null;
  exportStopped: boolean;
  exportFailed: boolean;
  /** The ZIP is coming down through the dashboard. */
  saving: boolean;
  startExport: () => Promise<void>;
  stopExportWatch: () => void;
  saveZip: (url: string, slug: string) => void;
}

/**
 * The Download-all panel's state: the size estimate, the export job and the
 * watch on it, and the authenticated download of the finished ZIP.
 */
export function useRollExport({
  api,
  rollId,
  pollMs,
  setError,
  run,
}: {
  api: HostApi;
  rollId: string | undefined;
  pollMs: number;
  setError: (message: string | null) => void;
  /** The dashboard's busy wrapper. Only the download uses it, not the watch. */
  run: (action: () => Promise<void>) => Promise<void>;
}): RollExport {
  /**
   * Which export watch is the current one.
   *
   * The poller is a loop with a sleep in it, so it can outlive both the tree
   * it sets state on and the host's interest in it. Every start takes the next
   * number; "Stop watching" and unmount move the number on, and a loop that no
   * longer holds the current one returns without touching state.
   */
  const exportRunRef = useRef(0);
  useEffect(
    () => () => {
      exportRunRef.current += 1;
    },
    [],
  );
  /** A watch is running. Gates Prepare ZIP only; the rest of the page stays live. */
  const [exporting, setExporting] = useState(false);
  const [exportState, setExportState] = useState<string | null>(null);
  const [exportSince, setExportSince] = useState<number | null>(null);
  const [exportUrl, setExportUrl] = useState<string | null>(null);
  const [saving, setSaving] = useState(false);
  const [estimate, setEstimate] = useState<HostExportEstimate | null>(null);

  // The estimate is one read, at load, so the Download-all panel can say what
  // the button is about to cost before the host presses it.
  useEffect(() => {
    if (rollId === undefined) return;
    let live = true;
    void api
      .exportEstimate(rollId)
      .then((value) => {
        if (live) setEstimate(value);
      })
      // No estimate route on this server: the panel simply says nothing rather
      // than raising an error over a button that still works.
      .catch(() => undefined);
    return () => {
      live = false;
    };
  }, [api, rollId]);

  const [exportStopped, setExportStopped] = useState(false);
  /** A finished-and-failed job, so the line can be an alarm and not a wait. */
  const [exportFailed, setExportFailed] = useState(false);
  /**
   * Not inside `run()`: that held `busy` for the whole watch, up to
   * `EXPORT_POLL_LIMIT_MS`, with Close Roll, the PIN, Clear and every
   * moderation button disabled while a ZIP was built.
   */
  const startExport = async (): Promise<void> => {
    if (rollId === undefined) return;
    exportRunRef.current += 1;
    const watch = exportRunRef.current;
    const current = (): boolean => exportRunRef.current === watch;
    setExporting(true);
    setError(null);
    setExportUrl(null);
    setExportStopped(false);
    setExportFailed(false);
    setExportSince(Date.now());
    setExportState('Asking the server for a ZIP…');
    try {
      await watchExport(rollId, current);
    } catch (caught) {
      if (!current()) return;
      // The request itself failed, so there is no job to describe in the panel.
      setExportSince(null);
      setExportState(null);
      setError(caught instanceof Error ? caught.message : String(caught));
    } finally {
      if (current()) setExporting(false);
    }
  };

  const stopExportWatch = (): void => {
    exportRunRef.current += 1;
    setExporting(false);
    setExportStopped(true);
    setExportSince(null);
  };

  const watchExport = async (rollId: string, live: () => boolean): Promise<void> => {
    const { jobId } = await api.startExport(rollId);
    const startedAt = Date.now();
    for (;;) {
      /**
       * Two ways out that this loop did not have.
       *
       * It was a bare `for(;;)` with a one-second sleep, no cap and no cancel
       * check: a job stuck at `queued` because the worker is down — measured on
       * the dev API, it stayed there for the whole session — polled the API
       * once a second for as long as the tab lived, and every answer called
       * `setExportState` on a tree that may no longer exist.
       */
      if (!live()) return;
      if (Date.now() - startedAt > EXPORT_POLL_LIMIT_MS) {
        setExportSince(null);
        setExportFailed(true);
        setExportState(
          `Given up watching after ${waitedFor(EXPORT_POLL_LIMIT_MS)}. The ZIP may still be building — prepare it again to start watching.`,
        );
        return;
      }
      const current = await api.getExport(rollId, jobId);
      if (!live()) return;
      setExportState(exportWording(current.status));
      if (current.url !== undefined) {
        setExportUrl(current.url);
        setExportSince(null);
        return;
      }
      /**
       * A failed export stops being a wait and says so in the panel it was
       * started from — it does not throw.
       *
       * Throwing put the same sentence in two places at once: the page-wide
       * alert under the header said "The export failed. Try again." while this
       * panel's own line still carried the blue in-progress treatment, a live
       * "Waiting 0 s." and a Stop watching button for a job that had already
       * stopped. One sentence, in the panel with the button that caused it.
       */
      if (current.status === 'failed') {
        setExportSince(null);
        setExportFailed(true);
        return;
      }
      await new Promise((resolve) => setTimeout(resolve, pollMs));
    }
  };

  /**
   * The ZIP, fetched with the host token and handed to the browser as a file.
   *
   * See `HostApi.exportBlob`: in the deployment mode production actually runs,
   * the download URL is an authenticated API route, and the plain `<a download>`
   * this used to be answered 401 with nothing on screen to say so.
   */
  const saveZip = (url: string, slug: string): void => {
    setSaving(true);
    void run(async () => {
      try {
        saveBlob(await api.exportBlob(url), `kino-roll-${slug}.zip`);
      } finally {
        setSaving(false);
      }
    });
  };

  return {
    estimate,
    exporting,
    exportState,
    exportSince,
    exportUrl,
    exportStopped,
    exportFailed,
    saving,
    startExport,
    stopExportWatch,
    saveZip,
  };
}
