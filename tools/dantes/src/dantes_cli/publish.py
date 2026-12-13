"""Load a finished sweep's summary.csv into the ``dantes`` Postgres schema."""

from __future__ import annotations

import csv
import datetime as dt
import json
import math
import re
from collections.abc import Iterable
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import yaml

# Columns of summary.csv that are not metrics or params (see docs/result-schema.md).
FIXED_COLUMNS = (
    "index",
    "run_id",
    "strategy",
    "product",
    "bar",
    "start",
    "end",
    "fees_bps",
    "slippage_bps",
    "status",
)
PARAM_PREFIX = "params."
_SWEEP_ID_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]*$")


class PublishError(Exception):
    pass


@dataclass(frozen=True)
class RunRow:
    sweep_id: str
    idx: int
    run_id: str | None
    strategy: str | None
    params: dict[str, Any]
    product: str | None
    bar: str | None
    start_ts: dt.datetime | None
    end_ts: dt.datetime | None
    status: str
    metrics: dict[str, Any]


def parse_number(text: str) -> int | float | None:
    """Parse a CSV number cell; empty means not applicable."""
    if text == "":
        return None
    try:
        return int(text)
    except ValueError:
        value = float(text)
        return value if math.isfinite(value) else None


def parse_ts(text: str) -> dt.datetime | None:
    if text == "":
        return None
    return dt.datetime.strptime(text, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=dt.timezone.utc)


def rows_from_csv(sweep_id: str, lines: Iterable[str]) -> list[RunRow]:
    """Map summary.csv to run rows. Empty cells are dropped from params and metrics."""
    reader = csv.DictReader(lines)
    header = reader.fieldnames or []
    missing = [c for c in ("index", "status") if c not in header]
    if missing:
        raise PublishError(f"summary.csv lacks required columns: {', '.join(missing)}")
    param_cols = [c for c in header if c.startswith(PARAM_PREFIX)]
    metric_cols = [c for c in header if c not in FIXED_COLUMNS and c not in param_cols]
    rows: list[RunRow] = []
    for rec in reader:
        params = {}
        for col in param_cols:
            value = parse_number(rec[col])
            if value is not None:
                params[col[len(PARAM_PREFIX) :]] = value
        metrics = {}
        for col in metric_cols:
            value = parse_number(rec[col])
            if value is not None:
                metrics[col] = value

        def text(key: str, rec: dict[str, str] = rec) -> str | None:
            return rec.get(key) or None

        rows.append(
            RunRow(
                sweep_id=sweep_id,
                idx=int(rec["index"]),
                run_id=text("run_id"),
                strategy=text("strategy"),
                params=params,
                product=text("product"),
                bar=text("bar"),
                start_ts=parse_ts(rec.get("start") or ""),
                end_ts=parse_ts(rec.get("end") or ""),
                status=rec["status"],
                metrics=metrics,
            )
        )
    return rows


def sweep_status(rows: list[RunRow], n_missing: int) -> str:
    """`ok` if every task has an ok result, otherwise `failed`."""
    if n_missing == 0 and rows and all(r.status == "ok" for r in rows):
        return "ok"
    return "failed"


DDL_SWEEP = """
INSERT INTO dantes.sweeps (sweep_id, name, created_at, spec, n_tasks, status)
VALUES (%s, %s, %s, %s, %s, %s)
ON CONFLICT (sweep_id) DO UPDATE SET
  name = EXCLUDED.name, spec = EXCLUDED.spec,
  n_tasks = EXCLUDED.n_tasks, status = EXCLUDED.status
"""
DDL_RUN = """
INSERT INTO dantes.runs (sweep_id, idx, run_id, strategy, params, product, bar,
                         start_ts, end_ts, status, metrics)
VALUES (%s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s)
ON CONFLICT (sweep_id, idx) DO UPDATE SET
  run_id = EXCLUDED.run_id, strategy = EXCLUDED.strategy, params = EXCLUDED.params,
  product = EXCLUDED.product, bar = EXCLUDED.bar, start_ts = EXCLUDED.start_ts,
  end_ts = EXCLUDED.end_ts, status = EXCLUDED.status, metrics = EXCLUDED.metrics
"""


def load_sweep_dir(sweep_dir: Path) -> tuple[list[RunRow], dict[str, Any], int, dt.datetime]:
    """Read a sweep directory: (rows, spec, n_missing, created_at)."""
    summary = sweep_dir / "summary.csv"
    if not summary.is_file():
        raise PublishError(f"{summary} not found; has the aggregate job finished?")
    with summary.open(newline="", encoding="utf-8") as f:
        rows = rows_from_csv(sweep_dir.name, f)
    spec_file = sweep_dir / "sweep.yaml"
    spec: dict[str, Any] = {}
    if spec_file.is_file():
        loaded = yaml.safe_load(spec_file.read_text(encoding="utf-8"))
        if isinstance(loaded, dict):
            spec = json.loads(json.dumps(loaded, default=str))
    missing_file = sweep_dir / "missing.txt"
    n_missing = 0
    if missing_file.is_file():
        n_missing = sum(1 for ln in missing_file.read_text().splitlines() if ln.strip())
    anchor = spec_file if spec_file.is_file() else summary
    created = dt.datetime.fromtimestamp(anchor.stat().st_mtime, tz=dt.timezone.utc)
    return rows, spec, n_missing, created


def publish(conn: Any, sweep_dir: Path) -> tuple[int, str]:
    """Upsert one sweep. Returns (number of runs, sweep status)."""
    from psycopg.types.json import Jsonb

    rows, spec, n_missing, created = load_sweep_dir(sweep_dir)
    sweep_id = sweep_dir.name
    status = sweep_status(rows, n_missing)
    name = spec.get("name") if isinstance(spec.get("name"), str) else sweep_id
    with conn.transaction(), conn.cursor() as cur:
        cur.execute(
            DDL_SWEEP, (sweep_id, name, created, Jsonb(spec), len(rows) + n_missing, status)
        )
        cur.executemany(
            DDL_RUN,
            [
                (
                    r.sweep_id,
                    r.idx,
                    r.run_id,
                    r.strategy,
                    Jsonb(r.params),
                    r.product,
                    r.bar,
                    r.start_ts,
                    r.end_ts,
                    r.status,
                    Jsonb(r.metrics),
                )
                for r in rows
            ],
        )
        # Drop runs a previous publish had that the summary no longer lists.
        cur.execute(
            "DELETE FROM dantes.runs WHERE sweep_id = %s AND idx <> ALL(%s)",
            (sweep_id, [r.idx for r in rows]),
        )
    return len(rows), status


def validate_sweep_id(sweep_id: str) -> None:
    if not _SWEEP_ID_RE.match(sweep_id):
        raise PublishError(f"invalid sweep id: {sweep_id!r}")
