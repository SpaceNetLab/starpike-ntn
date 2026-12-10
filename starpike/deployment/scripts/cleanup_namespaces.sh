#!/usr/bin/env bash
# Teardown dual veth pairs, namespace, and tc/netem
set -euo pipefail

echo "[1/4] Removing tc/netem from veth_gnb"
tc qdisc del dev veth_gnb root 2>/dev/null || true

echo "[2/5] Removing tc/netem from veth_core"
tc qdisc del dev veth_core root 2>/dev/null || true

echo "[3/5] Removing source-based routing rule"
ip rule del from 172.22.0.50 table 100 2>/dev/null || true
ip route del 172.22.0.0/24 dev veth_core table 100 2>/dev/null || true

echo "[4/5] Deleting veth_core pair"
ip link del veth_core 2>/dev/null || true

echo "[5/5] Deleting namespace ns_ue (also removes veth_gnb/veth_ue pair)"
ip netns del ns_ue 2>/dev/null || true

echo "=== Cleanup complete ==="
