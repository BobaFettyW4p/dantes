---
id: c2
name: c2-install-export
repo: cratchet
deps: [c1]
kind: agent
touches_ci: true
parallel: "C3, C4 (use a separate worktree)"
---
# C2: Make cratchet installable (`find_package(cratchet)`)

## Goal
Another CMake project can `find_package(cratchet CONFIG REQUIRED)` and link `cratchet::core`, both from an install prefix and from a vcpkg overlay port.

## Context
`target_include_directories` uses only `$<BUILD_INTERFACE:...>`. There are no `install()` or `export()` calls. `cratchet_options` (an INTERFACE target carrying the sanitizer and warning flags) is linked PUBLIC by core, so it must either be exported or be made PRIVATE. Prefer PRIVATE, because consumers shouldn't inherit Cratchet's warning flags.

## Scope
- Add `$<INSTALL_INTERFACE:include>` and use `GNUInstallDirs`.
- Install the `cratchet_core` and `cratchet_net` targets and the `include/cratchet/` headers.
- Add `install(EXPORT cratchetTargets NAMESPACE cratchet::)`, plus `cmake/cratchetConfig.cmake.in` that calls `find_dependency(simdjson)`, and the net deps only when `net` is requested through COMPONENTS (or, more simply, always for net).
- Add `cratchetConfigVersion.cmake` (SameMajorVersion).
- Add a CI step: install to a temp prefix, then configure and build `tests/consumer/` (a minimal project with one `.cpp` that parses a tick timestamp) against it.

## Out of scope
Publishing to the vcpkg registry. dantes gets an overlay port in D1.

> This card adds a CI step, so `agent-inbox pr` will stop at `needs-manual-review`. A person opens the PR with `agent pr`.

## Acceptance criteria
- [ ] `cmake --install build/dev --prefix /tmp/cratchet-prefix` installs the headers, the libraries and the config files.
- [ ] `tests/consumer` builds against that prefix, linking only `cratchet::core`.
- [ ] The existing presets and tests are unaffected.

## Verify
Also run the "Before you finish" checks in the repo's `CLAUDE.md` (WERROR, clang-format-18, clang-tidy-18).
```sh
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
cmake --install build/dev --prefix "$PWD/build/prefix"
cmake -S tests/consumer -B build/consumer -DCMAKE_PREFIX_PATH="$PWD/build/prefix" && cmake --build build/consumer && ./build/consumer/consumer
```

## Hand-off
- The package name `cratchet`, with targets `cratchet::core` and `cratchet::net`.
- A note in the README, "Consuming cratchet", with the `find_package` snippet. D1 uses it.
