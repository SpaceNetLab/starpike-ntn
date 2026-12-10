#!/usr/bin/env bash
# Build the unified STARPIKE OAI images used by both Native and LITE modes.
# Produces:
#   ran-build-watcher:latest        (compiled nr-softmodem/nr-uesoftmodem, ENABLE_WATCHER=ON)
#   satrinity-gnb-watcher:latest     (gNB runtime)
#   satrinity-nrue-watcher:latest    (UE runtime)
# ENABLE_WATCHER is env-gated at runtime, so these images run BOTH the native
# baseline (no WATCHER_* env) and the LITE config (WATCHER_* env set).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_ROOT="$(cd "$SCRIPT_DIR/../../.." && pwd)"
OAI_DIR="$PROJECT_ROOT/starpike/openairinterface5g"

[ -d "$OAI_DIR/watcher" ] || { echo "ERROR: watcher source not found at $OAI_DIR/watcher"; exit 1; }
echo "Watcher source tree: $OAI_DIR"

# Stage 0: ran-base (reuse if present; framework-agnostic deps only).
if ! docker image inspect ran-base:latest >/dev/null 2>&1; then
    echo "=== Stage 0/3: ran-base ==="
    docker build --target ran-base \
        -f "$OAI_DIR/docker/Dockerfile.base.ubuntu" \
        -t ran-base:latest "$OAI_DIR"
else
    echo "=== Stage 0/3: ran-base:latest exists, reusing ==="
fi

echo "=== Stage 1/3: ran-build-watcher (compile, -DENABLE_WATCHER=ON) ==="
docker build \
    -f "$SCRIPT_DIR/Dockerfile.build.watcher" \
    -t ran-build-watcher:latest \
    "$PROJECT_ROOT"

echo "=== Stage 2/3: satrinity-gnb-watcher ==="
docker build \
    --build-arg RAN_BUILD=ran-build-watcher:latest \
    -f "$SCRIPT_DIR/Dockerfile.gnb.satrinity" \
    -t satrinity-gnb-watcher:latest \
    "$OAI_DIR"

echo "=== Stage 3/3: satrinity-nrue-watcher ==="
docker build \
    --build-arg RAN_BUILD=ran-build-watcher:latest \
    -f "$SCRIPT_DIR/Dockerfile.nrue.satrinity" \
    -t satrinity-nrue-watcher:latest \
    "$OAI_DIR"

echo
echo "Watcher images built:"
docker image ls | grep -E 'satrinity-(gnb|nrue)-watcher|ran-build-watcher' || true
