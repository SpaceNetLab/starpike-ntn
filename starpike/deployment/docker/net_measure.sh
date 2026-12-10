#!/usr/bin/env bash
# net_measure.sh — Network-layer measurement for NTN UE-gNB pairs.
#
# Runs ping + iperf3 (DL) through oaitun_ue1 on each UE, measuring
# the real NTN simulated radio link (not just Docker networking).
#
# Prerequisites:
#   1. Testbed running: launch.sh up
#   2. Routing configured: set_node.sh
#
# Usage: net_measure.sh [-p] [-i]
#   -p      Run ping only
#   -i      Run iperf3 only
#   -p -i   Run both
#   none    Error
#   Outputs to docker/netlogs/ue-{id}-ping.log and ue-{id}-iperf.log
#
# To stop: send SIGTERM (the script cleans up all child processes).

set -euo pipefail

# ---- Parse flags ----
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
# At least one of -p / -i is required
if [[ $DO_PING -eq 0 && $DO_IPERF -eq 0 ]]; then
    echo "ERROR: must specify at least -p (ping) or -i (iperf)." >&2
    echo "Usage: net_measure.sh [-p] [-i]" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
NETLOGS_DIR="$SCRIPT_DIR/netlogs"
SCENARIO="${SCENARIO:-$SCRIPT_DIR/scenarios/scenario-regen-5pair.yaml}"

TARGET_CONTAINER_NAME="satrinity-iperf-server"
TARGET_IP="172.22.0.40"
TARGET_IMAGE="satrinity-nrue:latest"
DOCKER_NETWORK="docker_open5gs_default"

ATTACH_TIMEOUT=180   # seconds to wait for oaitun_ue1

# ----------- HELPERS -----------

get_pair_ids() {
    "${PYTHON_BIN:-python3}" -c "
import yaml
with open('$SCENARIO') as f:
    sc = yaml.safe_load(f)
print(' '.join(str(p['id']) for p in sc['pairs']))
"
}

# Start a container at TARGET_IP that responds to ping (always needed)
# and runs iperf3 daemons when iperf mode is active.
start_target_container() {
    echo "--- Starting target container ($TARGET_IP) ---"
    docker rm -f "$TARGET_CONTAINER_NAME" 2>/dev/null || true

    local cmd="#!/bin/bash\n"
    if [[ $DO_IPERF -eq 1 ]]; then
        for pid in $PAIR_IDS; do
            local port=$((5200 + pid))
            cmd+="iperf3 -s -p $port -D\n"
        done
    fi
    cmd+="sleep infinity"

    docker run -d --name "$TARGET_CONTAINER_NAME" \
        --network "$DOCKER_NETWORK" \
        --ip "$TARGET_IP" \
        --entrypoint bash \
        "$TARGET_IMAGE" \
        -c "$(echo -e "$cmd")"

    echo "[ok] target container running at $TARGET_IP"
}

# Wait for oaitun_ue1 to appear, set default route, and verify
# end-to-end connectivity by pinging TARGET_IP.
# Returns non-zero if the UE cannot be reached in time.
wait_and_verify_ue() {
    local pid=$1
    local container="satrinity-ue-${pid}"

    # Poll for oaitun_ue1
    local waited=0
    while ! docker exec "$container" ip link show oaitun_ue1 &>/dev/null; do
        sleep 2
        waited=$((waited + 2))
        if [ "$waited" -ge "$ATTACH_TIMEOUT" ]; then
            echo "[!!] UE-$pid: oaitun_ue1 not found after ${ATTACH_TIMEOUT}s, skipping"
            return 1
        fi
    done

    # Ensure default route via oaitun_ue1
    if ! docker exec "$container" ip route show default | grep -q "oaitun_ue1"; then
        docker exec "$container" ip route replace default dev oaitun_ue1
    fi

    # Verify end-to-end connectivity through NTN stack
    local retry=0
    while ! docker exec "$container" ping -c 1 -W 3 -I oaitun_ue1 "$TARGET_IP" &>/dev/null; do
        retry=$((retry + 1))
        if [ "$retry" -ge 15 ]; then
            echo "[!!] UE-$pid: target unreachable after 15 retries, skipping"
            return 1
        fi
        sleep 2
    done

    echo "[ok] UE-$pid: end-to-end connectivity verified"
    return 0
}

# Start continuous ping (1/sec) through oaitun_ue1.
run_ping() {
    local pid=$1
    local container="satrinity-ue-${pid}"

    docker exec "$container" ping -i 1 -I oaitun_ue1 "$TARGET_IP" \
        > "$NETLOGS_DIR/ue-${pid}-ping.log" 2>&1 &
    echo $! >> "$NETLOGS_DIR/measure.pids"
}

# Start iperf3 DL (reverse mode, long duration, 1s intervals).
# --bind-dev forces traffic through oaitun_ue1 (NTN radio stack);
# without it, traffic goes directly via Docker bridge, bypassing OAI.
# NOTE: text mode (no -J) so output flushes per-interval; -J buffers all until done.
run_iperf() {
    local pid=$1
    local container="satrinity-ue-${pid}"
    local port=$((5200 + pid))

    docker exec "$container" iperf3 \
        -c "$TARGET_IP" -p "$port" \
        -R -t 3600 -i 1 --forceflush \
        --window 512K --bind-dev oaitun_ue1 \
        > "$NETLOGS_DIR/ue-${pid}-iperf.log" 2>&1 &
    echo $! >> "$NETLOGS_DIR/measure.pids"
}

cleanup() {
    echo ""
    echo "=== Stopping network measurements ==="

    # Kill host-side docker exec processes
    if [ -f "$NETLOGS_DIR/measure.pids" ]; then
        while read -r pid; do
            kill "$pid" 2>/dev/null || true
        done < "$NETLOGS_DIR/measure.pids"
        rm -f "$NETLOGS_DIR/measure.pids"
    fi

    # Kill container-side ping/iperf3 processes (they may survive docker exec kill)
    for pid in $PAIR_IDS; do
        container="satrinity-ue-${pid}"
        if docker inspect "$container" &>/dev/null; then
            [[ $DO_PING -eq 1 ]]  && docker exec "$container" pkill -f "ping.*oaitun_ue1" 2>/dev/null || true
            [[ $DO_IPERF -eq 1 ]] && docker exec "$container" pkill -f "iperf3.*bind-dev" 2>/dev/null || true
        fi
    done

    # Stop target container
    docker rm -f "$TARGET_CONTAINER_NAME" 2>/dev/null || true

    echo "Cleanup done."
}

trap cleanup EXIT SIGTERM SIGINT

# ----------- MAIN -----------

MODE=""
[[ $DO_PING -eq 1 ]]  && MODE+="ping "
[[ $DO_IPERF -eq 1 ]] && MODE+="iperf "
echo "=== STARPIKE Network-Layer Measurement [${MODE% }] ==="
echo "Scenario: $SCENARIO"
echo "Outputs:  $NETLOGS_DIR/"

# 1. Prepare output directory
rm -rf "$NETLOGS_DIR"
mkdir -p "$NETLOGS_DIR"

# 2. Get pair IDs from scenario
PAIR_IDS=$(get_pair_ids)
echo "Pairs: $PAIR_IDS"

# 3. Start target container (always — needed as ping target + iperf server)
echo ""
start_target_container

# 4. Wait for UEs to attach and start measurements
echo ""
echo "--- Waiting for UE attachment (timeout: ${ATTACH_TIMEOUT}s) ---"

> "$NETLOGS_DIR/measure.pids"

for pid in $PAIR_IDS; do
    (
        if ! wait_and_verify_ue "$pid"; then
            exit 0
        fi

        [[ $DO_PING -eq 1 ]]  && run_ping "$pid"
        [[ $DO_IPERF -eq 1 ]] && run_iperf "$pid"

        # Keep subshell alive while docker exec processes run
        wait
    ) &
done

echo ""
echo "Measurements running. Send SIGTERM to stop."
echo "Logs: $NETLOGS_DIR/"

# Wait for all background subshells
wait
