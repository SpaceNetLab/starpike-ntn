#!/usr/bin/env bash
# Deregister UE subscribers from Open5GS MongoDB.
#
# Usage:
#   deregister-subscribers.sh --imsi <IMSI>          # single IMSI
#   deregister-subscribers.sh --file <pair_imsis.json> # all IMSIs in file
set -euo pipefail

MONGO_CONTAINER="mongo"
DB_NAME="open5gs"

red()   { echo -e "\033[0;31m$*\033[0m"; }
green() { echo -e "\033[0;32m$*\033[0m"; }

delete_imsi() {
    local imsi="$1"
    docker exec "$MONGO_CONTAINER" mongosh --quiet "$DB_NAME" --eval \
        "db.subscribers.deleteOne({ 'imsi': '$imsi' })" 2>/dev/null \
        && echo "  IMSI=$imsi deregistered." \
        || red "  WARNING: failed to deregister IMSI=$imsi"
}

delete_all() {
    echo "Purging ALL subscribers from MongoDB..."
    local result
    result=$(docker exec "$MONGO_CONTAINER" mongosh --quiet "$DB_NAME" --eval \
        "db.subscribers.deleteMany({})" 2>/dev/null) \
        && green "  $result" \
        || red "  WARNING: failed to purge subscribers"
}

case "${1:-}" in
    --imsi)
        imsi="${2:?Usage: deregister-subscribers.sh --imsi <IMSI>}"
        delete_imsi "$imsi"
        ;;
    --file)
        file="${2:?Usage: deregister-subscribers.sh --file <pair_imsis.json>}"
        if [ ! -f "$file" ]; then
            red "ERROR: $file not found."
            exit 1
        fi
        echo "Deregistering all subscribers from MongoDB..."
        imsis=$("${PYTHON_BIN:-python3}" -c "
import json
with open('$file') as f:
    d = json.load(f)
for imsi in d.values():
    print(imsi)
")
        for imsi in $imsis; do
            delete_imsi "$imsi"
        done
        green "All subscribers deregistered."
        ;;
    --all)
        delete_all
        ;;
    *)
        echo "Usage:"
        echo "  $0 --imsi <IMSI>"
        echo "  $0 --file <pair_imsis.json>"
        echo "  $0 --all"
        exit 1
        ;;
esac
