import datetime as dt
import json
import re
from pathlib import Path

import pytest

from dantes_cli import cli, slurm, sweep

GOLDEN = Path(__file__).parent / "golden"

SPEC = """\
name: sma-grid
product: BTC-USD
bar: 1m
start: 2023-01-01T00:00:00Z
end: 2025-01-01T00:00:00Z
costs: {fees_bps: 60, slippage_bps: 5}
initial_cash: "10000"
max_concurrent: 6
strategy: sma_cross
grid:
  fast: [5, 10, 20]
  slow: {range: [30, 70, 10]}
constraints: ["fast < slow"]
"""
NOW = dt.datetime(2026, 1, 2, 3, 4, 5, tzinfo=dt.timezone.utc)
SWEEP_ID = "sma-grid-20260102T030405Z"


def with_spec(**changes):
    import yaml

    d = yaml.safe_load(SPEC)
    d.update(changes)
    return yaml.safe_dump(d)


def validate_manifest_line(line: str) -> None:
    """Checks a line against the manifest table in docs/result-schema.md."""
    m = json.loads(line)
    required = {
        "run_id": str,
        "strategy": str,
        "params": dict,
        "product": str,
        "bar": str,
        "start": str,
        "end": str,
        "initial_cash": str,
        "data_root": str,
    }
    optional = {"fees_bps": (int, float), "slippage_bps": (int, float), "allow_short": bool}
    assert set(required) <= set(m) <= set(required) | set(optional)
    for k, t in required.items():
        assert isinstance(m[k], t), k
    for k, t in optional.items():
        if k in m:
            assert isinstance(m[k], t) and not (t is not bool and isinstance(m[k], bool)), k
    assert m["run_id"]
    assert all(isinstance(v, int | float) and not isinstance(v, bool) for v in m["params"].values())
    assert re.fullmatch(r"[1-9][0-9]*[smhd]", m["bar"])
    ts = r"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ"
    assert re.fullmatch(ts, m["start"]) and re.fullmatch(ts, m["end"]) and m["start"] < m["end"]
    assert float(m["initial_cash"]) > 0
    for k in ("fees_bps", "slippage_bps"):
        assert 0 <= m.get(k, 0) < 10000


def test_grid_expansion_and_constraints():
    spec = sweep.parse_spec(SPEC)
    pts = sweep.expand(spec)
    assert pts[0] == ("BTC-USD", {"fast": 5, "slow": 30})
    assert pts[-1] == ("BTC-USD", {"fast": 20, "slow": 70})
    assert len(pts) == 15  # all fast < slow
    assert pts == sweep.expand(spec)  # stable


def test_constraint_filters():
    spec = sweep.parse_spec(with_spec(grid={"fast": [5, 40], "slow": [30, 50]}))
    assert [p["fast"] for _, p in sweep.expand(spec)] == [5, 5, 40]


def test_constraint_arithmetic_and_boolean():
    text = with_spec(
        grid={"a": [1, 2, 3, 4], "b": [2]}, constraints=["a * b <= 6 and not a == 2", "a != 1"]
    )
    assert [p["a"] for _, p in sweep.expand(sweep.parse_spec(text))] == [3]


def test_product_list_is_part_of_grid():
    spec = sweep.parse_spec(
        with_spec(product=["BTC-USD", "ETH-USD"], grid={"fast": [1, 2]}, constraints=[])
    )
    assert [(p, g["fast"]) for p, g in sweep.expand(spec)] == [
        ("BTC-USD", 1),
        ("BTC-USD", 2),
        ("ETH-USD", 1),
        ("ETH-USD", 2),
    ]


def test_range_is_inclusive_and_float_steps_are_exact():
    assert sweep._expand_range("x", [30, 200, 10])[-1] == 200
    assert sweep._expand_range("x", [0.1, 0.5, 0.1]) == [0.1, 0.2, 0.3, 0.4, 0.5]


@pytest.mark.parametrize(
    "changes, message",
    [
        ({"constraints": ["__import__('os')"]}, "unsupported syntax|unknown parameter"),
        ({"constraints": ["fast <"]}, "syntax error"),
        ({"constraints": ["nope < 3"]}, "unknown parameter"),
        ({"constraints": ["fast.real < 3"]}, "unsupported syntax"),
        ({"bar": "7m"}, "divides one day"),
        ({"bar": "1w"}, "divides one day"),
        ({"end": "2022-01-01T00:00:00Z"}, "after start"),
        ({"start": "yesterday"}, "start"),
        ({"initial_cash": "-5"}, "initial_cash"),
        ({"costs": {"fees": 1}}, "costs"),
        ({"grid": {}}, "grid"),
        ({"grid": {"fast": {"range": [1, 5]}}}, "range"),
        ({"grid": {"fast": {"range": [1, 5, 0]}}}, "step"),
        ({"max_concurrent": -1}, "max_concurrent"),
        ({"name": "a/b"}, "name"),
        ({"extra": 1}, "unknown field"),
    ],
)
def test_invalid_specs(changes, message):
    with pytest.raises(sweep.SweepError, match=message):
        sweep.parse_spec(with_spec(**changes))


def test_missing_field():
    with pytest.raises(sweep.SweepError, match="missing field"):
        sweep.parse_spec("name: x\n")


def test_empty_grid_after_constraints():
    spec = sweep.parse_spec(with_spec(grid={"fast": [50], "slow": [30]}))
    with pytest.raises(sweep.SweepError, match="empty"):
        sweep.manifest_lines(spec, SWEEP_ID, "/data/bars")


def test_manifest_validates_against_schema():
    lines = sweep.manifest_lines(sweep.parse_spec(SPEC), SWEEP_ID, "/data/bars")
    assert len(lines) == 15
    for line in lines:
        validate_manifest_line(line)
    assert json.loads(lines[1])["run_id"] == f"{SWEEP_ID}-0001"
    assert json.loads(lines[0])["start"] == "2023-01-01T00:00:00Z"


def test_golden_files():
    spec = sweep.parse_spec(SPEC)
    lines = sweep.manifest_lines(spec, SWEEP_ID, "/data/bars")
    cdir = f"/results/{SWEEP_ID}"
    got = {
        "manifest_head.jsonl": "".join(f"{ln}\n" for ln in lines[:2]),
        "run.sbatch": sweep.render_run_sbatch(spec, SWEEP_ID, len(lines), cdir),
        "aggregate.sbatch": sweep.render_aggregate_sbatch(SWEEP_ID, len(lines), cdir),
    }
    for name, text in got.items():
        assert text == (GOLDEN / name).read_text(), name


def test_unlimited_concurrency_has_no_percent():
    spec = sweep.parse_spec(with_spec(max_concurrent=0))
    assert "--array=0-14\n" in sweep.render_run_sbatch(spec, "x", 15, "/results/x")


class FakeSlurm:
    def __init__(self, monkeypatch):
        self.calls = []
        monkeypatch.setattr(slurm, "run", self.run)

    def run(self, args):
        self.calls.append(args)
        return "41\n" if len(self.calls) == 1 else "42;cluster\n"


@pytest.fixture
def env(tmp_path, monkeypatch):
    monkeypatch.setenv("DANTES_RESULTS_ROOT", str(tmp_path / "results"))
    (tmp_path / "results").mkdir()
    f = tmp_path / "sweep.yaml"
    f.write_text(SPEC)
    return tmp_path, f


def run_sweep(f, *extra):
    args = cli.build_parser().parse_args(["sweep", str(f), *extra])
    return cli._cmd_sweep(args, now=NOW)


def test_sweep_submits_array_then_dependent_aggregate(env, monkeypatch, capsys):
    tmp, f = env
    fake = FakeSlurm(monkeypatch)
    assert run_sweep(f) == 0
    assert fake.calls == [
        ["sbatch", "--parsable", f"/results/{SWEEP_ID}/run.sbatch"],
        [
            "sbatch",
            "--parsable",
            "--dependency=afterok:41",
            "--kill-on-invalid-dep=yes",
            f"/results/{SWEEP_ID}/aggregate.sbatch",
        ],
    ]
    out = capsys.readouterr().out
    assert SWEEP_ID in out and "41" in out and "42" in out
    d = tmp / "results" / SWEEP_ID
    assert sorted(p.name for p in d.iterdir()) == [
        "aggregate.sbatch",
        "jobs.json",
        "manifest.jsonl",
        "run.sbatch",
        "sweep.yaml",
    ]
    assert json.loads((d / "jobs.json").read_text()) == {"array": "41", "aggregate": "42"}
    assert (d / "sweep.yaml").read_text() == SPEC


def test_dry_run_writes_and_submits_nothing(env, monkeypatch, capsys):
    tmp, f = env
    fake = FakeSlurm(monkeypatch)
    assert run_sweep(f, "--dry-run") == 0
    assert fake.calls == [] and list((tmp / "results").iterdir()) == []
    assert "15 runs" in capsys.readouterr().out


def test_invalid_sweep_file_exits_1(env, capsys):
    tmp, f = env
    f.write_text("name: x\n")
    assert run_sweep(f) == 1
    assert "missing field" in capsys.readouterr().err


def test_slurm_exec_prefix(monkeypatch):
    monkeypatch.delenv("DANTES_SLURM_EXEC", raising=False)
    assert slurm.exec_prefix()[-1] == "slurmctld"
    monkeypatch.setenv("DANTES_SLURM_EXEC", "")
    assert slurm.exec_prefix() == []
    monkeypatch.setenv("DANTES_SLURM_EXEC", "ssh head")
    assert slurm.exec_prefix() == ["ssh", "head"]


SACCT = """JobID|State
41_0|COMPLETED
41_0.batch|COMPLETED
41_1|COMPLETED
41_2|RUNNING
41_[3-7%2]|PENDING
41_8|CANCELLED by 0
"""


def test_parse_states():
    counts, _ = slurm.parse_states(SACCT)
    assert dict(counts) == {"COMPLETED": 2, "RUNNING": 1, "PENDING": 5, "CANCELLED": 1}
    _, jobs = slurm.parse_states("JobID|State\n42|PENDING\n42.batch|PENDING\n")
    assert jobs == {"42": "PENDING"}


def test_status(env, monkeypatch, capsys):
    tmp, f = env
    d = tmp / "results" / "s1"
    d.mkdir()
    (d / "jobs.json").write_text('{"array": "41", "aggregate": "42"}')
    monkeypatch.setattr(
        slurm, "sacct", lambda j: SACCT if j == "41" else "JobID|State\n42|PENDING\n"
    )
    assert cli.main(["status", "s1"]) == 0
    out = capsys.readouterr().out
    assert "COMPLETED    2" in out and "PENDING      5" in out
    assert "aggregate job 42: PENDING" in out


def test_status_unknown_sweep(env, capsys):
    assert cli.main(["status", "nope"]) == 1
    assert "jobs.json" in capsys.readouterr().err


SUMMARY = """\
index,run_id,strategy,params.fast,params.slow,product,bar,status,\
max_drawdown,sharpe,total_return,trades
0,r0,sma_cross,5,30,BTC-USD,1m,ok,0.2,0.5,0.1,10
1,r1,sma_cross,5,40,BTC-USD,1m,ok,0.1,1.5,0.3,12
2,r2,sma_cross,5,50,BTC-USD,1m,error,,,,
3,r3,sma_cross,5,60,BTC-USD,1m,ok,0.3,1.0,0.2,8
"""


def test_results_table(env, capsys):
    tmp, _ = env
    d = tmp / "results" / "s1"
    d.mkdir()
    (d / "summary.csv").write_text(SUMMARY)
    assert cli.main(["results", "s1", "--top", "2"]) == 0
    lines = capsys.readouterr().out.splitlines()
    assert lines[0].split() == [
        "index",
        "fast",
        "slow",
        "product",
        "sharpe",
        "total_return",
        "max_drawdown",
        "trades",
    ]
    assert [ln.split()[0] for ln in lines[1:3]] == ["1", "3"]
    assert "2 of 3 ok runs" in lines[3]
    assert cli.main(["results", "s1", "--by", "max_drawdown", "--asc", "--top", "1"]) == 0
    assert capsys.readouterr().out.splitlines()[1].split()[0] == "1"


def test_results_errors(env, capsys):
    tmp, _ = env
    assert cli.main(["results", "s1"]) == 1
    d = tmp / "results" / "s1"
    d.mkdir()
    (d / "summary.csv").write_text(SUMMARY)
    assert cli.main(["results", "s1", "--by", "nope"]) == 1
    assert "no column" in capsys.readouterr().err
