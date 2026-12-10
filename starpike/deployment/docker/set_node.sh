#!/usr/bin/env bash
# set_node.sh — Set up routing rules for E2E traffic through NTN UEs
#
# Three things are needed:
#   1. Host route:  192.168.100.0/24 via UPF (172.22.0.8)
#   2. Host NAT:    MASQUERADE for 192.168.100.0/24 going to non-Docker interfaces
#   3. Per-UE:      default route via oaitun_ue1 inside each UE container

set -euo pipefail

UPF_IP="172.22.0.8"
UE_SUBNET="192.168.100.0/24"

# Detect the Docker bridge interface for docker_open5gs_default
DOCKER_BR=$(docker network inspect docker_open5gs_default \
    --format '{{ index .Options "com.docker.network.bridge.name" }}' 2>/dev/null || true)
if [[ -z "$DOCKER_BR" || "$DOCKER_BR" == "<no value>" ]]; then
    # fallback: find bridge ID
    DOCKER_BR=$(docker network inspect docker_open5gs_default \
        --format '{{.Id}}' 2>/dev/null | head -c 12)
    DOCKER_BR="br-${DOCKER_BR}"
fi

echo "=== Host routing setup ==="

# 1. Host route to UE subnet via UPF
if ip route show "$UE_SUBNET" | grep -q "$UPF_IP"; then
    echo "[ok] Route $UE_SUBNET via $UPF_IP already exists"
else
    sudo ip route add "$UE_SUBNET" via "$UPF_IP"
    echo "[+]  Added route $UE_SUBNET via $UPF_IP"
fi

# 2. NAT masquerade (skip if rule already exists)
if sudo iptables -t nat -C POSTROUTING -s "$UE_SUBNET" ! -o "$DOCKER_BR" -j MASQUERADE 2>/dev/null; then
    echo "[ok] NAT MASQUERADE rule already exists"
else
    sudo iptables -t nat -A POSTROUTING -s "$UE_SUBNET" ! -o "$DOCKER_BR" -j MASQUERADE
    echo "[+]  Added NAT MASQUERADE for $UE_SUBNET (exclude $DOCKER_BR)"
fi

echo ""
echo "=== Per-UE default route setup ==="

# 3. Add default route via oaitun_ue1 in each running UE container
for cid in $(docker ps --filter "name=satrinity-ue-" --format "{{.Names}}" | sort); do
    # Check if oaitun_ue1 exists
    if ! docker exec "$cid" ip link show oaitun_ue1 &>/dev/null; then
        echo "[!!] $cid: oaitun_ue1 not found (UE may not have attached yet)"
        continue
    fi

    # Check if default route already set
    if docker exec "$cid" ip route show default | grep -q "oaitun_ue1"; then
        echo "[ok] $cid: default route via oaitun_ue1 already exists"
    else
        docker exec "$cid" ip route replace default dev oaitun_ue1
        echo "[+]  $cid: added default route via oaitun_ue1"
    fi
done

echo ""
echo "Done. Run verify_traffic.sh to test E2E connectivity."
