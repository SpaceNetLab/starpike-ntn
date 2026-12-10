#!/usr/bin/env python3
"""Generate per-pair gNB/UE configs and docker-compose.ntn.yaml from a scenario YAML.

Usage:
    python3 generate-configs.py [--scenario FILE] [--output-dir DIR]

Reads scenario YAML + existing conf/ templates, outputs:
    generated/gnb-{id}.conf
    generated/ue-{id}.conf
    generated/docker-compose.ntn.yaml
"""

import argparse
import json
import math
import os
import re
import sys
from pathlib import Path
import yaml

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parents[2]
TRACE_DIRECTORY = REPO_ROOT / "starpike/simulation/leo-sim/data"


# ---------------------------------------------------------------------------
# Config template substitution
# ---------------------------------------------------------------------------


def _infer_end_time_from_trace(trace_path: str) -> float | None:
    basename = os.path.basename(trace_path)
    m = re.match(r"orbital_trace_(ms|s)_(\d+)\.csv$", basename)
    if not m:
        return None
    granularity, duration_str = m.group(1), int(m.group(2))
    if granularity == "ms":
        return duration_str / 1000.0
    return float(duration_str)


def _arfcn_to_freq_hz(arfcn: int) -> float:
    if arfcn <= 599999:
        return arfcn * 5000.0          # 0–3 GHz
    elif arfcn <= 2016666:
        return 3e9 + (arfcn - 600000) * 15000.0  # 3–24.25 GHz
    else:
        return 24.25e9 + (arfcn - 2016667) * 60000.0  # 24.25–100 GHz


def _scs_index_to_hz(idx: int) -> float:
    """Convert NR SCS index (0=15kHz, 1=30kHz, 2=60kHz, 3=120kHz) to Hz."""
    return 15000.0 * (1 << idx)


def _extract_carrier_center_freq(gnb_template: str, prefix: str) -> float | None:
    """Compute actual carrier center freq = Point A + (N_RB * 12 * SCS) / 2."""
    m_arfcn = re.search(rf"{prefix}_absoluteFrequencyPointA\s*=\s*(\d+)", gnb_template)
    if not m_arfcn:
        return None
    point_a_hz = _arfcn_to_freq_hz(int(m_arfcn.group(1)))

    m_bw = re.search(rf"{prefix}_carrierBandwidth\s*=\s*(\d+)", gnb_template)
    m_scs = re.search(rf"{prefix}_subcarrierSpacing\s*=\s*(\d+)", gnb_template)
    if m_bw and m_scs:
        n_rb = int(m_bw.group(1))
        scs_hz = _scs_index_to_hz(int(m_scs.group(1)))
        return point_a_hz + (n_rb * 12 * scs_hz) / 2.0
    # Fallback: return Point A if bandwidth/SCS not found
    return point_a_hz


def _extract_dl_center_freq(gnb_template: str) -> float | None:
    return _extract_carrier_center_freq(gnb_template, "dl")


# 3GPP TS 38.331 NCellEphemerisCoords-r17 quantization:
#   position component:  1.3   m / unit
#   velocity component:  0.06  m/s / unit
_R17_POS_SCALE = 1.3
_R17_VEL_SCALE = 0.06


def _resolve_trace_host_path(scenario: dict, container_trace: str) -> str | None:
    """Map container path (/data/traces/foo.csv) to host filesystem path.

    Resolve through the same directory used for the Compose bind mount,
    independently of the invocation path, working directory or output directory.
    """
    if not container_trace:
        return None
    basename = os.path.basename(container_trace)
    return str(Path(_traces_volume(scenario)) / basename)


def _extract_trace_t0_ephemeris(trace_path: str) -> dict | None:
    """Read the first data row of an orbital trace CSV and return r17-quantized
    position/velocity for SIB19. Returns None if the file is missing/malformed."""
    try:
        with open(trace_path) as f:
            f.readline()  # header
            row = f.readline()
    except OSError:
        return None
    if not row:
        return None
    cols = [c.strip() for c in row.split(",")]
    if len(cols) < 7:
        return None
    try:
        px, py, pz = float(cols[1]), float(cols[2]), float(cols[3])
        vx, vy, vz = float(cols[4]), float(cols[5]), float(cols[6])
    except ValueError:
        return None
    return {
        "pos_x_m": px, "pos_y_m": py, "pos_z_m": pz,
        "vel_x_mps": vx, "vel_y_mps": vy, "vel_z_mps": vz,
        "pos_x_r17": int(round(px / _R17_POS_SCALE)),
        "pos_y_r17": int(round(py / _R17_POS_SCALE)),
        "pos_z_r17": int(round(pz / _R17_POS_SCALE)),
        "vel_x_r17": int(round(vx / _R17_VEL_SCALE)),
        "vel_y_r17": int(round(vy / _R17_VEL_SCALE)),
        "vel_z_r17": int(round(vz / _R17_VEL_SCALE)),
    }


def _replace_r17_field(text: str, field: str, r17_val: int,
                       real_val: float, unit: str) -> str:
    """Rewrite a `<field> = <int>; # ...` line in the gNB conf template."""
    return re.sub(
        rf'({field}\s*=\s*)-?\d+\s*;[^\n]*',
        rf'\g<1>{r17_val}; # {real_val:.1f} {unit} (trace t=0)',
        text,
    )


_C_LIGHT = 299_792_458.0


def _compute_ntn_initial_estimates(eph: dict, pos_ue: list, dl_freq_hz: float) -> dict:
    """Derive (initial_fo_hz, ntn_initial_time_drift_us_per_s) from trace t=0
    ephemeris and UE position, for a REGEN scenario (gNB on satellite)."""
    sx, sy, sz = eph["pos_x_m"], eph["pos_y_m"], eph["pos_z_m"]
    vx, vy, vz = eph["vel_x_mps"], eph["vel_y_mps"], eph["vel_z_mps"]
    ux, uy, uz = pos_ue[0], pos_ue[1], pos_ue[2]
    # Sat → UE direction (unit vector)
    dx, dy, dz = ux - sx, uy - sy, uz - sz
    r = (dx * dx + dy * dy + dz * dz) ** 0.5
    if r == 0.0:
        return None
    nx, ny, nz = dx / r, dy / r, dz / r
    # Radial velocity along sat→UE (positive = closing distance)
    v_radial = vx * nx + vy * ny + vz * nz
    # DL Doppler at UE: f_dop = -d(distance)/dt * f_c / c = -v_radial * fc / c
    # initial_fo (UE pre-tunes its LO by +initial_fo to compensate) = -doppler
    doppler_hz = -v_radial / _C_LIGHT * dl_freq_hz
    initial_fo_hz = int(round(-doppler_hz))
    # delay drift = d(distance/c)/dt = -v_radial / c (positive = delay increasing)
    drift_us_per_s = (-v_radial / _C_LIGHT) * 1e6
    return {
        "initial_fo_hz": initial_fo_hz,
        "ntn_initial_time_drift": int(round(drift_us_per_s)),
        "doppler_hz": doppler_hz,
        "v_radial_mps": v_radial,
    }


def _compute_regen_access_link(eph: dict, pos_ue: list) -> dict | None:
    """Derive REGEN access-link delay and k_offset from trace t=0 geometry."""
    sx, sy, sz = eph["pos_x_m"], eph["pos_y_m"], eph["pos_z_m"]
    ux, uy, uz = pos_ue[0], pos_ue[1], pos_ue[2]
    dx, dy, dz = ux - sx, uy - sy, uz - sz
    distance_m = (dx * dx + dy * dy + dz * dz) ** 0.5
    if distance_m == 0.0:
        return None

    one_way_delay_ms = distance_m / _C_LIGHT * 1000.0
    rtt_ms = 2.0 * one_way_delay_ms
    return {
        "distance_m": distance_m,
        "one_way_delay_ms": one_way_delay_ms,
        "prop_delay_ms": int(math.ceil(one_way_delay_ms)),
        "cell_koffset_ms": int(math.ceil(rtt_ms)),
    }


def _replace_first_rfsim_prop_delay(text: str, prop_delay_ms: int) -> str:
    """Rewrite the rfsimulator prop_delay in a generated gNB/UE config."""
    return re.sub(
        r"(prop_delay\s*=\s*)[\d.eE+\-]+",
        rf"\g<1>{prop_delay_ms}",
        text,
        count=1,
    )


def _replace_cell_koffset(text: str, koffset_ms: int) -> str:
    return re.sub(
        r"(cellSpecificKoffset_r17\s*=\s*)\d+",
        rf"\g<1>{koffset_ms}",
        text,
        count=1,
    )


def _normalize_watcher_config(raw: object) -> dict:
    """Normalize the `watcher` scenario block (§2c Watcher LITE).

      - false / missing => disabled (pure native REAL OAI)
      - true            => enabled, no_radio on (the BEST full-Option-C config)
      - mapping         => {enabled, no_radio}

    The Watcher is env-gated at runtime, so the same image runs native (block
    absent) and LITE (block present).
    """
    defaults = {"enabled": False, "no_radio": True}
    if raw is None or raw is False:
        return defaults
    if raw is True:
        cfg = defaults.copy()
        cfg["enabled"] = True
        return cfg
    if isinstance(raw, dict):
        cfg = defaults.copy()
        cfg["enabled"] = bool(raw.get("enabled", True))
        cfg["no_radio"] = bool(raw.get("no_radio", True))
        return cfg
    raise ValueError("scenario.watcher must be a boolean or mapping")


def sub_gnb_config(template: str, pair: dict, scenario: dict) -> str:
    t = template

    # gNB_ID
    t = re.sub(
        r"(gNB_ID\s*=\s*)\S+;",
        rf"\g<1>{pair['gnb_id']};",
        t,
    )

    # nr_cellid
    t = re.sub(
        r"(nr_cellid\s*=\s*)\S+;",
        rf"\g<1>{pair['nr_cellid']}L;",
        t,
    )

    # GNB_IPV4_ADDRESS_FOR_NG_AMF and NGU
    gnb_ip = pair["gnb_ip"]
    t = re.sub(
        r'(GNB_IPV4_ADDRESS_FOR_NG_AMF\s*=\s*)"[^"]*"',
        rf'\1"{gnb_ip}/24"',
        t,
    )
    t = re.sub(
        r'(GNB_IPV4_ADDRESS_FOR_NGU\s*=\s*)"[^"]*"',
        rf'\1"{gnb_ip}/24"',
        t,
    )

    # channelmod: pos_ue_x/y/z
    px, py, pz = pair["pos_ue"]
    t = re.sub(r"(pos_ue_x\s*=\s*)[\d.eE+\-]+", rf"\g<1>{px}", t)
    t = re.sub(r"(pos_ue_y\s*=\s*)[\d.eE+\-]+", rf"\g<1>{py}", t)
    t = re.sub(r"(pos_ue_z\s*=\s*)[\d.eE+\-]+", rf"\g<1>{pz}", t)

    # sat_trace_file
    trace = pair["sat_trace_file"]
    t = re.sub(r'(sat_trace_file\s*=\s*)"[^"]*"', rf'\1"{trace}"', t)

    if "derived_cell_koffset_ms" in pair:
        t = _replace_cell_koffset(t, pair["derived_cell_koffset_ms"])
    if "derived_prop_delay_ms" in pair:
        t = _replace_first_rfsim_prop_delay(t, pair["derived_prop_delay_ms"])

    # SIB19 ephemeris: regenerate position/velocity-r17 from trace t=0 so SIB19
    # always matches the actual rfsimulator channel — otherwise UE Doppler
    # prediction drifts and SSB sync fails when the trace file changes.
    host_trace = _resolve_trace_host_path(scenario, trace)
    eph = _extract_trace_t0_ephemeris(host_trace) if host_trace else None
    if eph is not None:
        t = _replace_r17_field(t, "positionX-r17",  eph["pos_x_r17"], eph["pos_x_m"],   "m")
        t = _replace_r17_field(t, "positionY-r17",  eph["pos_y_r17"], eph["pos_y_m"],   "m")
        t = _replace_r17_field(t, "positionZ-r17",  eph["pos_z_r17"], eph["pos_z_m"],   "m")
        t = _replace_r17_field(t, "velocityVX-r17", eph["vel_x_r17"], eph["vel_x_mps"], "m/s")
        t = _replace_r17_field(t, "velocityVY-r17", eph["vel_y_r17"], eph["vel_y_mps"], "m/s")
        t = _replace_r17_field(t, "velocityVZ-r17", eph["vel_z_r17"], eph["vel_z_mps"], "m/s")
    else:
        print(f"  WARNING: could not read SIB19 ephemeris from {host_trace}; "
              "leaving template defaults (UE may fail to sync)")

    # pos_gnb_x/y/z (TRANS only, from YAML)
    if "pos_gnb" in pair:
        gx, gy, gz = pair["pos_gnb"]
        t = re.sub(r"(pos_gnb_x\s*=\s*)[\d.eE+\-]+", rf"\g<1>{gx}", t)
        t = re.sub(r"(pos_gnb_y\s*=\s*)[\d.eE+\-]+", rf"\g<1>{gy}", t)
        t = re.sub(r"(pos_gnb_z\s*=\s*)[\d.eE+\-]+", rf"\g<1>{gz}", t)

    return t


def sub_ue_config(template: str, pair: dict, scenario: dict) -> str:
    t = template

    # IMSI
    t = re.sub(
        r'(imsi\s*=\s*)"[^"]*"',
        rf'\1"{pair["imsi"]}"',
        t,
    )

    px, py, pz = pair["pos_ue"]

    # Match the position0 block and replace x/y/z values inside it
    def replace_position0(m):
        block = m.group(0)
        block = re.sub(r"(x\s*=\s*)[\d.eE+\-]+", rf"\g<1>{px}", block)
        block = re.sub(r"(y\s*=\s*)[\d.eE+\-]+", rf"\g<1>{py}", block)
        block = re.sub(r"(z\s*=\s*)[\d.eE+\-]+", rf"\g<1>{pz}", block)
        return block

    t = re.sub(r"position0\s*=\s*\{[^}]+\}", replace_position0, t, flags=re.DOTALL)

    # channelmod: pos_ue_x/y/z
    t = re.sub(r"(pos_ue_x\s*=\s*)[\d.eE+\-]+", rf"\g<1>{px}", t)
    t = re.sub(r"(pos_ue_y\s*=\s*)[\d.eE+\-]+", rf"\g<1>{py}", t)
    t = re.sub(r"(pos_ue_z\s*=\s*)[\d.eE+\-]+", rf"\g<1>{pz}", t)

    # sat_trace_file
    trace = pair["sat_trace_file"]
    t = re.sub(r'(sat_trace_file\s*=\s*)"[^"]*"', rf'\1"{trace}"', t)

    if "derived_prop_delay_ms" in pair:
        t = _replace_first_rfsim_prop_delay(t, pair["derived_prop_delay_ms"])

    # pos_gnb_x/y/z (TRANS only, from YAML)
    if "pos_gnb" in pair:
        gx, gy, gz = pair["pos_gnb"]
        t = re.sub(r"(pos_gnb_x\s*=\s*)[\d.eE+\-]+", rf"\g<1>{gx}", t)
        t = re.sub(r"(pos_gnb_y\s*=\s*)[\d.eE+\-]+", rf"\g<1>{gy}", t)
        t = re.sub(r"(pos_gnb_z\s*=\s*)[\d.eE+\-]+", rf"\g<1>{gz}", t)

    return t


# ---------------------------------------------------------------------------
# Docker Compose generation
# ---------------------------------------------------------------------------


def generate_compose(scenario: dict) -> dict:
    """Build docker-compose dict from scenario definition."""
    services = {}
    log_config = {
        "driver": "json-file",
        "options": {"max-size": "50m", "max-file": "3"},
    }
    for pair in scenario["pairs"]:
        pid = pair["id"]
        gnb_ip = pair["gnb_ip"]
        ue_ip = pair["ue_ip"]

        # --- gNB service ---
        gnb_name = f"gnb-{pid}"
        services[gnb_name] = {
            "image": "satrinity-gnb-watcher:latest",
            "container_name": f"satrinity-gnb-{pid}",
            "privileged": True,
            "environment": {
                "USE_ADDITIONAL_OPTIONS": "--rfsim",
            },
            "volumes": [
                f"./gnb-{pid}.conf:/opt/oai-gnb/etc/gnb.conf:ro",
                f"{_traces_volume(scenario)}:/data/traces:ro",
            ],
            "networks": {
                "default": {
                    "ipv4_address": gnb_ip,
                },
            },
            "logging": log_config,
            "healthcheck": {
                "test": ["CMD", "pgrep", "nr-softmodem"],
                "start_period": "15s",
                "interval": "10s",
                "timeout": "5s",
                "retries": 30,
            },
        }
        # --- UE service ---
        ue_name = f"ue-{pid}"
        ue_opts = (
            f"--rfsim "
            f"--rfsimulator.[0].serveraddr {gnb_ip} "
            f"--rfsimulator.[0].options chanmod "
            f"--rfsimulator.[0].prop_delay {pair.get('derived_prop_delay_ms', scenario['prop_delay'])} "
            f"--time-sync-I 0.1 "
            f"--ntn-initial-time-drift {scenario['ntn_initial_time_drift']} "
            f"--initial-fo {scenario['initial_fo']} "
            f"--cont-fo-comp {scenario['cont_fo_comp']} "
            f"--autonomous-ta"
        )
        services[ue_name] = {
            "image": "satrinity-nrue-watcher:latest",
            "container_name": f"satrinity-ue-{pid}",
            "privileged": True,
            "devices": ["/dev/net/tun:/dev/net/tun"],
            "environment": {
                "USE_ADDITIONAL_OPTIONS": ue_opts,
            },
            "volumes": [
                f"./ue-{pid}.conf:/opt/oai-nr-ue/etc/nr-ue.conf:ro",
                f"{_traces_volume(scenario)}:/data/traces:ro",
            ],
            "depends_on": {
                gnb_name: {"condition": "service_healthy"},
            },
            "networks": {
                "default": {
                    "ipv4_address": ue_ip,
                },
            },
            "logging": log_config,
            "healthcheck": {
                "test": ["CMD", "pgrep", "nr-uesoftmodem"],
                "start_period": "30s",
                "interval": "10s",
                "timeout": "5s",
                "retries": 30,
            },
        }

    # ── WATCHER: §2c LITE no-radio ──────────────────────────────────
    # When the scenario has a `watcher:` block, swap each pair to the watcher
    # image and inject the per-pair env that drives the REAL→LITE hot-switch.
    # The sideband is host POSIX SHM (/dev/shm/watcher_sb_<pair_id>); the UE
    # shares its gNB's /dev/shm via `ipc: service:gnb-<id>` (pairs stay isolated).
    watcher_cfg = _normalize_watcher_config(scenario.get("watcher", False))
    if watcher_cfg["enabled"]:
        sched = scenario.get("watcher_schedule", "")  # filename under /data/traces
        for name, svc in services.items():
            if name.startswith("gnb-"):
                svc["image"] = "satrinity-gnb-watcher:latest"
            elif name.startswith("ue-"):
                svc["image"] = "satrinity-nrue-watcher:latest"
            else:
                continue
            pid = name.split("-")[-1]
            pair_idx = int(pid) - 1
            env = svc["environment"]
            env["WATCHER_PAIR_ID"] = str(pair_idx)
            env["WATCHER_MODE"] = "0"           # start REAL (attach) then switch
            env["WATCHER_DCI_SIDEBAND"] = "1"   # full Option C (UE PHY-idle too)
            if watcher_cfg["no_radio"]:
                env["WATCHER_NO_RADIO"] = "1"   # drop rfsim I/Q + dead idft
            if name.startswith("gnb-"):
                svc["ipc"] = "shareable"           # donor: allow the UE to join
                if sched:
                    env["WATCHER_SCHED"] = f"/data/traces/{sched}"
            if name.startswith("ue-"):
                svc["ipc"] = f"service:gnb-{pid}"  # share the gNB's /dev/shm

    compose = {
        "services": services,
        "networks": {
            "default": {
                "external": True,
                "name": scenario["docker_network"],
            },
        },
    }
    return compose


def _traces_volume(scenario: dict) -> str:
    """Resolve repository-relative trace directories to an absolute bind mount.

    The old default is retained as a compatibility alias, not evaluated relative
    to generated Compose files. Explicit absolute overrides remain supported.
    """
    value = scenario.get("traces_host_path")
    if not value or value in ("../../leo-sim/data", "leo-sim/data"):
        return str(TRACE_DIRECTORY)
    path = Path(value).expanduser()
    return str((path if path.is_absolute() else REPO_ROOT / path).resolve())


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------


def main():
    parser = argparse.ArgumentParser(description="Generate multi-pair NTN configs")
    parser.add_argument(
        "--scenario",
        "-s",
        default=os.path.join(
            SCRIPT_DIR, "scenarios", "scenario-regen-5pair.yaml"
        ),
        help="Path to scenario YAML",
    )
    parser.add_argument(
        "--gnb-template",
        default=None,
        help="Path to gNB config template (auto-detected from scenario mode if omitted)",
    )
    parser.add_argument(
        "--ue-template",
        default=None,
        help="Path to UE config template (auto-detected from scenario mode if omitted)",
    )
    parser.add_argument(
        "--output-dir",
        "-o",
        default=os.path.join(SCRIPT_DIR, "generated"),
        help="Output directory for generated files",
    )
    args = parser.parse_args()

    # Load scenario
    with open(args.scenario) as f:
        scenario = yaml.safe_load(f)

    # Auto-detect templates from scenario mode
    mode = scenario.get("mode", "REGEN").lower()  # regen / trans
    conf_dir = SCRIPT_DIR.parent / "conf"
    gnb_template_path = args.gnb_template or os.path.join(
        conf_dir, f"gnb-ntn-{mode}.conf"
    )
    ue_template_path = args.ue_template or os.path.join(conf_dir, f"ue-ntn-{mode}.conf")

    # Load templates (in conf/)
    with open(gnb_template_path) as f:
        gnb_template = f.read()
    with open(ue_template_path) as f:
        ue_template = f.read()
    print(
        f"  mode={mode.upper()}, gnb_template={gnb_template_path}, ue_template={ue_template_path}"
    )

    # Create output dir
    os.makedirs(args.output_dir, exist_ok=True)

    # Auto-recompute --initial-fo and --ntn-initial-time-drift from trace t=0
    # so they always match the actual orbital geometry, regardless of what the
    # scenario YAML hardcodes. Without this, swapping the trace file leaves UE
    # SSB sync chasing a stale Doppler offset and PRACH a stale delay-drift.
    if scenario.get("pairs"):
        first_pair = scenario["pairs"][0]
        first_trace = first_pair.get("sat_trace_file")
        host_trace = _resolve_trace_host_path(scenario, first_trace) if first_trace else None
        eph0 = _extract_trace_t0_ephemeris(host_trace) if host_trace else None
        dl_freq = _extract_dl_center_freq(gnb_template)
        if eph0 is not None and dl_freq and "pos_ue" in first_pair:
            est = _compute_ntn_initial_estimates(eph0, first_pair["pos_ue"], dl_freq)
            if est is not None:
                old_fo = scenario.get("initial_fo")
                old_drift = scenario.get("ntn_initial_time_drift")
                scenario["initial_fo"] = est["initial_fo_hz"]
                scenario["ntn_initial_time_drift"] = est["ntn_initial_time_drift"]
                print(
                    f"  auto NTN: DL Doppler={est['doppler_hz']/1e3:+.2f} kHz "
                    f"=> initial_fo={est['initial_fo_hz']:+d} Hz "
                    f"(was {old_fo}), drift={est['ntn_initial_time_drift']:+d} us/s "
                    f"(was {old_drift}), v_radial={est['v_radial_mps']:+.1f} m/s "
                    f"@ DL fc={dl_freq/1e6:.2f} MHz"
                )

    # REGEN: derive RF simulator one-way delay and SIB19 k_offset from the
    # same trace/UE geometry used by channelmod and UE NTN TA.
    if mode == "regen":
        for pair in scenario.get("pairs", []):
            trace = pair.get("sat_trace_file")
            host_trace = _resolve_trace_host_path(scenario, trace) if trace else None
            eph = _extract_trace_t0_ephemeris(host_trace) if host_trace else None
            if eph is None or "pos_ue" not in pair:
                print(
                    f"  WARNING: could not derive REGEN delay/k_offset for pair {pair.get('id')} "
                    f"from {host_trace}; leaving scenario defaults"
                )
                continue

            link = _compute_regen_access_link(eph, pair["pos_ue"])
            if link is None:
                print(
                    f"  WARNING: invalid REGEN geometry for pair {pair.get('id')}; "
                    "leaving scenario defaults"
                )
                continue

            pair["derived_prop_delay_ms"] = link["prop_delay_ms"]
            pair["derived_cell_koffset_ms"] = link["cell_koffset_ms"]
            print(
                f"  auto REGEN pair {pair['id']}: access delay={link['one_way_delay_ms']:.3f} ms "
                f"(distance={link['distance_m']/1000:.1f} km) "
                f"=> prop_delay={link['prop_delay_ms']} ms, "
                f"cellSpecificKoffset={link['cell_koffset_ms']} ms "
                f"(scenario prop_delay={scenario.get('prop_delay')}, "
                f"k_offset={scenario.get('cellSpecificKoffset_r17')})"
            )

    # Generate per-pair configs
    for pair in scenario["pairs"]:
        pid = pair["id"]

        gnb_conf = sub_gnb_config(gnb_template, pair, scenario)
        gnb_path = os.path.join(args.output_dir, f"gnb-{pid}.conf")
        with open(gnb_path, "w") as f:
            f.write(gnb_conf)
        print(f"  wrote {gnb_path}")

        ue_conf = sub_ue_config(ue_template, pair, scenario)
        ue_path = os.path.join(args.output_dir, f"ue-{pid}.conf")
        with open(ue_path, "w") as f:
            f.write(ue_conf)
        print(f"  wrote {ue_path}")

    # Generate docker-compose
    compose = generate_compose(scenario)
    compose_path = os.path.join(args.output_dir, "docker-compose.ntn.yaml")
    with open(compose_path, "w") as f:
        yaml.dump(compose, f, default_flow_style=False, sort_keys=False)
    print(f"  wrote {compose_path}")

    # NOTE(bxhu): Emit end_times.json for watchdog
    # auto-inferred from sat_trace_file
    end_times = {}
    for pair in scenario["pairs"]:
        pid = pair["id"]
        end_time = _infer_end_time_from_trace(pair["sat_trace_file"])
        if end_time is None:
            print(
                f"ERROR: pair {pid} — cannot infer end_time from trace.",
                file=sys.stderr,
            )
            sys.exit(1)
        end_times[str(pid)] = end_time
    et_path = os.path.join(args.output_dir, "end_times.json")
    with open(et_path, "w") as f:
        json.dump(end_times, f)
    print(f"  wrote {et_path}")

    # NOTE(bxhu): Emit pair_imsis.json (useful for manual debugging with deregister-subscribers.sh --file)
    pair_imsis = {str(p["id"]): p["imsi"] for p in scenario["pairs"]}
    imsi_path = os.path.join(args.output_dir, "pair_imsis.json")
    with open(imsi_path, "w") as f:
        json.dump(pair_imsis, f)
    print(f"  wrote {imsi_path}")

    print(f"\nGenerated {len(scenario['pairs'])} pairs -> {args.output_dir}/")


if __name__ == "__main__":
    main()
