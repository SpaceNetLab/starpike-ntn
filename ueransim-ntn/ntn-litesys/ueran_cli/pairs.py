"""Pair identity and IP allocation helpers."""

from __future__ import annotations


def _block_ip(base2: int, base3: int, i: int) -> str:
    """Allocate the i-th IP, rolling into the next 3rd-octet block at .254."""
    idx = i - 1
    octet2 = base2 + idx // 254
    octet3 = base3 + idx % 254
    return f"172.22.{octet2}.{octet3}"


def pair(i: int) -> dict:
    """Deterministic allocation for pair id `i` (1-indexed)."""
    return {
        "id": i,
        "gnb_name": f"ntn_gnb_{i}",
        "ue_name": f"ntn_ue_{i}",
        "gnb_ip": _block_ip(1, 1, i),
        "ue_ip": _block_ip(10, 1, i),
        "nci": f"0x{i:09x}",
        "imsi": f"00101000000{i:04d}",
    }

