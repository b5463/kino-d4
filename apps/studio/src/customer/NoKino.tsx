import { TWIN_WS_URL } from '@kino/kdp';
import { canStartConnection, useConnectionStore } from '../state/connectionStore';
import { useKnownCameras } from '../state/knownCameras';
import { useTwinProbe } from '../hooks/useTwinProbe';
import { pageTwinRelayParam } from '../utils/twinRelay';
import { connectSerial, connectTwin } from '../app/session';
import { APP_VERSION } from '../app/version';
import { setDeveloperShell } from '../app/shell';
import { KinoFront } from './physical/KinoFront';
import { connectCopy, helpUrl } from './copy';

/**
 * The simulated camera (KINO Twin) is offered in a dev build, or at `?twin=1`.
 * A plain visit never shows it: an owner has a camera, not a Twin tab.
 */
function serviceEntry(): boolean {
  if (import.meta.env.DEV) return true;
  return typeof window !== 'undefined' && new URLSearchParams(window.location.search).has('twin');
}

/** 5.5 px/mm is the Shoot scale; No KINO draws the same body at the same size. */
const SCALE = 5.5;

/** The relay a simulated camera is reached over: a local `?twinWs=` in a dev build, else the default. */
function relayUrl(): string {
  return pageTwinRelayParam() ?? TWIN_WS_URL;
}

/**
 * No KINO. The front of the camera with its cover closed, one sentence, one
 * button. No header, no nav. On recognition the cover drops to its shooting
 * position, the cells appear behind it, the sentence names the camera for
 * one beat, and the shell cuts to Shoot.
 */
export function NoKino({
  recognised,
  reduced,
  onOpenFolder,
  folderNote = null,
}: {
  /** The camera's name during the recognition beat, else null. */
  recognised: string | null;
  reduced: boolean;
  /** Null in a browser with no folder picker: the button would do nothing there, so it is not shown. */
  onOpenFolder: (() => void) | null;
  /** What the last folder pick found, when it found nothing to show. */
  folderNote?: string | null;
}) {
  const phase = useConnectionStore((s) => s.phase);
  const fault = useConnectionStore((s) => s.fault);
  const error = useConnectionStore((s) => s.error);
  const serialSupported = useConnectionStore((s) => s.serialSupported);
  const known = useKnownCameras((s) => s.cameras);
  const remembered = known.find((c) => !c.demo) ?? null;
  const copy = connectCopy(phase, fault, error, serialSupported, remembered);

  const service = serviceEntry();
  const busy = phase === 'requesting-port' || phase === 'connecting' || phase === 'handshaking';

  const relay = relayUrl();
  const probe = useTwinProbe(service && canStartConnection(phase), relay);
  // The relay when it answers, else a Twin tab on this origin.
  const simulatedAt = probe.relay ? relay : probe.sameOrigin ? 'same-origin' : null;

  const sentence = recognised ? `This is ${recognised}.` : copy.sentence;
  const body = recognised ? null : copy.body;
  const recovery = phase === 'recovery' && !recognised;

  return (
    <div className="c-nokino">
      <div className="c-nokino-body">
        <KinoFront
          pxPerMm={SCALE}
          cover={recognised ? 'open' : 'closed'}
          cells={null}
          identity={recognised}
          showUsb={!recognised}
          faint={!recognised && copy.faint}
          reduced={reduced}
        />
      </div>
      <div className="c-nokino-text">
        <h1 className="c-nokino-sentence" role="status">
          {sentence}
        </h1>
        {recovery ? (
          <ol className="c-flow-steps" aria-label="What to do">
            <li>
              <span className="c-step-n">1</span>
              <span>Unplug KINO. Wait ten seconds.</span>
            </li>
            <li>
              <span className="c-step-n">2</span>
              <span>Plug it back in. Studio is watching for it.</span>
            </li>
            <li>
              <span className="c-step-n">3</span>
              <span>
                If it is still absent after a minute, press Connect KINO. If nothing answers,{' '}
                <a href={helpUrl(null, APP_VERSION)} target="_blank" rel="noreferrer noopener">
                  get help
                </a>
                .
              </span>
            </li>
          </ol>
        ) : body ? (
          <p className="c-nokino-line">
            {body}
            {copy.help ? (
              <>
                {' '}
                <a href={helpUrl(null, APP_VERSION)} target="_blank" rel="noreferrer noopener">
                  Get help.
                </a>
              </>
            ) : null}
          </p>
        ) : null}
        {!recognised && copy.button && !busy ? (
          <div className="c-nokino-actions">
            <button type="button" className="c-button" onClick={() => void connectSerial()}>
              {copy.button === 'retry' ? 'Try again' : 'Connect KINO'}
            </button>
            {service && simulatedAt ? (
              <p className="c-nokino-service">
                No camera here:{' '}
                <button type="button" onClick={() => void connectTwin(simulatedAt === 'same-origin' ? undefined : simulatedAt)}>
                  connect the simulated camera
                </button>
              </p>
            ) : null}
          </div>
        ) : null}
      </div>
      <footer className="c-nokino-foot">
        <span>Studio {APP_VERSION}</span>
        <span className="c-nokino-foot-actions">
          {onOpenFolder ? (
            <button type="button" onClick={onOpenFolder}>
              Open photos from a card or folder.
            </button>
          ) : null}
          {folderNote ? <span role="status">{folderNote}</span> : null}
          <button type="button" className="c-nokino-dev" title="Opens the full Studio: every setting, bench and diagnostic." onClick={() => setDeveloperShell(true)}>
            Developer mode
          </button>
        </span>
      </footer>
    </div>
  );
}
