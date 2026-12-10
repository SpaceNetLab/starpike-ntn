"""Validated topology model and deterministic identity allocation."""

from __future__ import annotations

import ipaddress
import re
from copy import deepcopy
from collections import Counter
from dataclasses import asdict, dataclass
from typing import Any


MAX_UES_PER_CELL = 1024
MAX_CANDIDATE_CELLS = 256
_NAME_RE = re.compile(r"[^a-zA-Z0-9_.-]+")


class TopologyError(ValueError):
    """Raised when a topology is ambiguous or unsafe to render."""


def safe_name(value: str) -> str:
    name = _NAME_RE.sub("-", value.strip()).strip("-._").lower()
    if not name:
        raise TopologyError("topology/container name must contain an alphanumeric character")
    return name


def _positive_int(value: Any, field: str) -> int:
    if isinstance(value, bool):
        raise TopologyError(f"{field} must be a positive integer")
    try:
        parsed = int(value)
    except (TypeError, ValueError) as exc:
        raise TopologyError(f"{field} must be a positive integer") from exc
    if parsed <= 0:
        raise TopologyError(f"{field} must be a positive integer")
    return parsed


def _non_negative_int(value: Any, field: str) -> int:
    if isinstance(value, bool):
        raise TopologyError(f"{field} must be a non-negative integer")
    try:
        parsed = int(value)
    except (TypeError, ValueError) as exc:
        raise TopologyError(f"{field} must be a non-negative integer") from exc
    if parsed < 0:
        raise TopologyError(f"{field} must be a non-negative integer")
    return parsed


def _allocated_ip(third_octet: int, index: int) -> str:
    offset = index - 1
    third = third_octet + offset // 254
    fourth = 1 + offset % 254
    if third > 254:
        raise TopologyError(f"address allocation exhausted for index {index}")
    return f"172.22.{third}.{fourth}"


def _validate_ip(value: str, field: str) -> str:
    try:
        address = ipaddress.ip_address(value)
    except ValueError as exc:
        raise TopologyError(f"{field} is not a valid IP address: {value!r}") from exc
    if address.version != 4:
        raise TopologyError(f"{field} must be IPv4")
    return str(address)


def _validate_imsi(value: str) -> str:
    if len(value) != 15 or not value.isdigit():
        raise TopologyError(f"IMSI must contain exactly 15 digits: {value!r}")
    if not value.startswith("00101"):
        raise TopologyError(f"IMSI must use the configured 001/01 PLMN: {value!r}")
    return value


def _position(raw: Any, field: str) -> tuple[float, float, float] | None:
    if raw is None:
        return None
    if not isinstance(raw, dict) or not all(key in raw for key in ("x", "y", "z")):
        raise TopologyError(f"{field} must be a mapping with x, y and z")
    try:
        return (float(raw["x"]), float(raw["y"]), float(raw["z"]))
    except (TypeError, ValueError) as exc:
        raise TopologyError(f"{field} x/y/z must be numeric") from exc


@dataclass(frozen=True)
class Cell:
    id: int
    name: str
    ip: str
    nci: str
    ntn: dict[str, Any]


@dataclass(frozen=True)
class Mobility:
    source_cell: int
    target_cell: int
    trigger_offset_ms: int


@dataclass(frozen=True)
class Ue:
    id: int
    name: str
    ip: str
    imsi: str
    serving_cell: int
    candidate_cells: tuple[int, ...]
    position: tuple[float, float, float] | None = None
    mobility: Mobility | None = None


@dataclass(frozen=True)
class Topology:
    name: str
    cells: tuple[Cell, ...]
    ues: tuple[Ue, ...]

    @property
    def cell_by_id(self) -> dict[int, Cell]:
        return {cell.id: cell for cell in self.cells}

    @property
    def ue_by_id(self) -> dict[int, Ue]:
        return {ue.id: ue for ue in self.ues}

    def as_dict(self) -> dict[str, Any]:
        return {
            "name": self.name,
            "cells": [asdict(cell) for cell in self.cells],
            "ues": [
                {
                    **asdict(ue),
                    "candidate_cells": list(ue.candidate_cells),
                    "position": (
                        {"x": ue.position[0], "y": ue.position[1], "z": ue.position[2]}
                        if ue.position is not None
                        else None
                    ),
                    "mobility": asdict(ue.mobility) if ue.mobility is not None else None,
                }
                for ue in self.ues
            ],
        }


def _unique(items: list[Any], label: str) -> None:
    duplicates = sorted(item for item, count in Counter(items).items() if count > 1)
    if duplicates:
        raise TopologyError(f"duplicate {label}: {duplicates}")


def build_topology(raw: dict[str, Any]) -> Topology:
    """Build and validate a deterministic topology from a YAML-like mapping."""
    if not isinstance(raw, dict):
        raise TopologyError("scenario root must be a mapping")
    name = safe_name(str(raw.get("name", "ntn-topology")))
    prefix = safe_name(str(raw.get("container_prefix", name)))

    raw_cells = raw.get("cells")
    raw_ues = raw.get("ues")
    if not isinstance(raw_cells, list) or not raw_cells:
        raise TopologyError("cells must be a non-empty list")
    if not isinstance(raw_ues, list) or not raw_ues:
        raise TopologyError("ues must be a non-empty list")

    cells: list[Cell] = []
    for index, item in enumerate(raw_cells, start=1):
        if not isinstance(item, dict):
            raise TopologyError(f"cells[{index - 1}] must be a mapping")
        cell_id = _positive_int(item.get("id", index), f"cells[{index - 1}].id")
        cells.append(
            Cell(
                id=cell_id,
                name=safe_name(str(item.get("name", f"{prefix}-gnb-{cell_id}"))),
                ip=_validate_ip(str(item.get("ip", _allocated_ip(1, index))), "cell.ip"),
                nci=str(item.get("nci", f"0x{0x100000000 + cell_id:09x}")),
                ntn=deepcopy(item.get("ntn", {})),
            )
        )
        if not isinstance(cells[-1].ntn, dict):
            raise TopologyError(f"cells[{index - 1}].ntn must be a mapping")

    _unique([cell.id for cell in cells], "cell id")
    _unique([cell.name for cell in cells], "cell name")
    _unique([cell.ip for cell in cells], "cell IP")
    _unique([cell.nci for cell in cells], "NCI")
    cell_ids = {cell.id for cell in cells}

    ues: list[Ue] = []
    for index, item in enumerate(raw_ues, start=1):
        if not isinstance(item, dict):
            raise TopologyError(f"ues[{index - 1}] must be a mapping")
        ue_id = _positive_int(item.get("id", index), f"ues[{index - 1}].id")
        serving = _positive_int(item.get("serving_cell"), f"ues[{index - 1}].serving_cell")
        candidates_raw = item.get("candidate_cells", [serving])
        if not isinstance(candidates_raw, list) or not candidates_raw:
            raise TopologyError(f"ues[{index - 1}].candidate_cells must be a non-empty list")
        candidates = tuple(
            _positive_int(value, f"ues[{index - 1}].candidate_cells") for value in candidates_raw
        )
        if len(candidates) > MAX_CANDIDATE_CELLS:
            raise TopologyError(f"UE {ue_id} exceeds {MAX_CANDIDATE_CELLS} candidate cells")
        if len(set(candidates)) != len(candidates):
            raise TopologyError(f"UE {ue_id} contains duplicate candidate cells")
        if serving not in candidates:
            raise TopologyError(f"UE {ue_id} serving cell must be present in candidate_cells")
        missing = sorted(set(candidates) - cell_ids)
        if serving not in cell_ids or missing:
            raise TopologyError(f"UE {ue_id} references unknown cells: {missing or [serving]}")

        mobility: Mobility | None = None
        mobility_raw = item.get("mobility")
        if mobility_raw is not None:
            if not isinstance(mobility_raw, dict):
                raise TopologyError(f"ues[{index - 1}].mobility must be a mapping")
            source = _positive_int(
                mobility_raw.get("source_cell"), f"ues[{index - 1}].mobility.source_cell"
            )
            target = _positive_int(
                mobility_raw.get("target_cell"), f"ues[{index - 1}].mobility.target_cell"
            )
            if source == target:
                raise TopologyError(f"UE {ue_id} mobility source and target must differ")
            if serving != source:
                raise TopologyError(f"UE {ue_id} mobility source must equal serving_cell")
            if source not in candidates or target not in candidates:
                raise TopologyError(f"UE {ue_id} mobility cells must be present in candidate_cells")
            mobility = Mobility(
                source_cell=source,
                target_cell=target,
                trigger_offset_ms=_non_negative_int(
                    mobility_raw.get("trigger_offset_ms", 0),
                    f"ues[{index - 1}].mobility.trigger_offset_ms",
                ),
            )

        ues.append(
            Ue(
                id=ue_id,
                name=safe_name(str(item.get("name", f"{prefix}-ue-{ue_id}"))),
                ip=_validate_ip(str(item.get("ip", _allocated_ip(10, index))), "ue.ip"),
                imsi=_validate_imsi(str(item.get("imsi", f"001019{ue_id:09d}"))),
                serving_cell=serving,
                candidate_cells=candidates,
                position=_position(item.get("position"), f"ues[{index - 1}].position"),
                mobility=mobility,
            )
        )

    _unique([ue.id for ue in ues], "UE id")
    _unique([ue.name for ue in ues], "UE name")
    _unique([ue.ip for ue in ues], "UE IP")
    _unique([ue.imsi for ue in ues], "IMSI")
    _unique([cell.ip for cell in cells] + [ue.ip for ue in ues], "container IP")
    _unique([cell.name for cell in cells] + [ue.name for ue in ues], "container name")

    load = Counter(ue.serving_cell for ue in ues)
    overloaded = {cell_id: count for cell_id, count in load.items() if count > MAX_UES_PER_CELL}
    if overloaded:
        raise TopologyError(f"cell UE limit exceeded: {overloaded}")

    return Topology(name=name, cells=tuple(cells), ues=tuple(ues))
