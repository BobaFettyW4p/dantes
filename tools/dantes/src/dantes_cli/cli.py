"""The ``dantes`` command line."""

from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

from . import publish as pub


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


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="dantes")
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("publish", help="load a finished sweep into Postgres")
    p.add_argument("sweep_id")
    p.add_argument("--dsn", help="Postgres DSN (default: $DANTES_PG_DSN)")
    p.add_argument(
        "--results-root",
        default=os.environ.get("DANTES_RESULTS_ROOT", "/results"),
        help="directory holding sweep directories (default: $DANTES_RESULTS_ROOT or /results)",
    )
    p.set_defaults(func=_cmd_publish)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
