#!/bin/sh
# Offline test for bin/lerp-config: talks directly to lerp-config-ctl (independent of Quickshell).
set -eu
cd "$(dirname "$0")/.."

tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-settings-cli.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM
mkdir -p "$tmp/bin" "$tmp/config/lerp"

cat >"$tmp/config/lerp/config.json" <<'JSON'
{
  "_version": 1,
  "bar": { "accent": "#0a84ff", "showDate": true },
  "dock": { "desktopIconSize": 72 }
}
JSON

defaults_file="${LERP_DEFAULTS:-$PWD/core/settings/schema/defaults.json}"
export LERP_DEFAULTS="$defaults_file"

cat >"$tmp/bin/lerp-config-ctl" <<'SH'
#!/bin/sh
cmd=${1:-}; shift || true
cfg="${XDG_CONFIG_HOME}/lerp/config.json"
defaults=${LERP_DEFAULTS:?LERP_DEFAULTS not set}
case "$cmd" in
    get)
        jq -r --arg s "$1" --arg k "$2" '
            (.[$s][$k] // "") | if type == "boolean" then tostring else . end' "$cfg"
        ;;
    set)
        t=$(mktemp "$(dirname "$cfg")/.config.XXXXXX")
        jq --arg s "$1" --arg k "$2" --arg raw "$3" '
            .[$s][$k] = (try ($raw | fromjson) catch $raw)' "$cfg" >"$t" \
            && mv "$t" "$cfg"
        ;;
    patch-batch|patchBatch)
        t=$(mktemp "$(dirname "$cfg")/.config.XXXXXX")
        jq --argjson patch "$1" '. * $patch' "$cfg" >"$t" \
            && mv "$t" "$cfg"
        ;;
    reset)
        t=$(mktemp "$(dirname "$cfg")/.config.XXXXXX")
        jq --arg s "$1" 'del(.[$s])' "$cfg" >"$t" && mv "$t" "$cfg"
        ;;
    list)
        if [ $# -eq 0 ]; then
            jq '.defaults' "$defaults"
        else
            jq --arg s "$1" '.defaults[$s] // {}' "$defaults"
        fi
        ;;
    schema)
        jq -S '.defaults | map_values(keys | sort)' "$defaults"
        ;;
    *) exit 1 ;;
esac
SH
chmod +x "$tmp/bin/lerp-config-ctl"

cat >"$tmp/bin/lerp-settings" <<'SH'
#!/bin/sh
printf 'opened %s\n' "$*"
SH
chmod +x "$tmp/bin/lerp-settings"

export HOME="$tmp/home"
export XDG_CONFIG_HOME="$tmp/config"
export PATH="$tmp/bin:$PATH"
mkdir -p "$HOME"

cli=./bin/lerp-config

[ "$("$cli" get bar accent)" = "#0a84ff" ] || { echo "get failed" >&2; exit 1; }
[ "$("$cli" get dock desktopIconSize)" = "72" ] || { echo "get did not read the live store" >&2; exit 1; }

"$cli" set bar accent '#ff5500'
jq -e '.bar.accent == "#ff5500"' "$XDG_CONFIG_HOME/lerp/config.json" >/dev/null

"$cli" patch-batch '{"bar":{"accent":"#34c759","showDate":false},"dock":{"desktopIconSize":80}}'
jq -e '.bar.accent == "#34c759" and .bar.showDate == false and .dock.desktopIconSize == 80' \
    "$XDG_CONFIG_HOME/lerp/config.json" >/dev/null

"$cli" list dock | jq -e '.desktopIconSize == 64' >/dev/null || {
    echo "list did not print the schema defaults" >&2; exit 1
}
if "$cli" list dock | jq -e '.desktopIconSize == 72' >/dev/null 2>&1; then
    echo "list printed live state instead of schema defaults" >&2; exit 1
fi
"$cli" list | jq -e 'has("appearance")' >/dev/null || { echo "list missing appearance section" >&2; exit 1; }

"$cli" reset dock
jq -e 'has("dock") | not' "$XDG_CONFIG_HOME/lerp/config.json" >/dev/null

schema=$("$cli" schema)
printf '%s\n' "$schema" | grep -q '"appearance"' || { echo "schema missing appearance" >&2; exit 1; }
printf '%s\n' "$schema" | grep -q '"variant"' || { echo "schema missing variant" >&2; exit 1; }
if printf '%s\n' "$schema" | grep -q '"mac"'; then
    echo "schema printed values instead of key roster" >&2; exit 1
fi
"$cli" open wifi >/dev/null || { echo "open failed" >&2; exit 1; }

printf '#!/bin/sh\necho "daemon unavailable" >&2\nexit 1\n' >"$tmp/bin/lerp-config-ctl"
chmod +x "$tmp/bin/lerp-config-ctl"
if "$cli" set bar accent '#000000' >"$tmp/off.out" 2>&1; then
    echo "set succeeded without a running daemon" >&2; exit 1
fi

echo "settings-cli: ok"
