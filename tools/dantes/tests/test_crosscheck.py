import datetime as dt
import json
import stat

import pytest

from dantes_cli import cli

DAY = "2026-12-21"
START, END = "2026-12-21T00:01:00Z", "2026-12-22T00:58:00Z"


def build_line(trades=100000, missing=0, complete=True):
    return {
        "type": "build",
        "trades": trades,
        "trades_missing": missing,
        "complete_start": START if complete else None,
        "complete_end": END if complete else None,
    }


def summary(explained=0, unexplained=0):
    return {"type": "summary", "explained": explained, "unexplained": unexplained}


def mismatch(ts, explained):
    return {"type": "mismatch", "ts": ts, "kind": "differs", "explained": explained}


def stand_in(path, lines, rc=0, err=""):
    text = "".join(json.dumps(x) + "\n" for x in lines)
    path.write_text(f"#!/bin/sh\ncat <<'EOF_'\n{text}EOF_\necho '{err}' >&2\nexit {rc}\n")
    path.chmod(path.stat().st_mode | stat.S_IEXEC)


class Env:
    def __init__(self, tmp):
        self.bin = tmp / "bin"
        self.bin.mkdir()
        self.captures = tmp / "cap"
        self.captures.mkdir()
        for d in ("2026-12-21", "2026-12-22"):
            (self.captures / f"{d}.jsonl").write_text("{}\n")
        self.reports = tmp / "reports"
        self.tmp = tmp
        self.calls = tmp / "calls.log"
        self.set_bars({})
        self.set_backfill()

    def set_bars(self, per_product):
        """per_product: product -> dict(build=[lines], build_rc, diff=[lines], diff_rc)."""
        body = ['echo "$@" >> ' + str(self.calls), 'sub="$1"; shift', "prod=''"]
        body.append('while [ $# -gt 0 ]; do [ "$1" = --product ] && prod="$2"; shift; done')
        body.append('exec "$(dirname "$0")/bars-$sub-$prod"')
        (self.bin / "dantes-bars").write_text("#!/bin/sh\n" + "\n".join(body) + "\n")
        (self.bin / "dantes-bars").chmod(0o755)
        for prod, cfg in per_product.items():
            stand_in(
                self.bin / f"bars-build-{prod}",
                cfg.get("build", [build_line()]),
                cfg.get("build_rc", 0),
            )
            stand_in(
                self.bin / f"bars-diff-{prod}", cfg.get("diff", [summary()]), cfg.get("diff_rc", 0)
            )

    def set_backfill(self, rc=0):
        (self.bin / "dantes-backfill").write_text(
            f'#!/bin/sh\necho "backfill $@" >> {self.calls}\necho oops >&2\nexit {rc}\n'
        )
        (self.bin / "dantes-backfill").chmod(0o755)

    def run(self, capsys, *extra, products="BTC-USD", now=None):
        argv = [
            "crosscheck", "--captures", str(self.captures),
            "--bars-capture", str(self.tmp / "bc"), "--bars-rest", str(self.tmp / "br"),
            "--reports", str(self.reports), "--product", products,
            "--bin-dir", str(self.bin), *extra,
        ]  # fmt: skip
        args = cli.build_parser().parse_args(argv)
        rc = cli._cmd_crosscheck(args, now=now)
        cap = capsys.readouterr()
        return rc, cap.out, cap.err

    def report(self, product="BTC-USD"):
        return json.loads((self.reports / DAY / f"{product}.json").read_text())

    def history(self):
        p = self.reports / "history.jsonl"
        return [json.loads(x) for x in p.read_text().splitlines()]


@pytest.fixture
def env(tmp_path):
    return Env(tmp_path)


def test_all_clear(env, capsys):
    env.set_bars({"BTC-USD": {}})
    assert env.run(capsys, "--day", DAY) == (0, "", "")
    rep = env.report()
    assert rep["status"] == "ok" and rep["completeness"] == 1.0
    assert rep["day"] == DAY and rep["build"]["type"] == "build" and rep["diff"]["unexplained"] == 0
    assert env.history() == [rep]
    assert (env.reports / DAY / "BTC-USD.build.jsonl").is_file()
    assert (env.reports / DAY / "BTC-USD.diff.jsonl").is_file()
    calls = env.calls.read_text()
    assert f"--first-day {DAY} --last-day 2026-12-22" in calls
    assert f"--start {START} --end {END}" in calls


def test_capture_loss_within_threshold(env, capsys):
    env.set_bars(
        {
            "BTC-USD": {
                "build": [build_line(99999, 1)],
                "diff": [mismatch(START, True), summary(explained=1)],
                "diff_rc": 1,
            }
        }
    )
    assert env.run(capsys, "--day", DAY) == (0, "", "")
    rep = env.report()
    assert rep["status"] == "capture_loss"
    assert rep["completeness"] == pytest.approx(0.99999)


def test_capture_loss_above_threshold(env, capsys):
    env.set_bars(
        {
            "BTC-USD": {
                "build": [build_line(99000, 1000)],
                "diff": [mismatch(START, True), summary(explained=1)],
                "diff_rc": 1,
            }
        }
    )
    rc, out, err = env.run(capsys, "--day", DAY)
    assert (rc, out) == (1, "")
    assert err.count("\n") == 1 and "1000 missing" in err and err.startswith("BTC-USD 2026-12-21:")
    assert env.report()["status"] == "mismatch"
    # the same loss passes with a looser threshold
    assert env.run(capsys, "--day", DAY, "--max-missing-fraction", "0.05")[0] == 0


def test_unexplained(env, capsys):
    t = "2026-12-21T04:17:00Z"
    env.set_bars(
        {
            "BTC-USD": {
                "diff": [mismatch("2026-12-21T01:00:00Z", True), mismatch(t, False)]
                + [mismatch("2026-12-21T05:00:00Z", False), mismatch("2026-12-21T06:00:00Z", False)]
                + [summary(explained=1, unexplained=3)],
                "diff_rc": 1,
            }
        }
    )
    rc, out, err = env.run(capsys, "--day", DAY)
    path = env.reports / DAY / "BTC-USD.json"
    assert (rc, out) == (1, "")
    assert err == f"BTC-USD {DAY}: 3 unexplained mismatches (first at {t}), see {path}\n"
    assert env.report()["status"] == "mismatch"


def test_no_complete_range(env, capsys):
    env.set_bars({"BTC-USD": {"build": [build_line(complete=False)], "build_rc": 3}})
    rc, out, err = env.run(capsys, "--day", DAY)
    assert (rc, out) == (3, "")
    assert "no complete minute" in err and "mismatch" not in err
    assert env.report()["status"] == "unchecked"
    assert "backfill" not in env.calls.read_text()


def test_missing_next_day_file(env, capsys):
    (env.captures / "2026-12-22.jsonl").unlink()
    rc, out, err = env.run(capsys, "--day", DAY)
    assert rc == 3 and "2026-12-22.jsonl" in err and "not yet ready" in err
    assert not env.reports.exists()


def test_failing_backfill(env, capsys):
    env.set_bars({"BTC-USD": {}})
    env.set_backfill(rc=1)
    rc, out, err = env.run(capsys, "--day", DAY)
    assert rc == 3 and "dantes-backfill failed" in err and "oops" in err
    assert env.report()["status"] == "unchecked"
    assert "diff" not in env.calls.read_text()


def test_failing_build(env, capsys):
    env.set_bars({"BTC-USD": {"build": [], "build_rc": 1}})
    rc, out, err = env.run(capsys, "--day", DAY)
    assert rc == 3 and "dantes-bars build failed" in err
    assert env.history()[0]["status"] == "unchecked"


def test_failing_diff_is_unchecked(env, capsys):
    env.set_bars({"BTC-USD": {"diff": [], "diff_rc": 3}})
    rc, _, err = env.run(capsys, "--day", DAY)
    assert rc == 3 and "dantes-bars diff failed" in err


def test_two_products_mixed(env, capsys):
    env.set_bars(
        {
            "BTC-USD": {"diff": [mismatch(START, False), summary(unexplained=1)], "diff_rc": 1},
            "ETH-USD": {"build": [build_line(complete=False)], "build_rc": 3},
            "SOL-USD": {},
        }
    )
    rc, out, err = env.run(capsys, "--day", DAY, products="BTC-USD,ETH-USD,SOL-USD")
    assert rc == 3  # could not check wins, both are reported
    lines = err.splitlines()
    assert len(lines) == 2
    assert "BTC-USD" in lines[0] and "1 unexplained mismatch (" in lines[0]
    assert "ETH-USD" in lines[1] and "not checked" in lines[1]
    assert [h["status"] for h in env.history()] == ["mismatch", "unchecked", "ok"]


def test_rerun_replaces_history(env, capsys):
    env.set_bars({"BTC-USD": {}})
    env.run(capsys, "--day", DAY)
    env.set_bars({"BTC-USD": {"build": [build_line(99000, 1000)], "diff": [summary()]}})
    assert env.run(capsys, "--day", DAY)[0] == 1
    hist = env.history()
    assert len(hist) == 1 and hist[0]["status"] == "mismatch"
    assert env.report()["status"] == "mismatch"
    env.set_bars({"BTC-USD": {}})
    assert env.run(capsys, "--day", DAY)[0] == 0
    assert [h["status"] for h in env.history()] == ["ok"]


def test_history_keeps_other_days(env, capsys):
    env.set_bars({"BTC-USD": {}})
    env.run(capsys, "--day", DAY)
    for d in ("2026-12-22", "2026-12-23"):
        (env.captures / f"{d}.jsonl").write_text("{}\n")
    env.run(capsys, "--day", "2026-12-22")
    assert [h["day"] for h in env.history()] == [DAY, "2026-12-22"]


def test_default_day_is_yesterday(env, capsys):
    env.set_bars({"BTC-USD": {}})
    now = dt.datetime(2026, 12, 22, 1, 30, tzinfo=dt.timezone.utc)
    assert env.run(capsys, now=now) == (0, "", "")
    assert env.report()["day"] == DAY


def test_verbose_prints_progress(env, capsys):
    env.set_bars({"BTC-USD": {}})
    rc, out, err = env.run(capsys, "--day", DAY, "--verbose")
    assert rc == 0 and "BTC-USD: ok" in out and err == ""


def test_bad_arguments(env, capsys):
    assert env.run(capsys, "--day", "yesterday")[0] == 2
    assert env.run(capsys, "--day", DAY, "--max-missing-fraction", "2")[0] == 2
    assert env.run(capsys, "--day", DAY, products="../x")[0] == 2
    with pytest.raises(SystemExit) as e:
        cli.build_parser().parse_args(["crosscheck"])
    assert e.value.code == 2


def test_missing_binaries(env, capsys):
    (env.bin / "dantes-backfill").unlink()
    rc, _, err = env.run(capsys, "--day", DAY)
    assert rc == 3 and "dantes-backfill" in err
