import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { execa } from 'execa';
import { log } from '../log';
import { loadCapture, requireCaptureId } from './capture';
import { publishDerived } from './derive';
import { evenPixels, joinPages, loadWiggleFrames } from './wiggle';
import { alreadyRendered, FFMPEG_KILL_SIGNAL, resolveFfmpegPath, WIGGLE_MP4_TIMEOUT_MS } from './wiggleMp4';
import type { JobCtx, JobPayload } from './types';

/**
 * `render-gif`: the wiggle as an animated GIF (#340).
 *
 * The file a guest can drop into a chat that plays neither WebP nor an inline
 * MP4. Produced on first request, like the MP4: most captures are never asked
 * for one, and a GIF is the largest of the three for the same picture.
 *
 * One pass of the sequence, looping forever: a GIF loops by itself, so the
 * MP4's four repeats would be four times the bytes for the same motion.
 *
 * 640 wide. GIF has no inter-frame prediction worth the name and 256 colours a
 * frame, so bytes go with the area: the 960 px sequence came out near 3 MB,
 * which a chat app recompresses or refuses. One palette for the whole file
 * (`stats_mode=full`), built from these frames, and ordered dither: error
 * diffusion puts a different noise pattern on each frame and the still parts
 * of a wiggle crawl.
 */
export const WIGGLE_GIF_WIDTH = evenPixels(640);
export const WIGGLE_GIF_DITHER = 'bayer:bayer_scale=3';

export async function renderWiggleGif(payload: JobPayload, ctx: JobCtx): Promise<void> {
  const captureId = requireCaptureId(payload);
  const capture = await loadCapture(ctx.db, captureId);
  const wiggle = await loadWiggleFrames(ctx, capture);

  const width = Math.min(WIGGLE_GIF_WIDTH, wiggle.width);
  const height = evenPixels((wiggle.height * width) / wiggle.width);

  const producer = {
    job: 'render-gif',
    encoder: 'ffmpeg/gif',
    width,
    dither: WIGGLE_GIF_DITHER,
    fps: wiggle.fps,
    order: wiggle.order,
    calibrationVersion: wiggle.calibrationVersion,
    aligned: wiggle.aligned,
    measured: wiggle.measured,
    ...(wiggle.crop === null ? {} : { crop: wiggle.crop }),
    look: capture.look,
  };
  if (await alreadyRendered(ctx, captureId, producer, 'gif')) {
    log.info('wiggle gif already rendered with these settings; skipped', { captureId });
    return;
  }

  const ffmpegPath = await resolveFfmpegPath();
  const dir = await mkdtemp(join(tmpdir(), `kino-gif-${captureId}-`));
  const outputPath = join(dir, 'wiggle.gif');
  let body: Buffer;
  try {
    await execa(
      ffmpegPath,
      [
        '-hide_banner',
        '-loglevel',
        'error',
        '-y',
        '-f',
        'rawvideo',
        '-pix_fmt',
        'rgb24',
        '-video_size',
        `${wiggle.width}x${wiggle.height}`,
        '-framerate',
        String(wiggle.fps),
        '-i',
        '-',
        '-filter_complex',
        `scale=${width}:${height}:flags=lanczos,split[a][b];[a]palettegen=stats_mode=full[p];[b][p]paletteuse=dither=${WIGGLE_GIF_DITHER}`,
        '-r',
        String(wiggle.fps),
        '-an',
        // 0: loop forever.
        '-loop',
        '0',
        outputPath,
      ],
      {
        input: joinPages(wiggle),
        timeout: WIGGLE_MP4_TIMEOUT_MS,
        killSignal: FFMPEG_KILL_SIGNAL,
      },
    );
    body = await readFile(outputPath);
  } finally {
    await rm(dir, { recursive: true, force: true });
  }

  await publishDerived(ctx, capture, {
    name: 'wiggle.gif',
    role: 'gif',
    mime: 'image/gif',
    body,
    width,
    height,
    producer,
  });
}
