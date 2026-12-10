// The Roll upload queue: backlog, drain timer and the UPLOAD_QUEUE_STATUS report.

import type { MockKinoDevice } from '../MockKinoDevice';
import { UPLOAD_TICK_MS } from './model';

// ---- upload queue (04 §7 Network/Roll) ----

export function setUploadBacklog(d: MockKinoDevice, on: boolean) {
  stopUploadDrain(d);
  if (!on) {
    d.uploads = { ...d.uploads, pending: 0, uploading: 0, failed: 0 };
    return;
  }
  d.uploads = { pending: 12, uploading: 1, failed: 2, uploaded: d.uploads.uploaded };
  d.log('P4', 'upload queue backed up — 12 pending, 2 failed');
  armUploadDrain(d);
}

/** Schedule the next automatic drain step, replacing any pending one. */
export function armUploadDrain(d: MockKinoDevice) {
  stopUploadDrain(d);
  if (d.uploads.pending + d.uploads.uploading === 0) return;
  d.uploadTimer = setTimeout(() => {
    d.uploadTimer = null;
    d.tickUploads();
  }, UPLOAD_TICK_MS);
}

export function stopUploadDrain(d: MockKinoDevice) {
  if (d.uploadTimer) clearTimeout(d.uploadTimer);
  d.uploadTimer = null;
}

export function uploadQueueReport(d: MockKinoDevice) {
  const q = d.uploads;
  // The nine fields `queue_object()` emits (kdp_net.c). `pending` is the
  // active window and this device's card holds nothing beyond it, so
  // `cardPending` is 0 with the scan complete; `halted` is the credential,
  // not the jobs — an expired token stops the queue without failing any of
  // them; `lastError` is the last thing the server said, or null.
  return {
    pending: q.pending,
    uploading: q.uploading,
    failed: q.failed,
    uploaded: q.uploaded,
    cardPending: 0,
    scanComplete: true,
    draining: d.uploadTimer !== null,
    halted: d.scenarios.rollTokenExpired,
    lastError: d.scenarios.rollTokenExpired
      ? 'HTTP 401: device token expired'
      : d.scenarios.rollServerUnreachable
        ? 'connect: no route to host'
        : q.failed > 0
          ? 'HTTP 503: upload refused'
          : null,
  };
}
