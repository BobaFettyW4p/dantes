# dantes

A crypto backtester: bar data from Coinbase, a deterministic C++20 engine built on
[`cratchet::core`](https://github.com/BobaFettyW4p/cratchet), and batch sweeps on Slurm.
This repo is currently a scaffold (presets, CI, tooling); the engine arrives task by task.
See [PLAN.md](PLAN.md) for the architecture and roadmap, and [`tasks/`](tasks/) for the cards.

## Build

Needs Clang 18, CMake 3.25+, Ninja and [vcpkg](https://github.com/microsoft/vcpkg) with
`VCPKG_ROOT` set. `docker/dev.Dockerfile` provides all of it (`scripts/in_container.sh <cmd>`
runs a command in the `dantes-dev` image).

```bash
cmake --preset dev        # also: asan, tsan, release
cmake --build --preset dev
ctest --preset dev
```

Cratchet is built from the overlay port in `ports/cratchet/`. To bump it, edit `REF` in
`ports/cratchet/portfile.cmake`.

## Adding code

- App: create `apps/<name>/main.cpp` and add `dantes_add_app(<name>)` to `apps/CMakeLists.txt`.
  The binary is `dantes-<name>`.
- Test: create `tests/<name>_test.cpp` (GoogleTest) and list it in `tests/CMakeLists.txt`.

See `CLAUDE.md` for conventions and the checks to run before finishing.
