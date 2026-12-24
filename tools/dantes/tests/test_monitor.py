import datetime as dt
import json
import os

import pytest

from dantes_cli import cli

NOW = dt.datetime(2026, 12, 23, 12, 0, 0, tzinfo=dt.timezone.utc)
NOW_NS = int(NOW.timestamp() * 1e9)
GB = 10**9
OK_FREE = 100 * GB


def frame(age_s, typ):
    msg = json.dumps({"type": typ, "product_id": "BTC-USD"})
    return json.dumps({"recv_ns": NOW_NS - int(age_s * 1e9), "msg": msg}) + "\n"


def healthy(last_age=5):
    return "".join(
        [frame(60, t) for t in ("last_match", "match", "ticker", "snapshot", "heartbeat")]
        + [frame(last_age, "l2update")]
    )


def write(d, name, text):
    (d / name).write_text(text)


def run(d, capsys, *extra, free=OK_FREE):
    args = cli.build_parser().parse_args(["monitor", "capture", "--captures", str(d), *extra])
    rc = cli._cmd_monitor_capture(args, now=NOW, free_fn=lambda _p: free)
    cap = capsys.readouterr()
    return rc, cap.out, cap.err


def test_healthy_prints_nothing(tmp_path, capsys):
    write(tmp_path, "2026-12-23.jsonl", healthy())
    assert run(tmp_path, capsys) == (0, "", "")


def test_healthy_json(tmp_path, capsys):
    write(tmp_path, "2026-12-23.jsonl", healthy())
    rc, out, err = run(tmp_path, capsys, "--json")
    status = json.loads(out)
    assert (rc, err) == (0, "")
    assert status["ok"] is True and status["newest_file"] == "2026-12-23.jsonl"


def test_stale_frame(tmp_path, capsys):
    write(tmp_path, "2026-12-23.jsonl", healthy(last_age=1420))
    rc, out, err = run(tmp_path, capsys)
    assert rc == 1 and out == ""
    assert err == "capture: newest frame is 1420 s old (max 300 s)\n"


def test_yesterday_file_allowed(tmp_path, capsys):
    write(tmp_path, "2026-12-22.jsonl", healthy())
    assert run(tmp_path, capsys)[0] == 0


def test_too_old_file(tmp_path, capsys):
    write(tmp_path, "2026-12-21.jsonl", healthy())
    rc, _, err = run(tmp_path, capsys)
    assert rc == 1 and "older than yesterday" in err


def test_missing_kind(tmp_path, capsys):
    text = "".join(frame(10, t) for t in ("match", "ticker", "heartbeat", "last_match"))
    write(tmp_path, "2026-12-23.jsonl", text)
    rc, _, err = run(tmp_path, capsys)
    assert rc == 1 and err.count("\n") == 1 and "no l2 frame" in err
    assert run(tmp_path, capsys, "--require", "match,ticker,heartbeat")[0] == 0


def test_last_match_is_not_match(tmp_path, capsys):
    write(tmp_path, "2026-12-23.jsonl", frame(10, "last_match") + frame(5, "ticker"))
    rc, _, err = run(tmp_path, capsys, "--require", "match,ticker")
    assert rc == 1 and "no match frame" in err


def test_slow_kind_uses_larger_window(tmp_path, capsys):
    # ~1.9 MB of ticker frames after the only match: outside a 1 MB tail, inside 4 x 1 MB
    pad = frame(20, "ticker") * 20000
    write(tmp_path, "2026-12-23.jsonl", frame(30, "match") + pad)
    assert 1024 * 1024 < len(pad) < 4 * 1024 * 1024
    assert run(tmp_path, capsys, "--require", "match,ticker", "--tail-mb", "1")[0] == 0
    rc, _, err = run(tmp_path, capsys, "--require", "match,ticker", "--tail-mb", "0.25")
    assert rc == 1 and "no match frame in the last 1 MB" in err


def test_low_free_space(tmp_path, capsys):
    write(tmp_path, "2026-12-23.jsonl", healthy())
    rc, _, err = run(tmp_path, capsys, free=10 * GB)
    assert rc == 1 and err == "disk: 10.0 GB free (min 50 GB)\n"


def test_half_written_last_line_ignored(tmp_path, capsys):
    write(tmp_path, "2026-12-23.jsonl", healthy() + '{"recv_ns": 1, "ms')
    assert run(tmp_path, capsys) == (0, "", "")


def test_future_file(tmp_path, capsys):
    write(tmp_path, "2026-12-23.jsonl", healthy())
    write(tmp_path, "2026-12-25.jsonl", healthy())
    rc, _, err = run(tmp_path, capsys)
    assert rc == 1 and "2026-12-25.jsonl is dated in the future" in err
    assert "newest frame" not in err


def test_empty_file(tmp_path, capsys):
    write(tmp_path, "2026-12-23.jsonl", "")
    rc, _, err = run(tmp_path, capsys)
    assert rc == 1 and "is empty" in err


def test_no_files(tmp_path, capsys):
    write(tmp_path, "notes.txt", "x")
    rc, _, err = run(tmp_path, capsys)
    assert rc == 1 and "no <YYYY-MM-DD>.jsonl" in err


def test_missing_dir(tmp_path, capsys):
    assert run(tmp_path / "nope", capsys)[0] == 3


def test_bad_arguments(tmp_path, capsys):
    assert run(tmp_path, capsys, "--require", "bogus")[0] == 2
    with pytest.raises(SystemExit) as e:
        cli.main(["monitor", "capture"])
    assert e.value.code == 2


# retain

TODAY = dt.date(2026, 12, 23)


def make_files(d):
    names = [
        "2026-12-01.jsonl",
        "2026-12-19.jsonl",
        "2026-12-20.jsonl",
        "2026-12-21.jsonl",
        "2026-12-23.jsonl",
        "2026-12-30.jsonl",
        "2026-12-01.jsonl.bak",
        "notes.txt",
        "2026-13-01.jsonl",
        "bars-2026-12-01.jsonl",
    ]
    for n in names:
        (d / n).write_text("x")
        os.utime(d / n, (NOW.timestamp(), NOW.timestamp()))  # fresh mtime everywhere
    (d / "2026-12-02.jsonl").mkdir()


def retain(d, capsys, keep, *extra):
    args = cli.build_parser().parse_args(
        ["monitor", "retain", "--captures", str(d), "--keep-days", str(keep), *extra]
    )
    rc = cli._cmd_monitor_retain(args, today=TODAY)
    return rc, capsys.readouterr()


def test_retain_dry_run(tmp_path, capsys):
    make_files(tmp_path)
    before = sorted(os.listdir(tmp_path))
    rc, cap = retain(tmp_path, capsys, 3)
    assert rc == 0
    assert cap.out.splitlines() == [
        f"would delete {tmp_path}/2026-12-01.jsonl",
        f"would delete {tmp_path}/2026-12-19.jsonl",
        f"would delete {tmp_path}/2026-12-20.jsonl",
    ]
    assert sorted(os.listdir(tmp_path)) == before


def test_retain_apply(tmp_path, capsys):
    make_files(tmp_path)
    rc, cap = retain(tmp_path, capsys, 3, "--apply")
    assert rc == 0 and cap.out.count("deleted ") == 3
    assert sorted(os.listdir(tmp_path)) == sorted(
        [
            "2026-12-02.jsonl",
            "2026-12-21.jsonl",
            "2026-12-23.jsonl",
            "2026-12-30.jsonl",
            "2026-12-01.jsonl.bak",
            "notes.txt",
            "2026-13-01.jsonl",
            "bars-2026-12-01.jsonl",
        ]
    )


def test_retain_window_boundary(tmp_path, capsys):
    make_files(tmp_path)
    rc, cap = retain(tmp_path, capsys, 4)  # keeps 20..23; 19 goes
    assert "2026-12-19.jsonl" in cap.out and "2026-12-20.jsonl" not in cap.out


def test_retain_refuses_small_keep_days(tmp_path, capsys):
    make_files(tmp_path)
    rc, cap = retain(tmp_path, capsys, 2, "--apply")
    assert rc == 2 and "at least 3" in cap.err
    assert (tmp_path / "2026-12-01.jsonl").exists()


def test_retain_missing_dir(tmp_path, capsys):
    assert retain(tmp_path / "nope", capsys, 3)[0] == 3
