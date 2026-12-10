/** How long a download's object URL is kept after the click: the save starts asynchronously. */
export const REVOKE_AFTER_MS = 5000;

/** The one place Studio hands a blob to the browser's downloads. */
export function downloadBlob(filename: string, blob: Blob) {
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), REVOKE_AFTER_MS);
}

/**
 * The line shown after a save. The browser gives a page no completion event
 * and no path, so this names the file and the folder it goes to by default.
 */
export function savedLine(filename: string): string {
  return `Saved ${filename} to Downloads.`;
}

export function downloadText(filename: string, text: string, mime = 'text/plain') {
  downloadBlob(filename, new Blob([text], { type: mime }));
}

export function downloadJson(filename: string, value: unknown) {
  downloadText(filename, JSON.stringify(value, null, 2), 'application/json');
}
