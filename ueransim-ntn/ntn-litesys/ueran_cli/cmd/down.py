"""Implementation of `ueran.py down`."""

from __future__ import annotations

import json

from ..config import COMPOSE_FILE, PAIRS_FILE
from ..iperf import kill_clients, stop_iperf_server
from ..mongo import mongo_delete_many
from ..shell import run


def cmd_down(args):
    if not COMPOSE_FILE.exists() and not PAIRS_FILE.exists():
        print("nothing to tear down")
        return

    pairs = json.loads(PAIRS_FILE.read_text()) if PAIRS_FILE.exists() else []

    # Stop iperf clients/server first so logs flush before containers vanish.
    kill_clients(pairs)
    stop_iperf_server()

    if COMPOSE_FILE.exists():
        run(["docker", "compose", "-f", str(COMPOSE_FILE), "down"], check=False)

    if pairs:
        print(f"\nRemoving {len(pairs)} subscriber(s) from MongoDB (batched)...")
        mongo_delete_many([p["imsi"] for p in pairs])

    for f in (COMPOSE_FILE, PAIRS_FILE):
        if f.exists():
            f.unlink()
            print(f"removed {f}")


def register(sub):
    p_down = sub.add_parser("down", help="tear down + deregister")
    p_down.set_defaults(func=cmd_down)

