#!/usr/bin/env bash
# End-to-end sweep: a 50-combination sma_cross sweep through `dantes sweep` on the local Slurm
# cluster. Every task must be COMPLETED in sacct and summary.csv must have 50 rows.
# With REQUEUE=1 it also stops one slurmd mid-sweep; the tasks must still all complete.
#
# Needs: the D7 cluster up with DANTES_RESULTS_DIR set to a *host path* (bind mount), so the CLI
# on the host can write the sweep directory that the nodes see at /results; and a month of
# BTC-USD 1m bars in /data (DANTES_DATA_DIR).
# Usage: DANTES_RESULTS_DIR=/path scripts/e2e-sweep.sh
#   REQUEUE=1        stop c2 while tasks are running
#   SWEEP_START/END  window (default 2024-01-01 .. 2024-02-01; must lie inside the bars)
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/slurm-lib.sh
source "${here}/slurm-lib.sh"

: "${DANTES_RESULTS_DIR:?set DANTES_RESULTS_DIR to the host directory mounted at /results}"
[[ "${DANTES_RESULTS_DIR}" == /* ]] || die "DANTES_RESULTS_DIR must be an absolute host path"
export DANTES_RESULTS_ROOT="${DANTES_RESULTS_DIR}"
export DANTES_SLURM_EXEC="${COMPOSE:-docker compose} -f ${compose_file} exec -T slurmctld"
expected=50
start="${SWEEP_START:-2024-01-01T00:00:00Z}"
end="${SWEEP_END:-2024-02-01T00:00:00Z}"

dantes() { uv run --project "${repo_root}/tools/dantes" dantes "$@"; }

wait_for 120 "3 idle nodes" nodes_idle 3

spec="$(mktemp -t e2e-sweep.XXXXXX.yaml)"
trap 'rm -f "${spec}"' EXIT
cat >"${spec}" <<YAML
name: e2e
product: BTC-USD
bar: 1m
start: ${start}
end: ${end}
costs: {fees_bps: 60, slippage_bps: 5}
initial_cash: "10000"
max_concurrent: 6
strategy: sma_cross
grid:
  fast: {range: [2, 10, 2]}
  slow: {range: [20, 110, 10]}
constraints: ["fast < slow"]
YAML

out="$(dantes sweep "${spec}")"
printf '%s\n' "${out}" >&2
sweep_id="$(awk '/^sweep id:/ {print $3}' <<<"${out}")"
array_id="$(awk '/^array job:/ {print $3}' <<<"${out}")"
agg_id="$(awk '/^aggregate job:/ {print $3}' <<<"${out}")"
[[ -n "${sweep_id}" && -n "${array_id}" && -n "${agg_id}" ]] || die "could not parse sweep output"
[[ "$(wc -l <"${DANTES_RESULTS_DIR}/${sweep_id}/manifest.jsonl")" -eq "${expected}" ]] ||
  die "manifest does not have ${expected} lines"

if [[ "${REQUEUE:-0}" == 1 ]]; then
  running() { [[ "$(ctl sacct -j "${array_id}" -X -n -P -o State | grep -c RUNNING)" -gt 0 ]]; }
  wait_for 120 "tasks RUNNING" running
  log "stopping c2 mid-sweep"
  dc stop c2
  trap 'dc start c2 >/dev/null 2>&1 || true; rm -f "${spec}"' EXIT
fi

completed() {
  [[ "$(sacct_tasks "${array_id}" | awk '$2 == "COMPLETED"' | wc -l)" -eq "${expected}" ]]
}
wait_for 900 "${expected} COMPLETED tasks" completed
agg_done() { [[ "$(ctl sacct -j "${agg_id}" -X -n -P -o State)" == COMPLETED ]]; }
wait_for 120 "aggregate job COMPLETED" agg_done

dantes status "${sweep_id}" >&2
rows="$(($(wc -l <"${DANTES_RESULTS_DIR}/${sweep_id}/summary.csv") - 1))"
[[ "${rows}" -eq "${expected}" ]] || die "summary.csv has ${rows} rows, expected ${expected}"
dantes results "${sweep_id}" --top 5 >&2

log "PASS: ${expected}/${expected} tasks COMPLETED, summary.csv has ${rows} rows (${sweep_id})"
