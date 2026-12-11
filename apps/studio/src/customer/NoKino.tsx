import { useConnectionStore } from '../state/connectionStore';
import { useKnownCameras } from '../state/knownCameras';
import { connectSerial } from '../app/session';
import { APP_VERSION } from '../app/version';
import { setDeveloperShell } from '../app/shell';
import { connectCopy, helpUrl } from './copy';

/**
 * No KINO. One sentence as large as the page allows, one acid plate. No
 * drawing, no header, no nav. On recognition the sentence names the camera
 * for one beat, and the shell cuts to Shoot.
 */
export function NoKino({
  recognised,
  onOpenFolder,
  folderNote = null,
}: {
  /** The camera's name during the recognition beat, else null. */
  recognised: string | null;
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

  const busy = phase === 'requesting-port' || phase === 'connecting' || phase === 'handshaking';

  const sentence = recognised ? `This is ${recognised}.` : copy.sentence;
  const body = recognised ? null : copy.body;
  const recovery = phase === 'recovery' && !recognised;

  return (
    <div className="c-nokino">
      <div className={`c-nokino-text${!recognised && copy.faint ? ' is-faint' : ''}`}>
        <h1 className={`c-nokino-sentence${sentence.length > 18 ? ' is-long' : ''}`} role="status">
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
