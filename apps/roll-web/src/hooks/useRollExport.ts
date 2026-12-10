import { useCallback, useEffect, useRef, useState } from 'react';
import { startDownload, type HostApi, type HostExportEstimate } from '../api/hostClient';
import { EXPORT_POLL_LIMIT_MS, exportWording } from '../host/format';

export interface RollExport {
  /** What the ZIP will cost, or null when the server has no estimate route. */
  estimate: HostExportEstimate | null;
  /** A watch is running. Gates Get all photos only; the rest of the page stays live. */
  exporting: boolean;
  /** The line under the button, or null before the first export. */
  exportState: string | null;
  /** When the current wait began, or null when nothing is being waited for. */
  exportSince: number | null;
  /** The finished job whose ZIP can be downloaded, or null. */
  readyJobId: string | null;
  exportStopped: boolean;
  exportFailed: boolean;
  /** Said after Download ZIP is pressed, so the host knows where the file went. */
  downloadNote: string | null;
  /** `fresh` builds a new ZIP even when the server holds a current one. */
  startExport: (fresh?: boolean) => Promise<void>;
  stopExportWatch: () => void;
  download: () => void;
}

const LIVE_STATES = new Set(['queued', 'pending', 'running', 'processing']);

/**
 * The Download-all panel's state: the size estimate, the export job and the
 * watch on it, and the download of the finished ZIP.
 *
 * The ZIP is never held by this page. `download` asks the API for a link that
 * is signed for ten minutes and points the browser at it; the browser streams
 * the file to disk. It used to be fetched into memory and saved from a blob,
 * which a full roll does not fit in.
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
   * number; "Stop waiting" and unmount move the number on, and a loop that no
   * longer holds the current one returns without touching state.
   */
  const exportRunRef = useRef(0);
  useEffect(
    () => () => {
      exportRunRef.current += 1;
    },
    [],
  );
  const [exporting, setExporting] = useState(false);
  const [exportState, setExportState] = useState<string | null>(null);
  const [exportSince, setExportSince] = useState<number | null>(null);
  const [readyJobId, setReadyJobId] = useState<string | null>(null);
  const [downloadNote, setDownloadNote] = useState<string | null>(null);
  const [estimate, setEstimate] = useState<HostExportEstimate | null>(null);
  const [exportStopped, setExportStopped] = useState(false);
  /** A finished-and-failed job, so the line can be an alarm and not a wait. */
  const [exportFailed, setExportFailed] = useState(false);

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

  /**
   * Asks about one job until it is done, failed, stopped or too old to keep
   * asking about. A job stuck at `queued` because the worker is down would
   * otherwise be polled for as long as the tab lived.
   */
  const watchJob = useCallback(
    async (roll: string, jobId: string, live: () => boolean): Promise<void> => {
      const startedAt = Date.now();
      for (;;) {
        if (!live()) return;
        if (Date.now() - startedAt > EXPORT_POLL_LIMIT_MS) {
          setExportSince(null);
          setExportFailed(true);
          setExportState(
            `Still building after ${String(EXPORT_POLL_LIMIT_MS / 60_000)} minutes. Press Get all photos to keep waiting for the same ZIP.`,
          );
          return;
        }
        const current = await api.getExport(roll, jobId);
        if (!live()) return;
        setExportState(exportWording(current.status));
        if (current.url !== undefined) {
          setReadyJobId(jobId);
          setExportSince(null);
          return;
        }
        // A failed export stops being a wait and says so in the panel it was
        // started from. It does not throw: that put the sentence in the
        // page-wide alert as well.
        if (current.status === 'failed') {
          setExportSince(null);
          setExportFailed(true);
          return;
        }
        await new Promise((resolve) => setTimeout(resolve, pollMs));
      }
    },
    [api, pollMs],
  );

  /** Takes the next watch number and puts the panel into its waiting state. */
  const beginWatch = useCallback((): (() => boolean) => {
    exportRunRef.current += 1;
    const watch = exportRunRef.current;
    setExporting(true);
    setReadyJobId(null);
    setDownloadNote(null);
    setExportStopped(false);
    setExportFailed(false);
    setExportSince(Date.now());
    return () => exportRunRef.current === watch;
  }, []);

  /**
   * A job that was already building when this page opened: watch it.
   *
   * A host who pressed Get all photos, closed the tab and came back used to
   * find an empty panel and start a second build of the same roll.
   */
  useEffect(() => {
    if (rollId === undefined) return;
    let cancelled = false;
    const before = exportRunRef.current;
    void api
      .latestExport(rollId)
      .then(async (latest) => {
        if (cancelled || latest === null || !LIVE_STATES.has(latest.status)) return;
        // The host pressed the button while this read was out: that watch wins.
        if (exportRunRef.current !== before) return;
        const current = beginWatch();
        setExportState(exportWording(latest.status));
        try {
          await watchJob(rollId, latest.jobId, current);
        } catch {
          if (current()) {
            setExportSince(null);
            setExportState(null);
          }
        } finally {
          if (current()) setExporting(false);
        }
      })
      // No export route to read on this server: the button still works.
      .catch(() => undefined);
    return () => {
      cancelled = true;
    };
  }, [api, beginWatch, rollId, watchJob]);

  /**
   * Not inside `run()`: that held `busy` for the whole watch, up to
   * `EXPORT_POLL_LIMIT_MS`, with Close Roll, the PIN, Clear and every
   * moderation button disabled while a ZIP was built.
   */
  const startExport = async (fresh = false): Promise<void> => {
    if (rollId === undefined) return;
    const current = beginWatch();
    setError(null);
    setExportState('Asking the server for a ZIP…');
    try {
      // The server answers with the job already building, or the finished ZIP
      // when nothing on the roll changed since it was made. Only `fresh` or a
      // changed roll starts a new build.
      const { jobId } = await api.startExport(rollId, fresh);
      await watchJob(rollId, jobId, current);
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

  /**
   * Points the browser at the ZIP. The link is asked for at the moment of the
   * click because it is signed for ten minutes, and a host may press Download
   * an hour after the ZIP was made.
   */
  const download = (): void => {
    const jobId = readyJobId;
    if (rollId === undefined || jobId === null) return;
    void run(async () => {
      const current = await api.getExport(rollId, jobId);
      if (current.url === undefined) {
        setReadyJobId(null);
        setExportFailed(true);
        setExportState('That ZIP is no longer stored. Press Get all photos to make it again.');
        return;
      }
      startDownload(current.url);
      setDownloadNote(
        'Download started. The file goes to your Downloads folder. You can keep using this page.',
      );
    });
  };

  return {
    estimate,
    exporting,
    exportState,
    exportSince,
    readyJobId,
    exportStopped,
    exportFailed,
    downloadNote,
    startExport,
    stopExportWatch,
    download,
  };
}
