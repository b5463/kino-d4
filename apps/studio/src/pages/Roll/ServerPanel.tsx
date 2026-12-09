import { useId } from 'react';
import { Panel } from '../../components/Panel';
import { Button } from '../../components/Button';
import { Led } from '../../components/Led';
import { FieldRow } from '../../components/fields';
import { DEFAULT_ROLL_SERVER_URL } from '../../roll/RollServerClient';

export interface ServerTestResult {
  ok: boolean;
  latencyMs?: number;
  error?: string;
}

/**
 * Roll server (02 §17, 03 §27). The URL is a Studio-side setting: it tells
 * this app where Rolls are published. Wi-Fi credentials are not part of it and
 * never travel here — they go to the camera and stay there (05 §13).
 */
export function ServerPanel({
  url,
  busy,
  result,
  onUrlChange,
  onTest,
  registration,
  onRegister,
  provisioningToken,
  onProvisioningTokenChange,
  cameraApiBase,
}: {
  url: string;
  busy: boolean;
  result: ServerTestResult | null;
  onUrlChange: (url: string) => void;
  onTest: () => Promise<void>;
  registration: string | null;
  onRegister: () => Promise<void>;
  provisioningToken: string;
  onProvisioningTokenChange: (token: string) => void;
  /**
   * `network.apiBase` as GET_CONFIG reports it — where the camera's own
   * uploader posts, which is not necessarily the URL typed above. `undefined`
   * when the config carries no such key; `null` when config is unread.
   */
  cameraApiBase?: string | null;
}) {
  const urlId = useId();
  const tokenId = useId();
  const lamp =
    result === null ? { state: 'off' as const, label: 'SERVER UNTESTED' }
    : result.ok ? { state: 'ok' as const, label: 'SERVER REACHABLE' }
    : { state: 'err' as const, label: 'SERVER UNREACHABLE' };

  return (
    <Panel title="ROLL SERVER" actions={<Led state={lamp.state} label={lamp.label} />}>
      <FieldRow
        label="SERVER URL"
        htmlFor={urlId}
        hint={url === DEFAULT_ROLL_SERVER_URL ? 'Default KINO Roll server.' : 'Custom server.'}
      >
        <input
          id={urlId}
          type="url"
          className="input"
          value={url}
          spellCheck={false}
          disabled={busy}
          onChange={(e) => onUrlChange(e.target.value)}
        />
      </FieldRow>

      <FieldRow
        label="PROVISIONING TOKEN"
        htmlFor={tokenId}
        hint="Needed once, to register this KINO. Ask whoever runs the Roll server."
      >
        <input
          id={tokenId}
          type="password"
          className="input"
          value={provisioningToken}
          autoComplete="off"
          spellCheck={false}
          disabled={busy}
          onChange={(e) => onProvisioningTokenChange(e.target.value)}
        />
      </FieldRow>

      <FieldRow
        label="CAMERA UPLOAD TARGET"
        hint="Stored on the camera as network.apiBase and used by its own uploader. REGISTER KINO sets it to the server above."
      >
        <span className="mono" data-field="camera-api-base">
          {cameraApiBase === null ? '—' : cameraApiBase ? cameraApiBase : 'NOT SET · firmware default'}
        </span>
      </FieldRow>

      {result ? (
        <p className={result.ok ? 'notice notice--ok' : 'notice notice--err'}>
          {result.ok
            ? `Server answered${result.latencyMs === undefined ? '' : ` in ${result.latencyMs} ms`}.`
            : (result.error ?? 'Server did not answer.')}
        </p>
      ) : null}

      {registration ? <p className="notice notice--ok">{registration}</p> : null}

      <div className="panel-actions">
        <Button busy={busy} onClick={() => void onTest()}>
          TEST SERVER
        </Button>
        <Button variant="primary" busy={busy} disabled={result?.ok !== true} onClick={() => void onRegister()}>
          REGISTER KINO
        </Button>
      </div>
    </Panel>
  );
}
