#!/usr/bin/env bash
# End-to-end ledger flow for permit_tool. It uses only the packaged synthetic data.
set -euo pipefail

PERMIT_TOOL="$1"
DATA_DIR="$2"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT
LEDGER="$TMP_DIR/ledger.json"
STATION="$DATA_DIR/station.json"
SHIFT="$DATA_DIR/shift.json"

assert_json() {
    local file="$1" expression="$2"
    python3 -I - "$file" "$expression" <<'PY'
import json, sys
path, expression = sys.argv[1], sys.argv[2]
with open(path, encoding="utf-8") as handle:
    value = json.load(handle)
if not eval(expression, {"__builtins__": {}}, {"r": value, "len": len, "any": any, "all": all}):
    raise SystemExit(f"assertion failed: {expression} in {path}")
PY
}

"$PERMIT_TOOL" ledger init --state "$LEDGER" --at 0 >/dev/null
"$PERMIT_TOOL" ledger submit-config --state "$LEDGER" --identity QX334/C16 \
    --config C16 --shift "$SHIFT" --at 95 >/dev/null
"$PERMIT_TOOL" ledger confirm-config --state "$LEDGER" --identity QX334/C16 \
    --station "$STATION" --tolerance 1e-5 --at 138 >"$TMP_DIR/confirm.json"
assert_json "$TMP_DIR/confirm.json" "r['ok'] is True and r['data']['status']=='confirmed'"

# W21 is not safe under the conservative C16 evidence envelope used by the tool.
set +e
"$PERMIT_TOOL" ledger issue --state "$LEDGER" --identity QX334/C16 \
    --station "$STATION" --shift "$SHIFT" --crew qa-east \
    --routes W21,W03 --window 140,210 --at 144 --tolerance 1e-5 \
    >"$TMP_DIR/w21-denied.json"
W21_RC=$?
set -e
test "$W21_RC" -eq 4
assert_json "$TMP_DIR/w21-denied.json" "r['ok'] is False and 'W21' in r['error']"

# The independent west ordinary route is electrically acceptable.
"$PERMIT_TOOL" ledger issue --state "$LEDGER" --identity QX334/C16 \
    --station "$STATION" --shift "$SHIFT" --crew qa-west \
    --routes W52 --window 140,238 --at 144 --tolerance 1e-5 \
    --permit-id P-WEST-W52 >"$TMP_DIR/w52.json"
assert_json "$TMP_DIR/w52.json" "r['ok'] is True and r['data']['id']=='P-WEST-W52'"

# qa-east's alternate W35 shares west-stair with the active qa-west W52 lease.
set +e
"$PERMIT_TOOL" ledger issue --state "$LEDGER" --identity QX334/C16 \
    --station "$STATION" --shift "$SHIFT" --crew qa-east \
    --routes W35,W02 --window 144,210 --at 144 --tolerance 1e-5 \
    >"$TMP_DIR/w35-conflict.json"
CONFLICT_RC=$?
set -e
test "$CONFLICT_RC" -eq 4
assert_json "$TMP_DIR/w35-conflict.json" "r['ok'] is False and 'west-stair' in r['error']"

# Actual physical return is the only event that releases the original platform lease.
"$PERMIT_TOOL" ledger return --state "$LEDGER" --permit-id P-WEST-W52 \
    --crew qa-west --identity QX334/C16 --at 238 \
    --evidence crew-physical-presence.csv:paired-accepted:qa-west:238.1 \
    >"$TMP_DIR/w52-returned.json"
assert_json "$TMP_DIR/w52-returned.json" "r['ok'] is True and r['data']['status']=='returned'"

# The sequencing blocker is gone; the alternate can now be issued.
"$PERMIT_TOOL" ledger issue --state "$LEDGER" --identity QX334/C16 \
    --station "$STATION" --shift "$SHIFT" --crew qa-east \
    --routes W35,W02 --window 144,210 --at 239 --tolerance 1e-5 \
    --permit-id P-EAST-W35 >"$TMP_DIR/w35-allowed.json"
assert_json "$TMP_DIR/w35-allowed.json" "r['ok'] is True and r['data']['id']=='P-EAST-W35'"

# A return/query bound to an old configuration identity cannot close the new lease.
set +e
"$PERMIT_TOOL" ledger return --state "$LEDGER" --permit-id P-EAST-W35 \
    --crew qa-east --identity C01/OLD --at 240 \
    >"$TMP_DIR/stale-identity.json"
STALE_RC=$?
set -e
test "$STALE_RC" -eq 8
assert_json "$TMP_DIR/stale-identity.json" "r['ok'] is False and r['exit_code']==8"

"$PERMIT_TOOL" ledger query --state "$LEDGER" --active-only >"$TMP_DIR/active.json"
assert_json "$TMP_DIR/active.json" "len(r['data']['permits'])==1 and r['data']['permits'][0]['id']=='P-EAST-W35'"

"$PERMIT_TOOL" ledger return --state "$LEDGER" --permit-id P-EAST-W35 \
    --crew qa-east --identity QX334/C16 --at 240 \
    --evidence crew-physical-presence.csv:paired-accepted:qa-east:210.1 \
    >"$TMP_DIR/east-returned.json"
assert_json "$TMP_DIR/east-returned.json" "r['data']['status']=='returned'"

echo "ledger flow acceptance passed"
