#!/bin/sh
# Lerp universal bootstrap installer (POSIX sh).
# Downloads the static x86_64-musl `lerp-up` binary, verifies its SHA-256, and hands off.
#
# Usage:
#   curl -fsSL https://github.com/thelerp/lerp/releases/latest/download/install.sh | sh
#   sh install.sh --local-dir /path/to/local/release/dir -- --skip-packages --yes
set -eu

REPO="${LERP_REPO:-thelerp/lerp}"
DEFAULT_TAG=""
DEFAULT_CHANNEL=""
CHANNEL="${LERP_CHANNEL:-$DEFAULT_CHANNEL}"
LOCAL_DIR=""
REQUIRE_SIGNATURE=0
MINISIGN_PUBKEY="${LERP_MINISIGN_PUBKEY:-}"

while [ "$#" -gt 0 ]; do
    case "$1" in
        --local-dir)
            LOCAL_DIR="${2:?--local-dir requires a path}"
            shift 2
            ;;
        --channel)
            CHANNEL="${2:?--channel requires stable or nightly}"
            shift 2
            ;;
        --channel=*)
            CHANNEL="${1#--channel=}"
            shift
            ;;
        --require-signature)
            REQUIRE_SIGNATURE=1
            shift
            ;;
        --minisign-pubkey)
            MINISIGN_PUBKEY="${2:?--minisign-pubkey requires a key or file path}"
            shift 2
            ;;
        --minisign-pubkey=*)
            MINISIGN_PUBKEY="${1#--minisign-pubkey=}"
            shift
            ;;
        --)
            shift
            break
            ;;
        -h|--help)
            cat <<'EOF'
Usage: install.sh [--channel <stable|nightly>] [--local-dir <dir>] [--require-signature] [--minisign-pubkey <key>] [-- <lerp-up install args...>]

Downloads and verifies the static `lerp-up` binary for this architecture
(mandatory SHA-256 plus Minisign / GitHub attestation when available or required),
then runs `lerp-up install` (forwarding any extra arguments).
EOF
            exit 0
            ;;
        *)
            break
            ;;
    esac
done

case "$CHANNEL" in
    ""|stable|nightly) ;;
    *)
        printf 'error: invalid channel %s (expected stable or nightly)\n' "$CHANNEL" >&2
        exit 2
        ;;
esac

if [ -n "${LERP_RELEASE_BASE:-}" ]; then
    RELEASE_BASE="$LERP_RELEASE_BASE"
elif [ -n "${LERP_TAG:-}" ]; then
    RELEASE_BASE="https://github.com/${REPO}/releases/download/${LERP_TAG}"
elif [ "$CHANNEL" = "nightly" ]; then
    RELEASE_BASE="https://github.com/${REPO}/releases/download/nightly"
elif [ "$CHANNEL" = "stable" ]; then
    RELEASE_BASE="https://github.com/${REPO}/releases/latest/download"
elif [ -n "$DEFAULT_TAG" ]; then
    RELEASE_BASE="https://github.com/${REPO}/releases/download/${DEFAULT_TAG}"
else
    RELEASE_BASE="https://github.com/${REPO}/releases/latest/download"
fi

arch="$(uname -m)"
case "$arch" in
    x86_64|amd64) bin_name="lerp-up-x86_64-linux-musl" ;;
    *)
        printf 'error: unsupported architecture %s (currently x86_64 only)\n' "$arch" >&2
        exit 1
        ;;
esac

tmp_dir="$(mktemp -d "${TMPDIR:-/tmp}/lerp-bootstrap.XXXXXX")"
trap 'rm -rf "$tmp_dir"' EXIT

fetch() {
    url="$1"
    out="$2"
    if command -v curl >/dev/null 2>&1; then
        curl --proto '=https' --tlsv1.2 -fsSL "$url" -o "$out"
    elif command -v wget >/dev/null 2>&1; then
        wget --https-only --secure-protocol=TLSv1_2 -qO "$out" "$url"
    else
        printf 'error: neither curl nor wget is installed\n' >&2
        exit 1
    fi
}

verify_sha256() {
    file="$1"
    sha_file="$2"
    read -r expected _ < "$sha_file" || expected=""
    [ -n "$expected" ] || { printf 'error: empty sha256 file %s\n' "$sha_file" >&2; exit 1; }
    if command -v sha256sum >/dev/null 2>&1; then
        actual="$(sha256sum "$file" | { read -r h _; printf '%s' "$h"; })"
    elif command -v shasum >/dev/null 2>&1; then
        actual="$(shasum -a 256 "$file" | { read -r h _; printf '%s' "$h"; })"
    else
        printf 'error: neither sha256sum nor shasum found to verify download\n' >&2
        exit 1
    fi
    if [ "$actual" != "$expected" ]; then
        printf 'error: sha256 mismatch for %s\n  expected: %s\n  actual:   %s\n' "$file" "$expected" "$actual" >&2
        exit 1
    fi
}

verify_signature() {
    file="$1"
    sig_src="$2"
    verified=0

    if [ -n "$MINISIGN_PUBKEY" ] && command -v minisign >/dev/null 2>&1; then
        sig_file="$tmp_dir/lerp-up.minisig"
        if [ -f "$sig_src" ]; then
            cp "$sig_src" "$sig_file"
        elif fetch "$sig_src" "$sig_file" 2>/dev/null; then
            :
        else
            rm -f "$sig_file"
        fi
        if [ -f "$sig_file" ]; then
            if [ -f "$MINISIGN_PUBKEY" ]; then
                minisign -Vm "$file" -x "$sig_file" -p "$MINISIGN_PUBKEY" >/dev/null
            else
                minisign -Vm "$file" -x "$sig_file" -P "$MINISIGN_PUBKEY" >/dev/null
            fi
            verified=1
        fi
    fi

    if [ "$verified" -eq 0 ] && [ -z "$LOCAL_DIR" ] && command -v gh >/dev/null 2>&1; then
        if gh attestation verify "$file" --repo "$REPO" >/dev/null 2>&1; then
            verified=1
        fi
    fi

    if [ "$REQUIRE_SIGNATURE" -eq 1 ] && [ "$verified" -eq 0 ]; then
        printf 'error: --require-signature was requested, but cryptographic verification did not succeed\n' >&2
        printf 'Install `minisign` (with LERP_MINISIGN_PUBKEY) or GitHub CLI `gh` to verify release provenance.\n' >&2
        exit 1
    fi
}

bin_path="$tmp_dir/lerp-up"
sha_path="$tmp_dir/lerp-up.sha256"

if [ -n "$LOCAL_DIR" ]; then
    src_bin="$LOCAL_DIR/$bin_name"
    [ -f "$src_bin" ] || src_bin="$LOCAL_DIR/lerp-up"
    [ -f "$src_bin" ] || { printf 'error: lerp-up binary not found in %s\n' "$LOCAL_DIR" >&2; exit 1; }
    cp "$src_bin" "$bin_path"
    if [ -f "${src_bin}.sha256" ]; then
        cp "${src_bin}.sha256" "$sha_path"
        verify_sha256 "$bin_path" "$sha_path"
    fi
    verify_signature "$bin_path" "${src_bin}.minisig"
else
    printf 'Fetching %s from %s...\n' "$bin_name" "$RELEASE_BASE"
    if ! fetch "$RELEASE_BASE/${bin_name}.sha256" "$sha_path"; then
        printf 'error: failed to fetch %s.sha256 from %s\n' "$bin_name" "$RELEASE_BASE" >&2
        printf 'If no stable release is published yet, re-run with LERP_TAG=nightly (or --channel nightly) for the rolling nightly build.\n' >&2
        exit 1
    fi
    fetch "$RELEASE_BASE/$bin_name" "$bin_path"
    verify_sha256 "$bin_path" "$sha_path"
    verify_signature "$bin_path" "$RELEASE_BASE/${bin_name}.minisig"
fi

chmod 755 "$bin_path"

# Default to the remote release manifest when invoked as a bare one-liner.
has_source=0
has_channel=0
for arg in "$@"; do
    case "$arg" in
        --manifest|--manifest=*|--local-runtime|--local-runtime=*|--local-desktop|--local-desktop=*)
            has_source=1
            ;;
        --channel|--channel=*)
            has_channel=1
            ;;
    esac
done

run_installer() {
    if [ ! -t 0 ] && ( : < /dev/tty ) 2>/dev/null; then
        "$bin_path" install "$@" < /dev/tty
    else
        "$bin_path" install "$@"
    fi
}

if [ "$REQUIRE_SIGNATURE" -eq 1 ]; then
    set -- --require-signature "$@"
fi
if [ -n "$MINISIGN_PUBKEY" ] && [ ! -f "$MINISIGN_PUBKEY" ]; then
    set -- --minisign-pubkey "$MINISIGN_PUBKEY" "$@"
fi
if [ -n "$CHANNEL" ] && [ "$has_channel" -eq 0 ]; then
    set -- --channel "$CHANNEL" "$@"
fi

if [ "$has_source" -eq 0 ]; then
    if [ -z "$LOCAL_DIR" ]; then
        run_installer --manifest "$RELEASE_BASE/release-manifest.json" "$@"
    elif [ -f "$LOCAL_DIR/release-manifest.json" ]; then
        run_installer --manifest "$LOCAL_DIR/release-manifest.json" "$@"
    else
        run_installer "$@"
    fi
else
    run_installer "$@"
fi
