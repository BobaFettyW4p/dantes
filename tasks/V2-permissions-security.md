---
id: v2
name: v2-permissions-security
repo: dantes
deps: [v1]
kind: agent
parallel: "any"
---
# V2: project permissions for interactive Claude sessions, and a `docs/SECURITY.md`

## Goal
Someone opening this repo in Claude Code on a dev machine gets sensible permissions without prompt fatigue (build, test and read-only git are allowed; push, network fetches and destructive commands are not), and any agent or reviewer can read one short page that says what this codebase must never do.

## Context
- Sandbox agents run with permission checks skipped; the container is their boundary (see `CLAUDE.md`, "What you cannot run here"). **The settings file you write does not govern them, and neither it nor the docs may claim that it does.** It exists for interactive and auto-mode sessions on a developer machine.
- `CLAUDE.md` lists the commands that matter: the `cmake` presets, `ctest`, `clang-format-18`, `clang-tidy-18`, and `scripts/verify.sh`.
- Untrusted input reaches this repo in a few places: Coinbase REST and websocket JSON, Cratchet capture files, sweep and manifest parameters that end up in generated `sbatch` scripts, and SQL built for Postgres by `dantes publish`. Read the code (`src/`, `apps/`, `tools/`) to see how each is handled today.
- Credentials: none are committed. The Slurm compose stack has a local-only default DB password; the Postgres DSN comes from `--dsn` or an environment variable.

## Scope
1. `.claude/settings.json` (project, committed) with a `permissions` block:
   - allow what a normal edit-build-test loop needs: the build and test tools above, `scripts/verify.sh`, and read-only git (`status`, `diff`, `log`, `show`, `branch`) plus `git add` and `git commit`;
   - deny, at least: `git push`, `gh`, `curl`, `wget`, `sudo`, `rm -rf`, and reading `.env*` files and `~/.ssh`;
   - leave everything else (for example `docker`, which `scripts/in_container.sh` uses on a dev machine) to prompt rather than allow or deny.
2. `docs/SECURITY.md`, at most 80 lines, written for a reviewer. Every statement must be true of the code as it is, with the file it refers to. Cover: trust boundaries (what the sandbox can and cannot do, and that agents never push); secrets handling; how each untrusted input above is validated and where; what must never be added (new dependencies without being asked, authenticated exchange endpoints, wall-clock reads in engine output, building SQL or shell strings by concatenation); and a short checklist a reviewer can run through on a diff. If you find a place where the code does *not* meet one of these, do not fix it: list it under "Known gaps" in the document and in your final message.
3. One line in `CLAUDE.md` pointing at `docs/SECURITY.md`. No other changes to that file.

## Out of scope
- Any code change, CI change, hook, or the existing verify skill.
- Claiming or implying the permissions bind sandbox agents.
- Adding or changing `allowedTools` for anything outside this repo; user-level settings.

## Acceptance criteria
- [ ] `.claude/settings.json` is valid JSON, and the allow and deny lists match the intent above.
- [ ] `docs/SECURITY.md` is at most 80 lines, cites a file for each claim about the code, and has a "Known gaps" section (it may say "none found", but only after you looked).
- [ ] Nothing in either file says the permissions apply to sandbox agents.
- [ ] `scripts/verify.sh fast` still passes.

## Verify
```sh
python3 -m json.tool .claude/settings.json >/dev/null
wc -l docs/SECURITY.md
scripts/verify.sh fast
```

## Hand-off
- `docs/SECURITY.md` is the page a reviewer or a second-pass review agent is pointed at.
- `.claude/settings.json` is the base for any later project permissions.
