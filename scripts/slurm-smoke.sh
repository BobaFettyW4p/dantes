#!/usr/bin/env bash
# Smoke test for the local Slurm cluster: a 10-task array job must finish with every task
# COMPLETED in sacct, spread across more than one node.
# Usage: scripts/slurm-smoke.sh   (cluster already up: docker compose -f docker-compose.slurm.yml up -d)
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/slurm-lib.sh
source "${here}/slurm-lib.sh"

expected=10

wait_for 120 "3 idle nodes" nodes_idle 3

jobid="$(ctl sbatch --parsable --array=0-$((expected - 1)) --wrap 'hostname; sleep 2')"
jobid="${jobid%%;*}"
log "submitted array job ${jobid}"

completed() {
  [[ "$(sacct_tasks "${jobid}" | awk '$2 == "COMPLETED"' | wc -l)" -eq "${expected}" ]]
}
wait_for 180 "${expected} COMPLETED tasks in sacct" completed

tasks="$(sacct_tasks "${jobid}")"
printf '%s\n' "${tasks}" >&2
total="$(printf '%s\n' "${tasks}" | wc -l)"
[[ "${total}" -eq "${expected}" ]] || die "expected ${expected} array tasks in sacct, saw ${total}"
distinct="$(printf '%s\n' "${tasks}" | awk '{print $3}' | sort -u | wc -l)"
[[ "${distinct}" -gt 1 ]] || die "all tasks ran on one node; expected a spread"

log "PASS: ${expected}/${expected} tasks COMPLETED on ${distinct} nodes"
