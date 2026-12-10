#!/usr/bin/env python3
"""Multi-pair UERANSIM launcher for Open5GS 5GC.

Spawns N independent UE-gNB pairs as Docker containers on the existing
`docker_open5gs_default` network, registers each UE in Open5GS MongoDB,
and waits for PDU session establishment.

Typical usage:
    python ueran.py up -n 10
    python ueran.py status
    python ueran.py ping 5
    python ueran.py down
"""
from __future__ import annotations

import argparse

from ueran_cli.cmd import down, logs, ping, status, up


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="cmd", required=True)

    up.register(sub)
    down.register(sub)
    status.register(sub)
    logs.register(sub)
    ping.register(sub)

    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
