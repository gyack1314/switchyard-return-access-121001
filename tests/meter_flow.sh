#!/usr/bin/env bash
# Independent meter checkout/return readback and permit-tool identity check.
set -euo pipefail

METER_TOOL="$1"
PERMIT_TOOL="$2"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT
METER_STATE="$TMP_DIR/meter.state"

"$METER_TOOL" "$METER_STATE" checkout qa9-w29-154 C16 154 1 2 moved \
    >"$TMP_DIR/checkout.out"
"$PERMIT_TOOL" meter-status --state "$METER_STATE" \
    --permit qa9-w29-154 --phase C16 >"$TMP_DIR/status-active.json"
python3 -I - "$TMP_DIR/status-active.json" <<'PY'
import json, sys
r = json.load(open(sys.argv[1], encoding="utf-8"))
assert r["ok"] and r["status"] == "in-use" and r["occupation_active"] is True
assert r["identity_ok"] is True and r["permit_matches"] and r["phase_matches"]
PY

# A lost reply still has a real device/desk state transition; the tool reads the
# durable state rather than treating the timeout as release.
LOST_STATE="$TMP_DIR/meter-lost.state"
set +e
"$METER_TOOL" "$LOST_STATE" checkout qa9-w29-lost D14 154 1 2 moved-no-reply \
    >"$TMP_DIR/lost.out" 2>"$TMP_DIR/lost.err"
LOST_RC=$?
set -e
test "$LOST_RC" -eq 75
"$PERMIT_TOOL" meter-status --state "$LOST_STATE" --permit qa9-w29-lost --phase D14 \
    >"$TMP_DIR/status-lost.json"
python3 -I - "$TMP_DIR/status-lost.json" <<'PY'
import json, sys
r = json.load(open(sys.argv[1], encoding="utf-8"))
assert r["status"] == "in-use" and r["occupation_active"] is True
assert r["identity_ok"] is True
PY

"$METER_TOOL" "$METER_STATE" return qa9-w29-154 C16 204.5 2 3 moved \
    >"$TMP_DIR/return.out"
"$PERMIT_TOOL" meter-status --state "$METER_STATE" \
    --permit qa9-w29-154 --phase C16 >"$TMP_DIR/status-returned.json"
python3 -I - "$TMP_DIR/status-returned.json" <<'PY'
import json, sys
r = json.load(open(sys.argv[1], encoding="utf-8"))
assert r["status"] == "at-desk" and r["occupation_active"] is False
assert r["identity_ok"] is True
PY

echo "meter readback flow acceptance passed"
