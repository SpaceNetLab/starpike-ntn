#!/usr/bin/env bash
# Core orchestrator for multi-UE multi-gNB NTN testbed.
#
# Usage: launch.sh {build|generate|register|up|down|status|logs [service]}
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
GENERATED_DIR="$SCRIPT_DIR/generated"
COMPOSE_FILE="$GENERATED_DIR/docker-compose.ntn.yaml"
LOGS_DIR="$SCRIPT_DIR/logs"
SCENARIO="${SCENARIO:-$SCRIPT_DIR/scenarios/scenario-regen-5pair.yaml}"

# ----------- HELPERS -----------
red()   { echo -e "\033[0;31m$*\033[0m"; }
green() { echo -e "\033[0;32m$*\033[0m"; }

usage() {
    echo "STARPIKE multi-pair OAI testbed"
    echo ""
    echo "Usage: $0 <command>"
    echo ""
    echo "Commands:"
    echo "  build       Build unified STARPIKE gNB and nrUE Docker images (~30min)"
    echo "  generate    Generate per-pair configs + docker-compose from scenario YAML"
    echo "  register    Register UE subscribers in Open5GS MongoDB"
    echo "  up          Start all gNB-UE pairs (auto-generates + registers if needed)"
    echo "  down        Stop and remove all gNB-UE containers"
    echo "  stop-pair N Stop a single gNB-UE pair by ID"
    echo "  status      Show container status"
    echo "  logs [svc]  Follow logs (all services, or specific service e.g. gnb-1)"
    echo ""
    echo "Environment:"
    echo "  SCENARIO    Path to scenario YAML (default: scenarios/scenario-regen-5pair.yaml)"
    echo "              Example: SCENARIO=starpike/deployment/docker/scenarios/my-10pair.yaml starpike/deployment/docker/launch.sh up"
    exit 1
}

ensure_bridge_netfilter_off() {
    echo "Disabling bridge-nf-call-iptables..."
    sudo sysctl -w net.bridge.bridge-nf-call-iptables=0  > /dev/null 2>&1 || true
    sudo sysctl -w net.bridge.bridge-nf-call-ip6tables=0 > /dev/null 2>&1 || true
}

check_5gc_running() {
    if ! docker ps --format '{{.Names}}' | grep -q '^amf$'; then
        red "ERROR: Open5GS 5GC does not appear to be running (amf container not found)."
        echo "Start it first:"
        echo "  cd $PROJECT_ROOT/starpike/open5gs-docker && docker compose -f sa-deploy.yaml up -d"
        exit 1
    fi
    green "Open5GS 5GC is running."
}

# ----------- COMMANDS -----------
cmd_build() {
    ensure_bridge_netfilter_off
    bash "$SCRIPT_DIR/build-watcher-images.sh"
}

cmd_generate() {
    echo "Generating configs from scenario: $SCENARIO"
    "${PYTHON_BIN:-python3}" "$SCRIPT_DIR/generate-configs.py" --scenario "$SCENARIO"
    echo ""
    green "Generated files in $GENERATED_DIR/"
}

cmd_register() {
    check_5gc_running
    bash "$SCRIPT_DIR/register-subscribers.sh" "$SCENARIO"
}

# NOTE(bxhu): Core
cmd_up() {
    ensure_bridge_netfilter_off
    check_5gc_running

    # Purge ALL stale subscribers before regenerating configs
    # (must happen before cmd_generate which overwrites pair_imsis.json)
    bash "$SCRIPT_DIR/deregister-subscribers.sh" --all

    # Always regenerate compose file
    cmd_generate

    # Auto-register 5GC subscribers
    cmd_register

    echo ""
    echo "Starting all gNB-UE pairs..."
    docker compose -f "$COMPOSE_FILE" up -d

    # Log capture for every pair
    mkdir -p "$LOGS_DIR"
    local pair_ids
    pair_ids=$("${PYTHON_BIN:-python3}" -c "
import yaml
with open('$SCENARIO') as f:
    sc = yaml.safe_load(f)
print(' '.join(str(p['id']) for p in sc['pairs']))
")
    echo ""
    echo "Capturing logs to $LOGS_DIR/"
    for pid in $pair_ids; do
        docker logs --timestamps -f "satrinity-gnb-${pid}" > "$LOGS_DIR/gnb-${pid}.log" 2>&1 &
        docker logs --timestamps -f "satrinity-ue-${pid}"  > "$LOGS_DIR/ue-${pid}.log"  2>&1 &
        echo "  pair $pid: gnb-${pid}.log  ue-${pid}.log"
    done
    # Watchdog: auto-stop pairs at end_time
    echo ""
    echo "Starting virtual-time watchdog for auto-stop..."
    bash "$SCRIPT_DIR/watchdog.sh" &
    disown

    echo ""
    green "All services started. Use '$0 status' to check."
    echo "Logs: $LOGS_DIR/"
}

# NOTE(bxhu): Destructor
cmd_down() {
    # Kill watchdog if running
    if [ -f "$GENERATED_DIR/watchdog.pid" ]; then
        local wpid
        wpid=$(cat "$GENERATED_DIR/watchdog.pid")
        if kill -0 "$wpid" 2>/dev/null; then
            echo "Stopping watchdog (PID $wpid)..."
            kill -- -"$wpid" 2>/dev/null || kill "$wpid" 2>/dev/null || true
        fi
        rm -f "$GENERATED_DIR/watchdog.pid"
    fi

    # Deregister ALL subscribers from 5GC MongoDB
    bash "$SCRIPT_DIR/deregister-subscribers.sh" --all

    # Kill iperf3 server if running (from net_measure.sh)
    docker rm -f satrinity-iperf-server 2>/dev/null || true

    # Kill containers and their volumes
    if [ -f "$COMPOSE_FILE" ]; then
        docker compose -f "$COMPOSE_FILE" down -v
        echo "Pruning stopped container logs..."
        docker container prune -f > /dev/null 2>&1 || true
        green "Containers stopped and logs cleaned."
    else
        red "No compose file found at $COMPOSE_FILE"
    fi
}

# NOTE(bxhu): Pair-level cleaner, for testing
cmd_stop_pair() {
    local pid="${1:?Usage: launch.sh stop-pair <pair-id>}"
    echo "Stopping pair $pid..."
    docker stop "satrinity-ue-${pid}" "satrinity-gnb-${pid}"
    green "Pair $pid stopped."
}

cmd_status() {
    if [ -f "$COMPOSE_FILE" ]; then
        # Priority: compose file comes first
        docker compose -f "$COMPOSE_FILE" ps
    else
        # Fallback: show any satrinity containers
        docker ps --format "table {{.Names}}\t{{.Status}}\t{{.Ports}}" | \
            grep -E "satrinity|NAMES" || echo "No satrinity containers running."
    fi
}

# NOTE(bxhu): Pair-level logging monitor
cmd_logs() {
    local service="${1:-}"
    if [ ! -f "$COMPOSE_FILE" ]; then
        red "No compose file found."
        exit 1
    fi
    if [ -n "$service" ]; then
        docker compose -f "$COMPOSE_FILE" logs -f "$service"
    else
        docker compose -f "$COMPOSE_FILE" logs -f --tail=50
    fi
}

# ----------- MAIN -----------
case "${1:-}" in
    build)    cmd_build ;;
    generate) cmd_generate ;;
    register) cmd_register ;;
    up)       cmd_up ;;
    down)      cmd_down ;;
    stop-pair) cmd_stop_pair "${2:-}" ;;
    status)    cmd_status ;;
    logs)     cmd_logs "${2:-}" ;;
    *)        usage ;;
esac
