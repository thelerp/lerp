#!/bin/sh
# One-command offline verification suite for greeter.
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

sh tests/core.test.sh
sh tests/hardening.test.sh
sh tests/install.test.sh

echo "greeter tests: ok"
