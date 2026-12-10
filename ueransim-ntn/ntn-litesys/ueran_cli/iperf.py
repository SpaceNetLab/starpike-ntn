"""iperf3 DL throughput measurement for ntn-litesys pairs.

Layout (mirrors docker/net_measure.sh's methodology so logs are directly
comparable, but reimplemented standalone):
- one server container `ntn_iperf_server` at 172.22.0.40 on the 5GC data network,
  running `iperf3 -s -p $((5200+pid)) -D` for every active pid
- one client per UE, run in the UE container and writing directly to the
  mounted `/iperflogs/ue-<id>-iperf.log`; PIDs tracked in `iperflogs/measure.pids`
- traffic forced through `uesimtun0` by binding the client to the UE PDU IP
"""

from __future__ import annotations

import subprocess
import time
import os
from concurrent.futures import ThreadPoolExecutor, as_completed

from .config import GEN_DIR, IMAGE, NETWORK
from .shell import run

IPERF_SERVER_NAME = "ntn_iperf_server"
IPERF_SERVER_IP = "172.22.0.40"
IPERF_PORT_BASE = 5200
IPERF_LOG_DIR = GEN_DIR / "iperflogs"
IPERF_PIDS_FILE = IPERF_LOG_DIR / "measure.pids"
IPERF_PROTOCOL = os.environ.get("IPERF_PROTOCOL", "tcp")
IPERF_BITRATE = os.environ.get("IPERF_BITRATE", "50M")
IPERF_WINDOW = os.environ.get("IPERF_WINDOW", "4M")
IPERF_MSS = os.environ.get("IPERF_MSS", "1200")

ATTACH_TIMEOUT_S = 180
ATTACH_POLL_S = 2
PING_RETRIES = 15

CONCURRENCY = 64


def port_for(pair_id: int) -> int:
    return IPERF_PORT_BASE + pair_id


def start_iperf_server(pairs: list[dict]) -> None:
    """Launch the single iperf3 server container with one daemon per pair."""
    run(["docker", "rm", "-f", IPERF_SERVER_NAME], check=False, capture=True)

    daemons = "\n".join(f"iperf3 -s -p {port_for(p['id'])} -D" for p in pairs)
    script = f"#!/bin/bash\nset -e\n{daemons}\nsleep infinity\n"

    run(
        [
            "docker", "run", "-d",
            "--name", IPERF_SERVER_NAME,
            "--network", NETWORK,
            "--ip", IPERF_SERVER_IP,
            "--entrypoint", "bash",
            IMAGE,
            "-c", script,
        ]
    )
    print(f"[iperf] server up at {IPERF_SERVER_IP} ({len(pairs)} ports {port_for(pairs[0]['id'])}..{port_for(pairs[-1]['id'])})")


def stop_iperf_server() -> None:
    run(["docker", "rm", "-f", IPERF_SERVER_NAME], check=False, capture=True)


def _exec_quiet(container: str, *cmd: str) -> int:
    return subprocess.run(
        ["docker", "exec", container, *cmd],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    ).returncode


def _wait_for_uesimtun(pair: dict) -> str | None:
    """Poll until uesimtun0 exists; return its IPv4 address, or None to skip this UE."""
    ue = pair["ue_name"]
    waited = 0
    while _exec_quiet(ue, "ip", "link", "show", "uesimtun0") != 0:
        if waited >= ATTACH_TIMEOUT_S:
            return None  # uesimtun0 never came up — UE didn't attach, skip silently
        subprocess.run(["sleep", str(ATTACH_POLL_S)])
        waited += ATTACH_POLL_S

    r = subprocess.run(
        ["docker", "exec", ue, "sh", "-c",
         "ip -4 -o addr show uesimtun0 | awk '{print $4}' | cut -d/ -f1"],
        capture_output=True, text=True,
    )
    pdu_ip = r.stdout.strip()
    if not pdu_ip:
        return None

    for _ in range(PING_RETRIES):
        if _exec_quiet(ue, "ping", "-c", "1", "-W", "3", "-I", "uesimtun0", IPERF_SERVER_IP) == 0:
            return pdu_ip
        subprocess.run(["sleep", "2"])
    return None


def _start_client(pair: dict, duration: int, pdu_ip: str) -> str | None:
    """Start an in-container iperf3 client writing through the /iperflogs mount.

    Uses `-B <pdu_ip>` (universal) instead of `--bind-dev uesimtun0` (iperf3 3.16+).
    With docker's default rp_filter=1, source IP from PDU segment forces packets out
    via uesimtun0 — eth0 path is dropped on reverse-path check.

    Returns a token of the form "<container>:<pid>" for cleanup, or None if
    the client could not be started.
    """
    container = pair["ue_name"]
    log_path = f"/iperflogs/ue-{pair['id']}-iperf.log"
    port = port_for(pair["id"])
    if IPERF_PROTOCOL == "udp":
        client_args = (
            f"-u -R -t {duration} -i 1 --forceflush "
            f"-b {IPERF_BITRATE} -l {os.environ.get('IPERF_LEN', '1200')} "
            f"-w {IPERF_WINDOW} -B {pdu_ip}"
        )
    else:
        client_args = (
            f"-R -t {duration} -i 1 --forceflush "
            f"-b {IPERF_BITRATE} -w {IPERF_WINDOW} -M {IPERF_MSS} -B {pdu_ip}"
        )
    inner = (
        "set -eu; "
        f"rm -f {log_path}; "
        f"(iperf3 -c {IPERF_SERVER_IP} -p {port} "
        f"{client_args} > {log_path} 2>&1) & "
        "pid=$!; echo $pid"
    )
    proc = subprocess.run(
        ["docker", "exec", container, "sh", "-lc", inner],
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0:
        host_log = IPERF_LOG_DIR / f"ue-{pair['id']}-iperf.log"
        host_log.write_text(proc.stdout + proc.stderr)
        return None

    host_log = IPERF_LOG_DIR / f"ue-{pair['id']}-iperf.log"
    pid = proc.stdout.strip().splitlines()[-1] if proc.stdout.strip() else ""
    if not pid.isdigit():
        host_log.write_text(
            "failed to parse in-container iperf3 pid from docker exec output\n"
            f"stdout:\n{proc.stdout}\n"
            f"stderr:\n{proc.stderr}\n"
        )
        return None

    # Catch immediate failures while preserving the iperf3 error in the mounted log.
    time.sleep(1)
    if _exec_quiet(container, "kill", "-0", pid) != 0:
        if not host_log.exists() or host_log.stat().st_size == 0:
            host_log.write_text("iperf3 client exited immediately after start\n")
        return None

    return f"{container}:{pid}"


def launch_clients(pairs: list[dict], duration: int) -> None:
    """Wait for each UE to attach and spawn its client. Records PIDs to measure.pids."""
    IPERF_LOG_DIR.mkdir(parents=True, exist_ok=True)
    IPERF_PIDS_FILE.write_text("")

    total = len(pairs)
    started = 0
    skipped = 0
    with ThreadPoolExecutor(max_workers=CONCURRENCY) as ex:
        futs = {ex.submit(_run_one, p, duration): p for p in pairs}
        for fut in as_completed(futs):
            pid = fut.result()
            if pid is None:
                skipped += 1
            else:
                started += 1

    print(f"[iperf] clients started: {started}/{total}, skipped: {skipped} (logs: {IPERF_LOG_DIR}/)")
    print(f"[iperf] duration={duration}s — `python ueran.py down` will terminate early")
    print(f"[iperf] success: {started}/{total}")


def _run_one(pair: dict, duration: int) -> str | None:
    pdu_ip = _wait_for_uesimtun(pair)
    if pdu_ip is None:
        return None
    pid = _start_client(pair, duration, pdu_ip)
    if pid is not None:
        with IPERF_PIDS_FILE.open("a") as f:
            f.write(f"{pid}\n")
    return pid


def _pkill_in(container: str) -> None:
    subprocess.run(
        ["docker", "exec", container, "pkill", "-9", "-f", "iperf3"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        timeout=5,
    )


def kill_clients(pairs: list[dict]) -> None:
    """Kill host-side `docker exec` processes and any leftover in-container iperf3 (parallel)."""
    if IPERF_PIDS_FILE.exists():
        pids = [line.strip() for line in IPERF_PIDS_FILE.read_text().splitlines() if line.strip()]
        if pids:
            host_pids = [pid for pid in pids if ":" not in pid]
            if host_pids:
                subprocess.run(["kill", "-9", *host_pids], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for token in (pid for pid in pids if ":" in pid):
                container, in_pid = token.split(":", 1)
                subprocess.run(
                    ["docker", "exec", container, "kill", "-9", in_pid],
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                )
        try:
            IPERF_PIDS_FILE.unlink()
        except FileNotFoundError:
            pass

    if not pairs:
        return
    print(f"[iperf] killing in-container iperf3 across {len(pairs)} UE(s)...")
    with ThreadPoolExecutor(max_workers=CONCURRENCY) as ex:
        futs = [ex.submit(_pkill_in, p["ue_name"]) for p in pairs]
        for fut in as_completed(futs):
            try:
                fut.result()
            except Exception:
                pass
