#!/usr/bin/env bash
# net_measure.sh - Network-layer measurement for ntn-litesys UE-gNB pairs.
#
# Mirrors the stable OAI docker/net_measure.sh execution model:
#   1. Start one target container at 172.22.0.40.
#   2. Wait until each UE has uesimtun0 and can reach the target through it.
#   3. Start ping and/or iperf via docker exec, with host-side logs.
#   4. Keep this script alive so SIGTERM can clean up child processes.

set -euo pipefail

DO_PING=0
DO_IPERF=0
while getopts "pi" opt; do
    case "$opt" in
        p) DO_PING=1 ;;
        i) DO_IPERF=1 ;;
        *) echo "Usage: net_measure.sh [-p] [-i]" >&2; exit 1 ;;
    esac
done
shift $((OPTIND - 1))

if [[ $DO_PING -eq 0 && $DO_IPERF -eq 0 ]]; then
    echo "ERROR: must specify at least -p (ping) or -i (iperf)." >&2
    echo "Usage: net_measure.sh [-p] [-i]" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
GEN_DIR="$SCRIPT_DIR/generated"
NETLOGS_DIR="$GEN_DIR/netlogs"
READY_DIR="$NETLOGS_DIR/ready.d"
PAIRS_JSON="$GEN_DIR/pairs.json"

TARGET_CONTAINER_NAME="ntn_iperf_server"
TARGET_IP="172.22.0.40"
TARGET_IMAGE="ntn-litesys-ueransim:latest"
DOCKER_NETWORK="docker_open5gs_default"

ATTACH_TIMEOUT="${ATTACH_TIMEOUT:-180}"
IPERF_DURATION="${IPERF_DURATION:-3600}"
IPERF_PROTOCOL="${IPERF_PROTOCOL:-tcp}"
IPERF_BITRATE="${IPERF_BITRATE:-100M}"
IPERF_WINDOW="${IPERF_WINDOW:-4M}"
IPERF_MSS="${IPERF_MSS:-1460}"
PAIR_IDS=""
CLEANED=0

get_pair_ids() {
    python3 - "$PAIRS_JSON" <<'PY'
import json
import sys

with open(sys.argv[1]) as f:
    pairs = json.load(f)
print(" ".join(str(p["id"]) for p in pairs))
PY
}

start_target_container() {
    echo "--- Starting target container ($TARGET_IP) ---"
    docker rm -f "$TARGET_CONTAINER_NAME" >/dev/null 2>&1 || true

    local cmd="#!/bin/bash\nset -e\n"
    if [[ $DO_IPERF -eq 1 ]]; then
        for pid in $PAIR_IDS; do
            local port=$((5200 + pid))
            cmd+="iperf3 -s -p $port -D\n"
        done
    fi
    cmd+="sleep infinity\n"

    docker run -d --name "$TARGET_CONTAINER_NAME" \
        --network "$DOCKER_NETWORK" \
        --ip "$TARGET_IP" \
        --entrypoint bash \
        "$TARGET_IMAGE" \
        -c "$(printf "%b" "$cmd")"

    echo "[ok] target container running at $TARGET_IP"
}

now_ms() {
    python3 - <<'PY'
import time
print(int(time.time() * 1000))
PY
}

wait_for_virtual_zero() {
    local start_ms=""
    local waited=0
    while [[ -z "$start_ms" || "$start_ms" == "0" ]]; do
        for pid in $PAIR_IDS; do
            local container="ntn_ue_${pid}"
            start_ms="$(docker exec "$container" sh -c 'printf "%s" "${NTN_START_UNIX_MS:-}"' 2>/dev/null || true)"
            if [[ -n "$start_ms" && "$start_ms" != "0" ]]; then
                break
            fi
        done
        if [[ -n "$start_ms" && "$start_ms" != "0" ]]; then
            break
        fi
        sleep 1
        waited=$((waited + 1))
        if [[ "$waited" -ge "$ATTACH_TIMEOUT" ]]; then
            echo "[!!] NTN_START_UNIX_MS unavailable after ${ATTACH_TIMEOUT}s; continuing without virtual-zero gate"
            return
        fi
    done

    while true; do
        local now
        now="$(now_ms)"
        if [[ "$now" -ge "$start_ms" ]]; then
            return
        fi
        local sleep_s=$(( (start_ms - now + 999) / 1000 ))
        [[ "$sleep_s" -lt 1 ]] && sleep_s=1
        [[ "$sleep_s" -gt 5 ]] && sleep_s=5
        echo "[wait] virtual time not started yet; sleeping ${sleep_s}s"
        sleep "$sleep_s"
    done
}

wait_and_verify_ue() {
    local pid="$1"
    local container="ntn_ue_${pid}"
    local waited=0

    while true; do
        if [[ "$(docker inspect -f '{{.State.Running}}' "$container" 2>/dev/null)" == "true" ]] &&
           docker exec "$container" ip link show uesimtun0 >/dev/null 2>&1; then
            break
        fi
        sleep 2
        waited=$((waited + 2))
        if [[ "$waited" -ge "$ATTACH_TIMEOUT" ]]; then
            echo "[!!] UE-$pid: uesimtun0 not found after ${ATTACH_TIMEOUT}s, skipping"
            return 1
        fi
    done

    local retry=0
    while ! docker exec "$container" ping -c 1 -W 3 -I uesimtun0 "$TARGET_IP" >/dev/null 2>&1; do
        retry=$((retry + 1))
        if [[ "$retry" -ge 15 ]]; then
            echo "[!!] UE-$pid: target unreachable after 15 retries, skipping"
            return 1
        fi
        sleep 2
    done

    echo "[ok] UE-$pid: end-to-end connectivity verified"
    return 0
}

mark_skipped() {
    local pid="$1"
    local reason="$2"
    [[ $DO_PING -eq 1 ]] && echo "# pair $pid: $reason" > "$NETLOGS_DIR/ue-${pid}-ping.log"
    [[ $DO_IPERF -eq 1 ]] && echo "# pair $pid: $reason" > "$NETLOGS_DIR/ue-${pid}-iperf.log"
    touch "$READY_DIR/ue-${pid}.ready"
}

run_ping() {
    local pid="$1"
    local container="ntn_ue_${pid}"

    docker exec "$container" ping -i 1 -I uesimtun0 "$TARGET_IP" \
        > "$NETLOGS_DIR/ue-${pid}-ping.log" 2>&1 &
    echo $! >> "$NETLOGS_DIR/measure.pids"
}

# Force iperf3 traffic through the NTN tunnel. The UE container's default
# route sends packets out eth0 (docker bridge) — and since the PDU subnet
# (172.22.10.0/24) overlaps the bridge subnet (172.22.0.0/16), -B <pdu_ip>
# alone only fixes the source IP, not the egress interface. iperf 3.9 (the
# version in the ueransim image) lacks --bind-dev, so we override routing
# instead: install a host route for TARGET_IP via uesimtun0 before launching
# the client. Reply path is symmetric because UPF routes packets destined
# for the PDU IP back through gNB→UE.
run_iperf() {
    local pid="$1"
    local container="ntn_ue_${pid}"
    local port=$((5200 + pid))

    docker exec "$container" ip route replace "$TARGET_IP/32" dev uesimtun0 \
        >> "$NETLOGS_DIR/ue-${pid}-iperf.log" 2>&1 || {
        echo "[!!] UE-$pid: failed to install route via uesimtun0" \
            >> "$NETLOGS_DIR/ue-${pid}-iperf.log"
        return 1
    }

    if [[ "$IPERF_PROTOCOL" == "udp" ]]; then
        docker exec "$container" iperf3 \
            -c "$TARGET_IP" -p "$port" \
            -u -R -t "$IPERF_DURATION" -i 1 --forceflush \
            -b "$IPERF_BITRATE" -l "${IPERF_LEN:-1200}" --window "$IPERF_WINDOW" \
            >> "$NETLOGS_DIR/ue-${pid}-iperf.log" 2>&1 &
    else
        docker exec "$container" iperf3 \
            -c "$TARGET_IP" -p "$port" \
            -R -t "$IPERF_DURATION" -i 1 --forceflush \
            -b "$IPERF_BITRATE" --window "$IPERF_WINDOW" -M "$IPERF_MSS" \
            >> "$NETLOGS_DIR/ue-${pid}-iperf.log" 2>&1 &
    fi
    echo $! >> "$NETLOGS_DIR/measure.pids"
}

cleanup() {
    if [[ "$CLEANED" -eq 1 ]]; then
        return
    fi
    CLEANED=1

    echo ""
    echo "=== Stopping ntn-litesys network measurements ==="

    if [[ -f "$NETLOGS_DIR/measure.pids" ]]; then
        while read -r pid; do
            kill "$pid" >/dev/null 2>&1 || true
        done < "$NETLOGS_DIR/measure.pids"
        rm -f "$NETLOGS_DIR/measure.pids"
    fi

    for pid in $PAIR_IDS; do
        local container="ntn_ue_${pid}"
        if docker inspect "$container" >/dev/null 2>&1; then
            [[ $DO_PING -eq 1 ]] && docker exec "$container" pkill -f "ping.*uesimtun0" >/dev/null 2>&1 || true
            [[ $DO_IPERF -eq 1 ]] && docker exec "$container" pkill -f "iperf3" >/dev/null 2>&1 || true
        fi
    done

    docker rm -f "$TARGET_CONTAINER_NAME" >/dev/null 2>&1 || true
    echo "Cleanup done."
}

trap cleanup EXIT
trap 'cleanup; exit 0' SIGTERM SIGINT

rm -rf "$NETLOGS_DIR"
mkdir -p "$NETLOGS_DIR" "$READY_DIR"

if [[ ! -f "$PAIRS_JSON" ]]; then
    echo "ERROR: pairs file not found: $PAIRS_JSON" >&2
    exit 1
fi

PAIR_IDS="$(get_pair_ids)"
if [[ -z "$PAIR_IDS" ]]; then
    echo "ERROR: no pair ids found in $PAIRS_JSON" >&2
    exit 1
fi

MODE=""
[[ $DO_PING -eq 1 ]] && MODE+="ping "
[[ $DO_IPERF -eq 1 ]] && MODE+="iperf "
echo "=== ntn-litesys Network-Layer Measurement [${MODE% }] ==="
echo "Pairs:   $PAIR_IDS"
echo "Outputs: $NETLOGS_DIR/"
echo ""

start_target_container

echo ""
echo "--- Waiting for UE attachment (timeout: ${ATTACH_TIMEOUT}s) ---"
> "$NETLOGS_DIR/measure.pids"

wait_for_virtual_zero

for pid in $PAIR_IDS; do
    (
        if ! wait_and_verify_ue "$pid"; then
            mark_skipped "$pid" "target/uesimtun0 not ready; measurement skipped"
            exit 0
        fi

        [[ $DO_PING -eq 1 ]] && run_ping "$pid"
        if [[ $DO_IPERF -eq 1 ]] && ! run_iperf "$pid"; then
            echo "# pair $pid: failed to start iperf" > "$NETLOGS_DIR/ue-${pid}-iperf.log"
        fi

        touch "$READY_DIR/ue-${pid}.ready"

        wait
    ) &
done

echo ""
total_pairs=$(wc -w <<< "$PAIR_IDS" | tr -d ' ')
while true; do
    ready_pairs=$(find "$READY_DIR" -name 'ue-*.ready' 2>/dev/null | wc -l | tr -d ' ')
    [[ "$ready_pairs" -ge "$total_pairs" ]] && break
    sleep 1
done
touch "$NETLOGS_DIR/ready"

echo "Measurements running. Send SIGTERM to stop."
echo "Logs: $NETLOGS_DIR/"

# Block on `wait` rather than `sleep`: bash defers trap handlers until the
# current foreground command returns, so a synchronous `sleep 3600` would
# swallow SIGTERM for up to an hour. `wait` is interruptible by signal —
# SIGTERM fires the trap immediately, runs cleanup(), and exits.
wait
