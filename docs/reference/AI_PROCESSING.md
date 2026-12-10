# AI processing — rules, provenance, restrictions

KINO's aesthetic is the cheap compact camera: flash, grain, imperfect color, real texture. AI may help an image; it must never sterilize it into smartphone computational photography. These are the binding rules for any AI stage, plus the audited current state.

## Rules (binding)

1. **AI is optional, off by default.** Modes: `OFF` / `SUBTLE` / `CUSTOM`. Nothing generative applies silently.
2. **Originals are never touched.** Every AI output is a new derived asset next to the untouched original.
3. **No identity alteration.** Never replace faces, invent facial detail, change expressions/clothing, remove people, replace backgrounds, fake bokeh, or hallucinate detail. Face-aware work is local enhancement without identity change, behind explicit selection.
4. **Permitted, restrained:** mild denoise, detail recovery, careful upscale (1×/2×/4×, export-time, nondestructive), valid motion cleanup, highlight/shadow recovery, JPEG artifact reduction.
5. **Provenance is recorded:** source capture id, pipeline, profile, model/provider + version, strength/settings, export timestamp. Reproducible where possible.
6. **Privacy:** party photographs never leave for an external AI service without explicit configuration and consent. Provider abstraction must support local Studio, self-hosted, and external backends without coupling the pipeline to one vendor.
7. The output must still unmistakably look like it came from KINO.

## Current state

- No AI stage exists. The `ai-enhance` handler, its `kino-local-sharp` backend and the OFF / SUBTLE / CUSTOM gate were written, never had a producer (no route enqueued the job), sat unregistered in `apps/worker/src/experimental/`, and were deleted in 2026-12. Git history keeps them. `ai-enhance` stays in the worker's and the API's `JOB_NAMES`, and `enhanced-still` / `enhanced-wiggle` stay in the asset roles, so a stored row still parses.
- The deterministic KINO look (device recipes: tone, grain, vignette, LUT) is the non-AI character layer and must remain the default aesthetic; AI never substitutes for it.
