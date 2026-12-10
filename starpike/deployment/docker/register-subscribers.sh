#!/usr/bin/env bash
# Register NTN UE subscribers in Open5GS MongoDB.
# Reads IMSI list and UICC credentials from the scenario YAML — no hardcoded values.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SCENARIO="${1:-$SCRIPT_DIR/scenarios/scenario-regen-5pair.yaml}"
MONGO_CONTAINER="mongo"
DB_NAME="open5gs"

# Parse scenario YAML for UICC credentials and IMSI list
eval "$("${PYTHON_BIN:-python3}" -c "
import yaml, sys
with open('$SCENARIO') as f:
    sc = yaml.safe_load(f)
uicc = sc['uicc']
print(f'KEY=\"{uicc[\"key\"]}\"')
print(f'OPC=\"{uicc[\"opc\"]}\"')
print(f'AMF_VALUE=\"{uicc[\"amf\"]}\"')
imsis = ' '.join(p['imsi'] for p in sc['pairs'])
print(f'IMSIS=({imsis})')
")"

echo "Registering ${#IMSIS[@]} subscribers in Open5GS MongoDB..."
echo "  (scenario: $SCENARIO)"

# UPSERT: UPdate & inSERT
# if IMSI not exist -> inSERT
# else -> UPdate with newer
for IMSI in "${IMSIS[@]}"; do
    echo -n "  IMSI=$IMSI ... "
    docker exec "$MONGO_CONTAINER" mongosh --quiet "$DB_NAME" --eval "
        db.subscribers.updateOne(
            { 'imsi': '$IMSI' },
            { \$set: {
                'imsi': '$IMSI',
                'security': {
                    'k': '$KEY',
                    'amf': '$AMF_VALUE',
                    'op': null,
                    'opc': '$OPC'
                },
                'ambr': {
                    'downlink': { 'value': 1, 'unit': 3 },
                    'uplink':   { 'value': 1, 'unit': 3 }
                },
                'slice': [{
                    'sst': 1,
                    'default_indicator': true,
                    'session': [{
                        'name': 'internet',
                        'type': 3,
                        'ambr': {
                            'downlink': { 'value': 1, 'unit': 3 },
                            'uplink':   { 'value': 1, 'unit': 3 }
                        },
                        'qos': {
                            'index': 9,
                            'arp': {
                                'priority_level': 8,
                                'pre_emption_capability': 1,
                                'pre_emption_vulnerability': 1
                            }
                        }
                    }]
                }],
                'schema_version': 1,
                'access_restriction_data': 32
            }},
            { upsert: true }
        );
    " && echo "OK" || echo "FAILED"
done

echo ""
echo "Verification:"
docker exec "$MONGO_CONTAINER" mongosh --quiet "$DB_NAME" --eval \
    "db.subscribers.find({}, {imsi:1, _id:0}).toArray()"
