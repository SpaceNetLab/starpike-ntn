"""Shell and Docker helper functions."""

from __future__ import annotations

import subprocess
import sys


def run(cmd, check=True, capture=False, stdin=None):
    """Run a subprocess command, return CompletedProcess."""
    if isinstance(cmd, str):
        cmd_pretty = cmd
        shell = True
    else:
        cmd_pretty = " ".join(cmd)
        shell = False
    print(f"$ {cmd_pretty}", file=sys.stderr)
    return subprocess.run(
        cmd,
        check=check,
        shell=shell,
        input=stdin,
        text=True,
        capture_output=capture,
    )


def docker_inspect(container: str, fmt: str) -> str | None:
    r = subprocess.run(
        ["docker", "inspect", "-f", fmt, container],
        capture_output=True,
        text=True,
    )
    if r.returncode != 0:
        return None
    return r.stdout.strip()

