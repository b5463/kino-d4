import { Button, Panel } from '@kino/design-system';
import type { RollExport } from '../../hooks/useRollExport';
import { EXPORT_WAIT_FLOOR_MS, formatBytes, waitedFor } from '../../host/format';

/** Download all: what the ZIP costs, the button that builds it, and the wait. */
export function ExportPanel({
  exporter,
  slug,
  now,
}: {
  exporter: RollExport;
  /** Names the downloaded file. */
  slug: string;
  /** The dashboard's clock, for "Waiting 4 min". */
  now: number;
}) {
  const url = exporter.exportUrl;
  return (
    <Panel title="Download all">
      <p className="host-estimate">
        {exporter.estimate === null
          ? 'Size unknown on this server.'
          : exporter.estimate.files === 0
            ? 'Nothing to download yet.'
            : `≈${formatBytes(exporter.estimate.bytes)}, ${exporter.estimate.files.toLocaleString()} files`}
      </p>
      {/* Preparing is the setup step; the download that follows is the
          one the host is actually after, so that is the primary and this
          is not. Both are on screen at once after the first ZIP. */}
      <Button disabled={exporter.exporting || exporter.estimate?.files === 0} onClick={() => void exporter.startExport()}>
        Prepare ZIP
      </Button>
      {exporter.exportState !== null && !exporter.exportStopped ? (
        <p
          className="host-export-state"
          data-tone={exporter.exportFailed ? 'bad' : 'busy'}
          role="status"
          aria-live="polite"
          aria-atomic="true"
        >
          <span>
            {exporter.exportState}
            {exporter.exportSince === null || now - exporter.exportSince < EXPORT_WAIT_FLOOR_MS
              ? ''
              : ` Waiting ${waitedFor(now - exporter.exportSince)}.`}
          </span>
          {exporter.exportSince === null ? null : (
            <Button size="sm" onClick={exporter.stopExportWatch}>
              Stop watching
            </Button>
          )}
        </p>
      ) : null}
      {url !== null ? (
        <p className="host-export-done">
          <Button
            variant="primary"
            busy={exporter.saving}
            onClick={() => exporter.saveZip(url, slug)}
          >
            Download ZIP
          </Button>
        </p>
      ) : null}
      <p className="host-quiet">
        The ZIP is built on the server and comes down through this dashboard to your Downloads
        folder. Preparing it again builds another one — it does not replace the first.
      </p>
    </Panel>
  );
}
