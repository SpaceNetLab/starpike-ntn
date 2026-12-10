#!/bin/bash
set -euo pipefail

CONFIG="${TOPOLOGY_CONFIG:-/topology/config.yaml}"
test -r "$CONFIG"
exec /UERANSIM/build/nr-gnb -c "$CONFIG"
