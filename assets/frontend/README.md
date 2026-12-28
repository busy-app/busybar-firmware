# Local Web
This directory contains the source code for the web interface of BUSY Bar.

## Setup
- Node v20.19.0 or later is required.
- pnpm v9.12.3 or later is required.

## Development
Install dependencies with `pnpm install` in the `assets/frontend` directory. Use `pnpm dev` to start a development server.

### Constants
- Constants used in more than one file go in `constants/`, one file per domain. They are auto-imported by Nuxt.
- Prefix every name with its domain, e.g. `LINKS_BAR_USB`, `DRAW_TOOL_WORKSPACE_WIDTH`.
- Files contain only `export const CONST_NAME = ...`. ESLint rejects imports and functions there.
- Values derived from other values or runtime data are functions in `util/`. If they depend on reactive state, call them in a `computed` and pass the reactive value in as an argument.
- Import a constant explicitly if it is directly followed by `/`, `%`, `=` or `!` (`SOME_CONST / 2`, `SOME_CONST === x`): Nuxt auto-imports can miss it, and it then fails only at runtime.
- Code that also runs in `workers/` must import constants explicitly, since auto-imports don't work in workers.

### Linting
`pnpm lint` runs ESLint, the type check and [knip](https://knip.dev/) (unused files, exports and dependencies). Run one of them with `pnpm lint/eslint`, `pnpm lint/tsc` or `pnpm lint/knip`.

knip relies on the generated `.nuxt` directory. If it reports most of the project as unused, run `pnpm install` to regenerate it.

### Building
1. Commit the files you've changed.
2. Rebuild the frontend with `pnpm build`.
3. Commit the new build files with the commit message `frontend: build`.