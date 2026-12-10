import { useState } from 'react';
import type { DeviceInfo } from '@kino/kdp';
import { getDevice, refreshConfig } from '../../app/session';
import { HttpRollServerClient, INSECURE_SERVER_MESSAGE, INSECURE_SERVER_URL, SERVER_UNREACHABLE_MESSAGE } from '../../roll/HttpRollServerClient';
import { DEFAULT_ROLL_SERVER_URL, RollServerError, setRollServerClient } from '../../roll/RollServerClient';
import { registerRollDevice } from '../../roll/rollOps';
import type { NetworkStatus } from '../../roll/rollTypes';
import { NO_ROLL_SERVER_LINE, rollFailure, serverName, setupCodeHelp, setupWifiLine } from './rollCopy';

/**
 * Roll setup, once per camera: Wi-Fi, then the setup code. The code is the
 * Roll server's provisioning token under the name a person is given it by.
 * It goes to the server in one request and is not stored; what the server
 * hands back is written to the camera and stays there.
 */
export function RollSetup({
  info,
  network,
  hasNetwork,
  again,
  onSetupWifi,
  onDone,
  onCancel,
}: {
  info: DeviceInfo;
  network: NetworkStatus | null;
  hasNetwork: boolean;
  /** True when this KINO was set up before and the person chose to do it again. */
  again: boolean;
  onSetupWifi: () => void;
  onDone: () => void;
  onCancel: (() => void) | null;
}) {
  const [code, setCode] = useState('');
  const [url, setUrl] = useState(DEFAULT_ROLL_SERVER_URL);
  const [editUrl, setEditUrl] = useState(false);
  const [busy, setBusy] = useState(false);
  const [note, setNote] = useState<string | null>(null);

  const ready = code.trim().length > 0 && url.trim().length > 0;

  const setUp = async () => {
    const dev = getDevice();
    if (!dev || busy || !ready) return;
    setBusy(true);
    setNote(null);
    const client = new HttpRollServerClient(url.trim(), code);
    try {
      const test = await client.testConnection();
      if (!test.ok) {
        // testConnection answers in sentences; give them the codes the
        // register call would, so one table words every failure.
        const said = test.error ?? '';
        const code = said === INSECURE_SERVER_MESSAGE ? INSECURE_SERVER_URL : said === SERVER_UNREACHABLE_MESSAGE ? 'SERVER_UNREACHABLE' : 'SERVER_ERROR';
        throw new RollServerError(code, said);
      }
      await registerRollDevice(dev, client, { serial: info.serial, product: info.product, hardwareRevision: info.hardware });
      setRollServerClient(client);
      await refreshConfig();
      setCode('');
      onDone();
    } catch (err) {
      // Anything that is not the server's answer came from the camera: the
      // code was right and KINO did not take the result, so say that half.
      setNote(
        err instanceof RollServerError
          ? rollFailure(err).text
          : "KINO didn't save the Roll setup. Keep it plugged in and press Set up Roll again.",
      );
    } finally {
      setBusy(false);
    }
  };

  return (
    <form
      onSubmit={(e) => {
        e.preventDefault();
        void setUp();
      }}
    >
      <h1 className="c-40">{again ? 'Set up Roll again.' : 'Set up Roll.'}</h1>
      <p className="c-quiet" style={{ marginTop: 12 }}>
        Once per KINO. After this, KINO sends its photos to a Roll on its own.
      </p>
      <ol className="c-flow-steps" aria-label="Roll setup">
        {hasNetwork ? (
          <li>
            <span className="c-step-n">1</span>
            <span>
              {setupWifiLine(network)}{' '}
              <button type="button" className="c-word" disabled={busy} onClick={onSetupWifi}>
                {network?.state === 'connected' ? 'Change Wi-Fi' : 'Add Wi-Fi'}
              </button>
            </span>
          </li>
        ) : null}
        <li>
          <span className="c-step-n">{hasNetwork ? 2 : 1}</span>
          <span className="c-roll-form" style={{ marginTop: 0 }}>
            <label>
              <span className="c-field-label">Setup code. {setupCodeHelp(serverName(url))}</span>
              <input className="c-field" type="password" value={code} autoComplete="off" spellCheck={false} disabled={busy} onChange={(e) => setCode(e.target.value)} />
            </label>
            {editUrl ? (
              <label>
                <span className="c-field-label">Roll server address</span>
                <input className="c-field" type="url" value={url} autoComplete="off" spellCheck={false} disabled={busy} onChange={(e) => setUrl(e.target.value)} />
              </label>
            ) : (
              <span className="c-13 c-grey">
                Roll server: {serverName(url)}.{' '}
                <button type="button" className="c-word c-word--quiet" disabled={busy} onClick={() => setEditUrl(true)}>
                  Change
                </button>
              </span>
            )}
            <span className="c-13 c-grey">{NO_ROLL_SERVER_LINE}</span>
          </span>
        </li>
      </ol>
      {note ? (
        <p className="c-roll-note" role="alert">
          {note}
        </p>
      ) : null}
      {busy ? <p className="c-roll-note">Setting up Roll on this KINO…</p> : null}
      <div className="c-roll-actions">
        <button type="submit" className="c-button" disabled={busy || !ready}>
          Set up Roll
        </button>
        {onCancel ? (
          <button type="button" className="c-button c-button--outline" disabled={busy} onClick={onCancel}>
            Cancel
          </button>
        ) : null}
      </div>
    </form>
  );
}
