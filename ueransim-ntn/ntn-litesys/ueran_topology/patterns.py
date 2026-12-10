"""Deterministic UE-to-cell assignment patterns."""

from __future__ import annotations

from collections import Counter
from collections.abc import Iterable

from .model import TopologyError


def _ids(cell_ids: Iterable[int]) -> tuple[int, ...]:
    result = tuple(int(value) for value in cell_ids)
    if not result or len(set(result)) != len(result):
        raise TopologyError("cell IDs must be non-empty and unique")
    return result


def balanced_counts(total_ues: int, cell_ids: Iterable[int]) -> dict[int, int]:
    cells = _ids(cell_ids)
    if total_ues <= 0 or total_ues % len(cells):
        raise TopologyError("balanced total must be positive and divisible by the cell count")
    return {cell_id: total_ues // len(cells) for cell_id in cells}


def hotspot_counts(
    total_ues: int,
    cell_ids: Iterable[int],
    hotspot_ids: Iterable[int],
    hotspot_fraction: float = 0.8,
) -> dict[int, int]:
    cells = _ids(cell_ids)
    hotspots = _ids(hotspot_ids)
    if not set(hotspots) < set(cells):
        raise TopologyError("hotspot cells must be a proper non-empty subset of all cells")
    hot_total = total_ues * hotspot_fraction
    cold_total = total_ues - hot_total
    if not hot_total.is_integer() or not cold_total.is_integer():
        raise TopologyError("hotspot split must yield integral UE totals")
    hot_total_i, cold_total_i = int(hot_total), int(cold_total)
    cold = tuple(cell_id for cell_id in cells if cell_id not in hotspots)
    if hot_total_i % len(hotspots) or cold_total_i % len(cold):
        raise TopologyError("hotspot split must be integral for every cell")
    result = {cell_id: cold_total_i // len(cold) for cell_id in cold}
    result.update({cell_id: hot_total_i // len(hotspots) for cell_id in hotspots})
    return {cell_id: result[cell_id] for cell_id in cells}


def expand_counts(counts: dict[int, int]) -> list[int]:
    """Return stable serving-cell assignments ordered by cell ID."""
    assignments: list[int] = []
    for cell_id in sorted(counts):
        assignments.extend([cell_id] * counts[cell_id])
    if Counter(assignments) != Counter(counts):
        raise AssertionError("assignment expansion mismatch")
    return assignments
