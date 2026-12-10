import { useEffect } from 'react';
import { APP_VERSION } from '../../app/version';
import { setDeveloperShell } from '../../app/shell';
import { supports, useDeviceFields } from '../../state/deviceStore';
import { helpUrl } from '../copy';
import { CameraSettings } from './CameraSettings';
import { Maintenance } from './Maintenance';
import { SettingRow } from './Setting';
import { MatchLenses } from './MatchLenses';
import { UpdateFlow } from './UpdateFlow';
import { WifiSettings } from './WifiSettings';

/** `restart`: the settings list, scrolled to Maintenance where Restart is. */
export type KinoView = 'settings' | 'wifi' | 'update' | 'match' | 'restart';

/**
 * KINO: a quiet list in four groups. Camera, Connection, Maintenance, About.
 * No control panel, no camera drawing. The two flows that need the whole
 * page (an update, matching the lenses) take it and come back here.
 */
export function KinoPage({ view, nonce, onView }: { view: KinoView; nonce: number; onView: (v: KinoView) => void }) {
  const state = useDeviceFields('info', 'capabilities', 'capabilitiesState');
  const hasNetwork = supports(state, 'network');

  useEffect(() => {
    const anchor = view === 'wifi' ? 'c-wifi' : view === 'restart' ? 'c-maintenance' : null;
    if (!anchor) return;
    // A frame later: the shell scrolls to the top on every page change, after this effect.
    const raf = requestAnimationFrame(() => document.getElementById(anchor)?.scrollIntoView({ block: 'start' }));
    return () => cancelAnimationFrame(raf);
  }, [view, nonce]);

  if (view === 'update') return <UpdateFlow onDone={() => onView('settings')} onBack={() => onView('settings')} />;
  if (view === 'match') return <MatchLenses onClose={() => onView('settings')} />;

  return (
    <section className="c-kino" aria-label="KINO">
      <CameraSettings />
      {hasNetwork ? <WifiSettings focus={view === 'wifi'} /> : null}
      <Maintenance onUpdate={() => onView('update')} onMatch={() => onView('match')} />
      <h2>About</h2>
      <div className="c-setting">
        <span className="c-setting-label">Studio</span>
        <span className="c-setting-body">{APP_VERSION}</span>
      </div>
      <div className="c-setting">
        <span className="c-setting-label">KINO</span>
        <span className="c-setting-body">{state.info?.p4Firmware ?? '—'}</span>
      </div>
      <div className="c-setting">
        <span className="c-setting-label">Serial</span>
        <span className="c-setting-body">{state.info?.serial ?? '—'}</span>
      </div>
      <div className="c-setting">
        <span className="c-setting-label">Help</span>
        <span className="c-setting-body">
          <a href={helpUrl(state.info, APP_VERSION)} target="_blank" rel="noreferrer noopener">
            Get help with this KINO
          </a>
        </span>
      </div>
      <SettingRow label="Developer mode" action="Turn on" onAction={() => setDeveloperShell(true)}>
        Opens the full Studio: every setting, bench and diagnostic. Studio reloads and you connect KINO again. To come back,
        open the gear menu there and choose Simple View.
      </SettingRow>
    </section>
  );
}
