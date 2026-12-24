"""Capture liveness checks and raw-capture retention (``dantes monitor``).

Cron mails whatever a job prints, so both checks print nothing when all is well.
The clock and the free-space function are parameters so tests can fix them.
"""

from __future__ import annotations

import datetime as dt
import json
import re
import shutil
from collections.abc import Callable
from dataclasses import dataclass, field
from pathlib import Path

FILE_RE = re.compile(r"^(\d{4}-\d{2}-\d{2})\.jsonl$")
TYPE_RE = re.compile(r'"type"\s*:\s*"([A-Za-z_]+)"')
KINDS = ("match", "ticker", "l2", "heartbeat")
# Frame "type" values that count towards each required kind. ``last_match`` is
# deliberately absent: it is the replay of the previous trade sent on subscribe.
KIND_TYPES = {
    "match": {"match"},
    "ticker": {"ticker"},
    "l2": {"snapshot", "l2update"},
    "heartbeat": {"heartbeat"},
}
# ``match`` is legitimately slow on a quiet product, so it is looked for in a
# window this many times larger than --tail-mb.
SLOW_KIND_FACTOR = {"match": 4}
MIN_KEEP_DAYS = 3

FreeFn = Callable[[Path], int]


def free_bytes(path: Path) -> int:
    return shutil.disk_usage(path).free


def parse_kinds(text: str) -> list[str]:
    kinds = [k.strip() for k in text.split(",") if k.strip()]
    bad = [k for k in kinds if k not in KINDS]
    if bad:
        raise ValueError(f"unknown kind {bad[0]!r}; use a comma list of {', '.join(KINDS)}")
    return kinds


def capture_files(directory: Path) -> list[tuple[dt.date, Path]]:
    """``<YYYY-MM-DD>.jsonl`` regular files, sorted by the date in the name."""
    out = []
    for p in directory.iterdir():
        m = FILE_RE.match(p.name)
        if not m or not p.is_file():
            continue
        try:
            out.append((dt.date.fromisoformat(m.group(1)), p))
        except ValueError:
            continue
    return sorted(out)


def _tail_lines(path: Path, nbytes: int) -> list[str]:
    """Complete lines within the last ``nbytes``; a partial first or last line is dropped."""
    size = path.stat().st_size
    start = max(0, size - nbytes)
    with path.open("rb") as f:
        f.seek(start)
        data = f.read()
    lines = data.split(b"\n")
    lines.pop()  # after the final newline: empty, or a half-written line
    if start > 0 and lines:
        lines.pop(0)  # began mid-line
    return [ln.decode("utf-8", errors="replace") for ln in lines]


def _scan(lines: list[str]) -> list[tuple[int, str]]:
    """(recv_ns, frame type) for each parseable line, in file order."""
    frames = []
    for ln in lines:
        try:
            obj = json.loads(ln)
            recv_ns = int(obj["recv_ns"])
            msg = obj["msg"]
        except (ValueError, KeyError, TypeError):
            continue
        m = TYPE_RE.search(msg) if isinstance(msg, str) else None
        frames.append((recv_ns, m.group(1) if m else ""))
    return frames


@dataclass
class CaptureStatus:
    problems: list[str] = field(default_factory=list)
    newest_file: str | None = None
    newest_frame_age_s: float | None = None
    kinds_seen: dict[str, bool] = field(default_factory=dict)
    free_gb: float | None = None

    def to_json(self) -> dict:
        return {
            "ok": not self.problems,
            "problems": self.problems,
            "newest_file": self.newest_file,
            "newest_frame_age_s": self.newest_frame_age_s,
            "kinds_seen": self.kinds_seen,
            "free_gb": self.free_gb,
        }


def check_capture(
    directory: Path,
    now: dt.datetime,
    *,
    max_age_s: float = 300,
    require: list[str] | None = None,
    min_free_gb: float = 50,
    tail_mb: float = 4,
    free_fn: FreeFn = free_bytes,
) -> CaptureStatus:
    """Check a capture directory; ``directory`` must exist."""
    require = list(KINDS) if require is None else require
    st = CaptureStatus()
    today = now.astimezone(dt.timezone.utc).date()

    free_gb = free_fn(directory) / 1e9
    st.free_gb = round(free_gb, 1)
    if free_gb < min_free_gb:
        st.problems.append(f"disk: {free_gb:.1f} GB free (min {min_free_gb:g} GB)")

    files = capture_files(directory)
    for day, p in files:
        if day > today:
            st.problems.append(f"capture: {p.name} is dated in the future (today is {today})")
    files = [(d, p) for d, p in files if d <= today]
    if not files:
        st.problems.append(f"capture: no <YYYY-MM-DD>.jsonl file in {directory}")
        return st
    day, path = files[-1]
    st.newest_file = path.name
    if day < today - dt.timedelta(days=1):
        st.problems.append(f"capture: newest file {path.name} is older than yesterday")
        return st
    if path.stat().st_size == 0:
        st.problems.append(f"capture: {path.name} is empty")
        return st

    base = int(tail_mb * 1024 * 1024)
    window = max([base] + [base * SLOW_KIND_FACTOR.get(k, 1) for k in require])
    frames = _scan(_tail_lines(path, window))
    if not frames:
        st.problems.append(f"capture: no complete frame in the tail of {path.name}")
        return st

    age_s = now.timestamp() - frames[-1][0] / 1e9
    st.newest_frame_age_s = round(age_s, 1)
    if age_s > max_age_s:
        st.problems.append(f"capture: newest frame is {age_s:.0f} s old (max {max_age_s:g} s)")

    for kind in require:
        nbytes = base * SLOW_KIND_FACTOR.get(kind, 1)
        # Frames are not fixed-size, so restrict by re-reading the shorter tail.
        scoped = frames if nbytes == window else _scan(_tail_lines(path, nbytes))
        seen = any(t in KIND_TYPES[kind] for _, t in scoped)
        st.kinds_seen[kind] = seen
        if not seen:
            st.problems.append(
                f"capture: no {kind} frame in the last {nbytes / 1024 / 1024:g} MB of {path.name}"
            )
    return st


def plan_retention(directory: Path, today: dt.date, keep_days: int) -> list[Path]:
    """Capture files to delete: dated ``today - keep_days`` or earlier (never future)."""
    if keep_days < MIN_KEEP_DAYS:
        raise ValueError(f"--keep-days must be at least {MIN_KEEP_DAYS} (got {keep_days})")
    cutoff = today - dt.timedelta(days=keep_days)
    return [p for d, p in capture_files(directory) if d <= cutoff]
