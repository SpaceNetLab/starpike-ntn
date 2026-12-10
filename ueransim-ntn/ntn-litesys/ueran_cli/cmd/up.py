"""Implementation of `ueran.py up`."""

from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path

from ..compose import render_compose
from ..config import COMPOSE_FILE, GEN_DIR, MAX_PAIRS, PAIRS_FILE
from ..iperf import IPERF_LOG_DIR, launch_clients, start_iperf_server
from ..mongo import mongo_upsert_many
from ..pairs import pair
from ..preflight import preflight
from ..scenario import load_scenario
from ..shell import run


def cmd_up(args):
    n = args.n
    scenario = None
    if args.scenario:
        scenario = load_scenario(Path(args.scenario).resolve())
        if n is None and scenario.get("pairs"):
            n = int(scenario["pairs"])
    if n is None:
        sys.exit("error: -n required (or set 'pairs:' in --scenario)")
    if not (1 <= n <= MAX_PAIRS):
        sys.exit(f"error: n must be in [1, {MAX_PAIRS}], got {n}")

    batch_size = args.batch_size
    batch_delay = args.batch_delay
    if batch_size < 1:
        sys.exit(f"error: --batch-size must be >= 1, got {batch_size}")
    if batch_delay < 0:
        sys.exit(f"error: --batch-delay must be >= 0, got {batch_delay}")

    preflight(n)

    pairs = [pair(i) for i in range(1, n + 1)]
    GEN_DIR.mkdir(parents=True, exist_ok=True)
    IPERF_LOG_DIR.mkdir(parents=True, exist_ok=True)

    ntn = scenario["ntn"] if scenario else None
    trace_host = scenario["trace_host_path"] if scenario else None
    if scenario:
        print(f"[scenario] mode={ntn['mode']} trace={trace_host} " f"startUnixMs={ntn['startUnixMs']}")
    if args.shared_ephemeris and not (ntn and trace_host):
        sys.exit("error: --shared-ephemeris requires --scenario with an NTN trace block")
    COMPOSE_FILE.write_text(
        render_compose(pairs, ntn, trace_host, cee_lite=args.shared_ephemeris)
    )
    suffix = " (shared ephemeris enabled)" if args.shared_ephemeris else ""
    print(f"wrote {COMPOSE_FILE}{suffix}")

    PAIRS_FILE.write_text(json.dumps(pairs, indent=2) + "\n")
    print(f"wrote {PAIRS_FILE}")

    print(f"\nRegistering {n} subscribers in Open5GS MongoDB (batched)...")
    mongo_upsert_many([p["imsi"] for p in pairs])

    if args.shared_ephemeris:
        print("\nStarting shared ephemeris service...")
        run(["docker", "compose", "-f", str(COMPOSE_FILE), "up", "-d", "ntn_cee_lite"])

    num_batches = (n + batch_size - 1) // batch_size
    print(f"\nStarting {n} pair(s) in {num_batches} batch(es) of up to " f"{batch_size} (delay {batch_delay}s between batches)...")
    for bi in range(num_batches):
        batch_pairs = pairs[bi * batch_size : (bi + 1) * batch_size]
        svcs = []
        for p in batch_pairs:
            svcs += [p["gnb_name"], p["ue_name"]]
        first_id = batch_pairs[0]["id"]
        last_id = batch_pairs[-1]["id"]
        print(f"\n[batch {bi + 1}/{num_batches}] pairs {first_id}..{last_id} " f"({len(batch_pairs)} pair(s))")
        run(["docker", "compose", "-f", str(COMPOSE_FILE), "up", "-d", *svcs])
        if bi < num_batches - 1 and batch_delay > 0:
            print(f"  sleeping {batch_delay}s before next batch...")
            time.sleep(batch_delay)

    print(f"\n{n} pair(s) launched. First/last few:")
    print(f"{'id':>4} {'IMSI':<16} {'gNB IP':<15} {'UE IP':<15} {'NCI':<14}")
    for p in pairs[:3] + (pairs[-3:] if n > 6 else []):
        print(f"{p['id']:>4} {p['imsi']:<16} {p['gnb_ip']:<15} " f"{p['ue_ip']:<15} {p['nci']:<14}")
    print("\nWatch a pair:   docker logs -f ntn_ue_1")
    print("Status:         python ueran.py status")
    print("Ping from UE:   python ueran.py ping <id>")

    if args.iperf:
        print(f"\n[iperf] starting server + {n} client(s) (duration={args.iperf_duration}s)")
        start_iperf_server(pairs)
        launch_clients(pairs, args.iperf_duration)


def register(sub):
    p_up = sub.add_parser("up", help="spawn N pairs + register subscribers")
    p_up.add_argument(
        "-n",
        type=int,
        default=None,
        help=f"number of pairs (1..{MAX_PAIRS}); optional if " "--scenario provides 'pairs:'",
    )
    p_up.add_argument("--scenario", type=str, default=None, help="NTN scenario YAML with ntn: block + optional 'pairs:'")
    p_up.add_argument("--batch-size", type=int, default=30, help="pairs per startup batch (default: 30)")
    p_up.add_argument("--batch-delay", type=int, default=15, help="seconds between batches (default: 15)")
    p_up.add_argument("-i", "--iperf", action="store_true", help="run iperf3 DL on every pair after attach")
    p_up.add_argument(
        "--shared-ephemeris",
        dest="shared_ephemeris",
        action="store_true",
        help="share one trace parser across all pairs through the ephemeris service",
    )
    p_up.add_argument(
        "--cee-lite",
        dest="shared_ephemeris",
        action="store_true",
        help=argparse.SUPPRESS,
    )
    p_up.add_argument(
        "--iperf-duration",
        type=int,
        default=3600,
        help="iperf3 client duration in seconds (default 3600; `down` terminates early)",
    )
    p_up.set_defaults(func=cmd_up)
