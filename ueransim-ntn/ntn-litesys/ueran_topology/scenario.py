"""Scenario loading for explicit cell/UE topologies."""

from __future__ import annotations

import copy
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import yaml

from ueran_cli.config import AMF_IP, IMAGE, MCC, MNC, NETWORK, TAC

from .model import Topology, TopologyError, build_topology


def _deep_merge(base: dict[str, Any], override: dict[str, Any]) -> dict[str, Any]:
    result = copy.deepcopy(base)
    for key, value in override.items():
        if isinstance(value, dict) and isinstance(result.get(key), dict):
            result[key] = _deep_merge(result[key], value)
        else:
            result[key] = copy.deepcopy(value)
    return result


@dataclass(frozen=True)
class Scenario:
    path: Path
    topology: Topology
    trace_host_path: Path
    ntn: dict[str, Any]
    image: str = IMAGE
    network: str = NETWORK
    amf_ip: str = AMF_IP
    mcc: str = MCC
    mnc: str = MNC
    tac: int = int(TAC)
    cee_lite: bool = False

    def start_unix_ms(self, lead_seconds: float = 30.0) -> int:
        raw = self.ntn["trace"].get("startUnixMs", "auto")
        if raw in (None, "auto"):
            return int((time.time() + lead_seconds) * 1000)
        return int(raw)

    def ntn_config(
        self,
        start_unix_ms: int,
        ue_position: tuple[float, float, float] | None = None,
        overrides: dict[str, Any] | None = None,
    ) -> dict[str, Any]:
        result = copy.deepcopy(self.ntn)
        if overrides:
            result = _deep_merge(result, overrides)
        result["trace"] = {
            "file": "/opt/ntn/trace.csv",
            "startUnixMs": int(start_unix_ms),
        }
        access = result.get("access")
        if isinstance(access, dict) and access.get("activation_unix_ms") in (None, "auto"):
            access["activation_unix_ms"] = int(start_unix_ms)
        if ue_position is not None:
            result["uePosition"] = {
                "x": ue_position[0],
                "y": ue_position[1],
                "z": ue_position[2],
            }
        return result


def load_scenario(path: Path) -> Scenario:
    path = path.resolve()
    if not path.is_file():
        raise TopologyError(f"scenario not found: {path}")
    with path.open() as stream:
        raw = yaml.safe_load(stream) or {}
    topology = build_topology(raw)

    ntn = raw.get("ntn")
    if not isinstance(ntn, dict):
        raise TopologyError("scenario requires an ntn mapping")
    mode = ntn.get("mode")
    if mode not in ("regenerative", "transparent"):
        raise TopologyError("ntn.mode must be regenerative or transparent")
    trace = ntn.get("trace")
    if not isinstance(trace, dict) or not trace.get("file"):
        raise TopologyError("ntn.trace.file is required")
    trace_path = (path.parent / str(trace["file"])).resolve()
    if not trace_path.is_file():
        raise TopologyError(f"trace not found: {trace_path}")
    ue_position = ntn.get("uePosition")
    if not isinstance(ue_position, dict) or not all(key in ue_position for key in ("x", "y", "z")):
        raise TopologyError("ntn.uePosition requires x, y and z")
    if mode == "transparent":
        gnb_position = ntn.get("gnbPosition")
        if not isinstance(gnb_position, dict) or not all(key in gnb_position for key in ("x", "y", "z")):
            raise TopologyError("transparent mode requires ntn.gnbPosition")
    elif "gnbPosition" in ntn:
        raise TopologyError("regenerative mode must not set ntn.gnbPosition")

    return Scenario(
        path=path,
        topology=topology,
        trace_host_path=trace_path,
        ntn=copy.deepcopy(ntn),
        image=str(raw.get("image", IMAGE)),
        network=str(raw.get("network", NETWORK)),
        amf_ip=str(raw.get("amf_ip", AMF_IP)),
        mcc=str(raw.get("mcc", MCC)),
        mnc=str(raw.get("mnc", MNC)),
        tac=int(raw.get("tac", TAC)),
        cee_lite=bool(raw.get("cee_lite", False)),
    )
