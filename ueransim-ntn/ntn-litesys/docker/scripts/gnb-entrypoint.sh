#!/bin/bash
set -euo pipefail

CFG=/UERANSIM/config/gnb.yaml
mkdir -p /UERANSIM/config
cp /configs/gnb.yaml "$CFG"

NCI="${NCI:-0x000000010}"

sed -i "s|MCC|${MCC}|g"         "$CFG"
sed -i "s|MNC|${MNC}|g"         "$CFG"
sed -i "s|TAC|${TAC}|g"         "$CFG"
sed -i "s|NCI|${NCI}|g"         "$CFG"
sed -i "s|GNB_IP|${GNB_IP}|g"   "$CFG"
sed -i "s|AMF_IP|${AMF_IP}|g"   "$CFG"

if [ -n "${NTN_MODE:-}" ]; then
    NTN_TRACE_FILE="${NTN_TRACE_FILE:-/opt/ntn/trace.csv}"
    NTN_START_UNIX_MS="${NTN_START_UNIX_MS:?NTN_START_UNIX_MS required when NTN_MODE set}"
    NTN_UE_X="${NTN_UE_X:-0.0}"
    NTN_UE_Y="${NTN_UE_Y:-0.0}"
    NTN_UE_Z="${NTN_UE_Z:-6377900.0}"
    NTN_CARRIER_HZ="${NTN_CARRIER_HZ:-2.0e9}"
    NTN_TA_MODE="${NTN_TA_MODE:-precompensate}"
    NTN_TA_REFRESH_MS="${NTN_TA_REFRESH_MS:-1000}"

    {
        echo ""
        echo "ntn:"
        echo "  mode: ${NTN_MODE}"
        echo "  trace:"
        echo "    file: ${NTN_TRACE_FILE}"
        echo "    startUnixMs: ${NTN_START_UNIX_MS}"
        echo "  uePosition: { x: ${NTN_UE_X}, y: ${NTN_UE_Y}, z: ${NTN_UE_Z} }"
        if [ "${NTN_MODE}" = "transparent" ]; then
            NTN_GNB_X="${NTN_GNB_X:?NTN_GNB_X required in transparent mode}"
            NTN_GNB_Y="${NTN_GNB_Y:?NTN_GNB_Y required in transparent mode}"
            NTN_GNB_Z="${NTN_GNB_Z:?NTN_GNB_Z required in transparent mode}"
            echo "  gnbPosition: { x: ${NTN_GNB_X}, y: ${NTN_GNB_Y}, z: ${NTN_GNB_Z} }"
        fi
        echo "  carrierHz: ${NTN_CARRIER_HZ}"
        echo "  ta:"
        echo "    mode: ${NTN_TA_MODE}"
        echo "    refreshIntervalMs: ${NTN_TA_REFRESH_MS}"
    } >> "$CFG"
fi

echo "===== gNB Config ====="
cat "$CFG"
echo "======================"

cd /UERANSIM/build
exec ./nr-gnb -c "$CFG"
