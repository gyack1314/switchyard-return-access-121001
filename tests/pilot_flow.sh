#!/usr/bin/env bash
# Exercises the real pilot_portal fixture endpoint together with permit_tool selection.
set -euo pipefail

PILOT_PORTAL="$1"
PERMIT_TOOL="$2"
DATA_DIR="$3"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT
PORTAL_STATE="$TMP_DIR/pilot-portal.state"
SELECTION="$TMP_DIR/selection.json"

"$PILOT_PORTAL" "$PORTAL_STATE" fixture-prepare qa9-test-b \
    "$DATA_DIR/selectable-pilot-raw.csv" series-p >/dev/null

"$PERMIT_TOOL" pilot-select \
    --window "$DATA_DIR/selectable-pilot-window.json" \
    --now 145.5 --deadline 148.4 --json "$SELECTION" --quiet >/dev/null

python3 -I - "$SELECTION" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as handle:
    report = json.load(handle)
assert report["ok"] is True
assert report["selected_site"] == "fenced-outer", report.get("selected_site")
chosen = next(c for c in report["candidates"] if c["site"] == "fenced-outer")
assert chosen["eligible"] is True
assert chosen["discrimination_v"] > 0.7
PY

"$PILOT_PORTAL" "$PORTAL_STATE" arm qa9-test-b fenced-outer >"$TMP_DIR/arm.out"
grep -q 'armed=fenced-outer' "$TMP_DIR/arm.out"

"$PILOT_PORTAL" "$PORTAL_STATE" sample qa9-test-b fenced-outer 148.4 \
    >"$TMP_DIR/sample.out"
grep -q '^qa9-test-b,fenced-outer,147,148,7\.525,' "$TMP_DIR/sample.out"

echo "pilot endpoint flow acceptance passed"
