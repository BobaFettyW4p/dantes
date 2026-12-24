---
id: v1
name: v1-verify-skill
repo: dantes
deps: []
kind: agent
parallel: "any"
---
# V1: a verify skill and one `scripts/verify.sh` entrypoint

## Goal
Any agent, and the host-side reviewer, can prove a change works by running one command. `scripts/verify.sh` runs the checks, and a project skill tells agents which ones to run for the area they touched and how to report the result.

## Context
- `CLAUDE.md` lists the build, sanitizer, format and lint commands, and the things the sandbox cannot run (Docker, Slurm, Postgres, live network).
- The end-to-end checks exist already: `scripts/slurm-smoke.sh`, `scripts/slurm-requeue-test.sh`, `scripts/e2e-sweep.sh` (all source `scripts/slurm-lib.sh`). They need Docker and the compose stack from `docker-compose.slurm.yml`.
- CI (`.github/workflows/`) already runs the dev, asan, tsan, clang-tidy and format jobs; this card does not change CI.
- A host-side review stage will later run `scripts/verify.sh full` on the merged tree. It will use the copy of the script from `main`, not the branch's copy, so an agent cannot weaken its own check.

## Scope
1. `scripts/verify.sh <tier>`, with two tiers:
   - `fast`: configure, build and `ctest` the `dev` preset with `-DDANTES_WERROR=ON`, then the clang-format check. No Docker. This is what a sandbox agent runs.
   - `full`: `fast`, then the `asan` and `tsan` presets, then clang-tidy, then the Slurm checks: `slurm-smoke.sh` and `e2e-sweep.sh`. The Slurm checks need Docker and a running stack.
   - Exit codes: `0` all checks passed; `1` a check failed; `77` a required tool or service is unavailable (for example no Docker for the Slurm checks), which is reported as "not verified" and never as a pass.
   - Print one `PASS`, `FAIL` or `SKIP (<reason>)` line per check and a final summary line. Stop at the first failure unless `--keep-going` is given.
   - `--list` prints the checks for a tier and runs nothing.
2. `.claude/skills/verify/SKILL.md`: when and how to verify. It must:
   - tell the agent to always run `scripts/verify.sh fast` before finishing, and to run `asan` and `tsan` as `CLAUDE.md` already says;
   - map touched paths to extra checks (for example: `src/engine`, determinism, run the engine twice and diff the output; `apps/` CLI changes, run the binary with the card's sample input; sweep or Slurm code, unit-test the script generation, since the sandbox cannot run Slurm);
   - require the final message to list each check with its exact result, and to list separately what could not be run and why;
   - forbid saying "verified" or "should work" without command output to back it.
3. A short pointer in `CLAUDE.md` ("Before you finish: follow `.claude/skills/verify/SKILL.md`"). Do not otherwise restructure the file.
4. A test for the script's own logic in `tests/` or `scripts/` using whichever convention the repo already has for shell scripts: stub the tools on `PATH` and check the exit codes (0, 1, 77), the `--keep-going` behaviour and `--list`. If the repo has no shell-test convention, add a small `scripts/verify-selftest.sh` and say so in your final message.

## Out of scope
- Changing CI workflows, the existing `slurm-*.sh` and `e2e-sweep.sh` scripts, the CMake presets, or `vcpkg.json`.
- Adding dependencies.
- The host-side review stage (it lives in the isengard repo).
- Hooks or `settings.json` permissions; those are a separate card.

## Acceptance criteria
- [ ] `scripts/verify.sh fast` passes on a clean checkout in the sandbox image, and its output ends with one summary line.
- [ ] `scripts/verify.sh full` in the sandbox runs the build and sanitizer checks, reports the Slurm checks as `SKIP (docker unavailable)`, and exits `77`, not `0`.
- [ ] A deliberately failing check makes the script exit `1` and the summary names that check.
- [ ] `--list` works for both tiers and runs nothing.
- [ ] The skill is under 80 lines and contains no commands that `CLAUDE.md` says do not work in the sandbox, except inside the `full` tier description.
- [ ] The script and its self-test pass `shellcheck` if it is installed, and `bash -n` otherwise.

## Verify
```sh
bash -n scripts/verify.sh
scripts/verify.sh --list fast
scripts/verify.sh --list full
scripts/verify.sh fast
scripts/verify.sh full; echo "exit=$?"   # expect 77 in the sandbox
```

## Hand-off
- `scripts/verify.sh <fast|full>` with the exit-code contract above (`0` pass, `1` fail, `77` not verified). The isengard `VERIFY_CMD` stage depends on it.
- `.claude/skills/verify/SKILL.md`, which later skills and cards can reference.
