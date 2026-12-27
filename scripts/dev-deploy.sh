#!/usr/bin/env bash
# Unified, atomic, pre-flight-gated deployment for the Lerp desktop stack.
#
# Solves split-brain installs (~/.local vs /usr/local), silent LerpKit ABI
# mismatches, and unverified greeter/compositor breakage by staging the entire
# stack into one immutable release bundle under /opt/lerp/releases/<stamp>,
# verifying every binary & config (including as user `greeter`), and atomically
# flipping /opt/lerp/current (preserving /opt/lerp/previous for auto-rollback).
#
# Usage:
#   lerp-dev-deploy                Smart incremental build + atomic deploy
#   lerp-dev-deploy --all          Force rebuild every component + deploy
#   lerp-dev-deploy --only a,b     Force rebuild named components (+ ABI cascades)
#   lerp-dev-deploy --rollback     Atomically swap /opt/lerp/current <-> previous
#   lerp-dev-deploy --verify-only  Run full pre-flight audit on /opt/lerp/current
#   lerp-dev-deploy --skip-tests   Skip ctest (still runs full ABI/ldd/config gate)
set -euo pipefail

SCRIPT_REAL="$(readlink -f "${BASH_SOURCE[0]}")"
WS_ROOT="${LERP_WORKSPACE:-$(cd -- "$(dirname -- "$SCRIPT_REAL")/../.." && pwd)}"
OPT_ROOT="/opt/lerp"
RELEASES_DIR="${OPT_ROOT}/releases"
CURRENT_LINK="${OPT_ROOT}/current"
PREVIOUS_LINK="${OPT_ROOT}/previous"
GREETER_USER="${LERP_GREETER_USER:-greeter}"
KEEP_RELEASES=3

FORCE_ALL=0
SKIP_TESTS=0
VERIFY_ONLY=0
DO_ROLLBACK=0
ONLY_LIST=""
NPROC="$(nproc 2>/dev/null || echo 4)"

usage() {
  sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//'
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --all)         FORCE_ALL=1 ;;
    --skip-tests)  SKIP_TESTS=1 ;;
    --verify-only) VERIFY_ONLY=1 ;;
    --rollback)    DO_ROLLBACK=1 ;;
    --only)        shift; ONLY_LIST="${1:-}" ;;
    --only=*)      ONLY_LIST="${1#*=}" ;;
    -h|--help)     usage; exit 0 ;;
    *)             echo "lerp-dev-deploy: unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
  shift
done

log()  { printf '\033[1;36m[deploy]\033[0m %s\n' "$*"; }
ok()   { printf '\033[1;32m[  ok  ]\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m[ warn ]\033[0m %s\n' "$*" >&2; }
die()  { printf '\033[1;31m[ fail ]\033[0m %s\n' "$*" >&2; exit 1; }

prime_sudo() {
  if [[ -n "${LERP_SUDO_PASS_FILE:-}" && -r "${LERP_SUDO_PASS_FILE}" ]]; then
    sudo -S -p '' -v < "${LERP_SUDO_PASS_FILE}"
  else
    sudo -v
  fi
}

# Deterministic source fingerprint for a git repo/subdir (HEAD + tracked/untracked diff).
repo_fingerprint() {
  local dir="$1"
  local sub="${2:-.}"
  if [[ ! -d "$dir" ]]; then
    echo "missing"
    return
  fi
  (
    cd "$dir"
    local head status diff_hash
    head="$(git rev-parse HEAD 2>/dev/null || echo nogit)"
    status="$(git status --porcelain -- "$sub" 2>/dev/null || true)"
    if [[ -n "$status" ]]; then
      diff_hash="$( (git diff HEAD -- "$sub" 2>/dev/null; printf '%s\n' "$status") | sha256sum | cut -c1-12 )"
    else
      diff_hash="clean"
    fi
    printf '%s-%s\n' "${head:0:12}" "$diff_hash"
  )
}

core_headers_hash() {
  (
    cd "${WS_ROOT}/lerp/core"
    find . -maxdepth 4 \( -name '*.h' -o -name '*.hpp' \) -not -path '*/build/*' -not -path '*/tests/*' | sort | xargs -r sha256sum | sha256sum | cut -c1-12
  )
}

lerpkit_abi_tag_from_build() {
  local cfg="${WS_ROOT}/lerpkit/build/LerpKitConfig.cmake"
  if [[ -r "$cfg" ]]; then
    sed -n 's/^set(LERPKIT_ABI_TAG "\([^"]*\)")/\1/p' "$cfg" | head -1
  fi
}

in_only_list() {
  local name="$1"
  [[ -z "$ONLY_LIST" ]] && return 1
  case ",${ONLY_LIST}," in
    *",${name},"*) return 0 ;;
    *) return 1 ;;
  esac
}

# Read key=value from current release manifest if present.
declare -A PREV_MANIFEST=()
load_manifest() {
  local mf="${CURRENT_LINK}/.manifest"
  [[ -r "$mf" ]] || return 0
  while IFS='=' read -r k v; do
    [[ -n "$k" && "$k" != \#* ]] && PREV_MANIFEST["$k"]="$v"
  done < "$mf"
}

need_build() {
  local name="$1"
  local fp="$2"
  local build_dir="$3"
  [[ "$FORCE_ALL" -eq 1 ]] && return 0
  in_only_list "$name" && return 0
  [[ ! -d "$build_dir" || ! -f "$build_dir/CMakeCache.txt" ]] && return 0
  [[ "${PREV_MANIFEST[$name]:-}" != "$fp" ]] && return 0
  return 1
}

# Run pre-flight verification on a release directory (staged or current).
verify_release() {
  local rel="$1"
  log "Running pre-flight verification gate on ${rel} ..."
  [[ -d "$rel" ]] || die "release directory does not exist: $rel"

  # 1. Required core binaries must exist and be executable.
  local req_bins=(
    bin/Hyprland
    bin/hyprctl
    bin/start-hyprland
    bin/hyprlerp-session
    bin/lerp-greeter
    bin/lerp-lock
    bin/lerp-greeter-session
    bin/lerp-greeter-run
    bin/lerp-shell
    bin/lerp-settingsd
    bin/lerp-config-ctl
    bin/lerpkit-pool
    bin/lerpkit-worker
    bin/lerpkit-launch
  )
  for b in "${req_bins[@]}"; do
    [[ -x "${rel}/${b}" ]] || die "missing required executable: ${rel}/${b}"
  done

  # 2. Verify greeter binaries & config strictly as user `greeter` (exact greetd environment).
  if id "$GREETER_USER" >/dev/null 2>&1; then
    for gb in bin/Hyprland bin/lerp-greeter; do
      local out
      out="$(sudo -u "$GREETER_USER" env -u LD_LIBRARY_PATH ldd -r "${rel}/${gb}" 2>&1 || true)"
      if printf '%s\n' "$out" | grep -qE 'not found|undefined symbol'; then
        printf '%s\n' "$out" | grep -E 'not found|undefined symbol' >&2
        die "greeter symbol check failed for ${rel}/${gb}"
      fi
      if printf '%s\n' "$out" | grep -qE "=>[[:space:]]*/home/"; then
        printf '%s\n' "$out" | grep -E "=>[[:space:]]*/home/" >&2
        die "${rel}/${gb} resolves a library inside /home/ (breaks greetd isolation)"
      fi
      if [[ "$gb" == "bin/lerp-greeter" ]]; then
        sudo -u "$GREETER_USER" env -u LD_LIBRARY_PATH QT_QPA_PLATFORM=offscreen "${rel}/${gb}" --version >/dev/null 2>&1 \
          || die "greeter --version failed for ${rel}/${gb}"
      else
        sudo -u "$GREETER_USER" env -u LD_LIBRARY_PATH "${rel}/${gb}" --version >/dev/null 2>&1 \
          || die "greeter --version failed for ${rel}/${gb}"
      fi
    done
    local greeter_cfg="${rel}/share/lerp-greeter/hyprland.lua"
    [[ -r "$greeter_cfg" ]] || die "missing greeter config: ${greeter_cfg}"
    sudo -u "$GREETER_USER" test -r "$greeter_cfg" || die "greeter user cannot read ${greeter_cfg}"
    if command -v luac >/dev/null 2>&1; then
      sudo -u "$GREETER_USER" luac -p "$greeter_cfg" >/dev/null 2>&1 \
        || die "greeter Lua syntax check failed for ${greeter_cfg}"
    fi
    ok "greeter gate passed as user '${GREETER_USER}' (Hyprland + lerp-greeter + hyprland.lua)"
  else
    warn "user '${GREETER_USER}' not present; skipping sudo -u ${GREETER_USER} check"
  fi

  # 3. Verify all user-facing executables & LerpKit app plugins resolve all symbols
  #    (including the LerpKit header-ABI tag symbol lerpkit_abi_<TAG>).
  local check_targets=(
    "${rel}/bin/lerp-lock"
    "${rel}/bin/lerp-shell"
    "${rel}/bin/lerp-shell-ctl"
    "${rel}/bin/lerp-settingsd"
    "${rel}/bin/lerp-config-ctl"
    "${rel}/bin/lerp-sync-toolkits"
    "${rel}/bin/lerp-icon-cache"
    "${rel}/bin/lerpkit-pool"
    "${rel}/bin/lerpkit-worker"
    "${rel}/bin/lerpkit-launch"
    "${rel}/bin/lerp-thumb-worker"
  )
  for mod in "${rel}"/lib/lerpkit/liblerpkit-*.so; do
    [[ -f "$mod" ]] && check_targets+=("$mod")
  done
  for extra in "${rel}/bin/lerp-portal" "${rel}/bin/lerp-dev" "${rel}/bin/lerp-dialog-fallback"; do
    [[ -x "$extra" ]] && check_targets+=("$extra")
  done

  local checked=0
  for target in "${check_targets[@]}"; do
    [[ -e "$target" ]] || continue
    local out
    out="$(env -u LD_LIBRARY_PATH ldd -r "$target" 2>&1 || true)"
    if printf '%s\n' "$out" | grep -qE 'not found|undefined symbol'; then
      printf '%s\n' "$out" | grep -E 'not found|undefined symbol' >&2
      die "symbol/ABI check failed for ${target}"
    fi
    if printf '%s\n' "$out" | grep -qE "=>[[:space:]]*/home/"; then
      printf '%s\n' "$out" | grep -E "=>[[:space:]]*/home/" >&2
      die "${target} links against a /home/ library instead of ${rel}/lib"
    fi
    checked=$((checked + 1))
  done
  ok "ABI & symbol gate passed for ${checked} binaries/plugins (0 missing, 0 undefined, 0 /home/ leaks)"

  # 3b. Verify lerp-lock executes cleanly offscreen (--version health check).
  env -u LD_LIBRARY_PATH QT_QPA_PLATFORM=offscreen "${rel}/bin/lerp-lock" --version >/dev/null 2>&1 \
    || die "lerp-lock --version failed for ${rel}/bin/lerp-lock"
  ok "lerp-lock offscreen --version health check passed"

  # 4. Verify user Hyprland Lua config syntax parses cleanly.
  local user_hypr_dir="${XDG_CONFIG_HOME:-$HOME/.config}/hypr"
  if [[ -r "${user_hypr_dir}/hyprland.lua" ]] && command -v luac >/dev/null 2>&1; then
    for lf in "${user_hypr_dir}/hyprland.lua" "${user_hypr_dir}/lerp-apply.lua" "${user_hypr_dir}/lerp.lua" "${user_hypr_dir}"/conf.d/*.lua; do
      [[ -f "$lf" ]] || continue
      luac -p "$lf" >/dev/null 2>&1 || die "Lua syntax error in ${lf}"
    done
    ok "user compositor Lua configs verified (${user_hypr_dir})"
  fi
}

# Safely sync ~/.config/hypr/*.lua from repo while preserving user block & 99-local.lua.
sync_user_hypr_config() {
  local src="${WS_ROOT}/lerp/config/hypr"
  local dst="${XDG_CONFIG_HOME:-$HOME/.config}/hypr"
  [[ -d "$src" ]] || return 0
  mkdir -p "${dst}/conf.d"

  # Preserve "-- >>> Lerp user block >>>" through "-- <<< Lerp user block <<<" from existing hyprland.lua.
  python3 - "$src/hyprland.lua" "$dst/hyprland.lua" <<'PYEOF'
import sys, pathlib, re

src_p, dst_p = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
src_txt = src_p.read_text()
marker_re = re.compile(r"(-- >>> Lerp user block >>>.*?-- <<< Lerp user block <<<)", re.S)

if dst_p.exists():
    dst_txt = dst_p.read_text()
    m_dst = marker_re.search(dst_txt)
    m_src = marker_re.search(src_txt)
    if m_dst and m_src:
        merged = src_txt[:m_src.start()] + m_dst.group(1) + src_txt[m_src.end():]
    else:
        merged = src_txt
else:
    merged = src_txt

if not dst_p.exists() or dst_p.read_text() != merged:
    tmp = dst_p.with_suffix(".lua.tmp")
    tmp.write_text(merged)
    tmp.replace(dst_p)
PYEOF

  for f in lerp-apply.lua lerp.lua lerp-paths.lua hypridle.conf xdph.conf; do
    [[ -f "$src/$f" ]] && install -m 0644 "$src/$f" "$dst/$f"
  done
  for f in "$src"/conf.d/[0-8]*.lua; do
    [[ -f "$f" ]] && install -m 0644 "$f" "$dst/conf.d/$(basename "$f")"
  done
  ok "synced ~/.config/hypr/ (preserved user block and conf.d/99-local.lua)"
}

# Refresh user-side symlinks (~/.local/bin, ~/.local/lib, ~/.local/share) and
# system entrypoints (/usr/local/bin, /usr/share/lerp-greeter) to point at /opt/lerp/current.
refresh_entrypoints() {
  log "Refreshing unified entrypoints -> ${CURRENT_LINK} ..."

  # System entrypoints (root)
  sudo mkdir -p /usr/local/bin /usr/share/lerp-greeter
  for name in hyprlerp-session lerp-greeter lerp-lock lerp-greeter-session lerp-greeter-run lerp-greeter-sync lerp-dev-deploy; do
    if [[ -x "${CURRENT_LINK}/bin/${name}" ]]; then
      sudo ln -sfn "${CURRENT_LINK}/bin/${name}" "/usr/local/bin/${name}"
    fi
  done
  sudo ln -sfn "${CURRENT_LINK}/share/lerp-greeter/hyprland.lua" /usr/share/lerp-greeter/hyprland.lua

  # Remove legacy duplicate /usr/local copies so /opt/lerp/current is the sole system source.
  if [[ -d /usr/local/lib/hyprlerp && ! -L /usr/local/lib/hyprlerp ]]; then
    sudo rm -rf /usr/local/lib/hyprlerp
  fi
  sudo rm -f /usr/local/lib/liblerpkit.so /usr/local/lib/liblerpkit.so.* \
             /usr/local/lib/liblerpkit-qt-shim.so /usr/local/lib/liblerpkit-qt-shim.so.*
  sudo ldconfig

  # User entrypoints (~/.local -> /opt/lerp/current) so systemd user units, PATH, and
  # standalone CMake builds seamlessly consume the exact active release.
  mkdir -p "$HOME/.local/bin" "$HOME/.local/lib/cmake" "$HOME/.local/include" \
           "$HOME/.local/share/lerp" "$HOME/.local/share/applications"

  for bin in "${CURRENT_LINK}"/bin/*; do
    [[ -e "$bin" ]] || continue
    local bn
    bn="$(basename "$bin")"
    # Keep Hyprland/hyprctl/start-hyprland scoped inside /opt/lerp/current/bin (hyprlerp-session adds it to PATH)
    case "$bn" in
      Hyprland|hyprland|hyprctl|hyprpm|start-hyprland) continue ;;
    esac
    ln -sfn "${CURRENT_LINK}/bin/${bn}" "$HOME/.local/bin/${bn}"
  done

  # Replace legacy ~/.local/share/lerp/hyprlerp copy with symlink to /opt/lerp/current
  if [[ -d "$HOME/.local/share/lerp/hyprlerp" && ! -L "$HOME/.local/share/lerp/hyprlerp" ]]; then
    rm -rf "$HOME/.local/share/lerp/hyprlerp"
  fi
  ln -sfn "${CURRENT_LINK}" "$HOME/.local/share/lerp/hyprlerp"

  # Point ~/.local/lib/lerpkit, ~/.local/lib/liblerp*.so*, cmake config & headers at /opt/lerp/current
  if [[ -d "$HOME/.local/lib/lerpkit" && ! -L "$HOME/.local/lib/lerpkit" ]]; then
    rm -rf "$HOME/.local/lib/lerpkit"
  fi
  ln -sfn "${CURRENT_LINK}/lib/lerpkit" "$HOME/.local/lib/lerpkit"

  rm -f "$HOME/.local/lib"/liblerpkit*.so* "$HOME/.local/lib"/liblerp-*-core.so* \
        "$HOME/.local/lib"/liblerp-system-bridges.so*
  for lib in "${CURRENT_LINK}"/lib/liblerp*.so*; do
    [[ -e "$lib" ]] || continue
    ln -sfn "${CURRENT_LINK}/lib/$(basename "$lib")" "$HOME/.local/lib/$(basename "$lib")"
  done

  for cmake_pkg in LerpKit LerpCore LerpPluginSDK; do
    if [[ -d "${CURRENT_LINK}/lib/cmake/${cmake_pkg}" ]]; then
      if [[ -d "$HOME/.local/lib/cmake/${cmake_pkg}" && ! -L "$HOME/.local/lib/cmake/${cmake_pkg}" ]]; then
        rm -rf "$HOME/.local/lib/cmake/${cmake_pkg}"
      fi
      ln -sfn "${CURRENT_LINK}/lib/cmake/${cmake_pkg}" "$HOME/.local/lib/cmake/${cmake_pkg}"
    fi
  done
  if [[ -d "${CURRENT_LINK}/include/lerp" ]]; then
    if [[ -d "$HOME/.local/include/lerp" && ! -L "$HOME/.local/include/lerp" ]]; then
      rm -rf "$HOME/.local/include/lerp"
    fi
    ln -sfn "${CURRENT_LINK}/include/lerp" "$HOME/.local/include/lerp"
  fi
  if [[ -d "${CURRENT_LINK}/share/applications" ]]; then
    for desk in "${CURRENT_LINK}"/share/applications/*.desktop; do
      [[ -f "$desk" ]] && install -m 0644 "$desk" "$HOME/.local/share/applications/$(basename "$desk")"
    done
  fi
  ok "all /usr/local and ~/.local entrypoints unified on ${CURRENT_LINK}"
}

restart_user_services() {
  if ! systemctl --user is-system-running >/dev/null 2>&1 && [[ "$(systemctl --user is-system-running 2>/dev/null || true)" != "degraded" ]]; then
    return 0
  fi
  systemctl --user daemon-reload 2>/dev/null || true
  local to_restart=()
  for svc in lerp-settingsd.service lerpkit-pool.service lerp-shell.service; do
    if systemctl --user is-active --quiet "$svc" 2>/dev/null; then
      to_restart+=("$svc")
    fi
  done
  if [[ ${#to_restart[@]} -gt 0 ]]; then
    log "Restarting active user services: ${to_restart[*]}"
    systemctl --user restart "${to_restart[@]}"
  fi
}

# Mode: --verify-only
if [[ "$VERIFY_ONLY" -eq 1 ]]; then
  prime_sudo
  verify_release "$(readlink -f "${CURRENT_LINK}")"
  ok "verify-only complete"
  exit 0
fi

# Mode: --rollback
if [[ "$DO_ROLLBACK" -eq 1 ]]; then
  prime_sudo
  [[ -L "${PREVIOUS_LINK}" ]] || die "no ${PREVIOUS_LINK} symlink available to roll back to"
  prev_real="$(readlink -f "${PREVIOUS_LINK}")"
  cur_real="$(readlink -f "${CURRENT_LINK}" 2>/dev/null || true)"
  verify_release "$prev_real"
  tmp_cur="${OPT_ROOT}/.current.tmp.$$"
  sudo ln -sfn "$prev_real" "$tmp_cur"
  sudo mv -Tf "$tmp_cur" "${CURRENT_LINK}"
  if [[ -n "$cur_real" && "$cur_real" != "$prev_real" ]]; then
    tmp_prev="${OPT_ROOT}/.previous.tmp.$$"
    sudo ln -sfn "$cur_real" "$tmp_prev"
    sudo mv -Tf "$tmp_prev" "${PREVIOUS_LINK}"
  fi
  refresh_entrypoints
  restart_user_services
  ok "rolled back ${CURRENT_LINK} -> ${prev_real}"
  exit 0
fi

# Mode: Build, stage, verify, and atomically switch release
prime_sudo
load_manifest

STAMP="$(date +%Y%m%d-%H%M%S)"
STAGE="/tmp/lerp-deploy-stage.${STAMP}.$$"
PENDING_REL=""
cleanup_stage() {
  rm -rf "$STAGE"
  if [[ -n "$PENDING_REL" && -d "$PENDING_REL" ]]; then
    warn "Cleaning up unpromoted release ${PENDING_REL}; ${CURRENT_LINK} untouched"
    sudo rm -rf "$PENDING_REL" 2>/dev/null || true
  fi
}
trap cleanup_stage EXIT
mkdir -p "$STAGE"/{bin,lib/lerpkit,lib/cmake,include,share/lerp-greeter,share/lerp/wallpapers,share/applications,share/systemd/user}

# Compute current fingerprints
FP_AQ="$(repo_fingerprint "${WS_ROOT}/aquamarine")"
FP_HL="$(repo_fingerprint "${WS_ROOT}/hyprlerp")"
FP_LK="$(repo_fingerprint "${WS_ROOT}/lerpkit")"
FP_CORE="$(repo_fingerprint "${WS_ROOT}/lerp" "core")"
FP_CORE_HDR="$(core_headers_hash)"
FP_SHELL="$(repo_fingerprint "${WS_ROOT}/shell")"
FP_GREETER="$(repo_fingerprint "${WS_ROOT}/lerp" "greeter")"
FP_TOOLS="$(repo_fingerprint "${WS_ROOT}/lerp" "tools")"

APPS=(settings files capture photos calculator editor archive lerp-media lerp-sysmon)
declare -A FP_APP=()
for app in "${APPS[@]}"; do
  FP_APP["$app"]="$(repo_fingerprint "${WS_ROOT}/${app}")"
done

# 1. Aquamarine
REBUILT_AQ=0
AQ_STAGE_PREFIX="${HOME}/.local/share/lerp/aquamarine-stage"
if need_build "aquamarine" "$FP_AQ" "${WS_ROOT}/aquamarine/build"; then
  log "Building aquamarine ..."
  cmake --build "${WS_ROOT}/aquamarine/build" -j"${NPROC}"
  if [[ "$SKIP_TESTS" -eq 0 ]]; then
    ctest --test-dir "${WS_ROOT}/aquamarine/build" --output-on-failure
  fi
  cmake --install "${WS_ROOT}/aquamarine/build" --prefix "${AQ_STAGE_PREFIX}" >/dev/null
  REBUILT_AQ=1
fi
cmake --install "${WS_ROOT}/aquamarine/build" --prefix "${STAGE}" >/dev/null

# 2. Hyprlerp (rebuilds if hyprlerp OR aquamarine changed)
if [[ "$REBUILT_AQ" -eq 1 ]] || need_build "hyprlerp" "$FP_HL" "${WS_ROOT}/hyprlerp/build-lerp"; then
  log "Building hyprlerp ..."
  cmake --build "${WS_ROOT}/hyprlerp/build-lerp" -j"${NPROC}"
fi
# Stage Hyprland runtime binaries & bundled libraries into $STAGE
install -m 0755 "${WS_ROOT}/hyprlerp/build-lerp/Hyprland" "${STAGE}/bin/Hyprland"
ln -sfn Hyprland "${STAGE}/bin/hyprland"
for hbin in hyprctl/hyprctl hyprpm/hyprpm start/start-hyprland; do
  if [[ -x "${WS_ROOT}/hyprlerp/build-lerp/${hbin}" ]]; then
    install -m 0755 "${WS_ROOT}/hyprlerp/build-lerp/${hbin}" "${STAGE}/bin/$(basename "$hbin")"
  fi
done
# Copy any bundled non-system runtime libs from previous hyprlerp stage (libhypr*)
for libsrc in "${CURRENT_LINK}/lib" "${HOME}/.local/share/lerp/hyprlerp/lib" "/usr/local/lib/hyprlerp/lib"; do
  if [[ -d "$libsrc" ]]; then
    for f in "${libsrc}"/libhypr*.so*; do
      [[ -e "$f" && ! -e "${STAGE}/lib/$(basename "$f")" ]] && cp -a "$f" "${STAGE}/lib/"
    done
  fi
done

# 3. LerpKit (computes LERPKIT_ABI_TAG; header changes cascade automatically)
SDK_STAGE="${HOME}/.local/share/lerp/sdk-stage"
mkdir -p "${SDK_STAGE}"
PREV_LK_ABI="${PREV_MANIFEST[LERPKIT_ABI_TAG]:-}"
if need_build "lerpkit" "$FP_LK" "${WS_ROOT}/lerpkit/build"; then
  log "Building lerpkit ..."
  cmake --build "${WS_ROOT}/lerpkit/build" -j"${NPROC}"
  if [[ "$SKIP_TESTS" -eq 0 ]]; then
    ctest --test-dir "${WS_ROOT}/lerpkit/build" --output-on-failure
  fi
fi
cmake --install "${WS_ROOT}/lerpkit/build" --prefix "${STAGE}" >/dev/null
cmake --install "${WS_ROOT}/lerpkit/build" --prefix "${SDK_STAGE}" >/dev/null
CUR_LK_ABI="$(lerpkit_abi_tag_from_build)"
[[ -n "$CUR_LK_ABI" ]] || die "failed to read LERPKIT_ABI_TAG from lerpkit/build/LerpKitConfig.cmake"
ABI_CASCADE=0
if [[ "$CUR_LK_ABI" != "$PREV_LK_ABI" ]]; then
  log "LerpKit header ABI tag changed (${PREV_LK_ABI:-none} -> ${CUR_LK_ABI}); cascading rebuild to all consumers"
  ABI_CASCADE=1
fi

# 4. lerp/core (settings, system, files headless libraries & daemons)
CORE_HDR_CASCADE=0
if need_build "lerp-core" "$FP_CORE" "${WS_ROOT}/lerp/core/build"; then
  log "Building lerp/core ..."
  cmake --build "${WS_ROOT}/lerp/core/build" -j"${NPROC}"
  if [[ "$SKIP_TESTS" -eq 0 ]]; then
    ctest --test-dir "${WS_ROOT}/lerp/core/build" --output-on-failure
  fi
fi
cmake --install "${WS_ROOT}/lerp/core/build" --prefix "${STAGE}" >/dev/null
cmake --install "${WS_ROOT}/lerp/core/build" --prefix "${SDK_STAGE}" >/dev/null
if [[ "$FP_CORE_HDR" != "${PREV_MANIFEST[CORE_HDR_HASH]:-}" ]]; then
  CORE_HDR_CASCADE=1
fi

build_leaf() {
  local name="$1"
  local src="$2"
  local bdir="$3"
  local run_test="$4"
  shift 4
  log "Building ${name} ..."
  if [[ ! -f "${bdir}/CMakeCache.txt" || "$ABI_CASCADE" -eq 1 || "$CORE_HDR_CASCADE" -eq 1 ]]; then
    cmake -S "$src" -B "$bdir" \
      -DCMAKE_PREFIX_PATH="${SDK_STAGE}" \
      -DLerpKit_DIR="${SDK_STAGE}/lib/cmake/LerpKit" \
      -DLerpCore_DIR="${SDK_STAGE}/lib/cmake/LerpCore" \
      -ULERP_SETTINGS_CORE_LIB -ULERP_SYSTEM_CORE_LIB \
      -ULERP_SYSTEM_BRIDGES_LIB -ULERP_FILES_CORE_LIB \
      "$@" >/dev/null
  fi
  cmake --build "$bdir" -j"${NPROC}"
  if [[ "$SKIP_TESTS" -eq 0 && "$run_test" -eq 1 ]]; then
    ctest --test-dir "$bdir" --output-on-failure
  fi
}

# 5. Leaf components (shell, greeter, tools, and all 9 desktop apps)
if [[ "$ABI_CASCADE" -eq 1 || "$CORE_HDR_CASCADE" -eq 1 ]] || need_build "lerp-shell" "$FP_SHELL" "${WS_ROOT}/shell/build"; then
  build_leaf "lerp-shell" "${WS_ROOT}/shell" "${WS_ROOT}/shell/build" 1 -DLERP_CORE_PREFIX="${SDK_STAGE}"
fi
cmake --install "${WS_ROOT}/shell/build" --prefix "${STAGE}" >/dev/null

if [[ "$ABI_CASCADE" -eq 1 ]] || need_build "lerp-greeter" "$FP_GREETER" "${WS_ROOT}/lerp/greeter/build"; then
  build_leaf "lerp-greeter" "${WS_ROOT}/lerp/greeter" "${WS_ROOT}/lerp/greeter/build" 1
  if [[ "$SKIP_TESTS" -eq 0 ]]; then
    (cd "${WS_ROOT}/lerp/greeter" && LD_LIBRARY_PATH="${SDK_STAGE}/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" sh tests/run.sh)
  fi
fi
cmake --install "${WS_ROOT}/lerp/greeter/build" --prefix "${STAGE}" >/dev/null

if [[ "$ABI_CASCADE" -eq 1 || "$CORE_HDR_CASCADE" -eq 1 ]] || need_build "lerp-tools" "$FP_TOOLS" "${WS_ROOT}/lerp/tools/lerp-dev/build"; then
  build_leaf "lerp-tools" "${WS_ROOT}/lerp/tools/lerp-dev" "${WS_ROOT}/lerp/tools/lerp-dev/build" 0
fi
cmake --install "${WS_ROOT}/lerp/tools/lerp-dev/build" --prefix "${STAGE}" >/dev/null
if [[ -d "${STAGE}/libexec/lerp" ]]; then
  for tb in "${STAGE}"/libexec/lerp/*; do
    [[ -x "$tb" && -f "$tb" ]] && install -m 0755 "$tb" "${STAGE}/bin/$(basename "$tb")"
  done
fi

for app in "${APPS[@]}"; do
  app_src="${WS_ROOT}/${app}"
  app_bld="${app_src}/build"
  [[ -f "${app_src}/CMakeLists.txt" ]] || continue
  app_need=0
  if [[ "$ABI_CASCADE" -eq 1 ]]; then
    app_need=1
  elif [[ "$CORE_HDR_CASCADE" -eq 1 && "$app" == "settings" ]]; then
    app_need=1
  elif need_build "$app" "${FP_APP[$app]}" "$app_bld"; then
    app_need=1
  fi
  if [[ "$app_need" -eq 1 ]]; then
    if [[ "$app" == "settings" ]]; then
      build_leaf "$app" "$app_src" "$app_bld" 1 -DLERP_CORE_PREFIX="${SDK_STAGE}"
    else
      build_leaf "$app" "$app_src" "$app_bld" 1
    fi
  fi
  cmake --install "$app_bld" --prefix "${STAGE}" >/dev/null
done

# 6. Install scripts, wallpapers & compositor session wrapper into $STAGE
for s in "${WS_ROOT}/lerp/bin"/*; do
  [[ -f "$s" && -x "$s" ]] && install -m 0755 "$s" "${STAGE}/bin/$(basename "$s")"
done
install -m 0755 "${WS_ROOT}/lerp/compositor/hyprlerp-session" "${STAGE}/bin/hyprlerp-session"
install -m 0755 "${WS_ROOT}/lerp/scripts/dev-deploy.sh" "${STAGE}/bin/lerp-dev-deploy"
if [[ -d "${WS_ROOT}/lerp/assets/wallpapers" ]]; then
  cp -a "${WS_ROOT}/lerp/assets/wallpapers/." "${STAGE}/share/lerp/wallpapers/"
fi

# Ensure lib64 -> lib compatibility if any CMake project used lib64
if [[ -d "${STAGE}/lib64" ]]; then
  cp -a "${STAGE}/lib64"/* "${STAGE}/lib/"
  rm -rf "${STAGE}/lib64"
fi

# Write immutable release manifest
{
  printf 'STAMP=%s\n' "$STAMP"
  printf 'LERPKIT_ABI_TAG=%s\n' "$CUR_LK_ABI"
  printf 'CORE_HDR_HASH=%s\n' "$FP_CORE_HDR"
  printf 'aquamarine=%s\n' "$FP_AQ"
  printf 'hyprlerp=%s\n' "$FP_HL"
  printf 'lerpkit=%s\n' "$FP_LK"
  printf 'lerp-core=%s\n' "$FP_CORE"
  printf 'lerp-shell=%s\n' "$FP_SHELL"
  printf 'lerp-greeter=%s\n' "$FP_GREETER"
  printf 'lerp-tools=%s\n' "$FP_TOOLS"
  for app in "${APPS[@]}"; do
    printf '%s=%s\n' "$app" "${FP_APP[$app]}"
  done
} > "${STAGE}/.manifest"

# 7. Sync user Hyprland config before running the Hyprland --verify-config gate
sync_user_hypr_config

# 8. Move staged bundle into immutable /opt/lerp/releases/<stamp> (world-readable for `greeter`)
TARGET_REL="${RELEASES_DIR}/${STAMP}"
log "Publishing immutable release ${TARGET_REL} ..."
sudo mkdir -p "${RELEASES_DIR}"
sudo cp -a "$STAGE" "$TARGET_REL"
sudo chown -R root:root "$TARGET_REL"
sudo chmod -R a+rX "$TARGET_REL"
PENDING_REL="$TARGET_REL"

# 9. Pre-flight verification gate — abort and remove candidate on any failure
verify_release "$TARGET_REL"
PENDING_REL=""

# 10. Atomic cutover (save old current -> previous, flip current -> new)
OLD_CURRENT=""
if [[ -e "${CURRENT_LINK}" ]]; then
  OLD_CURRENT="$(readlink -f "${CURRENT_LINK}" 2>/dev/null || true)"
fi
if [[ -n "$OLD_CURRENT" && -d "$OLD_CURRENT" && "$OLD_CURRENT" != "$TARGET_REL" ]]; then
  tmp_prev="${OPT_ROOT}/.previous.tmp.$$"
  sudo ln -sfn "$OLD_CURRENT" "$tmp_prev"
  sudo mv -Tf "$tmp_prev" "${PREVIOUS_LINK}"
fi
tmp_cur="${OPT_ROOT}/.current.tmp.$$"
sudo ln -sfn "$TARGET_REL" "$tmp_cur"
sudo mv -Tf "$tmp_cur" "${CURRENT_LINK}"
ok "atomically flipped ${CURRENT_LINK} -> ${TARGET_REL} (previous: ${OLD_CURRENT:-none})"

# 11. Unify all /usr/local and ~/.local entrypoints on /opt/lerp/current
refresh_entrypoints

# 12. Prune old releases (keep newest $KEEP_RELEASES plus current and previous)
CUR_KEEP="$(readlink -f "${CURRENT_LINK}" 2>/dev/null || true)"
PREV_KEEP="$(readlink -f "${PREVIOUS_LINK}" 2>/dev/null || true)"
mapfile -t all_rels < <(ls -1dt "${RELEASES_DIR}"/* 2>/dev/null || true)
idx=0
for r in "${all_rels[@]}"; do
  idx=$((idx + 1))
  [[ "$idx" -le "$KEEP_RELEASES" ]] && continue
  [[ "$r" == "$CUR_KEEP" || "$r" == "$PREV_KEEP" ]] && continue
  sudo rm -rf "$r"
done

# 13. Restart active user services cleanly
restart_user_services

ok "Deploy complete. Release: ${STAMP} (LerpKit ABI: ${CUR_LK_ABI})"
