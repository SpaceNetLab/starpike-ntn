"""Preflight checks for Docker/Open5GS prerequisites."""

from __future__ import annotations

import subprocess
import sys

from .config import IMAGE, MONGO_CONTAINER, NETWORK
from .shell import docker_inspect


def _subnet_prefix() -> int | None:
    """Return the /N prefix length of docker_open5gs_default, or None."""
    r = subprocess.run(
        [
            "docker",
            "network",
            "inspect",
            NETWORK,
            "--format",
            "{{range .IPAM.Config}}{{.Subnet}}{{end}}",
        ],
        capture_output=True,
        text=True,
    )
    if r.returncode != 0 or "/" not in r.stdout:
        return None
    try:
        return int(r.stdout.strip().split("/", 1)[1])
    except ValueError:
        return None


def preflight(n: int):
    """Fail fast if 5GC prerequisites are missing or subnet is too narrow."""
    net = docker_inspect(NETWORK, "{{.Name}}")
    if not net:
        sys.exit(
            f"error: docker network '{NETWORK}' not found. "
            "Start Open5GS first:\n"
            "  cd ../../starpike/open5gs-docker && docker compose -f sa-deploy.yaml up -d"
        )
    prefix = _subnet_prefix()
    max_octet2 = 10 + (n - 1) // 254
    allowed_max_octet2 = (1 << (32 - (prefix or 24))) // 256 - 1
    if prefix is None or max_octet2 > allowed_max_octet2:
        sys.exit(
            f"error: {NETWORK} is /{prefix} (covers 172.22.0..{allowed_max_octet2}.x), "
            f"but n={n} needs up to 172.22.{max_octet2}.x.\n"
            "Expand the subnet to /16:\n"
            "  1. Stop all containers on the network:\n"
            "       cd ../../starpike/open5gs-docker && docker compose -f sa-deploy.yaml down\n"
            f"  2. Edit ../../starpike/open5gs-docker/.env: TEST_NETWORK=172.22.0.0/16\n"
            "  3. Remove and recreate the network:\n"
            f"       docker network rm {NETWORK}\n"
            "       docker compose -f sa-deploy.yaml up -d"
        )
    mongo = docker_inspect(MONGO_CONTAINER, "{{.State.Status}}")
    if mongo != "running":
        sys.exit(
            f"error: container '{MONGO_CONTAINER}' is not running (state={mongo}). "
            "Start Open5GS first."
        )
    img = subprocess.run(
        ["docker", "image", "inspect", IMAGE],
        capture_output=True,
        text=True,
    )
    if img.returncode != 0:
        sys.exit(
            f"error: image '{IMAGE}' not found. Build it first:\n"
            "  cd docker && docker compose build"
        )

