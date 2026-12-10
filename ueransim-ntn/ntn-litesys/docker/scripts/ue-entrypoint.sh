#!/bin/bash
set -euo pipefail

# Ensure /dev/net/tun exists for the UE TUN interface
if [ ! -c /dev/net/tun ]; then
    mkdir -p /dev/net
    mknod /dev/net/tun c 10 200 || true
    chmod 600 /dev/net/tun || true
fi

# Give gNB time to complete NG Setup with AMF
echo "[ue-entrypoint] waiting 5s for gNB to register with AMF..."
sleep 5

CFG=/UERANSIM/config/ue.yaml
mkdir -p /UERANSIM/config
cp /configs/ue.yaml "$CFG"

# Order matters: replace longer keys first so we don't mangle IMEISV/IMEI etc.
sed -i "s|UE_IMEISV|${UE_IMEISV}|g" "$CFG"
sed -i "s|UE_IMEI|${UE_IMEI}|g"     "$CFG"
sed -i "s|UE_IMSI|${UE_IMSI}|g"     "$CFG"
sed -i "s|UE_KI|${UE_KI}|g"         "$CFG"
sed -i "s|UE_OP|${UE_OP}|g"         "$CFG"
sed -i "s|UE_AMF|${UE_AMF}|g"       "$CFG"
sed -i "s|MCC|${MCC}|g"             "$CFG"
sed -i "s|MNC|${MNC}|g"             "$CFG"
sed -i "s|GNB_IP|${GNB_IP}|g"       "$CFG"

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

    # Lightweight NTN signaling FSM (RACH/RRC/NAS).
    # Default: enabled whenever NTN_MODE is set. Override per scenario via
    # `signaling.enabled: false` in the scenario yaml.
    NTN_SIG_ENABLED="${NTN_SIG_ENABLED:-true}"
    {
        echo "  signaling:"
        echo "    enabled: ${NTN_SIG_ENABLED}"
        # All numeric fields are optional; absent => SignalingConfig defaults.
        for VAR in PREAMBLE_TRANS_MAX RA_RESPONSE_WINDOW_MS MSG3_WINDOW_MS \
                   CR_WINDOW_MS RAR_RX_THRESHOLD_DBM POWER_RAMPING_STEP_DB \
                   PROP_DELAY_WINDOW_SLACK_MS \
                   T300_MS T310_MS N310 N311 \
                   QOUT_THRESHOLD_DBM QIN_THRESHOLD_DBM \
                   SIB19_PERIOD_MS T430_MS RECONFIG_PERIOD_MS \
                   T3510_MS T3516_MS AUTH_REQUEST_DELAY_MS \
                   PDU_SESSION_DELAY_MS TIMER_SCALE_PER_PROP_MS \
                   BW_HZ NF_DB TX_POWER_DBM CSI_PERIOD_MS \
                   QOUT_RSRP_DBM QIN_RSRP_DBM DEFAULT_MCS \
                   RAR_SNR_THRESHOLD_DB SIGMA_TA_NS \
                   HARQ_PROCESSES HARQ_RTT_MS MAX_RETX \
                   TA_CE_PERIOD_MS SIGMA_TA_ESTIMATE_US \
                   CHO_HYS_DB CHO_OFF_DB CHO_TTT_MS \
                   RLC_LOG_PERIOD_MS; do
            ENV_NAME="NTN_SIG_${VAR}"
            VAL="${!ENV_NAME:-}"
            if [ -n "${VAL}" ]; then
                # YAML key uses lowercase form matching SignalingConfig
                # parser in ntn_config.cpp.
                YAML_KEY=$(echo "${VAR}" | tr '[:upper:]' '[:lower:]')
                echo "    ${YAML_KEY}: ${VAL}"
            fi
        done
    } >> "$CFG"
fi

echo "===== UE Config ====="
cat "$CFG"
echo "====================="

cd /UERANSIM/build
exec ./nr-ue -c "$CFG"
