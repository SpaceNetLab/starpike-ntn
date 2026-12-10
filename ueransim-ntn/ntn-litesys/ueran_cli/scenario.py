"""NTN scenario YAML loading."""

from __future__ import annotations

import sys
import time
from pathlib import Path

try:
    import yaml  # type: ignore
except ImportError:
    yaml = None


def load_scenario(path: Path) -> dict:
    """Parse a scenario YAML and resolve paths/startUnixMs."""
    if yaml is None:
        sys.exit("error: PyYAML required for --scenario. Install: pip install pyyaml")
    if not path.exists():
        sys.exit(f"error: scenario file not found: {path}")

    with path.open() as f:
        raw = yaml.safe_load(f) or {}

    ntn_raw = raw.get("ntn")
    if not isinstance(ntn_raw, dict):
        sys.exit(f"error: scenario {path} missing required 'ntn:' block")

    mode = ntn_raw.get("mode")
    if mode not in ("transparent", "regenerative"):
        sys.exit(f"error: ntn.mode must be 'transparent' or 'regenerative', got {mode!r}")

    trace = ntn_raw.get("trace") or {}
    trace_file = trace.get("file")
    if not trace_file:
        sys.exit("error: ntn.trace.file required")
    trace_host = (path.parent / trace_file).resolve()
    if not trace_host.exists():
        sys.exit(f"error: trace file not found: {trace_host}")

    start_raw = trace.get("startUnixMs")
    if start_raw == "auto" or start_raw is None:
        start_unix_ms = int(time.time() * 1000) + 5000
        print(f"[scenario] startUnixMs=auto → {start_unix_ms}", file=sys.stderr)
    else:
        start_unix_ms = int(start_raw)

    ue_pos = ntn_raw.get("uePosition")
    if not isinstance(ue_pos, dict) or not all(k in ue_pos for k in "xyz"):
        sys.exit("error: ntn.uePosition {x,y,z} required")

    gnb_pos = ntn_raw.get("gnbPosition")
    if mode == "transparent":
        if not isinstance(gnb_pos, dict) or not all(k in gnb_pos for k in "xyz"):
            sys.exit("error: ntn.gnbPosition {x,y,z} required in transparent mode")
    elif gnb_pos is not None:
        sys.exit("error: ntn.gnbPosition must NOT be set in regenerative mode")

    ta = ntn_raw.get("ta") or {}
    ntn = {
        "mode": mode,
        "startUnixMs": start_unix_ms,
        "uePosition": {k: float(ue_pos[k]) for k in "xyz"},
        "carrierHz": ntn_raw.get("carrierHz", 2.0e9),
        "taMode": ta.get("mode", "precompensate"),
        "taRefreshMs": int(ta.get("refreshIntervalMs", 1000)),
    }
    if mode == "transparent":
        ntn["gnbPosition"] = {k: float(gnb_pos[k]) for k in "xyz"}

    sig_raw = ntn_raw.get("signaling") or {}
    if sig_raw:
        ntn["signaling"] = dict(sig_raw)

    return {
        "ntn": ntn,
        "trace_host_path": str(trace_host),
        "pairs": raw.get("pairs"),
    }

