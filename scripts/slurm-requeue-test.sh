#!/usr/bin/env bash
# Requeue test: stop c2 while its tasks are running; they must be requeued and COMPLETE on
# another node. c2 is started again on exit.
# Usage: scripts/slurm-requeue-test.sh   (cluster already up)
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/slurm-lib.sh
source "${here}/slurm-lib.sh"

tasks=6          # 3 nodes x 2 cores: every slot busy, so c2 certainly runs some
victim=c2

restore() {
  log "restoring ${victim}"
  dc start "${victim}" >/dev/null 2>&1 || true
}
trap restore EXIT

wait_for 120 "3 idle nodes" nodes_idle 3

jobid="$(ctl sbatch --parsable --requeue --array=0-$((tasks - 1)) --wrap 'sleep 45; hostname')"
jobid="${jobid%%;*}"
log "submitted array job ${jobid}"

all_running() { [[ "$(ctl squeue -h -j "${jobid}" -t RUNNING -o '%i' | wc -l)" -eq "${tasks}" ]]; }
wait_for 60 "${tasks} running tasks" all_running

on_victim="$(ctl squeue -h -j "${jobid}" -t RUNNING -o '%i %N' | awk -v n="${victim}" '$2 == n {print $1}')"
[[ -n "${on_victim}" ]] || die "no task was running on ${victim}"
log "tasks on ${victim}: $(echo "${on_victim}" | tr '\n' ' ')"

dc stop "${victim}"
log "stopped ${victim}; waiting for requeue and completion"

completed() {
  [[ "$(sacct_tasks "${jobid}" | awk '$2 == "COMPLETED"' | wc -l)" -eq "${tasks}" ]]
}
wait_for 300 "all ${tasks} tasks COMPLETED" completed

final="$(sacct_tasks "${jobid}")"
printf '%s\n' "${final}" >&2
for t in ${on_victim}; do
  node="$(printf '%s\n' "${final}" | awk -v t="${t}" '$1 == t {print $3}')"
  [[ -n "${node}" && "${node}" != "${victim}" ]] || die "task ${t} did not move off ${victim} (node: '${node}')"
done

log "PASS: tasks from ${victim} were requeued and completed elsewhere"
