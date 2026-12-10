import { lazy, Suspense, useEffect, useRef, useState } from 'react';
import type { ComponentType } from 'react';
import type { MenuCommand } from '../components/MenuBar';
import { PAGE_LABEL } from '../components/Sidebar';
import type { PageId } from '../components/Sidebar';
import { Rail } from '../components/shell/Rail';
import { TopBar } from '../components/shell/TopBar';
import { Inspector } from '../components/shell/Inspector';
import { ConnectHome } from '../components/ConnectHome';
import { ConfirmDialog } from '../components/ConfirmDialog';
import { Led } from '../components/Led';
import { Button } from '../components/Button';
import { useConnectionStore } from '../state/connectionStore';
import { supports, supportsRollUpload, useDeviceStore } from '../state/deviceStore';
import { usePrefs, setDensity, setDeveloperMode } from '../state/prefs';
import { emitUi } from '../state/uiBus';
import { setDeveloperShell, wantsService } from './shell';
import { useNavRequest } from '../state/navRequest';
import { blockedBy } from '../state/deviceBusy';
import { useDraftStore } from '../state/draftStore';
import { connectSerial, disconnect, rebootAndReconnect, refreshAll } from './session';
import { useSerialWatch } from '../customer/useSerialWatch';
import { ShootPage } from '../pages/Shoot/ShootPage';
import { WigglePage } from '../pages/Wiggle/WigglePage';
import { QuadPage } from '../pages/Quad/QuadPage';
import { RollPage } from '../pages/Roll/RollPage';
import { DevicePage } from '../pages/Device/DevicePage';
import { ErrorBoundary } from '../components/ErrorBoundary';
import { APP_VERSION } from './version';

/**
 * Sections nobody needs before the first photograph: the gallery and its
 * exporters, the look editor, calibration and the firmware updater. Loaded
 * when opened, under the same Suspense as the developer sections.
 */
const GalleryPage = lazy(() => import('../pages/Gallery/GalleryPage').then((m) => ({ default: m.GalleryPage })));
const LooksPage = lazy(() => import('../pages/Looks/LooksPage').then((m) => ({ default: m.LooksPage })));
const CalibrationPage = lazy(() =>
  import('../pages/Calibration/CalibrationPage').then((m) => ({ default: m.CalibrationPage })),
);
const UpdatesPage = lazy(() => import('../pages/Updates/UpdatesPage').then((m) => ({ default: m.UpdatesPage })));

/**
 * Developer-only sections, split out of the first load.
 *
 * These three carry the conformance suite, the bring-up worksheet, the timing
 * bench, the power-load ladder and — through `developer/powerLoad` — the whole
 * @kino/simulator-engine power model. None of it can be reached without
 * Developer Mode, and all of it used to be in the chunk every operator
 * downloads before the connect screen paints.
 */
const DeveloperPage = lazy(() =>
  import('../pages/Developer/DeveloperPage').then((m) => ({ default: m.DeveloperPage })),
);
const BringUpPage = lazy(() =>
  import('../pages/BringUp/BringUpPage').then((m) => ({ default: m.BringUpPage })),
);
const BenchPage = lazy(() => import('../pages/Bench/BenchPage').then((m) => ({ default: m.BenchPage })));

const PAGE_KEY = 'kino-studio.page';
export { APP_VERSION };

const PAGES: Record<PageId, ComponentType> = {
  shoot: ShootPage,
  wiggle: WigglePage,
  quad: QuadPage,
  looks: LooksPage,
  calibration: CalibrationPage,
  gallery: GalleryPage,
  roll: RollPage,
  device: DevicePage,
  updates: UpdatesPage,
  developer: DeveloperPage,
  bringup: BringUpPage,
  bench: BenchPage,
};

/** Where the application lands: the section a camera is for. */
const HOME_PAGE: PageId = 'shoot';

function loadPage(): PageId {
  const saved = localStorage.getItem(PAGE_KEY);
  return saved && saved in PAGES ? (saved as PageId) : HOME_PAGE;
}

/**
 * The application frame: rail on the left, the open section in the middle,
 * the inspector on the right. The camera's vital signs — what used to be the
 * Overview section — live in the inspector beside every page.
 */
export function App() {
  const phase = useConnectionStore((s) => s.phase);
  const serialSupported = useConnectionStore((s) => s.serialSupported);
  const hasInfo = useDeviceStore((s) => s.info !== null);
  const rollUpload = useDeviceStore(supportsRollUpload);
  const gallery = useDeviceStore((s) => supports(s, 'gallery'));
  const wiggle = useDeviceStore((s) => supports(s, 'wiggle'));
  const quad = useDeviceStore((s) => supports(s, 'quad'));
  const density = usePrefs((s) => s.density);
  const developerMode = usePrefs((s) => s.developerMode);
  const [page, setPage] = useState<PageId>(loadPage);
  // Bring-up exists for boards that do not answer HELLO, so it must not
  // require a session (issue #86). Entered explicitly from the connect
  // screen in developer mode; never restored from persistence.
  const [offlineWorksheet, setOfflineWorksheet] = useState<'bringup' | 'bench' | null>(null);
  const [rebootOpen, setRebootOpen] = useState(false);
  const [aboutOpen, setAboutOpen] = useState(false);
  const [syncNote, setSyncNote] = useState<string | null>(null);
  const [syncBusy, setSyncBusy] = useState(false);
  const dirtyDrafts = useDraftStore((s) => s.dirty);
  const workRef = useRef<HTMLElement>(null);
  const syncRef = useRef<() => void>(() => {});

  // A granted port that reappears after HARDWARE ERROR or RECOVERY is
  // reconnected without a click, the same as in the customer shell.
  useSerialWatch();

  // A readout in one section linking to the section that measured it. The
  // target page reads the `tab` out of the same request.
  const navRequest = useNavRequest((s) => s.request);
  useEffect(() => {
    if (navRequest) setPage(navRequest.page);
  }, [navRequest]);

  useEffect(() => {
    localStorage.setItem(PAGE_KEY, page);
    // The old scroll offset was carried across and merely clamped, so a new
    // section opened part-way down.
    workRef.current?.scrollTo({ top: 0 });
  }, [page]);

  // Drafts survive the page swap, so navigating away is safe — closing the
  // tab is not. This is the only place unsaved work can actually be lost.
  useEffect(() => {
    const sections = Object.values(dirtyDrafts);
    if (sections.length === 0) return;
    const onBeforeUnload = (e: BeforeUnloadEvent) => e.preventDefault();
    window.addEventListener('beforeunload', onBeforeUnload);
    return () => window.removeEventListener('beforeunload', onBeforeUnload);
  }, [dirtyDrafts]);

  const inSession =
    (phase === 'connected' || phase === 'maintenance' || phase === 'updating' || phase === 'reconnecting') && hasInfo;
  const connected = phase === 'connected' || phase === 'maintenance';

  useEffect(() => {
    if (!developerMode && (page === 'developer' || page === 'bringup' || page === 'bench')) setPage(HOME_PAGE);
  }, [developerMode, page]);

  // A remembered section is meaningless on a camera that cannot serve it —
  // the nav has no entry for it, so nothing could navigate back out. Only
  // while a session is live: on disconnect capabilities go null and every
  // gate reads false, which used to rewrite the persisted section the moment
  // the cable came out (issue #86).
  useEffect(() => {
    if (!inSession) return;
    if (
      (!rollUpload && page === 'roll') ||
      (!gallery && page === 'gallery') ||
      (!wiggle && page === 'wiggle') ||
      (!quad && page === 'quad')
    ) {
      setPage(HOME_PAGE);
    }
  }, [inSession, rollUpload, gallery, wiggle, quad, page]);

  // Desktop-utility keys: Ctrl+S saves the open section, F5 re-reads the
  // camera. Both are no-ops unless a camera is actually attached.
  useEffect(() => {
    if (!connected) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.altKey) return;
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 's') {
        e.preventDefault();
        emitUi('apply');
        return;
      }
      if (e.key === 'F5' && !e.ctrlKey && !e.shiftKey) {
        e.preventDefault();
        syncRef.current();
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [connected]);

  // One entry point for SYNC and F5 so both report progress and both respect
  // the exclusive link claim.
  const sync = () => {
    if (syncBusy) return;
    setSyncBusy(true);
    setSyncNote(null);
    void refreshAll()
      .then((r) => {
        if (r === 'blocked') {
          setSyncNote(`${blockedBy('sync') ?? 'Another operation'} is using the link — SYNC skipped`);
        } else if (r === 'failed') {
          setSyncNote('SYNC did not complete — the camera missed a read; values on screen are the last good ones');
        }
      })
      // `refreshAll` reports the read failures it expects; anything that
      // still rejects is a bug, and it must not become an unhandled rejection.
      .catch((err: unknown) => setSyncNote(`SYNC failed: ${err instanceof Error ? err.message : String(err)}`))
      .finally(() => setSyncBusy(false));
  };

  syncRef.current = sync;

  const goto = (target: PageId) => setPage(target);

  // The self test lives in the inspector, beside every page: no navigation,
  // the inspector opens its section on the same event.
  const runSelfTest = () => emitUi('self-test');

  const overflow: MenuCommand[] = [
    {
      label: 'Back Up Camera…',
      disabled: !connected,
      action: () => {
        goto('device');
        emitUi('backup');
      },
    },
    {
      label: 'Restore From File…',
      disabled: !connected,
      action: () => {
        goto('device');
        emitUi('restore');
      },
    },
    { label: 'Connect Kino Camera…', disabled: inSession || !serialSupported, separatorAbove: true, action: () => void connectSerial() },
    {
      label: 'Disconnect',
      disabled: !inSession || phase === 'updating' || phase === 'reconnecting',
      action: () => void disconnect(),
    },
    { label: 'Run Self Test', disabled: !connected, separatorAbove: true, action: runSelfTest },
    { label: 'Reboot Camera…', disabled: !connected, action: () => setRebootOpen(true) },
    { label: 'Update Firmware…', disabled: !connected, action: () => goto('updates') },
    { label: 'About KINO Studio…', separatorAbove: true, action: () => setAboutOpen(true) },
  ];

  const gear: MenuCommand[] = [
    { label: 'Compact Density', checked: density === 'compact', action: () => setDensity('compact') },
    { label: 'Comfortable Density', checked: density === 'comfortable', action: () => setDensity('comfortable') },
    // The bench pages inside this shell. Not the switch that opened this
    // shell: that one is Simple View, below.
    { label: 'Developer Mode', separatorAbove: true, checked: developerMode, action: () => setDeveloperMode(!developerMode) },
    // Back to the shell a plain visit opens. A page load; Service has its
    // own way back in the band, so the item is left out there.
    ...(wantsService(window.location.pathname, window.location.search)
      ? []
      : [{ label: 'Simple View', separatorAbove: true, action: () => setDeveloperShell(false) }]),
    { label: 'About KINO Studio…', separatorAbove: true, action: () => setAboutOpen(true) },
  ];

  const Page = PAGES[page];
  const title = inSession ? PAGE_LABEL[page] : offlineWorksheet && developerMode ? PAGE_LABEL[offlineWorksheet] : 'Connect';

  return (
    <div className="frame">
      <a
        className="skiplink"
        href="#work"
        onClick={(e) => {
          e.preventDefault();
          workRef.current?.focus();
        }}
      >
        SKIP TO {title.toUpperCase()}
      </a>
      {/* Section changes are a page change in every way except the URL, so
          they get announced like one. */}
      <p className="sr-only" role="status">
        {syncNote ?? (inSession ? `${PAGE_LABEL[page]} — KINO Studio` : '')}
      </p>
      <div className="shell">
        <Rail
          page={page}
          onNavigate={goto}
          inSession={inSession}
          locked={phase === 'updating' ? 'Not while firmware is being written' : null}
          gearItems={gear}
          version={APP_VERSION}
        />
        <div className="shell-main">
          <TopBar title={title} onSelfTest={runSelfTest} onSync={sync} syncBusy={syncBusy} overflow={overflow} />
          {syncNote ? (
            <p className="syncnote" role="status">
              {syncNote}
            </p>
          ) : null}
          <div className="shell-body">
            <main className="workspace" id="work" tabIndex={-1} ref={workRef} aria-label={title}>
              {inSession ? (
                <>
                  {phase === 'reconnecting' ? (
                    <div className="reconnectbar" role="status">
                      <Led state="busy" label="" />
                      KINO IS REBOOTING — RECONNECTING…
                    </div>
                  ) : null}
                  <div className="workspace-inner">
                    {/* One section failing is not the application failing: the
                        shell, the connection and the inspector stay up, and the
                        boundary resets when you navigate somewhere else. */}
                    <ErrorBoundary
                      what={PAGE_LABEL[page]}
                      resetKey={page}
                      action={
                        <Button size="sm" onClick={() => goto(HOME_PAGE)}>
                          GO TO SHOOT
                        </Button>
                      }
                    >
                      <Suspense fallback={<p className="microlabel">LOADING {PAGE_LABEL[page].toUpperCase()}…</p>}>
                        <Page />
                      </Suspense>
                    </ErrorBoundary>
                  </div>
                </>
              ) : offlineWorksheet && developerMode ? (
                <div className="workspace-inner">
                  <p className="notice">
                    <span>
                      Offline worksheet — no camera connected. Anything that needs the device stays
                      disabled.
                    </span>
                    <Button size="sm" variant="ghost" onClick={() => setOfflineWorksheet(null)}>
                      BACK TO CONNECT
                    </Button>
                  </p>
                  <ErrorBoundary what="Offline worksheet" resetKey={offlineWorksheet}>
                    <Suspense fallback={<p className="microlabel">LOADING WORKSHEET…</p>}>
                      {offlineWorksheet === 'bringup' ? <BringUpPage /> : <BenchPage />}
                    </Suspense>
                  </ErrorBoundary>
                </div>
              ) : (
                <ConnectHome onWorksheet={developerMode ? setOfflineWorksheet : undefined} />
              )}
            </main>
            {inSession ? <Inspector /> : null}
          </div>
        </div>
      </div>

      <ConfirmDialog
        open={rebootOpen}
        focusCancel
        title="REBOOT KINO"
        confirmLabel="REBOOT"
        onCancel={() => setRebootOpen(false)}
        onConfirm={() => {
          setRebootOpen(false);
          rebootAndReconnect().catch((err) =>
            setSyncNote(`Reboot refused: ${err instanceof Error ? err.message : String(err)}`),
          );
        }}
      >
        <p>Restart the camera now? KINO Studio reconnects automatically after boot.</p>
      </ConfirmDialog>

      <ConfirmDialog
        open={aboutOpen}
        title="ABOUT KINO STUDIO"
        confirmLabel="OK"
        onCancel={() => setAboutOpen(false)}
        onConfirm={() => setAboutOpen(false)}
      >
        <p>
          <strong>KINO Studio {APP_VERSION}</strong>
          <br />
          Programmer and configuration utility for the KINO four-lens camera.
          <br />
          <br />
          No account, no cloud, no telemetry. Everything stays between the camera and this computer.
        </p>
      </ConfirmDialog>
    </div>
  );
}
