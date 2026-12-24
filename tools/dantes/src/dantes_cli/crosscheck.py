"""The daily capture-vs-REST cross-check (``dantes crosscheck``).

Orchestrates ``dantes-bars build``, ``dantes-backfill`` and ``dantes-bars diff`` as
subprocesses. Two failure kinds stay apart: the data disagrees (``mismatch``), or the
check could not run (``unchecked``).
"""

from __future__ import annotations

import datetime as dt
import json
import re
import shutil
import subprocess
from dataclasses import dataclass, field
from pathlib import Path

PRODUCT_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_.-]*$")
STATUSES = ("ok", "capture_loss", "mismatch", "unchecked")


class Unchecked(Exception):
    """The check could not run for this product."""


@dataclass
class Result:
    day: str
    product: str
    status: str
    build: dict | None = None
    diff: dict | None = None
    completeness: float | None = None
    reason: str | None = None
    problem: str | None = None
    first_unexplained: str | None = field(default=None, repr=False)

    def record(self) -> dict:
        rec = {
            "day": self.day,
            "product": self.product,
            "status": self.status,
            "completeness": self.completeness,
            "build": self.build,
            "diff": self.diff,
        }
        if self.reason:
            rec["reason"] = self.reason
        return rec


def parse_jsonl(text: str) -> list[dict]:
    out = []
    for ln in text.splitlines():
        ln = ln.strip()
        if not ln:
            continue
        try:
            obj = json.loads(ln)
        except json.JSONDecodeError:
            continue
        if isinstance(obj, dict):
            out.append(obj)
    return out


def last_of_type(lines: list[dict], typ: str) -> dict | None:
    found = [x for x in lines if x.get("type") == typ]
    return found[-1] if found else None


def completeness(build: dict) -> float:
    trades = build.get("trades") or 0
    missing = build.get("trades_missing") or 0
    total = trades + missing
    return 1.0 if total == 0 else trades / total


def required_files(captures: Path, day: dt.date) -> list[Path]:
    return [captures / f"{d.isoformat()}.jsonl" for d in (day, day + dt.timedelta(days=1))]


def _tool(name: str, bin_dir: Path | None) -> str:
    return str(bin_dir / name) if bin_dir else name


def _run(argv: list[str], what: str) -> subprocess.CompletedProcess[str]:
    try:
        return subprocess.run(argv, capture_output=True, text=True, check=False)
    except OSError as e:
        raise Unchecked(f"{what} could not be started: {e}") from e


def _stderr_hint(proc: subprocess.CompletedProcess[str]) -> str:
    lines = [ln for ln in proc.stderr.splitlines() if ln.strip()]
    return f": {lines[-1]}" if lines else ""


def check_product(
    product: str,
    day: dt.date,
    *,
    captures: Path,
    bars_capture: Path,
    bars_rest: Path,
    day_dir: Path,
    bin_dir: Path | None,
    max_missing_fraction: float,
    volume_tol_ppm: int | None,
    log=lambda _msg: None,
) -> Result:
    d = day.isoformat()
    build_path = day_dir / f"{product}.build.jsonl"
    diff_path = day_dir / f"{product}.diff.jsonl"
    report_path = day_dir / f"{product}.json"
    res = Result(day=d, product=product, status="unchecked")
    try:
        log(f"{product}: build")
        proc = _run(
            [
                _tool("dantes-bars", bin_dir),
                "build",
                "--captures",
                str(captures),
                "--product",
                product,
                "--out",
                str(bars_capture),
                "--first-day",
                d,
                "--last-day",
                (day + dt.timedelta(days=1)).isoformat(),
            ],
            "dantes-bars build",
        )
        build_path.write_text(proc.stdout, encoding="utf-8")
        build_lines = parse_jsonl(proc.stdout)
        build = last_of_type(build_lines, "build")
        res.build = build
        if build and (build.get("complete_start") is None or build.get("complete_end") is None):
            raise Unchecked("the capture has no complete minute")
        if proc.returncode != 0 or build is None:
            raise Unchecked(
                f"dantes-bars build failed (exit {proc.returncode})" + _stderr_hint(proc)
            )
        start, end = build["complete_start"], build["complete_end"]

        log(f"{product}: backfill {start} to {end}")
        proc = _run(
            [
                _tool("dantes-backfill", bin_dir),
                "--product",
                product,
                "--start",
                start,
                "--end",
                end,
                "--out",
                str(bars_rest),
            ],
            "dantes-backfill",
        )
        if proc.returncode != 0:
            raise Unchecked(f"dantes-backfill failed (exit {proc.returncode})" + _stderr_hint(proc))

        log(f"{product}: diff")
        argv = [
            _tool("dantes-bars", bin_dir),
            "diff",
            "--a",
            str(bars_capture),
            "--b",
            str(bars_rest),
            "--product",
            product,
            "--start",
            start,
            "--end",
            end,
            "--gaps",
            str(build_path),
        ]
        if volume_tol_ppm is not None:
            argv += ["--volume-tol-ppm", str(volume_tol_ppm)]
        proc = _run(argv, "dantes-bars diff")
        diff_path.write_text(proc.stdout, encoding="utf-8")
        diff_lines = parse_jsonl(proc.stdout)
        diff = last_of_type(diff_lines, "summary")
        res.diff = diff
        # Exit 1 means mismatches over tolerance; that is data, not a failed run.
        if proc.returncode not in (0, 1) or diff is None:
            raise Unchecked(
                f"dantes-bars diff failed (exit {proc.returncode})" + _stderr_hint(proc)
            )
    except Unchecked as e:
        res.status = "unchecked"
        res.reason = str(e)
        res.problem = f"{product} {d}: not checked: {e}, see {report_path}"
        return res

    comp = completeness(build)
    res.completeness = comp
    unexplained = int(diff.get("unexplained") or 0)
    explained = int(diff.get("explained") or 0)
    missing = int(build.get("trades_missing") or 0)
    if unexplained > 0:
        res.status = "mismatch"
        first = next(
            (
                x.get("ts")
                for x in diff_lines
                if x.get("type") == "mismatch" and not x.get("explained")
            ),
            None,
        )
        where = f" (first at {first})" if first else ""
        plural = "" if unexplained == 1 else "es"
        res.problem = (
            f"{product} {d}: {unexplained} unexplained mismatch{plural}{where}, see {report_path}"
        )
    elif 1.0 - comp > max_missing_fraction:
        res.status = "mismatch"
        res.problem = (
            f"{product} {d}: capture lost {1.0 - comp:.6f} of trades ({missing} missing, "
            f"max {max_missing_fraction}), see {report_path}"
        )
    elif explained > 0 or missing > 0:
        res.status = "capture_loss"
    else:
        res.status = "ok"
    return res


def write_report(day_dir: Path, res: Result) -> None:
    (day_dir / f"{res.product}.json").write_text(
        json.dumps(res.record(), sort_keys=True, indent=2) + "\n", encoding="utf-8"
    )


def update_history(path: Path, results: list[Result]) -> None:
    """Replace the lines for these (day, product) pairs and append the new ones."""
    replaced = {(r.day, r.product) for r in results}
    kept: list[str] = []
    if path.exists():
        for ln in path.read_text(encoding="utf-8").splitlines():
            try:
                obj = json.loads(ln)
                key = (obj.get("day"), obj.get("product"))
            except (json.JSONDecodeError, AttributeError):
                key = None
            if key not in replaced:
                kept.append(ln)
    kept += [json.dumps(r.record(), sort_keys=True) for r in results]
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text("\n".join(kept) + "\n", encoding="utf-8")
    tmp.replace(path)


def find_missing_tool(bin_dir: Path | None) -> str | None:
    for name in ("dantes-bars", "dantes-backfill"):
        if bin_dir is not None:
            if not (bin_dir / name).is_file():
                return str(bin_dir / name)
        elif shutil.which(name) is None:
            return name
    return None
