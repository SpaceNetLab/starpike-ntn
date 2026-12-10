#!/bin/bash
set -euo pipefail

CONFIG="${TOPOLOGY_CONFIG:-/topology/config.yaml}"
test -r "$CONFIG"

if [ ! -c /dev/net/tun ]; then
    mkdir -p /dev/net
    mknod /dev/net/tun c 10 200 || true
    chmod 600 /dev/net/tun || true
fi

sleep "${TOPOLOGY_UE_START_DELAY_S:-5}"
exec /UERANSIM/build/nr-ue -c "$CONFIG"
