#!/usr/bin/env bash
# Self-test for scripts/verify.sh: stubs the tools on PATH in a throwaway tree and checks
# exit codes (0, 1, 77), --keep-going and --list. Usage: scripts/verify-selftest.sh
set -uo pipefail

src="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/verify.sh"
tmp="$(mktemp -d)"
trap 'rm -rf "${tmp}"' EXIT
mkdir -p "${tmp}/tree/scripts" "${tmp}/tree/build/dev" "${tmp}/tree/src" "${tmp}/tree/apps" "${tmp}/tree/tests" "${tmp}/bin" "${tmp}/sys"
touch "${tmp}/tree/src/a.cpp"
for u in env bash sh xargs find sed tail mktemp rm dirname cat grep; do ln -s "$(command -v "${u}")" "${tmp}/sys/${u}"; done
cp "${src}" "${tmp}/tree/scripts/verify.sh"
touch "${tmp}/tree/build/dev/compile_commands.json" "${tmp}/tree/docker-compose.slurm.yml"
for s in slurm-smoke e2e-sweep; do
  printf '#!/bin/sh\necho %s >>"$STUB_LOG"\n' "${s}" >"${tmp}/tree/scripts/${s}.sh"
  chmod +x "${tmp}/tree/scripts/${s}.sh"
done

# Every stub logs its name and first arg, and fails when "$1" is listed in STUB_FAIL.
stub() {
  printf '#!/bin/sh\necho "%s $1" >>"$STUB_LOG"\ncase " $STUB_FAIL " in *" %s "*) exit 1;; esac\n%s\n' \
    "$1" "$1" "${2:-exit 0}" >"${tmp}/bin/$1"
  chmod +x "${tmp}/bin/$1"
}
for t in cmake ctest clang-format-18 clang-tidy-18; do stub "${t}"; done
stub git 'case "$1" in rev-parse) [ -z "$STUB_NOGIT" ] || exit 128; echo true;; *) echo a.cpp;; esac'
stub docker 'case "$1" in compose) echo abc;; esac'
# Real xargs, find and friends come from the system PATH.

fails=0
check() { # description expected actual
  if [[ "$2" == "$3" ]]; then echo "ok: $1"; else echo "not ok: $1 (expected $2, got $3)"; fails=$((fails + 1)); fi
}
run() { # env-assignments... -- args...; sets code and out
  : >"${tmp}/log"
  out="$(cd "${tmp}/tree" && env STUB_LOG="${tmp}/log" PATH="${tmp}/bin:${PATH}" "$@" 2>&1)"
  code=$?
}

run STUB_FAIL= scripts/verify.sh fast
check "fast passes" 0 "${code}"
run STUB_FAIL= scripts/verify.sh full
check "full with docker passes" 0 "${code}"
check "full ran the slurm checks" 1 "$(grep -c '^e2e-sweep' "${tmp}/log")"

run STUB_FAIL=ctest scripts/verify.sh full
check "failing check exits 1" 1 "${code}"
grep -q 'failed: dev' <<<"${out}"; check "summary names the failed check" 0 $?
check "stops at first failure" 0 "$(grep -c 'clang-format' "${tmp}/log")"
run STUB_FAIL=ctest scripts/verify.sh --keep-going full
check "--keep-going exits 1" 1 "${code}"
check "--keep-going continues" 1 "$(grep -c '^clang-format-18' "${tmp}/log")"

mv "${tmp}/bin/docker" "${tmp}/docker.off"
stub docker 'exit 1'
run STUB_FAIL= scripts/verify.sh full
check "no docker exits 77" 77 "${code}"
grep -q 'SKIP (docker unavailable): slurm-smoke' <<<"${out}"; check "slurm reported as SKIP" 0 $?
check "no docker still ran asan" 1 "$(grep -c '^cmake --preset' "${tmp}/log" | awk '{print ($1>0)}')"
run STUB_FAIL=clang-tidy-18 scripts/verify.sh --keep-going full
check "fail beats skip" 1 "${code}"

rm "${tmp}/bin/cmake"
run STUB_FAIL= PATH="${tmp}/bin:${tmp}/sys" scripts/verify.sh fast
check "missing tool exits 77" 77 "${code}"

# Outside a git work tree (a `git archive` unpack) format still runs, on the files found on disk, not build output.
mkdir -p "${tmp}/tree/build/dev" && touch "${tmp}/tree/build/dev/generated.cpp"
mv "${tmp}/bin/clang-format-18" "${tmp}/clang-format.stub"
printf '#!/bin/sh\necho "$@" >>"$STUB_LOG.fmt"\n' >"${tmp}/bin/clang-format-18"
chmod +x "${tmp}/bin/clang-format-18"
stub cmake
run STUB_NOGIT=1 STUB_FAIL= scripts/verify.sh fast
check "fast passes without a git work tree" 0 "${code}"
check "no git: git ls-files not used" 0 "$(grep -c '^git ls-files' "${tmp}/log")"
grep -q 'src/a.cpp' "${tmp}/log.fmt"; check "no git: format checks the sources on disk" 0 $?
check "no git: build output is not formatted" 0 "$(grep -c 'generated.cpp' "${tmp}/log.fmt")"
rm -f "${tmp}/log.fmt"
run STUB_FAIL= scripts/verify.sh fast
grep -q 'src/a.cpp' "${tmp}/log.fmt" 2>/dev/null; check "in a git work tree format still uses git ls-files" 1 $?
mv "${tmp}/clang-format.stub" "${tmp}/bin/clang-format-18"

run STUB_FAIL=cmake scripts/verify.sh --list fast
check "--list exits 0" 0 "${code}"
check "--list fast prints 2 checks" 2 "$(wc -l <<<"${out}")"
run STUB_FAIL=cmake scripts/verify.sh --list full
check "--list full prints 7 checks" 7 "$(wc -l <<<"${out}")"
check "--list runs nothing" 0 "$(wc -c <"${tmp}/log")"

((fails == 0)) && echo "verify-selftest: all passed" || echo "verify-selftest: ${fails} failed"
exit $((fails != 0))
