"""Sweep specs: validation, grid expansion, manifest and sbatch rendering."""

from __future__ import annotations

import ast
import datetime as dt
import itertools
import json
import operator
import re
from dataclasses import dataclass
from decimal import Decimal, InvalidOperation
from pathlib import Path
from typing import Any

import yaml

BIN_DIR = "/opt/dantes/bin"
_NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._-]*$")
_BAR_RE = re.compile(r"^[1-9][0-9]*[smhd]$")
_BAR_SECONDS = {"s": 1, "m": 60, "h": 3600, "d": 86400}
_KNOWN = {
    "name",
    "product",
    "bar",
    "start",
    "end",
    "costs",
    "initial_cash",
    "max_concurrent",
    "strategy",
    "grid",
    "constraints",
    "allow_short",
}
_REQUIRED = ("name", "product", "bar", "start", "end", "initial_cash", "strategy", "grid")

Number = int | float


class SweepError(Exception):
    """The sweep file is invalid or a Slurm call failed."""


@dataclass(frozen=True)
class SweepSpec:
    name: str
    products: tuple[str, ...]
    bar: str
    start: str
    end: str
    fees_bps: Number
    slippage_bps: Number
    initial_cash: str
    max_concurrent: int
    strategy: str
    grid: dict[str, list[Number]]
    constraints: tuple[str, ...]
    allow_short: bool


def _is_num(v: Any) -> bool:
    return isinstance(v, int | float) and not isinstance(v, bool)


def _timestamp(key: str, v: Any) -> str:
    if isinstance(v, dt.datetime):  # YAML parses unquoted timestamps
        if v.tzinfo is not None:
            v = v.astimezone(dt.timezone.utc)
        v = v.replace(tzinfo=None)
        text = v.strftime("%Y-%m-%dT%H:%M:%SZ")
    elif isinstance(v, str):
        text = v
        try:
            dt.datetime.strptime(text, "%Y-%m-%dT%H:%M:%SZ")
        except ValueError:
            raise SweepError(f"{key}: expected YYYY-MM-DDTHH:MM:SSZ, got {v!r}") from None
    else:
        raise SweepError(f"{key}: expected a UTC timestamp, got {v!r}")
    return text


def _expand_range(key: str, r: Any) -> list[Number]:
    if not (isinstance(r, list) and len(r) == 3 and all(_is_num(x) for x in r)):
        raise SweepError(f"grid.{key}.range must be [start, stop, step]")
    if all(isinstance(x, int) for x in r):
        start, stop, step = r
        if step <= 0:
            raise SweepError(f"grid.{key}.range: step must be positive")
        return list(range(start, stop + 1, step))
    start, stop, step = (Decimal(str(x)) for x in r)
    if step <= 0:
        raise SweepError(f"grid.{key}.range: step must be positive")
    out: list[Number] = []
    v = start
    while v <= stop:
        out.append(float(v))
        v += step
    return out


def _parse_grid(raw: Any) -> dict[str, list[Number]]:
    if not isinstance(raw, dict) or not raw:
        raise SweepError("grid must be a non-empty mapping")
    grid: dict[str, list[Number]] = {}
    for key, spec in raw.items():
        if not isinstance(key, str) or not key:
            raise SweepError(f"grid: bad parameter name {key!r}")
        if isinstance(spec, dict):
            if set(spec) != {"range"}:
                raise SweepError(f"grid.{key}: only 'range' is supported")
            values = _expand_range(key, spec["range"])
        elif isinstance(spec, list):
            values = list(spec)
        else:
            raise SweepError(f"grid.{key}: expected a list or {{range: [start, stop, step]}}")
        if not values or not all(_is_num(v) for v in values):
            raise SweepError(f"grid.{key}: needs at least one value, all numbers")
        grid[key] = values
    return grid


_OPS: dict[type, Any] = {
    ast.Add: operator.add,
    ast.Sub: operator.sub,
    ast.Mult: operator.mul,
    ast.Div: operator.truediv,
    ast.FloorDiv: operator.floordiv,
    ast.Mod: operator.mod,
    ast.Pow: operator.pow,
    ast.Lt: operator.lt,
    ast.LtE: operator.le,
    ast.Gt: operator.gt,
    ast.GtE: operator.ge,
    ast.Eq: operator.eq,
    ast.NotEq: operator.ne,
}


_ALLOWED_NODES = (
    ast.Expression,
    ast.Compare,
    ast.BoolOp,
    ast.And,
    ast.Or,
    ast.BinOp,
    ast.UnaryOp,
    ast.USub,
    ast.UAdd,
    ast.Not,
    ast.Load,
    *_OPS,
)


def _parse_constraint(text: str, names: set[str]) -> ast.Expression:
    try:
        tree = ast.parse(text, mode="eval")
    except SyntaxError as e:
        raise SweepError(f"constraint {text!r}: syntax error: {e.msg}") from None
    for node in ast.walk(tree):
        if isinstance(node, ast.Name):
            if node.id not in names:
                raise SweepError(f"constraint {text!r}: unknown parameter {node.id!r}")
        elif isinstance(node, ast.Constant):
            if not _is_num(node.value):
                raise SweepError(f"constraint {text!r}: only numeric constants are allowed")
        elif not isinstance(node, _ALLOWED_NODES):
            raise SweepError(f"constraint {text!r}: unsupported syntax ({type(node).__name__})")
    return tree


def _eval(node: ast.AST, env: dict[str, Number]) -> Any:
    if isinstance(node, ast.Expression):
        return _eval(node.body, env)
    if isinstance(node, ast.Constant):
        return node.value
    if isinstance(node, ast.Name):
        return env[node.id]
    if isinstance(node, ast.BoolOp):
        results = (_eval(v, env) for v in node.values)
        return all(results) if isinstance(node.op, ast.And) else any(results)
    if isinstance(node, ast.UnaryOp):
        v = _eval(node.operand, env)
        if isinstance(node.op, ast.Not):
            return not v
        return -v if isinstance(node.op, ast.USub) else +v
    if isinstance(node, ast.BinOp):
        try:
            return _OPS[type(node.op)](_eval(node.left, env), _eval(node.right, env))
        except (ZeroDivisionError, OverflowError):
            return float("nan")
    if isinstance(node, ast.Compare):
        left = _eval(node.left, env)
        for op, comp in zip(node.ops, node.comparators, strict=True):
            right = _eval(comp, env)
            if not _OPS[type(op)](left, right):
                return False
            left = right
        return True
    raise SweepError(f"cannot evaluate {type(node).__name__}")  # unreachable after validation


def parse_spec(text: str) -> SweepSpec:
    try:
        raw = yaml.safe_load(text)
    except yaml.YAMLError as e:
        raise SweepError(f"not valid YAML: {e}") from None
    if not isinstance(raw, dict):
        raise SweepError("sweep file must be a mapping")
    unknown = sorted(set(raw) - _KNOWN)
    if unknown:
        raise SweepError(f"unknown field(s): {', '.join(map(str, unknown))}")
    missing = [k for k in _REQUIRED if k not in raw]
    if missing:
        raise SweepError(f"missing field(s): {', '.join(missing)}")

    name = raw["name"]
    if not isinstance(name, str) or not _NAME_RE.match(name):
        raise SweepError(f"name must match {_NAME_RE.pattern}")
    prod = raw["product"]
    products = [prod] if isinstance(prod, str) else prod
    if (
        not isinstance(products, list)
        or not products
        or not all(isinstance(p, str) and p for p in products)
    ):
        raise SweepError("product must be a string or a non-empty list of strings")
    if len(set(products)) != len(products):
        raise SweepError("product list has duplicates")
    bar = raw["bar"]
    if (
        not isinstance(bar, str)
        or not _BAR_RE.match(bar)
        or 86400 % (int(bar[:-1]) * _BAR_SECONDS[bar[-1]])
    ):
        raise SweepError(f"bar: {bar!r} is not a bar size that divides one day (1m, 1h, ...)")
    start, end = _timestamp("start", raw["start"]), _timestamp("end", raw["end"])
    if start >= end:
        raise SweepError("end must be after start")

    costs = raw.get("costs") or {}
    if not isinstance(costs, dict) or set(costs) - {"fees_bps", "slippage_bps"}:
        raise SweepError("costs: only fees_bps and slippage_bps are allowed")
    for k, v in costs.items():
        if not _is_num(v) or not 0 <= v < 10000:
            raise SweepError(f"costs.{k}: must be a number in [0, 10000)")
    cash = raw["initial_cash"]
    if isinstance(cash, int | float) and not isinstance(cash, bool):
        cash = str(cash)  # tolerate an unquoted number
    try:
        if not isinstance(cash, str) or Decimal(cash) <= 0 or not Decimal(cash).is_finite():
            raise InvalidOperation
    except InvalidOperation:
        raise SweepError("initial_cash must be a positive decimal string") from None
    conc = raw.get("max_concurrent", 0)
    if isinstance(conc, bool) or not isinstance(conc, int) or conc < 0:
        raise SweepError("max_concurrent must be a non-negative integer (0 = unlimited)")
    strategy = raw["strategy"]
    if not isinstance(strategy, str) or not strategy:
        raise SweepError("strategy must be a non-empty string")
    allow_short = raw.get("allow_short", False)
    if not isinstance(allow_short, bool):
        raise SweepError("allow_short must be a boolean")

    grid = _parse_grid(raw["grid"])
    cons = raw.get("constraints") or []
    if not isinstance(cons, list) or not all(isinstance(c, str) for c in cons):
        raise SweepError("constraints must be a list of strings")
    for c in cons:
        _parse_constraint(c, set(grid))
    return SweepSpec(
        name=name,
        products=tuple(products),
        bar=bar,
        start=start,
        end=end,
        fees_bps=costs.get("fees_bps", 0),
        slippage_bps=costs.get("slippage_bps", 0),
        initial_cash=cash,
        max_concurrent=conc,
        strategy=strategy,
        grid=grid,
        constraints=tuple(cons),
        allow_short=allow_short,
    )


def expand(spec: SweepSpec) -> list[tuple[str, dict[str, Number]]]:
    """(product, params) for every grid point passing the constraints.

    Order: product, then the grid keys in file order (the last key varies fastest).
    """
    trees = [_parse_constraint(c, set(spec.grid)) for c in spec.constraints]
    keys = list(spec.grid)
    out: list[tuple[str, dict[str, Number]]] = []
    for product in spec.products:
        for values in itertools.product(*spec.grid.values()):
            params = dict(zip(keys, values, strict=True))
            if all(_eval(t, params) for t in trees):
                out.append((product, params))
    return out


def manifest_lines(spec: SweepSpec, sweep_id: str, data_root: str) -> list[str]:
    points = expand(spec)
    if not points:
        raise SweepError("the grid is empty after applying constraints")
    lines = []
    for i, (product, params) in enumerate(points):
        entry = {
            "run_id": f"{sweep_id}-{i:04d}",
            "strategy": spec.strategy,
            "params": params,
            "product": product,
            "bar": spec.bar,
            "start": spec.start,
            "end": spec.end,
            "fees_bps": spec.fees_bps,
            "slippage_bps": spec.slippage_bps,
            "initial_cash": spec.initial_cash,
            "allow_short": spec.allow_short,
            "data_root": data_root,
        }
        lines.append(json.dumps(entry, separators=(",", ":"), allow_nan=False))
    return lines


def render_run_sbatch(spec: SweepSpec, sweep_id: str, n: int, cluster_dir: str) -> str:
    conc = f"%{spec.max_concurrent}" if spec.max_concurrent else ""
    return f"""#!/bin/bash
#SBATCH --job-name=dantes-{sweep_id}
#SBATCH --array=0-{n - 1}{conc}
#SBATCH --requeue
#SBATCH --output={cluster_dir}/slurm-%A_%a.out
{BIN_DIR}/dantes-bt --manifest {cluster_dir}/manifest.jsonl --index $SLURM_ARRAY_TASK_ID \\
  --results {cluster_dir}
"""


def render_aggregate_sbatch(sweep_id: str, n: int, cluster_dir: str) -> str:
    return f"""#!/bin/bash
#SBATCH --job-name=dantes-agg-{sweep_id}
#SBATCH --output={cluster_dir}/aggregate-%j.out
{BIN_DIR}/dantes-aggregate --results {cluster_dir} --expect {n}
"""


def make_sweep_id(name: str, now: dt.datetime) -> str:
    return f"{name}-{now.astimezone(dt.timezone.utc).strftime('%Y%m%dT%H%M%SZ')}"


def write_sweep_dir(
    sweep_dir: Path, source_text: str, manifest: list[str], run_sbatch: str, agg_sbatch: str
) -> None:
    sweep_dir.mkdir(parents=True, exist_ok=False)
    (sweep_dir / "sweep.yaml").write_text(source_text, encoding="utf-8")
    (sweep_dir / "manifest.jsonl").write_text("".join(f"{ln}\n" for ln in manifest))
    (sweep_dir / "run.sbatch").write_text(run_sbatch)
    (sweep_dir / "aggregate.sbatch").write_text(agg_sbatch)
