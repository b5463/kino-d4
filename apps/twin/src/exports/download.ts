/**
 * How long a download's object URL is kept after the click. Revoked in the
 * same task, a browser that starts the save asynchronously finds nothing to
 * read. Studio waits the same 5 s.
 */
export const REVOKE_AFTER_MS = 5000;

export function downloadBlob(name: string, blob: Blob): void {
  const url = URL.createObjectURL(blob);
  const anchor = document.createElement('a');
  anchor.href = url;
  anchor.download = name;
  anchor.click();
  setTimeout(() => URL.revokeObjectURL(url), REVOKE_AFTER_MS);
}

export function downloadText(name: string, text: string): void {
  downloadBlob(name, new Blob([text], { type: 'text/plain;charset=utf-8' }));
}
