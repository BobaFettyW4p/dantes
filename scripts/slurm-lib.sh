#!/usr/bin/env bash
# Shared helpers for the slurm-*.sh scripts. Source it; do not run it.
#   COMPOSE_FILE   compose file (default: docker-compose.slurm.yml at the repo root)
#   COMPOSE        compose command (default: docker compose)

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
compose_file="${COMPOSE_FILE:-${repo_root}/docker-compose.slurm.yml}"
read -r -a compose_cmd <<<"${COMPOSE:-docker compose}"

# dc <compose args...>: run docker compose against the slurm stack.
dc() { "${compose_cmd[@]}" -f "${compose_file}" "$@"; }

# ctl <cmd...>: run a command on the controller (no TTY, so output is capturable).
ctl() { dc exec -T slurmctld "$@"; }

log() { printf '[%s] %s\n' "$(basename "$0")" "$*" >&2; }
die() { log "FAIL: $*"; exit 1; }

# wait_for <timeout_s> <description> <cmd...>: poll cmd once a second until it succeeds.
wait_for() {
  local timeout="$1" what="$2" i
  shift 2
  for ((i = 0; i < timeout; i++)); do
    if "$@" >/dev/null 2>&1; then return 0; fi
    sleep 1
  done
  die "timed out after ${timeout}s waiting for ${what}"
}

# nodes_idle <n>: succeeds when exactly n nodes are idle.
nodes_idle() { [[ "$(ctl sinfo -h -t idle -N -o '%N' | wc -l)" -eq "$1" ]]; }

# sacct_tasks <jobid>: one "<jobid>_<task> <state> <node>" line per array task.
sacct_tasks() { ctl sacct -j "$1" -X -n -P -o JobID,State,NodeList | tr '|' ' '; }
