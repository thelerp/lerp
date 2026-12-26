#!/bin/sh
# Offline test suite for core.
set -eu

root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
cd "$root"

sh settings-core/build.sh --test

# Verify settings/schema/{defaults,schema}.json are present, valid JSON, and non-empty.
defaults_json="settings/schema/defaults.json"
schema_json="settings/schema/schema.json"
[ -f "$defaults_json" ] || { echo "core tests: missing $defaults_json" >&2; exit 1; }
[ -f "$schema_json" ] || { echo "core tests: missing $schema_json" >&2; exit 1; }

if command -v python3 >/dev/null 2>&1; then
    python3 - "$defaults_json" "$schema_json" <<'PY'
import json, sys
defaults_path, schema_path = sys.argv[1], sys.argv[2]
with open(defaults_path, encoding="utf-8") as fh:
    defaults = json.load(fh)
with open(schema_path, encoding="utf-8") as fh:
    schema = json.load(fh)
if not isinstance(defaults.get("defaults"), dict) or not defaults["defaults"]:
    sys.exit("core tests: defaults.json has empty or invalid 'defaults'")
if not isinstance(schema.get("sections"), dict) or not schema["sections"]:
    sys.exit("core tests: schema.json has empty or invalid 'sections'")
print(f"schema: ok ({len(defaults['defaults'])} default sections, {len(schema['sections'])} schema sections)")
PY
elif command -v jq >/dev/null 2>&1; then
    jq -e '.defaults | type == "object" and length > 0' "$defaults_json" >/dev/null || {
        echo "core tests: $defaults_json has empty or invalid 'defaults'" >&2; exit 1; }
    jq -e '.sections | type == "object" and length > 0' "$schema_json" >/dev/null || {
        echo "core tests: $schema_json has empty or invalid 'sections'" >&2; exit 1; }
    d_count=$(jq '.defaults | length' "$defaults_json")
    s_count=$(jq '.sections | length' "$schema_json")
    echo "schema: ok ($d_count default sections, $s_count schema sections)"
else
    echo "core tests: neither python3 nor jq found to validate schema JSON" >&2
    exit 1
fi

sh tests/arch-contract.sh "$root/build" "$root"

echo "core: all tests passed"
