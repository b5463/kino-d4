import { Led } from './Led';
import { connectionStrip } from '../state/connectionStore';
import { usePollStore } from '../state/deviceStore';
import type { ConnectionFault, ConnectionPhase } from '../state/connectionStore';

/**
 * The 02 §6 connection strip lamp. All three places that show it — the
 * toolbar's device cell, the sidebar footer and the bottom status bar —
 * render this, so a state cannot be named in one and left as a bare ERROR in
 * the others. State is always symbol + text.
 */
export function ConnectionStrip({
  phase,
  fault,
  silentWhenConnected = false,
}: {
  phase: ConnectionPhase;
  fault: ConnectionFault | null;
  /**
   * Drop the wording in the plain connected state only. The toolbar prints the
   * camera's serial immediately beside this lamp, and "KINO CONNECTED
   * KINO000012 · USB" says the same thing twice. Every other state keeps its
   * words there — including MAINTENANCE, which used to be an unlabelled amber
   * lamp in the toolbar, and all three fault states.
   */
  silentWhenConnected?: boolean;
}) {
  // Read here so all three strips show NOT ANSWERING without their callers
  // passing poll health down.
  const unanswered = usePollStore((s) => s.poll.unanswered);
  const { label, led } = connectionStrip(phase, fault, unanswered);
  const visuallySilent = silentWhenConnected && phase === 'connected' && unanswered === 0;
  return (
    <Led
      state={led}
      label={visuallySilent ? '' : label}
      accessibleLabel={visuallySilent ? label : undefined}
      announce
    />
  );
}
