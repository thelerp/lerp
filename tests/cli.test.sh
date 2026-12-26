#!/bin/sh
# Offline test suite for the unified bin/lerp CLI, declarative config
# export/apply, wallpaper pair listing, theme packs, doctor, and completions.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/lerp-cli.XXXXXX")
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

fail() { printf 'cli-test: %s\n' "$1" >&2; exit 1; }

CLI="$ROOT/bin/lerp"

# 1. Syntax checks for CLI, shell-select, and shell completions.
sh -n "$ROOT/bin/lerp" || fail 'sh -n bin/lerp failed'
sh -n "$ROOT/bin/lerp-shell-select" || fail 'sh -n bin/lerp-shell-select failed'
bash -n "$ROOT/completions/lerp.bash" || fail 'bash -n completions/lerp.bash failed'
if command -v zsh >/dev/null 2>&1; then
    zsh -n "$ROOT/completions/_lerp" || fail 'zsh -n completions/_lerp failed'
fi
if command -v fish >/dev/null 2>&1; then
    fish -n "$ROOT/completions/lerp.fish" || fail 'fish -n completions/lerp.fish failed'
fi

# Isolated XDG + stub PATH (never touches real HOME or live session).
mkdir -p "$TMP/home" "$TMP/config/lerp" "$TMP/data" "$TMP/state" "$TMP/bin"

cat >"$TMP/bin/lerp-config-ctl" <<'SH'
#!/bin/sh
if [ "${1:-}" = "export" ]; then
    cfg="${XDG_CONFIG_HOME}/lerp/config.json"
    if [ $# -ge 2 ]; then
        jq -S . "$cfg" >"$2"
    else
        jq -S . "$cfg"
    fi
    exit 0
fi
printf '%s\n' "$*" >>"${CONFIG_LOG:?}"
SH
cat >"$TMP/bin/lerp-shell-ctl" <<'SH'
#!/bin/sh
if [ "${FAKE_SHELL_LIVE:-0}" != 1 ]; then
    exit 1
fi
if [ "${1:-}" = "ping" ]; then
    printf 'pong\n'
    exit 0
fi
if [ "${1:-}" = "status" ]; then
    printf 'lerp-shell: running\n'
    exit 0
fi
if [ "${1:-}" = "plugins" ] && [ "${2:-}" = "list" ]; then
    printf '[]\n'
    exit 0
fi
if [ "${1:-}" = "config" ] && [ "${2:-}" = "get" ]; then
    exit 1
fi
printf '%s\n' "$*" >>"${SHELL_LOG:?}"
SH
cat >"$TMP/bin/lerp-capture" <<'SH'
#!/bin/sh
printf '%s\n' "$*" >>"${CAPTURE_LOG:?}"
SH
cat >"$TMP/bin/lerp-settings" <<'SH'
#!/bin/sh
printf '%s\n' "$*" >>"${SETTINGS_LOG:?}"
SH
chmod +x "$TMP/bin/lerp-config-ctl" "$TMP/bin/lerp-shell-ctl" "$TMP/bin/lerp-capture" "$TMP/bin/lerp-settings"

export HOME="$TMP/home"
export XDG_CONFIG_HOME="$TMP/config"
export XDG_DATA_HOME="$TMP/data"
export XDG_STATE_HOME="$TMP/state"
export XDG_BIN_HOME="$TMP/bin"
export PATH="$TMP/bin:$ROOT/bin:/usr/local/bin:/usr/bin:/bin"
unset HYPRLAND_INSTANCE_SIGNATURE WAYLAND_DISPLAY LERP_SHELL_CTL || true
export CONFIG_LOG="$TMP/config.log"
export SHELL_LOG="$TMP/shell.log"
export CAPTURE_LOG="$TMP/capture.log"
export SETTINGS_LOG="$TMP/settings.log"

# 2. --help, version, unknown command exit code 2.
"$CLI" --help | grep -q 'Unified CLI for the Lerp desktop' || fail '--help output mismatch'
"$CLI" help | grep -q 'config' || fail 'help output mismatch'
"$CLI" version | grep -Eq '^lerp [0-9]+\.[0-9]+\.[0-9]+' || fail 'version output mismatch'

rc=0
"$CLI" no-such-command >"$TMP/unk.out" 2>"$TMP/unk.err" || rc=$?
[ "$rc" -eq 2 ] || fail "unknown command exited $rc instead of 2"
grep -q 'unknown command: no-such-command' "$TMP/unk.err" || fail 'unknown command error text mismatch'

# 3. config export (stdout and file) + config apply (--dry-run and real apply).
cat >"$XDG_CONFIG_HOME/lerp/config.json" <<'JSON'
{
  "_version": 1,
  "bar": {
    "accent": "#0a84ff",
    "barHeight": 28,
    "darkMode": true
  },
  "dock": {
    "iconSize": 57
  }
}
JSON

export_out=$("$CLI" config export)
printf '%s\n' "$export_out" | grep -q '"accent": "#0a84ff"' || fail 'config export stdout missing accent'
"$CLI" config export "$TMP/exported.json"
[ -s "$TMP/exported.json" ] || fail 'config export to file did not write'
grep -q '"iconSize": 57' "$TMP/exported.json" || fail 'config export file missing iconSize'

# Dry-run apply must not invoke lerp-config-ctl or modify config.json.
rm -f "$CONFIG_LOG" "$SHELL_LOG"
dry_out=$("$CLI" config apply "$TMP/exported.json" --dry-run)
printf '%s\n' "$dry_out" | grep -q 'dry-run: set bar.accent = #0a84ff' || fail 'dry-run missing bar.accent'
printf '%s\n' "$dry_out" | grep -q 'dry-run: set bar.darkMode = true' || fail 'dry-run missing bar.darkMode'
printf '%s\n' "$dry_out" | grep -q 'dry-run: set dock.iconSize = 57' || fail 'dry-run missing dock.iconSize'
if printf '%s\n' "$dry_out" | grep -q '_version'; then
    fail 'dry-run attempted to apply _version metadata key'
fi
[ ! -e "$CONFIG_LOG" ] || fail 'dry-run called lerp-config-ctl'

# Real apply sends one lerp-config-ctl patch-batch call without editing config.json directly.
before_hash=$(cksum "$XDG_CONFIG_HOME/lerp/config.json")
FAKE_SHELL_LIVE=1 "$CLI" config apply "$TMP/exported.json" >"$TMP/apply.out"
after_hash=$(cksum "$XDG_CONFIG_HOME/lerp/config.json")
[ "$before_hash" = "$after_hash" ] || fail 'config apply modified config.json directly'
[ "$(wc -l <"$CONFIG_LOG" | tr -d ' ')" -eq 1 ] || fail "apply should make 1 lerp-config-ctl call, got: $(cat "$CONFIG_LOG")"
grep -q '^patch-batch ' "$CONFIG_LOG" || fail "apply did not use patch-batch: $(cat "$CONFIG_LOG")"
batch_payload=$(sed -n '1s/^patch-batch //p' "$CONFIG_LOG")
printf '%s\n' "$batch_payload" | jq -e '
    .bar.accent == "#0a84ff" and .bar.barHeight == 28 and .bar.darkMode == true
    and .dock.iconSize == 57 and (has("_version") | not)
' >/dev/null || fail "apply patch-batch payload mismatch: $batch_payload"

# 4. shell subcommands delegate cleanly to lerp-shell-ctl.
rm -f "$SHELL_LOG"
FAKE_SHELL_LIVE=1 "$CLI" shell status | grep -q 'lerp-shell: running' || fail 'shell status mismatch'
FAKE_SHELL_LIVE=1 "$CLI" shell ping | grep -q 'pong' || fail 'shell ping mismatch'
FAKE_SHELL_LIVE=1 "$CLI" shell restart >/dev/null
grep -qx 'restart' "$SHELL_LOG" || fail 'shell restart did not invoke lerp-shell-ctl restart'

# 5. theme accent validation & appearance modes.
rm -f "$CONFIG_LOG" "$SHELL_LOG"
for bad in red '#123' '#1234567' '0a84ff' '#zzzzzz'; do
    rc=0
    "$CLI" theme accent "$bad" >/dev/null 2>&1 || rc=$?
    [ "$rc" -eq 2 ] || fail "theme accent accepted invalid hex '$bad' (rc=$rc)"
done
[ ! -e "$CONFIG_LOG" ] || fail 'invalid accent still invoked lerp-config-ctl'

"$CLI" theme accent '#0a84ff' >/dev/null
grep -qx 'set appearance accent #0a84ff' "$CONFIG_LOG" || fail "theme accent mismatch: $(cat "$CONFIG_LOG")"

rm -f "$CONFIG_LOG" "$SHELL_LOG"
FAKE_SHELL_LIVE=1 "$CLI" theme dark >/dev/null
[ "$(wc -l <"$CONFIG_LOG" | tr -d ' ')" -eq 1 ] || fail "theme dark should make 1 lerp-config-ctl call, got: $(cat "$CONFIG_LOG")"
grep -qx 'patch-batch {"appearance":{"appearanceMode":"dark","darkMode":true}}' "$CONFIG_LOG" \
    || fail "theme dark patch-batch mismatch: $(cat "$CONFIG_LOG")"
grep -qx 'appearance set dark' "$SHELL_LOG" || fail 'theme dark did not notify shell appearance IPC'

# 6. wallpaper list: detects Light/Dark pair, Day/Night pair, and single files.
WP="$HOME/Pictures/Wallpapers"
mkdir -p "$WP"
: >"$WP/Alpine-Light.jpg"
: >"$WP/Alpine-Dark.jpg"
: >"$WP/Coast_day.png"
: >"$WP/Coast_night.png"
: >"$WP/Forest.webp"

wp_out=$("$CLI" wallpaper list)
printf '%s\n' "$wp_out" | grep -q '^pair .*Alpine .*light=.*Alpine-Light\.jpg .*dark=.*Alpine-Dark\.jpg$' \
    || fail 'wallpaper list did not detect Light/Dark pair'
printf '%s\n' "$wp_out" | grep -q '^pair .*Coast .*light=.*Coast_day\.png .*dark=.*Coast_night\.png$' \
    || fail 'wallpaper list did not detect Day/Night pair'
printf '%s\n' "$wp_out" | grep -q '^file .*Forest .*Forest\.webp$' \
    || fail 'wallpaper list did not list single file'
[ "$(printf '%s\n' "$wp_out" | wc -l)" -eq 3 ] || fail 'wallpaper list duplicated pair entries'

# 7. screenshot, record, settings delegation.
rm -f "$SHELL_LOG" "$CAPTURE_LOG" "$SETTINGS_LOG"
"$CLI" screenshot region >/dev/null
grep -qx 'region' "$CAPTURE_LOG" || fail 'screenshot region did not delegate to lerp-capture'
"$CLI" screenshot window >/dev/null
grep -qx 'window' "$CAPTURE_LOG" || fail 'screenshot window failed'
FAKE_SHELL_LIVE=1 "$CLI" record >/dev/null
grep -qx 'record toggle' "$SHELL_LOG" || fail 'record toggle IPC call mismatch'
"$CLI" settings wallpaper >/dev/null
grep -qx -- '--pane wallpaper' "$SETTINGS_LOG" || fail 'settings <page> did not map to --pane'

# 8. theme pack list / apply (--dry-run and live stub apply).
"$CLI" theme --help | grep -q 'pack list' || fail 'theme --help missing pack list'
"$CLI" theme pack --help | grep -q 'apply <name-or-dir>' || fail 'theme pack --help mismatch'

empty_pack_out=$("$CLI" theme pack list)
printf '%s\n' "$empty_pack_out" | grep -q 'no theme packs found' || fail 'empty theme pack list mismatch'

# Seed user + data packs (with collision to verify user precedence) and an unrelated dir.
USER_PACK="$XDG_CONFIG_HOME/lerp/themes/nord-dusk"
DATA_PACK_DUP="$XDG_DATA_HOME/lerp/themes/nord-dusk"
DATA_PACK="$XDG_DATA_HOME/lerp/themes/solar-day"
mkdir -p "$USER_PACK/wallpapers" "$DATA_PACK_DUP" "$DATA_PACK/wallpapers" \
    "$XDG_CONFIG_HOME/lerp/themes/not-a-pack" "$XDG_CONFIG_HOME/lerp/themes/.hidden"
cat >"$USER_PACK/theme.toml" <<'TOML'
name = "Nord Dusk"
description = "Arctic dark pack"
appearance = "dark"
accent = "#88c0d0"
TOML
cat >"$USER_PACK/config.json" <<'JSON'
{
  "bar": {
    "barHeight": 30
  },
  "dock": {
    "iconSize": 52
  }
}
JSON
: >"$USER_PACK/wallpapers/fjord-light.png"
: >"$USER_PACK/wallpapers/fjord-dark.png"

cat >"$DATA_PACK_DUP/theme.toml" <<'TOML'
name = "Data Duplicate"
description = "Should be shadowed by user pack"
TOML

cat >"$DATA_PACK/theme.toml" <<'TOML'
[theme]
name = "Solar Day"
description = "Warm light pack"
appearance = "light"
accent = "#268bd2"
TOML
: >"$DATA_PACK/wallpapers/dune.jpg"

pack_list=$("$CLI" theme pack list)
printf '%s\n' "$pack_list" | grep -q '^nord-dusk .*Nord Dusk .*user .*\[theme,config,wallpapers\] .*Arctic dark pack$' \
    || fail "theme pack list missing user nord-dusk: $pack_list"
printf '%s\n' "$pack_list" | grep -q '^solar-day .*Solar Day .*data .*\[theme,wallpapers\] .*Warm light pack$' \
    || fail "theme pack list missing data solar-day: $pack_list"
if printf '%s\n' "$pack_list" | grep -q 'Data Duplicate'; then
    fail 'theme pack list did not prefer user pack over data pack'
fi
if printf '%s\n' "$pack_list" | grep -q 'not-a-pack\|\.hidden'; then
    fail 'theme pack list included invalid or hidden directories'
fi

# Dry-run apply by name (no shell running, must not touch lerp-config-ctl or lerp-shell-ctl).
rm -f "$CONFIG_LOG" "$SHELL_LOG"
dry_pack=$("$CLI" theme pack apply nord-dusk --dry-run)
printf '%s\n' "$dry_pack" | grep -q "dry-run: theme pack 'Nord Dusk'" || fail 'dry-run pack header missing'
printf '%s\n' "$dry_pack" | grep -q '^dry-run: theme dark$' || fail 'dry-run pack missing appearance'
printf '%s\n' "$dry_pack" | grep -q '^dry-run: theme accent #88c0d0$' || fail 'dry-run pack missing accent'
printf '%s\n' "$dry_pack" | grep -q '^dry-run: set bar.barHeight = 30$' || fail 'dry-run pack missing bar.barHeight'
printf '%s\n' "$dry_pack" | grep -q '^dry-run: set dock.iconSize = 52$' || fail 'dry-run pack missing dock.iconSize'
printf '%s\n' "$dry_pack" | grep -q '^dry-run: wallpaper pair .*fjord-light\.png .*fjord-dark\.png$' \
    || fail 'dry-run pack missing wallpaper pair'
printf '%s\n' "$dry_pack" | grep -q '^dry-run: no changes applied$' || fail 'dry-run pack missing footer'
[ ! -e "$CONFIG_LOG" ] || fail 'theme pack --dry-run invoked lerp-config-ctl'
[ ! -e "$SHELL_LOG" ] || fail 'theme pack --dry-run invoked lerp-shell-ctl'

# Dry-run apply by explicit directory path with single wallpaper.
EXT_PACK="$TMP/custom-pack"
mkdir -p "$EXT_PACK/wallpapers"
: >"$EXT_PACK/wallpapers/solo.webp"
dry_ext=$("$CLI" theme pack apply --dry-run "$EXT_PACK")
printf '%s\n' "$dry_ext" | grep -q '^dry-run: wallpaper set .*solo\.webp$' \
    || fail 'dry-run explicit dir pack missing single wallpaper set'

# Live stub apply (with pair wallpaper + config.json + theme.toml).
rm -f "$CONFIG_LOG" "$SHELL_LOG"
FAKE_SHELL_LIVE=1 "$CLI" theme pack apply nord-dusk >"$TMP/pack-apply.out"
grep -qx 'patch-batch {"appearance":{"appearanceMode":"dark","darkMode":true}}' "$CONFIG_LOG" \
    || fail 'pack apply did not set appearance via patch-batch'
grep -qx 'set appearance accent #88c0d0' "$CONFIG_LOG" || fail 'pack apply did not set accent'
pack_cfg=$(grep '^patch-batch ' "$CONFIG_LOG" | tail -n 1 | sed 's/^patch-batch //')
printf '%s\n' "$pack_cfg" | jq -e '.bar.barHeight == 30 and .dock.iconSize == 52' >/dev/null \
    || fail "pack apply config.json patch-batch mismatch: $pack_cfg"
grep -qx 'appearance set dark' "$SHELL_LOG" || fail 'pack apply did not call appearance IPC'
grep -q '^wallpaper setPair .*fjord-light\.png .*fjord-dark\.png$' "$SHELL_LOG" \
    || fail 'pack apply did not call wallpaper setPair'
grep -q "theme pack: applied 'Nord Dusk'" "$TMP/pack-apply.out" || fail 'pack apply summary missing'

# Live stub apply for data pack with single wallpaper.
rm -f "$CONFIG_LOG" "$SHELL_LOG"
FAKE_SHELL_LIVE=1 "$CLI" theme pack apply solar-day >/dev/null
grep -qx 'patch-batch {"appearance":{"appearanceMode":"light","darkMode":false}}' "$CONFIG_LOG" \
    || fail 'solar-day apply did not set light mode via patch-batch'
grep -qx 'set appearance accent #268bd2' "$CONFIG_LOG" || fail 'solar-day apply did not set accent'
grep -q '^wallpaper set .*dune\.jpg$' "$SHELL_LOG" || fail 'solar-day apply did not set single wallpaper'

# Error handling: missing pack, empty dir, invalid theme.toml values.
rc=0
"$CLI" theme pack apply no-such-pack >/dev/null 2>&1 || rc=$?
[ "$rc" -eq 1 ] || fail "missing theme pack exited $rc instead of 1"

rc=0
"$CLI" theme pack apply "$XDG_CONFIG_HOME/lerp/themes/not-a-pack" >/dev/null 2>&1 || rc=$?
[ "$rc" -eq 1 ] || fail "empty theme pack dir exited $rc instead of 1"

BAD_PACK="$TMP/bad-pack"
mkdir -p "$BAD_PACK"
cat >"$BAD_PACK/theme.toml" <<'TOML'
appearance = "midnight"
TOML
rm -f "$CONFIG_LOG" "$SHELL_LOG"
rc=0
"$CLI" theme pack apply "$BAD_PACK" >/dev/null 2>&1 || rc=$?
[ "$rc" -eq 2 ] || fail "invalid appearance in theme.toml exited $rc instead of 2"
[ ! -e "$CONFIG_LOG" ] || fail 'invalid theme.toml still called lerp-config-ctl'

cat >"$BAD_PACK/theme.toml" <<'TOML'
appearance = "dark"
accent = "not-a-hex"
TOML
rc=0
"$CLI" theme pack apply "$BAD_PACK" >/dev/null 2>&1 || rc=$?
[ "$rc" -eq 2 ] || fail "invalid accent in theme.toml exited $rc instead of 2"
[ ! -e "$CONFIG_LOG" ] || fail 'invalid accent in theme.toml still called lerp-config-ctl'

# 9. doctor: healthy when lerp-shell is live, non-zero when stopped.
FAKE_SHELL_LIVE=1 "$CLI" doctor | grep -q 'doctor: ok' || fail 'doctor failed on healthy sandbox'
if FAKE_SHELL_LIVE=0 "$CLI" doctor >"$TMP/doc.out" 2>"$TMP/doc.err"; then
    fail 'doctor did not flag stopped lerp-shell'
fi
grep -q 'lerp-shell: installed (not running)' "$TMP/doc.out" || fail 'doctor output did not report stopped shell'

# 10. lerp-up delegation for update/doctor when ledger.json + lerp-up exist.
cat >"$TMP/bin/lerp-up" <<'SH'
#!/bin/sh
printf '%s\n' "$*" >>"${LERP_UP_LOG:?}"
SH
cat >"$TMP/bin/lerp-update" <<'SH'
#!/bin/sh
printf '%s\n' "$*" >>"${LERP_UPDATE_LOG:?}"
SH
chmod +x "$TMP/bin/lerp-up" "$TMP/bin/lerp-update"
export LERP_UP_LOG="$TMP/lerp-up.log"
export LERP_UPDATE_LOG="$TMP/lerp-update.log"

# Without ledger.json, update uses lerp-update and doctor uses built-in check.
rm -f "$LERP_UP_LOG" "$LERP_UPDATE_LOG"
"$CLI" update --check 2>"$TMP/upd1.err"
grep -qx -- '--check' "$LERP_UPDATE_LOG" || fail 'update without ledger did not call lerp-update'
grep -q 'lerp update: using lerp-update' "$TMP/upd1.err" || fail 'update without ledger did not announce backend'
[ ! -e "$LERP_UP_LOG" ] || fail 'update without ledger unexpectedly called lerp-up'
"$CLI" doctor >"$TMP/doc2.out" 2>"$TMP/doc2.err" || true
grep -q 'lerp doctor: using built-in session check' "$TMP/doc2.err" || fail 'doctor without ledger did not announce backend'
[ ! -e "$LERP_UP_LOG" ] || fail 'doctor without ledger unexpectedly called lerp-up'

# With ledger.json + lerp-up, both delegate with args preserved.
mkdir -p "$XDG_STATE_HOME/lerp"
printf '{"version":"0.1.0"}\n' >"$XDG_STATE_HOME/lerp/ledger.json"
rm -f "$LERP_UP_LOG" "$LERP_UPDATE_LOG"
"$CLI" update --dry-run --yes 2>"$TMP/upd2.err"
"$CLI" doctor --prefix /opt/lerp 2>"$TMP/doc3.err"
grep -qx -- 'update --dry-run --yes' "$LERP_UP_LOG" || fail 'update with ledger did not delegate to lerp-up'
grep -q 'lerp update: using lerp-up' "$TMP/upd2.err" || fail 'update with ledger did not announce backend'
grep -qx -- 'doctor --prefix /opt/lerp' "$LERP_UP_LOG" || fail 'doctor with ledger did not delegate to lerp-up'
grep -q 'lerp doctor: using lerp-up' "$TMP/doc3.err" || fail 'doctor with ledger did not announce backend'
[ ! -e "$LERP_UPDATE_LOG" ] || fail 'update with ledger unexpectedly called lerp-update'

echo "cli-test: ok"
