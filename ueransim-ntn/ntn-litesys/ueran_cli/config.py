"""Shared constants for the multi-pair UERANSIM launcher."""

from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOCKER_DIR = ROOT / "docker"
GEN_DIR = DOCKER_DIR / "generated"
COMPOSE_FILE = GEN_DIR / "docker-compose.multi.yaml"
PAIRS_FILE = GEN_DIR / "pairs.json"

# Shared with open5gs-docker/.env
MCC = "001"
MNC = "01"
TAC = "1"
AMF_IP = "172.22.0.10"
NETWORK = "docker_open5gs_default"
IMAGE = "ntn-litesys-ueransim:latest"
MONGO_CONTAINER = "mongo"

# Shared UICC (same as docker/.env -- single-pair setup)
UE_KI = "8baf473f2f8fd09487cccbd7097c6862"
UE_OP = "11111111111111111111111111111111"
UE_AMF = "8000"
UE_IMEI = "356938035643803"
UE_IMEISV = "4370816125816151"

# Hard cap: Linux bridge BR_MAX_PORTS=1024 (15 Open5GS + 2*N <= 1024).
MAX_PAIRS = 500

NTN_TRACE_MOUNT = "/opt/ntn/trace.csv"

# Mapping of scenario yaml `signaling.<key>` -> entrypoint env var name.
# The entrypoint script knows the same set of names and writes a `signaling:`
# block to ue.yaml. Adding a new tunable here also means updating
# ue-entrypoint.sh (and the C++ SignalingConfig defaults).
SIG_FIELDS = (
    "preamble_trans_max",
    "ra_response_window_ms",
    "msg3_window_ms",
    "cr_window_ms",
    "rar_rx_threshold_dbm",
    "power_ramping_step_db",
    "prop_delay_window_slack_ms",
    "t300_ms",
    "t310_ms",
    "n310",
    "n311",
    "qout_threshold_dbm",
    "qin_threshold_dbm",
    "sib19_period_ms",
    "t430_ms",
    "reconfig_period_ms",
    "t3510_ms",
    "t3516_ms",
    "auth_request_delay_ms",
    "pdu_session_delay_ms",
    "timer_scale_per_prop_ms",
    "bw_hz",
    "nf_db",
    "tx_power_dbm",
    "csi_period_ms",
    "qout_rsrp_dbm",
    "qin_rsrp_dbm",
    "default_mcs",
    "rar_snr_threshold_db",
    "sigma_ta_ns",
    "harq_processes",
    "harq_rtt_ms",
    "max_retx",
    "ta_ce_period_ms",
    "sigma_ta_estimate_us",
    "cho_hys_db",
    "cho_off_db",
    "cho_ttt_ms",
    "rlc_log_period_ms",
)

