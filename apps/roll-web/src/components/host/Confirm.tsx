import type { ReactNode } from 'react';
import { Button, ToolbarFrame } from '@kino/design-system';

/** A destructive action that asks first, in the panel, with no browser dialog. */
export function Confirm({
  open,
  title,
  body,
  confirmLabel,
  busy,
  onConfirm,
  onCancel,
  onOpen,
  openLabel,
  openDisabled,
  variant = 'danger',
  size,
}: {
  open: boolean;
  title: string;
  body: ReactNode;
  confirmLabel: string;
  busy: boolean;
  onConfirm: () => void;
  onCancel: () => void;
  onOpen: () => void;
  openLabel: string;
  openDisabled?: boolean;
  variant?: 'danger' | 'default';
  size?: 'sm';
}) {
  if (!open) {
    return (
      <Button variant={variant} size={size} disabled={openDisabled === true || busy} onClick={onOpen}>
        {openLabel}
      </Button>
    );
  }
  return (
    <div className="host-confirm" role="group" aria-label={title}>
      <p>{body}</p>
      <ToolbarFrame aria-label={title}>
        <Button variant="danger-solid" disabled={busy} onClick={onConfirm}>
          {confirmLabel}
        </Button>
        <Button disabled={busy} onClick={onCancel}>
          Cancel
        </Button>
      </ToolbarFrame>
    </div>
  );
}
