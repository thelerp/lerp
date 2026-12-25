#!/bin/sh
# A rejected accessibility write must not look like success.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-a11y-cli.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM
cat > "$tmp/lerp-config-ctl" <<'EOF'
#!/bin/sh
case "$*" in
    'ping') printf '{"ok":true}\n'; exit 0 ;;
    'get appearance highContrast') printf 'false\n'; exit 0 ;;
    'set appearance highContrast true')
        if [ "${SET_RESULT:-false}" = "true" ]; then exit 0; fi
        echo "lerp-config-ctl: rejected" >&2
        exit 1
        ;;
    *) exit 1 ;;
esac
EOF
chmod +x "$tmp/lerp-config-ctl"
PATH="$tmp:$PATH"; export PATH

export SET_RESULT=false
if ./bin/lerp-a11y high-contrast on >"$tmp/out" 2>&1; then
    echo "a11y CLI accepted a rejected write" >&2; exit 1
fi
grep -q 'could not write highContrast' "$tmp/out" || { echo "a11y CLI did not explain the rejection" >&2; exit 1; }

export SET_RESULT=true
./bin/lerp-a11y high-contrast on >"$tmp/out" 2>&1
grep -q 'high-contrast: on' "$tmp/out"
echo "a11y-cli: ok"
