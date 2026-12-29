import { install, useInstallState } from '../state/install';

/**
 * The install control: a button where the browser can install, one line where
 * only the guest can (iOS), and nothing where it is installed or cannot be.
 */
export function InstallApp({ className }: { className?: string }) {
  const state = useInstallState();
  if (state === 'available') {
    return (
      <button type="button" className={className ?? 'k-install'} onClick={() => void install()}>
        Install KINO Roll
      </button>
    );
  }
  if (state === 'ios') {
    return <span className="k-install-how">In Safari: Share, then Add to Home Screen.</span>;
  }
  return null;
}

/** True when `InstallApp` would draw something. */
export function useInstallOffered(): boolean {
  const state = useInstallState();
  return state === 'available' || state === 'ios';
}
