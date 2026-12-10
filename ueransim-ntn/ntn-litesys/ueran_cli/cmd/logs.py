"""Implementation of `ueran.py logs`."""

from __future__ import annotations

import json
import sys

from ..config import PAIRS_FILE
from ..shell import run


def cmd_logs(args):
    if not PAIRS_FILE.exists():
        sys.exit("no pairs.json — nothing started")
    pairs = {p["id"]: p for p in json.loads(PAIRS_FILE.read_text())}
    if args.id not in pairs:
        sys.exit(f"pair {args.id} not found (known: {sorted(pairs)})")
    p = pairs[args.id]
    print(f"===== {p['gnb_name']} =====")
    run(["docker", "logs", "--tail", "50", p["gnb_name"]], check=False)
    print(f"\n===== {p['ue_name']} =====")
    run(["docker", "logs", "--tail", "50", p["ue_name"]], check=False)


def register(sub):
    p_logs = sub.add_parser("logs", help="show last 50 log lines for a pair")
    p_logs.add_argument("id", type=int)
    p_logs.set_defaults(func=cmd_logs)

