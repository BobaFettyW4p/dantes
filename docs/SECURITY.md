# Security notes for reviewers

Every claim names the file it comes from. If code and this page disagree, the code is right: fix the page.

## Trust boundaries
- Sandbox agents run with permission checks skipped. The container is their boundary: no Docker, Slurm, Postgres or network smoke tests (`CLAUDE.md`).
- Agents have no git credentials and never push, open PRs or touch `main` (`CLAUDE.md`, "Working rules"). A person merges.
- `.claude/settings.json` is for interactive and auto-mode sessions on a developer machine only. It does not govern sandbox agents.
  It allows build, test, format, `scripts/verify.sh`, read-only git, `git add` and `git commit`. It denies `git push`, `gh`, `curl`, `wget`, `sudo`, `rm -rf` and reading `.env*` and `~/.ssh`. Everything else prompts.
- The only network client in C++ is `dantes-backfill`, which reads public Coinbase REST candles over libcurl with timeouts (`apps/backfill/main.cpp`). It sends no credentials.

## Secrets
- No credentials are committed. The Coinbase endpoints used are public.
- The Postgres DSN comes from `--dsn` or `DANTES_PG_DSN` (`tools/dantes/src/dantes_cli/cli.py`, `_cmd_publish`).
- `docker-compose.slurm.yml` has a local-only default DB password (`SLURM_DB_PASSWORD`, default `slurm`). Never reuse it elsewhere.

## Untrusted input and where it is checked
- **Coinbase REST candles:** `parse_candles` (`src/coinbase_rest.cpp`) parses with simdjson and rejects non-JSON, non-array rows and rows that are not 6 numbers.
- **Cratchet captures:** read through `cratchet::capture_range_reader` and its parser (`src/capture_trades.cpp`). Frames that fail to parse, or whose price or size does not convert, are counted in `bad_frames` and skipped; read exceptions become `ErrorCode::io`.
- **Manifest lines:** `src/manifest.cpp` rejects unknown fields, wrong types, non-finite or out-of-range numbers, bad bar sizes and timestamps, and non-positive `initial_cash`. An unknown strategy is an error (`src/strategy.cpp`).
- **Product names:** `validate_key` in `src/binary_bar_store.cpp` allows only 1-16 characters of `[A-Za-z0-9_-]`, so a product cannot escape the bar directory. The crosscheck CLI has its own `PRODUCT_RE` (`tools/dantes/src/dantes_cli/crosscheck.py`).
- **Sweep specs:** `parse_spec` (`tools/dantes/src/dantes_cli/sweep.py`) uses `yaml.safe_load`, restricts `name` to `[A-Za-z0-9._-]`, checks bar and timestamps, and allows only numeric constants in constraints (parsed as an AST, never `eval`ed). Manifest lines come from `json.dumps`.
- **`sbatch` scripts:** `render_run_sbatch` and `render_aggregate_sbatch` (`sweep.py`) interpolate only the validated sweep id, an integer, and paths. `slurm.py` runs `subprocess.run` with an argument list and no shell.
- **SQL:** `publish.py` uses `%s` placeholders for every value (`DDL_SWEEP`, `DDL_RUN`, the `DELETE`), and the sweep id is checked against `_SWEEP_ID_RE`.

## Must never be added
- New dependencies without being asked (`CLAUDE.md`; `vcpkg.json`, `ports/cratchet/`).
- Authenticated exchange endpoints, API keys or order placement. This repo reads public data only.
- Wall-clock reads in engine output. Engine code has none; `steady_clock` appears only for request pacing in `apps/backfill/main.cpp`. The Python CLI reads UTC time only for sweep ids and monitor/crosscheck dates (`cli.py`).
- SQL or shell strings built by concatenation or f-strings with external values.

## Known gaps
- `dantes-backfill --force` and `--dry-run` skip the store read, so a product name is placed in the candle URL before `validate_key` sees it (`apps/backfill/main.cpp`, `backfill_product`; `build_candles_url` in `src/coinbase_rest.cpp` does no escaping). The operator supplies it and a bad name fails at the store write, but the request is already sent.
- `sweep.py` checks only that `product` is a non-empty string. A bad name is caught at run time by the bar store, not when the sweep is submitted.
- `DANTES_CLUSTER_ROOT`, `DANTES_RESULTS_ROOT` and `DANTES_DATA_ROOT` go unquoted into the sbatch scripts and manifest (`cli.py`, `sweep.py`). They are operator-set environment, not external input, but they are not validated.
- `--base-url` for `dantes-backfill` accepts any URL (`apps/backfill/main.cpp`).

## Reviewer checklist for a diff
- [ ] No new dependency, `vcpkg.json` baseline change or cratchet `REF` bump that was not requested.
- [ ] No credentials, `.env*` or tokens; no new network endpoint, and nothing authenticated.
- [ ] External strings are validated at the boundary; no SQL or shell built by concatenation.
- [ ] No wall-clock read, unordered iteration or unfixed float format in engine output.
- [ ] Nothing outside a `BarStore` implementation touches the on-disk bar layout.
- [ ] `.claude/settings.json` changes do not loosen the deny list or claim to bind sandbox agents.
- [ ] Tests cover the changed behaviour and `scripts/verify.sh fast` passes.
