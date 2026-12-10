"""Render immutable configs, Compose topology and provenance manifests."""

from __future__ import annotations

import copy
import hashlib
import json
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

import yaml

from ueran_cli.config import UE_AMF, UE_IMEI, UE_IMEISV, UE_KI, UE_OP

from .model import Cell, TopologyError, Ue
from .scenario import Scenario


NTN_ROOT = Path(__file__).resolve().parents[1]
DOCKER_ROOT = NTN_ROOT / "docker"
TOPOLOGY_ROOT = DOCKER_ROOT / "topology"
TRACE_MOUNT = "/opt/ntn/trace.csv"
CONFIG_MOUNT = "/topology/config.yaml"
SCRIPTS_MOUNT = "/topology/scripts"


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


@dataclass(frozen=True)
class RenderedBundle:
    root: Path
    compose_file: Path
    manifest_file: Path
    topology_file: Path
    project_name: str
    services: tuple[str, ...]
    gnb_services: tuple[str, ...]
    ue_services: tuple[str, ...]
    imsis: tuple[str, ...]


def _load_base(name: str) -> dict[str, Any]:
    path = DOCKER_ROOT / "configs" / name
    with path.open() as stream:
        value = yaml.safe_load(stream)
    if not isinstance(value, dict):
        raise TopologyError(f"invalid base config: {path}")
    return value


def _gnb_config(scenario: Scenario, cell: Cell, start_unix_ms: int) -> dict[str, Any]:
    cfg = _load_base("gnb.yaml")
    cfg.update(
        {
            "mcc": scenario.mcc,
            "mnc": scenario.mnc,
            "nci": cell.nci,
            "tac": scenario.tac,
            "linkIp": cell.ip,
            "ngapIp": cell.ip,
            "gtpIp": cell.ip,
        }
    )
    cfg["amfConfigs"] = [{"address": scenario.amf_ip, "port": 38412}]
    cfg["ntn"] = scenario.ntn_config(start_unix_ms, overrides=cell.ntn)
    return cfg


def _ue_config(scenario: Scenario, ue: Ue, start_unix_ms: int) -> dict[str, Any]:
    cfg = _load_base("ue.yaml")
    cells = scenario.topology.cell_by_id
    cfg.update(
        {
            "supi": f"imsi-{ue.imsi}",
            "mcc": scenario.mcc,
            "mnc": scenario.mnc,
            "key": UE_KI,
            "op": UE_OP,
            "amf": UE_AMF,
            "imei": UE_IMEI,
            "imeiSv": UE_IMEISV,
            "gnbSearchList": [cells[cell_id].ip for cell_id in ue.candidate_cells],
        }
    )
    cfg["ntn"] = scenario.ntn_config(start_unix_ms, ue.position)
    if ue.mobility is not None:
        source = cells[ue.mobility.source_cell]
        target = cells[ue.mobility.target_cell]
        cfg["ntn"]["mobility"] = {
            "enabled": True,
            "trigger_unix_ms": start_unix_ms + ue.mobility.trigger_offset_ms,
            "source_gnb": source.ip,
            "target_gnb": target.ip,
        }
    return cfg


def _service_common(
    scenario: Scenario,
    container_name: str,
    config_path: Path,
    role: str,
) -> dict[str, Any]:
    service: dict[str, Any] = {
        "image": scenario.image,
        "container_name": container_name,
        "stdin_open": True,
        "tty": True,
        "environment": {
            "TOPOLOGY_CONFIG": CONFIG_MOUNT,
            "TOPOLOGY_ROLE": role,
        },
        "volumes": [
            f"{config_path}:{CONFIG_MOUNT}:ro",
            f"{TOPOLOGY_ROOT / 'scripts'}:{SCRIPTS_MOUNT}:ro",
            "/etc/timezone:/etc/timezone:ro",
            "/etc/localtime:/etc/localtime:ro",
        ],
        "entrypoint": ["/bin/bash", f"{SCRIPTS_MOUNT}/run-{role}.sh"],
        "cap_add": ["NET_ADMIN"],
        "privileged": True,
        "restart": "no",
        "logging": {"driver": "local", "options": {"max-size": "10m", "max-file": "2"}},
    }
    if scenario.cee_lite:
        service["ipc"] = "host"
        service["environment"]["NTN_CEE_LITE"] = "1"
    else:
        service["volumes"].append(f"{scenario.trace_host_path}:{TRACE_MOUNT}:ro")
    return service


def _compose(scenario: Scenario, config_files: dict[str, Path], start_unix_ms: int) -> dict[str, Any]:
    topology = scenario.topology
    services: dict[str, Any] = {}
    if scenario.cee_lite:
        daemon_name = f"{topology.name}-ephemeris"
        services[daemon_name] = {
            "image": scenario.image,
            "container_name": daemon_name,
            "ipc": "host",
            "volumes": [f"{scenario.trace_host_path}:{TRACE_MOUNT}:ro"],
            "entrypoint": ["/UERANSIM/build/cee_lite_daemon"],
            "command": [
                "--trace",
                TRACE_MOUNT,
                "--start-unix-ms",
                str(start_unix_ms),
                "--tick-ms",
                "1",
            ],
            "restart": "no",
            "logging": {"driver": "local", "options": {"max-size": "10m", "max-file": "2"}},
        }

    for cell in topology.cells:
        service = _service_common(scenario, cell.name, config_files[cell.name], "gnb")
        service["networks"] = {"default": {"ipv4_address": cell.ip}}
        if scenario.cee_lite:
            service["depends_on"] = [f"{topology.name}-ephemeris"]
        services[cell.name] = service

    for ue in topology.ues:
        service = _service_common(scenario, ue.name, config_files[ue.name], "ue")
        service["devices"] = ["/dev/net/tun:/dev/net/tun"]
        service["depends_on"] = [topology.cell_by_id[cell_id].name for cell_id in ue.candidate_cells]
        service["networks"] = {"default": {"ipv4_address": ue.ip}}
        services[ue.name] = service

    return {
        "services": services,
        "networks": {"default": {"external": True, "name": scenario.network}},
    }


def render_bundle(
    scenario: Scenario,
    output_dir: Path,
    *,
    start_unix_ms: int | None = None,
    lead_seconds: float = 30.0,
) -> RenderedBundle:
    output_dir = output_dir.resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    manifest_path = output_dir / "manifest.json"
    if manifest_path.exists():
        raise TopologyError(f"refusing to overwrite existing bundle: {output_dir}")
    config_dir = output_dir / "configs"
    config_dir.mkdir(parents=True, exist_ok=False)

    start = scenario.start_unix_ms(lead_seconds) if start_unix_ms is None else int(start_unix_ms)
    config_files: dict[str, Path] = {}
    config_hashes: dict[str, str] = {}
    for cell in scenario.topology.cells:
        path = config_dir / f"{cell.name}.yaml"
        path.write_text(yaml.safe_dump(_gnb_config(scenario, cell, start), sort_keys=False))
        config_files[cell.name] = path
        config_hashes[cell.name] = sha256_file(path)
    for ue in scenario.topology.ues:
        path = config_dir / f"{ue.name}.yaml"
        path.write_text(yaml.safe_dump(_ue_config(scenario, ue, start), sort_keys=False))
        config_files[ue.name] = path
        config_hashes[ue.name] = sha256_file(path)

    compose_path = output_dir / "compose.yaml"
    compose_path.write_text(yaml.safe_dump(_compose(scenario, config_files, start), sort_keys=False))
    topology_path = output_dir / "topology.json"
    topology_path.write_text(json.dumps(scenario.topology.as_dict(), indent=2, sort_keys=True) + "\n")
    effective_path = output_dir / "effective-scenario.yaml"
    effective_path.write_text(
        yaml.safe_dump(
            {
                **scenario.topology.as_dict(),
                "image": scenario.image,
                "network": scenario.network,
                "amf_ip": scenario.amf_ip,
                "mcc": scenario.mcc,
                "mnc": scenario.mnc,
                "tac": scenario.tac,
                "cee_lite": scenario.cee_lite,
                "ntn": scenario.ntn_config(start),
                "trace_host_path": str(scenario.trace_host_path),
            },
            sort_keys=False,
        )
    )

    gnb_services = tuple(cell.name for cell in scenario.topology.cells)
    ue_services = tuple(ue.name for ue in scenario.topology.ues)
    extra = (f"{scenario.topology.name}-ephemeris",) if scenario.cee_lite else ()
    manifest = {
        "schema": "satrinity.ntn-litesys.topology.v1",
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "artifact_policy": "append-only; historical results read-only",
        "scenario_source": str(scenario.path),
        "project_name": scenario.topology.name,
        "image": scenario.image,
        "network": scenario.network,
        "trace_host_path": str(scenario.trace_host_path),
        "trace_sha256": sha256_file(scenario.trace_host_path),
        "trace_start_unix_ms": start,
        "cee_lite": scenario.cee_lite,
        "cell_count": len(scenario.topology.cells),
        "ue_count": len(scenario.topology.ues),
        "node_count": len(scenario.topology.cells) + len(scenario.topology.ues),
        "gnb_services": list(gnb_services),
        "ue_services": list(ue_services),
        "services": list(extra + gnb_services + ue_services),
        "imsis": [ue.imsi for ue in scenario.topology.ues],
        "config_sha256": config_hashes,
        "compose_sha256": sha256_file(compose_path),
        "topology_sha256": sha256_file(topology_path),
        "runtime": {"state": "rendered"},
    }
    manifest_path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    return RenderedBundle(
        root=output_dir,
        compose_file=compose_path,
        manifest_file=manifest_path,
        topology_file=topology_path,
        project_name=scenario.topology.name,
        services=extra + gnb_services + ue_services,
        gnb_services=gnb_services,
        ue_services=ue_services,
        imsis=tuple(ue.imsi for ue in scenario.topology.ues),
    )
