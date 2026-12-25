#!/bin/sh
# The CLI must propagate non-zero exit status from lerp-config-ctl on rejected writes/resets.
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/lerp-settings-cli.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM
cat > "$tmp/lerp-config-ctl" <<'EOF'
#!/bin/sh
case "$*" in
    'reset dock')
        if [ "${RESET_RESULT:-false}" = "true" ]; then exit 0; fi
        echo "lerp-config-ctl: reset failed" >&2
        exit 1
        ;;
    'set dock iconSize 999'|'set dock iconSize 52')
        if [ "${SET_RESULT:-false}" = "true" ]; then exit 0; fi
        echo "lerp-config-ctl: value out of range (rejected)" >&2
        exit 1
        ;;
    *) exit 1 ;;
esac
EOF
chmod +x "$tmp/lerp-config-ctl"
PATH="$tmp:$PATH"; export PATH

export RESET_RESULT=false
if ./bin/lerp-config reset dock >"$tmp/out" 2>&1; then
    echo "settings CLI accepted a failed reset" >&2; exit 1
fi
grep -q 'failed' "$tmp/out"
RESET_RESULT=true; export RESET_RESULT
./bin/lerp-config reset dock >"$tmp/out" 2>&1

export SET_RESULT=false
if ./bin/lerp-config set dock iconSize 999 >"$tmp/out" 2>&1; then
    echo "settings CLI accepted a rejected write" >&2; exit 1
fi
grep -q 'rejected' "$tmp/out"
SET_RESULT=true; export SET_RESULT
./bin/lerp-config set dock iconSize 52 >"$tmp/out" 2>&1
echo "settings-cli-validation: ok"
