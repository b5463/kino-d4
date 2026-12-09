import { useState } from 'react';
import { Button, Panel } from '@kino/design-system';
import { hostLinkUrl } from '../../api/hostSession';
import { Confirm } from './Confirm';

/**
 * The host link: the key to one roll.
 *
 * The token arrives in a URL fragment, is traded for a session cookie and is
 * not kept by this browser (`api/hostSession.ts`). So the whole link can be
 * shown only on the page load that received it. Everything here follows from
 * that: the link is offered for copying while the page still has it, the host
 * is told once to save it, and a host who has lost or leaked it can replace it
 * from any device that is still signed in.
 */

export const HOST_LINK_WARNED_KEY = 'kino.hostLinkWarned';

function read(key: string): string | null {
  try {
    return window.localStorage.getItem(key);
  } catch {
    return null;
  }
}

function write(key: string, value: string): void {
  try {
    window.localStorage.setItem(key, value);
  } catch {
    // A browser refusing storage still gets the warning, every load.
  }
}

async function copy(text: string): Promise<boolean> {
  try {
    await navigator.clipboard.writeText(text);
    return true;
  } catch {
    return false;
  }
}

/** The header control: one button, and the link in the open if copying fails. */
export function CopyHostLink({ token }: { token: string }) {
  const [shown, setShown] = useState(false);
  const [copied, setCopied] = useState(false);
  const link = hostLinkUrl(token);

  return (
    <span className="host-copy">
      <Button
        size="sm"
        onClick={() => {
          void copy(link).then((ok) => {
            setCopied(ok);
            // A browser that refuses the clipboard (no permission, no HTTPS)
            // must still be able to hand the host the link.
            setShown(!ok);
          });
        }}
      >
        {copied ? 'Host link copied' : 'Copy host link'}
      </Button>
      {shown ? (
        <input
          className="host-copy-field"
          readOnly
          aria-label="Host link"
          value={link}
          onFocus={(event) => event.currentTarget.select()}
        />
      ) : null}
    </span>
  );
}

/**
 * The link to the phone's share sheet (Messages, Mail, Notes), so it ends up
 * somewhere that outlives this tab. No share sheet: copy it instead.
 */
export function SendHostLink({ token }: { token: string }) {
  const [note, setNote] = useState('');
  const link = hostLinkUrl(token);
  const send = async (): Promise<void> => {
    if (typeof navigator.share === 'function') {
      try {
        await navigator.share({ title: 'KINO Roll host link', url: link });
        setNote('');
        return;
      } catch (caught) {
        // A cancelled share is a decision, not a failure.
        if (caught instanceof DOMException && caught.name === 'AbortError') return;
      }
    }
    setNote(
      (await copy(link))
        ? 'Host link copied. Paste it into a message to yourself.'
        : 'Could not share or copy. Use Copy host link.',
    );
  };
  return (
    <>
      <Button size="sm" onClick={() => void send()}>
        Send to myself
      </Button>
      {note === '' ? null : (
        <span className="host-hint" role="status">
          {note}
        </span>
      )}
    </>
  );
}

/** Shown once per device until dismissed. It is one line because it is one fact. */
export function HostLinkWarning({ token }: { token: string }) {
  const [dismissed, setDismissed] = useState(() => read(HOST_LINK_WARNED_KEY) !== null);
  if (dismissed) return null;
  return (
    <p className="host-warn" role="note">
      <span>
        Save your host link now. This browser does not keep it. Lost it? Replace it under Roll
        setup while this device is still signed in.
      </span>
      <SendHostLink token={token} />
      <Button
        size="sm"
        onClick={() => {
          void navigator.clipboard?.writeText(hostLinkUrl(token)).catch(() => undefined);
          write(HOST_LINK_WARNED_KEY, new Date().toISOString());
          setDismissed(true);
        }}
      >
        Copy and dismiss
      </Button>
      <Button
        size="sm"
        variant="ghost"
        onClick={() => {
          write(HOST_LINK_WARNED_KEY, new Date().toISOString());
          setDismissed(true);
        }}
      >
        Dismiss
      </Button>
    </p>
  );
}

/** A link this page was just handed, in the open, with the two ways to keep it. */
export function HostLinkOnce({ token }: { token: string }) {
  return (
    <div className="host-link-once">
      <input
        className="host-copy-field"
        readOnly
        aria-label="Host link"
        value={hostLinkUrl(token)}
        onFocus={(event) => event.currentTarget.select()}
      />
      <p className="host-field">
        <CopyHostLink token={token} /> <SendHostLink token={token} />
      </p>
    </div>
  );
}

export function HostAccessPanel({
  token,
  remembered,
  busy = false,
  onRemember,
  onSignOut,
  onReplace,
}: {
  /** The link's token, when this page load has it. */
  token?: string;
  remembered: boolean;
  busy?: boolean;
  onRemember: (remember: boolean) => void;
  onSignOut: () => void;
  /** Replaces the link on the server and answers the new token. */
  onReplace?: () => Promise<string>;
}) {
  const [asking, setAsking] = useState(false);
  const [replacing, setReplacing] = useState(false);
  const [replaced, setReplaced] = useState<string | null>(null);
  const [failed, setFailed] = useState('');

  const replace = (): void => {
    if (onReplace === undefined) return;
    setReplacing(true);
    setFailed('');
    onReplace()
      .then((next) => {
        setReplaced(next);
        setAsking(false);
      })
      .catch((caught: unknown) => {
        setFailed(
          `The link was not replaced. The old one still works. Try again. (${caught instanceof Error ? caught.message : String(caught)})`,
        );
      })
      .finally(() => setReplacing(false));
  };

  return (
    <Panel title="Host access">
      {replaced !== null ? (
        <div role="status">
          <p>
            <b>New host link.</b> The old one no longer works. This device stays signed in. Save
            the new link now: it is shown here once.
          </p>
          <HostLinkOnce token={replaced} />
        </div>
      ) : token !== undefined ? (
        <>
          <p>The host link opens this dashboard. Anyone who has it can hide, delete and download.</p>
          <p className="host-field">
            <CopyHostLink token={token} /> <SendHostLink token={token} />
          </p>
        </>
      ) : (
        <p>
          This device is signed in. The host link itself is not kept here. Need a link to save or
          to give a co-host? Replace it below.
        </p>
      )}

      {onReplace === undefined ? null : (
        <div className="host-rotate">
          <Confirm
            open={asking}
            title="Replace host link"
            body={
              <>
                The old link stops working at once, for everyone who has it. This device stays
                signed in. Other signed-in devices are signed out. You get the new link here, once.
              </>
            }
            confirmLabel="Replace the link"
            openLabel={replaced === null ? 'Lost or shared it? Replace host link…' : 'Replace host link again…'}
            variant="default"
            busy={busy || replacing}
            onOpen={() => setAsking(true)}
            onCancel={() => setAsking(false)}
            onConfirm={replace}
          />
          {failed === '' ? null : <p className="roll-alert" role="alert">{failed}</p>}
        </div>
      )}

      <p className="host-check">
        <label>
          <input
            type="checkbox"
            checked={remembered}
            onChange={(event) => onRemember(event.target.checked)}
          />
          Keep me signed in on this device
        </label>
      </p>
      <p className="host-hint">
        {remembered
          ? 'Signed in on this device for 30 days. On a borrowed machine, sign out when you are done.'
          : 'Off: closing the browser signs you out. You need the host link to get back in.'}
      </p>
      <p className="host-rotate">
        <Button variant="danger" onClick={onSignOut}>
          Sign out
        </Button>
      </p>
    </Panel>
  );
}
