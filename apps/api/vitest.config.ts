import { defineConfig } from 'vitest/config';

export default defineConfig({
  test: {
    // Loads infra/.env before any test module is imported, so the file
    // documented in infra/.env.example actually takes effect.
    setupFiles: ['./tests/setup-env.ts'],
    /**
     * These suites run against a real Postgres, Redis and MinIO, and the PIN
     * ones run scrypt, so a test is bounded by round trips, not by CPU.
     * Vitest's 5 s default is a coin flip on a cold connection; 30 s is long
     * enough to be uninteresting and short enough that a hang still fails.
     */
    testTimeout: 30_000,
    hookTimeout: 30_000,
  },
});
