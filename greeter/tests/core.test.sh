#!/bin/sh
# Unit tests for native C++23 LerpGreeter core library (state machine, greetd IPC,
# session/user discovery, keyboard layouts, settings, and debug flag gating).
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
BUILD_DIR="${LERP_GREETER_BUILD_DIR:-$ROOT/build}"

if [ ! -x "$BUILD_DIR/tst_greeter_core" ]; then
    cmake -S "$ROOT" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DLERP_GREETER_CORE_ONLY=ON >/dev/null
    cmake --build "$BUILD_DIR" --target tst_greeter_core -j"$(nproc)" >/dev/null
fi

ctest --test-dir "$BUILD_DIR" --output-on-failure
echo "greeter-core: ok"
