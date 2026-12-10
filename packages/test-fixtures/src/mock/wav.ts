import { SOUND_SAMPLE_RATE } from '../deviceAudio';

/**
 * The header check `wav_probe()` makes (firmware/p4/main/wav_probe.c), with
 * its refusal strings: RIFF/WAVE, a `fmt ` chunk saying PCM, 16-bit, mono, at
 * SOUND_SAMPLE_RATE, and a `data` chunk. Null when the clip is playable.
 * Chunks are walked word-aligned and every read is bounded by the buffer,
 * never by the sizes the file declares.
 */
export function wavProbeWhy(head: Uint8Array): string | null {
  const tag = (at: number, four: string) =>
    head.length >= at + 4 && String.fromCharCode(head[at], head[at + 1], head[at + 2], head[at + 3]) === four;
  const rd16 = (at: number) => head[at] | (head[at + 1] << 8);
  const rd32 = (at: number) => (head[at] | (head[at + 1] << 8) | (head[at + 2] << 16) | (head[at + 3] << 24)) >>> 0;
  if (head.length < 12 || !tag(0, 'RIFF') || !tag(8, 'WAVE')) return 'not a RIFF/WAVE file';
  let haveFmt = false;
  let haveData = false;
  let format = 0;
  let channels = 0;
  let rate = 0;
  let bits = 0;
  let pos = 12;
  while (pos + 8 <= head.length) {
    const size = rd32(pos + 4);
    const body = pos + 8;
    const avail = head.length - body;
    if (tag(pos, 'fmt ')) {
      if (size < 16 || avail < 16) return 'header ends inside the fmt chunk';
      format = rd16(body);
      channels = rd16(body + 2);
      rate = rd32(body + 4);
      bits = rd16(body + 14);
      haveFmt = true;
    } else if (tag(pos, 'data')) {
      haveData = true;
      break;
    }
    const step = size + (size & 1);
    if (step > avail) break;
    pos = body + step;
  }
  if (!haveFmt) return 'no fmt chunk';
  if (format !== 1) return `not PCM (format ${format})`;
  if (bits !== 16) return 'not 16-bit PCM';
  if (channels !== 1) return 'not mono';
  if (rate !== SOUND_SAMPLE_RATE) return `sample rate is ${rate} Hz, need ${SOUND_SAMPLE_RATE}`;
  if (!haveData) return 'no data chunk';
  return null;
}
