import { useEffect } from 'react';
import { create } from 'zustand';
import type { DeviceInfo } from '@kino/kdp';
import { isSimulated } from '../../app/session';
import { downloadFirmwarePackage, listFirmwareReleases } from '../../firmware/catalog';
import type { CatalogRelease, CatalogResult } from '../../firmware/catalog';
import { buildDemoPackage } from '../../firmware/demoPackage';
import { compareVersions } from '../../firmware/manifest';
import type { FwPackage } from '../../firmware/manifest';
import { useDeviceStore } from '../../state/deviceStore';
import { setUpdateState } from '../../state/updateStore';

interface UpdateCheckState {
  /** Serial the check ran for; the check runs once per camera. */
  serial: string | null;
  available: CatalogRelease | null;
  /** "Not now" hides the row until the next connect. */
  dismissed: boolean;
  /** `ok` only when the catalog answered. A failed check is not "up to date". */
  check: 'pending' | 'ok' | 'failed';
}

export const useUpdateCheckStore = create<UpdateCheckState>(() => ({ serial: null, available: null, dismissed: false, check: 'pending' }));

/** The Update row's sentence. Pure so each outcome can be tested. */
export function updateLine(available: CatalogRelease | null, check: UpdateCheckState['check'], version: string): string {
  if (available) return `KINO ${available.release} is ready.`;
  if (check === 'failed') return `Couldn't check for updates. Check this computer's internet, then press Check again. KINO has ${version}.`;
  if (check === 'pending') return `Checking for updates. KINO has ${version}.`;
  return `KINO is up to date, ${version}.`;
}

/**
 * The newest compatible release that is newer than what the camera runs,
 * or null. Pure so the choice can be tested.
 */
export function newerRelease(releases: CatalogRelease[], info: DeviceInfo): CatalogRelease | null {
  const candidates = releases.filter((r) => r.compatible && compareVersions(r.release, info.p4Firmware) > 0);
  candidates.sort((a, b) => compareVersions(b.release, a.release));
  return candidates[0] ?? null;
}

export function dismissUpdate(): void {
  useUpdateCheckStore.setState({ dismissed: true });
}

/**
 * Leave the update flow. `installed`: KINO now runs the release, so nothing
 * is offered any more. A halted update ("Stop for now") keeps the release
 * offered: the check runs once per camera and would never find it again.
 */
export function closeUpdate(installed: boolean): void {
  setUpdateState({ targets: [], finished: false, halted: false, fatalError: null, pkg: null });
  if (installed) useUpdateCheckStore.setState({ available: null });
}

/**
 * The check on connect. An offline catalog raises no attention row, but the
 * Update row says the check failed; a newer compatible release becomes an
 * attention row.
 */
export function useUpdateCheck(): void {
  const info = useDeviceStore((s) => s.info);
  useEffect(() => {
    if (!info) return;
    if (useUpdateCheckStore.getState().serial === info.serial) return;
    runUpdateCheck(info);
  }, [info]);
}

function runUpdateCheck(info: DeviceInfo): void {
  useUpdateCheckStore.setState({ serial: info.serial, available: null, dismissed: false, check: 'pending' });
  // Keyed on the serial, not on an effect's lifetime: `info` is replaced
  // while the check is in flight and the effect returns early on the same
  // serial, so a cancelled flag dropped the only answer there would ever be.
  const current = () => useUpdateCheckStore.getState().serial === info.serial;
  if (simulatedUpdateWanted()) {
    void buildDemoPackage().then((pkg) => {
      if (current()) useUpdateCheckStore.setState({ available: demoRelease(pkg), check: 'ok' });
    });
    return;
  }
  void listFirmwareReleases(info.hardware, info.protocol).then((result) => {
    if (current()) recordUpdateCheck(result, info);
  });
}

/** Ask the catalog again for the connected camera. The Update row offers this after a failed check. */
export function checkForUpdateAgain(): void {
  const info = useDeviceStore.getState().info;
  if (info) runUpdateCheck(info);
}

/** Store what a catalog answer means for this camera. */
export function recordUpdateCheck(result: CatalogResult<CatalogRelease[]>, info: DeviceInfo): void {
  useUpdateCheckStore.setState(
    result.ok ? { available: newerRelease(result.value, info), check: 'ok' } : { available: null, check: 'failed' },
  );
}

/** The channel name a simulated release carries, so the flow knows not to download it. */
export const DEMO_CHANNEL = 'simulated';

/**
 * A development-only way to walk the update against the simulated camera:
 * `?simUpdate=1` on a dev build with a simulated link offers the in-memory
 * demo package as if the catalog had published it. The state machine
 * underneath is the real one; only the download is skipped. Never on a
 * real camera, never in a production build.
 */
function simulatedUpdateWanted(): boolean {
  if (!import.meta.env.DEV || typeof window === 'undefined') return false;
  return new URLSearchParams(window.location.search).has('simUpdate') && isSimulated();
}

function demoRelease(pkg: FwPackage): CatalogRelease {
  const m = pkg.manifest;
  return {
    manifest: {} as CatalogRelease['manifest'],
    release: m.version,
    channel: DEMO_CHANNEL,
    publishedAt: new Date().toISOString(),
    compatible: true,
    reasons: [],
    notes: m.releaseNotes ?? null,
  };
}

/** The package for a release: the demo package in memory, or a download. */
export async function packageFor(release: CatalogRelease): Promise<{ ok: true; value: FwPackage } | { ok: false; error: string }> {
  if (release.channel === DEMO_CHANNEL) return { ok: true, value: await buildDemoPackage() };
  return downloadFirmwarePackage(release.release, release.channel);
}
