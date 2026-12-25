"""The ``dantes`` command line."""

from __future__ import annotations

import argparse
import csv
import datetime as dt
import json
import os
import sys
from pathlib import Path

from . import crosscheck, monitor, slurm, sweep
from . import publish as pub

DEFAULT_RESULTS_ROOT = "/results"
DEFAULT_DATA_ROOT = "/data/bars"


def _results_root() -> str:
    return os.environ.get("DANTES_RESULTS_ROOT", DEFAULT_RESULTS_ROOT)


def _cmd_sweep(args: argparse.Namespace, now: dt.datetime | None = None) -> int:
    try:
        text = Path(args.file).read_text(encoding="utf-8")
        spec = sweep.parse_spec(text)
        sweep_id = sweep.make_sweep_id(spec.name, now or dt.datetime.now(dt.timezone.utc))
        data_root = os.environ.get("DANTES_DATA_ROOT", DEFAULT_DATA_ROOT)
        manifest = sweep.manifest_lines(spec, sweep_id, data_root)
        n = len(manifest)
        cluster_dir = f"{os.environ.get('DANTES_CLUSTER_ROOT', DEFAULT_RESULTS_ROOT)}/{sweep_id}"
        run_sh = sweep.render_run_sbatch(spec, sweep_id, n, cluster_dir)
        agg_sh = sweep.render_aggregate_sbatch(sweep_id, n, cluster_dir)
        sweep_dir = Path(_results_root()) / sweep_id
        if args.dry_run:
            print(f"sweep {sweep_id}: {n} runs (dry run, nothing written or submitted)")
            for line in manifest[:3]:
                print(f"  {line}")
            if n > 3:
                print(f"  ... {n - 3} more")
            return 0
        sweep.write_sweep_dir(sweep_dir, text, manifest, run_sh, agg_sh)
        array_id = slurm.sbatch([f"{cluster_dir}/run.sbatch"])
        jobs = {"array": array_id}
        (sweep_dir / "jobs.json").write_text(json.dumps(jobs) + "\n")
        try:
            agg_id = slurm.sbatch(
                [
                    f"--dependency=afterok:{array_id}",
                    "--kill-on-invalid-dep=yes",
                    f"{cluster_dir}/aggregate.sbatch",
                ]
            )
        except sweep.SweepError:
            print(f"array job {array_id} was submitted; the aggregate job was not", file=sys.stderr)
            raise
        jobs["aggregate"] = agg_id
        (sweep_dir / "jobs.json").write_text(json.dumps(jobs) + "\n")
    except (sweep.SweepError, OSError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    print(f"sweep id:      {sweep_id}")
    print(f"runs:          {n}")
    print(f"array job:     {array_id}")
    print(f"aggregate job: {agg_id}")
    return 0


def _cmd_status(args: argparse.Namespace) -> int:
    try:
        pub.validate_sweep_id(args.sweep_id)
        jobs_file = Path(_results_root()) / args.sweep_id / "jobs.json"
        if not jobs_file.is_file():
            raise sweep.SweepError(f"{jobs_file} not found; was the sweep submitted?")
        jobs = json.loads(jobs_file.read_text())
        counts, _ = slurm.parse_states(slurm.sacct(jobs["array"]))
        print(f"sweep {args.sweep_id}: array job {jobs['array']}")
        if not counts:
            print("  no tasks known to sacct yet")
        for state, c in sorted(counts.items()):
            print(f"  {state:<12} {c}")
        agg = jobs.get("aggregate")
        if agg:
            _, states = slurm.parse_states(slurm.sacct(agg))
            print(f"aggregate job {agg}: {states.get(agg, 'UNKNOWN')}")
    except (pub.PublishError, sweep.SweepError, OSError, ValueError, KeyError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    return 0


def _num(v: str) -> float | None:
    try:
        return float(v)
    except ValueError:
        return None


def _cmd_results(args: argparse.Namespace) -> int:
    try:
        pub.validate_sweep_id(args.sweep_id)
    except pub.PublishError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    summary = Path(_results_root()) / args.sweep_id / "summary.csv"
    if not summary.is_file():
        print(f"error: {summary} not found; has the aggregate job finished?", file=sys.stderr)
        return 1
    with summary.open(newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        columns = reader.fieldnames or []
        rows = [r for r in reader if r.get("status") == "ok"]
    if args.by not in columns:
        print(f"error: no column {args.by!r}; have: {', '.join(columns)}", file=sys.stderr)
        return 1
    ranked = [r for r in rows if _num(r[args.by]) is not None]
    ranked.sort(key=lambda r: _num(r[args.by]) or 0.0, reverse=not args.asc)
    ranked = ranked[: args.top]
    shown = ["index"]
    shown += [c for c in columns if c.startswith("params.") or c == "product"]
    shown += [args.by]
    extra = ("total_return", "max_drawdown", "trades")
    shown += [c for c in extra if c in columns and c not in shown]
    table = [[r.get(c, "") for c in shown] for r in ranked]
    widths = [max([len(h), *(len(row[i]) for row in table)]) for i, h in enumerate(shown)]
    print("  ".join(h.removeprefix("params.").rjust(w) for h, w in zip(shown, widths, strict=True)))
    for row in table:
        print("  ".join(v.rjust(w) for v, w in zip(row, widths, strict=True)))
    print(f"({len(ranked)} of {len(rows)} ok runs, by {args.by})")
    return 0


def _cmd_publish(args: argparse.Namespace) -> int:
    dsn = args.dsn or os.environ.get("DANTES_PG_DSN")
    if not dsn:
        print("error: give --dsn or set DANTES_PG_DSN", file=sys.stderr)
        return 2
    try:
        pub.validate_sweep_id(args.sweep_id)
        sweep_dir = Path(args.results_root) / args.sweep_id
        import psycopg

        with psycopg.connect(dsn) as conn:
            n, status = pub.publish(conn, sweep_dir)
    except pub.PublishError as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    print(f"published sweep {args.sweep_id}: {n} runs, status {status}")
    return 0


def _cmd_monitor_capture(
    args: argparse.Namespace,
    now: dt.datetime | None = None,
    free_fn: monitor.FreeFn = monitor.free_bytes,
) -> int:
    directory = Path(args.captures)
    if not directory.is_dir():
        print(f"capture: directory {directory} does not exist", file=sys.stderr)
        return 3
    try:
        require = monitor.parse_kinds(args.require)
    except ValueError as e:
        print(f"error: {e}", file=sys.stderr)
        return 2
    if args.max_age_s <= 0 or args.tail_mb <= 0 or args.min_free_gb < 0:
        print("error: --max-age-s and --tail-mb must be positive", file=sys.stderr)
        return 2
    st = monitor.check_capture(
        directory,
        now or dt.datetime.now(dt.timezone.utc),
        max_age_s=args.max_age_s,
        require=require,
        min_free_gb=args.min_free_gb,
        tail_mb=args.tail_mb,
        free_fn=free_fn,
    )
    if args.json:
        print(json.dumps(st.to_json(), sort_keys=True))
    for problem in st.problems:
        print(problem, file=sys.stderr)
    return 1 if st.problems else 0


def _cmd_monitor_retain(args: argparse.Namespace, today: dt.date | None = None) -> int:
    directory = Path(args.captures)
    if not directory.is_dir():
        print(f"retain: directory {directory} does not exist", file=sys.stderr)
        return 3
    today = today or dt.datetime.now(dt.timezone.utc).date()
    try:
        doomed = monitor.plan_retention(directory, today, args.keep_days)
    except ValueError as e:
        print(f"error: {e}", file=sys.stderr)
        return 2
    rc = 0
    for p in doomed:
        if not args.apply:
            print(f"would delete {p}")
            continue
        try:
            p.unlink()
            print(f"deleted {p}")
        except OSError as e:
            print(f"retain: cannot delete {p}: {e}", file=sys.stderr)
            rc = 1
    return rc


def _cmd_crosscheck(args: argparse.Namespace, now: dt.datetime | None = None) -> int:
    products = [x.strip() for x in args.product.split(",") if x.strip()]
    bad = next((x for x in products if not crosscheck.PRODUCT_RE.match(x)), None)
    if not products or bad is not None:
        print(f"error: bad --product {bad or args.product!r}", file=sys.stderr)
        return 2
    if not 0 <= args.max_missing_fraction <= 1:
        print("error: --max-missing-fraction must be between 0 and 1", file=sys.stderr)
        return 2
    if args.volume_tol_ppm is not None and args.volume_tol_ppm < 0:
        print("error: --volume-tol-ppm must not be negative", file=sys.stderr)
        return 2
    if args.day:
        try:
            day = dt.date.fromisoformat(args.day)
        except ValueError:
            print(f"error: --day {args.day!r} is not YYYY-MM-DD", file=sys.stderr)
            return 2
    else:
        today = (now or dt.datetime.now(dt.timezone.utc)).astimezone(dt.timezone.utc).date()
        day = today - dt.timedelta(days=1)
    captures = Path(args.captures)
    bin_dir = Path(args.bin_dir) if args.bin_dir else None
    missing_files = [p for p in crosscheck.required_files(captures, day) if not p.is_file()]
    if missing_files:
        names = ", ".join(str(p) for p in missing_files)
        print(
            f"crosscheck {day}: capture file missing: {names} "
            "(not yet ready, or the capture is incomplete)",
            file=sys.stderr,
        )
        return 3
    if (tool := crosscheck.find_missing_tool(bin_dir)) is not None:
        print(f"crosscheck {day}: cannot find {tool}", file=sys.stderr)
        return 3

    def log(msg: str) -> None:
        if args.verbose:
            print(f"crosscheck {day}: {msg}")

    day_dir = Path(args.reports) / day.isoformat()
    try:
        day_dir.mkdir(parents=True, exist_ok=True)
        results = []
        for product in products:
            res = crosscheck.check_product(
                product,
                day,
                captures=captures,
                bars_capture=Path(args.bars_capture),
                bars_rest=Path(args.bars_rest),
                day_dir=day_dir,
                bin_dir=bin_dir,
                max_missing_fraction=args.max_missing_fraction,
                volume_tol_ppm=args.volume_tol_ppm,
                log=log,
            )
            crosscheck.write_report(day_dir, res)
            results.append(res)
        crosscheck.update_history(Path(args.reports) / "history.jsonl", results)
    except OSError as e:
        print(f"crosscheck {day}: cannot write reports: {e}", file=sys.stderr)
        return 3
    for res in results:
        log(f"{res.product}: {res.status}")
        if res.problem:
            print(res.problem, file=sys.stderr)
    if any(r.status == "unchecked" for r in results):
        return 3
    return 1 if any(r.status == "mismatch" for r in results) else 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="dantes")
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("sweep", help="expand a sweep.yaml and submit it to Slurm")
    p.add_argument("file")
    p.add_argument("--dry-run", action="store_true", help="expand only; write and submit nothing")
    p.set_defaults(func=_cmd_sweep)
    p = sub.add_parser("status", help="show Slurm task states for a sweep")
    p.add_argument("sweep_id")
    p.set_defaults(func=_cmd_status)
    p = sub.add_parser("results", help="print the top runs of a finished sweep")
    p.add_argument("sweep_id")
    p.add_argument("--top", type=int, default=10)
    p.add_argument("--by", default="sharpe", help="summary.csv column to rank by")
    p.add_argument("--asc", action="store_true", help="smallest first (e.g. --by max_drawdown)")
    p.set_defaults(func=_cmd_results)
    p = sub.add_parser("publish", help="load a finished sweep into Postgres")
    p.add_argument("sweep_id")
    p.add_argument("--dsn", help="Postgres DSN (default: $DANTES_PG_DSN)")
    p.add_argument(
        "--results-root",
        default=_results_root(),
        help="directory holding sweep directories (default: $DANTES_RESULTS_ROOT or /results)",
    )
    p.set_defaults(func=_cmd_publish)
    p = sub.add_parser("monitor", help="capture liveness checks and retention (for cron)")
    msub = p.add_subparsers(dest="monitor_command", required=True)
    q = msub.add_parser("capture", help="silent when healthy; one line per problem on stderr")
    q.add_argument("--captures", required=True, metavar="DIR")
    q.add_argument("--max-age-s", type=float, default=300)
    q.add_argument("--require", default=",".join(monitor.KINDS), help="match,ticker,l2,heartbeat")
    q.add_argument("--min-free-gb", type=float, default=50)
    q.add_argument("--tail-mb", type=float, default=4)
    q.add_argument("--json", action="store_true", help="print the status object")
    q.set_defaults(func=_cmd_monitor_capture)
    q = msub.add_parser("retain", help="delete capture files older than --keep-days")
    q.add_argument("--captures", required=True, metavar="DIR")
    q.add_argument("--keep-days", type=int, required=True)
    q.add_argument("--apply", action="store_true", help="delete (default is a dry run)")
    q.set_defaults(func=_cmd_monitor_retain)
    p = sub.add_parser("crosscheck", help="compare a day's capture with REST candles (for cron)")
    p.add_argument("--captures", required=True, metavar="DIR")
    p.add_argument("--bars-capture", required=True, metavar="ROOT")
    p.add_argument("--bars-rest", required=True, metavar="ROOT")
    p.add_argument("--reports", required=True, metavar="DIR")
    p.add_argument("--product", required=True, help="P or P1,P2")
    p.add_argument("--day", metavar="YYYY-MM-DD", help="default: yesterday (UTC)")
    p.add_argument("--bin-dir", metavar="DIR", help="where dantes-bars and dantes-backfill live")
    p.add_argument("--max-missing-fraction", type=float, default=0.001)
    p.add_argument("--volume-tol-ppm", type=int, default=None)
    p.add_argument("--verbose", action="store_true")
    p.set_defaults(func=_cmd_crosscheck)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
