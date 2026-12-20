"""Slurm access through a configurable command prefix.

``DANTES_SLURM_EXEC`` is the prefix put in front of every Slurm command. Unset, it runs them
on the local compose stack's controller; set it to the empty string on a real cluster.
"""

from __future__ import annotations

import os
import re
import shlex
import subprocess
from collections import Counter

from .sweep import SweepError

DEFAULT_EXEC = "docker compose -f docker-compose.slurm.yml exec -T slurmctld"


def exec_prefix() -> list[str]:
    return shlex.split(os.environ.get("DANTES_SLURM_EXEC", DEFAULT_EXEC))


def run(args: list[str]) -> str:
    cmd = [*exec_prefix(), *args]
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, check=False)
    except OSError as e:
        raise SweepError(f"cannot run {cmd[0]}: {e}") from None
    if p.returncode != 0:
        raise SweepError(f"{shlex.join(cmd)} failed ({p.returncode}): {p.stderr.strip()}")
    return p.stdout


def sbatch(args: list[str]) -> str:
    """Submit with --parsable and return the job id."""
    out = run(["sbatch", "--parsable", *args]).strip()
    job_id = out.split(";")[0]
    if not job_id.isdigit():
        raise SweepError(f"unexpected sbatch output: {out!r}")
    return job_id


def _array_count(spec: str) -> int:
    """Tasks in a pending array record such as ``[3-7,9%4]``."""
    spec = spec.strip("[]").split("%")[0]
    total = 0
    for part in spec.split(","):
        lo, _, hi = part.partition("-")
        total += int(hi) - int(lo) + 1 if hi else 1
    return total


def parse_states(sacct_out: str) -> tuple[Counter[str], dict[str, str]]:
    """Per-state counts of array tasks, and the state of each non-array job.

    Takes the output of ``sacct --format=JobID,State -P``. Steps (``123_4.batch``) are skipped.
    """
    counts: Counter[str] = Counter()
    jobs: dict[str, str] = {}
    for line in sacct_out.splitlines()[1:]:
        job_id, _, state = line.partition("|")
        state = state.split()[0] if state.strip() else "UNKNOWN"  # "CANCELLED by 0"
        if "." in job_id:
            continue
        m = re.fullmatch(r"\d+_(\[.*\]|\d+)", job_id)
        if m:
            counts[state] += _array_count(m.group(1)) if m.group(1).startswith("[") else 1
        else:
            jobs[job_id] = state
    return counts, jobs


def sacct(job_id: str) -> str:
    return run(["sacct", "-j", job_id, "--format=JobID,State", "-P"])
