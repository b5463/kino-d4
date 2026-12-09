// Can this browser encode the wigglegram MP4? Apart from the encoder in
// mp4.ts so the Save menu can ask without loading mp4-muxer.

export const CODEC = 'avc1.42001f'; // H.264 baseline, level 3.1 — fine for 800×600

export async function mp4Supported(width: number, height: number): Promise<boolean> {
  if (typeof VideoEncoder === 'undefined') return false;
  try {
    const support = await VideoEncoder.isConfigSupported({
      codec: CODEC,
      width: width & ~1,
      height: height & ~1,
    });
    return support.supported === true;
  } catch {
    return false;
  }
}
