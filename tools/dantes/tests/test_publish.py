import datetime as dt
import json
import os
import re
from pathlib import Path

import pytest

from dantes_cli import publish as pub

REPO = Path(__file__).resolve().parents[3]

HEADER = (
    "index,run_id,strategy,params.fast,params.lookback,params.slow,product,bar,"
    "start,end,fees_bps,slippage_bps,status,sharpe,trades\n"
)
CSV = (
    HEADER
    + """\
0,s-0,sma_cross,5,,30,BTC-USD,1m,2024-01-01T00:00:00Z,2024-02-01T00:00:00Z,60,5,ok,1.25,12
1,s-1,breakout,,20,,BTC-USD,1m,2024-01-01T00:00:00Z,2024-02-01T00:00:00Z,60,5,ok,-0.5,7
2,,,,,,,,,,,,error,,
"""
)


def rows():
    return pub.rows_from_csv("sw1", CSV.splitlines(keepends=True))


def test_heterogeneous_params():
    r = rows()
    assert r[0].params == {"fast": 5, "slow": 30}
    assert r[1].params == {"lookback": 20}
    assert r[2].params == {}


def test_fields_and_metrics():
    r0, r1, r2 = rows()
    assert (r0.sweep_id, r0.idx, r0.run_id, r0.strategy) == ("sw1", 0, "s-0", "sma_cross")
    assert r0.start_ts == dt.datetime(2024, 1, 1, tzinfo=dt.timezone.utc)
    assert r0.metrics == {"sharpe": 1.25, "trades": 12}
    assert isinstance(r0.metrics["trades"], int)
    assert r1.metrics["sharpe"] == -0.5


def test_error_row_has_nulls():
    r2 = rows()[2]
    assert r2.status == "error"
    assert r2.run_id is None and r2.product is None and r2.start_ts is None
    assert r2.metrics == {}


def test_missing_columns():
    with pytest.raises(pub.PublishError):
        pub.rows_from_csv("x", ["a,b\n", "1,2\n"])


def test_sweep_status():
    r = rows()
    assert pub.sweep_status(r[:2], 0) == "ok"
    assert pub.sweep_status(r[:2], 1) == "failed"
    assert pub.sweep_status(r, 0) == "failed"


def test_sweep_id_validation():
    pub.validate_sweep_id("sma-grid_2024.01")
    for bad in ("", "../x", "a/b", "-x"):
        with pytest.raises(pub.PublishError):
            pub.validate_sweep_id(bad)


def test_dashboard_sql_only_dantes():
    dash = json.loads((REPO / "deploy/grafana/dantes-sweeps.json").read_text())
    assert dash["uid"] == "dantes-sweeps"
    sqls = [t["rawSql"] for p in dash["panels"] for t in p["targets"]]
    sqls += [v["query"] for v in dash["templating"]["list"] if v["type"] == "query"]
    assert sqls
    for sql in sqls:
        refs = re.findall(r"\b(?:FROM|JOIN)\s+([A-Za-z_][\w.]*)", sql)
        assert refs and all(r.startswith("dantes.") for r in refs), sql
    assert any(v["type"] == "datasource" for v in dash["templating"]["list"])


DSN = os.environ.get("DANTES_PG_DSN")


@pytest.mark.skipif(not DSN, reason="DANTES_PG_DSN not set")
def test_publish_twice_is_idempotent(tmp_path):
    import psycopg

    sweep = tmp_path / "test-sweep-idempotent"
    sweep.mkdir()
    (sweep / "summary.csv").write_text(CSV)
    (sweep / "sweep.yaml").write_text("name: t\nstrategy: sma_cross\n")
    with psycopg.connect(DSN) as conn:
        conn.execute((REPO / "deploy/sql/dantes.sql").read_text())
        conn.commit()
        try:
            counts = []
            for _ in range(2):
                pub.publish(conn, sweep)
                counts.append(
                    (
                        conn.execute(
                            "SELECT count(*) FROM dantes.sweeps WHERE sweep_id=%s", (sweep.name,)
                        ).fetchone()[0],
                        conn.execute(
                            "SELECT count(*) FROM dantes.runs WHERE sweep_id=%s", (sweep.name,)
                        ).fetchone()[0],
                    )
                )
            assert counts[0] == counts[1] == (1, 3)
        finally:
            conn.execute("DELETE FROM dantes.sweeps WHERE sweep_id=%s", (sweep.name,))
            conn.commit()
