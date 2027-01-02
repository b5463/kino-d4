import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { execa } from 'execa';
import { and, eq } from 'drizzle-orm';
import { assets } from '../db/schema';
import { log } from '../log';
import { loadCapture, requireCaptureId } from './capture';
import { publishDerived } from './derive';
import { joinPages, loadWiggleFrames, WIGGLE_MP4_CRF, WIGGLE_MP4_LOOPS } from './wiggle';
import type { JobCtx, JobPayload } from './types';

/**
 * `render-wiggle-mp4` — the wiggle as a video, for taking out of the app
 * (03 §15, 05 §19 role `wiggle-mp4`).
 *
 * The WebP is what plays in the feed; this is what survives being sent to
 * somebody. Chat apps, camera rolls and social uploads all accept H.264 in MP4
 * and most of them will not animate a WebP, so the same six frames exist twice on
 * purpose.
 *
 * ## Not enqueued at capture-complete
 *
 * Nothing queues this job yet. It is the heaviest render the platform has and the
 * least often wanted — a party produces hundreds of captures and a handful of
 * downloads — so it is produced on first request rather than for every capture on
 * the off chance (03 §19's job list is what the platform *can* run, not what it
 * must). The enqueue site belongs to the request path, not here.
 *
 * ## The encode
 *
 * Frames go in as `rawvideo` on stdin: they are already decoded and resized by
 * `loadWiggleFrames`, so nothing is compressed on the way into x264 and the file
 * a guest downloads carries exactly one generation of loss.
 *
 * The repeat is ffmpeg's `loop` filter rather than four copies of the pixels in
 * the pipe: at 960×720 RGB a frame is 2 MB, and piping 24 of them would move
 * 50 MB through a socket to say the same thing as `loop=loop=3`. `-r` is set on
 * the output as well as `-framerate` on the input, so the timestamps ffmpeg writes
 * are the frame rate asked for rather than whatever the filter graph inferred.
 *
 * `-movflags +faststart` moves the `moov` atom to the front, which is what lets a
 * browser start playing before the whole file has arrived — and it is also why the
 * output goes to a temp file rather than a pipe: faststart rewrites the container
 * after the last frame is written, so it needs an output it can seek.
 *
 * ## Where the binary comes from
 *
 * `FFMPEG_PATH` if the operator set it; `ffmpeg-static` otherwise. See
 * `resolveFfmpegPath`.
 */
/** The variable an operator points at their own ffmpeg. */
const FFMPEG_PATH_VAR = 'FFMPEG_PATH';

/**
 * The signal a timed-out encode is killed with.
 *
 * SIGKILL rather than SIGTERM, and the reason is what a timeout means here: the
 * encode is *already* not responding on the schedule it should. A polite signal
 * to a process that is wedged on a pipe read costs another `forceKillAfterDelay`
 * before the slot comes back, and the output is discarded either way — the temp
 * directory goes in the `finally` below whether ffmpeg finished or not.
 */
export const FFMPEG_KILL_SIGNAL = 'SIGKILL';

/**
 * How long one wigglegram encode may take before it is killed.
 *
 * Six 960×720 frames looped four times is 24 encoded frames — a fraction of a
 * second of x264 on any machine that can run this worker at all, and under two
 * seconds on the slowest one measured. Two minutes is therefore not a budget,
 * it is a diagnosis: an encode past it is not slow, it is stuck.
 *
 * It has to have a number at all because `execa` has no default timeout, and a
 * hung ffmpeg holds one of the worker's `JOB_CONCURRENCY` slots forever while
 * BullMQ's lock manager cheerfully renews its lock every 2.5 minutes. That many
 * of those and the worker is alive, idle and processing nothing. The S3 client's
 * own timeouts (`s3ClientOptions`) close the same hole for the jobs that stall
 * on a socket rather than on a subprocess.
 */
export const WIGGLE_MP4_TIMEOUT_MS = 2 * 60 * 1000;

/**
 * x264's `-preset slow`, against a default of `medium`.
 *
 * The preset is a time-for-bytes dial, and here the time is free: 24 encoded
 * frames of 960x720 is ~0.2 s at `medium` and ~0.5 s at `slow` on the reference
 * box, inside a job whose own timeout is two minutes. What it buys is roughly
 * 8–12 % off a file whose entire purpose is to be sent to somebody over a
 * party's uplink.
 *
 * Not `veryslow`: another ~2x of time for a couple of per cent, and the encode
 * holds a concurrency slot while it runs.
 */
export const WIGGLE_MP4_PRESET = 'slow';

/**
 * H.264 Baseline, level 3.1, and no audio track.
 *
 * ## Baseline
 *
 * This file exists to leave the app: a share sheet, a chat app, a camera roll,
 * a `<video>` in a browser somebody else chose. Baseline is the profile every
 * one of those decodes — including hardware decoders in old Android phones and
 * the strictest of the messaging apps' re-encoders, which is the difference
 * between a wiggle that plays and a grey box with a spinner.
 *
 * It costs bytes: no CABAC and no B-frames is ~10–15 % larger at the same CRF.
 * On a 24-frame 960x720 clip that is a few tens of kB on a file of a few
 * hundred, which is worth paying for a file that plays everywhere. (The feed's
 * animated WebP is the one that is optimised for size; this is the one that is
 * optimised for compatibility.)
 *
 * ## Level 3.1
 *
 * Level is the decoder's capability contract, and it has to *cover* the stream:
 * 3.1 permits 1280x720 at 30 fps, so 960x720 at 10 fps sits well inside it.
 * Naming it rather than letting x264 infer one means a decoder can refuse or
 * accept the file up front instead of discovering the answer mid-stream.
 *
 * ## `-an`
 *
 * There is no audio input — the frames come in over a `rawvideo` pipe — so this
 * changes no bytes. It is stated so that ffmpeg cannot go looking: without it,
 * a future filter graph or input that carries a track would silently add an
 * audio stream to a wigglegram.
 */
export const WIGGLE_MP4_PROFILE = 'baseline';
export const WIGGLE_MP4_LEVEL = '3.1';

/**
 * The ffmpeg binary to run: `FFMPEG_PATH` when the operator set it, the bundled
 * `ffmpeg-static` build otherwise.
 *
 * Two reasons the environment wins, and neither is style.
 *
 * 1. **`-c:v libx264` is mandated (03 §15) and libx264 is GPL.** A deployment that
 *    distributes this worker has a licence obligation over that binary, and it is
 *    the operator's to discharge — with a build they chose and can account for.
 *    Baking `ffmpeg-static`'s prebuilt download in as the only option would make
 *    this repository's dependency graph the thing that ships the GPL component.
 *    (Discharged in issue #22: the worker image uses Debian's ffmpeg and drops
 *    the npm binaries; THIRD_PARTY_NOTICES.md carries the source offer.)
 * 2. **`ffmpeg-static` downloads its binary in a postinstall script.** As a hard
 *    requirement, that turns a restricted-egress `npm ci` into a failed install
 *    for all seven workspaces over a dependency six of them never use. So the
 *    import is *dynamic*: with `FFMPEG_PATH` set, this function never loads the
 *    module at all, and `npm ci --ignore-scripts` is enough to run the worker.
 *
 * `ffmpeg-static` stays in `dependencies` so a developer with no ffmpeg on their
 * machine still gets working renders from a plain `npm install`.
 *
 * The path is not validated here beyond being non-blank: a wrong path fails on
 * the first `execa` call with ffmpeg's own error, which says more than a
 * stat-based guess would.
 */
export async function resolveFfmpegPath(env: NodeJS.ProcessEnv = process.env): Promise<string> {
  const configured = env[FFMPEG_PATH_VAR];
  // A blank value counts as unset, the same rule `loadWorkerConfig` uses, so an
  // empty line in a .env file falls back instead of exec'ing "".
  if (typeof configured === 'string' && configured.trim() !== '') return configured.trim();

  const { default: bundled } = await import('ffmpeg-static');
  if (bundled === null) {
    throw new Error(
      `ffmpeg-static has no binary for this platform: set ${FFMPEG_PATH_VAR} to an ` +
        'ffmpeg built with libx264',
    );
  }
  return bundled;
}

/** Key order differs between a fresh object and one read back from jsonb. */
function stable(value: unknown): string {
  if (Array.isArray(value)) return `[${value.map(stable).join(',')}]`;
  if (typeof value === 'object' && value !== null) {
    const entries = Object.entries(value as Record<string, unknown>)
      .filter(([, v]) => v !== undefined)
      .sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0))
      .map(([k, v]) => `${JSON.stringify(k)}:${stable(v)}`);
    return `{${entries.join(',')}}`;
  }
  return JSON.stringify(value) ?? 'null';
}

export async function alreadyRendered(
  ctx: JobCtx,
  captureId: string,
  producer: Record<string, unknown>,
  role: 'wiggle-mp4' | 'gif' = 'wiggle-mp4',
): Promise<boolean> {
  const [existing] = await ctx.db
    .select({ producer: assets.producer })
    .from(assets)
    .where(
      and(
        eq(assets.captureId, captureId),
        eq(assets.role, role),
        eq(assets.status, 'ready'),
      ),
    )
    .limit(1);
  if (existing === undefined || existing.producer === null) return false;
  // `publishDerived` adds these two on the way in.
  const { renderer: _renderer, role: _role, ...stored } = existing.producer as Record<string, unknown>;
  return stable(stored) === stable(producer);
}

export async function renderWiggleMp4(payload: JobPayload, ctx: JobCtx): Promise<void> {
  const captureId = requireCaptureId(payload);
  const capture = await loadCapture(ctx.db, captureId);
  const wiggle = await loadWiggleFrames(ctx, capture);

  const producer = {
    job: 'wiggle-mp4',
    encoder: 'ffmpeg/x264',
    crf: WIGGLE_MP4_CRF,
    preset: WIGGLE_MP4_PRESET,
    profile: WIGGLE_MP4_PROFILE,
    level: WIGGLE_MP4_LEVEL,
    loops: WIGGLE_MP4_LOOPS,
    fps: wiggle.fps,
    // The frame sequence: loop and direction change it and nothing else here does.
    order: wiggle.order,
    // Same calibration identity as the WebP's — the two files must be the
    // same wigglegram, and this is how a reader checks they were. `look` is
    // recorded, never applied (the P4 bakes it into the JPEGs).
    calibrationVersion: wiggle.calibrationVersion,
    aligned: wiggle.aligned,
    measured: wiggle.measured,
    ...(wiggle.crop === null ? {} : { crop: wiggle.crop }),
    look: capture.look,
  };

  // The same render again: skip the encode. A request for an MP4 that already
  // exists with these exact settings (a duplicate queue entry, a playback PATCH
  // that changed nothing) would otherwise hold a slot for a `-preset slow` run.
  if (await alreadyRendered(ctx, captureId, producer)) {
    log.info('wiggle mp4 already rendered with these settings; skipped', { captureId });
    return;
  }

  const ffmpegPath = await resolveFfmpegPath();

  const dir = await mkdtemp(join(tmpdir(), `kino-wiggle-${captureId}-`));
  const outputPath = join(dir, 'wiggle.mp4');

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
        // `size` is the sequence; `loop` is how many *extra* times to replay it.
        '-filter_complex',
        `loop=loop=${WIGGLE_MP4_LOOPS - 1}:size=${wiggle.order.length}:start=0`,
        '-r',
        String(wiggle.fps),
        '-an',
        '-c:v',
        'libx264',
        '-preset',
        WIGGLE_MP4_PRESET,
        '-profile:v',
        WIGGLE_MP4_PROFILE,
        '-level:v',
        WIGGLE_MP4_LEVEL,
        '-pix_fmt',
        'yuv420p',
        '-crf',
        String(WIGGLE_MP4_CRF),
        '-movflags',
        '+faststart',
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
    // The temp directory goes whether the encode worked or not: a failed render
    // is retried, and a worker that leaked a partial MP4 per attempt would fill
    // its disk on the one capture that never succeeds.
    await rm(dir, { recursive: true, force: true });
  }

  await publishDerived(ctx, capture, {
    name: 'wiggle.mp4',
    role: 'wiggle-mp4',
    mime: 'video/mp4',
    body,
    width: wiggle.width,
    height: wiggle.height,
    producer,
  });
}
