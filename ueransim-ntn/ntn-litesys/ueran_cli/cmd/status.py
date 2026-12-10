"""Implementation of `ueran.py status`."""

from __future__ import annotations

import json
import subprocess
import sys

from ..config import PAIRS_FILE
from ..shell import docker_inspect


def cmd_status(args):
    if not PAIRS_FILE.exists():
        sys.exit("no pairs.json — nothing started")
    pairs = json.loads(PAIRS_FILE.read_text())
    print(f"{'id':>3} {'gNB state':<12} {'UE state':<12} {'UE TUN IP':<20} " f"{'IMSI':<16}")
    for p in pairs:
        gnb_state = docker_inspect(p["gnb_name"], "{{.State.Status}}") or "-"
        ue_state = docker_inspect(p["ue_name"], "{{.State.Status}}") or "-"
        tun_ip = "-"
        if ue_state == "running":
            r = subprocess.run(
                ["docker", "exec", p["ue_name"], "ip", "-4", "-o", "addr", "show", "uesimtun0"],
                capture_output=True,
                text=True,
            )
            if r.returncode == 0 and r.stdout:
                parts = r.stdout.split()
                if len(parts) >= 4:
                    tun_ip = parts[3]
        print(f"{p['id']:>3} {gnb_state:<12} {ue_state:<12} " f"{tun_ip:<20} {p['imsi']:<16}")


def register(sub):
    p_status = sub.add_parser("status", help="list pairs and TUN IPs")
    p_status.set_defaults(func=cmd_status)

