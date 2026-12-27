#!/usr/bin/env bash
# System installer for Lerp's greetd Wayland greeter (`greeter`).
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
GREETER_ROOT="$(cd -- "$SCRIPT_DIR/.." && pwd)"
LERP_DIR="${LERP_DIR:-$(cd -- "$GREETER_ROOT/.." && pwd)}"
LOOK_DIR="${LERP_LOOK_DIR:-}"

DRY_RUN=0
UNINSTALL=0
NO_ENABLE=0
SEAMLESS_USER=""
ROOT_PREFIX=""
THEME_DIR=""
BIN_DIR_OPT=""

usage() {
    cat <<'EOF'
usage: scripts/install.sh [options]

  --dry-run            print actions without modifying the filesystem
  --bin-dir DIR        target bin directory for greeter binaries (default: /usr/local/bin)
  --greeter-bin PATH   explicit path to built native lerp-greeter binary
  --seamless [USER]    configure greetd [initial_session] for single-user LUKS auto-login
                       (logging out still drops cleanly into the greeter)
  --no-enable          install files and greetd config without enabling greetd.service
  --uninstall          remove greeter files and restore latest /etc/greetd/config.toml backup
  --root DIR           stage installation under DIR (for testing/packaging; implies --no-enable)
EOF
}

GREETER_BIN_OPT=""
while (($#)); do
    case "$1" in
        --dry-run) DRY_RUN=1 ;;
        --uninstall) UNINSTALL=1 ;;
        --no-enable) NO_ENABLE=1 ;;
        --theme)
            shift
            THEME_DIR="${1:?missing --theme argument}"
            ;;
        --greeter-bin)
            shift
            GREETER_BIN_OPT="${1:?missing --greeter-bin path}"
            ;;
        --bin-dir)
            shift
            BIN_DIR_OPT="${1:?missing --bin-dir directory}"
            ;;
        --seamless)
            if (($# >= 2)) && [[ "$2" != --* ]]; then
                SEAMLESS_USER="$2"
                shift
                if [[ -z "$SEAMLESS_USER" ]]; then
                    echo "install: invalid --seamless username" >&2
                    exit 2
                fi
            else
                SEAMLESS_USER="${SUDO_USER:-${USER:-$(id -un)}}"
            fi
            ;;
        --root)
            shift
            ROOT_PREFIX="${1:?missing --root directory}"
            NO_ENABLE=1
            ;;
        -h|--help) usage; exit 0 ;;
        *) echo "install: unknown option: $1" >&2; exit 2 ;;
    esac
    shift
done

if [[ -n "$SEAMLESS_USER" ]]; then
    if [[ "$SEAMLESS_USER" == "." || "$SEAMLESS_USER" == ".." || ! "$SEAMLESS_USER" =~ ^[a-zA-Z0-9._-]+$ ]]; then
        echo "install: invalid --seamless username: $SEAMLESS_USER" >&2
        exit 2
    fi
fi

run_priv() {
    if ((DRY_RUN)); then
        printf '[dry-run]'
        printf ' %q' "$@"
        printf '\n'
        return 0
    fi
    if [[ -n "$ROOT_PREFIX" || "$(id -u)" -eq 0 ]]; then
        "$@"
    else
        sudo "$@"
    fi
}

BIN_DIR_REL="${BIN_DIR_OPT:-/usr/local/bin}"
TARGET_SHARE="${ROOT_PREFIX}/usr/share/lerp-greeter"
TARGET_BIN="${ROOT_PREFIX}${BIN_DIR_REL}"
TARGET_ETC="${ROOT_PREFIX}/etc/lerp-greeter"
TARGET_STATE="${ROOT_PREFIX}/var/lib/lerp-greeter"
TARGET_CACHE="${ROOT_PREFIX}/var/cache/lerp-greeter"
TARGET_GREETD_DIR="${ROOT_PREFIX}/etc/greetd"
TARGET_GREETD_CFG="${TARGET_GREETD_DIR}/config.toml"
TARGET_PAM_DIR="${ROOT_PREFIX}/etc/pam.d"
TARGET_PAM_GREETD="${TARGET_PAM_DIR}/greetd"
TARGET_SESSIONS="${ROOT_PREFIX}/usr/share/wayland-sessions"
TARGET_SYSTEMD_DIR="${ROOT_PREFIX}/etc/systemd/system"
TARGET_SYSTEMD_UNIT="${TARGET_SYSTEMD_DIR}/greetlerp.service"

restore_backup() {
    local target=$1 label=$2 latest="" bak
    for bak in "$target".lerp-backup.*; do
        [[ -f "$bak" ]] && latest="$bak"
    done
    if [[ -n "$latest" ]]; then
        echo "Restoring $label from $latest"
        run_priv cp -a "$latest" "$target"
        return 0
    fi
    return 1
}

relabel_selinux() {
    [[ -z "$ROOT_PREFIX" ]] || return 0
    local restorecon_bin
    restorecon_bin=$(PATH="/usr/sbin:/sbin:$PATH"; command -v restorecon 2>/dev/null || true)
    [[ -n "$restorecon_bin" ]] || return 0
    local -a targets=()
    local p
    for p in "$@"; do
        if ((DRY_RUN)) || [[ -e "$p" ]]; then
            targets+=("$p")
        fi
    done
    ((${#targets[@]} > 0)) || return 0
    run_priv "$restorecon_bin" -RF "${targets[@]}" 2>/dev/null || true
}

label_greetd_selinux() {
    [[ -z "$ROOT_PREFIX" && -n "${GREETD_BIN:-}" ]] || return 0
    # On SELinux-enforcing distros (Fedora, RHEL, openSUSE with SELinux),
    # greetd MUST carry xdm_exec_t so systemd starts it in xdm_t; otherwise
    # unconfined_service_t is denied { transition } to unconfined_t when
    # pam_selinux.so execs the greeter or user session.
    if [[ ! -d /sys/fs/selinux ]]; then
        return 0
    fi
    local real_bin="$GREETD_BIN"
    if [[ -e "$GREETD_BIN" ]]; then
        real_bin=$(readlink -f "$GREETD_BIN" 2>/dev/null || printf '%s' "$GREETD_BIN")
    fi
    local semanage_bin restorecon_bin chcon_bin
    semanage_bin=$(PATH="/usr/sbin:/sbin:$PATH"; command -v semanage 2>/dev/null || true)
    restorecon_bin=$(PATH="/usr/sbin:/sbin:$PATH"; command -v restorecon 2>/dev/null || true)
    chcon_bin=$(PATH="/usr/sbin:/sbin:$PATH"; command -v chcon 2>/dev/null || true)

    local -a patterns=()
    case "$GREETD_BIN:$real_bin" in
        */opt/lerp/*)
            patterns+=('/opt/lerp/releases/[^/]+/runtime/bin/greetd' '/opt/lerp/current/bin/greetd')
            ;;
    esac
    if [[ "$real_bin" == "/usr/lib/greetlerp/bin/greetd" || "$GREETD_BIN" == "/usr/lib/greetlerp/bin/greetd" ]]; then
        patterns+=('/usr/lib/greetlerp/bin/greetd')
    elif [[ "$real_bin" != /opt/lerp/* ]]; then
        patterns+=("$real_bin")
    fi

    local labeled=0
    if [[ -n "$semanage_bin" && -n "$restorecon_bin" ]]; then
        local pat
        for pat in "${patterns[@]}"; do
            run_priv "$semanage_bin" fcontext -a -t xdm_exec_t "$pat" 2>/dev/null \
                || run_priv "$semanage_bin" fcontext -m -t xdm_exec_t "$pat" 2>/dev/null \
                || true
        done
        if ((DRY_RUN)) || [[ -e "$real_bin" ]]; then
            run_priv "$restorecon_bin" -F "$real_bin" 2>/dev/null && labeled=1 || true
        fi
    fi
    if ((!labeled)) && [[ -n "$chcon_bin" ]] && { ((DRY_RUN)) || [[ -e "$real_bin" ]]; }; then
        run_priv "$chcon_bin" -t xdm_exec_t "$real_bin" 2>/dev/null || true
    fi
}

has_agreety() {
    local uninstall_bundled="${LERP_UNINSTALL_BUNDLED:-${UNINSTALL_BUNDLED:-0}}"
    if [[ -n "$ROOT_PREFIX" ]]; then
        [[ -x "${ROOT_PREFIX}/usr/lib/greetlerp/bin/agreety" \
            || ( "$uninstall_bundled" != "1" && -x "${ROOT_PREFIX}/opt/lerp/current/bin/agreety" ) \
            || -x "${ROOT_PREFIX}/usr/bin/agreety" \
            || -x "${ROOT_PREFIX}/usr/local/bin/agreety" ]]
    else
        local cmd_agreety=""
        cmd_agreety=$(command -v agreety 2>/dev/null || true)
        if [[ "$uninstall_bundled" == "1" && "$cmd_agreety" == /opt/lerp/* ]]; then
            cmd_agreety=""
        fi
        [[ -n "${LERP_RUNTIME_PREFIX:-}" && ( "$uninstall_bundled" != "1" || "${LERP_RUNTIME_PREFIX}" != /opt/lerp* ) && -x "${LERP_RUNTIME_PREFIX}/bin/agreety" ]] \
            || [[ -x "/usr/lib/greetlerp/bin/agreety" ]] \
            || [[ "$uninstall_bundled" != "1" && -x "/opt/lerp/current/bin/agreety" ]] \
            || [[ -n "$cmd_agreety" ]]
    fi
}

resolve_greetd_bin() {
    local cand
    if [[ -n "$ROOT_PREFIX" ]]; then
        for cand in \
            "${ROOT_PREFIX}/usr/lib/greetlerp/bin/greetd" \
            "${ROOT_PREFIX}/opt/lerp/current/bin/greetd" \
            "${ROOT_PREFIX}/usr/bin/greetd" \
            "${ROOT_PREFIX}/usr/sbin/greetd" \
            "${ROOT_PREFIX}/sbin/greetd"; do
            if [[ -x "$cand" ]]; then
                printf '%s\n' "${cand#"$ROOT_PREFIX"}"
                return 0
            fi
        done
        return 1
    fi
    for cand in \
        "${LERP_RUNTIME_PREFIX:+$LERP_RUNTIME_PREFIX/bin/greetd}" \
        "/usr/lib/greetlerp/bin/greetd" \
        "/opt/lerp/current/bin/greetd" \
        "/usr/bin/greetd" \
        "/usr/sbin/greetd" \
        "/sbin/greetd"; do
        if [[ -n "$cand" && -x "$cand" ]]; then
            printf '%s\n' "$cand"
            return 0
        fi
    done
    command -v greetd 2>/dev/null || return 1
}

ensure_greeter_user() {
    [[ -z "$ROOT_PREFIX" ]] || return 0
    local cand
    for cand in greeter _greetd greetd; do
        if id -u "$cand" >/dev/null 2>&1; then
            GREETER_USER="$cand"
            return 0
        fi
    done
    local nologin="/usr/sbin/nologin"
    [[ -x "$nologin" ]] || nologin="/sbin/nologin"
    [[ -x "$nologin" ]] || nologin="/bin/false"
    local -a extra_groups=()
    local grp
    for grp in video render input; do
        getent group "$grp" >/dev/null 2>&1 && extra_groups+=("$grp")
    done
    if ((${#extra_groups[@]} > 0)); then
        local IFS=,
        run_priv useradd -r -M -d /var/lib/lerp-greeter -s "$nologin" -G "${extra_groups[*]}" greeter
    else
        run_priv useradd -r -M -d /var/lib/lerp-greeter -s "$nologin" greeter
    fi
    GREETER_USER="greeter"
}

copy_tree() {
    run_priv cp -R --no-preserve=ownership,mode "$1/." "$2/"
}

GREETER_USER="greeter"
if [[ -z "$ROOT_PREFIX" ]]; then
    for cand in greeter _greetd greetd; do
        if id -u "$cand" >/dev/null 2>&1; then
            GREETER_USER="$cand"
            break
        fi
    done
fi

backup_file() {
    local target=$1
    [[ -f "$target" ]] || return 0
    local stamp
    stamp=$(date +%Y%m%d-%H%M%S)
    run_priv cp -a "$target" "$target.lerp-backup.$stamp"
}

wire_greetd_pam() {
    local src="" cand need_auth=1 need_session=1
    for cand in "$TARGET_PAM_GREETD" "${ROOT_PREFIX}/usr/lib/pam.d/greetd" "${ROOT_PREFIX}/lib/pam.d/greetd"; do
        if [[ -r "$cand" ]]; then
            src="$cand"
            break
        fi
    done
    if [[ -z "$src" ]]; then
        [[ -n "${INSTALL_MINIMAL_PAM:-}" ]] || return 0
        local pam_inc="login"
        if [[ -r "${ROOT_PREFIX}/etc/pam.d/system-local-login" || -r "${ROOT_PREFIX}/usr/lib/pam.d/system-local-login" ]]; then
            pam_inc="system-local-login"
        elif [[ -r "${ROOT_PREFIX}/etc/pam.d/common-auth-pc" || -r "${ROOT_PREFIX}/etc/pam.d/postlogin-auth" ]]; then
            pam_inc="suse-common"
        elif [[ -r "${ROOT_PREFIX}/etc/pam.d/common-auth" ]]; then
            pam_inc="common"
        fi
        tmp_pam=$(mktemp "${TMPDIR:-/tmp}/lerp-greetd-pam.XXXXXX")
        if [[ "$pam_inc" == "suse-common" ]]; then
            cat >"$tmp_pam" <<'EOF'
#%PAM-1.0
# Managed by Lerp greeter (scripts/install.sh).
auth       requisite    pam_nologin.so
auth       include      common-auth
-auth      optional     pam_gnome_keyring.so
-auth      optional     pam_kwallet5.so
account    include      common-account
password   include      common-password
session    required     pam_loginuid.so
session    optional     pam_keyinit.so force revoke
session    include      common-session
-session   optional     pam_gnome_keyring.so auto_start
-session   optional     pam_kwallet5.so auto_start
EOF
        elif [[ "$pam_inc" == "common" ]]; then
            cat >"$tmp_pam" <<'EOF'
#%PAM-1.0
# Managed by Lerp greeter (scripts/install.sh).
auth       requisite    pam_nologin.so
@include common-auth
-auth      optional     pam_gnome_keyring.so
-auth      optional     pam_kwallet5.so
@include common-account
session    [success=ok ignore=ignore module_unknown=ignore default=bad] pam_selinux.so close
-session   optional     pam_loginuid.so
session    optional     pam_keyinit.so force revoke
session    required     pam_limits.so
@include common-session
session    [success=ok ignore=ignore module_unknown=ignore default=bad] pam_selinux.so open
-session   optional     pam_gnome_keyring.so auto_start
-session   optional     pam_kwallet5.so auto_start
session    required     pam_env.so readenv=1
session    required     pam_env.so readenv=1 envfile=/etc/default/locale
@include common-password
EOF
        else
            cat >"$tmp_pam" <<EOF
#%PAM-1.0
# Managed by Lerp greeter (scripts/install.sh).
auth       include      $pam_inc
-auth      optional     pam_gnome_keyring.so
-auth      optional     pam_kwallet5.so
account    include      $pam_inc
session    include      $pam_inc
-session   optional     pam_gnome_keyring.so auto_start
-session   optional     pam_kwallet5.so auto_start
EOF
        fi
        run_priv install -d -m 0755 "$TARGET_PAM_DIR"
        run_priv install -m 0644 "$tmp_pam" "$TARGET_PAM_GREETD"
        return 0
    fi

    grep -Eq '^[[:space:]]*-?auth[[:space:]].*pam_gnome_keyring\.so' "$src" && need_auth=0
    grep -Eq '^[[:space:]]*-?session[[:space:]].*pam_gnome_keyring\.so' "$src" && need_session=0
    ((need_auth || need_session)) || return 0

    tmp_pam=$(mktemp "${TMPDIR:-/tmp}/lerp-greetd-pam.XXXXXX")
    local -a pam_lines=()
    local line last_auth=-1 last_session=-1 i
    while IFS= read -r line || [[ -n "$line" ]]; do
        pam_lines+=("$line")
        if [[ "$line" =~ ^[[:space:]]*(-?auth[[:space:]]|@include[[:space:]]+common-auth([[:space:]]|$)) ]]; then
            last_auth=$((${#pam_lines[@]} - 1))
        fi
        if [[ "$line" =~ ^[[:space:]]*(-?session[[:space:]]|@include[[:space:]]+common-session([[:space:]]|$)) ]]; then
            last_session=$((${#pam_lines[@]} - 1))
        fi
    done <"$src"

    {
        for ((i = 0; i < ${#pam_lines[@]}; i++)); do
            printf '%s\n' "${pam_lines[$i]}"
            if ((need_auth && i == last_auth)); then
                printf '%s\n' "-auth      optional     pam_gnome_keyring.so"
                need_auth=0
            fi
            if ((need_session && i == last_session)); then
                printf '%s\n' "-session   optional     pam_gnome_keyring.so auto_start"
                need_session=0
            fi
        done
        if ((need_auth)); then
            printf '%s\n' "-auth      optional     pam_gnome_keyring.so"
        fi
        if ((need_session)); then
            printf '%s\n' "-session   optional     pam_gnome_keyring.so auto_start"
        fi
    } >"$tmp_pam"

    run_priv install -d -m 0755 "$TARGET_PAM_DIR"
    backup_file "$TARGET_PAM_GREETD"
    run_priv install -m 0644 "$tmp_pam" "$TARGET_PAM_GREETD"
}

if ((UNINSTALL)); then
    echo "Removing greeter from ${ROOT_PREFIX:-/}..."
    UNINSTALL_BUNDLED="${LERP_UNINSTALL_BUNDLED:-0}"
    if [[ -f "$TARGET_SYSTEMD_UNIT" ]] && grep -q '^ExecStart=/opt/lerp/' "$TARGET_SYSTEMD_UNIT"; then
        UNINSTALL_BUNDLED=1
    fi
    run_priv rm -rf "$TARGET_SHARE"
    run_priv rm -f "$TARGET_BIN/lerp-greeter" "$TARGET_BIN/lerp-greeter-session" "$TARGET_BIN/lerp-greeter-run" "$TARGET_BIN/lerp-greeter-sync"
    if [[ -f "$TARGET_SYSTEMD_UNIT" ]] && grep -q '^# Managed by Lerp greeter' "$TARGET_SYSTEMD_UNIT"; then
        if [[ -z "$ROOT_PREFIX" ]] && command -v systemctl >/dev/null 2>&1; then
            run_priv systemctl disable greetlerp.service 2>/dev/null || true
        fi
        run_priv rm -f "$TARGET_SYSTEMD_UNIT"
        if [[ -z "$ROOT_PREFIX" ]] && command -v systemctl >/dev/null 2>&1; then
            run_priv systemctl daemon-reload 2>/dev/null || true
        fi
    fi
    if ! restore_backup "$TARGET_GREETD_CFG" "greetd config" \
        && [[ -f "$TARGET_GREETD_CFG" ]] \
        && grep -Eq '^# Managed by Lerp greeter|lerp-greeter-session' "$TARGET_GREETD_CFG"; then
        if has_agreety; then
            echo "No greetd config backup found; reverting $TARGET_GREETD_CFG to agreety fallback."
            tmp_fallback=$(mktemp "${TMPDIR:-/tmp}/lerp-greetd-fallback.XXXXXX")
            trap 'rm -f "$tmp_fallback"' EXIT HUP INT TERM
            cat >"$tmp_fallback" <<EOF
[terminal]
vt = 1

[default_session]
command = "agreety --cmd /bin/sh"
user = "$GREETER_USER"
EOF
            run_priv install -m 0644 "$tmp_fallback" "$TARGET_GREETD_CFG"
        else
            echo "No greetd config backup found and agreety is not installed; removing Lerp-managed $TARGET_GREETD_CFG to avoid referencing deleted /usr/local/bin/lerp-greeter-session."
            echo "Reconfigure /etc/greetd/config.toml or disable greetd.service before rebooting."
            run_priv rm -f "$TARGET_GREETD_CFG"
        fi
    fi
    if ! restore_backup "$TARGET_PAM_GREETD" "greetd PAM config" \
        && [[ -f "$TARGET_PAM_GREETD" ]] \
        && grep -q '^# Managed by Lerp greeter' "$TARGET_PAM_GREETD"; then
        run_priv rm -f "$TARGET_PAM_GREETD"
    fi
    relabel_selinux "$TARGET_GREETD_DIR" "$TARGET_PAM_GREETD"
    echo "Greeter removed. State and cache under $TARGET_STATE and $TARGET_CACHE were preserved."
    exit 0
fi

HYPR_SRC="$GREETER_ROOT/config/hyprland.lua"
SESSION_BIN_SRC="$GREETER_ROOT/bin/lerp-greeter-session"
RUN_BIN_SRC="$GREETER_ROOT/bin/lerp-greeter-run"
SYNC_BIN_SRC="$GREETER_ROOT/bin/lerp-greeter-sync"
DESKTOP_SRC="$LERP_DIR/applications/lerp-session.desktop"

GREETER_BIN_SRC=""
if [[ -n "$ROOT_PREFIX" ]]; then
    for cand in \
        "${GREETER_BIN_OPT:-}" \
        "${LERP_GREETER_BIN:-}" \
        "${LERP_RUNTIME_PREFIX:+${ROOT_PREFIX}${LERP_RUNTIME_PREFIX}/bin/lerp-greeter}" \
        "${ROOT_PREFIX}/opt/lerp/current/bin/lerp-greeter" \
        "$GREETER_ROOT/build/lerp-greeter"; do
        if [[ -n "$cand" && -x "$cand" && -f "$cand" ]]; then
            GREETER_BIN_SRC="$cand"
            break
        elif [[ "$cand" == /opt/lerp/* && -x "${ROOT_PREFIX}${cand}" && -f "${ROOT_PREFIX}${cand}" ]]; then
            GREETER_BIN_SRC="${ROOT_PREFIX}${cand}"
            break
        fi
    done
else
    for cand in \
        "${GREETER_BIN_OPT:-}" \
        "${LERP_GREETER_BIN:-}" \
        "${LERP_RUNTIME_PREFIX:+$LERP_RUNTIME_PREFIX/bin/lerp-greeter}" \
        /opt/lerp/current/bin/lerp-greeter \
        "$GREETER_ROOT/build/lerp-greeter" \
        "${HOME:-/nonexistent}/.local/bin/lerp-greeter" \
        /usr/local/bin/lerp-greeter \
        /usr/bin/lerp-greeter; do
        if [[ -n "$cand" && -x "$cand" && -f "$cand" ]]; then
            GREETER_BIN_SRC="$cand"
            break
        fi
    done
fi
# Legacy --theme option accepted for backwards compatibility (unused).
: "$THEME_DIR"

for req in "$HYPR_SRC" "$SESSION_BIN_SRC" "$RUN_BIN_SRC" "$SYNC_BIN_SRC"; do
    [[ -r "$req" ]] || { echo "install: missing required source file: $req" >&2; exit 1; }
done

if [[ -z "$GREETER_BIN_SRC" && -z "$ROOT_PREFIX" && ! "$DRY_RUN" -eq 1 ]]; then
    echo "install: native lerp-greeter binary not found; build it first with: cmake -S $GREETER_ROOT -B $GREETER_ROOT/build && cmake --build $GREETER_ROOT/build -j" >&2
    exit 1
fi

if [[ -z "$ROOT_PREFIX" ]]; then
    _rt_path=""
    for _rt_bin in \
        "${LERP_RUNTIME_PREFIX:+$LERP_RUNTIME_PREFIX/bin}" \
        /usr/libexec/lerp \
        /usr/lib64/hyprlerp/bin \
        /usr/lib/hyprlerp/bin \
        /usr/lib64/greetlerp/bin \
        /usr/lib/greetlerp/bin \
        /opt/lerp/current/bin; do
        if [[ -n "$_rt_bin" && -d "$_rt_bin" ]]; then
            _rt_path="${_rt_path:+$_rt_path:}$_rt_bin"
        fi
    done
    PATH="${_rt_path:+$_rt_path:}/usr/local/sbin:/usr/local/bin:/usr/sbin:/sbin:$PATH"
    missing=()
    for cmd in greetd Hyprland jq; do
        command -v "$cmd" >/dev/null 2>&1 || missing+=("$cmd")
    done
    if ((${#missing[@]} > 0)); then
        echo "install: missing required commands: ${missing[*]}" >&2
        echo "Install greetd, jq, and Hyprland first." >&2
        if ((!DRY_RUN)); then
            exit 1
        fi
    fi
fi

GREETD_BIN=$(resolve_greetd_bin || true)
GREETD_UNIT="greetd.service"
INSTALL_MINIMAL_PAM=""
if [[ -e "${ROOT_PREFIX}/usr/lib/systemd/system/greetlerp.service" ]]; then
    GREETD_UNIT="greetlerp.service"
    INSTALL_MINIMAL_PAM=1
elif [[ "$GREETD_BIN" == "/opt/lerp/current/bin/greetd" ]] \
    || { [[ -z "$ROOT_PREFIX" && -n "${LERP_RUNTIME_PREFIX:-}" && "$GREETD_BIN" == "${LERP_RUNTIME_PREFIX}/bin/greetd" ]]; }; then
    GREETD_UNIT="greetlerp.service"
    INSTALL_MINIMAL_PAM=1
fi
ensure_greeter_user

run_priv install -d -m 0755 "$TARGET_SHARE" "$TARGET_BIN" "$TARGET_ETC" "$TARGET_SESSIONS"
run_priv rm -rf "$TARGET_SHARE"
run_priv install -d -m 0755 "$TARGET_SHARE"
run_priv install -m 0644 "$HYPR_SRC" "$TARGET_SHARE/hyprland.lua"

# Install MacOS-Like-Dark cursors into $TARGET_SHARE/icons so the unprivileged greeter
# user gets the same cursor on every machine without reading user $HOME.
cursor_src=""
for cand in \
    "${LERP_GREETER_ICONS_SRC:-}" \
    "$GREETER_ROOT/../../../../assets/share/icons/MacOS-Like-Dark" \
    "${LERP_RUNTIME_PREFIX:+$LERP_RUNTIME_PREFIX/../assets/share/icons/MacOS-Like-Dark}" \
    "${XDG_DATA_HOME:-${HOME:-/nonexistent}/.local/share}/icons/MacOS-Like-Dark" \
    "${ROOT_PREFIX}/usr/local/share/icons/MacOS-Like-Dark" \
    "${ROOT_PREFIX}/usr/share/icons/MacOS-Like-Dark"; do
    if [[ -n "$cand" ]] && { [[ -d "$cand/cursors" ]] || [[ -d "$cand/cursors_scalable" ]]; }; then
        if command -v readlink >/dev/null 2>&1; then
            cursor_src=$(readlink -f -- "$cand" 2>/dev/null || printf '%s' "$cand")
        else
            cursor_src="$cand"
        fi
        break
    fi
done
if [[ -n "$cursor_src" ]]; then
    run_priv install -d -m 0755 "$TARGET_SHARE/icons/MacOS-Like-Dark"
    for item in index.theme COPYING AUTHORS cursors cursors_scalable hyprcursors manifest.hl; do
        if [[ -e "$cursor_src/$item" ]]; then
            run_priv cp -RP --no-preserve=ownership,mode "$cursor_src/$item" "$TARGET_SHARE/icons/MacOS-Like-Dark/"
        fi
    done
fi

run_priv chmod -R u=rwX,go=rX "$TARGET_SHARE"
if [[ -z "$ROOT_PREFIX" ]]; then
    run_priv chown -R root:root "$TARGET_SHARE"
fi
if [[ -n "$GREETER_BIN_SRC" ]]; then
    if [[ "$GREETER_BIN_SRC" == /opt/lerp/* ]]; then
        # Symlink bundled /opt/lerp binaries so $ORIGIN/../lib resolves into /opt/lerp/current/lib
        # and atomic lerp-up updates propagate to the greeter automatically.
        run_priv ln -sfn "$GREETER_BIN_SRC" "$TARGET_BIN/lerp-greeter"
    elif [[ -n "$ROOT_PREFIX" && "$GREETER_BIN_SRC" == "${ROOT_PREFIX}/opt/lerp/"* ]]; then
        run_priv ln -sfn "${GREETER_BIN_SRC#"$ROOT_PREFIX"}" "$TARGET_BIN/lerp-greeter"
    else
        run_priv install -m 0755 "$GREETER_BIN_SRC" "$TARGET_BIN/lerp-greeter"
    fi
fi
run_priv install -m 0755 "$SESSION_BIN_SRC" "$TARGET_BIN/lerp-greeter-session"
run_priv install -m 0755 "$RUN_BIN_SRC" "$TARGET_BIN/lerp-greeter-run"
run_priv install -m 0755 "$SYNC_BIN_SRC" "$TARGET_BIN/lerp-greeter-sync"

if [[ -r "$DESKTOP_SRC" && ! -f "$TARGET_SESSIONS/lerp.desktop" && ! -f "$TARGET_SESSIONS/hyprlerp.desktop" && ! -f "$TARGET_SESSIONS/lerp-session.desktop" ]]; then
    run_priv install -m 0644 "$DESKTOP_SRC" "$TARGET_SESSIONS/lerp-session.desktop"
fi

run_priv install -d -m 0750 "$TARGET_STATE"
run_priv install -d -m 0755 "$TARGET_CACHE" "$TARGET_CACHE/users"
if [[ -z "$ROOT_PREFIX" ]] && id -u "$GREETER_USER" >/dev/null 2>&1; then
    greeter_group=$(id -gn "$GREETER_USER")
    run_priv chown "${GREETER_USER}:${greeter_group}" "$TARGET_STATE"
fi

tmp_cfg=$(mktemp "${TMPDIR:-/tmp}/lerp-greetd.XXXXXX")
tmp_pam=""
tmp_unit=""
trap 'rm -f "$tmp_cfg" "$tmp_pam" "$tmp_unit"' EXIT HUP INT TERM

{
    cat <<'EOF'
# Managed by Lerp greeter (scripts/install.sh).
[terminal]
vt = next
seamless = true

EOF
    if [[ -n "$SEAMLESS_USER" ]]; then
        seamless_cmd="Hyprland"
        if [[ -x "${ROOT_PREFIX}/usr/bin/hyprlerp-session" ]]; then
            seamless_cmd="/usr/bin/hyprlerp-session"
        elif [[ -x "${ROOT_PREFIX}/usr/local/bin/hyprlerp-session" ]]; then
            seamless_cmd="/usr/local/bin/hyprlerp-session"
        elif [[ -x "${ROOT_PREFIX}/usr/bin/start-hyprland" ]]; then
            seamless_cmd="start-hyprland"
        fi
        cat <<EOF
[initial_session]
command = "$seamless_cmd"
user = "$SEAMLESS_USER"

EOF
    fi
    cat <<EOF
[default_session]
command = "${BIN_DIR_REL}/lerp-greeter-session"
user = "$GREETER_USER"
EOF
} >"$tmp_cfg"

run_priv install -d -m 0755 "$TARGET_GREETD_DIR"
if [[ -f "$TARGET_GREETD_CFG" ]] && ! grep -q '^# Managed by Lerp greeter' "$TARGET_GREETD_CFG"; then
    backup_file "$TARGET_GREETD_CFG"
fi
run_priv install -m 0644 "$tmp_cfg" "$TARGET_GREETD_CFG"
if [[ "$GREETD_UNIT" == "greetlerp.service" && ! -e "${ROOT_PREFIX}/usr/lib/systemd/system/greetlerp.service" && -n "$GREETD_BIN" ]]; then
    tmp_unit=$(mktemp "${TMPDIR:-/tmp}/lerp-greetlerp-unit.XXXXXX")
    cat >"$tmp_unit" <<EOF
# Managed by Lerp greeter (scripts/install.sh).
[Unit]
Description=Greeter daemon (greetlerp)
After=systemd-user-sessions.service systemd-logind.service accounts-daemon.service plymouth-quit-wait.service
After=getty@tty1.service kmsconvt@tty1.service
Conflicts=greetd.service gdm.service sddm.service getty@tty1.service kmsconvt@tty1.service
PartOf=graphical.target
OnFailure=plymouth-quit.service
StartLimitBurst=5
StartLimitIntervalSec=30

[Service]
Type=simple
ExecStart=${GREETD_BIN}
KillMode=mixed
IgnoreSIGPIPE=no
SendSIGHUP=yes
TimeoutStopSec=30s
KeyringMode=shared
Restart=always
RestartSec=1

[Install]
Alias=display-manager.service
EOF
    run_priv install -d -m 0755 "$TARGET_SYSTEMD_DIR"
    run_priv install -m 0644 "$tmp_unit" "$TARGET_SYSTEMD_UNIT"
    rm -f "$tmp_unit"
fi
wire_greetd_pam
relabel_selinux \
    "$TARGET_SHARE" \
    "$TARGET_ETC" \
    "$TARGET_GREETD_DIR" \
    "$TARGET_BIN/lerp-greeter" \
    "$TARGET_BIN/lerp-greeter-session" \
    "$TARGET_BIN/lerp-greeter-run" \
    "$TARGET_BIN/lerp-greeter-sync" \
    "$TARGET_STATE" \
    "$TARGET_CACHE" \
    "$TARGET_PAM_GREETD" \
    "$TARGET_SYSTEMD_UNIT" \
    "$TARGET_SESSIONS/lerp-session.desktop"
if [[ "$GREETD_UNIT" == "greetlerp.service" ]]; then
    label_greetd_selinux
fi

if ((!NO_ENABLE)) && [[ -z "$ROOT_PREFIX" ]] && command -v systemctl >/dev/null 2>&1; then
    conflicts=()
    dm_checks=(sddm gdm lightdm ly lxdm)
    [[ "$GREETD_UNIT" == "greetlerp.service" ]] && dm_checks+=(greetd)
    for dm in "${dm_checks[@]}"; do
        if systemctl is-enabled --quiet "${dm}.service" 2>/dev/null; then
            conflicts+=("${dm}.service")
        fi
    done
    if ((${#conflicts[@]} > 0)); then
        echo "Warning: conflicting display manager(s) enabled: ${conflicts[*]}" >&2
        echo "Disable them first, then reboot to switch cleanly (do not use --now from an active desktop):" >&2
        echo "  sudo systemctl disable ${conflicts[*]} && sudo systemctl enable ${GREETD_UNIT}" >&2
    else
        run_priv systemctl enable "$GREETD_UNIT"
        if [[ "$(systemctl get-default 2>/dev/null || true)" == "multi-user.target" ]]; then
            run_priv systemctl set-default graphical.target
        fi
    fi
fi

echo "Greeter install complete."
echo "Optional: run 'lerp-greeter-sync' (or 'lerp-greeter-sync --system') to mirror wallpaper, avatar, and monitor/input settings."
