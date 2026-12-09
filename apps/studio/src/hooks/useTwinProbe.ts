import { useEffect, useState } from 'react';
import { BroadcastTransport, WebSocketTransport } from '@kino/kdp';

/** How often a connect screen re-checks for a Twin while nothing is connected. */
export const TWIN_PROBE_INTERVAL_MS = 3000;

export interface TwinProbe {
  /** A Twin tab answered on this origin's BroadcastChannel. */
  sameOrigin: boolean;
  /** A Twin answered over the relay at `wsUrl`. */
  relay: boolean;
}

/**
 * Is a KINO Twin there to connect to?
 *
 * A Twin tab can open or close at any time, so this re-probes on an interval
 * while `enabled`: the offer appears and disappears without a reload. Once a
 * connect attempt starts there is nothing new to learn until it lands back
 * on the connect screen, so the caller turns it off for that time.
 */
export function useTwinProbe(enabled: boolean, wsUrl: string | null): TwinProbe {
  const [sameOrigin, setSameOrigin] = useState(false);
  const [relay, setRelay] = useState(false);

  useEffect(() => {
    if (!enabled) return;
    let cancelled = false;
    const check = () => {
      void BroadcastTransport.probe().then((present) => {
        if (!cancelled) setSameOrigin(present);
      });
      if (wsUrl) {
        void WebSocketTransport.probe(wsUrl).then((present) => {
          if (!cancelled) setRelay(present);
        });
      }
    };
    check();
    const timer = setInterval(check, TWIN_PROBE_INTERVAL_MS);
    return () => {
      cancelled = true;
      clearInterval(timer);
    };
  }, [enabled, wsUrl]);

  return { sameOrigin, relay };
}
