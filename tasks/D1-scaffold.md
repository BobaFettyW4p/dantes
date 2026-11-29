---
id: d1
name: d1-scaffold
repo: dantes
deps: [c2]
kind: agent
touches_ci: true
parallel: "L*"
---
# D1: dantes repo scaffold

## Goal
An empty but production-grade C++20 project that builds under every preset, runs CI, and links `cratchet::core` from a vcpkg overlay port.

## Context
- Copy the tooling from `cratchet` (github.com/BobaFettyW4p/cratchet): `CMakePresets.json` (dev, asan, tsan, release), the `cratchet_options`-style INTERFACE target for warnings and sanitizers (rename it `dantes_options`), `.clang-tidy`, `.clang-format`, `docker/dev.Dockerfile`, and `.github/workflows/ci.yml`. Adapt them; don't redesign them.
- Cratchet is consumed with `find_package(cratchet CONFIG REQUIRED)`. See the "Consuming cratchet" section of its README (C2).
- See PLAN.md → *Repo layout*.

## Scope
- `CMakeLists.txt`, `src/CMakeLists.txt` (an empty `dantes_core` STATIC library, alias `dantes::core`), `apps/CMakeLists.txt` and `tests/CMakeLists.txt` (with the test framework Cratchet uses).
- `vcpkg.json` (deps: `cratchet`, `simdjson`, the test framework), plus `ports/cratchet/` as an overlay port: a `portfile.cmake` that pulls from the cratchet git repo at a pinned commit (`vcpkg_from_git`), and a `vcpkg.json`. Add `vcpkg-configuration.json` with `overlay-ports: ["ports"]`.
- `tests/hello_test.cpp`: call `cratchet::parse_rfc3339_ns` (declared in `include/cratchet/timestamp.hpp`) and assert on a known value.
- CI: configure, build and test with the dev and asan presets, plus clang-tidy, mirroring Cratchet's jobs.
- Replace `README.md` with a short description, build steps, and a link to PLAN.md.
- `docker/agent.Dockerfile`: the sandbox image for dantes agents, copied from cratchet's `docker/agent.Dockerfile` (built on `isengard-agent`; Clang 18, CMake, Ninja, vcpkg, a warmed binary cache from `vcpkg.json`). Keep `VCPKG_COMMIT` in sync with `docker/dev.Dockerfile` and the vcpkg `builtin-baseline`. Until this exists, dantes agents run on the `cratchet-agent` image.
- `CLAUDE.md`: notes for coding agents, modelled on cratchet's. Include build/test/format commands, "before you finish" checks, what can't run in the sandbox (Docker, Slurm, Postgres, the network-dependent smoke tests), the conventions, and the working rules (your own branch only, commit and stop, no pushing).

## Out of scope
Any real dantes code.

> This card adds `.github/workflows/`, so `agent-inbox pr` will stop at `needs-manual-review`. A person opens the PR with `agent pr`.

## Acceptance criteria
- [ ] A fresh clone builds and passes tests under dev, asan and tsan, on macOS (in the dev container) and in CI.
- [ ] The final link line contains no Boost, OpenSSL or nats libraries. This confirms the C1 split works for consumers.
- [ ] Bumping the cratchet commit needs only one edit, in `ports/cratchet/portfile.cmake`.

## Verify
```sh
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
cmake --build --preset dev -- -v 2>&1 | grep -E 'boost|ssl|nats' ; test $? -eq 1
```

## Hand-off
- `docker/agent.Dockerfile`. Once it exists, build it as `dantes-agent` and switch `~/agents/repos/dantes.conf` to `IMAGE=dantes-agent`.
- The targets `dantes::core` and `dantes_options`, and the presets.
- The pattern for adding an app (`apps/<name>/main.cpp` plus one CMake line) and a test.
