import { useEffect, useRef } from 'react';
import type { ReactNode } from 'react';

/**
 * One question, two buttons. The page in a 2 px frame on a scrim, 24 px off a
 * block of acid, as a dialog is on the glass; no title bar. Cancel is
 * focused; the confirming button is in the fault colour only when the action
 * cannot be undone for someone else (End Roll).
 */
export function ConfirmSheet({
  open,
  children,
  confirmLabel,
  cancelLabel = 'Cancel',
  warning = false,
  onConfirm,
  onCancel,
}: {
  open: boolean;
  children: ReactNode;
  confirmLabel: string;
  cancelLabel?: string;
  warning?: boolean;
  onConfirm: () => void;
  onCancel: () => void;
}) {
  const ref = useRef<HTMLDialogElement>(null);
  const cancelRef = useRef<HTMLButtonElement>(null);

  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    if (open && !el.open) {
      el.showModal();
      cancelRef.current?.focus();
    } else if (!open && el.open) {
      el.close();
    }
  }, [open]);

  return (
    <dialog className="c-dialog" ref={ref} onCancel={(e) => { e.preventDefault(); onCancel(); }}>
      <div>{children}</div>
      <div className="c-dialog-actions">
        <button
          type="button"
          className={`c-button${warning ? ' c-button--warning' : ''}`}
          onClick={onConfirm}
        >
          {confirmLabel}
        </button>
        <button type="button" className="c-button c-button--outline" ref={cancelRef} onClick={onCancel}>
          {cancelLabel}
        </button>
      </div>
    </dialog>
  );
}
