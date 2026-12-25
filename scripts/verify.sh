#!/usr/bin/env bash
# One entrypoint for "does this change work?".
# Usage: scripts/verify.sh [--keep-going] [--list] <fast|full>
# Exit codes: 0 all checks passed, 1 a check failed, 77 not verified (a tool or service is missing).
set -uo pipefail

usage() {
  echo "usage: scripts/verify.sh [--keep-going] [--list] <fast|full>" >&2
  exit 2
}

keep_going=0
list_only=0
tier=""
for arg in "$@"; do
  case "${arg}" in
    --keep-going) keep_going=1 ;;
    --list) list_only=1 ;;
    fast | full) tier="${arg}" ;;
    *) usage ;;
  esac
done
[[ -n "${tier}" ]] || usage

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${root}" || exit 1

# Check bodies. Each runs from the repo root; a non-zero status is a failure.
run_dev() { cmake --preset dev -DDANTES_WERROR=ON && cmake --build --preset dev && ctest --preset dev; }
# The tracked sources, as CI checks them. Outside a git work tree (host-side review unpacks the branch with
# `git archive`, so there is no .git) it falls back to the same files found on disk, minus build output.
format_files() {
  if git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    git ls-files '*.cpp' '*.hpp'
  else
    find . \( -path ./build -o -path ./.cache -o -path ./vcpkg_installed -o -path ./.git \) -prune -o \
      -type f \( -name '*.cpp' -o -name '*.hpp' \) -print
  fi
}
run_format() { format_files | xargs clang-format-18 --dry-run --Werror; }
run_asan() { cmake --preset asan -DDANTES_WERROR=ON && cmake --build --preset asan && ctest --preset asan; }
run_tsan() { cmake --preset tsan -DDANTES_WERROR=ON && cmake --build --preset tsan && ctest --preset tsan; }
run_tidy() { find src apps tests -name '*.cpp' | xargs clang-tidy-18 -p build/dev --quiet; }
run_smoke() { scripts/slurm-smoke.sh; }
run_sweep() { scripts/e2e-sweep.sh; }

# Prints a reason and returns non-zero when the check cannot run.
need_tools() {
  local t
  for t in "$@"; do
    command -v "${t}" >/dev/null 2>&1 || {
      echo "${t} unavailable"
      return 1
    }
  done
}
need_dev() { need_tools cmake ctest; }
need_format() { need_tools git find xargs clang-format-18; }
need_tidy() {
  need_tools find xargs clang-tidy-18 || return 1
  [[ -f build/dev/compile_commands.json ]] || {
    echo "build/dev/compile_commands.json missing (run the dev check first)"
    return 1
  }
}
need_slurm() {
  command -v docker >/dev/null 2>&1 && docker info >/dev/null 2>&1 || {
    echo "docker unavailable"
    return 1
  }
  [[ -n "$(docker compose -f docker-compose.slurm.yml ps --status running -q 2>/dev/null)" ]] || {
    echo "slurm stack not running"
    return 1
  }
}

# name:need-function:run-function
fast_checks=(dev:need_dev:run_dev format:need_format:run_format)
full_checks=("${fast_checks[@]}" asan:need_dev:run_asan tsan:need_dev:run_tsan
  tidy:need_tidy:run_tidy slurm-smoke:need_slurm:run_smoke e2e-sweep:need_slurm:run_sweep)
if [[ "${tier}" == fast ]]; then checks=("${fast_checks[@]}"); else checks=("${full_checks[@]}"); fi

if ((list_only)); then
  for c in "${checks[@]}"; do echo "${c%%:*}"; done
  exit 0
fi

log_dir="$(mktemp -d)"
trap 'rm -rf "${log_dir}"' EXIT
passed=0 failed=() skipped=()
for c in "${checks[@]}"; do
  IFS=: read -r name need run <<<"${c}"
  if ! reason="$("${need}")"; then
    echo "SKIP (${reason}): ${name}"
    skipped+=("${name}")
    continue
  fi
  if "${run}" >"${log_dir}/${name}.log" 2>&1; then
    echo "PASS: ${name}"
    passed=$((passed + 1))
  else
    echo "FAIL: ${name}"
    tail -n 40 "${log_dir}/${name}.log" | sed 's/^/    /'
    failed+=("${name}")
    ((keep_going)) || break
  fi
done

summary="${passed} passed, ${#failed[@]} failed, ${#skipped[@]} skipped"
if ((${#failed[@]})); then
  echo "verify ${tier}: FAILED (${summary}); failed: ${failed[*]}"
  exit 1
elif ((${#skipped[@]})); then
  echo "verify ${tier}: NOT VERIFIED (${summary}); skipped: ${skipped[*]}"
  exit 77
fi
echo "verify ${tier}: OK (${summary})"
