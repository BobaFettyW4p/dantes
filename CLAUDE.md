# Dantes: notes for coding agents

C++20 crypto backtester built on `cratchet::core`. Read `README.md` for the layout and
`PLAN.md` for the roadmap, architecture and task cards (`tasks/`). The card you were given
wins over this file for scope; this file wins for build commands.

## Environment

The toolchain (Clang 18, CMake, Ninja, vcpkg) is already on the path in the sandbox image, so
call the tools directly. `scripts/in_container.sh` wraps `docker run` and does not work there:
**do not use it**. (On a developer machine without the toolchain it runs the same commands in
the `dantes-dev` image.)

## Build, test, format

```bash
cmake --preset dev -DDANTES_WERROR=ON     # CI configures with warnings as errors
cmake --build --preset dev
ctest --preset dev
```

Before you finish: follow `.claude/skills/verify/SKILL.md` (it starts with `scripts/verify.sh fast`).
In full, CI runs:

```bash
cmake --preset asan -DDANTES_WERROR=ON && cmake --build --preset asan && ctest --preset asan
cmake --preset tsan -DDANTES_WERROR=ON && cmake --build --preset tsan && ctest --preset tsan
git ls-files '*.cpp' '*.hpp' | xargs clang-format-18 --dry-run --Werror      # format
find src apps tests -name '*.cpp' | xargs clang-tidy-18 -p build/dev --quiet   # lint (needs the dev configure)
```

Fix formatting with `clang-format-18 -i <files>`. `build/` and `.cache/` are gitignored.
Add or update GoogleTest tests in `tests/` for any behavior you change (register new files in
`tests/CMakeLists.txt`). The first configure builds cratchet from `ports/cratchet/` and takes a
few minutes unless the binary cache is warm.

## What you cannot run here

- **Docker** (`scripts/in_container.sh`, `docker/*.Dockerfile` builds, the Slurm compose stack).
- **Slurm** (`sbatch`, `squeue`, `sacct`) and **Postgres**: there is no cluster or database in the
  sandbox. Unit-test the code that generates scripts or SQL, and say what you could not run.
- **Network-dependent smoke tests**: the live Coinbase REST and websocket endpoints (backfill,
  capture). Use committed fixtures instead.
- **GitHub Actions**: workflow changes can only be checked for YAML validity.

## Conventions

- Namespace `dantes`; `snake_case` for files and identifiers; private members end in `_`.
- Formatting is `.clang-format`, linting is `.clang-tidy`; both are enforced in CI.
- Targets: `dantes::core` (library), `dantes_options` (warnings and sanitizers; link it PRIVATE
  to every target). Apps are `apps/<name>/main.cpp` plus `dantes_add_app(<name>)`.
- Keep the vcpkg baseline in `vcpkg.json` in sync with `VCPKG_COMMIT` in `docker/dev.Dockerfile`
  and `docker/agent.Dockerfile`. Bump cratchet only via `REF` in `ports/cratchet/portfile.cmake`.
  Do not add dependencies without being asked.
- Engine output must be deterministic: no wall-clock reads, no unordered iteration in output,
  fixed float formatting.
- Nothing outside a `BarStore` implementation may depend on the on-disk bar layout.

## Working rules

- Work on your assigned branch (`agent/<name>`); never touch `main`. You have no git
  credentials: do not push and do not open pull requests. Commit your work in small commits and
  stop.
- Stay within the card's Scope; list anything else under "Follow-ups" in your final message.
- Keep changes small and focused. Do not reformat files you are not otherwise changing.
- If tests fail for reasons unrelated to your change, report that rather than "fixing" them.
- Never commit credentials.

Security rules and what a reviewer checks: `docs/SECURITY.md`.
