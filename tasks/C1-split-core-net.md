---
id: c1
name: c1-split-core-net
repo: cratchet
deps: [c0]
kind: agent
parallel: "L*"
---
# C1: Split `cratchet_core` into `cratchet::core` and `cratchet::net`

## Goal
A static consumer (dantes) can link `cratchet::core` without pulling in Boost.Asio/Beast, OpenSSL or nats.c.

## Context
- `src/CMakeLists.txt` builds one `cratchet_core` STATIC library from every source file, with `Boost::asio Boost::beast cnats::nats_static OpenSSL::*` as PRIVATE deps. For a static library, those still propagate into the consumer's link line.
- The alias `cratchet::core` already exists (line 24). Keep that name for the dependency-free library.
- Sorting rule: a source file goes in **core** if it compiles and links without Boost, OpenSSL or nats, either directly or through other files it uses.
- `src/shard.cpp` includes `<openssl/evp.h>` for SHA-256, and both `config` and `normalizer` use shard. Checked 2026-11-29. Expected result:
  - **core:** `tick`, `timestamp`, `json`, `capture`, `coinbase/parser`, `order_book` (added in PR #11; it includes only `messages.hpp` and `result.hpp`), `log`, `version`. Also the header-only `result.hpp` and `coinbase/messages.hpp`.
  - **net:** `shard`, `config`, `normalizer`, `feed_client`, `nats_publisher`, `pipeline`, `backoff`, `coinbase/subscribe`.
  - Check each file's includes against this list. `backoff` may well be dependency-free. If it is, put it in core, because D3 wants to reuse it.
- **Don't** replace OpenSSL's SHA-256 with a built-in one to move shard into core. Note it as a follow-up.

## Scope
- `src/CMakeLists.txt`: define two targets, `cratchet_core` (alias `cratchet::core`) and `cratchet_net` (alias `cratchet::net`). `net` links `core` PUBLIC.
- `apps/CMakeLists.txt` and `tests/CMakeLists.txt`: link each target to the smallest library it needs.
- Header moves are **not** needed. Keep the include paths stable.

## Out of scope
install/export (C2), and any behavior change.

## Acceptance criteria
- [ ] `cratchet_core` has no link dependency on Boost, OpenSSL or cnats. Check this with `cmake --graphviz` or by inspecting `INTERFACE_LINK_LIBRARIES`.
- [ ] Every existing test passes, and core-only tests (`tick`, `timestamp`, `json`, `capture`, `coinbase_parser`, `replay`, `result`) link only `cratchet::core`. If `replay_test` goes through `pipeline`, it stays on net.
- [ ] The contract CI job passes unchanged.

## Verify
Run everything in the repo's `CLAUDE.md` under "Before you finish": `-DCRATCHET_WERROR=ON`, asan, clang-format-18 and clang-tidy-18. Then:
```sh
cmake --preset dev -DCRATCHET_WERROR=ON && cmake --build --preset dev && ctest --preset dev
cmake --preset asan -DCRATCHET_WERROR=ON && cmake --build --preset asan && ctest --preset asan
cmake --preset dev --graphviz=build/deps.dot && grep -E 'cratchet_core.*(Boost|OpenSSL|nats)' build/deps.dot* ; test $? -eq 1
```

## Hand-off
The two targets `cratchet::core` and `cratchet::net`, plus the final file-to-library list in the PR description. C2, C3 and C4 build on this.
