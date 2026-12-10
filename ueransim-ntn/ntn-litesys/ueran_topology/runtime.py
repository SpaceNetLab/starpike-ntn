"""Narrow, manifest-owned Docker lifecycle for rendered topologies."""

from __future__ import annotations

import json
import subprocess
import time
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

from ueran_cli.mongo import mongo_delete_many, mongo_upsert_many

from .model import TopologyError
from .render import RenderedBundle, render_bundle
from .scenario import Scenario


def _run(args: list[str], *, check: bool = True) -> subprocess.CompletedProcess[str]:
    return subprocess.run(args, check=check, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def _inspect(kind: str, name: str, template: str) -> str:
    result = _run(["docker", kind, "inspect", name, "--format", template], check=False)
    return result.stdout.strip() if result.returncode == 0 else ""


def _existing_subscribers(imsis: list[str]) -> list[str]:
    # IMSIs have already passed the digits-only topology validator.  Query
    # before any upsert so an experiment can never overwrite a subscriber
    # owned by another run or by a manually configured environment.
    values = json.dumps(imsis)
    script = (
        "JSON.stringify(db.subscribers.find("
        f"{{imsi: {{$in: {values}}}}}, {{_id: 0, imsi: 1}}).toArray())"
    )
    result = _run(
        ["docker", "exec", "mongo", "mongosh", "--quiet", "open5gs", "--eval", script]
    )
    rows = json.loads(result.stdout or "[]")
    return sorted(str(row["imsi"]) for row in rows)


def preflight(scenario: Scenario) -> None:
    if not _inspect("network", scenario.network, "{{.Name}}"):
        raise TopologyError(f"Docker network is unavailable: {scenario.network}")
    if _inspect("container", "mongo", "{{.State.Status}}") != "running":
        raise TopologyError("Open5GS mongo container is not running")
    if not _inspect("image", scenario.image, "{{.Id}}"):
        raise TopologyError(f"Docker image is unavailable: {scenario.image}")
    conflicts = [
        name
        for name in [cell.name for cell in scenario.topology.cells]
        + [ue.name for ue in scenario.topology.ues]
        + ([f"{scenario.topology.name}-ephemeris"] if scenario.cee_lite else [])
        if _inspect("container", name, "{{.Name}}")
    ]
    if conflicts:
        raise TopologyError(f"refusing to reuse existing containers: {conflicts}")
    subscribers = _existing_subscribers([ue.imsi for ue in scenario.topology.ues])
    if subscribers:
        raise TopologyError(f"refusing to overwrite existing subscribers: {subscribers}")


def _compose(bundle: RenderedBundle, args: list[str], *, check: bool = True) -> str:
    command = [
        "docker",
        "compose",
        "-p",
        bundle.project_name,
        "-f",
        str(bundle.compose_file),
        *args,
    ]
    return _run(command, check=check).stdout


def _update_manifest(path: Path, runtime: dict[str, Any]) -> None:
    manifest = json.loads(path.read_text())
    manifest["runtime"] = runtime
    path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")


def launch(
    scenario: Scenario,
    output_dir: Path,
    *,
    batch_size: int = 8,
    batch_delay_s: float = 2.0,
    gnb_wait_s: float = 5.0,
    start_lead_s: float = 30.0,
) -> RenderedBundle:
    if batch_size <= 0 or batch_delay_s < 0 or gnb_wait_s < 0:
        raise TopologyError("invalid batch/wait setting")
    preflight(scenario)
    bundle = render_bundle(scenario, output_dir, lead_seconds=start_lead_s)
    started: list[str] = []
    try:
        mongo_upsert_many(list(bundle.imsis))
        ephemeris = [name for name in bundle.services if name.endswith("-ephemeris")]
        if ephemeris:
            _compose(bundle, ["up", "-d", *ephemeris])
            started.extend(ephemeris)
        _compose(bundle, ["up", "-d", *bundle.gnb_services])
        started.extend(bundle.gnb_services)
        if gnb_wait_s:
            time.sleep(gnb_wait_s)
        for offset in range(0, len(bundle.ue_services), batch_size):
            batch = bundle.ue_services[offset : offset + batch_size]
            _compose(bundle, ["up", "-d", *batch])
            started.extend(batch)
            if offset + batch_size < len(bundle.ue_services) and batch_delay_s:
                time.sleep(batch_delay_s)
    except Exception:
        collect(bundle.root)
        _compose(bundle, ["down"], check=False)
        # Preflight proved these IMSIs did not exist before this launch, so
        # removing the exact manifest-owned set is safe even after a partial
        # bulk upsert.
        mongo_delete_many(list(bundle.imsis))
        _update_manifest(
            bundle.manifest_file,
            {
                "state": "launch-failed",
                "updated_utc": datetime.now(timezone.utc).isoformat(),
                "started_services": started,
            },
        )
        raise

    image_id = _inspect("image", scenario.image, "{{.Id}}")
    _update_manifest(
        bundle.manifest_file,
        {
            "state": "running",
            "updated_utc": datetime.now(timezone.utc).isoformat(),
            "image_id": image_id,
            "batch_size": batch_size,
            "batch_delay_s": batch_delay_s,
            "gnb_wait_s": gnb_wait_s,
            "started_services": started,
        },
    )
    return bundle


@dataclass(frozen=True)
class ExistingBundle:
    root: Path
    compose_file: Path
    manifest_file: Path
    project_name: str
    services: tuple[str, ...]
    gnb_services: tuple[str, ...]
    ue_services: tuple[str, ...]
    imsis: tuple[str, ...]


def existing_bundle(root: Path) -> ExistingBundle:
    root = root.resolve()
    manifest_path = root / "manifest.json"
    compose_path = root / "compose.yaml"
    if not manifest_path.is_file() or not compose_path.is_file():
        raise TopologyError(f"not a rendered topology bundle: {root}")
    manifest = json.loads(manifest_path.read_text())
    if manifest.get("schema") != "satrinity.ntn-litesys.topology.v1":
        raise TopologyError("unsupported topology manifest schema")
    return ExistingBundle(
        root=root,
        compose_file=compose_path,
        manifest_file=manifest_path,
        project_name=str(manifest["project_name"]),
        services=tuple(manifest["services"]),
        gnb_services=tuple(manifest["gnb_services"]),
        ue_services=tuple(manifest["ue_services"]),
        imsis=tuple(manifest["imsis"]),
    )


def collect(root: Path) -> Path:
    bundle = existing_bundle(root)
    logs = bundle.root / "logs"
    logs.mkdir(exist_ok=True)
    for service in bundle.services:
        result = _run(["docker", "logs", "--timestamps", service], check=False)
        (logs / f"{service}.log").write_text(result.stdout)
        inspect = _run(["docker", "inspect", service], check=False)
        (logs / f"{service}.inspect.json").write_text(inspect.stdout)
    return logs


def status(root: Path) -> list[dict[str, str]]:
    bundle = existing_bundle(root)
    result = []
    for service in bundle.services:
        result.append(
            {
                "service": service,
                "status": _inspect("container", service, "{{.State.Status}}") or "absent",
                "health": _inspect("container", service, "{{if .State.Health}}{{.State.Health.Status}}{{end}}"),
            }
        )
    return result


def ping(root: Path, ue_id: int, target: str = "8.8.8.8", count: int = 3) -> str:
    bundle = existing_bundle(root)
    topology = json.loads((bundle.root / "topology.json").read_text())
    matches = [ue for ue in topology["ues"] if int(ue["id"]) == ue_id]
    if len(matches) != 1:
        raise TopologyError(f"unknown UE id: {ue_id}")
    container = matches[0]["name"]
    result = _run(
        ["docker", "exec", container, "ping", "-I", "uesimtun0", "-c", str(count), target],
        check=False,
    )
    if result.returncode != 0:
        raise TopologyError(f"ping failed for UE {ue_id}:\n{result.stdout}")
    return result.stdout


def stop(root: Path, *, keep_subscribers: bool = False) -> str:
    bundle = existing_bundle(root)
    collect(root)
    result = _run(
        [
            "docker",
            "compose",
            "-p",
            bundle.project_name,
            "-f",
            str(bundle.compose_file),
            "down",
        ],
        check=False,
    )
    if not keep_subscribers:
        mongo_delete_many(list(bundle.imsis))
    manifest = json.loads(bundle.manifest_file.read_text())
    runtime = dict(manifest.get("runtime") or {})
    runtime.update({"state": "stopped", "updated_utc": datetime.now(timezone.utc).isoformat()})
    _update_manifest(bundle.manifest_file, runtime)
    return result.stdout
