// Wire shapes for the Network / Roll / upload-queue command group
// (KDP 0xa0–0xa9, firmware-contract "Network / Roll / upload queue").
//
// These live in Studio rather than in `@kino/kdp` because the group is the
// newest part of the contract and its types were not frozen with the rest of
// the protocol package. The field names are the reference device's, verbatim.

export type WifiSecurity = 'wpa2' | 'wpa3' | 'open';

/**
 * One saved network as the camera reports it. `password` is always the mask
 * string — the passphrase never leaves the device (05 §13), so `hasPassword`
 * is the only way to know whether one is stored.
 */
export interface NetworkView {
  ssid: string;
  password: string;
  hasPassword: boolean;
  security: WifiSecurity;
  autoJoin: boolean;
  lastSeen: number | null;
}

export interface NetworkListResponse {
  networks: NetworkView[];
}

export interface NetworkStatus {
  state: 'connected' | 'connecting' | 'disconnected';
  ssid: string | null;
  ip: string | null;
  rssi: number | null;
  since: number | null;
  internet: boolean;
  /**
   * Why the radio is where it is, beyond the Studio interface (firmware
   * kdp_net.c, net_reason_name): `NONE`, `AUTH_FAILED` (the saved password was
   * refused), `NETWORK_NOT_FOUND`, `ASSOC_FAILED`, `DHCP_TIMEOUT`, … Absent on
   * the simulated camera and on older firmware.
   */
  reason?: string;
}

/**
 * `password` is optional on purpose: an update that omits it keeps the stored
 * one, because the host never had it to send back.
 */
export interface NetworkSetRequest {
  ssid: string;
  password?: string;
  security?: WifiSecurity;
  autoJoin?: boolean;
}

export interface UploadQueueReport {
  pending: number;
  uploading: number;
  failed: number;
  uploaded: number;
  /** True while the device is actively working the queue. */
  draining: boolean;
}

export interface UploadQueueRetryResponse {
  ok: boolean;
  retried: number;
  queue: UploadQueueReport;
}

/** `UPLOAD_ENQUEUE` — "push to Roll" for one capture already on the card. */
export interface UploadEnqueueResponse {
  ok: boolean;
  captureId: string;
  queue: UploadQueueReport;
}

export interface RollInfo {
  rollId: string;
  slug: string;
  guestUrl: string;
  name: string;
  /** `ROLL_CREATE` makes the device the host; `ROLL_JOIN` makes it a guest. */
  role: 'host' | 'guest';
  joinedAt: number;
}

/** `roll` is null rather than omitted when the camera is not on a Roll. */
export interface RollView {
  active: boolean;
  roll: RollInfo | null;
  queue: UploadQueueReport;
}

export interface RollCreateResponse {
  rollId: string;
  slug: string;
  guestUrl: string;
  name: string;
  role: 'host' | 'guest';
}

/** Server-published Roll assignment written to the camera over ROLL_JOIN. */
export interface PublishedRollJoinRequest {
  slug: string;
  rollId: string;
  guestUrl: string;
  name: string;
  role: 'host' | 'guest';
  uploadScope: 'upload';
}
