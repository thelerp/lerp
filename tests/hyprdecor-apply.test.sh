#!/bin/sh
# Offline test for bin/hyprdecor-apply: after the window plugin is loaded
# asynchronously, the helper must send the full option payload (bars, layout,
# drag and the two app lists) through `hyprctl eval`, and it must fail loudly
# when the plugin/hyprctl does not accept a call. A fake hyprctl records each
# eval argument, so no compositor or plugin is needed.
set -eu
root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
apply="$root/bin/hyprdecor-apply"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/hyprdecor-apply.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM
mkdir -p "$tmp/bin" "$tmp/config/lerp" "$tmp/state/lerp"
calls="$tmp/hyprctl.calls"
sh_bin=$(command -v sh)

fail() {
    echo "$*" >&2
    exit 1
}

# Record every invocation; HYPRCTL_FAIL=fragment makes matching calls fail.
cat >"$tmp/bin/hyprctl" <<'SH'
#!/bin/sh
printf '%s' "$*" | tr '\n' ' ' >>"$HYPRCTL_CALLS"
printf '\n' >>"$HYPRCTL_CALLS"
if [ -n "${HYPRCTL_FAIL:-}" ]; then
    case "$*" in
        *"$HYPRCTL_FAIL"*) exit 1 ;;
    esac
fi
exit 0
SH
chmod +x "$tmp/bin/hyprctl"

run_apply() {
    HYPRCTL_CALLS="$calls" HYPRCTL_FAIL="${HYPRCTL_FAIL:-}" \
    XDG_CONFIG_HOME="$tmp/config" XDG_STATE_HOME="$tmp/state" \
    PATH="$tmp/bin:$PATH" "$sh_bin" "$apply"
}

# happy path: reads state lists and emits canonical decoration.lerp_titlebars + hl.lerp.decor
printf '%s\n' 'ignored-hidden' >"$tmp/config/lerp/titlebars-hidden"
printf '%s\n' 'ignored-forced' >"$tmp/config/lerp/titlebars-forced"
printf '%s\n' 'foot' 'Alacritty' >"$tmp/state/lerp/titlebars-hidden"
printf '%s\n' 'mpv' >"$tmp/state/lerp/titlebars-forced"
: >"$calls"
run_apply

[ "$(wc -l <"$calls" | tr -d ' ')" -eq 1 ] \
    || fail "apply did not batch into one hyprctl eval call: $(cat "$calls")"
config_payload=$(sed -n '1p' "$calls")
case "$config_payload" in
    *'hl.config({ decoration = { lerp_titlebars = {'*) ;;
    *) fail "eval is missing decoration.lerp_titlebars config: $config_payload" ;;
esac
for fragment in \
    'enabled = true' 'always = true' 'height = 28' \
    'font_family = "Inter"' 'font_size = 13' 'font_weight = 600' \
    'bar_color = "rgba(1c1c1cff)"' \
    'dark_text = "rgba(ffffffff)"' 'light_text = "rgba(000000ff)"' \
    'buttons_style = 0' \
    'hl.lerp.decor.hidden_for("foot,Alacritty")' \
    'hl.lerp.decor.forced_for("mpv")'
do
    case "$config_payload" in
        *"$fragment"*) ;;
        *) fail "batched eval is missing: $fragment" ;;
    esac
done

# bar.darkMode is scoped to .bar (ignores darkMode in other sections) and trafficLights=flat sets buttons_style=1
cat >"$tmp/config/lerp/config.json" <<'JSON'
{
  "appearance": { "trafficLights": "flat" },
  "bar": { "darkMode": true },
  "other": { "darkMode": false }
}
JSON
: >"$calls"
run_apply
case "$(sed -n '1p' "$calls")" in
    *'bar_color = "rgba(1c1c1cff)"'*'buttons_style = 1'*) ;;
    *) fail "bar.darkMode=true was overridden by other.darkMode or trafficLights ignored: $(cat "$calls")" ;;
esac

cat >"$tmp/config/lerp/config.json" <<'JSON'
{
  "appearance": { "trafficLights": "liquid" },
  "bar": { "darkMode": false }
}
JSON
: >"$calls"
run_apply
case "$(sed -n '1p' "$calls")" in
    *'bar_color = "rgba(f5f5f5ff)"'*'buttons_style = 0'*) ;;
    *) fail "bar.darkMode=false did not select light bar_color: $(cat "$calls")" ;;
esac
rm -f "$tmp/config/lerp/config.json"

# title bars off is respected
printf '0\n' >"$tmp/state/hypr-titlebars"
: >"$calls"
run_apply
case "$(sed -n '1p' "$calls")" in
    *'enabled = false'*) ;;
    *) fail "title-bar state 0 was not applied: $(sed -n '1p' "$calls")" ;;
esac
printf '1\n' >"$tmp/state/hypr-titlebars"

# absent state files emit empty lists (no legacy XDG_CONFIG_HOME fallback)
rm -f "$tmp/state/lerp/titlebars-hidden" "$tmp/state/lerp/titlebars-forced"
: >"$calls"
run_apply
case "$(sed -n '1p' "$calls")" in
    *'hl.lerp.decor.hidden_for("")'*'hl.lerp.decor.forced_for("")'*) ;;
    *) fail "absent state files unexpectedly read config dir: $(cat "$calls")" ;;
esac

# Lua escaping stays inside the string literal
printf '%s\n' 'quote"and\backslash' >"$tmp/state/lerp/titlebars-hidden"
: >"$calls"
run_apply
case "$(sed -n '1p' "$calls")" in
    *'hidden_for("quote\"and\\backslash")'*) ;;
    *) fail "app-list escaping is broken: $(sed -n '1p' "$calls")" ;;
esac
printf '%s\n' 'foot' 'Alacritty' >"$tmp/state/lerp/titlebars-hidden"

# a rejected eval fails the helper
: >"$calls"
if HYPRCTL_FAIL='hidden_for' run_apply; then
    fail "apply ignored a failed eval"
fi
[ "$(wc -l <"$calls" | tr -d ' ')" -eq 1 ] \
    || fail "apply called hyprctl more than once on failure"

: >"$calls"
if HYPRCTL_FAIL='hl.config' run_apply; then
    fail "apply ignored a failed plugin config eval"
fi
[ "$(wc -l <"$calls" | tr -d ' ')" -eq 1 ] \
    || fail "apply kept calling hyprctl after the config eval failed"

# ── a missing hyprctl is a hard failure, not a silent no-op ──────────────
mkdir -p "$tmp/empty-bin"
if XDG_CONFIG_HOME="$tmp/config" XDG_STATE_HOME="$tmp/state" \
    PATH="$tmp/empty-bin" "$sh_bin" "$apply"; then
    fail "apply succeeded without hyprctl"
fi

echo "hyprdecor-apply: ok"
