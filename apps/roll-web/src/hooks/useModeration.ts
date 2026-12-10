import { useState, type Dispatch, type SetStateAction } from 'react';
import type { HostApi, HostCaptureView } from '../api/hostClient';
import { TRASH_GRACE } from '../host/format';

export interface Moderation {
  moderate: (captureId: string, action: 'hide' | 'unhide' | 'delete') => Promise<void>;
  trash: (captureId: string) => void;
  restore: (captureId: string) => void;
  /** The capture the last Delete click trashed, which gets the Undo wording. */
  undoFor: string | null;
  trashNote: string | null;
}

/** Hide, unhide, delete and restore: optimistic, rolled back per capture on failure. */
export function useModeration({
  api,
  captures,
  setCaptures,
  run,
}: {
  api: HostApi;
  captures: HostCaptureView[];
  setCaptures: Dispatch<SetStateAction<HostCaptureView[]>>;
  /** The dashboard's busy wrapper. */
  run: (action: () => Promise<void>) => Promise<void>;
}): Moderation {
  // The capture the last Delete click trashed, which gets the Undo wording.
  const [undoFor, setUndoFor] = useState<string | null>(null);
  const [trashNote, setTrashNote] = useState<string | null>(null);

  const moderate = async (
    captureId: string,
    action: 'hide' | 'unhide' | 'delete',
  ): Promise<void> => {
    const before = captures.find((item) => item.captureId === captureId);
    setCaptures((items) =>
      items.map((item) =>
        item.captureId !== captureId
          ? item
          : action === 'delete'
            ? { ...item, deletedAt: new Date().toISOString(), visible: false }
            : { ...item, visible: action === 'unhide' },
      ),
    );
    try {
      const result =
        action === 'hide'
          ? await api.hide(captureId)
          : action === 'unhide'
            ? await api.unhide(captureId)
            : await api.deleteCapture(captureId);
      setCaptures((items) =>
        items.map((item) => (item.captureId === captureId ? { ...item, ...result } : item)),
      );
    } catch (caught) {
      // Only the two fields this click changed, on this one capture. A
      // whole-list snapshot threw away rows that arrived during the request.
      if (before !== undefined) {
        setCaptures((items) =>
          items.map((item) =>
            item.captureId === captureId
              ? { ...item, visible: before.visible, deletedAt: before.deletedAt }
              : item,
          ),
        );
      }
      throw caught;
    }
  };

  /**
   * Delete stays one click — a host moderating a party cannot afford a dialog
   * per tile — and the mis-tap is answered afterwards instead: the tile keeps
   * an Undo, every trashed capture keeps a Restore, and the trash holds for the
   * whole grace period, so there is nothing here that a mis-tap loses.
   */
  const trash = (captureId: string): void => {
    setUndoFor(captureId);
    setTrashNote(`In the trash. Kept for ${TRASH_GRACE}, then purged.`);
    void run(() => moderate(captureId, 'delete'));
  };

  const restore = (captureId: string): void => {
    const before = captures.find((item) => item.captureId === captureId);
    setCaptures((items) =>
      items.map((item) =>
        item.captureId === captureId ? { ...item, deletedAt: null, purgeAfter: null } : item,
      ),
    );
    if (undoFor === captureId) setUndoFor(null);
    setTrashNote(null);
    void run(async () => {
      try {
        const result = await api.restore(captureId);
        // Merged, not assigned. `restore` answers a ModerationView — four
        // fields — so assigning it over the row wiped `mode`, `capturedAt`,
        // `status` and `assets`, and the restored tile came back with an
        // undefined mode and an Invalid Date. Same merge the other three
        // moderation verbs already used.
        setCaptures((items) =>
          items.map((item) => (item.captureId === captureId ? { ...item, ...result } : item)),
        );
      } catch (caught) {
        if (before !== undefined) {
          setCaptures((items) =>
            items.map((item) =>
              item.captureId === captureId
                ? { ...item, deletedAt: before.deletedAt, purgeAfter: before.purgeAfter }
                : item,
            ),
          );
        }
        throw caught;
      }
    });
  };

  return { moderate, trash, restore, undoFor, trashNote };
}
