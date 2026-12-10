// ESLint for the TypeScript workspaces. `npm run lint` runs tsc per workspace
// and then this, once, from the root.
//
// The rule set is the typescript-eslint recommended set (no type information,
// so it stays fast) plus the two React hooks rules. It is a bug net, not a
// style guide: nothing here reformats a file, and there is no Prettier.
import js from '@eslint/js';
import reactHooks from 'eslint-plugin-react-hooks';
import tseslint from 'typescript-eslint';

export default tseslint.config(
  {
    ignores: [
      '**/node_modules/**',
      '**/dist/**',
      '**/dist-electron/**',
      '**/build/**',
      '**/coverage/**',
      'test-results/**',
      'playwright-report/**',
      'graphify-out/**',
      // Local agent and tool state, gitignored.
      '.cache/**',
      '.claude/**',
      '.superpowers/**',
      'firmware/**',
      'hardware/**',
    ],
  },
  {
    files: ['apps/**/*.{ts,tsx}', 'packages/**/*.{ts,tsx}', 'infra/**/*.ts'],
    extends: [js.configs.recommended, ...tseslint.configs.recommended],
    plugins: { 'react-hooks': reactHooks },
    linterOptions: { reportUnusedDisableDirectives: 'error' },
    rules: {
      'react-hooks/rules-of-hooks': 'error',
      'react-hooks/exhaustive-deps': 'error',
      // tsc already reports unused locals and parameters where a workspace
      // asks for it; here the rule covers the rest, with `_` as the opt-out.
      '@typescript-eslint/no-unused-vars': [
        'error',
        { argsIgnorePattern: '^_', varsIgnorePattern: '^_', caughtErrors: 'none', ignoreRestSiblings: true },
      ],
      // Off: every hit in this repository is `let x = <default>; try { x = ... }`,
      // a default set before a try so the name is assigned on every path. That
      // is not a bug, and tsc's definite-assignment check covers the real one.
      'no-useless-assignment': 'off',
    },
  },
);
