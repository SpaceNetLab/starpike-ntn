"""Implementation of `ueran.py ping`."""

from __future__ import annotations

import json
import sys

from ..config import PAIRS_FILE
from ..shell import run


def cmd_ping(args):
    if not PAIRS_FILE.exists():
        sys.exit("no pairs.json — nothing started")
    pairs = {p["id"]: p for p in json.loads(PAIRS_FILE.read_text())}
    if args.id not in pairs:
        sys.exit(f"pair {args.id} not found (known: {sorted(pairs)})")
    p = pairs[args.id]
    run(
        ["docker", "exec", p["ue_name"], "ping", "-I", "uesimtun0", "-c", str(args.count), args.target],
        check=False,
    )


def register(sub):
    p_ping = sub.add_parser("ping", help="ping from a UE via its PDU session")
    p_ping.add_argument("id", type=int)
    p_ping.add_argument("--target", default="8.8.8.8")
    p_ping.add_argument("-c", "--count", type=int, default=4)
    p_ping.set_defaults(func=cmd_ping)

