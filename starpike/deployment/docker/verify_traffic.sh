#!/usr/bin/env bash
# verify_traffic.sh — Test E2E connectivity from each UE to 8.8.8.8
#
# Sends 3 pings from each running satrinity-ue-* container through oaitun_ue1.
# Expected RTT ~120-250ms (NTN propagation delay).

set -euo pipefail

TARGET="${1:-8.8.8.8}"
COUNT=3
TIMEOUT=10

echo "=== E2E Traffic Verification (target: $TARGET) ==="
echo ""

pass=0
fail=0

for cid in $(docker ps --filter "name=satrinity-ue-" --format "{{.Names}}" | sort); do
    printf "%-20s " "$cid:"

    # Check oaitun_ue1 exists
    if ! docker exec "$cid" ip link show oaitun_ue1 &>/dev/null; then
        echo "SKIP (no oaitun_ue1 — UE not attached)"
        ((fail++)) || true
        continue
    fi

    # Check default route
    if ! docker exec "$cid" ip route show default | grep -q "oaitun_ue1"; then
        echo "SKIP (no default route — run set_node.sh first)"
        ((fail++)) || true
        continue
    fi

    # Ping through the tunnel
    if output=$(docker exec "$cid" ping -c "$COUNT" -W "$TIMEOUT" -I oaitun_ue1 "$TARGET" 2>&1); then
        # Extract summary line (e.g., "rtt min/avg/max/mdev = 127.3/189.5/252.1/52.3 ms")
        rtt=$(echo "$output" | grep -oP 'rtt [^=]+= \K[^\s]+' || echo "?")
        echo "PASS (rtt min/avg/max/mdev = $rtt ms)"
        ((pass++)) || true
    else
        echo "FAIL"
        ((fail++)) || true
    fi
done

echo ""
echo "Results: $pass passed, $fail failed (out of $((pass + fail)) UEs)"
exit $((fail > 0 ? 1 : 0))
