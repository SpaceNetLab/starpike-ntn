#!/usr/bin/env bash
# Dual veth + tc/netem setup for OAI NTN testbed
#
# Link 1 (UE <-> gNB):   veth_gnb / veth_ue    via ns_ue namespace
# Link 2 (gNB <-> Core): veth_core / veth_core_br  via Docker bridge port
#
# gNB runs on host namespace, sits between both links.
set -euo pipefail

# === Link 1: UE <-> gNB (rfsimulator) ===
NS="ns_ue"
VETH_GNB="veth_gnb"
VETH_UE="veth_ue"
GNB_IP="10.0.0.1/24"
UE_IP="10.0.0.2/24"
RADIO_DELAY_MS="20"  # baseline LEO one-way delay

# === Link 2: gNB <-> Core (NGAP/GTP-U) ===
DOCKER_BR=$(docker network inspect docker_open5gs_default --format 'br-{{slice .Id 0 12}}')
VETH_CORE="veth_core"
VETH_CORE_BR="veth_core_br"
CORE_IP="172.22.0.50/24"
CORE_DELAY_MS="5"  # baseline core link delay

echo "============================================"
echo " Link 1: UE <-> gNB (rfsimulator)"
echo "============================================"

echo "[1/4] Creating namespace: $NS"
ip netns add "$NS"

echo "[2/4] Creating veth pair: $VETH_GNB <-> $VETH_UE"
ip link add "$VETH_GNB" type veth peer name "$VETH_UE"
ip link set "$VETH_UE" netns "$NS"

echo "[3/4] Assigning IPs and bringing interfaces up"
ip addr add "$GNB_IP" dev "$VETH_GNB"
ip link set "$VETH_GNB" up
ip netns exec "$NS" ip addr add "$UE_IP" dev "$VETH_UE"
ip netns exec "$NS" ip link set "$VETH_UE" up
ip netns exec "$NS" ip link set lo up

echo "[4/4] tc/netem #1: ${RADIO_DELAY_MS}ms on $VETH_GNB"
tc qdisc add dev "$VETH_GNB" root netem delay "${RADIO_DELAY_MS}ms"

echo ""
echo "============================================"
echo " Link 2: gNB <-> Core (NGAP/GTP-U)"
echo "============================================"

echo "[1/4] Docker bridge: $DOCKER_BR"

echo "[2/4] Creating veth pair: $VETH_CORE <-> $VETH_CORE_BR"
ip link add "$VETH_CORE" type veth peer name "$VETH_CORE_BR"

echo "[3/6] Attaching $VETH_CORE_BR to $DOCKER_BR (L2 bridge port)"
ip link set "$VETH_CORE_BR" master "$DOCKER_BR"
ip link set "$VETH_CORE_BR" up
ip addr add "$CORE_IP" dev "$VETH_CORE"
ip link set "$VETH_CORE" up

echo "[4/6] Disabling bridge-nf-call-iptables (prevent Docker/nftables from dropping bridged traffic)"
sysctl -w net.bridge.bridge-nf-call-iptables=0 > /dev/null

echo "[5/6] Source-based routing: force 172.22.0.50 traffic through $VETH_CORE"
ip rule add from 172.22.0.50 table 100
ip route add 172.22.0.0/24 dev "$VETH_CORE" table 100

echo "[6/6] tc/netem #2: ${CORE_DELAY_MS}ms on $VETH_CORE"
tc qdisc add dev "$VETH_CORE" root netem delay "${CORE_DELAY_MS}ms"

echo ""
echo "============================================"
echo " Setup complete"
echo "============================================"
echo ""
echo "  Link 1 (radio):  $VETH_GNB (10.0.0.1) <-> $VETH_UE (10.0.0.2 in $NS)"
echo "  tc/netem #1:      ${RADIO_DELAY_MS}ms on $VETH_GNB"
echo ""
echo "  Link 2 (core):   $VETH_CORE (172.22.0.50) <-> $VETH_CORE_BR (on $DOCKER_BR)"
echo "  tc/netem #2:      ${CORE_DELAY_MS}ms on $VETH_CORE"
echo ""
echo "Verify:"
echo "  sudo ip netns exec $NS ping -c 2 10.0.0.1        # Link 1"
echo "  ping -I 172.22.0.50 -c 2 172.22.0.10             # Link 2"
echo ""
echo "Check netem:"
echo "  tc qdisc show dev $VETH_GNB"
echo "  tc qdisc show dev $VETH_CORE"
