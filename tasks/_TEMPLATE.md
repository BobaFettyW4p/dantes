---
id: x1                  # lowercase task id, unique across the plan
name: x1-short-slug     # agent name; the branch is agent/<name>. [a-z0-9-], at most 40 chars
repo: dantes            # inbox repo name (base clone under ~/agents/repos): dantes | cratchet | LedgerFlux
deps: []                # task ids that must be merged first
kind: agent             # agent | human | human-verify | blocked | optional
# status: done          # only for human tasks, which have no agent branch to check
# touches_ci: true      # the diff edits .github/ etc., so agent-inbox pr will ask for manual review
parallel: ""            # informational: what this can safely run alongside
---
# <ID>: <title>

## Goal
One to three sentences on the outcome.

## Context
Only what this agent needs: links to PLAN.md sections, plus existing files and functions to reuse.
Other repos are at github.com/BobaFettyW4p/<repo>. Clone them read-only if you need to look.

## Scope
The files and directories to create or change.

## Out of scope
Things the agent must not do, even if they look related.

## Acceptance criteria
- [ ] A checkable statement.

## Verify
```sh
# exact commands, run from the repo root
```

## Hand-off
Artifacts that later tasks consume: headers, CLI flags, file formats, docs.
