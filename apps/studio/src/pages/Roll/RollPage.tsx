import { useCallback, useEffect, useState } from 'react';
import { Icon } from '../../components/Icon';
import { Button } from '../../components/Button';
import { Unsupported } from '../../components/Unsupported';
import { KinoUnsupportedError } from '@kino/kdp';
import { getDevice, isSimulated } from '../../app/session';
import { supports, supportsRollUpload, useDeviceFields } from '../../state/deviceStore';
import {
  forgetCreatedRoll,
  putRollLinks,
  rememberCreatedRoll,
  rollLinksFor,
  useRollLinks,
} from '../../state/rollLinks';
import {
  DEFAULT_ROLL_SERVER_URL,
  StubRollServerClient,
  getRollServerClient,
  setRollServerClient,
} from '../../roll/RollServerClient';
import { HttpRollServerClient } from '../../roll/HttpRollServerClient';
import { registerRollDevice, startRoll, submitNetwork } from '../../roll/rollOps';
import type { StartRollOptions } from '../../roll/rollOps';
import type { NetworkSetRequest, NetworkStatus, NetworkView, RollView, UploadQueueReport } from '../../roll/rollTypes';
import { ServerPanel } from './ServerPanel';
import type { ServerTestResult } from './ServerPanel';
import { NetworkPanel } from './NetworkPanel';
import { RollPanel } from './RollPanel';
import { UploadQueuePanel } from './UploadQueuePanel';

/** Same cadence the session poller uses for device-owned state. */
const POLL_MS = 4000;

function message(err: unknown): string {
  return err instanceof Error ? err.message : String(err);
}

/**
 * Roll page (02 §17).
 *
 * Everything here except the ROLL SERVER panel is device-side KDP. The camera
 * keeps its own Wi-Fi credentials, its own roll membership and its own upload
 * queue; Studio only reads them back and writes what the user typed.
 */
export function RollPage() {
  const state = useDeviceFields('info', 'config', 'firmwareLabel', 'capabilities', 'capabilitiesState');
  const supported = supportsRollUpload(state);
  // The same gates the session poller uses (`pollNetworkRoll`). This page
  // used to send NETWORK_STATUS and ROLL_STATUS regardless, so a firmware
  // with the upload queue but no radio group NACKed every 4 s and the whole
  // page read as a link fault.
  const hasNetwork = supports(state, 'network');
  const hasRoll = supports(state, 'roll');

  const [networks, setNetworks] = useState<NetworkView[]>([]);
  const [netStatus, setNetStatus] = useState<NetworkStatus | null>(null);
  const [rollView, setRollView] = useState<RollView | null>(null);
  const [queue, setQueue] = useState<UploadQueueReport | null>(null);

  const [serverUrl, setServerUrl] = useState(getRollServerClient().baseUrl || DEFAULT_ROLL_SERVER_URL);
  // Held in memory for the one register call only — never persisted, never
  // written to the camera (the camera gets deviceId/deviceToken, not this).
  const [provisioningToken, setProvisioningToken] = useState('');
  const [serverResult, setServerResult] = useState<ServerTestResult | null>(null);
  const [registration, setRegistration] = useState<string | null>(null);

  const [netBusy, setNetBusy] = useState(false);
  const [rollBusy, setRollBusy] = useState(false);
  const [queueBusy, setQueueBusy] = useState(false);
  const [serverBusy, setServerBusy] = useState(false);

  const [netError, setNetError] = useState<string | null>(null);
  const [rollError, setRollError] = useState<string | null>(null);
  const [queueError, setQueueError] = useState<string | null>(null);
  /** A failed read of the whole page, which is a link problem, not a form one. */
  const [loadError, setLoadError] = useState<string | null>(null);

  // Public URLs live in a store that outlives this component: the camera never
  // reports a host dashboard, so page state lost it on the first page swap and
  // the panel then denied a Roll that was published fine.
  const linkMap = useRollLinks((s) => s.byRollId);
  const createdRolls = useRollLinks((s) => s.created);

  const refresh = useCallback(async () => {
    const dev = getDevice();
    if (!dev) return;
    // An ungated command that the firmware refuses is a missing feature, not a
    // dead link: it hides its own row and leaves the rest of the page alone.
    const tolerate = async <T,>(read: () => Promise<T>): Promise<T | null> => {
      try {
        return await read();
      } catch (err) {
        if (err instanceof KinoUnsupportedError) return null;
        throw err;
      }
    };
    try {
      const [list, status, view, q] = await Promise.all([
        hasNetwork ? tolerate(() => dev.networkList()) : Promise.resolve(null),
        hasNetwork ? tolerate(() => dev.networkStatus()) : Promise.resolve(null),
        hasRoll ? tolerate(() => dev.rollStatus()) : Promise.resolve(null),
        tolerate(() => dev.uploadQueueStatus()),
      ]);
      setNetworks(list?.networks ?? []);
      setNetStatus(status);
      setRollView(view);
      setQueue(q);
      setLoadError(null);
    } catch (err) {
      setLoadError(message(err));
    }
  }, [hasNetwork, hasRoll]);

  useEffect(() => {
    if (!supported) return;
    void refresh();
    // The mock's backlog drains on a timer and a real camera uploads in the
    // background, so the counters have to be re-read, not remembered.
    const timer = setInterval(() => void refresh(), POLL_MS);
    return () => clearInterval(timer);
  }, [supported, refresh]);

  if (!supported) {
    return (
      <>
        <div className="pagehead">
          <h1>
            <Icon name="roll" />
            Roll
          </h1>
        </div>
        <Unsupported
          feature="Roll upload"
          firmware={state.firmwareLabel}
          note="Photos stay on the SD card. Update the firmware to publish a Roll."
        />
      </>
    );
  }

  const withDevice = async (
    setBusy: (b: boolean) => void,
    setError: (e: string | null) => void,
    work: (dev: NonNullable<ReturnType<typeof getDevice>>) => Promise<void>,
  ) => {
    const dev = getDevice();
    if (!dev) {
      setError('KINO is not connected.');
      return;
    }
    setBusy(true);
    setError(null);
    try {
      await work(dev);
    } catch (err) {
      setError(message(err));
    } finally {
      setBusy(false);
      await refresh();
    }
  };

  const saveNetwork = (req: NetworkSetRequest) =>
    withDevice(setNetBusy, setNetError, async (dev) => {
      setNetworks(await submitNetwork(dev, req));
    });

  const forgetNetwork = (ssid: string) =>
    withDevice(setNetBusy, setNetError, async (dev) => {
      setNetworks((await dev.networkDelete(ssid)).networks);
    });

  const server = getRollServerClient();

  const testServer = async () => {
    setServerBusy(true);
    const next = new HttpRollServerClient(serverUrl, provisioningToken);
    setRollServerClient(next);
    try {
      const result = await next.testConnection();
      setServerResult(result);
      setRegistration(null);
      // A failed test must not leave the HTTP client installed: the
      // device-only flow requires the stub, and one bad URL used to kill
      // "Start a Roll" for the whole session (issue #86).
      if (!result.ok) setRollServerClient(new StubRollServerClient(serverUrl));
    } catch (err) {
      setServerResult({ ok: false, error: message(err) });
      setRollServerClient(new StubRollServerClient(serverUrl));
    } finally {
      setServerBusy(false);
    }
  };

  const registerServer = async () => {
    const dev = getDevice();
    const info = state.info;
    if (dev === null || info === null) {
      setServerResult({ ok: false, error: 'KINO is not connected.' });
      return;
    }
    setServerBusy(true);
    try {
      // Rebuilt unconditionally: the register call must carry the
      // provisioning token as typed now, and the installed client may hold an
      // older (or no) token.
      const current = new HttpRollServerClient(serverUrl, provisioningToken);
      setRollServerClient(current);
      const registered = await registerRollDevice(dev, current, {
        serial: info.serial,
        product: info.product,
        hardwareRevision: info.hardware,
      });
      setRegistration(`KINO registered as ${registered.deviceId}. Credential saved on the camera.`);
    } catch (err) {
      setRegistration(null);
      setServerResult({ ok: false, error: message(err) });
    } finally {
      setServerBusy(false);
    }
  };

  /**
   * With no Roll server configured, "Start a Roll" fails loudly — which is
   * correct: there is nowhere to publish to. Against a simulator there is no
   * server to configure either, and the reference device mints its own guest
   * URL, so a simulated session may create the Roll on the camera alone and
   * show the whole QR flow. The seam is untouched: one flag, decided here.
   *
   * This asks "is this a simulator" rather than "is this the old demo
   * device": KINO Twin runs the same reference device and mints the same
   * guest URL, and gating on the demo transport alone left Twin unable to
   * start a Roll at all without a live Roll server.
   */
  const allowDeviceOnly = isSimulated() && server instanceof StubRollServerClient;

  const links = rollLinksFor(rollView, linkMap);

  // START A ROLL needs a registered camera, so on a KINO that has no
  // credential and is on no Roll the setup panels come first. Once it is
  // registered the Roll itself is what the page is opened for.
  const registered = state.config?.roll?.credentials?.hasDeviceToken === true;
  const setupFirst = !registered && !allowDeviceOnly && !rollView?.roll;

  const start = (opts: StartRollOptions) =>
    withDevice(setRollBusy, setRollError, async (dev) => {
      const started = await startRoll(dev, server, opts, { allowDeviceOnly });
      putRollLinks(started.deviceRollId, {
        guestUrl: started.guestUrl,
        hostUrl: started.hostUrl,
        origin: started.deviceOnly ? 'device-only' : 'server',
      });
      // The second copy of the host link, on the machine that ran the party.
      rememberCreatedRoll({
        deviceRollId: started.deviceRollId,
        title: opts.title,
        slug: started.slug,
        guestUrl: started.guestUrl,
        hostUrl: started.hostUrl,
        createdAt: new Date().toISOString(),
      });
    });

  // A joined Roll was created by someone else, so this session knows no host
  // dashboard for it — and does not pretend one cannot exist.
  const join = (slug: string) =>
    withDevice(setRollBusy, setRollError, async (dev) => {
      setRollView(await dev.rollJoin(slug));
    });

  const leave = () =>
    withDevice(setRollBusy, setRollError, async (dev) => {
      await dev.rollLeave();
    });

  const retryUploads = () =>
    withDevice(setQueueBusy, setQueueError, async (dev) => {
      setQueue((await dev.uploadQueueRetry()).queue);
    });

  const setup = (
    <div className="panel-grid">
      <ServerPanel
        url={serverUrl}
        busy={serverBusy}
        result={serverResult}
        onUrlChange={setServerUrl}
        onTest={testServer}
        registration={registration}
        onRegister={registerServer}
        provisioningToken={provisioningToken}
        onProvisioningTokenChange={setProvisioningToken}
        cameraApiBase={state.config ? (state.config.network?.apiBase ?? undefined) : null}
      />

      {hasNetwork ? (
        <NetworkPanel
          networks={networks}
          status={netStatus}
          busy={netBusy}
          error={netError}
          onSave={saveNetwork}
          onForget={forgetNetwork}
        />
      ) : (
        <Unsupported
          feature="Wi-Fi provisioning"
          firmware={state.firmwareLabel}
          note="This firmware advertises no network command group, so saved networks cannot be read or written from Studio."
        />
      )}
    </div>
  );

  return (
    <>
      <div className="pagehead">
        <h1>
          <Icon name="roll" />
          Roll
        </h1>
        <div className="pagehead-actions">
          <Button size="sm" onClick={() => void refresh()}>
            REFRESH
          </Button>
        </div>
      </div>

      <p className="dim" style={{ margin: '0 0 var(--pad)' }}>
        A Roll is a shared album for one event. Guests scan a code and the photos arrive there.
      </p>

      {loadError ? <p className="notice notice--err">Could not read Roll state from KINO: {loadError}</p> : null}

      {setupFirst ? setup : null}

      {/* Daily use: the Roll itself and its upload queue. One-time setup
          (server, network) sits below once the camera is registered. */}
      <RollPanel
        view={rollView}
        guestUrl={links.guestUrl}
        hostUrl={links.hostUrl}
        origin={links.origin}
        busy={rollBusy}
        error={rollError}
        onStart={start}
        onJoin={join}
        onLeave={leave}
        createdRolls={createdRolls}
        onForgetRoll={forgetCreatedRoll}
      />

      <UploadQueuePanel queue={queue} busy={queueBusy} error={queueError} onRetry={retryUploads} />

      {setupFirst ? null : setup}

      <p className="roll-offline">
        KINO shoots without Wi-Fi. Uploads resume when the Roll server is reachable.
      </p>
    </>
  );
}
