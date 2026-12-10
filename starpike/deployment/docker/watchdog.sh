#!/usr/bin/env bash
# watchdog.sh — Per-pair auto-stop based on virtual time from gNB logs.
#
# Reads generated/end_times.json.  For each pair with an end_time, streams
# `docker logs -f satrinity-gnb-{id}` and watches for:
#     Satellite orbit: time <T> s
# When T >= end_time, stops ue-{id} and gnb-{id}.
#
# Usage: watchdog.sh   (called by launch.sh after `up`)
#   All pairs are guaranteed to have an end_time; the watchdog will run
#   `docker compose down` automatically once all watchers finish.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
GENERATED_DIR="$SCRIPT_DIR/generated"
COMPOSE_FILE="$GENERATED_DIR/docker-compose.ntn.yaml"
END_TIMES_FILE="$GENERATED_DIR/end_times.json"
if [ ! -f "$END_TIMES_FILE" ]; then
    echo "[watchdog] ERROR: end_times.json not found — should never happen." >&2
    exit 1
fi

# Parse JSON → "id end_time" lines
PAIRS=$("${PYTHON_BIN:-python3}" -c "
import json
with open('$END_TIMES_FILE') as f:
    et = json.load(f)
for pid in et:
    print(f'{pid} {et[pid]}')
")

if [ -z "$PAIRS" ]; then
    echo "[watchdog] No pairs with end_time configured."
    exit 0
fi

# Write our PID so launch.sh can clean up
echo $$ > "$GENERATED_DIR/watchdog.pid"

# One background watcher per pair
while IFS=' ' read -r pid end_time; do
    (
        gnb="satrinity-gnb-${pid}"
        ue="satrinity-ue-${pid}"

        echo "[watchdog] pair $pid: watching $gnb logs for virtual time >= ${end_time}s"

        # Stream gNB logs and look for "Satellite orbit: time <T> s"
        # Watcher and Native modes expose the same virtual-time log format.
        # awk exits 0 once T >= end_time, which breaks the pipe.
        # || true: when awk exits, SIGPIPE kills upstream; pipefail would
        # treat the pipe as failed and set -e would abort before docker stop.
        docker logs -f "$gnb" 2>&1 | \
            grep --line-buffered "Satellite orbit: time" | \
            awk -v et="$end_time" '
                match($0, /time ([0-9.]+) s/, m) {
                    if (m[1]+0 >= et+0) exit 0
                }
            ' || true

        echo "[watchdog] pair $pid: virtual time >= ${end_time}s reached. Stopping..."
        docker stop "$ue" "$gnb" 2>/dev/null || true
        echo "[watchdog] pair $pid: stopped."
    ) &
done <<< "$PAIRS"

wait
rm -f "$GENERATED_DIR/watchdog.pid"
echo "[watchdog] All watched pairs have been stopped."

if [ -f "$COMPOSE_FILE" ]; then
    echo "[watchdog] All pairs finished — deregistering all subscribers..."
    bash "$SCRIPT_DIR/deregister-subscribers.sh" --all

    echo "[watchdog] Tearing down containers..."
    docker compose -f "$COMPOSE_FILE" down -v
    docker container prune -f > /dev/null 2>&1 || true
    echo "[watchdog] Done. All containers removed."
fi
