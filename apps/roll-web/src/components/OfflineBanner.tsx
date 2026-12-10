import { useOnline } from '../hooks/useOnline';

/** What the line says while the server is unreachable and the page is retrying. */
export const LINK_LOST_LINE = 'Lost the connection. Trying again.';

/**
 * A slim line at the top while the phone has no network, or while the live
 * stream is down and the page is retrying (`lost`). Nothing else changes: the
 * photos already loaded stay on screen, and the line goes when the link is back.
 */
export function OfflineBanner({ lost = false }: { lost?: boolean }) {
  const online = useOnline();
  if (online && !lost) return null;
  return (
    <div className="k-offline" role="status" aria-live="polite">
      {online ? LINK_LOST_LINE : 'Offline — showing what was loaded'}
    </div>
  );
}
