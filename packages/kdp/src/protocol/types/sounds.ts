// KDP wire types: shutter sounds. Import through ../types.

// ---- Sounds ----
// Custom clips are stored on the device as 16 kHz mono 16-bit WAV. Studio
// converts whatever the user drops to that format before upload.

/**
 * Longest `SoundInfo.name` the device stores, in characters.
 *
 * A bound is needed because the name is written to a sidecar on the card next
 * to the clip, and the device has to know how much room to keep. It is stated
 * here so both ends check the same number: `SOUND_BEGIN` NACKs `BAD_NAME` for
 * anything longer rather than truncating, because a silently shortened name
 * comes back on the next `GET_SOUNDS` as a clip the host did not upload — and
 * the host has no way to tell that from a name it got wrong itself.
 */
export const SOUND_NAME_MAX = 32;

/** Ids match `^snd-[a-z0-9-]{1,19}$` (D18) — the same pattern firmware checks. */
export interface SoundInfo {
  id: string; // snd-<slug>
  /** 1..SOUND_NAME_MAX characters. Longer is a NACK, never a truncation. */
  name: string;
  sizeBytes: number;
  durationMs: number;
}

export interface SoundsResponse {
  custom: SoundInfo[];
  maxCustom: number;
  maxSoundKB: number;
}

export interface SoundBeginRequest {
  id: string;
  name: string;
  sizeBytes: number;
  durationMs: number;
}

export interface SoundBeginResponse {
  sessionId: number;
  chunkSize: number;
}
