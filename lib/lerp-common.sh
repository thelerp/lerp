# Shared POSIX sh helpers for Lerp scripts.
# Sourced by bin/*, install.sh, scripts/export.sh, compositor/*, and hypr-lerp scripts.

# Locate lerp-dev: LERP_DEV > PATH/repo > optional build via tools/build-dev.sh.
# Usage: lerp_find_dev [repo_root] [auto_build=0] [prefer_repo=0]
lerp_find_dev() {
    _root=${1:-}
    _build=${2:-0}
    _prefer_repo=${3:-0}
    if [ -n "${LERP_DEV:-}" ]; then
        [ -x "$LERP_DEV" ] || return 1
        printf '%s' "$LERP_DEV"
        return 0
    fi
    if [ "$_prefer_repo" = 1 ] && [ -n "$_root" ] && [ -x "$_root/build/tools/lerp-dev" ]; then
        printf '%s' "$_root/build/tools/lerp-dev"
        return 0
    fi
    _found=$(command -v lerp-dev 2>/dev/null || true)
    if [ -n "$_found" ] && [ -x "$_found" ]; then
        printf '%s' "$_found"
        return 0
    fi
    if [ -n "${LERP_RUNTIME_PREFIX:-}" ] && [ -x "$LERP_RUNTIME_PREFIX/bin/lerp-dev" ]; then
        printf '%s' "$LERP_RUNTIME_PREFIX/bin/lerp-dev"
        return 0
    fi
    for _cand in \
        "/usr/libexec/lerp/lerp-dev" \
        "/usr/lib/lerp/lerp-dev" \
        "/opt/lerp/current/bin/lerp-dev"; do
        if [ -x "$_cand" ]; then
            printf '%s' "$_cand"
            return 0
        fi
    done
    if [ -n "$_root" ] && [ -x "$_root/build/tools/lerp-dev" ]; then
        printf '%s' "$_root/build/tools/lerp-dev"
        return 0
    fi
    if [ "$_build" = 1 ] && [ -n "$_root" ] && [ -x "$_root/tools/build-dev.sh" ]; then
        "$_root/tools/build-dev.sh" >/dev/null 2>&1 || return 1
        [ -x "$_root/build/tools/lerp-dev" ] || return 1
        printf '%s' "$_root/build/tools/lerp-dev"
        return 0
    fi
    return 1
}

# Read a scalar key from a TOML file, optionally scoped to [want_section]
# or root + [default_section]. Uses lerp-dev when available.
# Usage: lerp_toml_get <file> <key> [want_section] [default_section]
lerp_toml_get() {
    _file=$1
    _key=$2
    _want=${3:-}
    _def=${4:-}
    [ -f "$_file" ] || return 1
    _dev=$(lerp_find_dev "${REPO_ROOT:-}" 0 0 2>/dev/null || true)
    if [ -n "$_dev" ]; then
        if [ -n "$_want" ]; then
            "$_dev" toml-get "$_file" "$_want.$_key" && return 0
        elif [ -n "$_def" ]; then
            "$_dev" toml-get "$_file" "$_key" "$_def.$_key" && return 0
        else
            "$_dev" toml-get "$_file" "$_key" && return 0
        fi
        return 1
    fi
    awk -v key="$_key" -v want="$_want" -v def="$_def" '
        BEGIN { section = "" }
        {
            line = $0
            sub(/^[[:space:]]+/, "", line)
            if (line ~ /^#/ || line == "") next
            if (line ~ /^\[/) {
                sub(/[[:space:]]*#.*$/, "", line)
                sub(/[[:space:]]+$/, "", line)
                section = line
                next
            }
            if (want != "") {
                if (section != "[" want "]") next
            } else if (def != "") {
                if (section != "" && section != "[" def "]") next
            } else if (section != "") {
                next
            }
            if (match(line, "^" key "[[:space:]]*=")) {
                val = substr(line, RLENGTH + 1)
                sub(/^[[:space:]]+/, "", val)
                if (substr(val, 1, 1) == "\"") {
                    sub(/^"/, "", val)
                    sub(/".*$/, "", val)
                } else if (substr(val, 1, 1) == "\047") {
                    sub(/^\047/, "", val)
                    sub(/\047.*$/, "", val)
                } else {
                    sub(/[[:space:]]*#.*$/, "", val)
                    sub(/[[:space:]]+$/, "", val)
                }
                print val
                found = 1
                exit 0
            }
        }
        END { exit (found ? 0 : 1) }
    ' "$_file"
}

# Print the live Hyprland instance signature found under <runtime_dir>/hypr.
lerp_find_hypr_sig() {
    _rt=${1:-${XDG_RUNTIME_DIR:-/run/user/$(id -u)}}
    _found=""
    for _dir in "$_rt/hypr/"*; do
        [ -S "$_dir/.socket.sock" ] && _found=${_dir##*/}
    done
    [ -n "$_found" ] || return 1
    printf '%s' "$_found"
}

# Symlink <qml_root>/UI -> <ui_src> when <ui_src>/qmldir exists.
# If force=0, leaves an existing working <qml_root>/UI/qmldir untouched.
lerp_link_ui() {
    _src=$1
    _qml_root=$2
    _force=${3:-1}
    [ -f "$_src/qmldir" ] || return 1
    if [ "$_force" = 0 ] && [ -e "$_qml_root/UI/qmldir" ]; then
        return 0
    fi
    mkdir -p -- "$_qml_root" 2>/dev/null || return 1
    ln -sfn -- "$_src" "$_qml_root/UI"
}

# Start a command detached from the current session.
lerp_start_detached() {
    if command -v setsid >/dev/null 2>&1; then
        setsid "$@" </dev/null >/dev/null 2>&1 &
    else
        nohup "$@" </dev/null >/dev/null 2>&1 &
    fi
}

# Print PIDs owned by <uid> matching an ERE; empty output when none match.
lerp_match_pids() {
    command -v pgrep >/dev/null 2>&1 || return 0
    pgrep -u "$1" -f "$2" 2>/dev/null || :
}

# Poll until no process owned by <uid> matches <ere>; <max_tenths> is 0.1 s waits.
lerp_wait_pids_gone() {
    _lwp_uid=$1
    _lwp_re=$2
    _lwp_max=${3:-30}
    _lwp_waits=0
    while [ -n "$(lerp_match_pids "$_lwp_uid" "$_lwp_re")" ]; do
        [ "$_lwp_waits" -lt "$_lwp_max" ] || return 1
        sleep 0.1
        _lwp_waits=$((_lwp_waits + 1))
    done
    return 0
}

# Stop processes matching <ere> with SIGTERM, escalating to SIGKILL if needed.
lerp_stop_matching() {
    _lsm_uid=$1
    _lsm_re=$2
    _lsm_term=${3:-30}
    _lsm_kill=${4:-10}
    _lsm_pids=$(lerp_match_pids "$_lsm_uid" "$_lsm_re")
    [ -n "$_lsm_pids" ] || return 0
    for _lsm_pid in $_lsm_pids; do
        kill -TERM "$_lsm_pid" 2>/dev/null || :
    done
    lerp_wait_pids_gone "$_lsm_uid" "$_lsm_re" "$_lsm_term" && return 0
    _lsm_pids=$(lerp_match_pids "$_lsm_uid" "$_lsm_re")
    [ -n "$_lsm_pids" ] || return 0
    for _lsm_pid in $_lsm_pids; do
        kill -KILL "$_lsm_pid" 2>/dev/null || :
    done
    lerp_wait_pids_gone "$_lsm_uid" "$_lsm_re" "$_lsm_kill"
}

# Stop the supervisor and shell safely, then relaunch via lerp-start.
lerp_restart_shell() {
    _lrs_name=${1:-${LERP_NAME:-Lerp}}
    _lrs_bin=${2:-${XDG_BIN_HOME:-${HOME:-}/.local/bin}}
    _lrs_uid=$(id -u)
    _lrs_sup_re='(^|/)lerp-start( |$)'
    _lrs_shell_re="(^|/)(qs|quickshell)( .*)? (-c|--config) $_lrs_name( |\$)"

    lerp_stop_matching "$_lrs_uid" "$_lrs_sup_re" 30 10 || :
    lerp_stop_matching "$_lrs_uid" '(^|/)lerp-shell( |$)' 30 10 || :
    lerp_stop_matching "$_lrs_uid" "$_lrs_shell_re" 30 10 || return 1

    _lrs_launcher=$_lrs_bin/lerp-start
    if [ ! -f "$_lrs_launcher" ]; then
        _lrs_launcher=$(command -v lerp-start 2>/dev/null || true)
    fi
    if [ -n "$_lrs_launcher" ] && [ -f "$_lrs_launcher" ]; then
        lerp_start_detached sh "$_lrs_launcher" "$_lrs_name"
    fi
}

# Start awww-daemon if needed and wait until `awww query` responds.
# Usage: lerp_awww_wait [max_polls=10] [interval=0.3]
lerp_awww_wait() {
    _max=${1:-10}
    _interval=${2:-0.3}
    awww query >/dev/null 2>&1 && return 0
    if ! command -v pgrep >/dev/null 2>&1 || ! pgrep -x awww-daemon >/dev/null 2>&1; then
        lerp_start_detached awww-daemon
    fi
    _i=0
    while [ "$_i" -lt "$_max" ]; do
        sleep "$_interval"
        awww query >/dev/null 2>&1 && return 0
        _i=$((_i + 1))
    done
    return 1
}

# Locate the Lerp repository checkout root.
# Usage: lerp_find_root [script_path] [state_dir]
lerp_find_root() {
    _script=${1:-}
    if [ -n "${2:-}" ]; then
        _state_dir=$2
    elif [ -n "${XDG_STATE_HOME:-}" ]; then
        _state_dir=$XDG_STATE_HOME/lerp
    elif [ -n "${HOME:-}" ]; then
        _state_dir=$HOME/.local/state/lerp
    else
        _state_dir=""
    fi
    if [ -n "${LERP_ROOT:-}" ]; then
        [ -f "$LERP_ROOT/manifest.toml" ] && [ -f "$LERP_ROOT/install.sh" ] || return 1
        printf '%s' "$LERP_ROOT"
        return 0
    fi
    if [ -n "$_state_dir" ] && [ -f "$_state_dir/repo-root" ]; then
        _cand=$(sed -n '1p' "$_state_dir/repo-root" 2>/dev/null || true)
        if [ -n "$_cand" ] && [ -f "$_cand/manifest.toml" ] && [ -f "$_cand/install.sh" ]; then
            printf '%s' "$_cand"
            return 0
        fi
    fi
    if [ -n "$_script" ]; then
        case "$_script" in
            */*) ;;
            *) _script=$(command -v "$_script" 2>/dev/null || printf '%s' "$_script") ;;
        esac
        if command -v readlink >/dev/null 2>&1; then
            _resolved=$(readlink -f -- "$_script" 2>/dev/null || true)
            [ -n "$_resolved" ] && _script=$_resolved
        fi
        _dir=$(CDPATH='' cd -- "$(dirname -- "$_script")" 2>/dev/null && pwd || true)
        if [ -n "$_dir" ]; then
            _cand=$(dirname -- "$_dir")
            if [ -f "$_cand/manifest.toml" ] && [ -f "$_cand/install.sh" ]; then
                printf '%s' "$_cand"
                return 0
            fi
        fi
    fi
    if command -v git >/dev/null 2>&1; then
        _cand=$(git rev-parse --show-toplevel 2>/dev/null || true)
        if [ -n "$_cand" ] && [ -f "$_cand/manifest.toml" ] && [ -f "$_cand/install.sh" ]; then
            printf '%s' "$_cand"
            return 0
        fi
    fi
    return 1
}

# Resolve the sibling hyprlerp compositor checkout directory.
# Usage: lerp_find_hyprlerp <compositor_dir>
lerp_find_hyprlerp() {
    _here=$1
    if [ -n "${HYPRLERP_DIR:-}" ]; then
        printf '%s' "$HYPRLERP_DIR"
    elif [ -n "${HYPRLERP_SRC:-}" ]; then
        printf '%s' "$HYPRLERP_SRC"
    elif [ -d "$_here/../../hyprlerp" ] || [ ! -d "$HOME/git/lerp/hyprlerp" ]; then
        printf '%s' "$_here/../../hyprlerp"
    else
        printf '%s' "$HOME/git/lerp/hyprlerp"
    fi
}

# Append <dir> to PATH/QML_IMPORT_PATH when <dir> exists and is not already listed.
lerp_append_existing_qml() {
    [ -n "${1:-}" ] && [ -d "$1" ] || return 0
    case ":${QML_IMPORT_PATH:-}:" in
        *":$1:"*) ;;
        *) QML_IMPORT_PATH="${QML_IMPORT_PATH:+$QML_IMPORT_PATH:}$1" ;;
    esac
}

# Return 0 when a real systemd --user instance is reachable (immune to stub
# test shims that do not report running/degraded/starting).
lerp_systemd_user_active() {
    [ "${LERP_NO_SYSTEMD:-0}" != 1 ] || return 1
    command -v systemctl >/dev/null 2>&1 || return 1
    _sd_state=$(systemctl --user is-system-running 2>/dev/null || true)
    case "$_sd_state" in
        running|degraded|starting) return 0 ;;
        *) return 1 ;;
    esac
}

# Ensure ~/.config/systemd/user/lerp-session.target and lerp-shell.service exist
# and point to <start_bin>. Reloads the user daemon only when a unit file changes.
lerp_ensure_shell_unit() {
    _start_bin=$1
    _cfg=${XDG_CONFIG_HOME:-$HOME/.config}
    _udir="$_cfg/systemd/user"
    mkdir -p "$_udir" 2>/dev/null || return 1

    _changed=0
    _target="$_udir/lerp-session.target"
    _new_target=$(cat <<'EOF'
[Unit]
Description=Lerp Wayland compositor session
BindsTo=graphical-session.target
Wants=graphical-session-pre.target lerp-settingsd.service lerpkit-pool.service
After=graphical-session-pre.target lerp-settingsd.service
EOF
)
    _old_target=""
    [ -f "$_target" ] && _old_target=$(cat "$_target" 2>/dev/null || true)
    if [ "$_new_target" != "$_old_target" ]; then
        printf '%s\n' "$_new_target" > "$_target" || return 1
        _changed=1
    fi

    _unit="$_udir/lerp-shell.service"
    _new=$(cat <<EOF
[Unit]
Description=Lerp Desktop Shell
PartOf=lerp-session.target
After=lerp-session.target
ConditionEnvironment=WAYLAND_DISPLAY

[Service]
Type=notify
NotifyAccess=main
ExecStart=$_start_bin --systemd
Restart=always
RestartSec=1
RestartSteps=5
RestartMaxDelaySec=10
StartLimitIntervalSec=0
WatchdogSec=15
TimeoutStartSec=25
TimeoutStopSec=5
KillMode=process
OOMScoreAdjust=-500
Slice=session.slice

[Install]
WantedBy=lerp-session.target
EOF
)
    _old=""
    [ -f "$_unit" ] && _old=$(cat "$_unit" 2>/dev/null || true)
    if [ "$_new" != "$_old" ]; then
        printf '%s\n' "$_new" > "$_unit" || return 1
        _changed=1
    fi

    if [ "$_changed" = 1 ]; then
        systemctl --user daemon-reload 2>/dev/null || true
    fi
    return 0
}
