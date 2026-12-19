#!/usr/bin/env bash
# Build the flake.lock-pinned Hypr* ecosystem dependencies for native hyprlerp packages
# into a private build prefix (so runtime .so files can be staged into /usr/lib/hyprlerp/lib
# without conflicting with distro hyprland or aquamarine).
set -euo pipefail

HYPRLERP_SRC=""
PREFIX=""
JOBS="${JOBS:-$(nproc)}"

usage() {
    cat <<'EOF'
Usage: build-hyprlerp-deps.sh --hyprlerp-src <dir> --prefix <dir> [--jobs <N>]
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --hyprlerp-src)
            HYPRLERP_SRC="${2:?--hyprlerp-src requires a directory}"
            shift 2
            ;;
        --prefix)
            PREFIX="${2:?--prefix requires a directory}"
            shift 2
            ;;
        --jobs)
            JOBS="${2:?--jobs requires a count}"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            printf 'build-hyprlerp-deps.sh: unknown option: %s\n' "$1" >&2
            exit 2
            ;;
    esac
done

[ -n "$HYPRLERP_SRC" ] && [ -n "$PREFIX" ] || { usage >&2; exit 2; }
LOCK_FILE="$HYPRLERP_SRC/flake.lock"
[ -f "$LOCK_FILE" ] || { printf 'build-hyprlerp-deps.sh: missing %s\n' "$LOCK_FILE" >&2; exit 1; }

CLEAN_WORK=0
if [ -n "${HYPR_DEPS_WORK_DIR:-}" ]; then
    WORK="$HYPR_DEPS_WORK_DIR"
    mkdir -p "$WORK"
else
    WORK=$(mktemp -d "${TMPDIR:-/tmp}/lerp-hyprdeps.XXXXXX")
    CLEAN_WORK=1
fi
cleanup() {
    if [ "$CLEAN_WORK" -eq 1 ]; then
        rm -rf "$WORK"
    fi
}
trap cleanup EXIT

mkdir -p "$PREFIX"/{bin,include,lib/pkgconfig,share}
export PATH="$PREFIX/bin:$PATH"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig:$PREFIX/share/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
export CMAKE_PREFIX_PATH="$PREFIX${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
export LD_LIBRARY_PATH="$PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

# Fedora installs Lua 5.5 as lua.pc rather than lua5.5.pc, while hyprtoolkit-lua.pc requires lua5.5.
if ! pkg-config --exists lua5.5 2>/dev/null; then
    lua_ver=$(pkg-config --modversion lua 2>/dev/null || true)
    case "$lua_ver" in
        5.5.*)
            lua_pcdir=$(pkg-config --variable=pcfiledir lua 2>/dev/null || true)
            if [ -n "$lua_pcdir" ] && [ -f "$lua_pcdir/lua.pc" ]; then
                ln -sfn "$lua_pcdir/lua.pc" "$PREFIX/lib/pkgconfig/lua5.5.pc"
            fi
            ;;
    esac
fi

if ! pkg-config --atleast-version=1.49 wayland-protocols 2>/dev/null; then
    printf '==> [hyprdeps] wayland-protocols (1.50)\n'
    wp_src="$WORK/src-wayland-protocols"
    wp_build="$WORK/build-wayland-protocols"
    rm -rf "$wp_src" "$wp_build"
    git clone --quiet --depth 1 --branch 1.50 https://gitlab.freedesktop.org/wayland/wayland-protocols.git "$wp_src"
    meson setup "$wp_build" "$wp_src" --prefix="$PREFIX" -Dtests=false >/dev/null
    ninja -C "$wp_build" install >/dev/null
fi

LOCK_SPECS=$(python3 - "$LOCK_FILE" <<'PY'
import json, sys

nodes = json.load(open(sys.argv[1]))["nodes"]
order = [
    ("hyprutils", "hyprwm/hyprutils", ""),
    ("hyprwayland-scanner", "hyprwm/hyprwayland-scanner", ""),
    ("hyprland-protocols", "hyprwm/hyprland-protocols", ""),
    ("hyprlang", "hyprwm/hyprlang", ""),
    ("hyprcursor", "hyprwm/hyprcursor", ""),
    ("hyprgraphics", "hyprwm/hyprgraphics", ""),
    ("hyprwire", "hyprwm/hyprwire", ""),
    ("aquamarine", "thelerp/aquamarine", ""),
    ("hyprtoolkit", "hyprwm/hyprtoolkit", ""),
    ("hyprtoolkit-lua", "hyprwm/hyprtoolkit-lua", "-DBUILD_TESTING=OFF"),
]
for name, default_repo, extra in order:
    node = nodes.get(name) or {}
    locked = node.get("locked") or {}
    rev = locked.get("rev")
    if not rev:
        raise SystemExit(f"missing locked rev for {name} in flake.lock")
    owner = locked.get("owner")
    repo = locked.get("repo")
    repo_slug = f"{owner}/{repo}" if owner and repo else default_repo
    print(f"{name}|{repo_slug}|{rev}|{extra}")
PY
)

while IFS='|' read -r name repo_slug rev extra_flags; do
    [ -n "$name" ] || continue
    printf '==> [hyprdeps] %s (%s @ %s)\n' "$name" "$repo_slug" "${rev:0:12}"
    src_dir="$WORK/src-$name"
    build_dir="$WORK/build-$name"
    rm -rf "$src_dir" "$build_dir"

    if [ -n "${HYPR_DEPS_MIRROR_DIR:-}" ] && [ -d "$HYPR_DEPS_MIRROR_DIR/$name/.git" ]; then
        git clone --quiet "$HYPR_DEPS_MIRROR_DIR/$name" "$src_dir"
    else
        git clone --quiet "https://github.com/${repo_slug}.git" "$src_dir"
    fi
    git -C "$src_dir" checkout --quiet -f "$rev"
    cmake_extra_args=()
    # shellcheck disable=SC2086
    for _f in $extra_flags; do
        cmake_extra_args+=("$_f")
    done
    if [ "$name" = "hyprtoolkit-lua" ]; then
        sed -i -E 's/cmake_minimum_required\(VERSION 4\.[3-9]+(\.[0-9]+)?\)/cmake_minimum_required(VERSION 4.0)/g' "$src_dir/CMakeLists.txt"
        cmake_ver=$(cmake --version | awk 'NR==1{print $3}')
        if pkg-config --exists lua5.5 2>/dev/null && [ "$(printf '%s\n4.3\n' "$cmake_ver" | sort -V | head -n1)" != "4.3" ]; then
            lua_inc=""
            for cand in \
                $(pkg-config --cflags-only-I lua5.5 2>/dev/null | tr ' ' '\n' | sed -n 's/^-I//p') \
                "$(pkg-config --variable=includedir lua5.5 2>/dev/null || true)/lua5.5" \
                "$(pkg-config --variable=includedir lua5.5 2>/dev/null || true)" \
                /usr/include/lua5.5 /usr/include/lua55 /usr/include; do
                if [ -n "$cand" ] && [ -f "$cand/lua.h" ]; then
                    lua_inc="$cand"
                    break
                fi
            done
            lua_libs=$(pkg-config --libs lua5.5 2>/dev/null || true)
            lua_ver=$(pkg-config --modversion lua5.5 2>/dev/null || echo "5.5.0")
            if [ -n "$lua_inc" ] && [ -n "$lua_libs" ]; then
                mkdir -p "$WORK/cmake-lua-shim"
                cat > "$WORK/cmake-lua-shim/FindLua.cmake" <<EOF
set(LUA_INCLUDE_DIR "$lua_inc")
set(LUA_LIBRARIES "$lua_libs")
set(LUA_VERSION_STRING "$lua_ver")
set(Lua_VERSION "$lua_ver")
set(LUA_FOUND TRUE)
set(Lua_FOUND TRUE)
if(NOT TARGET Lua::Lua)
    add_library(Lua::Lua INTERFACE IMPORTED)
    set_target_properties(Lua::Lua PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "$lua_inc"
        INTERFACE_LINK_LIBRARIES "$lua_libs"
    )
endif()
EOF
                cmake_extra_args+=("-DCMAKE_MODULE_PATH=$WORK/cmake-lua-shim")
            fi
        fi
    fi

    cmake -S "$src_dir" -B "$build_dir" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_INSTALL_RPATH='$ORIGIN' \
        -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON \
        "${cmake_extra_args[@]}"
    cmake --build "$build_dir" -j"$JOBS"
    cmake --install "$build_dir"
done <<< "$LOCK_SPECS"
