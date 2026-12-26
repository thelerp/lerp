#!/bin/sh
# Build the modular pure C++23 LerpCore libraries & daemons
# (core/settings, core/files, core/system — zero QML, zero Qt6::Quick).
#
#   settings-core/build.sh                     # build with QtTest suites
#   settings-core/build.sh --clean             # remove build/ first
#   settings-core/build.sh --no-tests          # skip test targets
#   settings-core/build.sh --prefix DIR        # cmake --install to DIR (e.g. ~/.local)
#   settings-core/build.sh --test              # run ctest after building
#   settings-core/build.sh --schema-dir DIR    # defaults.json/schema.json source
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
core_root=$(CDPATH= cd -- "$root/.." && pwd)
build_dir="$core_root/build"
prefix=""
schema_dir="${LERP_SCHEMA_DIR:-$core_root/settings/schema}"
clean=0
run_tests=0
build_tests=ON

while [ $# -gt 0 ]; do
    case "$1" in
        --clean) clean=1 ;;
        --no-tests) build_tests=OFF ;;
        --test) run_tests=1 ;;
        --prefix|--build-dir|--schema-dir)
            [ $# -ge 2 ] || { echo "build.sh: $1 needs a directory" >&2; exit 2; }
            case "$1" in
                --prefix) prefix=$2 ;;
                --build-dir) build_dir=$2 ;;
                --schema-dir) schema_dir=$2 ;;
            esac
            shift
            ;;
        -h|--help)
            sed -n '2,/^set -eu/p' "$0" | sed -n 's/^# \{0,1\}//p'
            exit 0
            ;;
        *)
            echo "build.sh: unknown argument: $1" >&2
            exit 2
            ;;
    esac
    shift
done

for tool in cmake ninja; do
    command -v "$tool" >/dev/null 2>&1 || { echo "build.sh: $tool not found" >&2; exit 1; }
done

if [ "$clean" = 1 ]; then
    rm -rf "$build_dir"
fi

if [ ! -f "$schema_dir/defaults.json" ]; then
    echo "build.sh: cannot find defaults.json/schema.json in $schema_dir" >&2
    exit 1
fi

cpus=$(nproc)
jobs=${LERP_BUILD_JOBS:-$(( cpus > 4 ? cpus / 2 : 2 ))}

cmake -S "$core_root" -B "$build_dir" -G Ninja \
    -DCMAKE_BUILD_TYPE="${CMAKE_BUILD_TYPE:-RelWithDebInfo}" \
    -DSETTINGSCORE_BUILD_TESTS="$build_tests" \
    -DSETTINGSCORE_SCHEMA_DIR="$schema_dir"

ninja -C "$build_dir" -j"$jobs"

if [ "$run_tests" = 1 ] && [ "$build_tests" = ON ]; then
    ctest --test-dir "$build_dir" --output-on-failure
fi

if [ -n "$prefix" ]; then
    cmake --install "$build_dir" --prefix "$prefix"
fi
